//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_ContractSettings.h -- the rest of the correctness
// contract: its rules, each always in force, and the keys and test hooks
//
// that remain. pf_Config.h's retired-names table names the switch each rule
// once had; a key or a test hook is read ONCE per process into a
// function-local static.
//
// PART A -- THE HOLE AT THE ROOT.
//
//   NO LOCAL FALLBACK FOR A REMOTE BLOCK (a rule; record PF_REMOTE_NO_FALLBACK)
//       (A1) DIP's built-in IP fallback (DecompAlgo.cpp:6439,
//       `if ((!m_isColGenExact && nNewVars <= 0) || ...)`) NEVER prices a
//       REMOTE block, on any path. It prices the block on the parent's LOCAL
//       copy -- for a mid child a translation of a whole subtree -- and
//       isIPFeasible(), which knows only the core and the LOCAL models,
//       accepts what it finds (without the rule, every run that loses a mid ends its
//       root's ALPS `Optimal` on 3771 / 1953 / 1908 against optima of ~1.3e5).
//       Every round, whichever way it went (a decline, a timeout, a failed,
//       crashed or killed child, a teardown, an abort, an exhausted window, an
//       honest no-incumbent reply), every REMOTE block the round left without
//       a column is answered with a KEEP-ALIVE column DIP already holds (the honest
//       mids' mechanism: the last point a column is built from for that
//       block in this campaign, else the pool's first point), so
//       nNewVars > 0 and the fallback is not entered; the block is recorded
//       LOST for the round and the round is filed INEXACT (a lost child never
//       makes a round exact). With no keep-alive source the campaign ends with
//       a NAMED failure (an exception through dipSolver()'s path, the same one
//       solver.block_unbounded takes) -- never with the fallback's answer. Once
//       the campaign's abort flag is up, the campaign is ENDED at the next
//       node: every later round is answered from keep-alives and every
//       remaining ALPS node is closed with its bound recorded (reason
//       `budget`, kind `lost`), so DIP does not search on without its
//       children. Needs PlasticFog's ALPS subclasses.
//       (A2) THE INVARIANT, checked every round: every structural column a
//       master holds for a remote block is one PlasticFog built from a child's
//       point (a reply, a farmed or pooled point, a seed, or a keep-alive copy
//       of one). DIP's own content hash (DecompVar::getStrHash(), computed
//       from the column's support and values) of every DecompVar
//       buildVarForBlock() forms is kept per block; DIP's protected column list
//       (DecompAlgo::m_vars) is read through a PlasticFog subclass's
//       pointer-to-member and every remote column checked against it -- at
//       every round, at every incumbent ALPS is about to accept, and at the
//       campaign's end. Violations are counted per campaign; the count must
//       be 0.
//---------------------------------------------------------------------------

#ifndef PF_CONTRACT_SETTINGS_H
#define PF_CONTRACT_SETTINGS_H

#include "pf_Oracle.h"   // the keys and the rules this header's readers stand on
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <string>
#include <vector>

namespace pf_ContractDetail
{
inline bool readFlag(const char* name)
{
    const char* const raw = std::getenv(name);
    return (raw != nullptr) && (std::string(raw) == "1");
}
inline double readPositive(const char* name)
{
    const char* const raw = std::getenv(name);
    if (raw == nullptr) return 0.0;
    char* end = nullptr;
    const double value = std::strtod(raw, &end);
    if (end == raw || !(value > 0.0)) return 0.0;
    return value;
}
}  // namespace pf_ContractDetail

/**
* NO LOCAL FALLBACK FOR A REMOTE BLOCK: 1, the rule and its invariant, by rule (pf_Oracle.h). The `audit` mode (2: the
* invariant alone, DIP's fallback left on) is not reachable.
*/
inline int pf_RemoteNoFallbackMode() { return pf_OracleRemoteNoFallbackMode(); }

/** The rule itself (A1): mode 1. */
inline bool pf_RemoteNoFallbackEnabled() { return pf_RemoteNoFallbackMode() == 1; }

/** The invariant's checks and counts (A2): mode 1 or `audit`. */
inline bool pf_RemoteNoFallbackAudit() { return pf_RemoteNoFallbackMode() != 0; }

//---------------------------------------------------------------------------
// PART B -- AN HONEST END FOR EVERY RUN.
//
//   THE WINDOW EXIT (a rule; record PF_WINDOW_EXIT; it stands on the rule above -- the RMP
//       service refuses to start otherwise) When a master's wall WINDOW runs
//       out (the campaign window less its level's margin: a reply wait comes
//       back `window_exhausted`), the blocks it is waiting for are LOST for
//       the round (A1: a keep-alive, the round inexact) and the campaign ENDS
//       at the next round boundary exactly as an honest mid's budget ends it (kind
//       `window`: every later round answered from held columns, every
//       remaining node closed with its bound recorded in true_lb) -- instead of
//       the WindowExhausted outcome, which the policy always resolves to Abort
//       and which publishes nothing usable. AT THE ROOT the envelope is
//       `time_limit`: its incumbent, if any, put through PlasticFog's point
//       check (pf_VerifyDensePoint() over the root's own core rows) and
//       withheld if it fails, bestBound its valid true_lb, the gap from it, and
//       a diagnostic saying so when there is no bound. AT A MID the reply is
//       `inner_truncated` with its incumbent and bound, as a budget exit's is.
//   the root's budget rule   (B2) A ROOT time budget checked at round ends:
//       the run ends as the honest mids' root round budget ends it (kind
//       `root_seconds`; `iteration_limit`, valid bound) at the first round end
//       where the campaign's elapsed time plus the LONGEST root round seen so
//       far reaches <s> -- so the next round, were it as long as the longest,
//       would still end inside <s>. Sized from the window: <s> = the root's
//       window (the cap less the root's margin).
//   THE EVAL-FATHOM WITH ITS RECORD (a rule; record PF_EVAL_FATHOM; it stands on honest mids and
//       the inexact guard, whose rules carry the record's consequences)
//       The eval-fathom -- a node with nothing to branch on that is FULLY
//       PRICED OUT is FATHOMED rather than re-queued forever -- allowed ONLY
//       with the guard's record. "Fully priced out" is the guard's own record:
//       the node's last pricing round (at that node, phase II), after every
//       re-ask, has NO improving column -- and not DIP's
//       DecompStopGap, which DIP never resets between nodes, so it is not a
//       node's own reason: a node carrying a
//       stale 3 would be re-queued forever):
//       when the node's valid bound lies below the incumbent by more than the
//       fathom tolerance (or there is no incumbent) the closing is an
//       UNGUARDED decision, its valid bound enters true_lb, a root that made
//       one publishes `feasible`/`unproven` (`unknown` instead of
//       `infeasible`) and a mid that made one replies `inner_truncated`.
//---------------------------------------------------------------------------

/** THE WINDOW EXIT: a rule (pf_Oracle.h). */
inline bool pf_WindowExitEnabled() { return pf_OracleWindowExit(); }

/** THE EVAL-FATHOM WITH ITS RECORD: a rule (pf_Oracle.h). */
inline bool pf_EvalFathomRecordEnabled() { return pf_OracleEvalFathomRecord(); }

//---------------------------------------------------------------------------
// PART C -- THE ABSOLUTE STOP'S COMPANION (an integral node whose gap sits
// between the absolute stop and what DIP's admission threshold,
// RedCostEpsilon = 1e-4 per block, can resolve is re-queued forever; at the
// root the incumbent's own recomposition noise, 1.07e-5 absolute, sits above
// the 1e-6 root stop).
//
//   THE RESOLVABLE STOP (a rule; record PF_STOP_RESOLVABLE) A node with nothing to branch on whose LAST
//       pricing round (at that node) is EXACT and in which every block's best
//       column priced in (-RedCostEpsilon, 0] -- nothing the admission
//       threshold would let into the master -- MAY STOP: it is fathomed, its
//       valid bound enters true_lb (so a mid's honesty rule sees what it hides
//       and a root publishes it), and one record names the stop and its gap,
//       which is at most blocks x RedCostEpsilon.
//   PF_TEST_REDCOST_EPS=<e>     (C2) DIP's RedCostEpsilon filed at <e> at EVERY
//       master (the root and every mid campaign), so the admission threshold
//       falls with the stop. Each round records the columns admitted in the
//       band [-1e-4, -<e>) DIP's default would have refused (noise admissions).
//   THE EXACT INCUMBENT (a rule; record PF_EXACT_INCUMBENT; the ROOT) Before ALPS accepts a NEW
//       incumbent, its objective is recomputed from its COLUMN SELECTION: each
//       block's part of the recomposed point is matched to ONE column the
//       master holds (to 1e-6), and the value is that column's original cost
//       summed over blocks plus the master-only part (integer master-only
//       coordinates rounded); the point handed to ALPS is the selection itself.
//       The recomposition noise (as much as 1.07e-5 absolute) stops counting in
//       every gap measured against it. A point whose block parts are not all
//       single columns is handed over as DIP formed it, and recorded.
//   PF_TEST_ROOT_STOP_FLOOR=1   (C3', the fallback) The root's absolute stop
//       under the exact gap rule becomes max(1e-6, 1e-10 x |incumbent|),
//       declared in the tolerance the root names.
//---------------------------------------------------------------------------

inline bool pf_StopResolvableEnabled() { return pf_OracleStopResolvable(); }   // a rule (pf_Oracle.h)

/** PF_TEST_REDCOST_EPS=<e> (C2): 0 = DIP's own RedCostEpsilon. */
inline double pf_RedCostEps()
{
    static const double value = pf_ContractDetail::readPositive("PF_TEST_REDCOST_EPS");
    return value;
}

//---------------------------------------------------------------------------
// THE EXACT INCUMBENT'S MODE 2 (the rule's mode, record PF_EXACT_INCUMBENT;
// mode 1 is the recomputation alone).
//
//   Mode 2 keeps mode 1's recomputation (a root candidate's value from its
//   column selection, when every block's part is ONE column the master holds)
//   and adds two rules:
//   ONLY BEYOND NOISE: DIP's value is replaced only when the selection's value
//       differs from it by more than 1e-9 relative (the scoring tolerance,
//       |dip - exact| / max(1, |exact|)); otherwise the candidate is handed to
//       ALPS exactly as DIP formed it (a recomputation alone turns 5.0
//       into 5.0000000000020002 on 2e-12 of selection noise).
//   EVERYWHERE IT IS READ: when it does replace, DIP's OWN RECORD is replaced
//       too, through DIP's public calls alone (A0): getXhatIPFeas() returns the
//       record's list as a const vector of NON-const pointers, the record is
//       always an element of it, and DecompSolution's copy-assignment is
//       public -- so the element that IS the record is assigned ALPS's
//       incumbent (point and value). Every later read of DIP's record (the
//       campaign record and true_lb, the honest result, the lost record, the
//       terminal traces, DecompAuto's published point) then reads the
//       corrected incumbent. PlasticFog also keeps its OWN record of ALPS's
//       incumbent (the mirror, point and value); at the campaign end, should
//       DIP's record still differ from it, the lower of the two -- ALPS's --
//       is the one read and published.
//---------------------------------------------------------------------------

/** THE EXACT INCUMBENT: mode 2 (recomputed beyond noise, and replaced wherever it is read), by rule (pf_Oracle.h). */
inline int pf_ExactIncumbentMode() { return pf_OracleExactIncumbentMode(); }

/** The recomputation, in either mode. */
inline bool pf_ExactIncumbentEnabled() { return pf_ExactIncumbentMode() != 0; }

/** Mode 2's noise threshold: the scoring tolerance, relative. */
inline double pf_ExactIncumbentNoise() { return 1.0e-9; }

//---------------------------------------------------------------------------
// A PER-MID BUDGET THAT USES NOTHING FROM
// EARLIER RUNS. A call budget named per cell would be its own p90 from
// an earlier run, which no product can know. Both rules below keep the honest mids'
// re-ask doubling (a mid asked again with the same price vector doubles its
// budget, at most 2^the re-ask limit) and, like the honest mids' budgets, stand on
// honest mids and the inexact guard (both rules).
// Set, they REPLACE a named call budget.
//
//   (a named call budget, one document-wide default, is not a setting: no
//       value of the key names one.)
//   pf.oracle.mid_budget=adaptive    (B2) per mid, the budget of its
//       next campaign is clamp(2 x the median DIP price calls of its last 8
//       COMPLETED campaigns in THIS run, 16, 512), and 64 until it has 8. A
//       campaign is COMPLETED when it returned and nothing cut it short: no
//       budget, window or lost child ended it, its inner cap did not, and its
//       parent did not abandon it.
//   pf.oracle.mid_budget=adaptive, besides: A mid's SECONDS budget for a campaign is a
//       third of the wait its parent can still give it at that campaign's
//       start: pf_BoundReplyDeadline() -- the window arithmetic the root's budget rule reads
//       through waitBudget() -- at the PARENT's margin steps (this mid's level,
//       i.e. its own steps less one): min(the reply limit, the window less the
//       parent's margins less the campaign clock's elapsed time). The reply
//       limit is the document's per-binding replyTimeoutSeconds as this mid's
//       own module declares it (else PF_SUBPROB_REPLY_TIMEOUT_SECONDS).
//---------------------------------------------------------------------------

/** A mid's CALL budget: 2 = adaptive where pf.oracle.mid_budget says so (auto: at an integer node; pf_Oracle.h), else 0 =
 *  none (the window arm). The `fixed` mode (1) is not reachable. */
inline int pf_MidBudgetCallsAutoMode() { return pf_OracleMidBudgetAdaptive() ? 2 : 0; }

/** The `fixed` mode's count: none. */
inline long pf_MidBudgetCallsAutoFixed() { return 0L; }

/** A mid's SECONDS budget is always derived, by rule: a third of the wait its parent can still give it (the adaptive
 *  arm), or the campaign's window itself (the window arm); the manager files it at each campaign's start. */
inline bool pf_MidBudgetSAutoEnabled() { return true; }

/** Either derived budget. */
inline bool pf_MidBudgetAutoAny()
{
    return pf_MidBudgetCallsAutoMode() != 0 || pf_MidBudgetSAutoEnabled();
}

//---------------------------------------------------------------------------
// AN `error` THAT CARRIES ITS BOUND.
//
//   PF_ERROR_BOUND (a rule)   A ROOT keeps, in PlasticFog's own state and updated
//       at the end of EVERY pricing round: its RUNNING VALID BOUND -- the
//       true_lb arithmetic over closed and open nodes: the minimum of the
//       closed nodes' recorded bounds (the subclass's true_lb so far), the
//       incumbent, the best OPEN node's bound in ALPS's pool, and the bound of
//       the node in process (its inherited bound, or DIP's own bound for it if
//       higher -- the bound a budget-closed node is recorded with) -- and its
//       best POINT-CHECKED incumbent (ALPS's incumbent, put through
//       pf_VerifyDensePoint() over the root's core rows when it changes).
//       When a NAMED failure ends the run -- anything the missing-subproblem
//       policy aborts on (a mid's DIP exception, a killed child), a remote
//       block lost with no keep-alive source, the root's own COIN-OR exception
//       -- the `error` envelope carries them: bestBound = the running valid
//       bound, objectiveValue and primalValues = the incumbent ONLY if it
//       passed the point check, the gap from the two, and one diagnostic that
//       names both and says neither is a proof. The status stays `error`.
//       A block proved UNBOUNDED is not covered (a finite bound would be false).
//---------------------------------------------------------------------------

/** AN `error` CARRIES ITS BOUND: a rule (pf_Oracle.h). */
inline bool pf_ErrorBoundEnabled() { return pf_OracleErrorBound(); }

/** B2's constants: the history it reads, the default until it is full, the clamp. */
inline std::size_t pf_AdaptiveHistory() { return 8U; }
inline long pf_AdaptiveDefault() { return 64L; }
inline long pf_AdaptiveFloor() { return 16L; }
inline long pf_AdaptiveCeiling() { return 512L; }

/** B2: clamp(2 x median, 16, 512) over \p calls (the last 8 completed
 *  campaigns, any order); the default when fewer than 8. \p median gets the
 *  median read (the mean of the two middle values; -1 when unread). */
template <typename Container>
inline long pf_AdaptiveBudget(const Container& calls, double& median)
{
    median = -1.0;
    if (calls.size() < pf_AdaptiveHistory()) return pf_AdaptiveDefault();
    std::vector<long> sorted(calls.begin(), calls.end());
    std::sort(sorted.begin(), sorted.end());
    const std::size_t m = sorted.size();
    median = (m % 2U == 1U) ? static_cast<double>(sorted[m / 2U])
                            : 0.5 * static_cast<double>(sorted[m / 2U - 1U] + sorted[m / 2U]);
    long budget = static_cast<long>(std::ceil(2.0 * median));
    if (budget < pf_AdaptiveFloor()) budget = pf_AdaptiveFloor();
    if (budget > pf_AdaptiveCeiling()) budget = pf_AdaptiveCeiling();
    return budget;
}

inline bool pf_RootStopFloorEnabled()
{
    static const bool enabled = pf_ContractDetail::readFlag("PF_TEST_ROOT_STOP_FLOOR");
    return enabled;
}

//---------------------------------------------------------------------------
// PART D -- WARM MIDS ON INTEGER LEAVES (without them the pool fills, 512 per block,
// and is re-seeded whole into every campaign; DIP's column compression
// discards most of it and phase I returns; twice DIP threw "Recomposed solution
// is not feasible" inside a warm mid, DecompAlgoPC.cpp:654, solveMasterAsMIP();
// WARM's int_s3 answers sat 1.8e-4 below the optimum).
//
//   pf.oracle.mid_warm_topk=<k>  At each warm campaign's start the mid's
//       pool is re-priced against THIS campaign's injected objective (each
//       point's original cost, which buildVarForBlock() computes from it) and
//       only the k best per block are seeded (ties: the canonical order);
//       every other pooled point stays in the pool, offerable as before.
//   pf.oracle.mid_compress=<0|1>     (D2) DIP's CompressColumns filed explicitly
//       at every MID campaign (DIP's default is 1).
//   PF_TEST_MID_MASTER_AS_MIP=<0|1> (D3) DIP's SolveMasterAsMip filed explicitly
//       at every MID campaign (DIP's default is 1) -- a parameter, not a patch.
//   PF_TEST_POINT_TRACE=1           (D4) THE DIAGNOSIS. (i) A DIP exception
//       thrown from a node's processing is caught in the ALPS subclass's
//       process(), diagnosed and RE-THROWN unchanged: every structural column
//       the master holds is tested, as a block part, against its block's LOCAL
//       model (DecompSubModel::isPointFeasible(), DIP's tolerances), and the
//       master LP's recomposed point against the core and every LOCAL model;
//       one record names the refusing test, the model and its most-violated
//       row (pf_WorstRow()). (ii) At the ROOT, every new incumbent's
//       objective is compared with its column selection's (part C3's
//       recomputation, log only) and with its integer-rounded point, which
//       names the noise that shifts it. (iii) The node-close diagnosis of a
//       node with nothing to branch on (part E).
//---------------------------------------------------------------------------

/** The key pf.oracle.mid_warm_topk (pf_Oracle.h), default 4: 0 = every pooled point. */
inline long pf_WarmTopK() { return pf_OracleMidWarmTopK(); }

/** A 0/1 switch whose ABSENCE is distinct from 0: -1 = unset. */
inline int pf_ContractTriState(const char* name)
{
    const char* const raw = std::getenv(name);
    if (raw == nullptr) return -1;
    const std::string v(raw);
    if (v == "0") return 0;
    if (v == "1") return 1;
    return -1;
}

/** The key pf.oracle.mid_compress (pf_Oracle.h): 0 or 1 as filed at a mid, -1 = DIP's own (auto at an LP node). */
inline int pf_MidCompress() { return pf_OracleMidCompress(); }

/** PF_TEST_MID_MASTER_AS_MIP=<0|1> (D3): -1 = DIP's own. */
inline int pf_MidMasterAsMip()
{
    static const int v = pf_ContractTriState("PF_TEST_MID_MASTER_AS_MIP");
    return v;
}

/** PF_TEST_POINT_TRACE=1 (D4, and part E's diagnosis). */
inline bool pf_PointDiagOn()
{
    static const bool enabled = pf_ContractDetail::readFlag("PF_TEST_POINT_TRACE");
    return enabled;
}

// A2's reader of DIP's protected column list (pf_AlgoPeek) lives in
// pf_DecompApp.cpp, the one unit that uses it, so this header stays free of
// DIP's headers.

#endif  // PF_CONTRACT_SETTINGS_H
