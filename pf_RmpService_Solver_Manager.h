//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include "pf_Clock.h"
#include <cstdint>
#include <iostream>
using namespace std;

// The ACE ORB (TAO) infrasturcture support for DCPS 
#include <dds/DdsDcpsInfrastructureC.h>
#include <dds/DdsDcpsPublicationC.h>
#include <dds/DdsDcpsSubscriptionC.h>

// OpenDDS support for setting QoS policies, with defaults
#include <dds/DCPS/Marked_Default_Qos.h>
#include <dds/DCPS/Service_Participant.h>
#include <dds/DCPS/WaitSet.h>

// OpenDDS support for discovery
#include <dds/DCPS/StaticIncludes.h>
#ifdef ACE_AS_STATIC_LIBS
#  include <dds/DCPS/RTPS/RtpsDiscovery.h>
#  include <dds/DCPS/transport/rtps_udp/RtpsUdp.h>
#endif

#include "MessengerTypeSupportImpl.h"

// Generated type support for PlasticFog, e.g. RMP and subproblems
#include "MessengerTypeSupportImpl.h"



//===========================================================================//
#include <coin/UtilGraphLib.h>
#include <coin/UtilMacros.h>
#include <coin/UtilParameters.h>
//===========================================================================//
#include <coin/AlpsDecompModel.h>
//===========================================================================//
#include <coin/Decomp.h>
#include <coin/DecompApp.h>
#include <coin/DecompAlgoC.h>
#include <coin/DecompAlgoPC.h>
#include <coin/DecompAlgoRC.h>
#include <coin/DecompCut.h>
#include <coin/DecompVar.h>
//===========================================================================//
#include <coin/UtilTimer.h>

class pf_DecompApp;
struct pf_RmpAdmission;   // pf_Utilize_Rmp.h

#include "pf_Globals.h"

#include "pf_MidPool.h"   // the mid's column pool (512 per block, 8 offered per round) and the parent-trace and alpha hooks
#include "pf_FarmOnPool.h"   // the farm on top of the pool: alignment, threads, supplier campaigns, the dry-pool condition
#include "pf_OraclePlacement.h"      // the oracle's placement, the mid's full point, the per-campaign statistics and the fused LP's cache
#include "pf_CandidateLedger.h"       // the candidate check's and the mid ledger's types and wire words
#include "pf_OracleConfirm.h"     // the oracle's dual step, confirm level and wait, the re-solve and the re-ask loop's stop, and the warm basis hook
#include "pf_SubtreeModel.h"   // model gathering: the subtree's model text, its chunks and the per-node store
#include "pf_WindowBound.h"            // the window's bound: its choice, the shipped-model condition and its cold LP solve
#include "pf_MipNoPoint.h"            // what the fused MIP does when it finds no point (pf.oracle.mip_no_point)
#include "pf_SubprobSolution.h"
#include "pf_SubprobSolution_Reader.h"
#include "pf_DecompApp.h"
#include "pf_ReplyTable.h"

// The resource-directed (Benders) binding. The loop, the per-round
// mailboxes, and the DDS-free attribute reader that decides whether this
// module is a resource master at all.
#include "pf_BendersMaster.h"
// The in-process pricing core for a block designated
// placement.local. DDS-free by construction (see pf_LocalPricing.h), which is
// what lets the column arithmetic this manager depends on be proved against a
// hand computation in a unit target with no constellation.
#include "pf_LocalPricing.h"
#include "pf_ResourceDrive.h"
#include "pf_ResponseTable.h"
// The wire halves the MASTER owns: it writes allocations and reads responses.
// Split by direction, so a leaf never links the master's half.
#include "pf_ResourceAllocation_Writer.h"
#include "pf_ResourceResponse_Listener.h"
// THE UPWARD RESOURCE FACE (BOO-SIZE "the upward RESOURCE face"). A MID under a
// resource-directed parent is a Benders master that is also somebody's CHILD, so
// it needs the half the direction split above says a master never carries: it
// READS allocations and WRITES responses. That is not a hole in the split -- the
// split is about DIRECTION, and a mid genuinely faces both ways. The classes are
// the leaf's, reused unmodified (both are DDS-thin and manager-free by
// construction: pf_ResourceAllocation_Listener takes a std::function sink for
// exactly this reason, and pf_AllocationWatermark_Tests already links it into a
// target with no manager at all).
#include "pf_ResourceAllocation_Reader.h"
#include "pf_ResourceResponse_Writer.h"



#include "pf_Control_Commands_Listener.h"
#include "pf_Child_Status_Listener.h"
#include "pf_Shared.h"
#include "pf_ReadinessTable.h"
#include "pf_ChildRefusalBook.h"
#include "pf_PeerLiveness.h"      // the peer-liveness set
#include "pf_SubstitutionsBelow.h"   // what a mid priced below it
#include "pf_ReplyDeadline.h"
#include "pf_RetryWait.h"

#include <atomic>
#include <csignal>
#include <deque>
#include <map>
#include <memory>
#include <set>
#include <vector>

class pf_Commands_Writer;
#include "pf_FilteredTopic.h"
#include "pf_ReducedCosts.h"
#include "pf_Rmp_Module.h"
#include "pf_ServiceId_Manager.h"
// --- pf_zimpl seam begin ---
#include "pf_ZimplSeam.h"
// --- pf_zimpl seam end ---
#include "pf_Subprob_Writer.h"
#include "pf_Subprob_Module.h"
#include "pf_Topic.h"
#include "pf_MidPricing.h"
#include "pf_SubprobEventQueue.h"
#include "pf_Utilize_SubprobSolution.h"

// The mid's upward face holds these only as pointers, and two of them
// (pf_ReducedCosts_Reader, and pf_SubprobSolution_Writer through it) include
// pf_Constructs_Courier.h, which includes this header. Forward declarations
// break that cycle; the definitions are included in the .cpp, which is the
// only place the objects are constructed.
class pf_ReducedCosts_Reader;
class pf_SubprobSolution_Writer;
class pf_Subscriber;
class pf_Utilize_ReducedCosts;

class pf_Constructs_Courier;

#include "pf_Constructs_Courier.h"
#include "pf_DeferredCommandQueue.h"
#include "pf_Results_Gateway.h"
#include "pf_Results_Types.h"
#include "pf_SolverStateMachine.h"

// Only the .cpp needs the escalation writer's definition; forward declared here
// so this header stays independent of the generated PF_SERVICE_STATUS layout.
class pf_ServiceStatus_Writer;

#include <mutex>
#include <string>

class pf_RmpService_Solver_Manager
{

public:

	UtilParameters* m_UtilParam_ptr = nullptr;

	DecompApp* m_DecompApp_ptr = nullptr;       // Pointer to bass class
	pf_DecompApp* m_PfDecompApp_ptr = nullptr;  // Pointer to derived class

	/**
	* THE REPLY TABLE'S SLOT. The batch-pricing reply
	* table owned by m_PfDecompApp_ptr, republished here so
	* pf_SubprobSolution_Listener and the child-status hook can reach it from
	* OpenDDS threads. Main stores the application's table where the application
	* is set up (setupRmp() at a root, runMidInnerCampaign() at a mid) and null
	* FIRST in retireDecompApp(), which then deletes the application; a callback
	* loads the slot once and works on its copy, so the table dies with its last
	* holder. T is not const: the table is a state object both sides mutate and
	* keeps its own mutex (docs/design/shared_object_rule.md s3). Null while no
	* application exists.
	*/
	pf_Shared<pf_ReplyTable> m_ReplyTable;

	/**
	* One routing decision per (child, iteration, cause).
	*
	* Consulted at onChildStatusArrived()'s entry, above the price/resource
	* branch, so the master never re-routes the failure records it published
	* itself -- recordNoSolution() and recordAbortEscalation() put the
	* CHILD's id in originServiceId, which is why the listener's own
	* `origin != me` guard lets them back in. Cleared by retireDecompApp().
	*/
	pf_StatusEchoGuard m_StatusEchoGuard;

	/**
	* INVARIANT 2. A pause command ack (iterCount 0) that
	* RELEASED a live request is that request's answer: the hook retires the
	* slot, registers (child, N, paused) with the echo guard and records the
	* promotion block -> N here; the drain parks ONE outcome at iteration N
	* for it and erases the entry. An ack with no entry released nothing and
	* parks nothing. Written on the DDS thread, read on the DIP thread;
	* cleared by retireDecompApp(), where the guard is.
	*/
	std::mutex m_PausePromotionMutex;
	std::map<int, unsigned long> m_PausePromotions;

	double* m_objective = nullptr;
   
private:

	int m_ArtificialStart = 10;

	unordered_map <string, int> m_fn_2_col;
	unordered_map <string, string> m_abbr_2_fn;

	/**
	* Decision variables that genBlockFile() assigned to NO block, by full name.
	*
	* At a root these are the model's global variables. At a MID they are its
	* INTERFACE columns: the ones its parent prices and it reports on, which are
	* by construction the columns that belong to none of its children. This is
	* the mid's reply key set -- see the comment at the recording site.
	*/
	std::set<std::string> m_UnblockedVarFullNames;

	unsigned long long m_RmpServiceId;

	unordered_map <unsigned long long, int > m_Id2Block;

	struct BlkAndFn
	{
		int blk;
		string fn;
	};

	/*
	* Indexing scheme for redCostX, organized by block number.
	* redCostX is an argument to solveRelaxed(). This indexing scheme
	* is reused every time solveRelaxed() is called for a new block.
	* The indexing structure is constructed in genBlockFile(), based on the
	* Zimpl-generated .tbl file for the RMP. Blocks are numbered sequentially,
	* starting at 0 for the RMP, 1 for the first subprob, etc.
	*
	* Example: Assume these .tbl var IDs occur in order: [1 1 2 2 3 3 1 2 3]
	*
	* then m_RedCost_Idx = 1:[1+var_full_name 2+vfn 7+vfn], 2:[3+vfn 4+vfn 8+vfn], 3:[5+vfn 6+vfn 9+vfn]
	*/
	unordered_map <int, vector<pfDecomp_ns::IdxAndFn>> m_RedCostX_idx;

	bool genBlockFile();

	pf_Constructs_Courier* m_ConstructsCourier_ptr = nullptr;

	/**
	* A queue for storing commands that have been received, but are not
	* acted upon immediate. These commands are queued up in order to allow
	* higher-priority tasks to proceed, typically the actual solve operation
	* which sends a reduced-cost vector out to the subproblems and takes a
	* column proposal back from each of them.
	*/
	pfCmd_ns::pfCmdQueue m_CmdQueue;

	/**
	* The collection of pf_Rmp_Module's that are currently loaded into memory. Any of
	* these pf_Rmp_Module's can be designated as the current pf_Rmp_Module to solve, by
	* assigning the pointer to m_RmpToSolve_ptr.
	*/
	vector <pf_Rmp_Module*> m_RmpsToSolve;

	/**
	* The current pf_Rmp_Module to solve.
	*/
	pf_Rmp_Module* m_RmpToSolve_ptr = nullptr;

	/**
	* DDS wait condition.
	*/
	DDS::StatusCondition_var m_Condition;

	/**
	* DDS wait set which may contain multiple condition objects.
	*/
	DDS::WaitSet_var m_Ws = new DDS::WaitSet;

	/**
	* A DDS match occurs when a data writer and data reader match, i.e. they
	* have the same topic with a compatible QoS structure. 
	*/
	DDS::PublicationMatchedStatus m_Matches;

	/**
	* A collection of DDS wait conditions.
	*/
	DDS::ConditionSeq m_Conditions;

	// TBD: These should be setable/getable with Pf Messages.
	/**
	* A collection of DDS wait conditions.
	*/
	DDS::Duration_t m_SubscriberAvailable_Timeout = { PF_DDS_MATCH_WAIT_SECONDS, 0 };
	DDS::Duration_t m_SamplesAcknowleged_Timeout  = { PF_DDS_ACK_WAIT_SECONDS, 0 };

	void queueHandler();

	//=====================================================================
	// Formal state machine
	//
	// The machine is the ONLY writer of solver state. The module's
	// m_RmpSolverState is mirrored from the machine after every applied
	// transition so that existing readers of the module field keep working.
	//
	// m_MachineMutex is held for the duration of a dispatch -- the transition
	// lookup AND the guard it resolves -- and resolveGuard("setup_successful")
	// IS setupRmp(): the Zimpl compile, its file I/O and the retirement of the
	// previous module all run under this lock. What runs
	// after the dispatch returns and the lock is released is the action body:
	// dipSolver(), every DDS publish and every reply wait are outside it, and
	// the machine's action sink is a trace sink only. No
	// second thread takes the lock: every
	// dispatch runs on the service's own thread. A dispatch added on a DDS
	// thread would wait behind a whole setup -- a compile, seconds -- and stall
	// every listener sharing that thread for as long.
	//=====================================================================

	pf_SolverStateMachine m_Machine;
	pf_DeferredCommandQueue m_DeferredQueue;
	mutable std::mutex m_MachineMutex;

	/**
	* The per-subproblem missing-subproblem policy. Resolution and its
	* precedence chain live in pf_FailurePolicyTable; see
	* docs/design/DESIGN_FAILURE_POLICY.md P2/P5.
	*/
	pf_FailurePolicyTable m_PolicyTable;

	/**
	* The child services that are MIDS, from the builder's
	* `pf.children.mids` stamp on this master; handed to m_PolicyTable so a
	* mid child resolves Abort rather than Substitute. Empty for a master whose
	* children are all leaves.
	*/
	std::set<unsigned long long> m_MidChildren;

	/**
	* The converged no-solution outcomes raised during the pricing round that
	* is currently in flight (ruling P1). Reply timeout, failed publish and
	* reported subproblem failure all append here, carrying their cause as
	* data; actionApplyMissingSubproblemPolicy() drains the list and is the one
	* place that decides what happens.
	*
	* Guarded by its own mutex rather than by m_MachineMutex: the DIP-calling
	* thread appends while the machine lock may be held by a listener thread,
	* and the two must not be ordered against each other.
	*/
	mutable std::mutex m_NoSolutionMutex;
	std::vector<pf_NoSolutionOutcome> m_PendingNoSolutions;

	/**
	* P3 provenance. One entry per block that is priced by substitution in
	* this solve, keyed by block id so a block substituted in several rounds
	* records its cause ONCE (memo B5) while still counting the rounds it is
	* skipped in.
	*/
	std::map<int, pf_ResultsSubstitution> m_Substitutions;

	/**
	* What the masters
	* below this one priced in place of their own children, as their answers
	* said it (the SUBSTITUTED option of a mid's reply), kept by campaign token
	* -- noted on the SUBPROB_SOLUTION listener's thread before the reply is
	* routed (noteSubstitutionsBelow()), read on the service thread where a mid
	* packages its answer and where a root assembles its envelope. Part of the
	* solve's failure state: cleared by resetFailureState(). Its own mutex,
	* never held across a DDS call or while another is taken.
	*/
	pf_SubstitutionsBelow m_SubstitutionsBelow;
	std::string m_SubstitutionsCampaign;   // a mid: the campaign its own substitutions (m_Substitutions) were made in
	// The campaigns in which an accepted answer carried an account of substitutions below, guarded by
	// m_NoSolutionMutex; emptied by resetFailureState() at every solve, so it holds the solve's own campaign at most
	// (a reply of another campaign is refused by the reply table before its account is kept).
	std::set<std::string> m_StandInBelowReportedFor;

	/**
	* A child's proof that ITS pricing subproblem is
	* primal infeasible, read off the `termination=` of a reported failure the
	* drain accepted. A CLAIM, not a verdict: it is evidence about the child's
	* model, the block's policy still decides the block exactly as it would
	* without it, and it changes nothing until the master's own pricing of the
	* same block proves the same thing (dipSolver()'s CoinError handler). Keyed
	* by block; guarded by m_NoSolutionMutex; cleared with the substitutions.
	*/
	struct pf_InfeasibleClaim
	{
		int blockId = -1;
		unsigned long long subprobServiceId = 0ULL;
		unsigned long iterCount = 0UL;
		/**
		* `confirmed` when the child is a MID whose own
		* pricing of its failing block completed the proof below (the detail's
		* proof= field); `claimed` otherwise, and a claimed proof is still
		* re-proved by this master. \p message is the child's own account.
		*/
		std::string proof = "claimed";
		std::string message;
	};
	std::map<int, pf_InfeasibleClaim> m_InfeasibleClaims;

	/**
	* Set when a block's policy resolved to Abort. The solve is terminated and
	* the application receives a failure envelope naming every block that
	* failed in that round, not only the aborting one (memo section 3).
	*/
	bool m_AbortRequested = false;

	/**
	* Set, beside m_AbortRequested, when the MISSING-SUBPROBLEM
	* POLICY aborted this campaign -- or when a
	* CONFIRMED-INFEASIBLE VERDICT ended it: the machine is left in st_RUNNING_SOLVER
	* and the campaign thread's terminal event is what takes it to st_NONE
	* (row 12, as ev_solver_failure), so the event is consumed in the state
	* that expects it instead of refused at st_NONE. Cleared with the rest of
	* the failure state at the next campaign.
	*/
	bool m_AbortAwaitsTerminalEvent = false;

	/**
	* A ROOT'S STOP. m_CampaignInFlight is true
	* while actionBeginRmpSolve() runs a ROOT's campaign (either paradigm); a
	* cmd_HALT that halt_to_idle applies inside it sets m_HaltRequested, and
	* that campaign ends with ONE final `halted` envelope -- the price path at
	* its next round head through dipSolver()'s named stop, the resource path
	* through pf_BendersMaster::requestStop() at its next round boundary. A
	* HALT that finds no campaign in flight publishes nothing. A
	* mid never sets them. Main thread only.
	*/
	bool m_CampaignInFlight = false;
	bool m_HaltRequested = false;
	std::vector<pf_ResultsServiceError> m_ServiceErrors;

	/**
	* Which blocks this solve's OUTCOME is decided by, so the
	* envelope can word each degraded block by what actually happened to it:
	* a block whose policy resolved to Abort (recordAbortEscalation()), and a
	* block a confirmed infeasibility verdict decided (the root's own proof in
	* confirmsInfeasibleClaim(), or a proof completed below in
	* applyConfirmedInfeasibleVerdict()). Prose only: degradedBlocks[] itself
	* is not touched. Guarded by m_NoSolutionMutex; cleared with the
	* substitutions.
	*/
	std::set<int> m_AbortedBlocks;
	std::set<int> m_VerdictBlocks;

	/** Re-entrancy guard: a released command can re-enter queueHandler(). */
	bool m_InQueueHandler = false;

	/** The command currently being dispatched, read by the guard resolver. */
	pfCmd_ns::pfCmd m_DispatchCommand;

	/** The module currently being managed, read by the action bodies. */
	pf_Rmp_Module* m_ModuleInFlight_ptr = nullptr;

	/**
	* The block-for-child-service map the DDS thread reads,
	* reached through the shared-object slot (docs/design/shared_object_rule.md).
	* It is an immutable COPY of the current module's solve-start snapshot,
	* published on the service or campaign thread whenever that snapshot is
	* taken and whenever a module is adopted, and stored null by
	* releaseModules() before any module is deleted. The child-status arrival
	* hook loads it once and works on that copy, so no DDS callback reads a
	* pf_Rmp_Module -- which main retires at a resubmission and frees at
	* shutdown -- at all.
	*/
	pf_Shared<const std::unordered_map<unsigned long long, int>> m_ServiceToBlock;

	/**
	* THE READINESS BARRIER'S TABLE. The child-status hook
	* notes every state.module_adopted record here on the DDS thread; the
	* campaign thread waits here (awaitChildrenReady()) before a campaign's
	* first publication; setupRmp() tells it the adopted module's submission
	* token, and every entry of another submission goes. A
	* state object both threads mutate, so it keeps its own mutex
	* (pf_ReadinessTable.h; docs/design/readiness_barrier.md).
	*/
	pf_ReadinessTable m_Readiness;

	/**
	* THE REFUSAL BOOK: whether this master published its own setup attempt's
	* refusal, and its children's setup refusals -- held as they arrive on the
	* DDS thread (onChildStatusArrived()), the campaign awaitChildrenReady()
	* waits for watched, and the pending rejection taken once to be published
	* at this node's own scope (pf_ChildRefusalBook.h). Its two mutexes are held
	* only inside its calls, never across a DDS write or m_NoSolutionMutex.
	*/
	pf_ChildRefusalBook m_RefusalBook;

	/**
	* THE PEER-LIVENESS SET, one per master.
	* The DDS listeners of this master's inbound pairs (the price replies, the
	* children's status, the resource responses) learn each writer handle's
	* service id from the samples they receive and mark an id lost (unmatched,
	* not_alive) or alive again; awaitChildrenReady() and the price collector's
	* reply wait (pf_ReplyTable::waitForBlock, the predicate overload) read it
	* each slice and end BY NAME (transport.peer_lost). What a lost id does to
	* a wait is decided in the waits, never here (pf_PeerLiveness.h).
	*/
	pf_PeerLiveness m_PeerLiveness;

	/**
	* THE MISSED-WINDOW SET --
	* the children that missed a closed readiness window, or were lost in
	* it, of the OUTER campaign this master serves (keyed by its submission
	* token; a mid's next module carries the next token and the set forgets).
	* awaitChildrenReady() names them at once in every later inner campaign
	* (`waited_ms=0; reason=missed_earlier_window`) instead of waiting the
	* window again for each (pf_PeerLiveness.h).
	*/
	pf_MissedWindowSet m_MissedWindow;

	/**
	* THE HOST OF EACH CHILD, as its state.module_adopted
	* record said (`host=<hostname>`), by service id; written on the DDS thread
	* (onChildStatusArrived) and read by the records (childHost()).
	*/
	mutable std::mutex m_ChildHostsMutex;
	std::map<unsigned long long, std::string> m_ChildHosts;

	/**
	* THE CAMPAIGN CLOCK the reply-deadline bound reads
	* (waitBudget(), pf_ReplyDeadline.h), with the window the module carries
	* (pf.results.waitSeconds; -1 when it carries none).
	*
	* Started by startCampaignClock() when the master
	* ADOPTS the campaign's module (setupRmp()), at a root and at a mid alike,
	* so a child's clock never starts after its parent's has for the same
	* module wave; the margin steps come from the module's pf.node_level. A
	* mid re-adopting a module of the submission its clock already runs for
	* (a spot update) keeps its clock; a root's rerun of a problem it already
	* solved restarts it (noteCampaignSolveStart()). The campaign thread
	* starts it and the pricing threads read it, so it keeps its own mutex.
	*
	* Started at adoption but DATED at the campaign's
	* ARRIVAL -- the first state.module_adopted record of its submission the
	* readiness hook noted (noteCampaignArrival()) -- so a campaign queued
	* behind another begins with the budget it has left.
	*/
	std::mutex m_CampaignClockMutex;
	pf_CampaignClock m_CampaignClock;
	/** The last reply-deadline record's deadline (its campaign, wait, bound, limit, window and margin) and the waits since
	 *  that repeated it without a record of their own (waitBudget()). */
	std::mutex m_DeadlineRecordMutex;
	std::string m_LastDeadlineRecord;
	long long m_DeadlineRecordsRepeated = 0;
	pf_CampaignHold m_CampaignHold;   // held time: its child masters' and its own (pf_ReplyDeadline.h); under the clock's mutex
	long m_CampaignWindowSeconds = -1;
	long m_CampaignMarginSteps = 1;
	std::string m_CampaignClockSubmission;
	// The adopted module's own pf.submission token. At a
	// root it is the clock's; at a mid the clock keeps the CAMPAIGN's, and an
	// update adopted inside it brings a token of its own, which the readiness
	// wait is keyed by. Guarded by m_CampaignClockMutex.
	std::string m_CampaignModuleSubmission;
	bool m_ClockFreshFromAdoption = false;
	// Each token's first readiness note (its arrival),
	// bounded and consumed at adoption; and where the running clock started.
	// Guarded by m_CampaignClockMutex.
	std::map<std::string, pf_RawClock::time_point> m_ArrivalByToken;
	std::deque<std::string> m_ArrivalOrder;
	bool m_CampaignOriginArrival = false;
	long long m_CampaignQueuedMs = 0;
	// The readiness wait's last bound, in ms (-1 before the first).
	long long m_LastReadinessWindowMs = -1;
	// This campaign already recorded its WindowExhausted
	// outcome. Guarded by m_NoSolutionMutex; cleared by resetFailureState().
	bool m_WindowExhaustedRecorded = false;
	// This campaign already recorded its ServiceStopping
	// outcome. Guarded by m_NoSolutionMutex; cleared by resetFailureState().
	bool m_ServiceStoppingRecorded = false;

	/**
	* THE RELEASE. The writer the abandon verb goes out on; the
	* campaign-abandoned flag (set on the DDS thread by the arrival hook,
	* cleared when a new campaign's clock starts); the tombstones (one per
	* abandoned token, all cleared when a module of a submission that is not
	* one of them is adopted -- modules reach a service in order, so nothing
	* older can follow it); the token whose campaign.abandoned record is
	* written; and the children still owed an answer, told at this master's
	* terminal.
	*/
	pf_Commands_Writer* m_CommandsWriter_ptr = nullptr;
	std::atomic<bool> m_CampaignAbandoned{false};
	mutable std::mutex m_AbandonMutex;
	std::set<std::string> m_AbandonTombstones;
	std::string m_AbandonRecordedToken;
	std::set<unsigned long long> m_OwedChildren;

	/**
	* THE OPEN RIDER WAITS. One entry per certify-rider
	* wait of the running pricing round, from its attempt-0 rider_publish to
	* the end of its last attempt; the master of the rider lanes holds two at
	* once (both riders go out together and are waited in turn). The count is
	* the open marker the DDS threads read without a lock; the entries are
	* under their own mutex, which is taken only for a few statements and
	* never across a wait. `recorded` makes the arrival record once per wait.
	*/
	struct pfRiderWaitOpen
	{
		int block = -1;
		unsigned long long child = 0ULL;
		unsigned long long round = 0ULL;
		unsigned long long attempt = 0ULL;
		long long riderMonotonicUs = 0LL;
		bool recorded = false;
	};
	std::atomic<int> m_RiderWaitsOpen{0};
	std::mutex m_RiderWaitMutex;
	std::vector<pfRiderWaitOpen> m_RiderWaits;

	/** One campaign.abandoned record per token, on this stream. */
	void noteCampaignAbandoned(const char* reason, const std::string& token);

	/** At a campaign's terminal, cmd_ABANDON to every owed child. */
	void releaseSubtree();

	/** The submission token of the campaign the clock runs for. */
	std::string campaignToken();

	// THE RUNTIME OVERRIDE TABLE (pf_LimitPatchTable,
	// pf_ReplyDeadline.h), scoped to the campaign its patches name: written on
	// the service thread by applyPatchCommand(), read where every wait begins
	// (patchedLimitAttributes()). Nothing else holds a patch.
	pf_LimitPatchTable m_LimitPatches;
	std::mutex m_LimitPatchMutex;

	/**
	* The resource path's children that missed the readiness window
	* this campaign, by child index, with the detail their record carries:
	* publishAllocation() publishes nothing to them and retires their slot, and
	* collectResourceResponses() records their cause as ChildrenNotReady.
	* Written and read on the campaign thread only.
	*/
	std::map<int, std::string> m_ResourceNotReady;

	/**
	* A MID's readiness record for its parent: one
	* PF_SERVICE_STATUS state.module_adopted, published once manage() has
	* applied an adopted module's cmd_SETUP to both of the mid's machines.
	*/
	void publishModuleAdopted(pf_Rmp_Module* module_ptr);

	/** Non-zero when an action body failed in a way manage() must report. */
	int m_ActionStatus = 0;

	/**
	* The solve outcome stashed by dipSolver() on a terminal path, so that the
	* action body for ev_generated_decisions / ev_solver_failure is the code
	* that actually publishes the results envelope.
	*/
	struct pf_PendingSolveOutcome
	{
		pf_DecompApp* decompApp_ptr = nullptr;
		DecompMainParam mainParam;
		pf_SolveStatus overrideStatus = pf_SolveStatus::Unknown;
		bool useOverrideStatus = false;
		std::string failureDiagnostic;
		bool valid = false;
	};
	pf_PendingSolveOutcome m_PendingSolveOutcome;

	/** Evaluates a CSV guard name against the real predicates. */
	bool resolveGuard(const std::string& guardName);

	/** Runs the action body named by a CSV action name. */
	void runAction(const std::string& actionName);

	/**
	* Dispatches one command through the machine and applies the outcome.
	* Returns the value manage() should return; 0 means carry on.
	*/
	int dispatchAndApply(const pfCmd_ns::pfCmd& payload);

	/** Dispatches one internal event and applies the outcome. */
	pf_TransitionResult dispatchEventAndApply(pf_RuntimeEvent runtimeEvent);

	/** Mirrors the machine state onto the module and releases the queue. */
	void onStateEntered(pfSolver_ns::solverStates enteredState);

	/** Emits the structured error for a rejected trigger. */
	void reportRejected(const std::string& trigger, bool triggerIsKnown);

	/** True when an ALERT command's options mark it high priority. */
	static bool commandIsHighPriority(const pfCmd_ns::pfCmd& payload);

	//---------------------------------------------------------------------
	// Action bodies. One per distinct CSV action name for this machine.
	//---------------------------------------------------------------------
	void actionSetupOrSelectRmp();
	void actionHandleAsyncWithoutStateChange();
	void actionHandleAsyncAlertImmediately();
	void actionBeginRmpSolve();
	void actionUpdateCurrentRmp();
	void actionRefreshCurrentRmpSubprobSolutionView();
	void actionHaltToIdle();
	void actionPublishReducedCostsToSubproblems();
	void actionPublishOrCacheDecisions();
	void actionEmitSolverFailureAndReset();
	void actionEmitMaxItersWithoutSolutionAndReset();
	void actionReturnMostRecentDecisions();
	void actionArmSubprobSolutionWaitForCurrentIteration();
	void actionEmitFailedToPublishReducedCostsAndReset();
	void actionReturnMostRecentDecisionsToResultsDest();
	void actionResumeRmpIterationWithSubprobSolutions();
	void actionApplyMissingSubproblemPolicy();

	/** Ruling P3: records one block priced by substitution, cause once (memo B5). */
	void recordSubstitution(
		const pf_NoSolutionOutcome& outcome,
		const pf_MissingSubproblemPolicySpec& spec);

	/** Ruling P4: publishes the escalation and records it for the envelope. */
	void recordAbortEscalation(
		const pf_NoSolutionOutcome& outcome,
		const pf_MissingSubproblemPolicySpec& spec);
	void actionUpdateSubprobSolutionVectorThenContinue();
	void actionReturnResultsIdempotently();
	void actionUpdatePreviousProblemAndRerun();
	void actionRerunPreviousProblem();
	void actionCollateSubprobSolutionsAndHandleQueue();

	/**
	* Assembles and publishes the final results envelope for the RMP module
	* currently being solved. Called on every terminal path of dipSolver(),
	* including its exception handler, so a failed solve reaches the submitting
	* app as a non-success envelope rather than as silence.
	*/
	void publishOverallResults(
		pf_DecompApp* decompApp_ptr,
		const DecompMainParam& decompMainParam,
		pf_SolveStatus overrideStatus,
		bool useOverrideStatus,
		const std::string& failureDiagnostic);

	bool setupRmp(pf_Rmp_Module* rmpToSolve_ptr);

	pf_ReducedCosts* m_ReducedCosts_ptr = nullptr;

	pf_SubprobSolution* m_SubprobSolution_ptr = nullptr;

	/**
	* Publishes OVERALL_RESULTS. The writer is supplied by the RMP service main
	* once its publisher exists; until then publishing reports a state error and
	* the solve is otherwise unaffected.
	*/
	pf_ResultsPublisher m_ResultsPublisher;

	/**
	* Ruling P4's escalation channel. Owned by the service main and set
	* here, so an Abort names the failed subproblem on the wire rather than
	* only in this process's stderr. Null on a build or a service main that
	* has not created the channel; every use is guarded.
	*/
	pf_ServiceStatus_Writer* m_StatusWriter_ptr = nullptr;

	/**
	* SPOT UPDATES: the problem revision this service currently
	* holds, read off an arriving module's pf.problem_revision attribute.
	*
	* Zero means "nothing stamped", which is what an unstamped submission and
	* the legacy demo path produce. A zero on either side disables the
	* comparison entirely.
	*/
	std::uint64_t m_HeldProblemRevision = 0ULL;

	/**
	* The problem id (pf.problem_id) of the module that
	* revision is held for; empty until a module carrying one is adopted. The
	* gate compares revisions only where this and the arriving id are both
	* non-empty and equal.
	*/
	std::string m_HeldProblemId;

	/**
	* The module this master holds is
	* ADOPTED FROM AN UPDATE -- it arrived with its cmd_SETUP and no cmd_SOLVE
	* (an update republishes and never solves) -- and no submission
	* has replaced it since. rerun_allowed reads it at st_READY: a client's
	* `start` there is refused (after an update, submit); a submission's own
	* module carries its cmd_SOLVE and clears it before that solve.
	*/
	bool m_HeldModuleFromUpdate = false;

	/**
	* A higher-revision module that arrives while this machine is mid-solve.
	*
	* Held rather than applied: cmd_SETUP has one CSV row and it leaves
	* st_NONE, so forcing it into a running solve would be refused, and
	* halting a running solve is exactly what an interrupt=never update said
	* not to do. The module waits here while the machine's OWN deferred
	* cmd_UPDATE row holds the verb, and is adopted through the ordinary
	* halt-then-setup path when the deferral tag releases.
	*
	* NOT owned: the pointer belongs to m_RmpsToSolve exactly as
	* m_RmpToSolve_ptr does, and is cleared rather than deleted.
	*/
	pf_Rmp_Module* m_PendingRevisionModule_ptr = nullptr;
	std::uint64_t m_PendingRevision = 0ULL;

	std::string m_SubIdsFileName;
	std::string m_TblFileName;
	std::string m_BlockFileName;
	std::string m_MpsFileName;
	std::string m_TblContents;

	// --- pf_zimpl seam begin ---
	//
	// Z3 state. The two artifact consumers read their artifacts here as bytes
	// (ruling ZD6), not from disk, and the one
	// directory into which the manager materializes what a solver insists on
	// opening by path lives here too.
	//
	// m_TblContents, declared above, holds the .tbl ARTIFACT.
	std::string                  m_MpsContents;         ///< .mps artifact bytes
	std::string                  m_SubIdsContents;      ///< subprobs.data, as received over DDS
	bool                         m_SubIdsPresent = false;
	unsigned long long           m_ZimplCampaignSeq = 0;
	pf_ZimplSeam::MaterializeDir m_MaterializeDir;
	// --- pf_zimpl seam end ---

	//=====================================================================
	// THE LOCAL BLOCKS' COMPILED MODELS.
	//
	// Keyed by DIP BLOCK NUMBER, not by block id, because that is what the
	// pricing hook has in its hand: solveRelaxedAll() is handed blocks, and
	// the id is what the reverse association map turns them into. Rebuilt at
	// every cmd_SETUP and destroyed with the manager -- unlike pf_DecompApp,
	// an OsiClpSolverInterface can simply be deleted, so there is no
	// abandonment rule here.
	//
	// EMPTY on every document that designates no local block, which is every
	// document in the tree except the LR fixtures. That is what makes the
	// pricing hook's local arm structurally unreachable on an inherited lane:
	// one lookup in an empty set, per block, per round.
	//=====================================================================
	std::map<int, pf_LocalBlockModel> m_LocalBlocks;
	std::set<int>                     m_LocalBlockNumbers;

	/**
	* Compiles every local block this module carries, materializes its MPS and
	* builds its container. Called from setupRmp() after genBlockFile(), which
	* is the first point at which a block NUMBER exists for an id.
	*
	* A compile or setup failure here is a SETUP failure with the leaf's own
	* error codes: the model this master is told to price in process cannot be
	* priced at all, and starting a campaign that would substitute every round
	* is worse than refusing the setup.
	*/
	bool setupLocalBlocks();

	//=====================================================================
	// THE MID'S UPWARD FACE (design memo docs/design/mid_node_runtime.md
	// section 4).
	//
	// A MID node is one service that is a master to its children and a
	// subproblem to its parent. Everything above this block is the master
	// half, which needs no change: a mid sets up and prices its children
	// through exactly the code a root uses. What a mid additionally needs is
	// the face its PARENT talks to -- a REDUCED_COSTS reader, a
	// SUBPROB_SOLUTION writer, and a second state machine on the Subprob
	// table to sequence them.
	//
	// WHY A SECOND MACHINE RATHER THAN MORE STATES IN THE FIRST. The two
	// faces run concurrently and mean different things: the master half can
	// be mid-campaign (st_RUNNING_SOLVER on the Rmp table) at the very moment
	// the upward face is packaging a reply (st_SENDING_SUBPROB_SOLUTION on the
	// Subprob table). One machine cannot hold both, and merging them would
	// require inventing states that
	// tests/fixtures/pf_solver_state_transitions.csv does not spell. The
	// frozen CSV's Subprob table already spells every state and event this
	// face needs, so the second machine is a second INSTANCE, not a new
	// table: zero fixture edits.
	//
	// The two machines never share a mutex. m_MidMachineMutex is held for the
	// duration of an upward dispatch and for nothing else -- never across
	// dipSolver(), never across a DDS publish -- which is the same rule
	// m_MachineMutex obeys and for the same reason.
	//=====================================================================

	/** True when the managed module arrived carrying pf.mid.is_subprob. */
	bool m_IsMid = false;

	/**
	* The mid's parent linkage, replayed from the attributes the OverallProblem
	* listener stamped on the RMP_MODULE (pf.mid.subprob_module_id,
	* pf.mid.parent_rmp_id, pf.mid.parent_rmp_service_id). The upward face
	* validates every arriving request against these before it solves anything:
	* a request that names a different master or a different sub-half module is
	* not this mid's request, and answering it would put a column into a
	* campaign that never asked for one.
	*/
	unsigned long long m_MidSubprobModuleId    = 0ULL;
	unsigned long long m_MidParentRmpId        = 0ULL;
	unsigned long long m_MidParentRmpServiceId = 0ULL;

	/** execution.innerSolvePolicy, as stamped on the master half. */
	pf_MidPricingPolicy m_MidPolicy;
	// The policy the module declared,
	// restored at an inner campaign no patch applies to, and the patched bound
	// last announced on the PF_MID line (0: none).
	pf_MidPricingPolicy m_MidPolicyDeclared;
	std::uint64_t m_MidPolicyPatchedBound = 0U;

	/** The upward machine. Constructed only when the module is a mid. */
	std::unique_ptr<pf_SolverStateMachine> m_MidMachine_ptr;
	mutable std::mutex m_MidMachineMutex;

	/** The request currently being answered, and the answer being built. */
	pf_ReducedCostsSnapshot m_MidRequest;
	bool m_HaveMidRequest = false;

	/*
	* THE MID POOL RULE: this mid's column pool.
	*
	* IT LIVES HERE AND NOWHERE ELSE because it has to OUTLIVE the
	* pf_DecompApp: runMidInnerCampaign() builds a fresh app per pricing event
	* and retireDecompApp("inner_campaign") deletes the previous one, so every
	* inner campaign today rediscovers from scratch the points the previous one
	* already found. A pointer to this member is handed to each new app, and only
	* with the gate on; the app reads and extends it and owns nothing.
	*
	* Cleared whenever the campaign token changes -- a new submission, or an
	* adopted module update -- because a pooled point is a point of THAT
	* polyhedron (pf_MidPool.h carries the soundness argument).
	*/
	pf_ColumnPool m_MidPool;

	/*
	* pf_OraclePlacement.h: THE SUBTREE ORACLE'S FUSED LP, owned
	* here for the reason the pool is: it has to outlive the per-campaign app.
	* Assembled once per node per submission by the app's first campaign; later
	* campaigns change the objective and re-solve warm. Dropped when the
	* campaign token changes. Nothing under pf.oracle.placement=none.
	*/
	pf_OracleLP m_Oracle;
	/*
	* pf_SubtreeModel.h, pf.oracle.subtree_model=gather: this node's gathered models --
	* its mid children's, its own assembled one -- owned here for the fused LP's reason, cleared when a new RMP
	* module arrives (setupRmp). And the module's own `pf.children.mids` stamp, read at setupRmp, so a mid asked
	* for a model or a confirmation BEFORE its first campaign still knows which of its children are mids.
	*/
	pf_GatheredModels m_Gathered;
	std::set<unsigned long long> m_MidChildrenStamp;
	bool runMidGatherModel(int depth);
	bool runMidStaleDecline(unsigned long askedRevision, const char* exchange);   // the revision stamp's decline (PF_MODEL_REVISION)
	void applyStaleFault(const std::string& moment);   // the stale fault (pf_TestFault.h), at the moment its hook names

	/*
	* pf_OracleConfirm.h, PF_TEST_WARM_KEEP_BASIS=1: the
	* previous campaign's BASIC columns by their pool keys, owned here beside the
	* pool for the reason the pool is, cleared on the pool's own submission test.
	* Nothing with the switch unset.
	*/
	pf_WarmBasis m_WarmBasis;

	/*
	* pf_OracleConfirm.h, pf.oracle.confirm (`recursive` or `one_level`): a
	* CONFIRM request's verdict, carried to the reply's token by
	* actionMidPackageSubprobSolutionForRmp() and cleared there; the count of
	* confirm replies this mid has made. Nothing with the switch unset.
	*/
	std::string m_ConfirmReplyToken;
	unsigned long m_ConfirmReplies = 0UL;
	bool runMidConfirmCheck(const std::vector<std::pair<std::string, double> >& point, double tolScale, int depth = 1, bool exactPlan = false);

	/*
	* pf_CandidateLedger.h: A1: what this mid replied with this
	* submission, whole, for the candidate form of CONFIRM. A2: this request is
	* a re-ask (exact closure), and how many such campaigns ran.
	*/
	bool runMidCandidateConfirm(const std::vector<std::pair<std::string, double> >& point, double tolScale,
	                            int depth = 1, bool densePart = false);   // the depth and the dense flag travel with the request
	unsigned long m_LedgerSeedEntries = 0UL;   // confirmed slices entered as whole points
	std::string m_LedgerCampaign;
	std::deque<pf_LedgerEntry> m_Ledger;
	std::set<unsigned long long> m_LedgerKeys;
	unsigned long m_LedgerEvicted = 0UL;
	bool m_ExactClosureThis = false;
	unsigned long m_ExactClosureCampaigns = 0UL;

	/*
	* PF_TEST_FARM_SUPPLIER: this mid's inner-campaign
	* ordinal within the submission, and the submission it is counted against.
	*
	* HERE FOR THE POOL'S OWN REASON: runMidInnerCampaign() builds a fresh
	* pf_DecompApp per pricing event and deletes the previous one, so a counter
	* of campaigns cannot live on the app that is one campaign. The ordinal is
	* handed to each new app as it is built, and only with the gate set; 0 and
	* empty on every other run, and a root never reaches the site that counts.
	*/
	unsigned long long m_FarmCampaignOrdinal = 0ULL;
	std::string m_FarmCampaignToken;
	pfVar_ns::decisionVars m_MidColumn;
	bool m_MidLastPublishSucceeded = false;
	int m_MidActionStatus = 0;

	/**
	* Set by DecompAuto() from DecompAlgo::getPriceCallsTotal() before it frees
	* the algorithm. It is the counter DIP compares against
	* TotalPriceItersLimit, printed as the marker's priceCallsTotal. It is NOT
	* the basis of innerTruncated: a cap of N always prices
	* max(N, phaseIRounds + 1) rounds, so the counter reaches the cap on a
	* campaign that converged; the price path reads DIP's NodeLimit exit.
	*/
	int m_LastInnerPriceCalls = 0;

	/** The mid's own upward DDS entities, created once, on first need. */
	bool m_MidFacesReady = false;
	pf_Subscriber*           m_MidSubscriber_ptr        = nullptr;
	pf_FilteredTopic*        m_MidReducedCostsTopic_ptr = nullptr;
	pf_ReducedCosts_Reader*  m_MidReducedCostsReader_ptr = nullptr;
	// Owned here, reached by the mid's REDUCED_COSTS listener through
	// the courier's pf_Shared<pf_Utilize_ReducedCosts> slot.
	std::shared_ptr<pf_Utilize_ReducedCosts> m_MidUtilizeReducedCosts_ptr;
	/** The campaign of the last release this mid took up: a release of the same campaign again is its parent's process
	 *  started again. */
	std::string m_LastReleasedCampaign;
	pf_SubprobEventQueue*    m_MidEventQueue_ptr        = nullptr;
	pf_SubprobSolution_Writer* m_MidSolutionWriter_ptr  = nullptr;

	//=====================================================================
	//*  THE UPWARD RESOURCE FACE                                          *
	//=====================================================================
	//
	// The same object as the price face above, facing the other paradigm: a
	// mid whose PARENT is resource-directed is sent an ALLOCATION rather than
	// a price vector, and answers with a CERTIFICATE (pf_BendersMaster::certify)
	// rather than with a column. The entities are the leaf's, on the leaf's
	// topics, with the leaf's QoS -- what differs is only which process holds
	// them.
	//
	// A SECOND QUEUE, NOT THE PRICE FACE'S. pumpMidPricingEvents() drains
	// m_MidEventQueue_ptr and DISCARDS every event that is not
	// ReducedCostsArrived (its comment says why: a price mid's queue has one
	// producer). Posting allocations onto that queue would make the two pumps
	// race to eat each other's events. A mid faces exactly one parent and so
	// only one of these two faces is ever created, but a shared queue would
	// make that a fact about the DOCUMENT rather than about the code, and the
	// failure it hides is a silently dropped request.
	//
	// CREATED ONLY FOR A RESOURCE-PARENTED MID: a module the builder stamped
	// pf.mid.parent_paradigm = resource_directed. A price-parented mid and a
	// leaf gain no reader, writer, topic or listener thread from it.
	bool m_MidResourceFacesReady = false;

	/**
	 * The two RESOURCE topics this service's main created, held for a mid's
	 * upward face. NOT OWNED -- the service main owns them for the life of the
	 * process, exactly as it owns the writer m_AllocationWriter_ptr points at.
	 */
	pf_Topic* m_ResourceAllocationTopic_ptr = nullptr;
	pf_Topic* m_ResourceResponseTopic_ptr = nullptr;
	pf_FilteredTopic*             m_MidAllocationTopic_ptr  = nullptr;
	pf_ResourceAllocation_Reader* m_MidAllocationReader_ptr = nullptr;
	pf_Topic*                     m_MidResponseTopic_ptr    = nullptr;
	pf_ResourceResponse_Writer*   m_MidResponseWriter_ptr   = nullptr;
	pf_SubprobEventQueue*         m_MidAllocationQueue_ptr  = nullptr;

	/** The parent's paradigm, from pf.mid.parent_paradigm; empty when unstamped. */
	std::string m_MidParentParadigm;

	/**
	* WHY THIS MID'S INNER CAMPAIGN ENDED WITHOUT AN
	* ANSWER, noted by the path that ended it (the CoinError catch, the abort
	* escalation, RMP-18, the iteration ceiling, the resource campaign) and
	* consumed exactly once by publishMidFailureRecord() from the upward face's
	* emit_solver_failure_and_reset. The FIRST note of a campaign wins: a
	* later path is a consequence of the first. Cleared when a request arrives.
	*/
	struct pf_MidTerminalNote
	{
		bool noted = false;
		std::string engine;
		std::string termination;
		std::string message;
		std::string proof;
	};
	pf_MidTerminalNote m_MidTerminal;
	void noteMidTerminal(
		const std::string& engine,
		const std::string& termination,
		const std::string& message,
		const std::string& proof = std::string());
	void publishMidFailureRecord();

	/** The allocation currently being certified, and the certificate built for it. */
	pf_AllocationEventSnapshot m_MidAllocationRequest;
	bool m_HaveMidAllocation = false;
	pf_AllocationPayload m_MidAllocationPayload;
	pf_CutPayload m_MidCut;
	bool m_MidCutFeasible = false;
	double m_MidCutQuality = 0.0;
	bool m_MidCutPublishSucceeded = false;

	/**
	* SPOT UPDATES. Reads pf.problem_revision off an arriving
	* module; 0 when the attribute is absent.
	*/
	static std::uint64_t revisionOf(pf_Rmp_Module* rmpToSolve_ptr);

	/** pf.problem_id off an arriving module; empty when absent. */
	static std::string problemIdOf(pf_Rmp_Module* rmpToSolve_ptr);

	/**
	* Publishes the Data / StaleRevision report for a module that arrived
	* carrying a revision LOWER than the one this service holds.
	*/
	void publishStaleRevision(std::uint64_t arrivingRevision, pf_Rmp_Module* refused_ptr);

	/** Where a refused module's refusal is addressed: the return-to service and the correlation id of the
	 *  refused module's own commands; the adopted module's only where the refused one names neither. */
	static void staleRefusalAddress(pf_Rmp_Module* refused_ptr, pf_Rmp_Module* adopted_ptr,
		std::uint64_t& returnToServiceId, std::string& correlationId);

	/**
	* True while this machine is inside its solve cycle -- the states in which
	* cmd_SETUP has no CSV row and a new module therefore cannot be applied.
	*/
	bool solveIsActive() const;

	/**
	* Applies a module that is held pending a deferral release, through the
	* ordinary halt-then-setup path. Called from the update actions, which is
	* where the machine's own deferral queue delivers the released cmd_UPDATE.
	*/
	void adoptPendingRevisionModule();

	/** Reads the mid identity off the module. Returns true when it is a mid. */
	bool adoptMidIdentity(pf_Rmp_Module* rmpToSolve_ptr);

	/** Creates the upward face's DDS entities. Idempotent. */
	bool ensureMidFaces(pf_Constructs_Courier* constructsCourier_ptr);

	/** Guard resolver and action sink for the upward machine. */
	bool resolveMidGuard(const std::string& guardName);
	void runMidAction(const std::string& actionName);

	/** Dispatches one event through the upward machine and applies it. */
	pf_TransitionResult dispatchMidEventAndApply(pf_RuntimeEvent runtimeEvent);

	/** Dispatches one command through the upward machine and applies it. */
	pf_TransitionResult dispatchMidCommandAndApply(pfCmd_ns::cmdId command);

	/** One inner pricing campaign against the current request. */
	bool runMidInnerCampaign();

	/**
	 * The COMPOSED inner campaign (ruling D12): a mid whose downward
	 * boundaries are resource-directed drives pf_BendersMaster over its
	 * parent's prices instead of an inner Dantzig-Wolfe campaign.
	 *
	 * Pure-feasibility recourse only in v1 -- a nonzero epigraph objective is
	 * refused, naming the recourse-cost promotion roadmap item.
	 */
	bool runMidBendersCampaign(
		const std::vector<std::pair<std::string, double> >& reducedCostsByName);

	/** Publishes the mid's column back to its parent. */
	void actionMidPackageSubprobSolutionForRmp();

	//-----------------------------------------------------------------
	// THE UPWARD RESOURCE FACE -- the same four members the price face
	// has, for a resource-directed parent.
	//-----------------------------------------------------------------

	/**
	 * Creates the upward RESOURCE face's DDS entities. Idempotent.
	 *
	 * Mirrors ensureMidFaces() site for site: lazily, on the service's own
	 * thread, the first time a mid module whose parent is resource-directed is
	 * managed. Lazy for ensureMidFaces()'s reason, which applies here with the
	 * same force: an RMP service that unconditionally read RESOURCE_ALLOCATION
	 * would associate with its OWN allocation writer on that topic, changing
	 * publication-matched counts and liveliness callbacks on every resource
	 * lane that exists.
	 *
	 * The content filter is subprobServiceId=<this service's own id>, which is
	 * the leaf's filter with this service's id in it. The mid's own allocation
	 * WRITER addresses its CHILDREN's service ids, so the face cannot hear
	 * itself -- the same argument ensureMidFaces() makes for REDUCED_COSTS.
	 */
	bool ensureMidResourceFaces(pf_Constructs_Courier* constructsCourier_ptr);

	/**
	 * One CERTIFICATION against the current allocation: pin the parent's
	 * allocation onto this master's own columns, run this master's own cut
	 * loop, and read the certificate off the converged container.
	 *
	 * Every step is existing pf_BendersMaster machinery called unchanged --
	 * pf_BendersMaster::canCertify(), fixParentAllocation(), certify(),
	 * restoreParentAllocation(). canCertify() is asked FIRST and its refusal
	 * is a failure rather than an empty cut, because an empty cut reaches the
	 * parent as "this child had nothing to add this round" and a refusal must
	 * be loud.
	 */
	bool runMidBendersCertification();

	/** Publishes the mid's certificate back to its parent on RESOURCE_RESPONSE. */
	void actionMidPackageCutForParent();

	/** Gives a solving application the service's id, the module it solves and what the setup read from it
	 *  (the tbl contents, the name map, the blocks this master hosts itself). Every application this
	 *  manager builds -- the setup's and a mid's per-event one -- is given all of them. */
	void giveAppItsModule(pf_DecompApp& app);

	/** True at a mid whose served campaign a stop has ended (the mark the stop's handling leaves). */
	bool midCampaignStopped();

	/** THE STOP GATE of a mid's two upward faces: a request of the campaign a stop ended here is answered
	 *  state.subproblem_stopped at \p iterCount, under the campaign's own correlation, and not solved. True
	 *  when it answered so; the caller then drops the request. */
	bool answerStoppedMidRequest(unsigned long iterCount);

	/**
	* Retires the current pf_DecompApp: stores null in the reply table's slot,
	* clears the campaign's state and DELETES the application, on the thread that
	* runs the campaigns (main). Called at a root's setupRmp(), at a mid's inner
	* campaign, and from releaseModules() at exit. See the comment block at the
	* definition.
	*/
	void retireDecompApp(const char* reason);

	/** DecompApp retirement accounting, per process. */
	int m_RetiredDecompApps = 0;
	int m_DeletedDecompApps = 0;

public:
	pf_RmpService_Solver_Manager(UtilParameters* utilParam_ptr);
	~pf_RmpService_Solver_Manager();

	pfVar_ns::decisionVars dipSolver(DecompApp* decompApp_ptr);


	void setUtilParam(UtilParameters* utilParam_ptr);

	/**
	* Records the price-call counter DIP finished a campaign with.
	*
	* Called by DecompAuto() while the algorithm object is still alive, because
	* the counter lives on DecompAlgo and DecompAuto frees it. Harmless for a
	* root -- nothing reads it there -- and a mid prints it as priceCallsTotal
	* on PF_MID_INNER_END.
	*/
	void recordInnerPriceCalls(int priceCallsTotal);

	/**
	* Drains the mid's upward-face event queue, on the caller's thread.
	*
	* Called from the RMP service's main loop while it waits for the next
	* module. This is where a mid's inner pricing campaign actually runs: the
	* REDUCED_COSTS listener only snapshots and enqueues, exactly as the leaf
	* subproblem service's does, so nothing solves and nothing publishes on an
	* OpenDDS receive thread. A service whose module is not a mid has no queue
	* and returns immediately.
	*/
	void pumpMidPricingEvents(pf_Constructs_Courier* constructsCourier_ptr);

	/**
	 * Drains the mid's upward RESOURCE-face queue, on the caller's thread.
	 *
	 * The allocation twin of pumpMidPricingEvents(), called from the same
	 * place in the RMP service main loop and obeying the same discipline: the
	 * RESOURCE_ALLOCATION listener only snapshots and enqueues, so the
	 * certification campaign -- which blocks on this mid's OWN children's
	 * replies -- runs here and never on an OpenDDS receive thread. A service
	 * whose module is not a resource-parented mid has no queue and returns
	 * immediately.
	 */
	void pumpMidAllocationEvents(pf_Constructs_Courier* constructsCourier_ptr);

	/** True when this service's module arrived carrying pf.mid.is_subprob. */
	bool isMid() const;
	/** pf_MipNoPoint.h, pf.oracle.integer=mip_nodes: whether this node's subtree holds an integer column, as its
	 *  last seed or its own assembled model read it (-1 before either has); true = the integer arm's rules apply here. */
	void noteMipNode(bool integerHere) { m_MipNodeHere = integerHere ? 1 : 0; if (integerHere) m_OracleIntegerSeen = true; }
	/** THE NODE'S ARM (pf_Oracle.h): an integer column is seen in this node's subtree -- in its own assembled model,
	 *  in a seed's fused model or in a campaign's own model -- since its module arrived. */
	void noteIntegerSubtree() { m_OracleIntegerSeen = true; }
	bool integerSubtreeSeen() const { return m_OracleIntegerSeen; }
	/** THE ROOT'S BUDGET of the campaign in hand (pf_Oracle.h), seconds: its window less the margin; 0 = none. */
	double rootBudgetSeconds();

	/**
	* HELD TIME (pf_ReplyDeadline.h, pf_CampaignHold). noteChildHeld(): a child master's answer says it is held
	* (the reply listener's thread). campaignHeldMs(): what of this campaign so far is a hold -- this master's own
	* pauses and its child masters' holds -- after folding what is said since the last call. childHeldMs(): the
	* children's part alone, folded the same way.
	*/
	void noteChildHeld(unsigned long long childServiceId, long long heldMs);
	long long campaignHeldMs();
	long long childHeldMs();
	bool integerArmHere() const
	{
		return pf_OracleIntegerSeeded() && !(pf_OracleIntegerMipNodes() && m_MipNodeHere == 0)
			&& !(pf_MipNoPointWarm() && m_MipNoPointLast);   // a campaign that follows a no-point seed is one without the oracle's
	}
	/** pf_MipNoPoint.h, pf.oracle.mip_no_point=warm: this node's last seed found no point (its campaign started as one without the oracle does). */
	void noteMipNoPoint(bool noPoint) { m_MipNoPointLast = noPoint; }
	bool mipNoPointLast() const { return m_MipNoPointLast; }
	bool m_MipNoPointLast = false;
	int m_MipNodeHere = -1;
	bool m_OracleIntegerSeen = false;   // the node's arm (pf_Oracle.h)
	/** The document revision this node holds. */
	std::uint64_t heldProblemRevision() const { return m_HeldProblemRevision; }
	/** pf_MipNoPoint.h, the revision stamp (a rule): this node's model revision AS STAMPED: the document's held
	 *  revision in front of a count (which restarts at 1 on a new module). */
	unsigned long modelRevisionStamp() const
	{
		return pf_ContractModelRevisionFromDocument()
			? static_cast<unsigned long>(m_HeldProblemRevision) * 1000000UL + m_Gathered.revision
			: m_Gathered.revision;
	}
	void pf_forgetModelWitnesses()
	{
		m_Ledger.clear();
		m_LedgerKeys.clear();
	}
	unsigned long m_FaultShips = 0UL;   // the stale-ship test hook's count: this process's model ships so far
	unsigned long m_FaultPriceReplies = 0UL;   // the stale fault's test hook: this mid's price replies so far
	/** pf_OracleConfirm.h: is this child service a mid (the block plan's mid children)? */
	bool childIsMid(unsigned long long serviceId) const
	{
		return m_MidChildren.count(serviceId) != 0U || m_MidChildrenStamp.count(serviceId) != 0U;   // the stamp too
	}

	/**
	 * "" at a root, "subproblem:<my rmp service id>/" at a mid: the segment a
	 * mid prepends to the scope of a failure of its OWN child, so that an owned
	 * failure and a relayed one reach the application spelled identically.
	 */
	std::string ownFailureScopePrefix() const;

	/**
	 * This node's own perNode nodePath: "overall" at a root, and the mid's own
	 * service-path segment at a mid. See pf_Results_Types.h for why perNode
	 * uses the service-path vocabulary rather than the envelope scope's.
	 */
	std::string ownNodeProvenancePath() const;

	/**
	 * Fills envelope.perNode with this master's OWN entry plus one entry per
	 * intermediate node it observed through a multi-segment failure scope.
	 * Never manufactures an entry for a node that said nothing: absent means
	 * "not observed", never "clean".
	 */
	void populateNodeProvenance(
		pf_ResultsEnvelope& envelope,
		const char* downwardParadigm) const;

	/**
	 * True when this node's INNER loop stopped on a bound rather than on
	 * convergence. Only a mid can set it: a root's campaign is the campaign.
	 * Price path: DIP's inner exit is AlpsExitStatusNodeLimit, the cap bit.
	 * Resource path: a round limit is imposed, the loop ran
	 * that many rounds, and the outcome is IterationLimit.
	 */
	bool m_InnerTruncated = false;
	// pf_HonestMids.h: an honest mid's
	// no-incumbent reply (C1), and the re-ask streak a budgeted mid doubles
	// its budget on (C3): consecutive requests from the same parent carrying
	// the IDENTICAL price vector are re-asks.
	bool m_HonestNoIncumbent = false;
	unsigned int m_ReaskStreak = 0U;
	unsigned long long m_LastPriceParent = 0ULL;
	std::vector<std::pair<std::string, double> > m_LastPriceVector;
	// pf_ContractSettings.h: this mid's own history
	// for the adaptive call budget -- the DIP price calls of its last
	// pf_AdaptiveHistory() COMPLETED inner campaigns in this run -- and the
	// count of campaigns the derived budgets were filed for.
	std::deque<long> m_AdaptiveHistory;
	unsigned long m_AutoCampaigns = 0UL;
	/** a third of the wait this mid's parent can still give it
	 *  at that point (pf_BoundReplyDeadline() at the parent's margin steps); the inputs
	 *  read are returned for the record. */
	double derivedMidBudgetSeconds(long& parentWaitSeconds, long& windowSeconds,
	                                  long& parentSteps, long long& elapsedMs, long& replyLimitSeconds);
	// PF_ERROR_BOUND, pf_ContractSettings.h: an
	// `error` envelope ARMED to carry the root's running valid bound and its
	// best point-checked incumbent, at the sites a named failure publishes
	// from; publishOverallResults() reads the arm once and clears it.
	bool m_ErrorBoundArm = false;
	std::string m_ErrorBoundNote;
	void armErrorBound(DecompMainParam& param, pf_DecompApp* app, const char* site);

	/**
	 * The inner time cap this mid filed for its current
	 * inner campaign (pf_ComposeInnerTimeCap(); not capped when its module
	 * declares no innerTimeLimitSeconds and carries no document limit),
	 * whether DIP ended the campaign on it
	 * (AlpsExitStatusTimeLimit: the time half of m_InnerTruncated), and whether
	 * the campaign's incumbent is answered best_effort because a time cap ended
	 * it unimproving and a time cap is never lifted.
	 */
	pf_InnerTimeCap m_InnerTimeCap;
	bool m_InnerTimeLimitHit = false;
	bool m_MidAnswersBestEffort = false;

	/**
	* Supplies the OVERALL_RESULTS writer used to return solve outcomes to the
	* service named by each RMP module's RT command option.
	*/
	void setResultsWriter(pfMessenger::OVERALL_RESULTSDataWriter* writer_ptr);

	/** Installs the PF_SERVICE_STATUS escalation writer (ruling P4). */
	void setStatusWriter(pf_ServiceStatus_Writer* writer_ptr);

	/**
	* Supplies the PF_COMMANDS listener this manager drains control commands
	* from. Optional: a service that creates none runs without a control
	* channel.
	*/
	void setCommandsListener(pf_Control_Commands_Listener* listener_ptr);

	/**
	* Supplies the service's PF_COMMANDS writer (the one its
	* registration and heartbeat use), through which this master tells its
	* children a campaign is over (cmd_ABANDON, releaseSubtree()). Optional:
	* without one a master releases nobody.
	*/
	void setCommandsWriter(pf_Commands_Writer* writer_ptr);

	/**
	* The control listener's arrival hook, on the DDS thread.
	* For cmd_ABANDON naming the campaign this master is serving: marks the
	* campaign abandoned (a silent abort -- no envelope, no record on the
	* wire), releases every wait parked for it (readiness, reply, response)
	* and remembers the children those waits were owed by, for the relay.
	* For any token it keeps a tombstone, so a module of that campaign
	* adopted later is retired at adoption. Everything else: nothing.
	*/
	void onControlCommandArrived(const pfCmd_ns::pfCmd& payload);

	/** The campaign this master serves is abandoned by its parent. */
	bool campaignAbandoned() const;

	/**
	* A child still owed an answer when a wait ended
	* without one (timed out, never ready, left by an exhausted window): at
	* this master's terminal it is told the campaign is over.
	*/
	void noteOwedChild(unsigned long long childServiceId);

	/** Supplies the service main's stop flag so a paused wait can be broken. */
	void setStopFlag(const std::atomic<int>* stopFlag_ptr);

	/**
	* Drains and applies every queued control command. Called from the RMP
	* service main loop while it is idle, and from the pricing round boundary
	* while it is not -- see awaitResumeAtRoundBoundary().
	*/
	void pumpControlCommands();

	/**
	* Supplies the PF_SERVICE_STATUS listener this service consumes its
	* CHILDREN's lifecycle reports through. Null leaves every child-status
	* path inert.
	*/
	void setChildStatusListener(pf_Child_Status_Listener* listener_ptr);

	/**
	* MEMBERSHIP BEFORE THE NOTE. \p children are the
	* service ids of a module's children, given as the module arrives -- on the
	* RMP listener's thread, before it is queued for main (pf_Utilize_Rmp's
	* arrival observer). The readiness table admits them first, then the
	* child-status listener, whose gate releases any record it held for them
	* into the arrival hook, which then finds them members.
	*/
	void admitChildren(const std::vector<unsigned long long>& children);

	/**
	* THE ROOT'S ADMISSION. Called on
	* the RMP listener's thread for every module the listener offered to the
	* queue, after the offer (pf_Utilize_Rmp's admission observer). For a
	* ROOT's submission -- not a mid's module, not an update's -- it tells the
	* submitting application, correlated by its CID: a module that must wait
	* behind the running campaign or other waiting ones is QUEUED
	* (state.submission_queued, its position and the campaigns ahead), and a
	* module the queue refused at its bound is REFUSED (the NACK,
	* state.submission_refused, category validation, scope overall: pf_App
	* exits 9 at once). The STARTED record is the service thread's, at
	* manage() (beginRootAdmission()).
	*/
	void onModuleAdmission(const pf_RmpAdmission& admission);

	/**
	* THE RIDER WAIT'S ARRIVAL RECORD. The pricing thread
	* opens a block's rider wait at its attempt-0 rider_publish (with that
	* record's monotonic_us), notes each re-issue's attempt, and closes it when
	* the block's last attempt ends (closeRiderWaits() closes every one, for a
	* scope left by any path). noteRiderWaitArrival() is called on a DDS thread
	* when a stop (cmd_HALT, past the recipient check) or an update's
	* republished module arrives; while a rider wait is open it writes ONE
	* solver.rider_command_arrived record per open wait not yet recorded --
	* `command=<update|stop>; child; round; attempt; since_rider_ms;
	* monotonic_us`, on the steady clock of the rider record -- and otherwise
	* nothing. It changes nothing the master does with the command.
	*/
	void openRiderWait(int block, unsigned long long childServiceId,
		unsigned long long round, long long riderMonotonicUs);
	void noteRiderWaitAttempt(int block, unsigned long long attempt);
	void closeRiderWait(int block);
	void closeRiderWaits();
	void noteRiderWaitArrival(const char* command);
	/** The arrival observer's half -- an update's
	 *  republished module is noted, any other module is not. */
	void noteRiderWaitModuleArrival(pf_Rmp_Module& module);

	/**
	* Called on the SUBPROB_SOLUTION
	* listener's thread for a reply that carries the SUBSTITUTED option, while
	* a round is in flight and BEFORE the reply is routed: keeps the account the
	* replying service gave for the campaign its reply names
	* (pf_SubstitutionsBelow) and writes ONE log record for it
	* (solver.pricing_diag; a value that does not parse keeps nothing and says
	* so). Nothing is published.
	*/
	void noteSubstitutionsBelow(
		unsigned long long replyingServiceId,
		const std::string& campaign,
		const std::string& value);

	/**
	* Called on the DDS thread the instant a child status is decoded. Its ONE
	* job is to release a pricing wait that is asleep on a reply a paused
	* child is never going to send; everything else waits for
	* pumpChildStatuses() on this service's own thread.
	*
	* Without it a deliberate pause costs the parent its full reply deadline
	* (600s by default) and is then misreported as a transport timeout.
	*
	* The same release for a child that REPORTED A SOLVER FAILURE
	* (solver / solver.invalid_result): the record is routed through
	* pf_ReplyTable::routeFailure(), i.e. matched to the outstanding request
	* by service AND iteration exactly as a column is, so a stale failure --
	* a prior round's, a prior campaign's, an old leaf's constant 0 -- is
	* rejected and logged as transport.stale_reply and never opens a gate.
	*/
	void onChildStatusArrived(const pf_ChildStatusRecord& record);

	/**
	* Drains queued child statuses and applies them: lifecycle codes from a
	* service that is actually one of MY children go to
	* onChildLifecycleStatus(), and a mid relays what it heard upward with
	* its own scope segment prepended. Returns the number drained.
	*
	* \p round is the pricing round in progress, or -1 outside one.
	*/
	std::size_t pumpChildStatuses(int round);

	/**
	* True when a converged no-solution outcome has already been recorded for
	* this block in the round in flight. The pricing collector asks before
	* calling an unfilled slot a timeout: a block whose child said "paused"
	* already has a truer cause on file, and recording a second outcome would
	* put a transport fault in the provenance of a deliberate act.
	*/
	bool blockHasPendingNoSolution(int blockId) const;

	/**
	* blockHasPendingNoSolution() with the cause: true when an outcome is
	* pending for the block, and then causeOut is the cause on file. The
	* collector derives the degraded-block reason from it (Paused keeps
	* "child_reported_state" byte for byte; ReportedFailure says so).
	*/
	bool pendingNoSolutionCause(int blockId, pf_NoSolutionCause& causeOut) const;

	/**
	* Applies one control command. cmd_PAUSE/cmd_RESUME are flags handled here
	* (ruling D10, the frozen fixture has no row for either); every other verb
	* goes to the machine through dispatchAndApply() unchanged.
	*/
	int applyControlCommand(const pfCmd_ns::pfCmd& payload);

	/**
	* cmd_PATCH, applied where pause and resume
	* are (the service thread; never a machine row). The token gate first --
	* the command's correlation must name the campaign this master serves, and
	* never between campaigns (reply.foreign_submission kind=patch, nothing
	* applied) -- then the keys this master reads for the target into the
	* table (a child's reply limit, the derived mirror's follow of a child's
	* own time limit; its own readiness, inner bound and inner time limit),
	* the target's own keys relayed to it alone (pfRelayToSubtree(), the wait
	* bounded as a resume's), and ONE record, state.rmp_patched.
	*/
	int applyPatchCommand(const pfCmd_ns::pfCmd& payload);

	/** \p attributes through this campaign's patches (pf_PatchedLimitAttributes()). */
	std::vector<std::pair<std::string, std::string>> patchedLimitAttributes(
		const std::vector<std::pair<std::string, std::string>>& attributes);

	/** A patch's record (or its refusal) to the commanding application. */
	void publishPatchRecord(
		std::uint64_t returnToServiceId, pf_ErrorCategory category, const char* code, const std::string& detail);

	/** A patched inner iteration bound takes this inner campaign. */
	void applyMidPolicyPatch();

	/** True while cmd_PAUSE is in force. */
	bool paused() const;

	/**
	* THE ROUND BOUNDARY. Drains control commands and then blocks while the
	* pause flag is set, returning once it clears (or once a stop is
	* requested).
	*
	* Called from pf_DecompApp immediately before a pricing round is counted,
	* which is the only point in a solve where "the in-flight round has
	* finished and the next one has not started" is true. It has to be called
	* from there rather than from the service main loop for a blunt reason: for
	* the duration of a solve the main loop is inside dipSolver() and drains
	* nothing, so a pause that only the main loop could see would not take
	* effect until the solve it is meant to pause has already finished.
	*
	* Blocking here holds the DIP solver thread, which is exactly the intent --
	* the solve state is preserved in place and no round is begun -- and the
	* wait is bounded per iteration so a stop is still observed promptly.
	*/
	void awaitResumeAtRoundBoundary();
	/** A stop that reached this root's campaign in flight (a cmd_HALT, while a pause held it or not) ends the
	 *  campaign at an exchange with its children as at a pricing round's head: the rootHalted exception, which
	 *  dipSolver() turns into the one final halted envelope. Returns where no stop is pending. */
	void endCampaignIfHalted(const char* where);

	/**
	Reports whether the solver state machine is quiescent, i.e. in st_NONE or
	st_COMPLETED, and therefore not mid-solve.

	The durable RMP service uses this to decide when a earlier adopted
	pf_Rmp_Module may be retired: a module that is still driving a solve must
	never be freed underneath it.
	*/
	bool isQuiescent() const;

	/**
	Releases every pf_Rmp_Module this manager owns, and clears the current
	module pointer.

	OWNERSHIP: the manager takes ownership of each pf_Rmp_Module handed to
	manage() -- the listener allocates one per arriving sample and hands it
	off -- and holds them in m_RmpsToSolve for the life of the service. This
	is the shutdown half of that contract, called by the service main loop
	after the loop exits and before the DDS participant is torn down.
	*/
	void releaseModules();

	/*
	Frees the DDS wrappers a mid's two faces made --
	ensureMidFaces()' REDUCED_COSTS filtered topic, subscriber and reader and
	SUBPROB_SOLUTION writer, ensureMidResourceFaces()' RESOURCE_ALLOCATION
	filtered topic and reader and RESOURCE_RESPONSE writer -- and nulls each
	pointer. Called by the service main AFTER the participant's teardown has
	deleted every entity they reference, never before; a root, which made no
	face, frees nothing. The faces' event queues and mailbox are not DDS
	objects and are left as they were.
	*/
	void releaseMidFaces();

	UtilParameters* getUtilParam();

	/*
	Solve the mathematical program for which \p rmpToSolve_ptr points to the pf_Rmp_Module to be solved.

	Several commands may be specified in the pf_Rmp_Module. These commands are handled in the order that
	they occur. For example:

	   - pfCmd_ns::cmd_SETUP indicates to setup the RMP encapsulated by the pf_Rmp_Module which
		 is pointed to by the rmpToSolve_ptr argument. This enables that RMP to be solved when a SOLVE
		 command is received. Note that a SOLVE command may be a subsequent command in the current
		 collection of commands (within the pf_Rmp_Module pointed to by the rmpToSolve_ptr argument).

	   - pfCmd_ns::cmd_SOLVE indicates to solve the RMP set up before it. Although this
		 command is received via a rmpToSolve_ptr, the SOLVE operation is performed on the current member
		 variables, e.g. m_RmpToSolve_ptr. This could have been setup by the current collection of commands
		 passed within the RMP pointed to by rmpToSolve_ptr. Alternatively, this could have been setup by
		 a previous call to pf_RmpService_Solver_Manager::solve() containing a pointer to a pf_Rmp_Module
		 that included a SETUP command, but may or may not have included a SOLVE command.

	   - pfCmd_ns::cmd_UPDATE treats the pf_Rmp_Module simply as a vehicle to provide costs from the
	     associated pf_Subprob_Module that published this pf_Rmp_Module. This command adds that subproblem 
		 costs to the current collection of subproblem costs. Generally speaking, a SOLVE operation will not 
		 proceed until all subproblems have responded. 
	*/
	int manage(pf_Rmp_Module* rmpToSolve_ptr, pf_Constructs_Courier* constructsCourier_ptr);

	//=====================================================================
	// Internal runtime events
	//
	// These are the entry points through which the rest of the RMP service
	// drives the state machine. Nothing outside this class writes solver
	// state; it raises one of these instead.
	//=====================================================================

	/**
	* Raised by pf_DecompApp::solveRelaxed() immediately before it arms the
	* expected reply and publishes a reduced-cost vector to a subproblem.
	*
	* Returns false when the machine refused the transition, which happens
	* when the iteration ceiling has been reached; the caller must then
	* abandon the pricing request rather than publish it.
	*/
	bool raiseGeneratedReducedCosts();

	/**
	* Raised by pf_DecompApp::solveRelaxedAll() with the result of publishing
	* the round's reduced-cost vectors.
	*/
	void raiseReducedCostsPublished(bool published);

	/**
	* Raised by pf_DecompApp::solveRelaxedAll() on the campaign thread when
	* every published block of the round has filled.
	*/
	void onSubprobSolutionAccepted();

	/**
	* Raised by pf_DecompApp::solveRelaxedAll() when a round ends unclean.
	* Returns true when the configured policy says the master loop should
	* carry on (policy=ignore, the default and today's behaviour).
	*/
	bool raiseSubprobSolutionTimeout();

	/**
	* The batch-pricing reply table, or null when no decomposition application
	* is current: one load of the slot. pf_SubprobSolution_Listener calls this
	* once per sample to decide whether the reply belongs to a per-block slot or
	* answers no outstanding request, and works on the copy it got.
	*/
	std::shared_ptr<pf_ReplyTable> getReplyTable() const;

	/**
	* The peer-liveness set -- for the listeners' marks (DDS
	* threads) and the waits' reads (the campaign thread). Never null.
	*/
	pf_PeerLiveness& peerLiveness() { return m_PeerLiveness; }

	/**
	* Whether a child's answer accepted in \p campaign carried an account of
	* blocks priced in place of a service below it, since this solve's failure
	* state is reset. The application asks it on its own thread
	* (pf_DecompApp::noteStandInBelow()); the reply listener never reaches the
	* application, which main may retire meanwhile.
	*/
	bool standInBelowReported(const std::string& campaign) const
	{
		std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
		return !campaign.empty() && m_StandInBelowReportedFor.count(campaign) != 0U;
	}

	/**
	* The host a child's state.module_adopted record named,
	* or "unknown" before any record of it.
	*/
	std::string childHost(unsigned long long childServiceId) const;

	/**
	* Raised by dipSolver() on its terminal paths. The outcome is stashed and
	* the matching action body publishes the results envelope.
	*/
	void raiseSolveOutcome(
		pf_DecompApp* decompApp_ptr,
		const DecompMainParam& decompMainParam,
		pf_SolveStatus overrideStatus,
		bool useOverrideStatus,
		const std::string& failureDiagnostic,
		bool solverFailed);

	/** The current machine state. Diagnostics and tests only. */
	pfSolver_ns::solverStates solverState() const;

	/**
	* The per-subproblem policy table. The generalized submission path
	* installs attributes on it; the legacy path leaves it empty and the
	* environment levels of the precedence chain decide.
	*/
	pf_FailurePolicyTable& policyTable();

	/**
	* Raises one converged no-solution outcome for a block (ruling P1). Called
	* from pf_DecompApp at every site in the memo's P1 table -- reply timeout,
	* write failure, empty or lost reply, and reported subproblem failure --
	* so that all of them reach the same policy decision carrying their cause
	* as data rather than as a difference in control flow.
	*/
	void recordNoSolution(const pf_NoSolutionOutcome& outcome);

	/**
	* Erases the pause promotion the hook filed for this block, under
	* the lock the hook files it under, and returns whether one is there. The
	* price collector's pause_decided_off_slot fallback calls it right after it
	* parks the Paused outcome itself: the drain that would have consumed the
	* promotion parked nothing, so without this the entry would stay on file until
	* the campaign boundary -- inert only because matchesOutstanding() refuses
	* a stale iteration. Nothing is decided here; the entry is dead state.
	*/
	bool consumePausePromotion(int blockId);

	/** True when any outcome is parked awaiting the policy for this round. */
	bool hasPendingNoSolutions() const;

	/**
	* True when a block already resolved by Substitute in this solve should be
	* skipped for the remainder of it (memo B5). Substitute's round-skip is
	* part of the policy's definition, not a global setting.
	*/
	bool blockIsSubstituted(int blockId) const;

	/** Whether the failure policy substituted this block in this campaign: its entry exists, skipped this round or not. */
	bool blockHasSubstitution(int blockId) const;

	/**
	* The cause the block's substitution entry records -- the one
	* the envelope prints in substitutedBlocks[].cause -- or ReplyTimeout when
	* the block has no entry. pf_DecompApp::solveRelaxedAll()'s substituted-
	* block skip stamps its per-round outcome with it, so a block substituted
	* because its child paused (or reported a failure) is not logged as a
	* reply timeout in every later round.
	*/
	pf_NoSolutionCause substitutionCause(int blockId) const;

	/**
	* Counts one skipped round against a block's
	* substitution entry, for a pricing round in which EVERY block took the
	* substituted-block skip and nothing is dispatched. It parks no outcome,
	* publishes nothing and raises no machine event: no policy action runs in
	* such a round to resolve a parked outcome, so the count is bumped here,
	* directly, where recordSubstitution() would otherwise bump it. A block
	* with no substitution entry is left alone and false is returned.
	*/
	bool recordRoundSkipped(int blockId);

	/** True when a policy resolved to Abort and the solve must terminate. */
	bool abortRequested() const;

	/** True while a policy abort waits for the campaign
	 *  thread's terminal event to reset the machine. */
	bool abortAwaitsTerminalEvent() const;

	//=====================================================================
	// THE LOCAL BLOCKS.
	//
	// A block whose binding says placement.local has no subproblem service.
	// Its compile unit arrived on THIS module as pf.local.<id>.* attributes
	// (on the pf.mid.subprob_source precedent), setupRmp() compiles
	// it beside the master's own model, and solveRelaxedAll() answers its
	// pricing request on the DIP thread -- in the window it would otherwise
	// spend blocked waiting for the REMOTE blocks.
	//
	// The two entry points below are the whole of what pf_DecompApp needs, and
	// they are the same shape as the policy entry points above it: a set to
	// consult and a call to make.
	//=====================================================================

	/**
	* The DIP block numbers this module prices IN PROCESS, empty on every
	* document that designates none. pf_DecompApp copies it once per setup
	* (setLocalBlocks) so the pricing hook consults a member rather than
	* reaching back through the manager on every block of every round.
	*/
	const std::set<int>& localBlockNumbers() const;

	/**
	* Prices one local block against the reduced costs the parent built for it.
	*
	* `prices` is the identical vector buildReducedCostsForBlock() would have
	* published to a remote leaf, and `column` comes back in the identical shape
	* a remote leaf replies in, so the caller hands it to the same
	* buildVarForBlock(). Returns false with the structured record already
	* emitted; the caller degrades the block exactly as it degrades a remote one.
	*/
	bool solveLocalBlock(
		int blockNumber,
		const pfVar_ns::reducedCostVars& prices,
		pfVar_ns::subprobSolutionVars& column,
		pf_LocalPriceStats& stats);

	/**
	* THE fail_run RESPONSE of docs/design/rider_timeouts.md s3.1.
	*
	* A CERTIFY RIDER whose deadline expired on every attempt the document
	* allowed has left an emptiness claim UNSETTLED, and s3.1 forbids any
	* response that treats that as a certification. fail_run is the honest
	* answer: end the run, name what went unproven, and conclude NOTHING about
	* the claim.
	*
	* THIS IS NOT A MISSING-SUBPROBLEM POLICY EVENT and deliberately does not
	* travel through recordNoSolution(). That policy answers "this block
	* produced no COLUMN this round", whose default answer -- Substitute -- is
	* honest for a column and catastrophic for a PROOF: DIP would price the
	* block locally, the run would converge, and an unproven claim would ride
	* out on an Optimal envelope. Routing a rider exhaustion through the policy
	* table would also have to install an abort the operator never wrote, and
	* the escalation record would then name "attribute" as the provenance of a
	* decision the document did not make.
	*
	* So this takes the abort path's MECHANISM -- a path-scoped
	* pf_ResultsServiceError, m_AbortRequested and one PF_SERVICE_STATUS record
	* -- while owning its own NAME and its own reason. It publishes NO envelope
	* of its own: the ordinary terminal path already carries serviceErrors() out
	* and already forces an Error status when that list is non-empty, so one
	* campaign still produces exactly one envelope. \p errorCode is the caller's, because the code that names this
	* failure belongs beside the contract that defines it.
	*
	* No CSV row and no new state: the run ends through st_NONE exactly as an
	* Abort-policy run does, which is the same reason ruling P4 needed none.
	*/
	void failRunOnRiderTimeout(
		unsigned long long subprobServiceId,
		unsigned int iterCount,
		const std::string& errorCode,
		const std::string& detail);

	/**
	* THE TERMINAL-UNSETTLED ARM's run-ending call, and the CAUSE-NEUTRAL
	* sibling of failRunOnRiderTimeout().
	*
	* A candidate-terminal pricing round that holds an emptiness claim whose
	* certify-rider reply is never READ ends the run here. It is reached on
	* documents that configured NOTHING -- no riderTimeout block, so no retry, no
	* failure record and no onExhaustion value -- which is exactly why it cannot
	* be failRunOnRiderTimeout(): that function's message names a deadline, its
	* retries and the document's fail_run, and none of the three exists on this
	* path. Reusing it would log a false sentence.
	*
	* THE MECHANISM IS IDENTICAL and deliberately shared (see
	* failRunWithNamedClaim): a path-scoped pf_ResultsServiceError,
	* m_AbortRequested, one PF_SERVICE_STATUS record, and NO envelope of its own.
	* What differs is the NAME -- \p errorCode is the caller's
	* solver.terminal_claim_unsettled -- and the sentence.
	*
	* THE TWO CODES ARE NOT FOLDED. solver.rider_timeout_exhausted means the
	* policy the document wrote fired; solver.terminal_claim_unsettled means the
	* structural floor did, on any cause, with or without a block. See the literal
	* beside pfRiderTimeoutErrorCode in pf_DecompApp.cpp.
	*
	* AND IT STILL CANNOT SETTLE A CLAIM. Nothing in this file can reach
	* pfCertClaim, which is the same structural reason rider_timeouts.md s3.1
	* gives for the response half of that contract: it is not trusted to behave,
	* it is simply not given the ability to misbehave.
	*/
	void failRunOnUnsettledClaim(
		unsigned long long subprobServiceId,
		unsigned int iterCount,
		const std::string& errorCode,
		const std::string& detail);

	/**
	* Consumes one child lifecycle status.
	*
	* SubproblemPaused converges onto the SAME per-subproblem policy every
	* other no-solution mechanism reaches -- pf_ResolveNoSolution --
	* carrying pf_NoSolutionCause::Paused as data. Substitute (the default)
	* approximates the block master-side; Abort refuses to. A pause has no
	* reaction path of its own.
	*
	* SubproblemResumed REVERSES the skip that a Paused substitution installed:
	* the block re-enters the next pricing round, the substitution record
	* survives for provenance, and reincludedAtRound records where the gap
	* closed. Only a Paused-cause skip is reversible -- see
	* pf_ResultsSubstitution.
	*
	* A SOLVER FAILURE record (solver / solver.invalid_result) is parked
	* the same way, carrying pf_NoSolutionCause::ReportedFailure -- the cause
	* pf_FailurePolicy.h always named this record as a producer of -- but ONLY
	* when pf_ReplyTable::matchesOutstanding() says the record answers the
	* request outstanding for that service at that iteration. A stale record
	* is logged and discarded; no outcome is recorded for it.
	*
	* \p round is the pricing round the status is observed in, or -1 when it
	* arrived outside one. Returns true when it changed something.
	*/
	bool onChildLifecycleStatus(
		const pf_ChildStatusRecord& record,
		int round);

	/**
	* Ruling D10: pause is a FLAG, not a solver state. The transition
	* fixture is frozen and carries no pause row; what pause changes is whether
	* this master STARTS another round, which is a question asked at the round
	* boundary and nowhere else. The solve state underneath is untouched, which
	* is what makes resume a no-op on everything but this flag.
	*
	* Set from the service thread and from the DIP solver thread's round
	* boundary, read from both, hence atomic.
	*/
	std::atomic<bool> m_Paused{false};

	/** Campaign correlation last seen on a control command; echoed on status. */
	std::string m_LastCorrelationId;

	/** The control-plane listener, or null when the service created none. */
	pf_Control_Commands_Listener* m_CommandsListener_ptr = nullptr;

	/** The child-status listener, or null when the service created none. */
	pf_Child_Status_Listener* m_ChildStatusListener_ptr = nullptr;

	/**
	* One INFO line per campaign end (publishOverallResults /
	* publishResourceResults, so a mid says it once per inner campaign): how
	* many of this service's OWN status records its listener dropped since the
	* last such line, and in all. The number the own-record filter is measured
	* by; see pf_Child_Status_Listener.h, INVARIANT 1.
	*/
	void reportOwnRecordsDropped();

	/**
	* The block a child service prices for me, or -1 when that service is not
	* one of my children. Resolved through the RMP module's own
	* associated-subproblems snapshot, which is the only authority on the
	* question -- PF_SERVICE_STATUS is a broadcast channel and carries the
	* records of services this master has nothing to do with.
	*/
	int blockForChildService(unsigned long long subprobServiceId) const;

	/**
	* Stores a copy of the current module's associated-subproblems
	* snapshot in m_ServiceToBlock, or null when no module is current. Called on
	* the thread that took the snapshot or adopted the module, never on a DDS
	* thread.
	*/
	void publishServiceToBlock();

	/**
	* THE READINESS WAIT, both paradigms. Called on the
	* campaign thread before a campaign's first publication with the
	* campaign's children as (block or child index, child service id); waits,
	* bounded by pf_DecompApp::subprobReadyTimeoutSeconds(), until each child
	* has reported state.module_adopted for this campaign (its correlation id
	* when both sides carry one, else its revision). Logs one
	* state.children_ready record either way and one transport.children_not_ready
	* WARNING per missing child, and returns the missing ones: index -> the
	* detail their no-solution record carries. An empty list returns at once
	* (a master with no remote child waits for nothing). \p path is "price" or
	* "resource", for the record.
	*/
	std::map<int, std::string> awaitChildrenReady(
		const std::vector<std::pair<int, unsigned long long>>& children,
		const char* path);

	/**
	* THE BUDGET A WAIT FOR A CHILD TAKES, computed afresh
	* for every wait and logged for every wait (state.reply_deadline, detail
	* `phase=deadline; ...; wait=<which>; remaining_ms=<n>; exhausted=<0|1>`,
	* on this master's own stream). \p wait names the wait on the record:
	* reply, farm, resource, readiness or rider. A caller that honours
	* the budget checks `exhausted` first and ends the campaign through
	* recordWindowExhausted() instead of waiting at the 1 s floor.
	*/
	pf_ReplyDeadlineBound waitBudget(const char* wait, bool logRecord = true);

	/** Waits for a retry only while the campaign can still publish. */
	pf_RetryWaitOutcome waitForPublishRetry(unsigned int backoffMs);

	/**
	* The same budget from a wait's own limit -- a child's
	* declared reply limit (pf.limits.<id>.replyTimeoutSeconds) where the
	* overload above takes PF_SUBPROB_REPLY_TIMEOUT_SECONDS. The record gains
	* `limit_seconds=<n>; limit_source=<instance|binding|model|environment>`
	* at its END when \p limit is reported (the module declares a reply
	* limit); otherwise it is the overload above.
	*/
	pf_ReplyDeadlineBound waitBudget(const char* wait, const pf_WaitLimit& limit, bool logRecord = true);

	/**
	* THE EXHAUSTED WINDOW IS A TERMINAL. Records ONE
	* WindowExhausted outcome for this campaign (the record
	* transport.window_exhausted, scope this master), which the policy step
	* always resolves to Abort. Returns false, recording nothing, when this
	* campaign already recorded one or a pending outcome of this round already
	* resolves to Abort (the campaign ends by that ONE named outcome instead).
	*/
	bool recordWindowExhausted(
		int blockId,
		unsigned long long childServiceId,
		int round,
		unsigned long iterCount,
		const pf_ReplyDeadlineBound& budget);

	/**
	* THE STOP FLAG ENDED A WAIT. Records ONE
	* ServiceStopping outcome for this campaign (the record
	* transport.service_stopping, scope this master), which the policy step
	* always resolves to Abort, and notes \p childServiceId owed (the release
	* tells it at the terminal). Returns false, recording nothing, when this
	* campaign already recorded one, or when a pending outcome of this round
	* already resolves to Abort (the campaign ends by that ONE named outcome).
	*/
	bool recordServiceStopping(
		int blockId,
		unsigned long long childServiceId,
		int round,
		unsigned long iterCount,
		const char* wait);

	/** The readiness wait's last bound in ms (-1 before the first). */
	long long readinessWindowMs() const;

	/**
	* Starts the campaign clock at ADOPTION with the adopted
	* module's window and depth. A root restarts it on every adoption; a mid
	* keeps a clock already running for the same submission token (a spot
	* update re-adopting a module of the campaign it serves).
	*/
	void startCampaignClock(bool fromAdoption = true);

	/**
	* DDS thread, the readiness hook: the first
	* state.module_adopted record of \p submission marks the campaign's
	* ARRIVAL at this master. startCampaignClock() at adoption starts the clock
	* there, so a campaign queued behind another keeps only the budget it has
	* left (origin=arrival; queued_ms= on the deadline record). The running
	* campaign's token is never re-marked; at most 32 marks are held.
	*/
	void noteCampaignArrival(const std::string& submission);

	/**
	* Called as a campaign's cmd_SOLVE is taken: the clock
	* already runs from adoption. A ROOT whose solve follows no fresh adoption
	* (a rerun of a problem it already solved) restarts it; a mid never
	* restarts it here.
	*/
	void noteCampaignSolveStart();

	/** True when a pending outcome of this round resolves to Abort. */
	bool pendingOutcomeAborts();

	/**
	* THE RELAY. A mid republishes a child's record with its own
	* segment prepended, which is what turns "subproblem:10048" into
	* "subproblem:1048/subproblem:10048" by the time the application sees it.
	*
	* Only a mid relays, and only records from its OWN children. A root has
	* nobody to relay to, and a record that did not come from a child of mine
	* is somebody else's subtree: attributing it to mine would be a lie that
	* every level above would then repeat.
	*/
	void relayChildStatus(const pf_ChildStatusRecord& record);

	/** Publishes one PF_SERVICE_STATUS lifecycle record with category State. */
	void publishLifecycleStatus(const char* code);

	/**
	* The service main's stop flag, injected because g_StopRequested is a
	* main-file global with no header. Null is treated as "no stop requested",
	* which is correct for the unit targets that construct a manager directly.
	*/
	const std::atomic<int>* m_StopFlag_ptr = nullptr;

	bool stopRequested() const;

	/**
	* The stop flag itself, for the waits that read it between
	* slices (pf_StopWait.h). Null when none is injected.
	*/
	const std::atomic<int>* stopFlag() const;

	/** P3 provenance for the envelope: the blocks priced by substitution. */
	std::vector<pf_ResultsSubstitution> substitutions() const;

	/** P4 escalation payload for the envelope, in the emitted order
	*  (pf_SortServiceErrors()). */
	std::vector<pf_ResultsServiceError> serviceErrors() const;

	/** Clears the per-solve provenance and abort state. */
	void resetFailureState();

	/**
	* True, with the envelope's diagnostic in
	* \p diagnosticOut, when the exception described by the three strings is
	* DIP's local-MIP status exception (DecompSubModel::solveAsMIPCbc, "CBC
	* solver 2nd status") AND the block DIP is pricing when it threw is a
	* substituted block whose child claimed it infeasible. Root only.
	*/
	/**
	* The predicate above, factored so both roles evaluate
	* the same thing: the three strings are DIP's local-MIP status exception AND
	* the block DIP is pricing when it threw (lastRelaxedBlock()) is a
	* substituted block whose child claimed it primal infeasible. The claim, when
	* it holds, in \p claimOut. Pure with respect to the machine: it decides
	* nothing -- confirmsInfeasibleClaim() makes it a verdict at a root, and the
	* CoinError catch makes it a `proof=confirmed` record at a mid.
	*/
	bool infeasibleClaimHolds(
		const std::string& exceptionMessage,
		const std::string& exceptionMethod,
		const std::string& exceptionClass,
		pf_InfeasibleClaim& claimOut);

	/**
	* A PROOF COMPLETED BELOW. When
	* a parked outcome's block carries a `confirmed` claim, the verdict is taken
	* here, before any policy resolves: at a ROOT the campaign ends infeasible
	* (bounds 0.0, no serviceErrors) with a diagnostic naming the mid and the
	* leaf; at a MID the inner campaign ends and its record upward carries
	* `proof=confirmed`. True when it fired.
	*/
	bool applyConfirmedInfeasibleVerdict(const std::vector<pf_NoSolutionOutcome>& outcomes);

	bool confirmsInfeasibleClaim(
		const std::string& exceptionMessage,
		const std::string& exceptionMethod,
		const std::string& exceptionClass,
		std::string& diagnosticOut);

	//=======================================================================//
	// THE RESOURCE-DIRECTED (BENDERS) BINDING.
	//
	// Everything below is reached only when the managed module's boundary
	// attributes say paradigm=resource_directed. A price-directed module never
	// enters any of it, which is why the price path's bytes are unmoved.
	//
	// THE DIVISION OF LABOUR. pf_BendersMaster owns the algorithm and is
	// DDS-free; what lives here is exactly the part that needs a
	// constellation -- arming a mailbox, writing a sample, waiting for a
	// round, and turning the outcome into a results envelope. The two meet at
	// the loop's Publisher and Collector sinks.
	//=======================================================================//

	/** True when this module's boundary attributes say resource_directed. */
	bool isResourceMode() const;

	/**
	 * The RESOURCE_ALLOCATION writer, supplied by the RMP service main once
	 * its publisher exists. A resource master with no writer refuses to start
	 * a campaign rather than converging over an empty wire -- a master that
	 * published nothing would collect nothing, install no cuts, and report its
	 * unconstrained relaxation as optimal.
	 */
	void setResourceAllocationWriter(pf_ResourceAllocation_Writer* writer_ptr);

	/**
	 * The two RESOURCE topics, supplied by the RMP service main
	 * once its participant exists, for a MID's upward face to build its own
	 * entities on.
	 *
	 * A resource master creates both topics at startup and uses one end of
	 * each: it WRITES allocations and READS responses. A mid needs the other
	 * end of both -- a content-filtered RESOURCE_ALLOCATION reader and a
	 * RESOURCE_RESPONSE writer -- and cannot create the topics itself without
	 * duplicating ones the participant already holds.
	 *
	 * BY SETTER RATHER THAN THROUGH THE CONSTRUCTS COURIER, which is how
	 * REDUCED_COSTS and SUBPROB_SOLUTION reach the mid's price face. The
	 * courier's addTopicByType() narrates its whole table to stdout, and a
	 * price-directed ROOT that printed "RESOURCE_ALLOCATION" would break
	 * tests/e2e/assert_mixed.sh's composition invariant -- the rule that a
	 * price parent never learns its child's paradigm. Measured: pf005x went RED
	 * on exactly that, with the right objective.
	 */
	void setResourceTopics(pf_Topic* allocationTopic_ptr, pf_Topic* responseTopic_ptr);

	/**
	 * One decoded RESOURCE_RESPONSE, from the listener's OpenDDS thread.
	 *
	 * Thin by the same rule the price path follows: it routes into the
	 * response table and returns. Nothing is solved, and no state machine
	 * event is raised, on a transport thread.
	 */
	void onResourceResponse(const pf_ResponseSnapshot& snapshot);

	/** The per-round mailboxes, for the listener. */
	pf_ResponseTable* getResponseTable();

private:

	/**
	* A MID HOLDS. True, with the module kept, when
	* \p rmpToSolve_ptr is a submission's mid module of the SAME revision
	* under another campaign token and this mid serves a campaign: it is held
	* in arrival order (at most 16, the root's bound; one more is refused by
	* name) until its parent releases that campaign. False: adopt it
	* -- and, for a submission's module, relay its release down.
	*/
	bool holdQueuedMidModule(pf_Rmp_Module* rmpToSolve_ptr);
	/**
	* THE BOUNDARY AT A MID. The module of \p campaign, held,
	* is adopted through manage(); a module held before it is dropped by name.
	*/
	void adoptQueuedMidModule(const std::string& campaign, pf_Constructs_Courier* constructsCourier_ptr);
	/** cmd_RELEASE arrived naming \p submission (the command pump). */
	void noteRelease(const std::string& submission);
	/** A noted release, taken at the mid's idle point. */
	void adoptReleasedMidModule(pf_Constructs_Courier* constructsCourier_ptr);
	/** cmd_RELEASE for \p module_ptr's campaign to each of its children. */
	void relayRelease(pf_Rmp_Module* module_ptr);
	/**
	* A ROOT's submission starts: state.submission_started to
	* the submitting application, the release relayed to its children, and the
	* root counts itself running until endRootAdmission(). False for every
	* other module.
	*/
	bool beginRootAdmission(pf_Rmp_Module* rmpToSolve_ptr);
	void endRootAdmission();
	/** The modules still queued at a mid, freed at shutdown. */
	void releaseQueuedModules();

	/**
	* The shared body of failRunOnRiderTimeout() and
	* failRunOnUnsettledClaim(): the path-scoped pf_ResultsServiceError, the
	* abort, and the one PF_SERVICE_STATUS record. \p logMessage is the ONE thing
	* the two callers do not share, because a rider that exhausted a configured
	* deadline and a terminal round that is never settled are different facts and
	* a record that stated one for the other would be false.
	*/
	void failRunWithNamedClaim(
		unsigned long long subprobServiceId,
		unsigned int iterCount,
		const std::string& errorCode,
		const std::string& detail,
		const char* logMessage);

	/** Set by setupRmp() from the module's attributes. */
	// atomic: the setup writes it on the service's thread and the child-status hook reads it on the transport's
	std::atomic<bool> m_ResourceMode{false};

	/** One entry per resource_directed boundary this master parents. */
	std::vector<pf_ResourceBoundaryView> m_ResourceBoundaries;

	pf_BendersConfig m_BendersConfig;
	pf_BendersMaster* m_BendersMaster_ptr = nullptr;
	pf_ResponseTable m_ResponseTable;
	pf_ResourceAllocation_Writer* m_AllocationWriter_ptr = nullptr;

	/** The outcome of the campaign just run, for the envelope. */
	pf_BendersOutcome m_LastBendersOutcome;

	/**
	 * The halted diagnostic of a resource campaign at a
	 * ROOT whose every abort is a stopped child's; empty otherwise. Written by
	 * the policy action, read by publishResourceResults(), cleared at
	 * resetFailureState(); under m_NoSolutionMutex.
	 */
	std::string m_ResourceStopHalt;

	/**
	 * The round the loop is currently publishing or collecting.
	 *
	 * Held here rather than passed around because the response table matches
	 * by EXACT iteration (pf_ResponseTable.h) and the listener has to be told
	 * which round it is collecting for before the first sample can arrive.
	 */
	unsigned long m_ResourceRound = 0UL;

	/**
	 * The highest round number any campaign of this service has published.
	 *
	 * Held HERE, on the manager, and never reset, for exactly the reason the price
	 * path's counter is held on the MODULE and not on the per-campaign
	 * pf_DecompApp (pf_DecompApp.cpp, buildReducedCostsForBlock(), advances
	 * pf_Rmp_Module::m_IterCount): the number a campaign publishes is what every
	 * leaf's monotonic stale-drop watermark compares against, so a counter that
	 * restarts with each fresh object makes a legitimate second campaign
	 * indistinguishable from a stale reply and the leaf drops it.
	 *
	 * runMidBendersCampaign() builds a FRESH pf_BendersMaster per pricing
	 * event by design, so the counter cannot live there. It lives here, is
	 * handed to each campaign through pf_BendersMaster::setRoundBase(), and is
	 * advanced by the rounds that campaign ran.
	 *
	 * This does NOT weaken the stale drop. A late allocation still carries the
	 * lower number it is stamped with at publish time and is still rejected;
	 * what changes is only that the producer never reissues a number it has
	 * already used, which is the property the watermark always assumed.
	 */
	unsigned long m_ResourceRoundHighWater = 0UL;

	/** True once this round's allocations have all been written. */
	bool m_RoundPublishFailed = false;

	/**
	 * Builds m_BendersConfig from the module, the boundary attributes and the
	 * seam's artifacts. False when the document and the compiled model
	 * disagree -- an unresolvable coupling name is a refusal, never a skip.
	 */
	bool buildBendersConfig();

	/** Runs one full campaign; the resource-mode counterpart of dipSolver(). */
	void runBendersCampaign();

	/**
	 * The resource loop's TERMINAL EVENT, the twin of the one dipSolver()
	 * raises for the price loop. Without it the master half would never leave
	 * st_RUNNING_SOLVER, so row 34 (st_COMPLETED --cmd_SOLVE-->
	 * rerun_previous_problem) would be unreachable and a resource MID could
	 * answer its parent exactly once.
	 */
	void raiseResourceCampaignTerminalEvent(const pf_BendersOutcome& outcome);

	/** The loop's Publisher sink. */
	bool publishAllocation(
		const pf_BendersChild& child,
		unsigned long iterCount,
		const pf_AllocationPayload& allocation);

	/** The loop's Collector sink. */
	/**
	 * THE RESOURCE HALF. The DDS-thread hook's resource branch: a child's
	 * solver.invalid_result is routed through pf_ResponseTable::routeFailure()
	 * -- matched to the outstanding allocation by service and EXACT round, the
	 * monotonic number -- so an infeasible or failed resource child
	 * releases collectResourceResponses() at once instead of at the deadline,
	 * and a stale report (a prior campaign's round) is rejected as a stale cut
	 * is. Taken only while the response table is armed, i.e. a resource round
	 * is in flight; the price hook is separate.
	 */
	void onResourceChildFailureArrived(const pf_ChildStatusRecord& record);

	/**
	 * The hook's resource PAUSE arm, the resource twin of the
	 * price hook's markTimedOut(blockId, Paused): a paused resource child's
	 * slot is retired as Paused on arrival, so collectResourceResponses()
	 * wakes at once instead of at the reply deadline, and reads the cause off
	 * the slot (reportedPause()). A pause that answers a request must answer
	 * the round in flight; a command ack (iterCount 0) retires the child's
	 * slot as the price hook's ack does. Taken only while the response table
	 * is armed.
	 */
	void onResourceChildPauseArrived(const pf_ChildStatusRecord& record);

	/**
	 * The hook's resource STOP arm, the pause arm's
	 * twin: a stopped resource child's state.subproblem_stopped retires its
	 * slot ChildStopped, so collectResourceResponses() wakes at once and
	 * resolves the child under the cause stopped (reportedStop()).
	 */
	void onResourceChildStopArrived(const pf_ChildStatusRecord& record);

	/**
	 * The Benders child index whose subproblem service this is,
	 * or -1. The resource path's membership test for the drain, which the
	 * price path answers with blockForChildService().
	 */
	int resourceChildForService(unsigned long long subprobServiceId) const;

	bool collectResourceResponses(
		unsigned long iterCount,
		std::vector<pf_BendersResponse>& responses);

	/** Publishes OVERALL_RESULTS for a resource campaign. */
	void publishResourceResults(const pf_BendersOutcome& outcome);

	// The four resource action bodies the resource machine rows name.
	void actionPublishAllocationToSubproblems();
	void actionArmResourceResponseWaitForCurrentIteration();
	void actionEmitFailedToPublishAllocationAndReset();
	void actionResumeResourceIterationWithResponses();

};


