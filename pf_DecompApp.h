//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
 
#pragma once

#include "pf_Clock.h"
#include "pf_Globals.h"
#include "pf_ReducedCosts.h"
#include "pf_ReplyTable.h"
#include "pf_ConfirmTogether.h"
#include <memory>
#include "pf_Rmp_Module.h"
#include "pf_Utilize_SubprobSolution.h"

#include "pf_RmpService_Solver_Manager.h"
#include "pf_Results_Types.h"
#include "pf_DipCaps.h"           // pf_InnerCapArm
#include "pf_ChildFarm.h"      // the child-side speculative farm and its wire options
#include "pf_DualTrace.h"      // the dual trace, the directed farm's policies and DIP's dual stabilization hook
#include "pf_MidPool.h"      // the mid's column pool (512 per block, 8 offered per round) and the parent-trace and alpha hooks
#include "pf_RoundExactness.h"      // a round is exact only when every reply is proven; the unproven fault and the bound trace
#include "pf_RequestDump.h"        // the request-dump hook's target
#include "pf_WireTrace.h"      // the wire trace's records and file, and the reply wait's slices hook
#include "pf_PoolSelect.h"     // the pool's perturbed selection hook and the farm pool trace
#include "pf_MatchProbes.h"     // the writer's match walk and its probe, recreate and repair hooks
#include "pf_WorkloadCapture.h"        // the captured workload: a master's requests and rounds written to a directory
#include "pf_FarmOnPool.h"     // the farm on top of the pool: alignment, threads, supplier campaigns, the dry-pool condition
#include "pf_WarmMids.h"       // warm mids (pf.oracle.mid_warm) and the warm campaign's counters
#include "pf_HonestMids.h"         // honest mids and the guard over inexact rounds: the re-ask limit, the root's round budget, the bound rider
#include "pf_OraclePlacement.h"         // the oracle's placement, the mid's full point, the per-campaign statistics and the fused LP's cache
#include "pf_OracleConfirm.h"        // the oracle's dual step, confirm level and wait, the re-solve and the re-ask loop's stop, and the warm basis hook
#include "pf_SubtreeModel.h"   // model gathering: the subtree's model text, its chunks and the per-node store
#include "pf_WindowBound.h"            // the window's bound: its choice, the shipped-model condition and its cold LP solve
#include "pf_MipNoPoint.h"            // what the fused MIP does when it finds no point (pf.oracle.mip_no_point)
#include "pf_ConfirmRoute.h"            // the confirm route (pf.oracle.confirm_route) and the integer oracle's mode word
#include "pf_OracleEngine.h"            // the oracle engine's choice and time limits, the GPU lock and the engine's records
#include "pf_OracleMipEngine.h"            // the root's fused MIP on the GPU: the check of the engine's point, its polish, the way back to CBC
#include "pf_EngineContract.h"            // the application contract over an engine's point: its state, proof word, per-constraint tolerance and TolZero rule
#include "pf_RootExact.h"            // the root's exact close, the mid's MIP seconds, the root's budget guard and the ledger trace hook
#include "pf_ExactFallback.h"            // the exact engine's fallback, the prices at u* asked together, node 0's state and the budget-stop hook

#include "pf_MidPricing.h"         // the truncation carrier and its rules

#include <chrono>
#include <deque>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <unordered_set>
#include <vector>

//===========================================================================//
#include <coin/UtilParameters.h>
//===========================================================================//
#include <coin/DecompApp.h>
//===========================================================================//
#include <coin/AlpsDecompModel.h>
//===========================================================================//
#include <coin/DecompAlgoC.h>
#include <coin/DecompAlgoPC.h>
#include <coin/DecompAlgoRC.h>
//===========================================================================//
#include <coin/UtilTimer.h>
#include <algorithm>
#ifdef _OPENMP
#include "omp.h"
#endif
using namespace std;

struct pf_WaitLimit;   // pf_ReplyDeadline.h: a wait's limit and where it comes from

class pf_DecompApp : public DecompApp
{
private:

	bool m_RmpIsInitialized = false;
	int numBlocks_RmpInit = 0;

	/**
	* The solver manager that owns the RMP state machine. solveRelaxed() raises
	* ev_generated_reduced_costs, ev_reduced_costs_published_ok/_failed and
	* ev_subprob_solution_timeout through it; it never writes solver state
	* directly.
	*/
	pf_RmpService_Solver_Manager* m_SolverManager_ptr = nullptr;

	pf_ReducedCosts* m_ReducedCosts_ptr = nullptr;
	pf_Rmp_Module* m_RmpToSolve_ptr = nullptr;

	/**
	* The campaign's correlation id, read ONCE from the module's
	* CID option (pf_Results_FindCorrelationId) and stamped on every price
	* sample this application publishes (pf_ReducedCosts::setCorrelationId).
	* Its submission field is the campaign token the child's guard and this
	* master's reply slots are keyed on. Empty for a module that carries no
	* CID (the legacy path). One DecompApp serves one module, so one read.
	*/
	std::string m_CampaignCorrelationId;
	bool m_CampaignCorrelationIdRead = false;
	const std::string& campaignCorrelationId();
	int m_NumVars = -1;
	unsigned long long m_RmpServiceId = 0ULL;

	/*
	* Indexing scheme for redCostX, organized by block number.
	* redCostX is an argument to solveRelaxed(). This indexing scheme
	* is reused every time solveRelaxed() is called for a new block.
	* The indexing structure is constructed in setTbl(), based on the
	* Zimpl-generated .tbl file for the RMP. Blocks are numbered sequentially,
	* starting at 0 for the RMP, 1 for the first subprob, etc.
	*
	* Example: Assume these .tbl var IDs occur in order: [1 1 2 2 3 3 1 2 3]
	*
	* then m_RedCost_Idx = 1:[1 2 7], 2:[3 4 8], 3:[5 6 9]
	*/
	unordered_map <int, vector<pfDecomp_ns::IdxAndFn>> m_RedCostX_idx;
	std::unordered_map<int, std::vector<char> > m_BlockOwnMask;   // each block's own columns as a mask (ownColumnsOfBlock())
	const std::vector<char>* ownColumnsOfBlock(int whichBlock);

	/*
	* Maps the full name of a decision variable to the column number
	* at the RMP. This is used to find the column for vars returned from
	* subproblems (which are returned with the full name so the var value
	* from the subprob solution can be mapped to the proper column at the RMP).
	*/
	unordered_map <string, int> m_fn_2_col;
	

	int timesThrough = 1;

	/*
	* Per-block mailboxes for batch pricing, owned here and handed to
	* pf_SubprobSolution_Listener (through the solver manager) so an arriving reply can
	* be routed to the block that is waiting for it. Empty except while a
	* batch round is in flight.
	*
	* Held by shared_ptr, because the solver manager
	* publishes this same pointer in its pf_Shared<pf_ReplyTable> slot, and a
	* DDS callback that loaded the slot keeps the table alive after the
	* application is deleted at retire. The table keeps its own mutex; the slot
	* decides only its lifetime (docs/design/shared_object_rule.md).
	*/
	std::shared_ptr<pf_ReplyTable> m_ReplyTable = std::make_shared<pf_ReplyTable>();

	/*
	* The blocks the current batch round attempted to price. DIP still calls
	* solveRelaxed() once per block after the pre-hook returns, and for any
	* block in this set that call must decline instead of publishing a second
	* request; see the comment at the top of solveRelaxed().
	*
	* Written once per round by solveRelaxedAll() on the DIP pricing thread and
	* read from the same thread, but guarded anyway: DIP's subproblem loop
	* carries an unguarded OpenMP pragma and may be threaded in some builds.
	*/
	std::unordered_set<int> m_BatchAttempted;
	mutable std::mutex m_BatchAttemptedMutex;

	/* The blocks that proposed the ORIGIN (a column built from a
	 * reply whose every own value is zero), and the
	 * blocks whose origin incumbent has already been rejected and recorded. */
	std::set<int> m_OriginProposedBlocks;
	std::set<int> m_IncumbentRejectedBlocks;
	mutable std::mutex m_OriginProposedMutex;

	/* Monotonic round counter, for the pricing diagnostics only. */
	unsigned long long m_BatchRound = 0ULL;

	/* THE READINESS BARRIER, per campaign (this object
	 * lives for one campaign). The first batch round waits for every remote
	 * child once; m_ReadinessAwaited says
	 * a wait has covered every block a child serves (a wait over some of them
	 * leaves it unset), and m_NotReadyBlocks holds the blocks whose child missed
	 * the window, with the detail their no-solution record carries. */
	bool m_ReadinessAwaited = false;
	std::map<int, std::string> m_NotReadyBlocks;

	/* The remote children of \p blocks -- not local, not
	 * substituted -- as (block, child service id), waited for through the
	 * solver manager. */
	void awaitRemoteChildren(const std::vector<int>& blocks, const char* path);

	/*
	* THE CAPTURED WORKLOAD. Writes this round's
	* dual vector, the restricted master's LP and duals at three rounds of the
	* window, and -- at the window's close -- the whole column pool as a sparse
	* matrix. A no-op with PF_TEST_CAPTURE_DIR unset (pf_WorkloadCapture.h).
	*/
	void captureWorkloadRound(const double* redCostX);

	/*
	* THE MATCH TRACE AND THE FAIL-FAST GATE.
	* Runs once per campaign, from awaitRemoteChildren(), on the thread that
	* is about to publish. A no-op with every part A switch unset
	* (pf_MatchProbes.h). \p children is awaitRemoteChildren()'s own list.
	*/
	void matchAudit(const std::vector<std::pair<int, unsigned long long>>& children);

	/* See lastRelaxedBlock(). */
	int m_LastRelaxedBlock = -1;

	/*
	* The DIP block numbers this process prices ITSELF. See
	* setLocalBlocks(). Written once per cmd_SETUP, read on the DIP pricing
	* thread; EMPTY on every document that designates no local block.
	*/
	std::set<int> m_LocalBlocks;

	//=====================================================================//
	// THE CONVEXITY DUAL, CAPTURED; AND THE PROOF-DEBT LEDGER.
	//
	// ALPHA IS NOT REACHABLE AT THE BATCH HOOK (measured; speculative_farming.md
	// s9.6). DecompApp::getDualForGenerateVars(const double*) is a virtual the vendor
	// calls with the round's master dual vector in DecompAlgo.cpp, generateVars(),
	// IMMEDIATELY BEFORE the batch pre-hook, and its default returns NULL.
	// Overriding it captures u exactly, with NO VENDOR EDIT and no change to
	// the hook; the override needs the member below.
	//
	// The override ALWAYS RETURNS NULL, so `if (userU) { u = userU; }` at the
	// call site never fires and DIP goes on using its own dual vector. The
	// capture is a pure observation.
	//=====================================================================//

	/*
	* The round's master dual vector, copied under the capture rule below.
	* alpha_b = m_CapturedDuals[nBaseCoreRows + b] -- the index DecompAlgo.cpp's
	* generateVars() itself forms.
	*/
	std::vector<double> m_CapturedDuals;
	bool m_HaveCapturedDuals = false;

	//=====================================================================//
	// pf_ChildFarm.h: master side. Both members are
	// written ONLY on a round that reaches the gate, and
	// buildReducedCostsForBlock() tests the gate before it reads either, so on
	// every inherited run they are default-constructed and never touched.
	//
	// m_FarmOptionsForRequest is the per-block farm settings this round's
	// k = 1 request must carry (K, epsilon, the seed), keyed by the child's
	// service id -- the map pfReadFarmSpecs() already builds from the master
	// module's attributes, handed to the request builder rather than re-read
	// there.
	//
	// m_FarmRequestIsK1 is why it is a FLAG and not a parameter: the
	// request builder has four other callers (the farmed exchange, the certify
	// rider, the re-issue, the local-block path) and NONE of them may make a
	// child farm. The flag is raised around the k = 1 publish of the round's
	// batch loop and nowhere else.
	//=====================================================================//
	std::map<unsigned long long, pf_FarmRequest> m_FarmOptionsForRequest;
	bool m_FarmRequestIsK1 = false;

	//=====================================================================//
	// pf_DualTrace.h: master side. Every member here
	// is written ONLY on a round that reaches a gate that is on, so on every
	// inherited run they are default-constructed and never touched.
	//
	// THE SCOPE IS ONE INNER CAMPAIGN, and that is not a choice: a MID builds
	// a NEW pf_DecompApp per pricing event (pf_RmpService_Solver_Manager.cpp,
	// retireDecompApp("inner_campaign") and the `new pf_DecompApp` beside it),
	// so a mid's trace memory and its directed-farm history both begin empty
	// at each inner campaign and the repeat test below reads "seen at an
	// earlier round OF THIS CAMPAIGN". A root initializes once and its scope
	// is the whole run.
	//=====================================================================//

	/* THE TRACE'S MEMORY (PF_TEST_DUAL_TRACE). The previous round's captured
	 * dual vector, whole, so dpi and dalpha are differences of the vectors
	 * this master actually priced against; and a set of 64-bit fingerprints
	 * of the dual vectors already seen, each folded from the entries rounded
	 * to 1e-9, which is what pi_repeat reports. A fingerprint rather than the
	 * vector because the set is one entry per round and a mid's campaign runs
	 * to four figures of rounds. */
	std::vector<double> m_TracePrevDuals;
	bool m_TraceHavePrev = false;
	std::unordered_set<unsigned long long> m_TraceSeen;
	/* The level-2 dump's file, opened at the first round that needs it and
	 * named in that round's record. Empty on every level-1 run. */
	std::string m_TraceDumpPath;

	/* THE BRANCH TRACE'S MEMORY (PF_TEST_BRANCH_TRACE). The DIP node index
	 * the verification record is last written for, so the record is written on
	 * the FIRST pricing round of each node and not on every round of it. -1 is
	 * "no node recorded yet"; the ROOT (node 0) is never recorded, because at
	 * the root DIP relaxes every branching row to (-inf, +inf)
	 * (AlpsDecompTreeNode.cpp:233) and there is no decision to verify. */
	int m_BranchTraceLastNode = -1;
	/* The VISIT ORDINAL per DIP node index, so a node processed twice is not
	 * read as two nodes. */
	std::map<int, int> m_BranchTraceVisits;
	/* Whether a NONZERO branch contribution has yet been seen at this node, so
	 * the record can carry the FIRST request that exercised the branch as well
	 * as the first request at the node. A zero difference is INCONCLUSIVE --
	 * the multiplier may be zero, or the branch may be on a master-only
	 * variable -- so the record says `not_exercised`, never `branch unseen`. */
	std::map<int, int> m_BranchTraceExercised;

	/* THE DIRECTED FARM'S HISTORY (PF_TEST_DIRECTED_FARM), per block, updated
	 * every round for every block that received a k = 1 exchange -- not only
	 * the farming ones, because a block that farms this round may have been
	 * priced without farming in the rounds that built its centre. */
	struct pf_BlockHistory
	{
		/* Every slice is in the block's OWN MODEL-COLUMN ORDER -- the order of
		 * m_RedCostX_idx[block], which is the order the perturbation's
		 * multipliers are indexed by, so a blend and a perturbation address
		 * the same coefficient by the same subscript. */
		std::vector<double> current;      /* this round's TRUE slice */
		std::vector<double> previous;     /* the previous round's */
		std::vector<double> average;      /* the EMA centre, decay 0.8 */
		std::vector<double> atBestBound;  /* the slice at the best FINITE Lagrangian bound */
		double currentAlpha = 0.0;
		double previousAlpha = 0.0;
		double averageAlpha = 0.0;
		double atBestBoundAlpha = 0.0;
		double bestBound = 0.0;
		bool haveCurrent = false;
		bool havePrevious = false;
		bool haveAverage = false;
		bool haveBestBound = false;
	};
	std::map<int, pf_BlockHistory> m_DirectedHistory;

	/* THE ALPHA OVERRIDE buildReducedCostsForBlock() consults when set: the
	 * BLENDED alpha_b of the directed exchange being published, so the child's
	 * own "no improving column at alpha" test asks about the vector it is
	 * actually sent (pf_DualTrace.h says why the blend is exact). Raised
	 * around one publish and lowered immediately after; never set with the
	 * gate off. */
	bool m_DirectedAlphaSet = false;
	double m_DirectedAlpha = 0.0;

	//=====================================================================//
	// pf_MidPool.h: master side. Every member here
	// is written ONLY on a round that reaches a gate that is on, so on every
	// inherited run they are default-constructed and never touched.
	//=====================================================================//

	/* THE COLUMN POOL (the mid pool rule), NOT OWNED. It lives on the solver
	 * manager because it has to outlive this app: a mid builds a new
	 * pf_DecompApp per pricing event and deletes the previous one. Null on a
	 * root, on every run with the gate off, and on any app the manager did not
	 * hand one to. */
	pf_ColumnPool* m_MidPool_ptr = nullptr;

	/* THE PER-CAMPAIGN OFFER LEDGER, per block: the pooled points already
	 * offered to DIP during THIS campaign. A point DIP has already been handed
	 * is in its restricted master for the rest of the campaign, so offering it
	 * again would be a duplicate column and a wasted verification; and because
	 * the app is per campaign, this member's lifetime IS the campaign's. It is
	 * also what bounds the pool's per-round cost: the candidate set shrinks by
	 * up to pf_PoolOfferPerRound() a round and is never re-walked once
	 * exhausted. */
	std::map<int, std::set<std::string> > m_PoolOffered;

	/* pf_WarmMids.h: this campaign's warm
	 * seed and its counters. Written wherever pf.oracle.mid_warm warms a mid (and
	 * under any pf.oracle.placement, so campaigns with and without the oracle are
	 * compared from the same fields). */
	pf_WarmCampaignStats m_Warm;

	/* pf_OraclePlacement.h: the subtree oracle. The fused LP is
	 * NOT OWNED (it lives on the solver manager and outlives this app); the
	 * stats are this campaign's. Written only where pf.oracle.placement places this master. */
	pf_OracleLP* m_Oracle_ptr = nullptr;
	pf_GatheredModels* m_Gathered_ptr = nullptr;   // the manager's gathered models of this node's subtree
	pf_OracleCampaignStats m_OracleStats;
	bool m_OracleIsMid = false;
	bool m_OracleChildrenAreMids = false;
	std::string m_OracleCampaign = "root";      // the campaign's identity for the record
	unsigned long long m_OracleParentService = 0ULL;
	unsigned long long m_OracleParentIter = 0ULL;
	int m_OracleAttempt = 0;
	std::set<std::string> m_OracleSeededHash;   // DIP's content hash of every column the oracle seeded
	/* pf_OracleConfirm.h: Written only with a version-2 switch set.
	 *   A1  m_DualU      u* = (pi*, alpha*), master-row indexed, armed by dualStepPrepare() at the seed and
	 *                       returned ONCE by getDualForGenerateVars(); m_DualConst the constant of L(u*);
	 *       the clamp       while armed for a node, every bound DIP files for it is capped at L(u*) (pf_DecompAlgoPC.h);
	 *   A2  m_WarmBasis_ptr  the manager's basis ledger (NOT OWNED); m_PointOfHash  DIP's content hash of every
	 *                       column buildVarForBlock() formed -> the pool key of the point it is built from. */
	std::vector<double> m_DualU;
	std::vector<double> m_DualMasterU;
	double m_DualConst = 0.0;
	bool m_DualArmed = false;
	bool m_DualRoundActive = false;
	bool m_DualClampOn = false;
	double m_DualClamp = 0.0;
	long long m_DualClampNode = -1LL;
	/* pf_CandidateLedger.h: the integer blocks given no slice; the margin on their alpha in u*; the round after. */
	std::vector<int> m_DualIntegerBlocks;
	std::map<int, double> m_DualPlanMargin;
	bool m_DualForceNextRound = false;
	bool m_DualAfterPending = false;
	/* pf_ConfirmRoute.h: A2: the round just priced at an override vector (its source, L(u), the
	 * gap), read by the algorithm subclass at the round's end; A4: the node's best VALID bound and its node. */
	bool m_OverridePending = false;
	bool m_LastRoundOverride = false;
	std::string m_OverrideSource;
	double m_OverrideGap = 0.0;
	double m_OverrideGapRel = 0.0;
	long long m_OverrideNode = -1LL;
	unsigned long m_OverrideRounds = 0UL, m_OverrideContinued = 0UL, m_OverrideEnded = 0UL;
	/* pf_RootExact.h: A1: the best VALID bound in hand that may refute a candidate (formed from the
	 * children's own exact prices), where it came from, and what it refuted: candidates at the door (each distinct point
	 * once) and incumbents the node in process already held. */
	bool m_WindowProbing = false;   // dualStepPrepare() keeps rc* for the window's probe
	bool m_RefuteHave = false;
	double m_RefuteBound = 0.0;
	std::string m_RefuteSource;
	unsigned long m_RefutedCandidates = 0UL, m_RefutedIncumbents = 0UL;
	std::string m_RefuteFirst;
	long long m_NodeValidNode = -1LL;
	double m_NodeValidBest = -std::numeric_limits<double>::infinity();
	unsigned long m_TerminalClaimsNodeSettled = 0UL;
	// pf_WindowBound.h: every terminal claim counted inexact, with the node and round it is counted at, until its
	// node closes; and how many the node's close retracted.
	struct pfCountedClaim { long long node = -1LL; unsigned long long round = 0ULL; int block = -1; unsigned long long child = 0ULL; double gapThen = 0.0; };
	std::vector<pfCountedClaim> m_ClaimsCounted;
	unsigned long m_TerminalClaimsRetracted = 0UL;
	void terminalClaimsAtNodeClose(long long node, bool phase2, double masterObj, double nodeBound, const char* how);
	long m_DualColsAtRound = 0L;
	pf_WarmBasis* m_WarmBasis_ptr = nullptr;
	std::map<std::string, pf_PooledPoint> m_PointOfHash;   // DIP's content hash -> the point (key and reply) the column is built from
	void dualStepPrepare(OsiSolverInterface* si, const DecompConstraintSet* core, int nCols, const double* x,
	                        const double* yOverride = nullptr);   // the engine's duals in place of the OSI's
	/* A4: is block b's child a mid (the manager knows); one CONFIRM round trip for one slice.
	 * A5: per block, the last request/reply fingerprints; a stop found at a round's end is thrown at its close. */
	/* pf_OracleMip.h: A1: rc* = c - A''^T pi*, kept from the dual step's preparation, is the vector
	 * of the requests at u*; one request's round trip; A2 below. */
	std::vector<double> m_DualRc;
	// pf_OracleEngine.h: the engine of the last fused solve at this app and what it returned; its row activities (the slice
	// check reads them in place of the OSI's when an engine other than CLP solved); whether A2's rules apply (an inexact engine).
	pf_EngineSolve m_EngineLast;
	std::vector<double> m_EngineAct;
	bool m_EngineInexact = false;
	bool m_EngineDeclinesKept = false;
	bool m_SeedKeepTiny = false;      // an engine's interior point is seeded with its small entries kept (buildVarForBlock)
	// pf_EngineContract.h, PF_TEST_ENGINE_TRACE=1: the dry-run trace of an inexact engine's point; records only.
	void engineTrace(OsiSolverInterface* si, DecompConstraintSet* core, int nCols, const double* x);
	bool m_IntegerRoundZeroArmed = false;
	/* A2: a fused point exists: its part over this node's columns is the incumbent offered at round 0; certifiable when the
	 * MIP proved optimality and every child confirmed; otherwise the hold at u* carries the campaign on from the seeds. */
	std::vector<double> m_MipPoint;
	bool m_MipCertifiable = false;
	bool m_MipProbe = false;
	bool oraclePriceAtUstar(int whichBlock, pfVar_ns::subprobSolutionVars& planOut, std::string& tokenOut,
	                           unsigned long long& childOut, double& msOut);
	/** A LOCAL block's exact price at the oracle's duals: this master's own solve of it (no service is asked); the
	 *  outputs are oraclePriceAtUstar()'s, the token `proven`. */
	bool priceLocalBlockAtOracleDuals(int whichBlock, pfVar_ns::subprobSolutionVars& planOut, std::string& tokenOut,
	                                  unsigned long long& childOut, double& msOut);
	/** pf_ExactFallback.h, the exact engine's fallback: `engine_fallback=<engine> why=... cost_ms=...` when this
	 *  campaign's fused LP is solved again by the exact engine; empty otherwise. Read by the seed line and the envelope. */
	std::string m_EngineFallbackNote;
	/** pf_OracleMipEngine.h, the root's fused MIP on the GPU: `mip_engine_fallback=cbc why=... cost_ms=...` where CBC
	 *  answers the model in the GPU engine's place (its point refused, its solve failed, or no point); empty otherwise.
	 *  Read by the envelope. */
	std::string m_MipEngineFallbackNote;
	/** The records of one GPU solve of the root's fused MIP, and the fallback note where CBC answered. */
	void noteMipEngine(const pf_OracleMipEngineRecord& engineRecord);
	/** pf_ExactFallback.h, the prices at u* asked together: one child's reply to its exact price request at u*, as
	 *  oraclePriceAtUstar() returns it; ms is the child's own time, its publish to its reply. */
	struct pf_UstarReply
	{
		int block = -1;
		bool got = false;
		pfVar_ns::subprobSolutionVars plan;
		std::string token;
		unsigned long long child = 0ULL;
		double ms = 0.0;
	};
	/** the exact price requests at u* for every block of `blocks`, published together (the round's pattern) and
	 *  collected as they arrive; one entry per block, in block order. */
	void oraclePricesAtUstarTogether(const std::vector<int>& blocks, std::vector<pf_UstarReply>& out, const char* where,
	                                    const std::function<void()>* between = nullptr);
	/** pf_Contract.h, THE PROBE BEFORE THE SEED: the mid children's exact prices at u* that THIS seed's probe asked, by
	 *  block. Where the node goes on to the plans at u* they are those blocks' plans: a child is asked once. */
	std::map<int, pf_UstarReply> m_ProbeFirstReplies;
	bool oracleChildIsMid(int whichBlock) const;
	/** The lost-child test of a wait for one child's reply: the master's peer-liveness set, asked at each slice. */
	std::function<bool()> peerLostTestFor(unsigned long long childServiceId) const;
	/** A wait for one child's reply in an exchange ended without it: where the child is lost, its block is recorded
	 *  degraded `peer_lost` and the loss is logged with the exchange. */
	void exchangeNoteLost(int whichBlock, unsigned long long childServiceId, const char* exchange);
	// the block each row of a fused LP belongs to (-1 this node's own rows, -2 none known), and a block's child
	void fusedLpRowBlocks(int nCoreRows, int totalRows, std::vector<int>& rowBlock) const;
	unsigned long long childServiceOfBlock(int whichBlock) const;
	bool oracleConfirmSlice(int whichBlock, const pfVar_ns::subprobSolutionVars& slice,
	                           std::string& tokenOut, unsigned long long& childOut, double& msOut,
	                           int depth = 1, long waitMs = -1L,   // the depth below the placed parent, the wait (ms; -1 = the campaign's budget)
	                           double candidateTolScale = 0.0,    // > 0 marks the candidate form
	                           bool densePart = false,             // the part names every column the sender holds, zeros explicit
	                           bool exactPlan = false,             // the plan's check is exact (pf.oracle.confirm_exact=1)
	                           bool everyEntry = false);           // a relayed part: every non-zero entry travels as it is given
	/** oracleConfirmSlice()'s request alone: built, armed, recorded and published, nothing awaited; `sentAt` is when it
	 *  went. False where none went (no child for the block, an exchange that skips it, a campaign whose abort is up, a
	 *  write that failed); `childOut` names the block's child either way. */
	bool oracleConfirmSend(int whichBlock, const pfVar_ns::subprobSolutionVars& slice, unsigned long long& childOut,
	                       pf_RawClock::time_point& sentAt, int depth, double candidateTolScale, bool densePart,
	                       bool exactPlan, bool everyEntry);
	/** The limit of a wait for a confirmation from `childServiceId`: 60 s, or the child's own reply limit where shorter. */
	pf_WaitLimit confirmWaitLimit(unsigned long long childServiceId) const;
	/** pf_ConfirmTogether.h, THE LEAVES ASKED TOGETHER: the reply to the request `together[which]`, read once it is in
	 *  or its own wait has run out; the replies of the others are seen in, and the requests whose own waits run out are
	 *  retired, as they come meanwhile. As oracleConfirmSlice()'s wait and reading: the token, the child, the request's
	 *  wall to its reply. */
	bool oracleConfirmTogetherRead(std::vector<pf_ConfirmSent>& together, std::size_t which,
	                               std::string& tokenOut, unsigned long long& childOut, double& msOut);
	/* pf_CandidateLedger.h.
	 * A1: the verdict per candidate point, memoised by the point's bits for this
	 *     campaign (a mid's app is one campaign), and the counts.
	 * A2: the outgoing re-ask's flag; the round's "bound taken" (counts as exact for
	 *     the stop); per block the requests whose exact-closure re-ask came back inexact.
	 * A3: the held rounds at the node in hand and which levers were filed.
	 * A4: the best valid bound (phase II) and its round. */
	std::unordered_map<unsigned long long, pf_CandidateInfo> m_CandidateMemo;
	pf_CandidateInfo m_CandidateNotBetter;
	std::map<const CoinPackedMatrix*, CoinPackedMatrix> m_RowOrdered;
	unsigned long m_CandidatesAccepted = 0UL;
	unsigned long m_CandidatesRefused = 0UL;
	unsigned long m_CandidatesNotBetter = 0UL;
	unsigned long m_CandidateConfirms = 0UL;
	const CoinPackedMatrix* rowOrdered(const CoinPackedMatrix* m);
	bool strictPoint(const double* x, int n, double& residual, double& tolerance, std::string& where);
	bool m_ExactClosureOutgoing = false;
	bool m_ExactClosure = false;
	bool m_ReaskBoundTaken = false;
	std::map<int, std::set<unsigned long long> > m_ReaskExhausted;
	unsigned long m_ReaskExactSent = 0UL;
	unsigned long m_ReaskExactProven = 0UL;
	unsigned long m_ReaskBoundsTaken = 0UL;
	unsigned long m_ReaskThirdSuppressed = 0UL;
	long long m_HeldNode = -1LL;
	long m_HeldAtNode = 0L;
	bool m_HeldPriceFiled = false;
	bool m_HeldTimeFiled = false;
	bool m_HeldStopPending = false;
	std::string m_HeldStopMessage;
	bool m_WindowBestValid = false;
	double m_WindowBest = 0.0;
	long long m_WindowBestRound = -1LL;
	long long m_WindowCutRound = -1LL;
	void windowBoundNote();

	// THE STAND-IN (pf_Contract.h): the blocks the solver library priced on this master's own copy in place of a
	// substituted child, the round the first of them is priced at, the bound that stands for the campaign, and the
	// word its solution block printed.
	std::set<int> m_StandInBlocks;
	std::set<int> m_CandidateRegathered;   // blocks whose child's model is gathered again at a point's confirmation, this campaign
	long long m_StandInFirstRound = -1LL;
	bool m_StandInBoundHave = false;
	double m_StandInBound = 0.0;
	std::string m_StandInBoundSource = "none";
	std::string m_EndWord;
	// pf_WindowBound.h: the models gathered for the window's bound where no oracle is placed; the envelope's note.
	bool m_WindowGatherTried = false;
	// pf_TestFault.h: this app's own model carries stale@'s moved bound; corrupt_seed@ has altered one seed.
	bool m_FaultStaleApplied = false;
	bool m_FaultSeedCorrupted = false;
	// pf_MipNoPoint.h, pf.contract.model_probe=on: the mid children compared in this campaign (once each), those whose
	// shipped model did not price as they price, and the counts for the campaign's line and the envelope; the MIP's
	// bound is withheld at round zero after a mismatch (or A3's gap refusal is local to round zero).
	std::set<int> m_ProbeDone;
	/* pf_ExactFallback.h, the probe's comparisons run together: the shipped-side minima solved together at a probe site, each
	 * read once by the comparison that follows it (and by nothing after the site: the map is cleared at every site, since
	 * a minimum belongs to the price vector it is solved at); the steps' walls and their count for the campaign's line. */
	struct pf_ProbeShipped
	{
		bool have = false;
		double value = 0.0;
		std::string kind = "none";
		double ms = 0.0;
		std::string why = "-";
	};
	std::map<int, pf_ProbeShipped> m_ProbeShippedReady;
	double m_ProbeStepWallMs = 0.0;
	unsigned long m_ProbeSteps = 0UL;
	void probeShippedTogether(const std::vector<int>& blocks, const char* where, bool respectDone);
	bool probeShippedTake(int whichBlock, bool& have, double& value, std::string& kind, double& ms, std::string& why);
	std::set<int> m_ProbeMismatchBlocks;
	unsigned long m_ProbeCompared = 0UL, m_ProbeMismatches = 0UL, m_ProbeUnformed = 0UL;
	double m_ProbeMaxRelGap = 0.0, m_ProbeShippedMs = 0.0, m_ProbePriceMs = 0.0;
	std::string m_ProbeFirst;
	bool m_MipBoundWithheld = false;
	bool m_SeedModelMoved = false;       // a child declined this campaign's candidate `stale`: its model is not the seed's
	bool m_PriceBelowUnderContract = false;   // a mid below answered a price of this campaign `proven_under_contract`
	unsigned long m_BoundsWithheldForMovedModel = 0UL;   // times this campaign withheld its bounds for a child's moved model
	void withholdBoundsOfMovedModel(int whichBlock, unsigned long long child);
	bool childProofWord(int whichBlock, std::string& wordOut);   // a child's proof word as this master reads it
	bool m_ClosedAtSeedsUnderContract = false;   // the campaign closed at round zero on a seed admitted under the application contract
	// pf_Contract.h, pf_ContractRoundZeroLinear: the engine's admitted point, its part over this node's columns, kept
	// where the seed opened a linear root's round-zero step on its incumbent; empty elsewhere.
	std::vector<double> m_RoundZeroAdmitted;
	bool copyRowsAllImplied() const;   // every copy row of every mid child armed by the test of implication
	std::string m_RoundZeroWay;            // the way that step closed this campaign; empty where it did not
	std::string m_RoundZeroFiledWay;       // the point that step filed with DIP, and its value
	double m_RoundZeroFiledValue = 0.0;
	// The counts that step's gate reads, as this solve's seed adds them: the campaign's running counts at the reset of
	// the solve's outcome, and whether the seed had re-gathered by then (a re-gather starts the counts from nothing).
	struct pfRoundZeroCounts
	{
		unsigned long validated = 0UL, refused = 0UL, sent = 0UL, confirmed = 0UL, plansAsked = 0UL;
	};
	static pfRoundZeroCounts roundZeroCountsOf(const pf_OracleCampaignStats& st);
	pfRoundZeroCounts m_RoundZeroCountsAtStart;
	bool m_RoundZeroRetriedAtStart = false;
	void roundZeroKeep(unsigned long blocks, const double* x, int nCols);   // the gate, at a seed admitted at a linear node
	double roundZeroAbsTol(double masterObj) const;   // the absolute tolerance of the close at the seeds
	double m_AcceptedPointResidual = 0.0;        // the last accepted candidate's worst residual, and the tolerance it is held to
	double m_AcceptedPointTolerance = 0.0;
	unsigned long m_CandidateBasis = 0UL;   // copy-row armings and model regathers so far: what a remembered verdict stands on
	std::atomic<long long> m_StandInBelowFirstRound{-1LL};   // this master's round when a master below first reported a stand-in
	// pf_MipNoPoint.h, PF_COPY_ROW_RULE (a rule): the document's copy of each MID child's block, row by row over this
	// node's columns, and which rows are armed; how many points the rule refused in this campaign, and the first.
	struct pfCopyRow
	{
		std::string name;
		double lb = 0.0, ub = 0.0;
		std::vector<std::pair<int, double> > terms;
	};
	struct pfCopyRowBlock
	{
		bool ready = false;
		unsigned long long child = 0ULL;
		std::string by = "none";
		std::vector<pfCopyRow> rows;
		std::vector<char> armed;
		unsigned long armedCount = 0UL;
	};
	std::map<int, pfCopyRowBlock> m_CopyRowBlocks;
	static bool copyRowsImplied(const pfCopyRowBlock& block);   // one mid child's copy: every row armed by implication
	unsigned long m_CopyRowRefused = 0UL;
	std::string m_CopyRowFirst;
	// pf_WindowBound.h, PF_MODEL_REVISION: the seed has re-gathered and re-run once; what it met.
	bool m_RevisionRetried = false;
	unsigned long m_RevisionStaleDeclines = 0UL, m_RevisionRegathered = 0UL;
	std::string m_WindowBoundNoteText;
	void windowGatherForBound();
	std::map<int, pf_ReaskLoopState> m_ReaskLoop;
	bool m_ReaskLoopStopPending = false;
	std::string m_ReaskLoopMessage;
	bool oraclePlacedHere() const;
	bool oracleRestrictedHere() const;
	int oracleSeed(DecompVarList& initVars);
	/* the per-campaign counters run under PF_WARM_MIDS (with a pool) or
	 * under any PF_ORACLE_STEP value; unset both, exactly today's path. */
	bool campaignStatsOn() const
	{
		return (pf_WarmMidsEnabled() && m_MidPool_ptr != nullptr) || pf_OracleEnabled();
	}

	/* pf_HonestMids.h: Written only with a part C
	 * switch on.
	 *   m_Guard       the per-round state the ALPS subclass reads (C2, C3);
	 *   m_Honest      what this campaign's own records concluded (C1),
	 *                    filed by DecompAuto() once ALPS returns;
	 *   m_LastBuilt   per block, the last reply a column is built from in
	 *                    THIS campaign: the keep-alive source that keeps an
	 *                    answered block out of DIP's built-in IP fallback when
	 *                    its reply carries no column (an honest mid with no
	 *                    incumbent, or a budget-ended round);
	 *   m_BudgetScale 2^(consecutive identical requests), set by the
	 *                    manager: a re-asked mid doubles its budget (C2/C3). */
	pf_GuardState m_Guard;
	pf_HonestResult m_Honest;
	std::map<int, pfVar_ns::subprobSolutionVars> m_LastBuilt;
	// pf_MipNoPoint.h, PF_MID_REFUSED_TRUNCATES (a rule): per block, the slice the oracle seeded in this campaign (the
	// master holds its column): the keep-alive source of last resort; which source the last keep-alive came from.
	std::set<int> m_SeededSliceKeepsEveryEntry;   // blocks whose seeded slice is built with every non-zero entry kept
	void dropWarmPointsOfBlock(int whichBlock);
	void pf_forgetChildModel(int pf_block);
	void forgetOriginProposals();
	std::map<int, pfVar_ns::subprobSolutionVars> m_SeededSlice;
	const char* m_KeepAliveSource = "none";
	double m_BudgetScale = 1.0;
	bool m_CampaignStartSet = false;
	pf_RawClock::time_point m_CampaignStart;
	long long m_CampaignStartHeldMs = 0;          // the manager's held time when this campaign began (pf_CampaignHold)
	/* pf_ContractSettings.h: THIS campaign's derived budgets, set by
	 * the manager at the campaign's start (pf.oracle.mid_budget /
	 * pf.oracle.mid_budget); read in place of the honest mids' constant ones. */
	long m_BudgetCallsAuto = 0L;
	double m_BudgetSecondsAuto = 0.0;
	/* PF_ERROR_BOUND, pf_ContractSettings.h: a ROOT's running
	 * valid bound and best point-checked incumbent, refreshed at the end of
	 * every pricing round through the source DecompAuto() installs (the ALPS
	 * subclass, alive only while its search runs: DecompAuto clears it). */
	pf_ErrorBoundState m_ErrorBound;
	std::function<void(pf_ErrorBoundState&)> m_ErrorBoundSource;
	unsigned long m_ErrorBoundRefreshes = 0UL;
	unsigned long m_Reasks = 0UL;          // re-asks sent (C2)
	unsigned long m_ReaskProven = 0UL;     // ... that came back `proven`
	unsigned long m_KeepAlive = 0UL;       // keep-alive columns handed to DIP
	unsigned long m_NoKeepAlive = 0UL;     // empty truncated replies with no keep-alive
	unsigned long m_ValidFeeds = 0UL;      // valid bounds fed through setObjBound()
	unsigned long m_InexactRounds = 0UL;   // rounds still inexact after every re-ask
	unsigned long m_CarriedBoundsKept = 0UL;   // proven replies whose carried bound lay below the point within the allowance
	double m_CarriedBoundLargestGap = 0.0;           // ... the largest point minus bound among them
	unsigned long m_BudgetRounds = 0UL;    // rounds answered from held columns after a budget
	unsigned long m_InexactTerminalClaims = 0UL;   // C2: terminal claims left inexact (not settled by a bound)

	/* pf_ContractSettings.h: written under the rule whose record is
	 * PF_REMOTE_NO_FALLBACK (DIP's fallback never prices a remote block).
	 *   m_OwnedHash   per block, DIP's content hash of every column
	 *                    buildVarForBlock() formed from a child's point (A2);
	 *   the counters     A1's lost block-rounds and A2's checks. */
	std::map<int, std::set<std::string> > m_OwnedHash;
	unsigned long m_LostBlockRounds = 0UL;     // A1: a remote block answered by a keep-alive because its child is lost
	unsigned long m_LostNoKeepAlive = 0UL;     // A1: a lost remote block with no keep-alive source (the campaign ended, named)
	unsigned long m_FallbackEligible = 0UL;    // A1: a block left in the shape DIP's fallback takes (must stay 0)
	unsigned long m_ColumnScans = 0UL;         // A2: invariant scans
	unsigned long m_ColumnViolations = 0UL;    // A2: remote columns no child produced, summed over scans (must stay 0)
	unsigned long m_IncumbentChecks = 0UL;     // A2: incumbents checked before ALPS accepted them
	unsigned long m_IncumbentViolations = 0UL; // A2: ... with a non-child column in the master (must stay 0)
	unsigned long m_LostRoundsLogged = 0UL;    // A1: records written (the first 200 of a campaign)
	double m_LongestRootRoundS = 0.0;          // B2: the longest root round so far, seconds
	double m_RootBudgetLeftAtStartS = -1.0;       // what the root's budget had left when its first checked round began; < 0: not yet taken
	std::string m_IncumbentCheck;              // B1/B2: the point check's verdict on the exit's incumbent
	unsigned long m_NoiseBandColumns = 0UL;    // C2: columns offered in [-1e-4, -eps) after alpha
	unsigned long m_NoiseBandRounds = 0UL;     // C2: rounds whose only admissible columns were in that band

	/* the diagnosis of a DIP exception from a node. */
	std::string diagnoseThrow(const char* what);
	unsigned long m_WarmTopKDropped = 0UL;     // D1: pooled points not seeded this campaign

	/* the round's resolvability, into the guard state. */
	void roundResolvability(const std::vector<int>& blocks,
	                           const std::map<int, DecompVarList>& varsPerBlock,
	                           DecompSolverStatus status);

	/* the pricing round itself (the base round's
	 * whole body); solveRelaxedAll() calls it and, by
	 * the rule whose record is PF_REMOTE_NO_FALLBACK, closes every path to DIP's fallback. */
	DecompSolverStatus solveRelaxedAllRound
	(
		const double* redCostX,
		const double* origCost,
		const std::vector<int>& blocks,
		std::map<int, DecompVarList>& varsPerBlock,
		std::set<int>& blocksAnswered
	);

	//=====================================================================//
	// pf_FarmOnPool.h: master side. Every member here
	// is written ONLY on a round that reaches a gate that is on, so on every
	// inherited run -- and on every child-farm and pool run -- they are
	// default-constructed and never touched, and effectiveFarmColumns()
	// returns the document's own K by one comparison.
	//=====================================================================//

	/* PF_TEST_FARM_WHEN_POOL_DRY: per child service, whether the PREVIOUS round
	 * offered that block NOTHING ADMISSIBLE out of the pool. Written at the
	 * pool's own offer site, which is the only place that knows; read when the
	 * next round decides the block's effective K, because K rides on the k = 1
	 * request and that request is built before this round's offer runs. Absent
	 * means "not known to be dry", which is the first round of every campaign
	 * and is deliberately NOT a farming round. */
	std::map<unsigned long long, bool> m_FarmPoolDryLast;

	/* THE ROUND'S EFFECTIVE K, per child service: what the master actually
	 * asked that block for this round (1 = no farm at all, and then no farm
	 * option rides on the request and the drain is not entered for it).
	 * Rebuilt per round, and only when pf_FarmEffectiveKGated(). */
	std::map<unsigned long long, unsigned long> m_FarmEffectiveK;

	/* PF_TEST_FARM_SUPPLIER: this app's 1-based inner-campaign ordinal within
	 * the submission, handed over by the mid's solver manager at construction
	 * because the counter has to outlive the per-event app. 0 at a root and on
	 * every run with the gate off. */
	unsigned long long m_FarmCampaignOrdinal = 0ULL;

	/**
	* THE BLOCK'S EFFECTIVE K THIS ROUND -- the one place either master-side farm
	* gate can change what the farm costs.
	*
	* With both gates unset this is the document's own K by ONE COMPARISON and
	* no lookup, which is what makes every run without a farm gate byte-identical
	* here. With a gate on it is what the round's start decided (pf_DecompApp.cpp) before
	* the round's k = 1 requests were built -- the same number the request
	* carried, so the drain can never read more replies than the child is asked
	* for.
	*/
	unsigned long effectiveFarmColumns(const unsigned long long subprobServiceId,
	                                      const unsigned long documentColumns) const
	{
		if (!pf_FarmEffectiveKGated()) return documentColumns;
		const std::map<unsigned long long, unsigned long>::const_iterator found =
			m_FarmEffectiveK.find(subprobServiceId);
		if (found == m_FarmEffectiveK.end()) return documentColumns;
		return (found->second < documentColumns) ? found->second : documentColumns;
	}

	/* The round's dense reduced-cost length, computed once per app by
	 * denseVectorSize() over m_RedCostX_idx and m_fn_2_col -- the farm's own
	 * computation, which stays inline in the farm block because the frozen
	 * path's body may not move. */
	std::size_t m_DenseSize = 0U;
	bool m_DenseSizeKnown = false;

	/*
	* THE SETTLEMENT LEDGER, run-scoped. Every counter is a count of EMPTINESS
	* CLAIMS adjudicated master-side against alpha, never of replies.
	*
	*   claims == certified_clean + audit_settled + skipped  (D7 identity 1,
	*      where certified_clean := certified_inline - audit_settled)
	*   skipped >= certified_at_terminal                     (D7 identity 2)
	*   audit_settled <= certified_inline + certified_at_terminal, and
	*      audit_settled == 0 whenever audit_failures == 0 or !escalated
	*                                                        (D7 identity 3)
	*
	* m_AuditSettled is the part of the certified totals counted after an `audit_fail`, split
	* out so the clean part can be reported as clean: without it a claim that
	* settled AFTER an `audit_fail` would be added to a certified total with
	* nothing distinguishing it from a claim certified on a run where no engine
	* is ever caught lying. Identity 1 counts the same claims either way; the
	* split is in what the ledger PRINTS.
	*/
	unsigned long m_CertClaims = 0UL;
	/* The closing-claim census -- the unproven closing
	 * claims of policy-free blocks this campaign's candidate terminals held. */
	unsigned long m_UnprovenClosingClaims = 0UL;
	/* The best_effort closing claims those candidate
	 * terminals held, and each one's service and latest round (the record
	 * the settled-unproven terminal names). */
	unsigned long m_BestEffortClosingClaims = 0UL;
	std::map<unsigned long long, unsigned long long> m_BestEffortClaimRounds;
	unsigned long m_TruncatedRepliesFiled = 0UL;   // truncatedRepliesFiled()
	/* k = 1 replies this master filed INEXACT
	 * because their proof token is not `proven`, by
	 * the exact-round rule, always in force. */
	unsigned long m_UnprovenRepliesFiled = 0UL;
	unsigned long m_CertifiedInline = 0UL;
	unsigned long m_CertSkipped = 0UL;
	unsigned long m_CertifiedAtTerminal = 0UL;
	unsigned long m_AuditFailures = 0UL;

	/*
	* THE `audit_settled` TERM. Claims recorded as CERTIFIED -- at
	* either certification site, inline or at the terminal interception -- at a
	* moment when m_Escalated is ALREADY true. It is a SUBSET of
	* certified_inline + certified_at_terminal, not a fourth disjoint bucket,
	* which is why no other counter moves when it is populated.
	*/
	unsigned long m_AuditSettled = 0UL;

	/*
	* ESCALATION is a property of the RUN, not of the round, and it DOES NOT
	* DE-ESCALATE: on the first `audit_fail` every subsequent unproven empty
	* claim gets an immediate rider and no draw is taken for the run's
	* remainder (speculative_farming.md s5.4).
	*/
	bool m_Escalated = false;

	/*
	* The claims that were skipped and never settled -- the residual interior
	* debt, kept as (subprob service id, round) so the terminal stamp can NAME
	* them rather than only count them. A claim moves out of this list when a
	* rider settles it at the interception.
	*/
	std::vector<std::pair<unsigned long long, unsigned long long> > m_OpenDebt;

	/*
	* Set once a settlement stamp has been emitted, so the true terminal round
	* reports exactly once however many times DIP re-enters the hook.
	*/
	bool m_SettlementEmitted = false;

	/*
	* Builds one block's REDUCED_COSTS message and the expectation its reply
	* must satisfy. Does not publish and does not arm anything.
	*/
	DecompSolverStatus buildReducedCostsForBlock(
		const int whichBlock,
		const double* redCostX,
		unsigned long long& subprobIdOut,
		unsigned long long& subprobServiceIdOut,
		pf_ExpectedReply& expectedOut);

	/*
	* Turns one block's returned costs into the DecompVar DIP accepts. Shared
	* by both paths, so the acceptance math cannot drift between them.
	*/
	DecompSolverStatus buildVarForBlock(
		const int whichBlock,
		const double* redCostX,
		const unsigned long long subprobServiceId,
		const pfVar_ns::subprobSolutionVars& costs,
		list<DecompVar*>& vars,
		// the reply's own proof token, which the
		// caller has already read off the slot. Defaulted empty, so with
		// PF_TEST_EMPTY_REPLY_ORIGIN unset -- and for every other caller -- nothing
		// changes: an absent token is not `proven`, which is the reading
		// pf_ClaimStamp.h states.
		const std::string& proofToken = std::string());

	/* The per-process subproblem reply deadline, resolved once. */
public:
	// PUBLIC, because the resource master collects its round under the SAME
	// deadline the price master collects a reply under, and the only way to
	// guarantee that is one implementation. A second copy in the resource path
	// would be a second place for PF_SUBPROB_REPLY_TIMEOUT_SECONDS to mean
	// something slightly different.
	static long subprobReplyTimeoutSeconds();

	// THE READINESS WINDOW -- how long a master's first
	// publication of a campaign waits for every child's state.module_adopted
	// (docs/design/readiness_barrier.md). the key pf.hosting.ready_timeout_s (pf_Config.h),
	// read once per process like the reply deadline above; default 60 s. It
	// has a bound of its own because the reply deadline's default (600 s) is
	// longer than the application's results window, so a child that never
	// adopted would still hang the application under it. Both paradigms wait
	// under this one number.
	static long subprobReadyTimeoutSeconds();
private:


	/* the dense reduced-cost length, the farm's own
	 * computation over m_RedCostX_idx and m_fn_2_col, memoized per app. Used by
	 * the parent trace and the pool, both of which run on rounds the farm block
	 * never enters. */
	std::size_t denseVectorSize();

	void setBatchAttempted(const std::vector<int>& blocks);
	void clearBatchAttempted();
	bool batchAlreadyAttempted(int whichBlock) const;

	/* One structured solver.pricing_diag record, on stderr. A
	 * filled reply's record ends `; inner_truncated=<0|1>` (innerTruncated
	 * 0 or 1); every other record passes -1 and carries no such field. A
	 * filled reply's record then ends `; token=<the reply's retCode.value>`
	 * (`-` when empty); every other record passes nullptr and carries no
	 * token. Returns the monotonic_us the record carries, so the
	 * rider wait can be opened on the stamp of its own rider_publish. */
	static long long pricingDiag(
		const char* phase,
		unsigned long long round,
		int whichBlock,
		unsigned long long subprobServiceId,
		unsigned long iterCount,
		const char* outcome,
		int innerTruncated = -1,
		const char* proofToken = nullptr);

	/*
	* Blocks whose pricing subproblem did not answer, so DIP fell back to
	* pricing them locally with CBC. Written from solveRelaxed(), which DIP may
	* call from more than one thread when Concurrent is enabled, and read (not
	* drained) by every RESULTS publication of the solve.
	*/
	std::vector<pf_ResultsDegradation> m_DegradedBlocks;
	mutable std::mutex m_DegradedBlocksMutex;

	/*
	* PROVENANCE. One record per block that is actually PRICED in
	* this process, counting the rounds it is. Written from the local pass in
	* solveRelaxedAll() and read by every RESULTS publication of the solve,
	* exactly as the degradation list beside it is.
	*
	* Its own mutex rather than the degradation list's, because the two say
	* opposite things and sharing a lock is the kind of coupling that later reads
	* as a relationship between them. On every document that designates no local
	* block this vector is never touched.
	*/
	std::vector<pf_ResultsLocalBlock> m_LocalBlockRecords;
	mutable std::mutex m_LocalBlockRecordsMutex;

	/*
	* Blocks whose child PROVED its pricing subproblem unbounded
	* this solve: block -> (subproblem service id, engine). Noted by the
	* manager's drain (onChildLifecycleStatus()) on the DIP thread that runs
	* solveRelaxedAll(), read by that same thread, cleared by
	* resetSolveOutcome().
	*/
	std::map<int, std::pair<unsigned long long, std::string> > m_UnboundedBlocks;

	/*
	* Terminal solve outcome captured inside DecompAuto(), where the
	* AlpsDecompModel is in scope. Read back by the solver manager, which is
	* where the results envelope is assembled and published.
	*/
	int m_AlpsSolveStatus = -1;
	bool m_HaveSolveStatus = false;
	/* the one diagnostic the honest-bound
	 * switch adds, captured in DecompAuto() where pf_AlpsDecompModel is in
	 * scope and read back where the envelope is assembled (the rule whose record is
	 * PF_TRUE_BOUND), and never on the wire by any other route than
	 * the envelope's existing diagnostics list. */
	std::string m_TrueBoundDiagnostic;
	/* 0 when the campaign stayed at the root, else the node
	 * count DIP processed -- which is the fractional-root refusal. */
	int m_FractionalRootNodes = 0;
	std::vector<pf_ResultsVariable> m_PrimalValues;
	bool m_HavePrimalValues = false;
	/* whether the campaign ACCEPTED an incumbent, which an
	 * empty m_PrimalValues cannot distinguish from "the incumbent is the
	 * origin". */
	bool m_IncumbentAccepted = false;

	/* A MID's inner cap, armed at its first feasible incumbent
	 * (pf_DipCaps.h). Zero rounds -- every root, every converged mid, a mid
	 * whose cap is lifted -- arms nothing. Written and read on the campaign's
	 * own thread (the pricing hook runs there). */
	pf_InnerCapArm m_InnerCapArm;

public:

	/*
	* Records that a block is priced locally because its subproblem service
	* failed to return usable costs. Safe to call from any DIP thread.
	*/
	void recordDegradedBlock(int blockId, unsigned long long subprobServiceId, const std::string& reason);

	/* Returns a copy of this solve's degradation records;
	 * reading them does not consume them (resetSolveOutcome() clears them). */
	std::vector<pf_ResultsDegradation> degradedBlocks() const;

	/*
	* Records that a block is priced IN THIS PROCESS this round, by
	* the named engine. Called once per SUCCESSFUL local price; a round in which
	* the local solve failed is recorded as a degradation and resolved by the
	* block's missing-subproblem policy instead, so `rounds` counts columns this
	* master actually produced rather than attempts it made.
	*/
	void recordLocalBlockPriced(
		int blockId,
		unsigned long long subprobServiceId,
		const std::string& engine);

	/* Returns a copy of this solve's local-block provenance
	 * records; reading them does not consume them (resetSolveOutcome() clears
	 * them). */
	std::vector<pf_ResultsLocalBlock> localBlocks() const;

	void setAlpsSolveStatus(int status);
	bool getAlpsSolveStatus(int& status) const;

	/** see m_TrueBoundDiagnostic. */
	void setTrueBoundDiagnostic(const std::string& diagnostic);
	const std::string& trueBoundDiagnostic() const;

	/**
	* THIS CAMPAIGN'S OWN TERMINAL INVARIANT, as its mid reads it.
	* True iff no candidate-terminal round of this campaign held a closing claim
	* whose token is not `proven` from a block that carries no certification
	* policy (a policy block's claims go to the certification-policy arm, which
	* settles each one by a rider or ends the run). The closing-claim census in
	* solveRelaxedAll() counts them; a mid stamps its own reply `proven` only
	* when its inner campaign converged and this is true.
	*/
	bool closingClaimsProven() const
	{
		return m_UnprovenClosingClaims == 0UL && m_BestEffortClosingClaims == 0UL;   // best_effort is not a proof
	}

	/**
	* Every closing claim the census counted is proven
	* or best_effort, and at least one is best_effort -- a campaign that
	* settles `feasible`, unproven. closingClaimsProven() is false then (the
	* word is never a proof); a mid stamps its own reply `best_effort` on this.
	*/
	bool closingClaimsBestEffort() const
	{
		return m_UnprovenClosingClaims == 0UL && m_BestEffortClosingClaims > 0UL;
	}

	/** `<service>@<round>: best_effort`, comma-separated, ascending by service. */
	std::string bestEffortClaims() const
	{
		std::string claims;
		for (std::map<unsigned long long, unsigned long long>::const_iterator it = m_BestEffortClaimRounds.begin();
			 it != m_BestEffortClaimRounds.end(); ++it)
		{
			if (!claims.empty()) claims += ", ";
			claims += std::to_string(it->first) + "@" + std::to_string(it->second) + ": best_effort";
		}
		return claims;
	}

	/**
	* The mid replies this campaign filed as TRUNCATED
	* (pf_MidReplyIsTruncated()), over the whole campaign. A mid whose inner
	* campaign ends Infeasible reports that as a proof only when this is 0 and
	* closingClaimsProven() holds: a truncated column is never exact, so a
	* Phase I that consumed one proved nothing.
	*/
	unsigned long truncatedRepliesFiled() const { return m_TruncatedRepliesFiled; }

	/**
	* THE FRACTIONAL-ROOT GUARD.
	*
	* This release is SINGLE-TREE. DIP's own default enforces a branching decision in the
	* SUBPROBLEM (BranchEnforceInSubProb = 1, DecompParam.h, setDefaults()) by
	* putting bounds on its LOCAL copy of the block, which no child reads under
	* the column-provenance rule. The rule whose record is PF_BRANCH_IN_MASTER
	* (pf_BranchInMaster.h, always in force) files BranchEnforceInMaster instead,
	* so a branch is held in the master's rows and every child is priced with it.
	* This guard is the record that a campaign branched; the branch itself is
	* enforced by that rule.
	*
	* Every fixture in the tree has an integral DW optimum, so no node below
	* the root has ever been priced. That is an OBSERVED COINCIDENCE. These two
	* calls make it a RECORDED one: the campaign records that it branched, and
	* the relaxation value is returned as this node's result. The setter's
	* name notwithstanding, nothing is refused: the solve goes on, and
	* enforcing the branch at the children is not done here.
	*
	* `nodesProcessed` is AlpsDecompModel::getNumNodesProcessed(), read and
	* never written; more than one node processed IS the statement "the root
	* relaxation is fractional and DIP branched".
	*/
	void setFractionalRootRefusal(int nodesProcessed);
	bool getFractionalRootRefusal(std::string& detail) const;

	void setPrimalValues(std::vector<pf_ResultsVariable> primalValues);
	bool getPrimalValues(std::vector<pf_ResultsVariable>& primalValues) const;

	/**
	* AN INCUMBENT IS ACCEPTED -- the fact the primal list
	* cannot carry, because the list drops zero coordinates and an incumbent at
	* the ORIGIN therefore has an empty one. Set at the one site that fills the
	* list, from DIP's own `haveUsableSolution`, and read by
	* pfApplyAbsentRule under the zero-optimum rule. Cleared with the list.
	*/
	void setIncumbentAccepted(bool accepted);
	bool incumbentAccepted() const;

	/**
	* THE CAP STARTS AT THE FIRST FEASIBLE INCUMBENT. The mid sets
	* its policy's N here before its inner campaign runs (0 for converged, or
	* when the cap is lifted); solveRelaxedAll() arms DIP's TotalPriceItersLimit
	* on the first pricing round that has an incumbent in hand
	* (pf_ArmInnerCapAtIncumbent()). The state is read back for the mid's log.
	*/
	void setInnerCapRoundsAfterIncumbent(int rounds);
	const pf_InnerCapArm& getInnerCapArm() const;

	/*
	* A child proved block `blockId`'s pricing
	* subproblem unbounded with `engine`. The block is not substituted and DIP's
	* own pricing of it is never entered: solveRelaxedAll() ends the round
	* without running the missing-subproblem policy and stops the campaign with
	* the named terminal (solver.block_unbounded).
	*/
	void noteBlockUnbounded(int blockId, unsigned long long subprobServiceId, const std::string& engine);
	bool blockUnbounded(int blockId) const;

	/* Clears the per-solve outcome so a second solve cannot inherit the first. */
	void resetSolveOutcome();

	pf_DecompApp(UtilParameters utilParam);

	~pf_DecompApp();

	// NO COPIES. DIP's DecompApp has the compiler's
	// memberwise copy, and a copy shares m_objective, m_modelC and m_modelR with
	// the original and frees them when it dies -- after which deleting the live
	// application is a double free. These keep any site from making one of
	// this class.
	pf_DecompApp(const pf_DecompApp&) = delete;
	pf_DecompApp& operator=(const pf_DecompApp&) = delete;

	void setRmp(pf_Rmp_Module* rmpToSolve_ptr);

	pf_Rmp_Module* getRmp();

	/** Supplies the solver manager whose state machine solveRelaxed() drives. */
	void setSolverManager(pf_RmpService_Solver_Manager* solverManager_ptr);

	/* THE MID'S POOL, handed over by the mid's solver manager at each inner
	 * campaign's app construction and only with the mid pool rule */
	void setMidPool(pf_ColumnPool* pool_ptr) { m_MidPool_ptr = pool_ptr; }

	/* THE FARM'S SUPPLIER ORDINAL, handed over by the mid's solver manager at the
	 * same site and only with PF_TEST_FARM_SUPPLIER set. 1-based; a root never
	 * receives one. */
	void setFarmCampaignOrdinal(unsigned long long ordinal)
	{
		m_FarmCampaignOrdinal = ordinal;
	}

	void setTblIdx(unordered_map <int, vector<pfDecomp_ns::IdxAndFn>> redCostX_idx);

	unordered_map <int, vector<pfDecomp_ns::IdxAndFn>> getTblIdx();

	void setFn2ColMap(unordered_map <string, int> fn_2_col);

	unordered_map <string, int> getFn2ColMap();

	/**
	* THE BLOCKS THIS PROCESS PRICES ITSELF.
	*
	* A block designated placement.local has no subproblem service: the RMP
	* compiled its model at cmd_SETUP and answers its pricing request on this
	* thread, in the window solveRelaxedAll() would otherwise spend blocked
	* waiting for the REMOTE blocks. Handed over at setup beside setTblIdx() and
	* setFn2ColMap(), for the same reason those are: the pricing hook consults it
	* on every block of every round.
	*
	* EMPTY on every document that designates no local block, which makes the
	* local arm of the publish loop and the local pass structurally unreachable
	* on every inherited lane -- one lookup in an empty set and one comparison
	* against zero.
	*/
	void setLocalBlocks(const std::set<int>& localBlocks);

	void setRmpServiceId(unsigned long long rmpServiceId);

	unsigned long long getRmpServiceId();

	void initializeApp();

	DecompSolverStatus solveRelaxed
	(
		const int whichBlock,
		const double* redCostX,
		const double target,
		list<DecompVar*>& vars
	) override;

	/**
	* Batch pricing: answer every block of one pricing round in a single call.
	*
	* Overrides the DIP pre-hook added by
	* vendor_patches/dip/0001-batch-pricing-hook.patch. DIP calls it once per
	* all-blocks pricing round, before any per-block call, so that all of the
	* round's REDUCED_COSTS messages can go out together and the remote
	* solves overlap instead of serialising.
	*
	* Blocks that do not answer are omitted from blocksAnswered, which leaves
	* them to DIP's internal CBC pricing, DIP's own fallback. It is the only
	* pricing path (the RMP service refuses PF_BATCH_PRICING=0 at startup).
	*/
	DecompSolverStatus solveRelaxedAll
	(
		const double* redCostX,
		const double* origCost,
		const std::vector<int>& blocks,
		std::map<int, DecompVarList>& varsPerBlock,
		std::set<int>& blocksAnswered
	) override;

	/**
	* pf_ContractSettings.h: THE COLUMN INVARIANT. Every structural
	* column DIP's master holds for a REMOTE block must be one buildVarForBlock()
	* formed from a child's point (DIP's own content hash, kept per block).
	* Counts the violations, writes one record when there are any (and at
	* `where` = campaign_end always), and returns them. `where` = "incumbent"
	* also counts an incumbent check, under the rule whose record is
	* PF_REMOTE_NO_FALLBACK (always in force).
	*/
	long checkColumnInvariant(const char* where);

	/** the point check of a window / root-seconds exit's incumbent. */
	void setIncumbentCheck(const std::string& verdict) { m_IncumbentCheck = verdict; }
	const std::string& incumbentCheck() const { return m_IncumbentCheck; }

	/**
	* PF_EXACT_INCUMBENT: the incumbent's objective from its
	* COLUMN SELECTION -- each block's part of \p x matched to one column the
	* master holds, to 1e-6 -- with the master-only part added (integer
	* coordinates rounded). Fills \p exactX with the selection's point. False
	* (with the reason in \p detail) when some block's part is not one column.
	*/
	bool checkExactIncumbent(const double* x, int n, double& exactValue,
	                       std::vector<double>& exactX, std::string& detail);

	/** pf_CandidateLedger.h, PF_POINT_ACCEPT (a rule): a candidate incumbent, checked before acceptance. */
	const pf_CandidateInfo& checkCandidate(const double* x, int n, const char* door);
	unsigned long candidatesAccepted() const { return m_CandidatesAccepted; }
	unsigned long candidatesRefused() const { return m_CandidatesRefused; }
	/** THE CHILD'S SIDE: the candidate form of CONFIRM (pf_CandidateLedger.h). */
	pf_ConfirmVerdict candidateConfirmCheck(const std::vector<std::pair<std::string, double> >& point,
	                                              double tolScale, const std::deque<pf_LedgerEntry>& ledger,
	                                              bool childrenIncludeMids, std::string& how,
	                                              const std::vector<int>& recurseBlocks = std::vector<int>(),   // mixtures also confirm every mid child
	                                              int depth = 1, bool densePart = false);
	/** this campaign answers a re-ask with exact closure. */
	void setExactClosure(bool on);
	bool exactClosure() const { return m_ExactClosure; }
	unsigned long reaskExactSent() const { return m_ReaskExactSent; }
	unsigned long reaskExactProven() const { return m_ReaskExactProven; }
	unsigned long reaskBoundsTaken() const { return m_ReaskBoundsTaken; }
	unsigned long reaskThirdSuppressed() const { return m_ReaskThirdSuppressed; }
	/** the best valid bound kept (false when none), its round, and the round the window regime cut. */
	bool windowBest(double& bound, long long& round) const { bound = m_WindowBest; round = m_WindowBestRound; return m_WindowBestValid; }

	/** THE STAND-IN (pf_Contract.h). standInFor(): the failure policy substituted this remote block, so the solver
	 *  library prices it on this master's own copy; noteStandIn(): that pricing is about to run (said once a block). */
	bool standInFor(int whichBlock) const;
	void noteStandIn(int whichBlock);
	/** AN EXCHANGE AND A CHILD THAT CANNOT ANSWER IT (see the definitions): whether an exchange outside a pricing round
	 *  leaves this block out, and the read of the children's statuses after a wait of such an exchange missed. */
	bool exchangeSkips(int whichBlock, const char* exchange);
	bool keepAliveSourceFor(int whichBlock) const;
	pf_WaitLimit exchangeReplyLimit(unsigned long long childServiceId, const char* exchange) const;
	void exchangeReadStatuses();
	bool standInPriced() const { return !m_StandInBlocks.empty(); }
	const std::set<int>& standInBlocks() const { return m_StandInBlocks; }
	long long standInFirstRound() const { return m_StandInFirstRound; }
	/** A master below this one reported a stand-in on an answer this campaign accepted: the round this application first
	 *  noticed it at, on its own thread (noteStandInBelow(); the first one stands). The read notices it first. */
	void noteStandInBelow();
	long long standInBelowFirstRound()
	{
		noteStandInBelow();
		return m_StandInBelowFirstRound.load();
	}
	/** A mid below answered a price of this campaign `proven_under_contract`: this campaign's answer stands under that contract. */
	bool priceBelowUnderContract() const { return m_PriceBelowUnderContract; }
	/** The campaign closed at its seeds (round zero) on a seed admitted under the application contract. */
	bool closedAtSeedsUnderContract() const { return m_ClosedAtSeedsUnderContract; }
	/** `point_contract=` for a published point that is not the admitted witness: the residual it is accepted at. */
	std::string publishedPointContractText() const;
	/** What a remembered candidate verdict stands on has moved: a copy row is armed, or a child's model gathered again. */
	void candidateBasisMoved() { m_CandidateBasis++; }
	/** The window probe's own duals (windowProbe()). */
	bool windowProbePrepareDuals(OsiSolverInterface* si, const DecompConstraintSet* core, int nCols, const double* x);
	std::string standInServices() const;
	void setStandInBound(bool have, double bound, const std::string& source) { m_StandInBoundHave = have; m_StandInBound = bound; m_StandInBoundSource = source; }
	bool standInBoundHave() const { return m_StandInBoundHave; }
	double standInBound() const { return m_StandInBound; }
	const std::string& standInBoundSource() const { return m_StandInBoundSource; }
	/** THE END'S WORD as this campaign's solution block printed it (pf_ContractEndWord()). */
	void setEndWord(const std::string& word) { m_EndWord = word; }
	const std::string& endWord() const { return m_EndWord; }
	long long windowCutRound() const { return m_WindowCutRound; }
	/** The window's last resort: the LP over this master's own model, a valid bound on it. */
	bool relaxationBound(DecompAlgo* algo, double& bound, double& ms);
	/** pf_WindowBound.h: the root's fused LP over its gathered models and its own rows, a relaxation by construction;
	 *  The window's choice of bound (the kept bound, the gathered relaxation, the document's copies), one function for both ends; the note. */
	bool gatheredRelaxationBound(pf_WindowChoice& out);
	pf_WindowChoice windowBoundChoose(DecompAlgo* algo, bool trueLbPresent);
	/** The gathered relaxation probed at its own duals: 0 unformed, 1 agreement, 2 mismatch, 3 interval agreement.
	 *  A formed bound uses exact prices or valid lower bounds; pf_pricesExact records which were available. */
	int windowProbe(double gatheredBound, double& lStar, bool& lStarFormed, unsigned long& compared, std::string& first,
	                   bool& pf_pricesExact);
	const std::string& windowBoundNoteText() const { return m_WindowBoundNoteText; }
	void setWindowBoundNoteText(const std::string& note) { m_WindowBoundNoteText = note; }
	/** pf_MipNoPoint.h, pf.contract.model_probe=on: the shipped model's minimum at u* (false and why when it cannot be
	 *  formed); one comparison for one mid child (-1 not a mid child or the probe is off, 0 agree, 1 mismatch,
	 *  2 unformed); a price that never arrived; the campaign's line. */
	bool probeShippedMin(int whichBlock, double& value, std::string& kind, double& ms, std::string& why);
	int probeCompare(int whichBlock, unsigned long long child, bool hasValue, double childValue, bool hasLb, double childLb,
	                    bool exactToken, const char* where, double priceMs);
	int probeNoteLost(int whichBlock, unsigned long long child, const char* where);
	void probeCampaignRecord(bool isMid, unsigned long long service);
	unsigned long probeCompared() const { return m_ProbeCompared; }
	/** pf_ExactFallback.h: the campaign's fallback note for the envelope (empty unless the exact engine re-solved the fused LP). */
	const std::string& engineFallbackNote() const { return m_EngineFallbackNote; }
	/** pf_OracleMipEngine.h: the campaign's note for the envelope (empty unless CBC answered the root's fused MIP for the GPU engine). */
	const std::string& mipEngineFallbackNote() const { return m_MipEngineFallbackNote; }
	unsigned long probeMismatches() const { return m_ProbeMismatches; }
	unsigned long probeUnformed() const { return m_ProbeUnformed; }
	double probeMaxRelGap() const { return m_ProbeMaxRelGap; }
	const std::string& probeFirst() const { return m_ProbeFirst; }
	/** pf_MipNoPoint.h, PF_COPY_ROW_RULE (a rule): a mid child's copy rows and their arming; the worst armed row a
	 *  point violates beyond the row's tolerance (false: none); the count for the envelope. */
	const pfCopyRowBlock& copyRowBlock(int whichBlock);
	bool copyRowViolation(int whichBlock, const double* x, int n, double& violation, double& tolerance,
	                         std::string& row, double& activity, double& lb, double& ub);
	unsigned long copyRowRefused() const { return m_CopyRowRefused; }
	const std::string& copyRowFirst() const { return m_CopyRowFirst; }
	/** pf_TestFault.h: the own row a model fault acts on; the model as a relax@/tighten@ mid ships it; this
	 *  app's own model under stale@. Entered only in the service a hook names. */
	int faultPickOwnRow(std::string& name, int& nnz);
	bool faultShippedModel(pf_GatheredModel& shipped, const std::string& kind, std::string& what);
	bool faultApplyStale(std::string& what);
	bool faultStaleHere() const;

	/** the campaign's own counts, for its end record. */
	unsigned long lostBlockRounds() const { return m_LostBlockRounds; }
	unsigned long lostNoKeepAlive() const { return m_LostNoKeepAlive; }
	unsigned long fallbackEligible() const { return m_FallbackEligible; }
	unsigned long columnViolations() const { return m_ColumnViolations; }
	unsigned long incumbentChecks() const { return m_IncumbentChecks; }
	unsigned long incumbentViolations() const { return m_IncumbentViolations; }
	unsigned long columnScans() const { return m_ColumnScans; }

	/**
	* THE ALPHA CAPTURE. The vendor calls this with the round's master dual vector
	* in DecompAlgo.cpp, generateVars(), immediately before the batch pre-hook:
	*
	*     u     = getMasterDualSolution();
	*     userU = m_app->getDualForGenerateVars(u);
	*     if (userU) { u = userU; }
	*
	* and DecompApp.h's default is `return 0;`. This override COPIES u and
	* RETURNS NULL, so the guard above never fires and DIP's own dual vector
	* continues to be the one it prices against -- the capture changes nothing
	* DIP does. It is the hook the vendor already provides for exactly this,
	* which is why reaching alpha costs no vendor edit.
	*
	* u is copied on every round of every run: every price request carries its
	* block's alpha_b to the child (buildReducedCostsForBlock). The copy writes
	* nothing to any stream, and the policy and farm consumers read it only
	* inside their own gated scopes.
	*/
	const double* getDualForGenerateVars(const double* dual) override;

	/**
	* WARM MIDS (pf_WarmMids.h).
	*
	* DIP's own application hook for an initial column set, called ONCE per
	* DecompAlgo from initSetup() (DecompAlgo.cpp:296 -> :3423), before the
	* master exists. With warm mids in force (pf.oracle.mid_warm) and a pool attached (a mid's
	* inner campaign) it returns one DecompVar per
	* point the pool holds, for every child block, in canonical order, each
	* built by buildVarForBlock() exactly as a pooled reply is, and enters
	* each in this campaign's offer ledger. Otherwise it is DIP's own
	* DecompApp::generateInitVars() and nothing else.
	*/
	int generateInitVars(DecompVarList& initVars) override;

	/** The warm campaign's counters, for the manager's campaign record. */
	const pf_WarmCampaignStats& warmStats() const { return m_Warm; }

	/** pf_OraclePlacement.h: the oracle's fused LP, handed over by the solver
	 * manager before the campaign's algorithm is built, with this node's role. */
	/** the manager's gathered models (set with the oracle, and on every app the manager builds). */
	void setGathered(pf_GatheredModels* gathered_ptr) { m_Gathered_ptr = gathered_ptr; }
	/** THE NODE'S ARM (pf_Oracle.h): this campaign's own model (its rows, its children's local copies) holds an integer column. */
	bool campaignModelHasInteger();
	void setOracle(pf_OracleLP* oracle_ptr, bool isMid, bool childrenAreMids)
	{
		m_Oracle_ptr = oracle_ptr;
		m_OracleIsMid = isMid;
		m_OracleChildrenAreMids = childrenAreMids;
	}
	void setOracleCampaign(const std::string& campaign, unsigned long long parentService,
	                          unsigned long long parentIter, int attempt)
	{
		m_OracleCampaign = campaign;
		m_OracleParentService = parentService;
		m_OracleParentIter = parentIter;
		m_OracleAttempt = attempt;
	}
	const pf_OracleCampaignStats& oracleStats() const { return m_OracleStats; }
	const std::string& oracleCampaign() const { return m_OracleCampaign; }
	unsigned long long oracleParentService() const { return m_OracleParentService; }
	unsigned long long oracleParentIter() const { return m_OracleParentIter; }
	int oracleAttempt() const { return m_OracleAttempt; }
	bool oracleIsMid() const { return m_OracleIsMid; }
	/** pf_RootExact.h: the fused MIP's cap at THIS node: a mid's own (pf.oracle.mip_s_mid) or the root's. */
	double oracleMipCapHere() const { return m_OracleIsMid ? pf_OracleMipSecondsMid() : pf_OracleMipSeconds(); }

	/** The warm basis a mid keeps (pf_OracleConfirm.h). */
	void setWarmBasis(pf_WarmBasis* basis_ptr) { m_WarmBasis_ptr = basis_ptr; }
	pf_OracleCampaignStats& oracleStatsMutable() { return m_OracleStats; }
	/** A1: the bound the algorithm subclass is about to file, capped at L(u*) while this node's clamp is armed. */
	double dualStepClamp(double thisBound, long long nodeIndex);
	/** true once after a dual round over an unseeded master: DIP's next phase is forced to another pricing round. */
	bool dualStepForceNext(long long nodeIndex);
	/** pf_ConfirmRoute.h: at a round's end, under PF_OVERRIDE_STOP_GUARD (a rule) -- is this round priced at an override
	 * vector, and if it admitted nothing is the master within the stop tolerance of L(u)? True = force one more round. */
	bool overrideRoundEnds(long long nodeIndex, int admitted, bool price2Feasible);
	/** pf_OracleMip.h: the seeded master's first solve; the first phase-II state of node 0 (true = the node ends here);
	 * A3's stop; the campaign's record. */
	void noteSeededMaster(double phaseIObj, double tol);
	bool integerRoundZeroArmed() const { return m_IntegerRoundZeroArmed; }
	bool integerRoundZero(DecompAlgo* algo, double masterObj);
	/** A2: the point offered at round 0: the fused point under mip, else the master's own (`masterPoint`). */
	const double* roundZeroPoint(const double* masterPoint) const { return m_MipPoint.empty() ? masterPoint : m_MipPoint.data(); }
	/** pf_Contract.h, pf_ContractRoundZeroLinear: this campaign's seed opened a linear root's round-zero step on its
	 *  incumbent, and the admitted point it keeps for that step. */
	bool roundZeroLinear() const { return !m_RoundZeroAdmitted.empty(); }
	const std::vector<double>& roundZeroAdmittedPoint() const { return m_RoundZeroAdmitted; }
	/** The exact point the candidate check validated at this campaign's node 0 in place of DIP's point, the
	 *  lowest-valued; null where there is none. */
	const std::vector<double>* roundZeroExactPoint() const;
	/** pf_ContractRoundZeroOffer over this round zero's bound and tolerance, and the record of an offer: its value
	 *  against the bound and whether DIP's own test and the hook filed it. */
	pf_RoundZeroOffer roundZeroOffer(bool dipHolds, double dipValue, double exactValue, double admittedValue) const;
	void roundZeroOffered(pf_RoundZeroOffer way, double value, bool filed);
	/** The step's close on the incumbent DIP holds and the valid bound (true = the node ends here), its record, and
	 *  the way it closed (empty: it did not). */
	bool roundZeroLinearClose(DecompAlgo* algo, double masterObj);
	const std::string& roundZeroWay() const { return m_RoundZeroWay; }
	bool stopTolCheck(long long nodeIndex, double masterObj, double bound);
	void integerCampaignRecord(bool isMid, unsigned long long service, int nodePriceCalls, int alpsStatus);
	/** pf_RootExact.h, PF_BOUND_REFUTES (a rule): a valid bound is noted (the larger stays); is `value` below it by more
	 *  than the stop tolerance; what the algorithm subclass took back; the counts and the first refusal for the envelope. */
	void noteRefutingBound(double bound, const char* source);
	bool refuteBound(double& bound, std::string& source) const
	{
		if (!m_RefuteHave) return false;
		bound = m_RefuteBound; source = m_RefuteSource;
		return true;
	}
	bool refutes(double value, double& gap, double& tol) const
	{
		if (!pf_ContractBoundRefutes() || !m_RefuteHave || !std::isfinite(value) || std::fabs(value) > 1.0e+30) return false;
		tol = pf_ContractStopTol() * std::max(1.0, std::fabs(value));
		gap = m_RefuteBound - value;
		return gap > tol;
	}
	void noteIncumbentsTakenBack(long long nodeIndex, unsigned long taken, double refutedUb, double ubAfter, bool held);
	/** pf_RootExact.h, PF_TEST_LEDGER_TRACE=1; records only: the parent's side of a hull-ledger decline. */
	void ledgerDiagRoot(int whichBlock, unsigned long long child, const double* x, int n, const char* door);
	unsigned long refutedCandidates() const { return m_RefutedCandidates; }
	unsigned long refutedIncumbents() const { return m_RefutedIncumbents; }
	const std::string& refuteFirst() const { return m_RefuteFirst; }
	/** the node's best valid bound, noted by the valid-bound feed, the dual step and an exact round's own bound. */
	void noteNodeValidBound(long long nodeIndex, double bound);
	bool lastRoundExactAt(long long nodeIndex) const
	{
		return m_Guard.lastRoundExact && !m_Guard.lastRoundPhase1 && !m_LastRoundOverride
		    && m_Guard.lastRoundNode == nodeIndex;
	}
	unsigned long terminalClaimsNodeSettled() const { return m_TerminalClaimsNodeSettled; }
	unsigned long terminalClaimsRetracted() const { return m_TerminalClaimsRetracted; }
	unsigned long overrideRounds() const { return m_OverrideRounds; }
	unsigned long overrideContinued() const { return m_OverrideContinued; }
	/** A2: at the campaign's end, the master's basic columns by their pool keys, into the manager's ledger. */
	void recordBasis(DecompAlgo* algo);
	/** A3 confirm: a COLD solve of the fused LP under the campaign's objective (a fresh solver from DIP's factory). */
	bool oracleColdSolve(DecompAlgo* algo, double& obj, double& ms, long& iters);
	/** A4, the CHILD's side: a proposed point (full names -> values; absent names are 0) checked against this app's
	 * core rows, every block's LOCAL copy and the column bounds at tolScale x max(1, max|x|). */
	pf_ConfirmVerdict oracleConfirmCheck(const std::vector<std::pair<std::string, double> >& point, double tolScale);
	/** the exact check of a plan at a node: its rows, bounds and leaf copies through the strict point check, integers exactly integral. */
	pf_ConfirmVerdict oracleConfirmExact(const std::vector<std::pair<std::string, double> >& point);
	pf_ConfirmVerdict oracleConfirmCheckDense(const std::vector<double>& x, double tolScale,
	                                                const std::set<int>& skipBlocks = std::set<int>());   // the mid blocks left to their children
	/** The CHILD's side under the recursion: its own rows, the leaf blocks' local copies and the bounds checked here
	 * (the mid blocks' rows skipped), each mid block's part of the point sent one level down as a CONFIRM request, and
	 * each leaf block's part sent to the leaf for one point check against the model it prices with; CONFIRMED iff the
	 * own check passes and every child asked confirms. */
	pf_ConfirmVerdict oracleConfirmRecursive(const std::vector<std::pair<std::string, double> >& point,
	                                               double tolScale, int depth, const std::vector<int>& midBlocks,
	                                               bool exactPlan = false,
	                                               const std::vector<int>& leafBlocks = std::vector<int>());
	/** The child blocks that are leaves held by other services (neither a mid child nor a local block), in block order. */
	std::vector<int> remoteLeafBlocks() const;
	/** The part of a point that goes one level down for one MID block (the recursive confirmation's relay). */
	pfVar_ns::subprobSolutionVars relayedPartOf(int whichBlock, const std::vector<std::pair<std::string, double> >& point,
	                                            const std::vector<double>& x) const;
	pf_ConfirmVerdict oracleConfirmCheckSkipping(const std::vector<std::pair<std::string, double> >& point,
	                                                   double tolScale, const std::set<int>& skipBlocks);
	/* pf_SubtreeModel.h, pf.oracle.subtree_model=gather: the column names of this app's compiled model
	 * (the inverse of m_fn_2_col); a block's LOCAL copy as a named model; one GATHER round trip for one mid child's
	 * model; every mid child's model gathered (or named missing) before the fused LP; this node's own assembled
	 * model (its core rows, its leaf copies and its gathered children) -- what a mid ships, and what the fused LP is
	 * built from; the fused LP as a matrix with bounds over the extended column space; the part Z dump. */
	std::vector<std::string> columnFullNames();
	pf_GatheredModel modelOfRelaxCopy(int whichBlock);
	bool gatherModelOfBlock(int whichBlock, int depth, long waitMs, pf_GatheredModel& out,
	                           std::string& tokenOut, double& msOut);
	unsigned long gatherEnsureChildren(int depth, const std::vector<int>& midBlocks);
	bool assembleSubtreeModel(pf_GatheredModel& out, std::string& why,
	                             std::map<int, std::pair<int, int> >* rowsOfBlock = nullptr,
	                             std::map<int, std::vector<int> >* extraOfBlock = nullptr);
	bool fusedFromGathered(const DecompConstraintSet* core, int nCols, CoinPackedMatrix*& M,
	                          std::vector<double>& rowLB, std::vector<double>& rowUB,
	                          std::vector<double>& colLB, std::vector<double>& colUB, std::vector<double>& obj);
	void oracleDump(OsiSolverInterface* si, const DecompConstraintSet* core, int nCols);
	std::vector<int> blocksWithMidChildren();

	/** the per-round guard state, for the ALPS subclass. */
	const pf_GuardState* guardStatePtr() const { return &m_Guard; }
	const pf_GuardState& guardState() const { return m_Guard; }
	/** filed by DecompAuto() after ALPS returns. */
	void setHonestResult(const pf_HonestResult& result) { m_Honest = result; }
	const pf_HonestResult& honestResult() const { return m_Honest; }
	/** a re-asked mid doubles its budget. */
	void setBudgetScale(double scale) { m_BudgetScale = (scale >= 1.0) ? scale : 1.0; }
	double budgetScale() const { return m_BudgetScale; }
	/** this campaign's derived call and seconds budgets (0 = none). */
	void setBudgetAuto(long calls, double seconds)
	{
		m_BudgetCallsAuto = (calls > 0L) ? calls : 0L;
		m_BudgetSecondsAuto = (seconds > 0.0) ? seconds : 0.0;
	}
	long budgetCallsAuto() const { return m_BudgetCallsAuto; }
	double budgetSecondsAuto() const { return m_BudgetSecondsAuto; }
	/** the running state's source (null clears it) and the state. */
	void setErrorBoundSource(std::function<void(pf_ErrorBoundState&)> source)
	{
		m_ErrorBoundSource = std::move(source);
	}
	const pf_ErrorBoundState& errorBound() const { return m_ErrorBound; }
	unsigned long reasks() const { return m_Reasks; }
	unsigned long reaskProven() const { return m_ReaskProven; }
	unsigned long keepAlive() const { return m_KeepAlive; }
	unsigned long noKeepAlive() const { return m_NoKeepAlive; }
	unsigned long validFeeds() const { return m_ValidFeeds; }
	unsigned long inexactRounds() const { return m_InexactRounds; }
	unsigned long carriedBoundsKept() const { return m_CarriedBoundsKept; }
	double carriedBoundLargestGap() const { return m_CarriedBoundLargestGap; }
	unsigned long budgetRounds() const { return m_BudgetRounds; }
	unsigned long inexactTerminalClaims() const { return m_InexactTerminalClaims; }

	/**
	* a column for \p whichBlock built from a point DIP ALREADY
	* holds (the last reply built for it this campaign, else the first point
	* the mid's pool holds for it), priced at the TRUE \p redCostX. Handing DIP one
	* for an answered block whose reply carried no column keeps nNewVars > 0, so
	* DIP's built-in IP fallback (DecompAlgo.cpp:6439) never prices the block
	* from its LOCAL copy; DIP then refuses it as a duplicate (addVarsToPool()).
	*/
	bool keepAliveColumn(int whichBlock, const double* redCostX,
	                        unsigned long long subprobServiceId, list<DecompVar*>& vars);

	/**
	* THE INCUMBENT IS BLOCK-PROPOSED. DIP's user-feasibility hook (DecompApp.h,
	* APPisUserFeasible()), which DecompAlgo calls on every point that passed
	* isIPFeasible() before it becomes an incumbent (DecompAlgo.cpp, three times in
	* processNode(), and in generateInitVars() and generateVars()). It rejects a
	* point whose part for some block is the ORIGIN -- every one of the block's own
	* columns zero -- when that block never proposed the origin (no reply of it is
	* an origin point) AND the block's convexity row holds less than one unit of
	* structural lambda: the empty master's recomposition (every lambda 0, x = 0),
	* which DIP accepts as an incumbent under a `<= 1` stub before any column
	* exists. Every other point is a combination of the columns the blocks proposed
	* and is accepted. The first rejection per block is recorded
	* (solver.incumbent_not_proposed, naming the block).
	*/
	bool APPisUserFeasible(const double* x, const int numCols, const double tolZero) override;

	/**
	* The per-block reply mailboxes. Handed to pf_SubprobSolution_Listener so a validated
	* cost reply can be routed to the block waiting for it -- through the solver
	* manager's slot, which stores this pointer where the application is set up.
	*/
	std::shared_ptr<pf_ReplyTable> getReplyTable();

	/**
	* The pricing rounds this campaign ran: m_BatchRound, read
	* and never written. publishOverallResults() publishes it as the
	* envelope's `rounds`, on every exit -- the abort and CoinError overrides
	* included, where it is whatever rounds ran before the stop.
	*/
	unsigned long long batchRound() const { return m_BatchRound; }

	/**
	* The block DIP last asked solveRelaxed() about in this
	* batch round, or -1 when it has asked about none. DIP prices a block the
	* batch did not answer by calling solveRelaxed() and, when that declines,
	* falling straight through to its own local MIP for the SAME block
	* (DecompAlgo::solveRelaxed); so when that local solve throws, this names
	* the block it is pricing. Reset at each batch round so a block from an
	* earlier round is never named. Read by the master's CoinError handler.
	*/
	int lastRelaxedBlock() const { return m_LastRelaxedBlock; }


	void setRmpInitialized(bool rmpInitialized);

};

