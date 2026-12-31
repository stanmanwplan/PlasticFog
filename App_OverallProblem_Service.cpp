//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

/*
This here service registers itself, and then starts listening for pf_OverallProblem_Module
messages that are sent to it (via a filtered topic where recipient = 
my_OverallProblem_Service_Id).

Upon receiving a pf_OverallProblem_Module message, this service processes it, and
publishes the resulting pf_Rmp_Module instance(s) and pf_Subprob_Module instance(s) 
along with their processed data files. 

The published instances are subsequently received by the corresponding RMP Service(s)
and Subprob Service(s), where they are converted into solver input, and used to solve
the problem that is specified in the encapsulated Zimpl program (a decomposed MILP).
*/

// Adaptive Communications Environment (ACE) includes
#include <sstream>
#include <ace/Log_Msg.h>

// OMG Data Distribution System (DDS) includes
#include <dds/DdsDcpsInfrastructureC.h>
#include <dds/DdsDcpsSubscriptionC.h>
#include <dds/DCPS/Marked_Default_Qos.h>
#include <dds/DCPS/Service_Participant.h>
#include <dds/DCPS/WaitSet.h>
#include <dds/DCPS/StaticIncludes.h>
#ifdef ACE_AS_STATIC_LIBS
#  include <dds/DCPS/RTPS/RtpsDiscovery.h>
#  include <dds/DCPS/transport/rtps_udp/RtpsUdp.h>
#endif

// PlasticFog includes
#include "pf_ExitGuard.h"
#include "pf_Association.h"   // the transport's association helpers: match timelines, child restart requests, the reduced-cost counters
#include "pf_Config.h"     // the configuration keys of this process, and the rules with no key
#include "pf_Hosting.h"    // this process's peak memory, clock rate and announcement rate
#include "pf_Chaos.h"
#include "pf_Globals.h"
#include "pf_Error.h"
#include "pf_Commands_Writer.h"
#include "pf_Heartbeat.h"
#include "pf_ServiceStatus_Writer.h"
#include "pf_Domain.h"
#include "pf_FilteredTopic.h"
#include "pf_OpService_OverallProblem_Listener.h"
#include "pf_OpService_OverallProblem_Reader.h"
#include "pf_OverallProblem.h"
#include "pf_Participant.h"
#include "pf_Publisher.h"
#include "pf_Subprob_Writer.h"
#include "pf_ServiceId_Manager.h"
#include "pf_Subscriber.h"
#include "pf_TeardownList.h"
#include "pf_Topic.h"

#if App_OverallProblem_Service == 1

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstring>
#include <vector>

#include "pf_BuildStamp.h"

// Set to non-zero by the SIGINT/SIGTERM handler so that the main loop can exit
// and run its normal cleanup path, instead of the process having to be killed.
//
// An atomic, not a volatile std::sig_atomic_t: the flag is read by
// other threads as well as by the thread the handler interrupts, and volatile
// orders nothing across threads. A lock-free atomic may be stored from a
// signal handler; relaxed is enough, because the flag carries no data with it.
std::atomic<int> g_StopRequested{ 0 };
static_assert(std::atomic<int>::is_always_lock_free,
	"g_StopRequested is stored from a signal handler and must be lock-free");

// Signal handler. This does nothing except set the stop flag, so that it
// remains async-signal-safe.
static void pf_HandleStopSignal(int /*signalNumber*/)
{
	g_StopRequested.store(1, std::memory_order_relaxed);
}

int ACE_TMAIN(int argc, ACE_TCHAR* argv[])
{
	// `pf_OvrService --version` prints `pf_OvrService <commit>` and exits 0 before
	// the banner, the id files and any DDS or ORB argument (pf_BuildStamp.h).
	if (argc > 1 && std::strcmp(argv[1], "--version") == 0)
	{
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "pf_OvrService " << PF_BUILD_STAMP << "\n";
		    std::cout << pf_record.str();
		}
		return 0;
	}

	std::cout << "\n";
	std::cout << "***************************************\n";
	std::cout << "*  PlasticFog OverallProblem Service  *\n";
	std::cout << "***************************************\n";
	pf_Config::announce("ovr");   // this process's configuration keys, one record (pf_Config.h)
	pf_Hosting::start("ovr");   // its peak memory, clock rate and announcement rate: one record at exit (pf_Hosting.h)

	try
	{
		// Obtain relevant service IDs
		pf_ServiceId_Manager serviceIdManager;
		unsigned long long my_OverallProblem_Service_Id = 0;
		if (!serviceIdManager.readServiceId("pf_OverallProblem_Service_Id.ini", my_OverallProblem_Service_Id))
		{
			PF_FAIL_FAST_NATIVE(
				pf_ErrorCategory::Configuration,
				pf_ErrorCodes::InvalidConfiguration,
				"path=pf_OverallProblem_Service_Id.ini",
				"The OverallProblem service could not read its own service ID and cannot start.");
		}
		unsigned long long reg_Service_Id = 0;
		pf_Hosting::setService(my_OverallProblem_Service_Id);   // the exit record names this service (pf_Hosting.h)
		if (!serviceIdManager.readServiceId("pf_Register_Service_Id.ini", reg_Service_Id))
		{
			PF_FAIL_FAST_NATIVE(
				pf_ErrorCategory::Configuration,
				pf_ErrorCodes::InvalidConfiguration,
				"path=pf_Register_Service_Id.ini",
				"The OverallProblem service could not read the Register service ID and cannot start.");
		}
		unsigned long long pfDomain_Id = 0;
		if (!serviceIdManager.readServiceId("pf_Domain_Id.ini", pfDomain_Id))
		{
			PF_FAIL_FAST_NATIVE(
				pf_ErrorCategory::Configuration,
				pf_ErrorCodes::InvalidConfiguration,
				"path=pf_Domain_Id.ini",
				"The OverallProblem service could not read the DDS domain ID and cannot start.");
		}

		// PF_CHAOS is read ONCE, here, on the main thread and before the
		// participant creates the first DDS thread (pf_Chaos.h). An unknown or
		// malformed fault is refused at start rather than silently ignored.
		if (!pf_Chaos::readEnvironmentOnce())
		{
			return 1;
		}

		// Create a PlasticFog domain instance, and assign it the preconfigured ID
		// Every DDS wrapper this main makes, and the command
		// set it publishes, is adopted here at its allocation and freed by
		// teardownAndRelease() AFTER the participant's teardown, the last made
		// first. Nothing here is freed on any other path (pf_TeardownList.h).
		pf_TeardownList owned;

		pf_Domain* domain_ptr = owned.adopt(new pf_Domain);
		domain_ptr->setDomain(pfDomain_Id);

		// Create a participant for the domain
		pf_Participant* participant_ptr = owned.adopt(new pf_Participant);
		// A failed participant leaves the factory initialized.
		// Stop the factory before releasing the domain and participant wrappers.
		if (participant_ptr->setParticipant(domain_ptr, argc, argv) != 0)
		{
			pf_ExitGuard::arm(1, "overall_problem");
			pf_ExitGuard::runVendorShutdown([]() { TheServiceParticipant->shutdown(); });
			owned.releaseAll();
			return 1;
		}

		// THIS MAIN'S WAY OUT once DDS is up -- the error
		// return below as well as the normal end. The participant is deleted
		// (deleteParticipant(), never an orderly departure, on an
		// error path), the listener class's status-writer pointer is dropped,
		// and only then are the wrappers freed.
		const auto teardownAndRelease = [&](int code)
		{
			pf_TimelineStopAll();   // THE TEARDOWN: no association poller may read DDS once the participant is emptied (pf_Association.h)
			participant_ptr->deleteParticipant();
			pf_ExitGuard::arm(code, "overall_problem");
			pf_ExitGuard::runVendorShutdown([]() { TheServiceParticipant->shutdown(); });
			pf_OpService_OverallProblem_Listener::setStatusWriter(nullptr);
			pf_OpService_OverallProblem_Listener::setHandoffQueue(nullptr);
			owned.releaseAll();
		};

		// Create a topic for writing pf_Commands
		pf_Topic* pfTopic_Commands_ptr = owned.adopt(new pf_Topic);
		if (pfTopic_Commands_ptr->setTopic
		(
			participant_ptr,
			pf_Topic::pfTopicType::PF_COMMANDS
		) != 0)
		{
			teardownAndRelease(1);
			return 1;
		}

		// Create a filtered topic for reading overall problems which have
		// id = my_OverallProblem_Service_Id
		pf_Topic* topic_OverallProblem_ptr = owned.adopt(new pf_Topic);
		if (topic_OverallProblem_ptr->setTopic
		(
			participant_ptr,
			pf_Topic::pfTopicType::OVERALL_PROBLEM
		) != 0)
		{
			teardownAndRelease(1);
			return 1;
		}
		pf_FilteredTopic* topic_OverallProblem_Filtered_ptr = owned.adopt(new pf_FilteredTopic);
		string contentFilteredExpression = "recipient=" + to_string(my_OverallProblem_Service_Id);
		string cftName = "OpService_OverallProblem_Filtered";
		if (topic_OverallProblem_Filtered_ptr->setContentFilteredTopic
		(
			participant_ptr,
			topic_OverallProblem_ptr,
			contentFilteredExpression,
			cftName
		) != 0)
		{
			teardownAndRelease(1);
			return 1;
		}

		// Create a topic for writing pf_Rmp_Module's from the pf_OpService_OverallProblem_Listener
		// which it will receive indirecty from pf_OpService_OverallProblem_Reader
		pf_Topic* pfTopic_Rmp_ptr = owned.adopt(new pf_Topic);
		if (pfTopic_Rmp_ptr->setTopic
		(
			participant_ptr,
			pf_Topic::pfTopicType::RMP_MODULE
		) != 0)
		{
			teardownAndRelease(1);
			return 1;
		}

		// Create a topic for writing pf_Subprob_Module's from the pf_OpService_OverallProblem_Listener
		// which it will receive indirecty from pf_OpService_OverallProblem_Reader
		pf_Topic* pfTopic_Subprob_ptr = owned.adopt(new pf_Topic);
		if (pfTopic_Subprob_ptr->setTopic
		(
			participant_ptr,
			pf_Topic::pfTopicType::SUBPROB_MODULE
		) != 0)
		{
			teardownAndRelease(1);
			return 1;
		}

		// Create a publisher
		pf_Publisher* pfPublisher_ptr = owned.adopt(new pf_Publisher);
		if (pfPublisher_ptr->setPublisher(participant_ptr) != 0)
		{
			teardownAndRelease(1);
			return 1;
		}

		// Setup durability so that the registration command will persist
		// in case the Registration Service goes down, and then comes back up
		DDS::DataWriterQos dw_qos;
		DDS::DataWriterQos dw_priority_qos;
		pfPublisher_ptr->getPublisher()->get_default_datawriter_qos(dw_qos);
		pfPublisher_ptr->getPublisher()->get_default_datawriter_qos(dw_priority_qos);
		dw_qos.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;
		dw_priority_qos.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;

		DDS::TransportPriorityQosPolicy transportHighPriority;
		transportHighPriority.value = pf_TransportPriority();  // 0, hard-wired (pf_Config.h)
		dw_priority_qos.transport_priority = transportHighPriority;

		// Create a data writer for the registration command
		pf_Commands_Writer* pfCommands_WriterRegister_ptr = owned.adopt(new pf_Commands_Writer);
		if (pfCommands_WriterRegister_ptr->setWriter
		(
			participant_ptr,
			pfTopic_Commands_ptr,
			pfPublisher_ptr,
			dw_qos
		) != 0)
		{
			teardownAndRelease(1);
			return 1;
		}

		// Create a data writer for pf_Rmp_Module's
		//DDS::DataWriterQos dw_qos;
		//pfPublisher_ptr->getPublisher()->get_default_datawriter_qos(dw_qos);
		pf_Rmp_Writer* rmpWriter_ptr = owned.adopt(new pf_Rmp_Writer);
		if (rmpWriter_ptr->setWriter
		(
			participant_ptr,
			pfTopic_Rmp_ptr,
			pfPublisher_ptr,
			dw_priority_qos
		) != 0)
		{
			teardownAndRelease(1);
			return 1;
		}

		// Create a data writer for pf_Subprob_Module's
		pf_Subprob_Writer* subprobWriter_ptr = owned.adopt(new pf_Subprob_Writer);
		if (subprobWriter_ptr->setWriter
		(
			participant_ptr,
			pfTopic_Subprob_ptr,
			pfPublisher_ptr,
			dw_priority_qos
		) != 0)
		{
			teardownAndRelease(1);
			return 1;
		}
		// pf_Association.h: this writer's match timeline
		// (which leaves' module readers it has matched, and when). Unset: nothing.
		{
			pfMessenger::SUBPROB_MODULEDataWriter_var timelineWriter = subprobWriter_ptr->getWriter();
			pf_TimelineStart("ovr_subprob_module", my_OverallProblem_Service_Id, timelineWriter.in(), true);
		}

		// Create a subscriber
		pf_Subscriber* subscriber_ptr = owned.adopt(new pf_Subscriber);
		if (subscriber_ptr->setSubscriber(participant_ptr) != 0)
		{
			teardownAndRelease(1);
			return 1;
		}

		// Setup the data reader Quality of Service (QOS) configuration
		DDS::DataReaderQos dr_qos;
		subscriber_ptr->getSubscriber()->get_default_datareader_qos(dr_qos);
		dr_qos.reliability.kind = DDS::RELIABLE_RELIABILITY_QOS;
		dr_qos.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;

		// The samples the listener takes, handed to THIS thread,
		// which distributes each one (pf_OverallProblem_Handoff.h). Installed
		// before the DataReader exists, because a durable sample can arrive inside
		// create_datareader(); adopted, so it outlives the listener that
		// reaches it, as the Register's reply queue does.
		pf_OverallProblemHandoffQueue* handoff_ptr = owned.adopt(new pf_OverallProblemHandoffQueue);
		pf_OpService_OverallProblem_Listener::setHandoffQueue(handoff_ptr);

		// Create a data reader for pf_OverallProblem's. Note that we include rmpWriter_ptr
		// and subprobWriter_ptr here. These will be passed on to the listener
		// (pf_OpService_OverallProblem_Listener) which will use them to publish the
		// pf_Rmp_Module's and pf_Subprob_Module's after it processes a pf_OverallProblem.
		pf_OpService_OverallProblem_Reader* pfOverallProblem_Reader_ptr = owned.adopt(new pf_OpService_OverallProblem_Reader);
		// Fatal: without this reader the service can never receive an overall problem.
		if (pfOverallProblem_Reader_ptr->setReader
		(
			participant_ptr,
			topic_OverallProblem_Filtered_ptr,
			subscriber_ptr,
			rmpWriter_ptr,
			subprobWriter_ptr,
			dr_qos
		) != 0)
		{
			teardownAndRelease(1);
			return 1;
		}

		// THE ANNOUNCEMENT is the heartbeat's (pf_Heartbeat.h).
		// The ADD -- "A" my_OverallProblem_Service_Id, of type ("T") Overall Problem Service ("O") --
		// is built from it, and so is every heartbeat, which carries the same
		// fields after its "B": a Register that lost this row rebuilds it from
		// the first heartbeat it hears. The heartbeat also re-sends this ADD when
		// a restarted Register asks every registrant to announce itself again.
		pf_Heartbeat::announceAs(my_OverallProblem_Service_Id, "O", pfCommands_WriterRegister_ptr);
		pf_Command* pf_Command_Register_ptr = pf_Heartbeat::registrationCommand();
		
		// Add the pf_Command to a pf_Commands
		pf_Commands* pf_Commands_Register_ptr = owned.adopt(new pf_Commands);
		pf_Commands_Register_ptr->addCommand(pf_Command_Register_ptr);
		pf_Commands_Register_ptr->setRecipient(reg_Service_Id);

		// Publish the pf_Commands. It will be received by the Register Service
		// Ruling P4 producer P3: the NACK channel. Created BEFORE the
		// registration publish so that a submission arriving immediately after
		// registration can still be rejected as data rather than as silence.
		pf_ServiceStatus_Writer* statusWriter_ptr = owned.adopt(new pf_ServiceStatus_Writer);
		// Fatal: every answer this service owes -- a refusal, an update's "distributed" -- goes out on this writer.
		// A distributor that registered without it would take submissions and updates and answer none of them.
		bool statusWriterSetUp = (statusWriter_ptr->setWriter(participant_ptr, pfPublisher_ptr) == 0);
		if (pf_Chaos::instance().fail_channel_setup)   // test-only: the setup reads as failed
		{
			pf_Chaos::applied("fail_channel_setup", 0UL);
			statusWriterSetUp = false;
		}
		if (!statusWriterSetUp)
		{
			PF_LOG_ERROR_NATIVE(
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportEntityCreationFailed,
				"service_id=" << my_OverallProblem_Service_Id,
				"The OverallProblem service could not set up its status writer, so it could answer no submission "
				"and no update; it does not register.");
			teardownAndRelease(1);
			return 1;
		}
		pf_OpService_OverallProblem_Listener::setStatusWriter(statusWriter_ptr);

		pf_Commands_Register_ptr->publish(pfCommands_WriterRegister_ptr->getWriter());

		// Publish liveness from here on. The registry row exists, so the
		// first heartbeat has something to address. The existing registration
		// writer is reused: no new DDS entity is created.
		pf_Heartbeat heartbeat;
		heartbeat.start(pfCommands_WriterRegister_ptr, reg_Service_Id, my_OverallProblem_Service_Id, &g_StopRequested);

		// Install signal handlers so that SIGINT/SIGTERM stop this service
		// through its normal cleanup path rather than requiring kill -9.
		std::signal(SIGINT, pf_HandleStopSignal);
		std::signal(SIGTERM, pf_HandleStopSignal);
		// THE TEARDOWN: a write to a connection its peer has closed is an error the transport handles, never the end of
		// this process. Under the repository TAO's ORB ignores SIGPIPE for the whole process; under RTPS discovery there is
		// no ORB, and a service that wrote to a peer which had closed first ended with status 141 after its answer.
		std::signal(SIGPIPE, SIG_IGN);

		// Serve until a signal arrives. The DDS listener only takes each
		// overall problem and queues it; this thread distributes them, oldest
		// first, one to its end before the next -- reconstructs the graph,
		// publishes every module and every NACK -- so no OpenDDS thread ever
		// writes from inside a listener. The wait returns as soon as a sample
		// is queued; its 200 ms bound is how promptly a signal is noticed. It
		// does not block on cin, which would make the service unusable with a
		// closed or redirected stdin.
		while (!g_StopRequested.load(std::memory_order_relaxed))
		{
			const std::vector<pfMessenger::OVERALL_PROBLEM> samples =
				handoff_ptr->waitAndTakeAll(std::chrono::milliseconds(200));
			for (const pfMessenger::OVERALL_PROBLEM& sample : samples)
			{
				pf_OpService_OverallProblem_Listener::distribute(sample, rmpWriter_ptr, subprobWriter_ptr);
			}
		}

		std::cout << "\nShutting down on signal...\n";
		pf_Hosting::exitRecord();   // its hosting record at this point: a teardown that ends the process early must not lose it (pf_Hosting.h)

		// Joined BEFORE the participant goes away: the heartbeat thread
		// publishes through a writer this participant owns.
		heartbeat.stop();

		teardownAndRelease(0);
		return 0;
	}
	catch (const CORBA::Exception& e)
	{
		e._tao_print_exception("Exception caught in ACE_TMAIN():");
		// The participant, its readers and
		// their listeners are still alive here -- the unwind to this block
		// passed the teardown list, which frees nothing on that path -- so a
		// return would run the static destructors beside live OpenDDS threads
		// and abort (measured), losing this code. The process is
		// already failing and its supervisor reads only the code: exit with it
		// at once, before any static destructor runs.
		::pf_error_detail::terminateImmediately(1);
	}
	// A std::exception, or anything else, would
	// escape main to std::terminate (exit 134, a core). The same fail-fast as
	// the CORBA catch above, for the same reason: one line, then exit with 1.
	catch (const std::exception& e)
	{
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cerr);
		    pf_record << "ERROR: Standard exception caught in ACE_TMAIN(): " << e.what() << "\n";
		    std::cerr << pf_record.str();
		}
		::pf_error_detail::terminateImmediately(1);
	}
	catch (...)
	{
		std::cerr << "ERROR: Unknown exception caught in ACE_TMAIN().\n";
		::pf_error_detail::terminateImmediately(1);
	}
}

#endif
