//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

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

#include "pf_Globals.h"



class pf_Constructs_Courier;

class pf_ReducedCosts_Reader;


#include "pf_Globals.h"

#include "pf_Constructs_Courier.h"
#include "pf_SubprobSolution.h"
#include "pf_SubprobSolution_Reader.h"
#include "pf_DeferredCommandQueue.h"
#include "pf_SolverStateMachine.h"

class pf_ServiceStatus_Writer;
#include "pf_SubprobEventQueue.h"

// The resource-directed (Benders) subproblem mode. The cut algebra, the
// payload types, the DDS-free attribute reader, and the child's half of the
// wire pair -- the child WRITES responses and READS allocations, so only the
// response writer appears here.
#include <coin/OsiClpSolverInterface.hpp>
#include <map>
#include "pf_BendersCuts.h"
#include "pf_ResourceDrive.h"
#include "pf_ResourceEnvelope_Types.h"
#include "pf_ResourceResponse_Writer.h"

// --- pf_zimpl seam begin ---
#include "pf_ZimplSeam.h"
// --- pf_zimpl seam end ---

#include <atomic>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>
#include "pf_FilteredTopic.h"
#include "pf_ReducedCosts.h"
#include "pf_ReducedCosts_Reader.h"
#include "pf_Rmp_Module.h"
#include "pf_ServiceId_Manager.h"
#include "pf_Subprob_Module.h"
#include "pf_Subprob_Writer.h"
#include "pf_Topic.h"
#include "pf_Utilize_ReducedCosts.h"

class pf_Constructs_Courier;

class pf_SubprobService_Solver_Manager
{
private:

	unordered_map <std::string, int> m_fn_2_col;
	unordered_map <int, std::string> m_col_2_fn;

	int m_ArtificialStart = 10;

	unsigned long long m_SubprobServiceId;

	// --- pf_zimpl seam begin ---
	//
	// Z3 state. The .tbl is consumed as bytes and never reaches a filesystem;
	// the .mps is consumed as bytes AND materialized, because SYMPHONY's
	// parseCommandLine()/loadProblem() pair only takes a path.
	std::string                  m_TblContents;   ///< .tbl artifact bytes
	std::string                  m_MpsContents;   ///< .mps artifact bytes
	std::string                  m_MpsPath;       ///< where the .mps is materialized
	unsigned long long           m_ZimplCampaignSeq = 0;
	pf_ZimplSeam::MaterializeDir m_MaterializeDir;
	// --- pf_zimpl seam end ---

	/** Ruling P4 escalation channel; null when the main created none. */
	pf_ServiceStatus_Writer* m_StatusWriter_ptr = nullptr;

	/**
	* Publishes one solver.invalid_result naming this service as origin.
	*
	* iterCount is the iteration of the REQUEST this failure answers (the
	* reduced-costs iterCount on the price path, the allocation's round on the
	* resource path). The master routes the record through the same
	* iteration-equality match a column goes through, so a record stamped with
	* anything else -- 0 included -- is
	* rejected as stale and costs the master its reply deadline.
	* A pause record that answers a request carries that
	* request's iterCount the same way (publishLifecycleStatus), and a pause
	* or resume command ack carries 0, because it answers no request.
	*
	* The detail is pf_BuildSolverFailureDetail(prefix, engine,
	* termination, engineMessage, rmpId, iterCount); an empty engine field is
	* omitted (pf_SolverFailureDetail.h).
	*/
	void publishSolverFailure(
		const std::string& prefix,
		const std::string& engine,
		const std::string& termination,
		const std::string& engineMessage,
		unsigned long long rmpId,
		unsigned long iterCount,
		// the failed request's own correlation id, where the caller holds it (a price request's snapshot); empty: the
		// last one this leaf accepted
		const std::string& requestCorrelationId = std::string());

	/**
	* SPOT UPDATES. The problem revision this service holds, and
	* the module held pending a deferral release. Both mirror the RMP
	* manager's; see the long comment on the gate in manage() there.
	*
	* Zero means "nothing stamped", which every unstamped submission produces, and
	* a zero on either side disables the comparison entirely.
	*/
	std::uint64_t m_HeldProblemRevision = 0ULL;
	// The problem id of the module that revision is
	// held for (pf.problem_id); empty until a module carrying one is adopted.
	// The gate compares revisions only where this and the arriving id are
	// both non-empty and equal.
	std::string m_HeldProblemId;
	pf_Subprob_Module* m_PendingRevisionModule_ptr = nullptr;
	std::uint64_t m_PendingRevision = 0ULL;

	/** Reads pf.problem_revision off an arriving module; 0 when absent. */
	static std::uint64_t revisionOf(pf_Subprob_Module* subprobToSolve_ptr);

	/** Publishes the Data / StaleRevision report for a late module; besideRevision, when not zero, is the later
	 *  update it is stale beside (the revision served, otherwise). */
	void publishStaleRevision(std::uint64_t arrivingRevision, std::uint64_t besideRevision = 0ULL);

	/** True while this machine is inside its solve cycle. */
	bool solveIsActive() const;

	/** Applies a module held pending a deferral release. */
	void adoptPendingRevisionModule();

	/**
	* Ruling D10: pause is a FLAG on this manager, not a solver state.
	*
	* The transition fixture (tests/fixtures/pf_solver_state_transitions.csv) is
	* the frozen record of the diagrams and carries no pause row, so inventing
	* st_PAUSED would mean either editing that record or running a machine that
	* no longer matches it. Neither is acceptable, and neither is necessary: what
	* pause has to change is whether this service ANSWERS, which is a question
	* asked at the head of onReducedCostsEvent() and nowhere else. The solve
	* state is preserved untouched underneath it, which is exactly what resume
	* needs in order to be a no-op on everything but the flag.
	*
	* Written from the service event loop (control commands) and read from the
	* same thread, so no lock is required; atomic anyway because a future reader
	* on another thread would otherwise be a data race nobody would notice.
	*/
	std::atomic<bool> m_Paused{false};

	/**
	* The campaign correlation last seen on a control command, echoed on every
	* lifecycle status this service publishes. Empty until one arrives, which is
	* the honest value: nothing else on the subproblem side carries a CID.
	*/
	std::string m_LastCorrelationId;

	/**
	* Publishes one PF_SERVICE_STATUS lifecycle record with category State.
	*
	* iterCount is the iteration of the request the record
	* answers: the request gates pass the reduced-costs iterCount or the
	* allocation's round, so the master can match the pause to its outstanding
	* request and key its own echo out; the cmd_PAUSE / cmd_RESUME acks pass 0.
	*/
	void publishLifecycleStatus(
		const char* code,
		const std::string& correlationId,
		unsigned long iterCount);

	/**
	* THE READINESS RECORD. One PF_SERVICE_STATUS
	* state.module_adopted, published when setupSubprob() has adopted a module
	* (both paradigms), so the master's first publication of the campaign can
	* wait for it. Detail: pf_ReadinessTable::formatDetail() with the module
	* id, the revision and the module's submission token (the
	* key the master waits for); a subproblem module carries no correlation id.
	*/
	void publishModuleAdopted();

	pf_Utilize_ReducedCosts* m_UtilizeReducedCosts_ptr = nullptr;

	/**
	* The command set that rode along with the current reduced costs.
	*
	* runSubproblemSolve() rebuilds it on every solve and hands the mailbox a
	* NON-OWNING pointer to it (pf_Utilize_ReducedCosts::setCommands stores the
	* pointer and never frees it). This manager is its one owner: the next
	* solve's set replaces it, and the replaced one is freed only after the
	* mailbox points at its successor.
	*/
	std::unique_ptr<pf_Commands> m_SolveCommands_ptr;

	pf_SubprobSolution* m_SubprobSolution_ptr = nullptr;

	pf_Constructs_Courier* m_ConstructsCourier_ptr = nullptr;

	OsiSymSolverInterface m_OsiSymph;

	// The model's objective as loaded, COPIED out of OsiSym when runSymphony()
	// first loads the model. getObjCoefficients() returns a pointer
	// into OsiSym's cached column rim, and the first setObjCoeff() frees that
	// cache (freeCachedColRim), so no pointer into it may be held across a
	// modifying call. Every later reader reads this copy.
	std::vector<double> m_OrigCoefs;

	// True once runSymphony() has loaded the model; cleared to force a reload.
	bool m_SymphonyModelLoaded = false;

	//=====================================================================//
	// PF_TEST_CHILD_FARM_THREADS, pf_FarmOnPool.h.
	//
	// ONE CONTAINER PER WORKER, and that is the whole reason this member
	// exists. pf_SolverEngine.h's rule already makes the ENGINE half of a
	// threaded farm free -- "the ENGINE is the per-solve factory product
	// (created from the registry, stateless, discarded), and the MODEL keeps
	// the lifetime its call site already gave it", and pf_Engine_Highs holds no
	// Highs member at all, so two workers can each construct their own. What
	// they cannot share is the MODEL: a perturbed solve is a DIFFERENT OBJECTIVE
	// on the same matrix, the objective lives on the container, and m_OsiSymph
	// is one container that runSymphony() re-stamps every round. So each worker
	// gets its own, loaded by the SAME loader from the SAME MPS as m_OsiSymph,
	// SERIALLY on the event-loop thread (a SYMPHONY environment is built once
	// per container and never concurrently), and verified against m_NumCols
	// before a single thread is started.
	//
	// AND THE GATE REFUSES RATHER THAN GUESSES. It threads only when the
	// solving engine does NOT solve the caller's model
	// (pf_SolverEngineBackend::solvesCallerModel() false -- highs), because then
	// the container is READ-ONLY for the whole solve and the answer comes back
	// in pf_EngineSolveResult::primal; and only when the price model carries no
	// integers, because solveMip() at a price child IS the Osi path. On an
	// integral model, an Osi engine, an unloaded model or a container whose
	// column count disagrees, m_FarmThreadState goes to -1 and the farm stays
	// the serial one. Nothing here is constructed on a run with the gate off.
	//=====================================================================//
	std::vector<std::unique_ptr<OsiSymSolverInterface> > m_FarmThreadModels;
	int m_FarmThreadState = 0;          // 0 untried, 1 ready, -1 refused
	unsigned long long m_FarmThreadRecords = 0ULL;

	int m_NumCols = -1;

	struct BlkAndFn
	{
		int blk;
		std::string fn;
	};

	/**
	* A queue for storing commands that have been received, but are not
	* acted upon immediate. These commands are queued up in order to allow
	* higher-priority tasks to proceed, typically the actual solve operation
	* which sends a reduced-cost vector out to the subproblems and takes a
	* column proposal back from each of them.
	*/
	pfCmd_ns::pfCmdQueue m_CmdQueue;

	/**
	* The collection of pf_Subprob_Module's that are currently loaded into memory. Any of
	* these pf_Subprob_Module's can be designated as the current pf_Subprob_Module to solve, by
	* assigning the pointer to m_SubprobToSolve_ptr.
	*/
	vector <pf_Subprob_Module*> m_SubprobsToSolve;

	/**
	* The current pf_Subprob_Module to solve.
	*/
	pf_Subprob_Module* m_SubprobToSolve_ptr = nullptr;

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
	DDS::Duration_t m_SamplesAcknowleged_Timeout = { PF_DDS_ACK_WAIT_SECONDS, 0 };

	void queueHandler();

	//=====================================================================
	// Formal state machine
	//
	// The machine is the ONLY writer of solver state. The module's
	// m_SubprobSolverState is mirrored from the machine after every applied
	// transition so that existing readers of that field keep working.
	//
	// Everything below runs on the Subprob Service's own event loop thread:
	// both DDS listeners parse, snapshot, enqueue and return. The mutex
	// is kept for uniformity with the RMP manager and to keep the invariant
	// stated rather than assumed; it is held for a dispatch and nothing else,
	// so it is never held across the SYMPHONY solve or the reply publish.
	//=====================================================================

	pf_SolverStateMachine m_Machine;
	pf_DeferredCommandQueue m_DeferredQueue;
	mutable std::mutex m_MachineMutex;

	/** Re-entrancy guard: a released command can re-enter queueHandler(). */
	bool m_InQueueHandler = false;

	/** The command currently being dispatched, read by the guard resolver. */
	pfCmd_ns::pfCmd m_DispatchCommand;

	/** The module currently being managed, read by the action bodies. */
	pf_Subprob_Module* m_ModuleInFlight_ptr = nullptr;

	/** Non-zero when an action body failed in a way manage() must report. */
	int m_ActionStatus = 0;

	/** The reduced-cost vector currently being solved against. */
	pf_ReducedCostsSnapshot m_CurrentReducedCosts;
	bool m_HaveCurrentReducedCosts = false;

	/** The most recent local solve result, awaiting packaging and publish. */
	pfVar_ns::decisionVars m_SubprobSolution;

	/** The result of the most recent pf_SubprobSolution publish. */
	bool m_LastPublishSucceeded = false;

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

	/**
	* Copies the current reduced-cost snapshot into the pf_Utilize_ReducedCosts
	* mailbox, runs SYMPHONY, and maps the returned columns into
	* m_SubprobSolution. Returns false when the solve failed.
	*
	* This runs on the event-loop thread, never inside
	* pf_ReducedCosts_Listener::on_data_available, i.e. inside a DDS
	* callback on an OpenDDS receive thread.
	*/
	bool runSubproblemSolve();

	//=====================================================================//
	// pf_ChildFarm.h: child side.
	//
	// THE CHILD-SIDE FARM, run AFTER the round's own reply has been published
	// and never before it: exchange k = 1 is answered exactly as it is
	// answered today, with the same vector, the same solve, the same proof
	// token and the same reply, and the farm is work this leaf does BESIDE
	// that answer rather than instead of it.
	//
	// Both are no-ops unless PF_TEST_CHILD_FARM=1 is set for this process AND
	// the request carried the farm's settings, which only a master with the
	// same variable set ever puts on one.
	//=====================================================================//

	/**
	* Solves the K - 1 perturbed copies of the vector this round carried and
	* publishes one extra SUBPROB_SOLUTION per copy. Called at the end of
	* actionPackageSubprobSolutionForRmp(), with this round's true answer in
	* m_SubprobSolution and its true prices in m_CurrentReducedCosts; both are
	* restored before it returns.
	*/
	void childFarmExtraReplies();

	/**
	* Publishes ONE extra reply of the farm: the same four ids, the same
	* iteration and the same reserved node id as the k = 1 reply, \p answer as
	* its costs (empty is a non-proposal, which the master counts and drops),
	* and \p k named as an option of the reply's cmd_UTILIZE so the master can
	* tell it from the answer to the request. \p answeredByItsOwnSolve says
	* whether the round's records (what is proved, what stops at a limit)
	* are this extra's own solve's: its word is read from them only then.
	*/
	void publishFarmReply(unsigned long k, const pfVar_ns::subprobSolutionVars& answer,
		bool answeredByItsOwnSolve);

	/**
	 * THE INFEASIBLE POINT'S DETECTOR: run the block's own feasibility test on
	 * the EXACT OUTGOING BUFFER of a reply, and refuse by name when it fails.
	 * Returns true when the point is fine OR when the outgoing point check is
	 * unset, in which case the body is one comparison against a
	 * function-local static. Called on the k = 1 reply and on every farm
	 * reply, because both reach the same restricted master.
	 */
	/** pf_OracleMip.h, pf_OracleConfirm.h: a CONFIRM request of a plan is answered against this leaf's own model: an
	 *  exact plan at the row tolerance with every integer integral, a linear one at the tolerance its request names;
	 *  the reply's token. */
	bool runPlanConfirm(bool exactPlan, double requestTol);
	std::string m_ConfirmReplyToken;
	/** pf_TestFault.h, stale@ | stale_loose@<this leaf>: the moment named by PF_TEST_FAULT_STALE_AFTER has come (`ship`:
	 *  the model's first load, `plan_confirm`, `price_reply`); the leaf's live model moves once, and again after each
	 *  later load. faultMoveLiveRow() moves the picked row of the container and names what it did. */
	void faultStaleAt(const char* moment);
	bool faultMoveLiveRow(std::string& what);
	void faultStaleAfterLoad();
	bool m_FaultStaleMoved = false;
	unsigned long m_FaultPriceReplies = 0UL;
	bool verifyOutgoingPoint(const pfVar_ns::subprobSolutionVars& answer,
	                            const char* which, unsigned long k);

	//---------------------------------------------------------------------
	// Action bodies. One per distinct CSV action name for this machine.
	//---------------------------------------------------------------------
	void actionSetupOrSelectSubproblem();
	void actionHandleAsyncWithoutStateChange();
	void actionHandleAsyncAlertImmediately();
	void actionBeginSubproblemSolve();
	void actionUpdateCurrentSubproblemReducedCosts();
	void actionRefreshCurrentSubproblemReducedCosts();
	void actionHaltToIdle();
	void actionPackageSubprobSolutionForRmp();
	void actionEmitSolverFailureAndReset();
	void actionReturnLocalResults();
	void actionAwaitNextReducedCosts();
	void actionEmitFailedToPublishSubprobSolutionAndReset();
	void actionUpdateReducedCostsVectorThenContinue();
	void actionReturnLocalResultsIdempotently();

	bool setupSubprob(pf_Subprob_Module* subprobToSolve_ptr);

public:

	pf_SubprobService_Solver_Manager();
	~pf_SubprobService_Solver_Manager();

	//pfVar_ns::DecompSolverStatus solveRelaxed(const int whichBlock, const double* costCoeff, pfVar_ns::DecompVarList& newVars);

	pfVar_ns::decisionVars symphonySolve(pf_Utilize_ReducedCosts* utilizeReducedCosts_ptr);

	/**
	* builds and verifies this leaf's per-worker containers
	* once, on the event-loop thread, and answers whether the threaded farm may
	* run. Refuses -- permanently, for this process -- with a reason on the
	* stream when it may not.
	*/
	bool childFarmThreadModelsReady(const std::string& engineName,
	                                   bool modelIsIntegral);

	/**
	* one perturbed solve, on a worker thread.
	*
	* TOUCHES NO MEMBER BUT THE READ-ONLY MAPS (m_fn_2_col, m_col_2_fn,
	* m_NumCols) and the container it is handed. It does not log -- the event
	* loop logs after the join, because nothing here proves the logger is
	* thread-safe -- and it does not write m_SubprobSolution, m_LastPrice*, the
	* courier's mailbox or m_CurrentReducedCosts, which is what makes it safe
	* beside the round's own answer rather than instead of it.
	*/
	void childFarmSolveOne(OsiSymSolverInterface& model,
	                          const pfVar_ns::DecompVarList& prices,
	                          const std::string& engineName,
	                          double timeLimitSeconds,
	                          pfVar_ns::subprobSolutionVars& answerOut,
	                          double& msOut,
	                          std::string& statusOut) const;

	bool runSymphony
	(
		pf_Utilize_ReducedCosts* utilizeReducedCosts_ptr,
		const double*& sol_ptr,
		int& num_cols
	);


	int manage(pf_Subprob_Module* subprobToSolve_ptr, pf_Constructs_Courier* constructsCourier_ptr);

	//=====================================================================
	// Internal runtime events
	//=====================================================================

	/**
	* Drives one full reduced-costs cycle on the calling thread: the machine
	* moves st_READY / st_WAITING_REDUCED_COSTS -> st_RUNNING_SOLVER (SYMPHONY
	* runs here) -> st_SENDING_SUBPROB_SOLUTION (the pf_SubprobSolution reply is
	* published here, and its return value is checked) ->
	* st_WAITING_REDUCED_COSTS.
	*
	* Called from the Subprob Service's event loop, never from a DDS callback.
	* Returns 0 on success.
	*/
	int onReducedCostsEvent(
		const pf_ReducedCostsSnapshot& snapshot,
		pf_Constructs_Courier* constructsCourier_ptr);

	/**
	* Installs the PF_SERVICE_STATUS escalation writer (producer P2).
	*
	* A subproblem that fails its local solve would otherwise reach its
	* coordinator only as a reply that never comes, which the RMP can read
	* only as a timeout -- indistinguishable from a dead peer or a lost
	* sample. Naming the failure on the wire is what lets the RMP converged
	* no-solution outcome carry cause=reported_failure instead of guessing.
	*/
	void setStatusWriter(pf_ServiceStatus_Writer* writer_ptr);

	/**
	* The service main's stop flag (g_StopRequested),
	* read by this manager's two st_READY polls so a stop ends them within one
	* slice. Null (the unit targets) is "no stop requested".
	*/
	void setStopFlag(const std::atomic<int>* stopFlag_ptr);

	/** The current machine state. Diagnostics and tests only. */
	pfSolver_ns::solverStates solverState() const;

	/**
	* Applies one control-plane command that arrived over PF_COMMANDS.
	*
	* Called from the service event loop, never from a DDS callback -- the
	* listener only snapshots and enqueues. Returns 0 when the command is
	* accepted.
	*
	* cmd_PAUSE and cmd_RESUME are handled HERE and are deliberately NOT
	* dispatched into the solver machine: the transition fixture is frozen and
	* has no row for either, so dispatching one would be rejected and would emit
	* a state.command_rejected record -- the exact fingerprint the generalized
	* lane asserts is absent. Every other verb goes to dispatchAndApply(), where
	* the existing table and deferral rules own it unchanged.
	*/
	int applyControlCommand(const pfCmd_ns::pfCmd& payload);

	/**
	* The control listener's arrival hook, on the DDS thread:
	* for cmd_ABANDON it leaves the abandoned campaign's token as a tombstone
	* -- a solve already running for that campaign does not reply when it
	* finishes, and a module of that campaign adopted later is retired at
	* adoption. Nothing else happens here; applyControlCommand() writes the
	* record and halts to idle on the service thread.
	*/
	void onControlCommandArrived(const pfCmd_ns::pfCmd& payload);

	/** True while cmd_PAUSE is in force. */
	bool paused() const;

	//=======================================================================//
	// THE RESOURCE-DIRECTED (BENDERS) SUBPROBLEM MODE.
	//
	// Reached only when the PARENT boundary attributes on this module say
	// paradigm=resource_directed. In that mode the SYMPHONY price path is
	// skipped entirely: the model is loaded into OsiClpSolverInterface once at
	// setup, and each allocation pins the linking columns by equal bounds,
	// re-solves from the retained basis, and answers with a cut.
	//
	// WHY THE MODEL IS SOLVER-LOCAL AND LONG-LIVED. Warm starting is not an
	// optimization here, it is the design: Clp's basis is defined over a CONSTANT
	// column set, so the linking variables are pinned by BOUNDS rather than
	// substituted out, and the interface is kept alive across rounds so the
	// basis survives. A fresh solver per round would be correct and would also
	// throw away the one thing that makes a Benders inner loop affordable.
	//=======================================================================//

	/** True when the parent boundary says resource_directed. */
	bool isResourceMode() const;

	/** The RESOURCE_RESPONSE writer, supplied by the subproblem service main. */
	void setResourceResponseWriter(pf_ResourceResponse_Writer* writer_ptr);

	/**
	* One RESOURCE_ALLOCATION, on the service's own thread.
	*
	* The resource-mode counterpart of onReducedCostsEvent(), and it follows
	* that method's shape exactly -- pause gate, then the three dispatches that
	* walk st_READY|st_WAITING_REDUCED_COSTS -> st_RUNNING_SOLVER ->
	* st_SENDING_SUBPROB_SOLUTION -> st_WAITING_REDUCED_COSTS.
	*/
	int onAllocationEvent(
		const pf_AllocationEventSnapshot& snapshot,
		pf_Constructs_Courier* constructsCourier_ptr);

private:

	/**
	* The tombstones (one per abandoned submission token, all
	* cleared when a module of a submission that is not one of them is
	* adopted), the token of the module this leaf serves, and the token whose
	* campaign.abandoned record is written. The hook writes the tombstones on
	* the DDS thread.
	*/
	// The service main's stop flag; null when none is injected.
	const std::atomic<int>* m_StopFlag_ptr = nullptr;

	mutable std::mutex m_AbandonMutex;
	std::set<std::string> m_AbandonTombstones;
	std::string m_CurrentSubmission;
	/** The campaign of the last cmd_RELEASE this service took: a release of the same campaign again is a parent process
	 *  that started again. */
	std::string m_LastReleasedCampaign;
	std::string m_AbandonRecordedToken;

	/** The campaign this leaf serves is abandoned by its parent. */
	bool currentCampaignAbandoned() const;

	/** One campaign.abandoned record per token and reason. */
	void noteCampaignAbandoned(const char* reason, const std::string& token, unsigned long long moduleId);

	bool m_ResourceMode = false;
	std::vector<pf_ResourceBoundaryView> m_ResourceBoundaries;

	pf_ResourceResponse_Writer* m_ResponseWriter_ptr = nullptr;

	/**
	* The recourse model, loaded once and kept.
	*
	* A pointer rather than a value because OsiClpSolverInterface is a heavy
	* type this header would otherwise force on every consumer, and because a
	* resubmission must be able to retire the previous model without the
	* manager itself being reconstructed.
	*/
	OsiClpSolverInterface* m_ResourceSolver_ptr = nullptr;

	std::map<std::string, int> m_ResourceNameToColumn;

	/** B and b for this child, in the >= convention, built once at setup. */
	pf_LinkingSystem m_ResourceSystem;
	std::vector<char> m_ResourceRowSense;

	/** The child's own spellings of the coupling, index-aligned with the master's. */
	std::vector<std::string> m_ResourceChildNames;
	std::vector<std::string> m_ResourceMasterNames;

	/** False until the first initialSolve(); resolve() is used thereafter. */
	bool m_ResourceSolved = false;

	//------------------------------------------------------------------
	// CERTIFICATION AND PROVENANCE STATE.
	//------------------------------------------------------------------

	/**
	 * Non-empty ONLY for the duration of a certification re-solve, and it is
	 * what makes the re-solve a re-solve rather than a second implementation.
	 * runSymphony() resolves the binding's engine unless this is set, so the
	 * certifying engine runs THE SAME CODE PATH over THE SAME re-stamped
	 * objective on THE SAME container. A separate certification routine would
	 * have been a second pricing implementation to keep in step with the first.
	 */
	std::string m_PriceEngineOverride;

	/** What the last pricing solve is, and whether this build calls it a proof. */
	std::string m_LastPriceEngine;
	std::string m_LastPriceTermination;
	bool m_LastPriceProven = false;

	/**
	 * The round's other flags, each described at the head of
	 * pf_SubprobService_Solver_Manager.cpp: whether the test hook manufactured
	 * this round's empty vector (the publish path consumes it); whether the
	 * answering engine's caps() report proof statuses; whether the engine
	 * stopped at the leaf's declared time limit holding a feasible point, with
	 * the record fields that limit adds (empty when none is declared); and
	 * whether that round's answer claims no improving column at the master's
	 * alpha. One process serves one subproblem service, so they live as long
	 * as the service's manager.
	 */
	bool m_HookManufacturedEmpty = false;
	bool m_LastPriceEngineProves = false;
	bool m_LastPriceStoppedAtLimit = false;
	std::string m_LastPriceLimitFields;
	bool m_LastPriceLimitClaimsNoImproving = false;

	/**
	 * THE UNPROVEN IMPROVING COLUMN (a test hook), both false and never written with
	 * PF_TEST_FAULT_UNPROVEN unset (pf_RoundExactness.h). m_InjectDone is
	 * latched once the injection has fired, so a run injects AT MOST ONE
	 * ROUND however many rounds the named child goes on to answer;
	 * m_InjectedThisRound is this round's own flag and is what forces
	 * m_LastPriceProven down after the recording block has computed it, so
	 * the reply carries `unproven` by exactly the route
	 * PF_PRICING_FORCE_UNPROVEN uses.
	 */
	bool m_InjectDone = false;
	bool m_InjectedThisRound = false;

	/**
	 * THE INFEASIBLE POINT (a test hook), false and never written with
	 * PF_TEST_FAULT_INFEASIBLE_POINT unset (pf_DensePointCheck.h). Latched the same
	 * way and for the same reason the unproven column's is: a run injects AT MOST ONE
	 * infeasible point however many rounds the named child answers, so the
	 * question "did anything notice?" is asked of one identifiable reply and
	 * not of a stream of them.
	 */
	bool m_InfeasibleDone = false;

	/**
	 * What a failed solve's wire detail says about the engine:
	 * the engine that ran THIS solve, how it terminated, and the engine's own
	 * message (the pf_Error message of a refusal, or this site's sentence for
	 * a non-optimal status). Cleared at the start of every solve, unlike
	 * m_LastPriceEngine, which the certification path reads across solves --
	 * so a failure before any engine ran carries no engine at all.
	 */
	std::string m_LastPriceFailureEngine;
	std::string m_LastPriceFailureTermination;
	std::string m_LastPriceFailureDetail;

	/** The same three for runResourceSolve(); the fallback engine, once swapped in, is the one named. */
	std::string m_LastResourceFailureEngine;
	std::string m_LastResourceFailureTermination;
	std::string m_LastResourceFailureDetail;

	/**
	 * The last pricing solve's own objective -- the minimized reduced cost of
	 * the column this round priced, under the coefficients the RMP stamped.
	 *
	 * This is HALF of "no improving column" and the other half is an empty
	 * variable vector. It is the child's own arithmetic about its own solve and
	 * is deliberately NOT a re-implementation of DIP's acceptance test: DIP
	 * decides what enters the master, and pf_DecompApp.cpp's pricing math is not
	 * entered, read or duplicated here.
	 */
	double m_LastPriceObjective = 0.0;
	// what the entries the reply path's zero tolerance left out of the last packed point weighed in its objective
	double m_LastPackDroppedWeight = 0.0;

	/** Set once a certification solve has run in this campaign; lane evidence. */
	bool m_CertificationRan = false;

	/**
	 * True when a certification concluded the run may not continue -- an
	 * uncertified round under onUncertified.action = refuse. The caller takes
	 * the EXISTING solver-failure path with it, so no machine row is added.
	 */
	bool m_CertificationRefused = false;

	/** The allocation currently being answered, and the answer. */
	pf_AllocationEventSnapshot m_CurrentAllocation;
	bool m_HaveCurrentAllocation = false;
	pf_AllocationPayload m_CurrentAllocationPayload;
	pf_CutPayload m_CurrentCut;
	bool m_CurrentSubproblemFeasible = false;
	double m_CurrentQualityMetric = 0.0;

	/** Loads the recourse model into Clp and builds its linking system. */
	bool setupResourceSubproblem();

	/** Pin, solve, extract a cut, restore. The whole answer path. */
	bool runResourceSolve();

	/** Translates an allocation from the master's names into this child's. */
	bool translateAllocationToChildNames(
		const pf_AllocationPayload& incoming,
		pf_AllocationPayload& output) const;

	/** Renames a cut's coefficients back into the master's vocabulary. */
	bool translateCutToMasterNames(pf_CutPayload& payload) const;

	// The four resource action bodies the resource machine rows name.
	void actionBeginSubproblemSolveForAllocation();
	void actionPackageCutForResourceMaster();
	void actionAwaitNextAllocation();
	void actionEmitFailedToPublishCutAndReset();
};


