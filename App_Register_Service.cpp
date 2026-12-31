//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

/*

This service registers assigns itself the pre-allocated ID found in
pf_Register_Service_Id.ini. Other services also know this ID and are
able to register themselves by sending a REGISTER command where the
recipient is that ID.

This service initializes the standard DDS entities, and then creates
a pf_RegService_Commands_Reader. This, in turn, creates a
pf_RegService_Commands_Listener which handles the commands that are sent
to this Register Service. These commands include REGISTER and REQUEST.

A REGISTER command is sent whenever any of the following services start up:
RMP Service, Subproblem Service, and Overall Problem Service. This
command instructs the Register Service to register the submitted service
in the pf_InfoRepo.

A REQUEST command is sent by the app. It specifies the services it needs.
The Register Service then fulfills the request and sends the IDs of the
required services back to the app (via a UTILIZE command).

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
#include "pf_Chaos.h"
#include "pf_Globals.h"
#include "pf_Error.h"
#include "pf_Commands.h"
#include "pf_Commands_Writer.h"
#include "pf_Domain.h"
#include "pf_Config.h"        // the configuration keys of this process
#include "pf_Hosting.h"    // this process's peak memory, clock rate and announcement rate
#include "pf_OneshotWait.h"   // the one-shot sample rule: the registry's reader names itself
#include "pf_FilteredTopic.h"
#include "pf_Participant.h"
#include "pf_Publisher.h"
#include "pf_RegService_Commands_Reader.h"
#include "pf_ServiceId_Manager.h"
#include "pf_Subscriber.h"
#include "pf_TeardownList.h"
#include "pf_Topic.h"

#if App_Register_Service == 1

#include <atomic>
#include <csignal>
#include <cstring>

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
	// `pf_RegService --version` prints `pf_RegService <commit>` and exits 0 before
	// the banner, the id files and any DDS or ORB argument (pf_BuildStamp.h).
	if (argc > 1 && std::strcmp(argv[1], "--version") == 0)
	{
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "pf_RegService " << PF_BUILD_STAMP << "\n";
		    std::cout << pf_record.str();
		}
		return 0;
	}

	std::cout << "\n";
	std::cout << "*********************************\n";
	std::cout << "*  PlasticFog Register Service  *\n";
	std::cout << "*********************************\n";
	pf_Config::announce("reg");   // this process's configuration keys, one record (pf_Config.h)
	pf_Hosting::start("reg");   // its peak memory, clock rate and announcement rate: one record at exit (pf_Hosting.h)

	try
	{
		// Obtain relevant service IDs
		pf_ServiceId_Manager serviceIdManager;
		unsigned long long register_Service_Id = 0;
		if (!serviceIdManager.readServiceId("pf_Register_Service_Id.ini", register_Service_Id))
		{
			PF_FAIL_FAST_NATIVE(
				pf_ErrorCategory::Configuration,
				pf_ErrorCodes::InvalidConfiguration,
				"path=pf_Register_Service_Id.ini",
				"The Register service could not read its own service ID and cannot start.");
		}
		unsigned long long pfDomain_Id = 0;
		if (!serviceIdManager.readServiceId("pf_Domain_Id.ini", pfDomain_Id))
		{
			PF_FAIL_FAST_NATIVE(
				pf_ErrorCategory::Configuration,
				pf_ErrorCodes::InvalidConfiguration,
				"path=pf_Domain_Id.ini",
				"The Register service could not read the DDS domain ID and cannot start.");
		}

		// PF_CHAOS is read ONCE, here, on the main thread and before the
		// participant creates the first DDS thread (pf_Chaos.h). An unknown or
		// malformed fault is refused at start rather than silently ignored.
		if (!pf_Chaos::readEnvironmentOnce())
		{
			return 1;
		}

		// Create a PlasticFog domain instance, and assign it the preconfigured ID
		// Every DDS wrapper this main makes, and the reply
		// queue the commands listener posts to, is adopted here at its
		// allocation and freed by teardownAndRelease() AFTER the participant's
		// teardown, the last made first. Nothing here is freed on any other
		// path (pf_TeardownList.h).
		pf_TeardownList owned;

		pf_Domain* domain_ptr = owned.adopt(new pf_Domain);
		domain_ptr->setDomain(pfDomain_Id);

		// Create a participant for the domain
		pf_Participant* pfParticipant_ptr = owned.adopt(new pf_Participant);
		// A failed participant leaves the factory initialized.
		// Stop the factory before releasing the domain and participant wrappers.
		if (pfParticipant_ptr->setParticipant(domain_ptr, argc, argv) != 0)
		{
			pf_ExitGuard::arm(1, "register");
			pf_ExitGuard::runVendorShutdown([]() { TheServiceParticipant->shutdown(); });
			owned.releaseAll();
			return 1;
		}

		// THIS MAIN'S WAY OUT once DDS is up -- the error
		// return below as well as the normal end. The participant is deleted
		// (deleteParticipant(), never an orderly departure, on an
		// error path), and with its reader the commands listener, which frees
		// the services repository it keeps; only then are the wrappers and the
		// reply queue freed.
		const auto teardownAndRelease = [&](int code)
		{
			pfParticipant_ptr->deleteParticipant();
			pf_ExitGuard::arm(code, "register");
			pf_ExitGuard::runVendorShutdown([]() { TheServiceParticipant->shutdown(); });
			owned.releaseAll();
		};

		// Create a topic that will be used for writing pf_Commands
		pf_Topic* pfTopic_Commands_ptr = owned.adopt(new pf_Topic);
		if (pfTopic_Commands_ptr->setTopic
		(
			pfParticipant_ptr,
			pf_Topic::pfTopicType::PF_COMMANDS
		) != 0)
		{
			teardownAndRelease(1);
			return 1;
		}

		// Create a filtered topic (based on pfTopic_Commands_ptr)
		// for reading commands which have recipient = register_Service_Id
		pf_FilteredTopic* pfTopic_Commands_Filtered_ptr = owned.adopt(new pf_FilteredTopic);
		string contentFilteredExpression = "recipient=" + to_string(register_Service_Id);
		string cftName = "RegService_Commands_Filtered";
		if (pfTopic_Commands_Filtered_ptr->setContentFilteredTopic
		(
			pfParticipant_ptr,
			pfTopic_Commands_ptr,
			contentFilteredExpression.c_str(),
			cftName.c_str()
		) != 0)
		{
			teardownAndRelease(1);
			return 1;
		}

		// Create a publisher.
		pf_Publisher* pfPublisher_ptr = owned.adopt(new pf_Publisher);
		if (pfPublisher_ptr->setPublisher(pfParticipant_ptr) != 0)
		{
			teardownAndRelease(1);
			return 1;
		}

		// Create a data writer for pf_Commands which will be used to
		// publish UTILIZE commands when returning service IDs to the app
		DDS::DataWriterQos pf_Commands_Writer_qos;
		pf_Commands_Writer* pfCommands_Writer_ptr = owned.adopt(new pf_Commands_Writer);
		pfPublisher_ptr->getPublisher()->get_default_datawriter_qos(pf_Commands_Writer_qos);
		pf_Commands_Writer_qos.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;
		if (pfCommands_Writer_ptr->setWriter
		(
			pfParticipant_ptr,
			pfTopic_Commands_ptr,
			pfPublisher_ptr,
			pf_Commands_Writer_qos
		) != 0)
		{
			teardownAndRelease(1);
			return 1;
		}

		// Create a subscriber
		pf_Subscriber* pfSubscriber_ptr = owned.adopt(new pf_Subscriber);
		if (pfSubscriber_ptr->setSubscriber(pfParticipant_ptr) != 0)
		{
			teardownAndRelease(1);
			return 1;
		}

		// Configure a reliable transport for the pf_Commands reader
		DDS::DataReaderQos dr_qos;
		pfSubscriber_ptr->getSubscriber()->get_default_datareader_qos(dr_qos);
		// Must configure a reliable transport (which is not the default for OpenDDS data readers)
		dr_qos.reliability.kind = DDS::RELIABLE_RELIABILITY_QOS;
		dr_qos.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;
		// THE ONE-SHOT SAMPLE RULE (pf_OneshotWait.h): this reader names itself in USER_DATA -- the same text as its
		// filter, "recipient=<id>" -- so a registrant's ADD can wait for it by name. Always.
		{
			pf_SetUserData(dr_qos, contentFilteredExpression);
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_ONESHOT_WAIT event=reader_named reader=registry user_data=\"" << contentFilteredExpression << "\"\n";
			    std::cout << pf_record.str();
			}
			std::cout.flush();
		}

		// The UTILIZE replies the listener owes, which this thread publishes
		// (pf_UtilizeReplyQueue: never publish from a listener). It lives as
		// long as the process, as the pf_Commands_Writer it replaces in the
		// listener does: an early return or an exception below leaves this
		// scope while the DataReader and its listener are still up, so a local
		// here could be destroyed under a listener that still reaches it.
		// Freeing it belongs with the DDS teardown.
		pf_UtilizeReplyQueue* replyQueue_ptr = owned.adopt(new pf_UtilizeReplyQueue);

		// Create a data reader for pf_Commands that are published to this service.
		// The data reader, in turn, will set up a listener that handles those commands.
		pf_RegService_Commands_Reader* pfCommands_Reader_ptr = owned.adopt(new pf_RegService_Commands_Reader);
		// Fatal: without this reader the Register service can never hear a command.
		if (pfCommands_Reader_ptr->setReader
		(
			pfParticipant_ptr,
			pfTopic_Commands_Filtered_ptr,
			pfSubscriber_ptr,
			replyQueue_ptr,
			dr_qos
		) != 0)
		{
			teardownAndRelease(1);
			return 1;
		}

		// ASK EVERY REGISTRANT TO ANNOUNCE ITSELF, once, at
		// startup. This service cannot tell a first start from a restart -- its
		// database is recreated either way -- so it always asks: ONE cmd_REGISTER
		// on PF_COMMANDS to recipient 0, which is no service's id, whose option
		// "W" is this Register's id. Each registrant's heartbeat reads recipient 0
		// and answers with its ADD -- except to the first Register it hears from,
		// the one its own ADD went to, which holds its row already (told
		// apart by the DDS publication that sent the request, never by two hosts'
		// clocks; a restarted Register is a new writer, and is answered;
		// pf_Heartbeat.h, pf_ReannounceGate.h). The writer is durable, so a
		// registrant whose reader matches late still hears the reannounce
		// request. Published here, on main, never from the listener.
		{
			pf_Command* reannounceRequest_ptr = new (pf_Command);
			reannounceRequest_ptr->setCmd(pfCmd_ns::cmd_REGISTER);
			reannounceRequest_ptr->addCmdOption("W", to_string(register_Service_Id));
			pf_Commands reannounceRequest;
			reannounceRequest.addCommand(reannounceRequest_ptr);
			reannounceRequest.setRecipient(0ULL);
			const int returnCode = reannounceRequest.publish(pfCommands_Writer_ptr->getWriter());
			PF_LOG_INFO_NATIVE(
				pf_ErrorCategory::State,
				pf_ErrorCodes::RegistryReannounceRequested,
				"register_service_id=" << register_Service_Id << "; recipient=0; return_code=" << returnCode,
				"The Register asked every registrant to announce itself again.");
		}

		// Install signal handlers so that SIGINT/SIGTERM stop this service
		// through its normal cleanup path rather than requiring kill -9.
		std::signal(SIGINT, pf_HandleStopSignal);
		std::signal(SIGTERM, pf_HandleStopSignal);
		// THE TEARDOWN: a write to a connection its peer has closed is an error the transport handles, never the end of
		// this process. Under the repository TAO's ORB ignores SIGPIPE for the whole process; under RTPS discovery there is
		// no ORB, and a service that wrote to a peer which had closed first ended with status 141 after its answer.
		std::signal(SIGPIPE, SIG_IGN);

		// Serve until a signal arrives. The DDS listener handles every command,
		// and answers a REQUEST by queueing its UTILIZE reply; this thread
		// publishes those replies, in the order queued, so no OpenDDS thread
		// ever writes from inside a listener. The wait returns
		// as soon as a reply is queued; its 200 ms bound is how promptly a
		// signal is noticed. It does not block on cin, which would make the
		// service unusable with a closed or redirected stdin.
		//
		// A reply is this service's until its publish succeeded (pf_ReplyOutbox): one whose publish failed -- no
		// reader matched within the wait, a write the transport refused -- is offered again on the next pass, and
		// one given up after its attempts is named in a record, so a requester left without its answer is on record.
		pf_ReplyOutbox<std::unique_ptr<pf_Commands> > outbox;
		while (!g_StopRequested.load(std::memory_order_relaxed))
		{
			std::vector<pf_UtilizeReply> replies =
				replyQueue_ptr->waitAndTakeAll(std::chrono::milliseconds(200));
			for (pf_UtilizeReply& reply : replies)
			{
				std::unique_ptr<pf_Commands> utilize(new pf_Commands);
				utilize->setRecipient(reply.recipient);
				utilize->addCommand(reply.utilize.release());
				outbox.add(reply.recipient, std::move(utilize));
			}
			outbox.drain(
				[&](unsigned long long, std::unique_ptr<pf_Commands>& utilize) -> bool
				{
					return utilize->publish(pfCommands_Writer_ptr->getWriter()) == 0;
				},
				[&](unsigned long long recipient, unsigned attempts)
				{
					PF_LOG_ERROR_NATIVE(
						pf_ErrorCategory::Transport,
						pf_ErrorCodes::TransportWriteFailed,
						"operation=lookup_reply; recipient=" << recipient << "; attempts=" << attempts,
						"A lookup reply could not be published and was given up; its requester has no answer from this Register.");
				});
		}

		std::cout << "\nShutting down on signal...\n";
		pf_Hosting::exitRecord();   // its hosting record at this point: a teardown that ends the process early must not lose it (pf_Hosting.h)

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
