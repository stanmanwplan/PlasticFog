//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
 
#include "pf_ServiceDeparture.h"
#include "pf_ExitGuard.h"
#include "pf_Association.h"   // the transport's association helpers: match timelines, child restart requests, the reduced-cost counters
#include "pf_Config.h"     // the configuration keys of this process, and the rules with no key
#include "pf_Hosting.h"    // this process's peak memory, clock rate and announcement rate
#include "pf_Chaos.h"
#include "pf_Globals.h"
#include "pf_Error.h"
#include "pf_BranchInMaster.h"   // branching enforced in the master, the branch trace hook and DIP's InitVarsLimit hook
#include "pf_WarmMids.h"         // warm mids (pf.oracle.mid_warm) and the warm campaign's counters
#include "pf_MidPool.h"        // the mid pool rule, which warm mids require
#include "pf_HonestMids.h"           // honest mids and the guard over inexact rounds: the re-ask limit, the root's round budget, the bound rider
#include "pf_ContractSettings.h"         // the correctness contract's settings readers (the mid budget, warm top-k, compression) and its adaptive budget
#include "pf_OraclePlacement.h"           // the oracle's placement, the mid's full point, the per-campaign statistics and the fused LP's cache
#include "pf_OracleConfirm.h"          // the oracle's dual step, confirm level and wait, the re-solve and the re-ask loop's stop, and the warm basis hook
#include "pf_ConfirmRoute.h"              // the confirm route (pf.oracle.confirm_route) and the integer oracle's mode word
#include "pf_WindowBound.h"              // the window's bound: its choice, the shipped-model condition and its cold LP solve
#include "pf_MipNoPoint.h"              // what the fused MIP does when it finds no point (pf.oracle.mip_no_point)
#include "pf_OracleEngine.h"              // the oracle engine's choice and time limits, the GPU lock and the engine's records
#include "pf_EngineContract.h"              // the application contract over an engine's point: its state, proof word, per-constraint tolerance and TolZero rule
#if App_Rmp_Service == 1

#include <sstream>
#include <atomic>
#include <csignal>
#include <cerrno>
#include <cstdlib>
#include <string>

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
#include "pf_SubprobSolution_Reader.h"
// The master's half of the resource-directed pair.
#include "pf_ResourceAllocation_Writer.h"
#include "pf_ResourceResponse_Reader.h"

#include "pf_Constructs_Courier.h"
#include "pf_DecompApp.h"
#include "pf_Domain.h"
#include "pf_FilteredTopic.h"
#include "pf_Participant.h"
#include "pf_ReducedCosts_Writer.h"
#include "pf_Results_Writer.h"
#include "pf_ServiceStatus_Writer.h"
#include "pf_Publisher.h"
#include "pf_RmpService_Rmp_Reader.h"
#include "pf_Control_Commands_Reader.h"
#include "pf_Child_Status_Listener.h"
#include "pf_RmpService_Solver_Manager.h"
#include "pf_ServiceId_Manager.h"
#include "pf_Subscriber.h"
#include "pf_TeardownList.h"
#include "pf_Topic.h"
#include "pf_Utilize_Rmp.h"
#include "pf_ZimplSeam.h"
#include <thread>
#include <chrono>
#include <cstring>

#include "pf_BuildStamp.h"

int ACE_TMAIN(int argc, ACE_TCHAR* argv[])
{
	// `pf_RmpService --version` prints `pf_RmpService <commit>` and exits 0 before
	// the banner, the id files and any DDS or ORB argument (pf_BuildStamp.h).
	if (argc > 1 && std::strcmp(argv[1], "--version") == 0)
	{
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "pf_RmpService " << PF_BUILD_STAMP << "\n";
		    std::cout << pf_record.str();
		}
		return 0;
	}

	std::cout << "\n";
	std::cout << "****************************\n";
	std::cout << "*  PlasticFog RMP Service  *\n";
	std::cout << "****************************\n";
	pf_Config::announce("rmp");   // this process's configuration keys, one record (pf_Config.h)
	pf_Hosting::start("rmp");   // its peak memory, clock rate and announcement rate: one record at exit (pf_Hosting.h)

	try
	{
		//=====================================
		// Setup basic DDS constructs
		//=====================================
		
		// Obtain the relevant IDs
		pf_ServiceId_Manager serviceIdManager;
		unsigned long long thisService_id = 0;
		if (!serviceIdManager.readServiceId("pf_Rmp_Service_Id.ini", thisService_id))
		{
			PF_FAIL_FAST_NATIVE(
				pf_ErrorCategory::Configuration,
				pf_ErrorCodes::InvalidConfiguration,
				"path=pf_Rmp_Service_Id.ini",
				"The RMP service could not read its own service ID and cannot start.");
		}
		unsigned long long regService_id = 0;
		pf_Hosting::setService(thisService_id);   // the exit record names this service (pf_Hosting.h)
		if (!serviceIdManager.readServiceId("pf_Register_Service_Id.ini", regService_id))
		{
			PF_FAIL_FAST_NATIVE(
				pf_ErrorCategory::Configuration,
				pf_ErrorCodes::InvalidConfiguration,
				"path=pf_Register_Service_Id.ini",
				"The RMP service could not read the Register service ID and cannot start.");
		}
		unsigned long long domain_id = 0;
		if (!serviceIdManager.readServiceId("pf_Domain_Id.ini", domain_id))
		{
			PF_FAIL_FAST_NATIVE(
				pf_ErrorCategory::Configuration,
				pf_ErrorCodes::InvalidConfiguration,
				"path=pf_Domain_Id.ini",
				"The RMP service could not read the DDS domain ID and cannot start.");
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

		// PF_BATCH_PRICING IS REFUSED BY NAME. Every pricing round is a batch
		// round, and the variable's 0 asks for a serial path this build does
		// not have: 0 ends the service here, before any DDS entity, so a
		// deployment that asks for it is told so instead of being handed the
		// batch path; any other value is one warning line.
		{
			const char* const batchPricing = std::getenv("PF_BATCH_PRICING");
			if (batchPricing != nullptr && std::string(batchPricing) == "0")
			{
				PF_FAIL_FAST_NATIVE(
					pf_ErrorCategory::Configuration,
					pf_ErrorCodes::InvalidConfiguration,
					"variable=PF_BATCH_PRICING; value=0",
					"PF_BATCH_PRICING=0 asks for a serial pricing path this service does not have "
					"(every pricing round is a batch round); the RMP service cannot start with it.");
			}
			if (batchPricing != nullptr)
			{
				PF_LOG_WARNING_NATIVE(
					pf_ErrorCategory::Configuration,
					pf_ErrorCodes::InvalidConfiguration,
					"variable=PF_BATCH_PRICING; value=" << batchPricing,
					"PF_BATCH_PRICING is not read: every pricing round is a batch round; "
					"the variable is ignored.");
			}
		}

		if (pf_WarmMidsEnabled())
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_WARM_MIDS gate=1 mid_pool=" << (pf_MidPoolEnabled() ? 1 : 0)
				<< " init_vars_limit_filed=0\n";
			    std::cout << pf_record.str();
			}
			std::cout.flush();
		}
		if (pf_OracleEnabled() || pf_MidFullPointEnabled())
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_ORACLE_STEP gate=" << pf_OracleValue()
				<< " mid_pool=" << (pf_MidPoolEnabled() ? 1 : 0)
				<< " warm_mids=" << (pf_WarmMidsEnabled() ? 1 : 0)
				<< " mid_full_point=" << (pf_MidFullPointEnabled() ? 1 : 0)
				<< " deep=" << (pf_OracleDeepEnabled() ? "1(UNSOUND)" : "0")
				<< " confirm_level=" << pf_OracleConfirmLevel()   // 0 | 1 (version 2) | 2 (recursive)
				<< " subtree_model=" << pf_SubtreeModelName()      // copy | gather
				<< " " << pf_Config::instance().recordOf("pf.hosting.model_wait_s")
				<< " dump=" << (pf_OracleDumpDir().empty() ? "-" : pf_OracleDumpDir())
				<< " max_nnz=" << pf_OracleMaxNnz() << "\n";
			    std::cout << pf_record.str();
			}
			std::cout.flush();
		}
		{
			// pf_DecompAlgoPC.h says why: its setObjBound() cannot repeat DecompAlgoPC's private stabilized-dual copy.
			const char* const dualStabRaw = std::getenv("PF_TEST_DIP_DUAL_STAB");
			if (pf_OracleDualsEnabled() && dualStabRaw != nullptr && std::string(dualStabRaw) == "1")
			{
				PF_FAIL_FAST_NATIVE(
					pf_ErrorCategory::Configuration,
					pf_ErrorCodes::InvalidConfiguration,
					"key=pf.oracle.dual_step; value=on; conflicts=PF_TEST_DIP_DUAL_STAB=1",
					"The dual step (pf.oracle.dual_step, on by default) runs DIP's algorithm through a subclass whose bound clamp "
					"cannot repeat DecompAlgoPC's private dual-stabilization step; the RMP service refuses the two together.");
			}
		}
		if (pf_WarmKeepBasisEnabled() && pf_Config::instance().get("pf.oracle.mid_warm") == "off")
		{
			PF_FAIL_FAST_NATIVE(
				pf_ErrorCategory::Configuration,
				pf_ErrorCodes::InvalidConfiguration,
				"variable=PF_TEST_WARM_KEEP_BASIS; value=1; key=pf.oracle.mid_warm; value=off",
				"PF_TEST_WARM_KEEP_BASIS=1 requires the warm seed (pf.oracle.mid_warm other than off: the basic columns are "
				"seeded through its hook and ledger); the RMP service refuses to start without it.");
		}
		if (pf_Oracle2Any())
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_ORACLE_SETTINGS gate duals=" << (pf_OracleDualsEnabled() ? 1 : 0)
				<< " resolve=" << pf_OracleResolveName()
				<< " keep_basis=" << (pf_WarmKeepBasisEnabled() ? 1 : 0)
				<< " confirm=" << (pf_OracleConfirmEnabled() ? 1 : 0)
				<< " reask_loop_stop=" << pf_ReaskLoopStop()
				<< " oracle=" << pf_OracleValue()
				<< " warm_mids=" << (pf_WarmMidsEnabled() ? 1 : 0) << "\n";
			    std::cout << pf_record.str();
			}
			std::cout.flush();
		}
		// THE CORRECTNESS CONTRACT (pf_Contract.h): the rules of section C and the two tolerances, one record a process.
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_CONTRACT role=rmp " << pf_ContractRecordC() << " " << pf_ContractRecordH() << " " << pf_ContractRecordT() << "\n";
		    std::cout << pf_record.str();
		}
		// THE ORACLE AND THE ENGINES (pf_Oracle.h): the rules and the keys of this process, one record.
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_ORACLE role=rmp " << pf_OracleRecordO() << " " << pf_OracleRecordI() << " " << pf_OracleRecordE() << "\n";
		    std::cout << pf_record.str();
		}
		// pf_CandidateLedger.h: its gate line (the rules print under the names they were measured with).
		if (pf_DebtsAny())
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_CANDIDATE_SETTINGS gate point_accept=" << (pf_ContractPointCheck() ? 2 : 0)
				<< " reask_exact=" << (pf_ContractReaskExact() ? 1 : 0)
				<< " budget_ends_node=" << (pf_ContractBudgetEndsNode() ? 1 : 0)
				<< " held_round_stop=" << pf_ContractHeldRoundStop()
				<< " window_bound=" << (pf_ContractWindowBound() ? 1 : 0)
				<< " " << pf_Config::instance().recordOf("pf.gate.results_match_wait_s")
				<< " oracle_integer=" << (pf_OracleIntegerDualOnly() ? "dual_only" : "-") << "\n";
			    std::cout << pf_record.str();
			}
			std::cout.flush();
		}
		if (pf_OracleIntegerSeeded() || pf_OracleStopTolEnabled())
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_ORACLE_INTEGER gate integer=" << pf_OracleIntegerRaw()
				<< " mip_s=" << pf_OracleMipSeconds() << " mip_gap=" << pf_OracleMipGap()
				<< " stop_tol=" << pf_OracleStopTolValue() << "\n";
			    std::cout << pf_record.str();
			}
			std::cout.flush();
		}
		// pf_WindowBound.h: the refusals by name, and one gate line.
		// The fault hooks (pf_TestFault.h): a malformed one is refused; a run under any says so in every process.
		if (!pf_TestFaultMalformed().empty())
		{
			PF_FAIL_FAST_NATIVE(
				pf_ErrorCategory::Configuration,
				pf_ErrorCodes::InvalidConfiguration,
				"variable=" << pf_TestFaultMalformed() << "; expected=<kind>@<service id>",
				"A fault hook names one kind and one service: PF_TEST_FAULT_MODEL=relax|tighten|stale|stale_loose@<id>, PF_TEST_FAULT_PLAN=corrupt|corrupt_seed@<id>, "
				"PF_TEST_FAULT_CONFIRM=lie@<id>; the RMP service refuses any other value.");
		}
		if (pf_TestFaultAny())
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_TEST_FAULT gate fault=" << pf_TestFaultTag() << " amount=" << pf_TestFaultAmount()
				<< " pick=" << pf_TestFaultPick() << " process=rmp_service\n";
			    std::cout << pf_record.str();
			}
			std::cout.flush();
		}
		if (pf_WindowSettingsWritten())
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_WINDOW_SETTINGS gate window_bound=" << (pf_ContractWindowBound() ? 1 : 0)
				<< " window_bound_source=" << pf_ContractWindowSourceName()
				<< " source_switch=" << pf_Config::instance().get("pf.contract.window_bound_source")
				<< " gathered=" << (pf_ContractWindowGatheredWanted() ? 1 : 0)
				<< " copies=" << (pf_ContractWindowCopiesWanted() ? 1 : 0)
				<< " subtree_model=" << pf_SubtreeModelName()
				<< " oracle=" << pf_OracleValue()
				<< " mip_trust=" << (pf_ContractMipTrust() ? 1 : 0)
				<< " model_revision=" << (pf_ContractModelRevision() ? 1 : 0)
				<< " fault=" << pf_TestFaultTag() << "\n";
			    std::cout << pf_record.str();
			}
			std::cout.flush();
		}
		// pf_MipNoPoint.h: the probe's requirements by name, and one gate line.
		if (pf_ModelSettingsWritten())
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_MODEL_SETTINGS gate " << pf_ModelSettingsText() << "\n";
			    std::cout << pf_record.str();
			}
			std::cout.flush();
		}
		if (pf_EngineSettingsWritten())
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_ENGINE_SETTINGS gate " << pf_EngineSettingsText() << "\n";
			    std::cout << pf_record.str();
			}
			std::cout.flush();
		}
		if (pf_EngineContractSettingsWritten())
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_ENGINE_CONTRACT_SETTINGS gate " << pf_EngineContractSettingsText() << "\n";
			    std::cout << pf_record.str();
			}
			std::cout.flush();
		}
		// pf_RootExact.h: this pass's switches, one field each
		if (pf_IntegerSettingsWritten())
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_INTEGER_SETTINGS gate " << pf_IntegerSettingsText() << "\n";
			    std::cout << pf_record.str();
			}
			std::cout.flush();
		}
		// pf_ExactFallback.h: this pass's switches, one field each
		if (pf_ExactSettingsWritten())
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_EXACT_SETTINGS gate " << pf_ExactSettingsText() << "\n";
			    std::cout << pf_record.str();
			}
			std::cout.flush();
		}
		if (pf_ConfirmSettingsWritten())
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_CONFIRM_SETTINGS gate confirm_route=" << pf_ConfirmRouteName()
				<< " override_stop_guard=" << (pf_ContractOverrideStopGuard() ? 1 : 0)
				<< " window_bound_relax=" << (pf_ContractCopiesDeclared() ? 1 : 0)
				<< " terminal_claim=" << (pf_ContractTerminalClaimNode() ? "node" : "round")
				<< " oracle_integer=" << (pf_OracleIntegerRaw()[0] ? pf_OracleIntegerRaw() : "-") << "\n";
			    std::cout << pf_record.str();
			}
			std::cout.flush();
		}
		if (pf_RemoteNoFallbackMode() != 0 || pf_WindowExitEnabled()
			|| pf_EvalFathomRecordEnabled())
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_CONTRACT_SETTINGS gate remote_no_fallback=" << pf_RemoteNoFallbackMode()
				<< " window_exit=" << (pf_WindowExitEnabled() ? 1 : 0)
				<< " root_budget_s=window_less_" << (pf_OracleRootMarginSeconds() > 0.0 ? std::to_string(pf_OracleRootMarginSeconds()) : std::string("mids_margin"))
				<< " eval_fathom_record=" << (pf_EvalFathomRecordEnabled() ? 1 : 0) << "\n";
			    std::cout << pf_record.str();
			}
			std::cout.flush();
		}
		// the derived budgets' gate line, only when one is set.
		if (pf_MidBudgetAutoAny())
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_MID_BUDGET gate calls_auto="
				<< (pf_MidBudgetCallsAutoMode() == 2 ? std::string("adaptive")
					: pf_MidBudgetCallsAutoMode() == 1 ? "fixed:" + std::to_string(pf_MidBudgetCallsAutoFixed())
					: std::string("none"))
				<< " s_auto=" << (pf_MidBudgetSAutoEnabled() ? 1 : 0)
				<< " adaptive_history=" << pf_AdaptiveHistory()
				<< " adaptive_default=" << pf_AdaptiveDefault()
				<< " adaptive_clamp=" << pf_AdaptiveFloor() << ":" << pf_AdaptiveCeiling() << "\n";
			    std::cout << pf_record.str();
			}
			std::cout.flush();
		}
		if (pf_HonestAny() || pf_MidBudgetCalls() > 0 || pf_MidBudgetSeconds() > 0.0
			|| pf_RootRoundBudget() > 0)
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_HONEST_MID gate honest_mid=" << (pf_HonestMidEnabled() ? 1 : 0)
				<< " inexact_guard=" << (pf_InexactGuardEnabled() ? 1 : 0)
				<< " reask_limit=" << pf_ReaskLimit()
				<< " mid_budget_calls=" << pf_MidBudgetCalls()
				<< " mid_budget_s=" << pf_MidBudgetSeconds()
				<< " root_round_budget=" << pf_RootRoundBudget()
				<< " tolerance=" << pf_HonestTolerance() << "\n";
			    std::cout << pf_record.str();
			}
			std::cout.flush();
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
			pf_ExitGuard::arm(1, "rmp");
			pf_ExitGuard::runVendorShutdown([]() { TheServiceParticipant->shutdown(); });
			owned.releaseAll();
			return 1;
		}
		constructsCourier_ptr->setParticipant(participant_ptr);

		// the way out of a failed setup step below: the participant torn down, the factory stopped, the wrappers freed
		const auto teardownSetup = [&](int code)
		{
			pf_TimelineStopAll();
			participant_ptr->deleteParticipant();
			pf_ExitGuard::arm(code, "rmp");
			pf_ExitGuard::runVendorShutdown([]() { TheServiceParticipant->shutdown(); });
			owned.releaseAll();
		};

		//=====================================
		// Setup topics
		//=====================================

		// Create a topic for writing PF_COMMANDS which will be used
		// to register this RMP Service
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

		// Future extension to support RMP commands, e.g. update, reboot, ping, etc.
		// Create a filtered topic for reading PF_COMMANDS which have
		// recipient = thisService_id.
		pf_FilteredTopic* topic_CommandsFiltered_ptr = owned.adopt(new pf_FilteredTopic);
		string contentFilteredExpression = "recipient=" + to_string(thisService_id);
		string cftName = "RmpService_Commands_Filtered";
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

		// Create a filtered topic for reading RMP_MODULE's which have
		// recipient = thisService_id
		pf_Topic* topic_Rmp_ptr = owned.adopt(new pf_Topic);
		if (topic_Rmp_ptr->setTopic
		(
			participant_ptr,
			pf_Topic::pfTopicType::RMP_MODULE
		) != 0)
		{
			teardownSetup(1);
			return 1;
		}
		pf_FilteredTopic* topic_RmpFiltered_ptr = owned.adopt(new pf_FilteredTopic);
		string contentFilteredExpressionRmp = "recipient=" + to_string(thisService_id);
		string cftNameRmp = "RmpService_Rmp_Filtered";
		if (topic_RmpFiltered_ptr->setContentFilteredTopic
		(
			participant_ptr,
			topic_Rmp_ptr,
			contentFilteredExpressionRmp,
			cftNameRmp
		) != 0)
		{
			teardownSetup(1);
			return 1;
		}

		// Create a topic for publishing REDUCED_COSTS from the pf_RmpService_Solver_Manager,
		// which will receive it from the pf_RmpService_Rmp_Listener,
		// which will receive it from the pf_RmpService_Rmp_Reader.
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

		constructsCourier_ptr->addTopicByType
		(
			std::make_pair
			(
				pf_Topic::pfTopicType::REDUCED_COSTS,
				topic_ReducedCosts_ptr
			)
		);

		// Setup a filtered topic for the pf_SubprobSolution_Reader so that it subscribes
		// to SUBPROB_SOLUTION messages with rmpServiceId=<this_rmp_service_id>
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
		// Published on the courier so that a MID's upward face can find it.
		// An RMP service that is a mid additionally needs a
		// SUBPROB_SOLUTION *writer* -- the face its own parent reads -- and the
		// solver manager creates that lazily, the first time a module carrying
		// pf.mid.is_subprob arrives. It cannot create the topic itself without
		// duplicating one the participant already has, so the topic is shared
		// here and the writer is not.
		constructsCourier_ptr->addTopicByType
		(
			std::make_pair
			(
				pf_Topic::pfTopicType::SUBPROB_SOLUTION,
				topic_SubprobSolution_ptr
			)
		);

		pf_FilteredTopic* topic_SubprobSolutionFiltered_ptr = owned.adopt(new pf_FilteredTopic);
		string contentFilteredExpressionSubprobSolution = "rmpServiceId=" + to_string(thisService_id);
		string cftNameSubprobSolution = "Topic_SubprobSolution_Filtered";
		if (topic_SubprobSolutionFiltered_ptr->setContentFilteredTopic
		(
			participant_ptr,
			topic_SubprobSolution_ptr,
			contentFilteredExpressionSubprobSolution,
			cftNameSubprobSolution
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
		// as long as this RMP Service is running. Thus, if the Registration 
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

		// The quality of service for publishing pf_ReducedCosts.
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

		// Batch pricing puts every block's REDUCED_COSTS request on this
		// writer at once, so the topic carries several concurrent
		// per-instance samples instead of a strict one-at-a-time exchange.
		// The inherited KEEP_LAST(1) history would let a second sample
		// silently replace a first that has not been delivered yet, which on
		// a request/reply channel is an undetectable lost request. KEEP_LAST
		// at a depth well above the number of requests that can be
		// outstanding on one instance keeps that protection.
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
		// accumulates. 16 is 8x the protocol's maximum outstanding requests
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

		// Create a data writer for pf_ReducedCosts
		pf_ReducedCosts_Writer* reducedCostsWriter_ptr = owned.adopt(new pf_ReducedCosts_Writer);
		if (reducedCostsWriter_ptr->setWriter
		(
			participant_ptr,
			topic_ReducedCosts_ptr,
			publisher_ptr,
			dw_qos_priority
		) != 0)
		{
			teardownSetup(1);
			return 1;
		}
		// pf_Association.h: this master's REDUCED_COSTS
		// writer's match timeline (which children's readers it has matched, and
		// when -- named by the match trace's USER_DATA). Unset: nothing.
		{
			pfMessenger::REDUCED_COSTSDataWriter_var timelineWriter = reducedCostsWriter_ptr->getWriter();
			pf_TimelineStart("rc_writer", thisService_id, timelineWriter.in(), false);
		}
		constructsCourier_ptr->setReducedCostsWriter(reducedCostsWriter_ptr);

		// Create a topic and data writer for OVERALL_RESULTS, so the solver
		// manager can return each solve outcome to the service named by the
		// submitting application's RT command option.
		pf_Topic* topic_Results_ptr = owned.adopt(new pf_Topic);
		if (topic_Results_ptr->setTopic
		(
			participant_ptr,
			pf_Topic::pfTopicType::OVERALL_RESULTS
		) != 0)
		{
			teardownSetup(1);
			return 1;
		}

		// Reliable, but volatile: a results envelope is meaningful only to a
		// live waiter, and durable history would replay a previous campaign's
		// result to a late-joining application.
		DDS::DataWriterQos dw_qos_results;
		publisher_ptr->getPublisher()->get_default_datawriter_qos(dw_qos_results);
		dw_qos_results.reliability.kind = DDS::RELIABLE_RELIABILITY_QOS;
		dw_qos_results.durability.kind = DDS::VOLATILE_DURABILITY_QOS;
		// THE SUBMISSION GATE'S LEGS ARE ALWAYS NAMED (pf.gate.results_match_wait_s, pf_Config.h):
		// this master's results writer names itself in USER_DATA, so the application's gate can
		// name the master it has not matched. No switch: a writer that carried no name would
		// leave the gate able to count a missing master and not to say which.
		{
			const std::string resultsName = std::string(pf_ResultsMasterTag()) + to_string(thisService_id);
			dw_qos_results.user_data.value.length(static_cast<CORBA::ULong>(resultsName.size()));
			for (std::size_t c = 0U; c < resultsName.size(); c++)
			{
				dw_qos_results.user_data.value[static_cast<CORBA::ULong>(c)] = static_cast<CORBA::Octet>(resultsName[c]);
			}
		}

		pf_Results_Writer* resultsWriter_ptr = owned.adopt(new pf_Results_Writer);
		if (resultsWriter_ptr->setWriter
		(
			participant_ptr,
			topic_Results_ptr,
			publisher_ptr,
			dw_qos_results
		) != 0)
		{
			teardownSetup(1);
			return 1;
		}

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

		// Create a separate subscriber to be used for SUBPROB_SOLUTION data readers
		pf_Subscriber* subscriberSubprobSolution_ptr = owned.adopt(new pf_Subscriber);
		if (subscriberSubprobSolution_ptr->setSubscriber(participant_ptr) != 0)
		{
			teardownSetup(1);
			return 1;
		}

		//========================================
		// Setup "utilize" coordination mechansims
		//========================================
		
		// Create the pf_Utilize_Rmp: the queue the RMP listener pushes every
		// received pf_Rmp_Module onto and this main takes them from, oldest
		// first.
		pf_Utilize_Rmp* utilizeRmp_ptr = new pf_Utilize_Rmp;
		constructsCourier_ptr->setUtilizeRmp(utilizeRmp_ptr);

#if Debug_Output >= 1
		std::cout << "\nApp_Rmp_Service\n";
		std::cout << "Create the RMP solver manager\n";
#endif

		//=====================================
		// Create the RMP solver manager
		//=====================================

		int argc = 0;
		char** argv = nullptr;
		UtilParameters* utilParam_ptr;
		utilParam_ptr = new UtilParameters(argc, argv); // Not using DIP cmd line options
		// TBD: Read these parameters from dip_param.ini, with the following as defaults
		// if dip_param.ini is not present. Or use DIP's built-in param file facility?
		// 
		utilParam_ptr->Add(NULL, "doPriceCut", "1");
		utilParam_ptr->Add(NULL, "doCut", "0");
		utilParam_ptr->Add(NULL, "doDirect", "0");
		utilParam_ptr->Add(NULL, "instance", "Pf.mps");
		utilParam_ptr->Add(NULL, "blockfile", "Pf.block");
		utilParam_ptr->Add(NULL, "blockfileformat", "List");
		utilParam_ptr->Add(NULL, "DataDir", ".");
		utilParam_ptr->Add(NULL, "SolveRelaxAsIp", "0");

		// ENFORCE THE BRANCH IN THE MASTER.
		//
		// The two lines this block files are the two the fractional-root guard
		// needs. DIP's default
		// enforces a branching decision by bounding its LOCAL copy of a block
		// (BranchEnforceInSubProb = 1), which no remote PlasticFog child ever
		// reads -- so a branch below a fractional master is ignored by every
		// column priced there. Filing them turns the decision into ROWS of the
		// master, whose duals DIP folds into the reduced-cost vector it hands
		// the pricing hook (pf_BranchInMaster.h names the lines in DIP's own
		// source), so the branch reaches every child as a term in its own
		// objective.
		//
		// BOTH OR NEITHER: DecompAlgo's constructor throws unless exactly one
		// of the two flags is true (DecompAlgo.h:1046-1055).
		//
		// THIS IS THE RIGHT SITE AND NOT MERELY THE HISTORICAL ONE. This
		// utilParam is the one every app and algorithm in this process is built
		// from -- the root's dipSolver() and every mid inner campaign alike --
		// so one filing reaches every master of the process, and UtilParameters
		// never removes a key, so it also reaches every later campaign.
		//
		// UNSET -- every inherited run -- NOTHING IS FILED and DIP keeps its
		// own defaults, which is the configuration every earlier pass measured.
		// THE TolZero RULE (pf_EngineContract.h), ONE LINE: DIP's own TolZero, the threshold below which
		// createMasterProblem()/addVarsToPool() drop a master column's coefficient (default DecompEpsilon = 1e-6), filed at
		// 1e-12 for every master of this process. Unset: nothing is filed and DIP keeps its default.
		if (pf_EngineSeedFix()) utilParam_ptr->Add("DECOMP", "TolZero", pf_EngineSeedFixTolZeroText());
		if (pf_BranchInMasterEnabled())
		{
			utilParam_ptr->Add("DECOMP", "BranchEnforceInMaster", "1");
			utilParam_ptr->Add("DECOMP", "BranchEnforceInSubProb", "0");
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_BRANCH_IN_MASTER filed BranchEnforceInMaster=1"
				<< " BranchEnforceInSubProb=0 branch_trace="
				<< (pf_BranchTraceEnabled() ? 1 : 0) << "\n";
			    std::cout << pf_record.str();
			}
			std::cout.flush();
		}

		// DIP'S OWN PHASE LOG, RAISED FROM THE ENVIRONMENT.
		//
		// At its default levels DIP prints nothing about its phases.
		// PF_DIP_LOG_LEVEL and PF_DIP_LOG_DEBUG_LEVEL file DIP's own LogLevel
		// and LogDebugLevel (DecompParam.h members, read by getSettingsImpl())
		// under the DECOMP section Add(NULL, ...) files into. This
		// utilParam is the one every app and algorithm in this process is built
		// from -- the root's dipSolver() and every mid inner campaign
		// alike (runMidInnerCampaign() builds its pf_DecompApp from it) -- so
		// it is read once, here. LogLevel >= 2 prints DIP's per-round
		// "Processing Node ... phase=" line (DecompAlgo.cpp, processNode());
		// LogDebugLevel >= 3 adds PHASEIN / PhaseOut and the price counters
		// (phaseUpdate()).
		//
		// Unset, empty or 0 files NOTHING, so DIP keeps its defaults (0, 0).
		// A value that is not a whole
		// number >= 0 is refused with a warning and treated as 0.
		{
			const auto readDipLevel = [](const char* variable) -> int
			{
				const char* const rawValue = std::getenv(variable);
				if (rawValue == nullptr || rawValue[0] == '\0') return 0;
				char* parseEnd = nullptr;
				errno = 0;
				const long parsed = std::strtol(rawValue, &parseEnd, 10);
				if (errno != 0 || parseEnd == rawValue || *parseEnd != '\0'
					|| parsed < 0L || parsed > 100L)
				{
					PF_LOG_WARNING_NATIVE(
						pf_ErrorCategory::Configuration,
						pf_ErrorCodes::InvalidConfiguration,
						"variable=" << variable << "; value=" << rawValue,
						"A DIP log level override is not a whole number from 0 to 100; DIP keeps its default.");
					return 0;
				}
				return static_cast<int>(parsed);
			};
			const int dipLogLevel = readDipLevel("PF_DIP_LOG_LEVEL");
			const int dipLogDebugLevel = readDipLevel("PF_DIP_LOG_DEBUG_LEVEL");
			if (dipLogLevel > 0)
			{
				utilParam_ptr->Add(NULL, "LogLevel", std::to_string(dipLogLevel).c_str());
			}
			if (dipLogDebugLevel > 0)
			{
				utilParam_ptr->Add(NULL, "LogDebugLevel", std::to_string(dipLogDebugLevel).c_str());
			}
			if (dipLogLevel > 0 || dipLogDebugLevel > 0)
			{
				PF_LOG_INFO_NATIVE(
					pf_ErrorCategory::Configuration,
					pf_ErrorCodes::InvalidConfiguration,
					"phase=setup; dip_log_level=" << dipLogLevel
						<< "; dip_log_debug_level=" << dipLogDebugLevel,
					"DIP's log levels were raised from the environment for this process.");
			}
		}

#if Debug_Output >= 1
		std::cout << "\nApp_Rmp_Service\n";
		std::cout << "About to call: new pf_RmpService_Solver_Manager(utilParam_ptr)\n";
#endif
		pf_RmpService_Solver_Manager* solverManager_ptr
			= new pf_RmpService_Solver_Manager(utilParam_ptr);

#if Debug_Output >= 1
		std::cout << "\nApp_Rmp_Service\n";
		std::cout << "Returned from: new pf_RmpService_Solver_Manager(utilParam_ptr)\n";
#endif

		constructsCourier_ptr->setRmpSolverManager(solverManager_ptr);

		// THIS MAIN'S WAY OUT once DDS is up -- the error
		// returns below as well as the normal end. The participant is deleted
		// (deleteParticipant(), never an orderly departure, on an
		// error path), and only then are the wrappers freed: the mid's faces
		// (the manager's) and this main's own, the last made first.
		const auto teardownAndRelease = [&](int code)
		{
			pf_TimelineStopAll();   // THE TEARDOWN: no association poller may read DDS once the participant is emptied (pf_Association.h)
			participant_ptr->deleteParticipant();
			pf_ExitGuard::arm(code, "rmp");
			pf_ExitGuard::runVendorShutdown([]() { TheServiceParticipant->shutdown(); });
			solverManager_ptr->releaseMidFaces();
			owned.releaseAll();
		};

		// Give the solver manager the results writer created above.
		solverManager_ptr->setResultsWriter(resultsWriter_ptr->getWriter());

		// Ruling P4's escalation channel. Created next to the results writer
		// and for the same reason: a failure that only reaches this service's
		// stderr has not reached the application that is waiting on it.
		pf_ServiceStatus_Writer* statusWriter_ptr = owned.adopt(new pf_ServiceStatus_Writer);
		if (statusWriter_ptr->setWriter(participant_ptr, publisher_ptr) == 0)
		{
			solverManager_ptr->setStatusWriter(statusWriter_ptr);
		}

		//=====================================
		// Setup readers / listeners / handlers
		//=====================================

		// Create pf_SubprobSolution_Reader (which creates a pf_SubprobSolution_Listener).
		// The topic is filtered on this RMP Service's ID.

		// Setup the SUBPROB_SOLUTION message Quality of Service (QoS) configuration
		// specifying reliable transport and local durability. (Note: We also use hi pri
		// qos for SUBPROB_SOLUTION messages, but hi pri only applies to data writer side.)
		DDS::DataReaderQos dr_qos_subprob_solution;
		subscriberSubprobSolution_ptr->getSubscriber()->get_default_datareader_qos(dr_qos_subprob_solution);
		dr_qos_subprob_solution.reliability.kind = DDS::RELIABLE_RELIABILITY_QOS;
		dr_qos_subprob_solution.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;

		// Batch pricing means several subproblem services reply at once, so
		// this reader can be handed a burst rather than one sample at a time.
		// KEEP_LAST(1) would drop every reply but the newest whenever two land
		// between listener callbacks; on a reliable request/reply channel that
		// is a lost reply and, downstream, a block priced locally for no
		// reason. See the matching change on the writer side.
		dr_qos_subprob_solution.history.kind = DDS::KEEP_ALL_HISTORY_QOS;
		dr_qos_subprob_solution.resource_limits.max_samples_per_instance = 64;
		// The requested half of the liveliness contract.
		//
		// Requested lease 15s against the writers' offered 5s. OFFERED <=
		// REQUESTED keeps the QoS compatible, and the 3x margin means a peer has
		// to miss three assertions before it is declared not-alive, so one
		// delayed assertion cannot produce a spurious loss report.
		dr_qos_subprob_solution.liveliness.kind = DDS::AUTOMATIC_LIVELINESS_QOS;
		dr_qos_subprob_solution.liveliness.lease_duration.sec = 15;
		dr_qos_subprob_solution.liveliness.lease_duration.nanosec = 0;

		// Create pf_SubprobSolution_Reader
		pf_SubprobSolution_Reader* subprobSolutionReader_ptr = owned.adopt(new pf_SubprobSolution_Reader);
		int retVal;
		retVal = subprobSolutionReader_ptr->setReader
		(
			participant_ptr,
			topic_SubprobSolutionFiltered_ptr,
			subscriberSubprobSolution_ptr,
			dr_qos_subprob_solution
		);
		// A failed reader creation is fatal: without it this service can never
		// receive the subproblem solutions it exists to collect.
		if (retVal != 0)
		{
			teardownAndRelease(1);
			return 1;
		}

		// Give the cost listener the solver manager whose batch reply table it
		// routes replies into. Must follow setReader(), which is what creates
		// the listener.
		subprobSolutionReader_ptr->setSolverManager(solverManager_ptr);

		//=====================================
		// The resource-directed pair.
		//
		// Created UNCONDITIONALLY, not on discovery of a resource module, and
		// that is deliberate: the entities have to exist before the first
		// sample can be matched, and whether this service will be handed a
		// resource module is not knowable at startup -- an RMP service is
		// durable and may be handed one on a later submission. Two idle DDS
		// entities cost nothing; a missing one costs the first round.
		//
		// The manager still refuses to run a resource campaign unless the
		// module's own boundary attributes say resource_directed, so a
		// price-only constellation behaves exactly as before.
		//=====================================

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

		// Same QoS as the pricing request channel, for the same reasons: an
		// allocation is a REQUEST on a request/reply pair, KEEP_ALL so a second
		// request cannot silently replace an undelivered first, and the offered
		// half of the liveliness contract so a child whose process dies is
		// detected without waiting out the reply deadline.
		pf_ResourceAllocation_Writer* resourceAllocationWriter_ptr =
			owned.adopt(new pf_ResourceAllocation_Writer);
		if (resourceAllocationWriter_ptr->setWriter
		(
			participant_ptr,
			topic_ResourceAllocation_ptr,
			publisher_ptr,
			dw_qos_priority
		) != 0)
		{
			teardownAndRelease(1);
			return 1;
		}
		solverManager_ptr->setResourceAllocationWriter(resourceAllocationWriter_ptr);

		// The response half, filtered on this RMP service's id exactly as the
		// SUBPROB_SOLUTION reader is.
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

		pf_FilteredTopic* topic_ResourceResponseFiltered_ptr = owned.adopt(new pf_FilteredTopic);
		string contentFilteredExpressionResourceResponse =
			"rmpServiceId=" + to_string(thisService_id);
		string cftNameResourceResponse = "Topic_ResourceResponse_Filtered";
		if (topic_ResourceResponseFiltered_ptr->setContentFilteredTopic
		(
			participant_ptr,
			topic_ResourceResponse_ptr,
			contentFilteredExpressionResourceResponse,
			cftNameResourceResponse
		) != 0)
		{
			teardownAndRelease(1);
			return 1;
		}

		// SHARED WITH THE SOLVER MANAGER BY SETTER, NOT THROUGH THE COURIER,
		// and the difference is measurable rather than stylistic.
		//
		// This service's own use of the topic is as a WRITER: a resource master
		// addressing its children. A MID additionally needs a RESOURCE_ALLOCATION
		// *reader* -- the face its own parent writes to -- and the solver manager
		// creates that lazily, in ensureMidResourceFaces(), the first time a
		// module carrying pf.mid.parent_paradigm = resource_directed arrives. It
		// cannot create the topic itself without duplicating one the participant
		// already has, so the topic has to reach it from here.
		//
		// BOTH HALVES OF THIS ARE MEASURED. Without the topics the first document
		// to reach a mid's face fails at ensureMidResourceFaces() with
		//   resource_allocation_topic_present=0; resource_response_topic_present=0
		// and its constellation hangs waiting for a mid that never answers.
		// addTopicByType(), which is how REDUCED_COSTS and SUBPROB_SOLUTION reach
		// a mid, would break pf005x, because
		// pf_Constructs_Courier::addTopicByType() NARRATES the whole table to
		// stdout and a price-directed ROOT's stream would start saying
		// "RESOURCE_ALLOCATION". tests/e2e/assert_mixed.sh's composition
		// invariant catches it (rmp.out:RESOURCE_ALLOCATION=2), and it is right
		// to: the invariant is that a price root never learns its child's
		// paradigm, and it excludes the ONE topic-plumbing line by exact text
		// rather than by term. A setter carries the pointer and says
		// nothing, so the invariant keeps its teeth.
		solverManager_ptr->setResourceTopics
		(
			topic_ResourceAllocation_ptr,
			topic_ResourceResponse_ptr
		);

		pf_ResourceResponse_Reader* resourceResponseReader_ptr =
			owned.adopt(new pf_ResourceResponse_Reader);
		// Fatal: without this reader the RMP service can never hear a resource response.
		if (resourceResponseReader_ptr->setReader
		(
			participant_ptr,
			topic_ResourceResponseFiltered_ptr,
			subscriberSubprobSolution_ptr,
			[solverManager_ptr](const pf_ResponseSnapshot& snapshot)
			{
				solverManager_ptr->onResourceResponse(snapshot);
			},
			thisService_id,
			dr_qos_subprob_solution
		) != 0)
		{
			teardownAndRelease(1);
			return 1;
		}
		// The resource responses' listener learns its
		// writers' handles and marks this master's peer-liveness set.
		resourceResponseReader_ptr->listener()->setPeerLiveness(&solverManager_ptr->peerLiveness());


		// The CHILD-STATUS channel: the DataReader that lets a master hear its
		// children's status records, and onChildLifecycleStatus()'s
		// production caller.
		//
		// Created on BOTH kinds of RMP service, not just a mid. The root
		// needs it for exactly the same reason -- a paused leaf under a flat
		// topology must not cost the root its full reply deadline -- and the
		// relay half is gated on m_IsMid inside the manager rather than on
		// which service happened to create a reader.
		//
		// THE HOOK FIRST. The listener is created, the
		// manager installs its arrival hook on it, and only then does the DDS
		// reader exist -- and all of it before the RMP module reader below, so
		// nothing this service reads can reach a listener whose hook is not
		// there yet (with the DataReader first, a sample in that
		// window would read a half-assigned std::function or be queued without
		// the hook, which is where readiness records are noted).
		pf_Child_Status_Reader* childStatusReader_ptr
			= owned.adopt(new pf_Child_Status_Reader);
		pf_Child_Status_Listener* const childStatusListener_ptr =
			childStatusReader_ptr->createListener(thisService_id);
		// THE MEMBERSHIP GATE, on before the DataReader
		// exists: this master queues, and offers its hook, only its own
		// children's records (pf_Child_Status_Listener.h). Its children are
		// learned from every module as it arrives, on the RMP listener's
		// thread and before the module is queued for main.
		childStatusListener_ptr->gateOnMembership();
		// Through the manager, so the readiness table admits
		// them before the listener releases a held record into the hook.
		utilizeRmp_ptr->setOnArrival(
			[solverManager_ptr](pf_Rmp_Module& module)
			{
				std::vector<unsigned long long> children;
				for (const std::pair<unsigned long long, unsigned long long>& child
					: module.getAssociatedSubprobServices())
				{
					children.push_back(child.second);
				}
				solverManager_ptr->admitChildren(children);
				// An update's republished module arriving
				// while a rider wait is open is recorded (once per wait).
				solverManager_ptr->noteRiderWaitModuleArrival(module);
			});
		// THE ADMISSION OBSERVER, on the same
		// listener thread after every offer to the queue: the manager tells a
		// root's submitting application that its submission waits, or that it
		// is refused at the queue's bound (the NACK). The observer changes
		// neither the queue, its bound nor its order; main takes the oldest module, one per
		// turn of the loop below, and manage() runs one campaign to its end
		// before the next is taken -- which is the order of service.
		utilizeRmp_ptr->setOnAdmission(
			[solverManager_ptr](const pf_RmpAdmission& admission)
			{
				solverManager_ptr->onModuleAdmission(admission);
			});
		solverManager_ptr->setChildStatusListener(childStatusListener_ptr);
		if (childStatusReader_ptr->setReader(
				thisService_id,
				participant_ptr,
				subscriber_ptr) != 0)
		{
			// No reader, so no listener is wired: the manager hears no child.
			solverManager_ptr->setChildStatusListener(nullptr);
		}

		// Setup the RMP data reader Quality of Service (QoS) configuration
		// specifying reliable transport. Note that reliable transport 
		// is not the default setting for data reader QoS, 
		// although it is the default setting for data writer QoS.
		DDS::DataReaderQos dr_qos_rmp;
		subscriber_ptr->getSubscriber()->get_default_datareader_qos(dr_qos_rmp);
		dr_qos_rmp.reliability.kind = DDS::RELIABLE_RELIABILITY_QOS;
		dr_qos_rmp.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;

		// Create an RMP reader. This creation process spawns the RMP listener,
		// which pushes every module it receives onto the pf_Utilize_Rmp queue
		// (reached through constructsCourier_ptr) and returns; the main loop
		// below takes them.
		pf_RmpService_Rmp_Reader* rmpReader_ptr = owned.adopt(new pf_RmpService_Rmp_Reader);
		// Fatal: without this reader the RMP service can never receive its module.
		DDS::DataReaderListener_var rmpListener_var = rmpReader_ptr->setReader
		(
			topic_RmpFiltered_ptr,
			dr_qos_rmp,
			constructsCourier_ptr
		);
		if (CORBA::is_nil(rmpListener_var.in()))
		{
			teardownAndRelease(1);
			return 1;
		}

		// The control channel: the DataReader of topic_CommandsFiltered_ptr, through
		// which the control commands addressed to this RMP service arrive.
		//
		// The listener is thin (validate recipient, copy, enqueue, return);
		// commands are applied on the service thread by pumpControlCommands(),
		// and during a solve by the pricing round boundary.
		DDS::DataReaderQos dr_qos_commands;
		subscriber_ptr->getSubscriber()->get_default_datareader_qos(dr_qos_commands);
		dr_qos_commands.reliability.kind = DDS::RELIABLE_RELIABILITY_QOS;
		dr_qos_commands.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;

		pf_Control_Commands_Reader* commandsReader_ptr
			= owned.adopt(new pf_Control_Commands_Reader);
		// Fatal, as at a leaf: without this reader the master can be neither paused nor stopped, and its parent's
		// abandon never reaches it.
		bool commandsReaderSetUp = (commandsReader_ptr->setReader(
				thisService_id,
				participant_ptr,
				topic_CommandsFiltered_ptr,
				subscriber_ptr,
				dr_qos_commands) == 0);
		if (pf_Chaos::instance().fail_channel_setup)   // test-only: the setup reads as failed
		{
			pf_Chaos::applied("fail_channel_setup", 0UL);
			commandsReaderSetUp = false;
		}
		if (!commandsReaderSetUp)
		{
			PF_LOG_ERROR_NATIVE(
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportEntityCreationFailed,
				"service_id=" << thisService_id,
				"The RMP service could not set up its control-commands reader, so no pause, stop or abandon could "
				"reach it; it does not register.");
			teardownAndRelease(1);
			return 1;
		}
		solverManager_ptr->setCommandsListener(commandsReader_ptr->getListener());

		// The abandon verb a master sends its children at a
		// campaign's terminal goes out on this service's PF_COMMANDS writer --
		// the one its registration and heartbeat already use.
		solverManager_ptr->setCommandsWriter(commandsWriter_ptr);

		solverManager_ptr->setStopFlag(&g_StopRequested);

		//=====================================
		// Register this RMP Service
		//=====================================

		// THE ANNOUNCEMENT is the heartbeat's (pf_Heartbeat.h).
		// The ADD -- "A" thisService_id, of type ("T") RMP Service ("R") --
		// is built from it, and so is every heartbeat, which carries the same
		// fields after its "B": a Register that lost this row rebuilds it from
		// the first heartbeat it hears. The heartbeat also re-sends this ADD when
		// a restarted Register asks every registrant to announce itself again.
		pf_Heartbeat::announceAs(thisService_id, "R", commandsWriter_ptr);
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

		// Loop while handling pf_Rmp_Module's that are published to this service.
		while (!g_StopRequested.load(std::memory_order_relaxed))
		{
			solverManager_ptr->pumpControlCommands();

			// Wait for a pf_Rmp_Module on the pf_Utilize_Rmp queue. The
			// pf_RmpService_Rmp_Listener pushes every module published to this
			// service and returns. Here in the main program of the
			// RMP Service, we respond to the receipt of the pf_Rmp_Module by passing
			// it on to the manage() method of the pf_RmpService_Solver_Manager (which will
			// perform such actions as setting up and solving the RMP).
			while (utilizeRmp_ptr->empty() && !g_StopRequested.load(std::memory_order_relaxed))
			{
				// A MID's upward face is serviced HERE, on this thread.
				//
				// When this service's module is a mid, its parent prices it
				// over REDUCED_COSTS exactly as it prices a leaf. The listener
				// snapshots and enqueues and returns -- nothing solves on an
				// OpenDDS receive thread -- so the inner pricing campaign has
				// to run on a thread of the service's own, and this wait is the
				// only one a mid is in when a request arrives: a mid master
				// half carries no cmd_SOLVE, so manage() returns after
				// cmd_SETUP instead of entering a campaign of its own.
				//
				// The call drains whatever is queued and returns; it does not
				// block, so the module path above keeps its latency.
				// Control commands, drained on this thread. While the
				// service is idle this is the only drain point; during a solve
				// the pricing round boundary takes over, because this loop is
				// then inside dipSolver().
				solverManager_ptr->pumpControlCommands();

				solverManager_ptr->pumpMidPricingEvents(constructsCourier_ptr);

				// The upward RESOURCE face's twin drain, in the same place and
				// on the same thread. A service whose module is not a
				// resource-parented mid (no pf.mid.parent_paradigm stamp, which
				// the builder sets only under a resource_directed boundary) has
				// no allocation queue and this returns immediately.
				solverManager_ptr->pumpMidAllocationEvents(constructsCourier_ptr);

				// The child-status channel's drain, in the
				// same place: the records the membership gate held for a service
				// that never became this master's child age out, and the drop
				// counter is reported at a bounded cadence
				// (PF_CHILD_STATUS dropped_foreign=<n> ...).
				childStatusListener_ptr->idleDrain();

				// 2 ms keeps this poll off a full core; the wait is still sub-frame.
				std::this_thread::sleep_for(std::chrono::milliseconds(2));
			}

			// A stop is requested while waiting, so leave without trying to
			// manage an pf_Rmp_Module that is never received.
			if (g_StopRequested.load(std::memory_order_relaxed))
			{
				break;
			}

			// Call manage() with the OLDEST pf_Rmp_Module waiting on the queue, one
			// per turn of this loop, so the drains above run between two modules
			// as between two arrivals. A module
			// that arrived while the previous one is managed waits its turn
			// here instead of in the listener.
			pf_Rmp_Module* const arrivedModule_ptr = utilizeRmp_ptr->takeOldest();
			// OWNERSHIP: the listener allocated this pf_Rmp_Module and hands it off
			// here; the solver manager takes ownership of it on receipt and keeps it
			// (as m_RmpToSolve_ptr, backed by m_RmpsToSolve) across iterations. A
			// replacement module is retired only at quiescence, never mid-solve, and
			// releaseModules() below frees whatever is still held at shutdown. See
			// docs/design/pf_commands_ownership.md section 6.
			solverManager_ptr->manage(arrivedModule_ptr, constructsCourier_ptr);

			// No break. This service is DURABLE: it goes back to waiting for the
			// next pf_Rmp_Module, so a second submission is served by the same set
			// of processes instead of needing the constellation restarted. Re-entry
			// on a module the machine has already completed is the state machine's
			// business (st_COMPLETED: cmd_SOLVE reruns, cmd_UPDATE applies updates),
			// not this loop's -- which is why there is no special case here.
			//
			// No trailing sleep either: control returns to the top of the outer loop
			// and immediately re-enters the inner wait above, which already sleeps
			// 2 ms per turn. A second sleep here would only add latency to the next
			// submission.

			// TBD: Allow the app to publish a pf_Rmp_Module carrying cmd_STOP, which
			// should halt any running solve and leave this loop. Today SIGINT and
			// SIGTERM are the supported way out, and they run the same cleanup path.
			//
			// TBD: The cmd_START command must be able to restart this service. That's
			// going to involve logging in with the IP address and credentials, and
			// starting the RMP Service.
		}

		if (g_StopRequested.load(std::memory_order_relaxed))
		{
			std::cout << "\nShutting down on signal...\n";
			pf_Hosting::exitRecord();   // its hosting record at this point: a teardown that ends the process early must not lose it (pf_Hosting.h)
		}

		// Joined BEFORE the participant goes away: the heartbeat thread
		// publishes through a writer this participant owns.
		heartbeat.stop();

		// Shutdown half of the module-ownership contract: free every pf_Rmp_Module
		// the manager adopted. The loop has exited, so nothing is mid-solve.
		// THE ASSOCIATION POLLERS STOP BEFORE THE CAMPAIGN'S OBJECTS ARE RELEASED. A poller walks this participant's
		// matched subscriptions (pf_Association.h); none may be inside that walk while the modules, and the writers the walk
		// stands on, are let go. The teardown below stops them once more, for the paths that reach it without this line.
		pf_TimelineStopAll();
		solverManager_ptr->releaseModules();

		// the departure: this master's parent is told it is going, before its participant's teardown disposes its
		// instances and the point of no return (pf_ServiceDeparture.h)
		pf_WriteDeparture(statusWriter_ptr, thisService_id, "rmp:" + std::to_string(thisService_id), "rmp");
		teardownAndRelease(0);
		// main's reference to the RMP_MODULE listener, after its reader.
		rmpListener_var = DDS::DataReaderListener::_nil();
		exit(0);
	}
	catch (const CORBA::Exception& e)
	{
		e._tao_print_exception("Exception caught in ACE_TMAIN() for RMP Service:");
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
		    pf_record << "ERROR: Standard exception caught in ACE_TMAIN() for RMP Service: " << e.what() << "\n";
		    std::cerr << pf_record.str();
		}
		::pf_error_detail::terminateImmediately(1);
	}
	catch (...)
	{
		std::cerr << "ERROR: Unknown exception caught in ACE_TMAIN() for RMP Service.\n";
		::pf_error_detail::terminateImmediately(1);
	}
}

#endif