//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_ServiceDeparture.h"
#include "pf_ExitGuard.h"
#include "pf_Clock.h"
#include "pf_Association.h"   // the transport's association helpers: match timelines, child restart requests, the reduced-cost counters
#include "pf_Config.h"     // the configuration keys of this process, and the rules with no key
#include "pf_Hosting.h"    // this process's peak memory, clock rate and announcement rate
#include "pf_Chaos.h"
#include "pf_Globals.h"
#include "pf_Error.h"
#if App_Subprob_Service == 1

// the LEAF process's own PF_HOOK_SETTINGS line.
#include "pf_LeafGates.h"
#include "pf_TestFault.h"   // the fault hooks' gate line

#include <sstream>
#include <atomic>
#include <csignal>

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

// Adaptive Communications Environment (ACE) includes
#include <ace/Log_Msg.h>

// OpenDDS includes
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
#include "pf_Commands_Writer.h"
#include "pf_Heartbeat.h"
#include "pf_ServiceStatus_Writer.h"
#include "pf_SubprobSolution_Writer.h"
#include "pf_Constructs_Courier.h"
#include "pf_Domain.h"
#include "pf_FilteredTopic.h"
#include "pf_Participant.h"
#include "pf_ReducedCosts_Reader.h"
#include "pf_MatchProbes.h"   // the writer's match walk and its probe, recreate and repair hooks
#include <chrono>
#include "pf_Publisher.h"
#include "pf_SubprobEventQueue.h"
// The child's half of the resource-directed pair.
#include "pf_ResourceAllocation_Reader.h"
#include "pf_ResourceResponse_Writer.h"

#include "pf_SubprobService_Solver_Manager.h"
#include "pf_SubprobService_Subprob_Reader.h"
#include "pf_Control_Commands_Reader.h"
#include "pf_ServiceId_Manager.h"
#include "pf_StopWait.h"
#include "pf_Subscriber.h"
#include "pf_TeardownList.h"
#include "pf_Topic.h"
#include "pf_Utilize_Subprob.h"
#include "pf_ZimplSeam.h"
#include <cstring>

#include "pf_BuildStamp.h"

int ACE_TMAIN(int argc, ACE_TCHAR* argv[])
{
	// `pf_SubService --version` prints `pf_SubService <commit>` and exits 0 before
	// the banner, the id files and any DDS or ORB argument (pf_BuildStamp.h).
	if (argc > 1 && std::strcmp(argv[1], "--version") == 0)
	{
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "pf_SubService " << PF_BUILD_STAMP << "\n";
		    std::cout << pf_record.str();
		}
		return 0;
	}

	std::cout << "\n";
	std::cout << "********************************\n";
	std::cout << "*  PlasticFog Subprob Service  *\n";
	std::cout << "********************************\n";
	pf_Config::announce("sub");   // this process's configuration keys, one record (pf_Config.h)
	pf_Hosting::start("sub");   // its peak memory, clock rate and announcement rate: one record at exit (pf_Hosting.h)

	// THE LEAF'S OWN LINE. One grep for PF_HOOK_SETTINGS over a run's
	// streams must name every switch the run set, and the master's line names only
	// the MASTER-side ones -- it is composed in the master's process out
	// of accessors the leaf's engine does not export, so part I's
	// PF_TEST_HIGHS_PERSIST appeared on no gates line anywhere. This announces
	// the LEAF-side switches, once per process, prefixed `side=leaf`. With
	// every leaf-side switch unset it prints nothing at all, which is what the
	// gate proof requires.
	pf_AnnounceLeafGates();
	// pf_TestFault.h: a run under a fault hook says so in every process. Nothing with every hook unset.
	if (pf_TestFaultAny())
	{
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_TEST_FAULT gate fault=" << pf_TestFaultTag() << " amount=" << pf_TestFaultAmount()
			<< " pick=" << pf_TestFaultPick() << " process=subprob_service malformed="
			<< (pf_TestFaultMalformed().empty() ? std::string("-") : pf_TestFaultMalformed()) << "\n";
		    std::cout << pf_record.str();
		}
		std::cout.flush();
	}

	try
	{
		//=====================================
		// Setup basic DDS constructs
		//=====================================

		// Obtain the relevant IDs
		pf_ServiceId_Manager serviceIdManager;
		unsigned long long thisService_id = 0;
		if (!serviceIdManager.readServiceId("pf_Subprob_Service_Id.ini", thisService_id))
		{
			PF_FAIL_FAST_NATIVE(
				pf_ErrorCategory::Configuration,
				pf_ErrorCodes::InvalidConfiguration,
				"path=pf_Subprob_Service_Id.ini",
				"The Subprob service could not read its own service ID and cannot start.");
		}
		// TBD: Remove this when ready...
		//serviceIdManager.setServiceId("pf_Subprob_Service_Id.ini", thisService_id + 1);
		unsigned long long regService_id = 0;
		pf_Hosting::setService(thisService_id);   // the exit record names this service (pf_Hosting.h)
		if (!serviceIdManager.readServiceId("pf_Register_Service_Id.ini", regService_id))
		{
			PF_FAIL_FAST_NATIVE(
				pf_ErrorCategory::Configuration,
				pf_ErrorCodes::InvalidConfiguration,
				"path=pf_Register_Service_Id.ini",
				"The Subprob service could not read the Register service ID and cannot start.");
		}
		unsigned long long domain_id = 0;
		if (!serviceIdManager.readServiceId("pf_Domain_Id.ini", domain_id))
		{
			PF_FAIL_FAST_NATIVE(
				pf_ErrorCategory::Configuration,
				pf_ErrorCodes::InvalidConfiguration,
				"path=pf_Domain_Id.ini",
				"The Subprob service could not read the DDS domain ID and cannot start.");
		}

		// Every DDS wrapper this main makes, and the command
		// set it publishes, is adopted here at its allocation and freed by
		// teardownAndRelease() AFTER the participant's teardown, the last made
		// first. Nothing here is freed on any other path (pf_TeardownList.h).
		pf_TeardownList owned;

		// Create a pf_Constructs_Courier which is used to transport
		// DDS variables and structs from the main app to various class methods.
		pf_Constructs_Courier* constructsCourier_ptr = new pf_Constructs_Courier;

		// Create a PlasticFog domain instance, and assign the preconfigured ID to it
		pf_Domain* domain_ptr = owned.adopt(new pf_Domain);
		domain_ptr->setDomain(domain_id);
		constructsCourier_ptr->setDomain(domain_ptr);

		// PF_CHAOS is read ONCE, here, on the main thread and before the
		// participant creates the first DDS thread (pf_Chaos.h). An unknown or
		// malformed fault is refused at start rather than silently ignored.
		if (!pf_Chaos::readEnvironmentOnce())
		{
			return 1;
		}

		// std::cout's route to the real stdout, for the in-process
		// Zimpl compile, is installed HERE, before the participant creates the
		// first DDS thread, and never swapped again (see pf_ZimplSeam.h).
		pf_ZimplSeam::installForeignStdoutGuard();

		// Create a participant for the domain, using the command line arguments 
		// which specify the IP address and port number of the DDS InfoRepo.
		// Each network node must know the address of the InfoRepo in order to 
		// communicate with other nodes over the IoT network.
		pf_Participant* participant_ptr = owned.adopt(new pf_Participant);
		// A failed participant leaves the factory initialized.
		// Stop the factory before releasing the domain and participant wrappers.
		if (participant_ptr->setParticipant(domain_ptr, argc, argv) != 0)
		{
			pf_ExitGuard::arm(1, "subproblem");
			pf_ExitGuard::runVendorShutdown([]() { TheServiceParticipant->shutdown(); });
			owned.releaseAll();
			return 1;
		}
		constructsCourier_ptr->setParticipant(participant_ptr);

		// the way out of a failed setup step below: the participant torn down, the factory stopped, the wrappers freed
		const auto teardownSetup = [&](int code)
		{
			participant_ptr->deleteParticipant();
			pf_ExitGuard::arm(code, "subproblem");
			pf_ExitGuard::runVendorShutdown([]() { TheServiceParticipant->shutdown(); });
			owned.releaseAll();
		};

		//=====================================
		// Setup topics
		//=====================================

		// Create a topic for writing PF_COMMANDS which will be used
		// to register this Subprob Service
		pf_Topic* topic_Commands_ptr = owned.adopt(new pf_Topic);
		if (topic_Commands_ptr->setTopic
		(
			participant_ptr,
			pf_Topic::pfTopicType::PF_COMMANDS
		) != 0)
		{
			teardownSetup(1);
			return 1;
		}

		// Future extension to support Subprob commands, e.g. update, reboot, ping, etc.
		// Create a filtered topic for reading commands which have
		// recipient = thisService_id
		pf_FilteredTopic* topic_CommandsFiltered_ptr = owned.adopt(new pf_FilteredTopic);
		string contentFilteredExpression = "recipient=" + to_string(thisService_id);
		string cftName = "SubprobService_Commands_Filtered";
		if (topic_CommandsFiltered_ptr->setContentFilteredTopic
		(
			participant_ptr,
			topic_Commands_ptr,
			contentFilteredExpression,
			cftName
		) != 0)
		{
			teardownSetup(1);
			return 1;
		}

		// Create a filtered topic for reading pf_Subprob_Module's which have
		// recipient = thisService_id
		pf_Topic* topic_Subprob_ptr = owned.adopt(new pf_Topic);
		if (topic_Subprob_ptr->setTopic
		(
			participant_ptr,
			pf_Topic::pfTopicType::SUBPROB_MODULE
		) != 0)
		{
			teardownSetup(1);
			return 1;
		}
		pf_FilteredTopic* topic_SubprobFiltered_ptr = owned.adopt(new pf_FilteredTopic);
		string contentFilteredExpressionSubprob = "recipient=" + to_string(thisService_id);
		string cftNameSubprob = "SubprobService_Subprob_Filtered";
		if (topic_SubprobFiltered_ptr->setContentFilteredTopic
		(
			participant_ptr,
			topic_Subprob_ptr,
			contentFilteredExpressionSubprob,
			cftNameSubprob
		) != 0)
		{
			teardownSetup(1);
			return 1;
		}

		// Create a topic for publishing the subproblem solution (a column proposal)
		// back to the RMP. The publish happens on the service event
		// loop, in pf_SubprobService_Solver_Manager::actionPackageSubprobSolutionForRmp():
		// the reduced-cost arrival is turned into an event by pf_ReducedCosts_Listener
		// and the loop, not the listener thread, does the solve and the publish.
		pf_Topic* topic_SubprobSolution_ptr = owned.adopt(new pf_Topic);
		if (topic_SubprobSolution_ptr->setTopic
		(
			participant_ptr,
			pf_Topic::pfTopicType::SUBPROB_SOLUTION
		) != 0)
		{
			teardownSetup(1);
			return 1;
		}

		constructsCourier_ptr->addTopicByType
		(
			std::make_pair
			(
				pf_Topic::pfTopicType::SUBPROB_SOLUTION,
				topic_SubprobSolution_ptr
			)
		);

		// Setup a filtered topic for the pf_ReducedCosts_Reader so that it subscribes
		// to REDUCED_COSTS messages with subprobServiceId=<this_subprob_service_id>
		pf_Topic* topic_ReducedCosts_ptr = owned.adopt(new pf_Topic);
		if (topic_ReducedCosts_ptr->setTopic
		(
			participant_ptr,
			pf_Topic::pfTopicType::REDUCED_COSTS
		) != 0)
		{
			teardownSetup(1);
			return 1;
		}
		pf_FilteredTopic* topic_ReducedCostsFiltered_ptr = owned.adopt(new pf_FilteredTopic);
		string contentFilteredExpressionReducedCosts = "subprobServiceId=" + to_string(thisService_id);
		string cftNameReducedCostsFiltered = "Topic_ReducedCosts_Filtered";
		if (topic_ReducedCostsFiltered_ptr->setContentFilteredTopic
		(
			participant_ptr,
			topic_ReducedCosts_ptr,
			contentFilteredExpressionReducedCosts,
			cftNameReducedCostsFiltered
		) != 0)
		{
			teardownSetup(1);
			return 1;
		}

		//=====================================
		// Setup publisher and data writers
		//=====================================

		// Create a publisher
		pf_Publisher* publisher_ptr = owned.adopt(new pf_Publisher);
		if (publisher_ptr->setPublisher(participant_ptr) != 0)
		{
			teardownSetup(1);
			return 1;
		}
		constructsCourier_ptr->setPublisher(publisher_ptr);

		// Setup durability so that the registration command will persist
		// as long as this Subprob Service is running. Thus, if the Registration 
		// Service goes down, and then comes back up, it can re-read
		// the registration command, assuming this service is still running.
		DDS::DataWriterQos dw_qos_registration;
		publisher_ptr->getPublisher()->get_default_datawriter_qos(dw_qos_registration);
		dw_qos_registration.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;

		// Create a data writer to publish the cmd_REGISTER
		pf_Commands_Writer* commandsWriter_ptr = owned.adopt(new pf_Commands_Writer);
		if (commandsWriter_ptr->setWriter
		(
			participant_ptr,
			topic_Commands_ptr,
			publisher_ptr,
			dw_qos_registration
		) != 0)
		{
			teardownSetup(1);
			return 1;
		}
		
		// The quality of service for publishing pf_SubprobSolution.
		// TRANSPORT PRIORITY IS 0, AND NOT OPTIONAL (pf_Config.h,
		// pf_TransportPriority()): OpenDDS's RTPS discovery advertises
		// every remote publication at priority 0 while its TCP transport
		// keys a link by priority, so a writer at any other priority never
		// completes an association under RTPS discovery with TCP data, and
		// under the repository priority 63 is where the permanent
		// parent-and-child pair miss shows (5 of 20 stand-ups; 0 of
		// 30 at priority 0).
		DDS::DataWriterQos dw_qos_priority;
		publisher_ptr->getPublisher()->get_default_datawriter_qos(dw_qos_priority);
		dw_qos_priority.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;
		DDS::TransportPriorityQosPolicy transportHighPriority;
		transportHighPriority.value = pf_TransportPriority();  // 0, hard-wired (pf_Config.h)
		dw_qos_priority.transport_priority = transportHighPriority;

		// The RMP prices every block in one batch, so several subproblem
		// services answer concurrently and this writer's replies arrive at the
		// RMP as a burst. The inherited KEEP_LAST(1) history would let a second
		// reply silently replace a first that has not been delivered yet, which
		// on a request/reply channel is an undetectable lost reply. KEEP_LAST
		// at a depth well above the number of replies that can be outstanding
		// on one instance keeps that protection.
		//
		// Not KEEP_ALL. TRANSIENT_LOCAL
		// retains DELIVERED samples as durable history up to the HISTORY
		// depth; under KEEP_ALL that depth is unbounded, so an acknowledged
		// sample would never be released and max_samples_per_instance would stop
		// being back-pressure on undelivered samples and become a LIFETIME
		// WRITE BUDGET per (master, child) instance: the 65th write to an
		// instance would block for max_blocking_time (100 ms) and fail with
		// RETCODE_TIMEOUT however fast the DataReader drains. KEEP_LAST(16)
		// releases the oldest DELIVERED sample at depth, so no budget
		// accumulates. 16 is 8x the protocol's maximum outstanding exchanges
		// per instance (one request, re-published at most retryCount=1 more
		// times with identical content), so an UNDELIVERED sample can never
		// be evicted; and depth 16 <= max_samples_per_instance keeps the DDS
		// QoS consistent.
		dw_qos_priority.history.kind = DDS::KEEP_LAST_HISTORY_QOS;
		dw_qos_priority.history.depth = 16;
		dw_qos_priority.resource_limits.max_samples_per_instance = 64;
		// Liveliness on the pricing request/reply pair.
		//
		// AUTOMATIC means the DDS middleware asserts liveliness on this
		// participant's behalf, so a peer whose PROCESS dies is detected without
		// the application having to remember to send a keepalive. That is the
		// failure mode this pair actually has: a subproblem service killed
		// mid-solve simply stops answering, and without liveliness the only
		// evidence would be the RMP's own reply timeout firing well afterwards.
		//
		// Offered lease 5s, against a requested lease of 15s on the DataReaders.
		// OFFERED <= REQUESTED is the QoS compatibility rule, so this pairing is
		// compatible; inverting it would make the DataReader incompatible and NO
		// samples would flow at all.
		dw_qos_priority.liveliness.kind = DDS::AUTOMATIC_LIVELINESS_QOS;
		dw_qos_priority.liveliness.lease_duration.sec = 5;
		dw_qos_priority.liveliness.lease_duration.nanosec = 0;

		// Create a data writer for pf_SubprobSolution
		pf_SubprobSolution_Writer* subprobSolutionWriter_ptr = owned.adopt(new pf_SubprobSolution_Writer);
		if (subprobSolutionWriter_ptr->setWriter
		(
			participant_ptr,
			topic_SubprobSolution_ptr,
			publisher_ptr,
			dw_qos_priority
		) != 0)
		{
			teardownSetup(1);
			return 1;
		}
		constructsCourier_ptr->setSubprobSolutionWriter(subprobSolutionWriter_ptr);

		//=====================================
		// Setup subscribers
		//=====================================

		// Create a subscriber
		pf_Subscriber* subscriber_ptr = owned.adopt(new pf_Subscriber);
		if (subscriber_ptr->setSubscriber(participant_ptr) != 0)
		{
			teardownSetup(1);
			return 1;
		}
		constructsCourier_ptr->setSubscriber(subscriber_ptr);

		// Create a separate subscriber to be used for REDUCED_COSTS data readers
		pf_Subscriber* subscriberReducedCosts_ptr = owned.adopt(new pf_Subscriber);
		if (subscriberReducedCosts_ptr->setSubscriber(participant_ptr) != 0)
		{
			teardownSetup(1);
			return 1;
		}

		//========================================
		// Setup "utilize" coordination mechansims
		//========================================

		// Create a pf_Utilize_ReducedCosts which will be used capture
		// prices received from the RMP, and to coordinate the 
		// usage of those prices.
		//
		// Main owns it, as a shared_ptr, and the REDUCED_COSTS
		// listener reaches it through the courier's pf_Shared slot, stored here
		// before the DataReader exists. teardownAndRelease() is this main's way out
		// from here on: the participant deleted (and with it the DataReader, so no
		// callback is in flight), then null stored into the slot and main's
		// reference dropped, which frees it.
		std::shared_ptr<pf_Utilize_ReducedCosts> utilizeReducedCosts_ptr =
			std::make_shared<pf_Utilize_ReducedCosts>();
		constructsCourier_ptr->setUtilizeReducedCosts(utilizeReducedCosts_ptr);
		const auto teardownAndRelease = [&](int code)
		{
			participant_ptr->deleteParticipant();
			pf_ExitGuard::arm(code, "subproblem");
			pf_ExitGuard::runVendorShutdown([]() { TheServiceParticipant->shutdown(); });
			constructsCourier_ptr->setUtilizeReducedCosts(nullptr);
			utilizeReducedCosts_ptr.reset();
			// The wrappers, as no entity is left for
			// them to reference. The courier and the manager keep their (by then
			// dangling, never again read) pointers to them; nothing runs after.
			owned.releaseAll();
		};

		// Create a pf_Utilize_Subprob which will be used when waiting for
		// m_ready flag to become true after a pf_Subprob_Module is received.
		pf_Utilize_Subprob* utilizeSubprob_ptr = new pf_Utilize_Subprob;
		constructsCourier_ptr->setUtilizeSubprob(utilizeSubprob_ptr);

		//========================================
		// Setup the service event queue
		//========================================

		// Both DDS listeners hand work to this queue and return; the main loop
		// below is the only thread that runs manage(), the SYMPHONY solve, or
		// the pf_SubprobSolution reply publish. Created before the DataReaders, because a
		// reader can start delivering samples the moment it exists.
		pf_SubprobEventQueue* eventQueue_ptr = new pf_SubprobEventQueue;
		constructsCourier_ptr->setSubprobEventQueue(eventQueue_ptr);

#if Debug_Output >= 1
		std::cout << "\nApp_Subprob_Service\n";
		std::cout << "Create the Subprob solver manager\n";
#endif

		//=====================================
		// Create the Subprob solver manager
		//=====================================

		// Create a solver manager that will be used by both the 
		// pf_Subprob_Listener and pf_ReducedCosts_Listener.
		pf_SubprobService_Solver_Manager* solverManager_ptr =
			new pf_SubprobService_Solver_Manager;
		constructsCourier_ptr->setSubprobSolverManager(solverManager_ptr);

		// Ruling P4 escalation channel (producer P2). A subproblem that
		// fails its local solve otherwise reaches its coordinator only as a
		// reply that never arrives, which is indistinguishable from a dead
		// peer. Failure to create the channel is non-fatal: the service still
		// solves, it just cannot name its own failures on the wire.
		pf_ServiceStatus_Writer* statusWriter_ptr = owned.adopt(new pf_ServiceStatus_Writer);
		if (statusWriter_ptr->setWriter(participant_ptr, publisher_ptr) == 0)
		{
			solverManager_ptr->setStatusWriter(statusWriter_ptr);
		}
		// The stop flag this main's SIGTERM path sets,
		// for the manager's st_READY polls.
		solverManager_ptr->setStopFlag(&g_StopRequested);

		//=====================================
		// Setup readers / listeners / handlers
		//=====================================

		// Create pf_ReducedCosts_Reader (which creates a pf_ReducedCosts_Listener).
		// The topic is filtered on this Subprob Service's ID.

#if Debug_Output >= 1
		std::cout << "\npf_SubprobService_Solver_Manager::setupSubprob()\n";
		std::cout << "topic_ReducedCostsFiltered_ptr->setContentFilteredTopic\n";
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "contentFilteredExpressionReducedCosts = " << contentFilteredExpressionReducedCosts << "\n";
		    std::cout << pf_record.str();
		}
#endif

		// Setup the REDUCED_COSTS message Quality of Service (QoS) configuration
		// specifying reliable transport and local durability. (Note: We also use hi pri
		// qos for REDUCED_COSTS messages, but hi pri only applies to data writer side.)
		DDS::DataReaderQos dr_qos_reduced_costs;
		subscriberReducedCosts_ptr->getSubscriber()->get_default_datareader_qos(dr_qos_reduced_costs);
		dr_qos_reduced_costs.reliability.kind = DDS::RELIABLE_RELIABILITY_QOS;
		dr_qos_reduced_costs.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;

		// Matching the writer side: with batch pricing this reader can be
		// handed more than one request between listener callbacks, and
		// KEEP_LAST(1) would drop all but the newest.
		dr_qos_reduced_costs.history.kind = DDS::KEEP_ALL_HISTORY_QOS;
		dr_qos_reduced_costs.resource_limits.max_samples_per_instance = 64;
		// The requested half of the liveliness contract.
		//
		// Requested lease 15s against the writers' offered 5s. OFFERED <=
		// REQUESTED keeps the QoS compatible, and the 3x margin means a peer has
		// to miss three assertions before it is declared not-alive, so one
		// delayed assertion cannot produce a spurious loss report.
		dr_qos_reduced_costs.liveliness.kind = DDS::AUTOMATIC_LIVELINESS_QOS;
		dr_qos_reduced_costs.liveliness.lease_duration.sec = 15;
		dr_qos_reduced_costs.liveliness.lease_duration.nanosec = 0;

		//=================================================================//
		// THIS READER NAMES ITSELF TO THE
		// WRITERS, in USER_DATA, and only when a part A switch is set.
		//
		// WHY THIS AND NOT THE FILTER EXPRESSION. The match trace's whole point is
		// that a master should be able to read WHICH children its
		// REDUCED_COSTS writer has matched, and this reader already carries
		// that identity in its ContentFilteredTopic expression
		// ("subprobServiceId=<id>", above). But OpenDDS 3.33's
		// DDS::SubscriptionBuiltinTopicData -- the only thing
		// get_matched_subscription_data() returns -- has NO
		// content_filter_property member at all (DdsDcpsCoreC.h: key,
		// participant_key, topic_name, type_name and the QoS policies, and
		// nothing else), so the expression is not readable from the writer's
		// side however the standard says it should be. USER_DATA *is* in that
		// struct and *is* propagated by discovery, so this sets it to the
		// SAME TEXT as the filter expression and the master parses that.
		//
		// IT CANNOT CHANGE MATCHING. USER_DATA is not a compatibility QoS: no
		// writer's offer is tested against it, so a reader carrying it matches
		// exactly the writers it matched without it. And it is set only when a
		// part A switch is on, so no default run's QoS differs by one byte.
		//=================================================================//
		if (pf_MatchAnyEnabled())
		{
			const std::string selfName = contentFilteredExpressionReducedCosts;
			dr_qos_reduced_costs.user_data.value.length(
				static_cast<CORBA::ULong>(selfName.size()));
			for (CORBA::ULong i = 0; i < dr_qos_reduced_costs.user_data.value.length(); ++i)
			{
				dr_qos_reduced_costs.user_data.value[i] =
					static_cast<CORBA::Octet>(selfName[i]);
			}
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_TEST_MATCH_TRACE_LEAF user_data=\"" << selfName
				<< "\" service_id=" << thisService_id << "\n";
			    std::cout << pf_record.str();
			}
			std::cout.flush();
		}

		// Create pf_ReducedCosts_Reader
		pf_ReducedCosts_Reader* reducedCostsReader_ptr = owned.adopt(new pf_ReducedCosts_Reader);
		int retVal;
		retVal = reducedCostsReader_ptr->setReader
		(
			participant_ptr,
			topic_ReducedCostsFiltered_ptr,
			subscriberReducedCosts_ptr,
			constructsCourier_ptr,
			dr_qos_reduced_costs
		);
		// A failed reader creation is fatal: without it this service can never
		// receive the reduced costs it prices against.
		if (retVal != 0)
		{
			// DDS is up; the error path tears it down first
			// (deleteParticipant(), never an orderly departure, here).
			teardownAndRelease(1);
			return 1;
		}

#if Debug_Output >= 1
		std::cout << "\nApp_Subprob_Service\n";
		std::cout << "Called reducedCostsReader_ptr->setReader()\n";
#endif

		//=====================================
		// The resource-directed pair, child half.
		//
		// Created UNCONDITIONALLY for the same reason the master's half is: a
		// subproblem service is durable and cannot know at startup whether it
		// will be handed a resource module, and the entities have to exist
		// before the first sample can be matched. The manager still refuses to
		// answer an allocation unless its module's parent boundary says
		// resource_directed.
		//
		// The child WRITES responses and READS allocations -- the mirror of the
		// master -- so this is one writer and one reader, and this binary never
		// links the master's cut-installation code.
		//=====================================

		pf_Topic* topic_ResourceResponse_ptr = owned.adopt(new pf_Topic);
		if (topic_ResourceResponse_ptr->setTopic
		(
			participant_ptr,
			pf_Topic::pfTopicType::RESOURCE_RESPONSE
		) != 0)
		{
			teardownAndRelease(1);
			return 1;
		}

		pf_ResourceResponse_Writer* resourceResponseWriter_ptr =
			owned.adopt(new pf_ResourceResponse_Writer);
		if (resourceResponseWriter_ptr->setWriter
		(
			participant_ptr,
			topic_ResourceResponse_ptr,
			publisher_ptr,
			dw_qos_priority
		) != 0)
		{
			teardownAndRelease(1);
			return 1;
		}
		solverManager_ptr->setResourceResponseWriter(resourceResponseWriter_ptr);

		pf_Topic* topic_ResourceAllocation_ptr = owned.adopt(new pf_Topic);
		if (topic_ResourceAllocation_ptr->setTopic
		(
			participant_ptr,
			pf_Topic::pfTopicType::RESOURCE_ALLOCATION
		) != 0)
		{
			teardownAndRelease(1);
			return 1;
		}

		pf_FilteredTopic* topic_ResourceAllocationFiltered_ptr = owned.adopt(new pf_FilteredTopic);
		string contentFilteredExpressionResourceAllocation =
			"subprobServiceId=" + to_string(thisService_id);
		string cftNameResourceAllocation = "Topic_ResourceAllocation_Filtered";
		if (topic_ResourceAllocationFiltered_ptr->setContentFilteredTopic
		(
			participant_ptr,
			topic_ResourceAllocation_ptr,
			contentFilteredExpressionResourceAllocation,
			cftNameResourceAllocation
		) != 0)
		{
			teardownAndRelease(1);
			return 1;
		}

		// NOTHING SOLVES ON A TRANSPORT THREAD. The sink copies the sample into
		// a DDS-free snapshot and enqueues it; the service's own event loop
		// below is what runs the recourse solve and the publish.
		pf_ResourceAllocation_Reader* resourceAllocationReader_ptr =
			owned.adopt(new pf_ResourceAllocation_Reader);
		// Fatal: without this reader the service can never hear a resource allocation.
		if (resourceAllocationReader_ptr->setReader
		(
			participant_ptr,
			topic_ResourceAllocationFiltered_ptr,
			subscriberReducedCosts_ptr,
			[eventQueue_ptr](const pf_AllocationSnapshot& incoming)
			{
				pf_AllocationEventSnapshot snapshot;
				snapshot.rmpId            = incoming.rmpId;
				snapshot.rmpServiceId     = incoming.rmpServiceId;
				snapshot.subprobId        = incoming.subprobId;
				snapshot.subprobServiceId = incoming.subprobServiceId;
				snapshot.iterCount        = incoming.iterCount;
				snapshot.searchNodeId     = incoming.searchNodeId;
				snapshot.payloadKind      = incoming.payloadKind;
				snapshot.payloadJson      = incoming.payloadJson;
				snapshot.commands         = incoming.commands;
				eventQueue_ptr->postAllocationArrived(snapshot);
			},
			thisService_id,
			dr_qos_reduced_costs
		) != 0)
		{
			// DDS is up; the error path tears it down first
			// (deleteParticipant(), never an orderly departure, here).
			teardownAndRelease(1);
			return 1;
		}


		// Setup the Subprob data reader Quality of Service (QoS) configuration
		// specifying reliable transport. Note that reliable transport 
		// is not the default setting for data reader QoS, 
		// although it is the default setting for data writer QoS.
		DDS::DataReaderQos dr_qos_subprob;
		subscriber_ptr->getSubscriber()->get_default_datareader_qos(dr_qos_subprob);
		dr_qos_subprob.reliability.kind = DDS::RELIABLE_RELIABILITY_QOS;
		dr_qos_subprob.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;
		// A1/A3 (pf_Association.h): this reader names itself
		// to the OverallProblem service's module writer in USER_DATA -- the
		// same text as its filter, "recipient=<id>" -- so the writer can tell
		// WHICH leaf it has matched. USER_DATA is not a compatibility QoS, and
		// it is set only under pf.hosting.module_match_wait_s or the association record.
		if (pf_ModuleNamingEnabled())
		{
			pf_SetUserData(dr_qos_subprob, contentFilteredExpressionSubprob);
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_MODULE_MATCH_NAME user_data=\"" << contentFilteredExpressionSubprob
				<< "\" service_id=" << thisService_id << "\n";
			    std::cout << pf_record.str();
			}
			std::cout.flush();
		}

		// Create a Subprob reader. This creation process spawns the Subprob listener.
		// This listener, in turn, will receive the subprobSolutionWriter_ptr (passed as an
		// argument here). The listener will run the Subprob solver by calling 
		// pf_SubprobService_Solver_Manager::solve(), which passes costs to the RMP
		// by using this subprobSolutionWriter_ptr.
		// TBD: RMP says... (does the listener do the right thing?)
		// The listener will wake up the pf_RmpService_Solver_Manager, 
		// by setting the pf_Utilize_SubprobSolution ready flag to true. The pf_Utilize_SubprobSolution
		// pointer is sent via the constructsCourier_ptr.
		pf_SubprobService_Subprob_Reader* subprobReader_ptr
			= owned.adopt(new pf_SubprobService_Subprob_Reader);
		// Fatal: without this reader the service can never receive a subproblem.
		if (subprobReader_ptr->setReader
		(
			topic_SubprobFiltered_ptr,
			dr_qos_subprob,
			constructsCourier_ptr
		) != 0)
		{
			// DDS is up; the error path tears it down first
			// (deleteParticipant(), never an orderly departure, here).
			teardownAndRelease(1);
			return 1;
		}

		// The control channel: the DataReader of the filtered PF_COMMANDS topic
		// above, through which a pause reaches this subproblem.
		//
		// The listener is thin: it validates the recipient key, copies the
		// payloads and returns. The event loop below drains it on its own
		// thread, so no control command is ever executed on a DDS receive
		// thread.
		DDS::DataReaderQos dr_qos_commands;
		subscriber_ptr->getSubscriber()->get_default_datareader_qos(dr_qos_commands);
		dr_qos_commands.reliability.kind = DDS::RELIABLE_RELIABILITY_QOS;
		dr_qos_commands.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;

		pf_Control_Commands_Reader* commandsReader_ptr
			= owned.adopt(new pf_Control_Commands_Reader);
		// Fatal: without this reader the service can never be paused or stopped.
		if (commandsReader_ptr->setReader
		(
			thisService_id,
			participant_ptr,
			topic_CommandsFiltered_ptr,
			subscriber_ptr,
			dr_qos_commands
		) != 0)
		{
			// DDS is up; the error path tears it down first
			// (deleteParticipant(), never an orderly departure, here).
			teardownAndRelease(1);
			return 1;
		}

		//=====================================
		// Register this Subprob Service
		//=====================================

		// THE ANNOUNCEMENT is the heartbeat's (pf_Heartbeat.h).
		// The ADD -- "A" thisService_id, of type ("T") Subprob Service ("S") --
		// is built from it, and so is every heartbeat, which carries the same
		// fields after its "B": a Register that lost this row rebuilds it from
		// the first heartbeat it hears. The heartbeat also re-sends this ADD when
		// a restarted Register asks every registrant to announce itself again.
		pf_Heartbeat::announceAs(thisService_id, "S", commandsWriter_ptr);
		pf_Command* commandRegister_ptr = pf_Heartbeat::registrationCommand();

		// Publish the cmd_REGISTER command
		pf_Commands* pf_Commands_Register_ptr = owned.adopt(new pf_Commands);
		pf_Commands_Register_ptr->addCommand(commandRegister_ptr);
		pf_Commands_Register_ptr->setRecipient(regService_id);
		pf_Commands_Register_ptr->publish(commandsWriter_ptr->getWriter());

		// Publish liveness from here on. The registry row exists, so the
		// first heartbeat has something to address. The existing registration
		// writer is reused: no new DDS entity is created.
		pf_Heartbeat heartbeat;
		heartbeat.start(commandsWriter_ptr, regService_id, thisService_id, &g_StopRequested);

		//=====================================
		// Enter main loop
		//=====================================

		// Install signal handlers so that SIGINT/SIGTERM stop this service
		// through its normal cleanup path rather than requiring kill -9.
		std::signal(SIGINT, pf_HandleStopSignal);
		std::signal(SIGTERM, pf_HandleStopSignal);
		// THE TEARDOWN: a write to a connection its peer has closed is an error the transport handles, never the end of
		// this process. Under the repository TAO's ORB ignores SIGPIPE for the whole process; under RTPS discovery there is
		// no ORB, and a service that wrote to a peer which had closed first ended with status 141 after its answer.
		std::signal(SIGPIPE, SIG_IGN);

		// The durable event loop.
		//
		// The listeners are thin and the real work -- setup, the solve, the
		// reply publish -- runs here, never on an OpenDDS receive thread inside
		// a DDS callback.
		//
		// The wait is bounded so that g_StopRequested, which a signal handler
		// sets without touching the queue, is still noticed promptly. The
		// bound is a liveness backstop, not a poll: an arriving event wakes
		// the wait immediately through the condition variable. The bound is
		// the stop slice every service wait takes (pf_StopWait.h, 100 ms).
		static const int PF_SUBPROB_EVENT_WAIT_MILLISECONDS =
			static_cast<int>(pfStopSlice().count());

		bool stopEventReceived = false;

		// The abandon verb's arrival. The parent that ended a
		// campaign says so on the control channel; the hook leaves the
		// tombstone on the DDS thread (a solve in progress must not reply for
		// that campaign when it finishes), and the drain below writes the
		// record and halts to idle.
		if (commandsReader_ptr->getListener() != nullptr)
		{
			commandsReader_ptr->getListener()->setArrivalHook(
				[solverManager_ptr](const pfCmd_ns::pfCmd& payload)
				{
					solverManager_ptr->onControlCommandArrived(payload);
				});
		}

		// PART A2(iii)'s state. All three are untouched
		// with PF_TEST_LEAF_REFRESH unset.
		bool leafModuleAdopted = false;
		bool leafRequestSeen = false;
		int leafRefreshes = 0;
		long long leafQuietSinceMs =
			std::chrono::duration_cast<std::chrono::milliseconds>(
				pf_RawClock::now().time_since_epoch()).count();

		while (!g_StopRequested.load(std::memory_order_relaxed) && !stopEventReceived)
		{
			// Drain the control channel first, on THIS thread.
			//
			// It runs before the event wait rather than after it so that a
			// pause takes effect on the round boundary it is aimed at: a
			// cmd_PAUSE that arrives while a REDUCED_COSTS event is already
			// queued must be seen before that event is dequeued, or the
			// subproblem answers one more round than it is told to.
			if (commandsReader_ptr != nullptr
				&& commandsReader_ptr->getListener() != nullptr)
			{
				std::vector<pfCmd_ns::pfCmd> controlCommands;
				commandsReader_ptr->getListener()->drainCommands(controlCommands);
				for (std::vector<pfCmd_ns::pfCmd>::const_iterator cmd_it =
						controlCommands.begin();
					cmd_it != controlCommands.end();
					cmd_it++)
				{
					solverManager_ptr->applyControlCommand(*cmd_it);
				}
			}

			//===============================================================//
			// THIS LEAF'S OWN READER,
			// DELETED AND CREATED AGAIN, when nothing has asked it anything.
			//
			// Every PERMANENT unmatched pair a match trace
			// reproduces is a mid-to-LEAF edge, and
			// recreating the MASTER'S WRITER re-runs discovery from nothing
			// and reproduces the identical shortfall against the identical
			// DataReader. The DataReader's side is what is left. This leaf already
			// holds everything its DataReader is created from, so the hook is a
			// timer here and a method on the DataReader.
			//
			// THE CONDITION: the module has been adopted (so a request is
			// owed) and no reduced-cost request has arrived for
			// PF_TEST_LEAF_REFRESH seconds. At most three recreates, each
			// after another whole window, with the DataReader's matched
			// PUBLICATION count recorded either side -- which is the number
			// that decides whether the DataReader's side holds the defect.
			//
			// With the switch unset this is one comparison against a
			// function-local static per turn of a loop that already sleeps.
			//===============================================================//
			if (pf_LeafRefreshSeconds() > 0L && leafModuleAdopted
				&& !leafRequestSeen && leafRefreshes < pf_LeafRefreshMax())
			{
				const long long nowMs =
					std::chrono::duration_cast<std::chrono::milliseconds>(
						pf_RawClock::now().time_since_epoch()).count();
				if (nowMs - leafQuietSinceMs >= pf_LeafRefreshSeconds() * 1000LL)
				{
					const int before = reducedCostsReader_ptr->matchedPublications();
					const int rc = reducedCostsReader_ptr->recreateReader();
					const int after = reducedCostsReader_ptr->matchedPublications();
					leafRefreshes++;
					leafQuietSinceMs = nowMs;
					PF_LOG_WARNING_NATIVE(
						pf_ErrorCategory::Transport,
						pf_ErrorCodes::TransportNoMatch,
						"phase=leafrefresh; gate=PF_TEST_LEAF_REFRESH="
							<< pf_LeafRefreshSeconds()
							<< "; subproblem_service_id=" << thisService_id
							<< "; attempt=" << leafRefreshes
							<< "; quiet_s=" << pf_LeafRefreshSeconds()
							<< "; matched_publications_before=" << before
							<< "; recreate_rc=" << rc
							<< "; matched_publications_after=" << after,
						"This leaf deleted its REDUCED_COSTS reader and "
						"created it again from the same filtered topic, subscriber and QoS, "
						"because nothing had asked it for a column for quiet_s seconds; the "
						"matched publication counts before and after say whether the new reader matched.");
				}
			}

			pf_SubprobEvent event;
			if (!eventQueue_ptr->waitForEvent(event, PF_SUBPROB_EVENT_WAIT_MILLISECONDS))
			{
				// Timed out with an empty queue: nothing to do but re-check
				// the stop flag, which the loop condition does.
				continue;
			}

			// the two facts the hook above
			// reads. A module arriving is what makes a request owed; a request
			// arriving is what proves the match completed.
			if (pf_LeafRefreshSeconds() > 0L)
			{
				if (event.kind == pf_SubprobEventKind::ModuleArrived)
				{
					leafModuleAdopted = true;
					leafQuietSinceMs =
						std::chrono::duration_cast<std::chrono::milliseconds>(
							pf_RawClock::now().time_since_epoch()).count();
				}
				else if (event.kind == pf_SubprobEventKind::ReducedCostsArrived
					&& !leafRequestSeen)
				{
					leafRequestSeen = true;
					PF_LOG_INFO_NATIVE(
						pf_ErrorCategory::Transport,
						pf_ErrorCodes::TransportNoMatch,
						"phase=leafrefresh; outcome=first_request_received"
							<< "; subproblem_service_id=" << thisService_id
							<< "; recreates=" << leafRefreshes
							<< "; matched_publications="
							<< reducedCostsReader_ptr->matchedPublications(),
						"This leaf's FIRST reduced-cost request has arrived; recreates= is the number of "
						"times its reader was created again before it.");
				}
			}

			switch (event.kind)
			{
			case pf_SubprobEventKind::ModuleArrived:
			{
				// The cmd_SETUP path. The listener allocated the module and
				// handed ownership over with the event.
				if (event.module_ptr == nullptr)
				{
					PF_LOG_ERROR(
						pf_ErrorCategory::Validation,
						pf_ErrorCodes::InvalidArgument,
						"A module-arrived event carried no subproblem module.");
					break;
				}

				// Clear the compatibility flag as the module is being
				// taken up, so a reader of pf_Utilize_Subprob does not see a
				// permanently-ready mailbox.
				utilizeSubprob_ptr->setReady(false);

				solverManager_ptr->manage(event.module_ptr, constructsCourier_ptr);
				break;
			}

			case pf_SubprobEventKind::ReducedCostsArrived:
			{
				// One full cycle, on this thread: st_READY or
				// st_WAITING_REDUCED_COSTS -> st_RUNNING_SOLVER (SYMPHONY) ->
				// st_SENDING_SUBPROB_SOLUTION (publish the pf_SubprobSolution reply,
				// which carries the subproblem solution) ->
				// st_WAITING_REDUCED_COSTS.
				solverManager_ptr->onReducedCostsEvent(
					event.reducedCosts, constructsCourier_ptr);
				break;
			}

			case pf_SubprobEventKind::AllocationArrived:
			{
				// One full resource cycle, on this thread: st_READY or
				// st_WAITING_REDUCED_COSTS -> st_RUNNING_SOLVER (the recourse
				// LP in Clp) -> st_SENDING_SUBPROB_SOLUTION (publish the cut)
				// -> st_WAITING_REDUCED_COSTS.
				solverManager_ptr->onAllocationEvent(
					event.allocation, constructsCourier_ptr);
				break;
			}

			case pf_SubprobEventKind::Stop:
			default:

			{
				stopEventReceived = true;
				break;
			}
			}
		}

		if (g_StopRequested.load(std::memory_order_relaxed))
		{
			std::cout << "\nShutting down on signal...\n";
			pf_Hosting::exitRecord();   // its hosting record at this point: a teardown that ends the process early must not lose it (pf_Hosting.h)
		}

		// Joined BEFORE the participant goes away: the heartbeat thread
		// publishes through a writer this participant owns.
		heartbeat.stop();

		// the departure: this leaf's masters are told it is going, before its participant's teardown disposes its
		// instances and the point of no return (pf_ServiceDeparture.h)
		pf_WriteDeparture(statusWriter_ptr, thisService_id, "subproblem:" + std::to_string(thisService_id), "subproblem");
		teardownAndRelease(0);
		exit(0);
	}
	catch (const CORBA::Exception& e)
	{
		e._tao_print_exception("Exception caught in ACE_TMAIN() for Subproblem Service:");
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
		    pf_record << "ERROR: Standard exception caught in ACE_TMAIN() for Subproblem Service: " << e.what() << "\n";
		    std::cerr << pf_record.str();
		}
		::pf_error_detail::terminateImmediately(1);
	}
	catch (...)
	{
		std::cerr << "ERROR: Unknown exception caught in ACE_TMAIN() for Subproblem Service.\n";
		::pf_error_detail::terminateImmediately(1);
	}
}

#endif