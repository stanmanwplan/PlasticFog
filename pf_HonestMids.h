//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_HonestMids.h -- HONEST MIDS, THE GUARD, THE
// RE-ASK AND BUDGETS, each behind its own switch, default off.
//
// HONEST MIDS AND THE INEXACT GUARD ARE RULES (pf_Config.h's retired-names table names their old switches); every key is read ONCE per
// process into a function-local static; with all of them unset no code path
// below is entered and no record below is written.
//
//   PF_HONEST_MID (a rule)     (C1) A mid files `proven` ONLY when its own records
//                           prove it: hidden = incumbent - true_lb <= 1e-5
//                           (one tenth of the parent's admission threshold, in
//                           the mid's objective units, which ARE the parent's
//                           reduced-cost units), no unguarded decision in its
//                           campaign and no budget ended it; otherwise it files
//                           `inner_truncated`. EVERY mid reply carries its
//                           true_lb beside the token (below). A mid with no
//                           incumbent replies `inner_truncated` with NO column
//                           and its bound, and the parent keeps that block out
//                           of DIP's built-in IP fallback (a keep-alive column,
//                           pf_DecompApp.cpp). Needs PlasticFog's ALPS subclasses.
//   PF_INEXACT_GUARD (a rule)  (C2) At every parent: re-ask, inside the same
//                           pricing call, the blocks whose replies were not
//                           `proven` when a round is inexact and no column
//                           improves (up to the re-ask limit, default 3); if
//                           still inexact, feed DIP a VALID Lagrangian bound
//                           (each inexact block's reported bound in place of
//                           its column's reduced cost) through the public
//                           DecompAlgo::setObjBound(); and record every
//                           UNGUARDED decision (a node closed after an inexact
//                           round without a valid bound that closes it) from
//                           PlasticFog's subclass of process(). A run with any such
//                           decision does not publish `proven` (status
//                           `feasible`, proofStatus `unproven`), and their valid
//                           bounds enter true_lb. Needs PlasticFog's ALPS subclasses.
//   a named call budget, pf.oracle.mid_budget=<s>, pf.oracle.root_round_budget=<n>
//                           (C3) Budgets. Both mid budgets require HONEST and
//                           GUARD (the RMP service refuses otherwise). A
//                           budgeted campaign ends at the next round boundary:
//                           the round that reaches the budget is priced, every
//                           later round of the current node is answered from
//                           columns DIP already holds (no request is sent),
//                           and every remaining ALPS node is closed with its
//                           bound recorded in true_lb (reason `budget`). It
//                           does NOT file ALPS nodeLimit = 0. A mid re-asked
//                           with the SAME price vector it is just asked
//                           doubles its budget (the re-ask is recognised by the
//                           vector itself, so it needs nothing on the wire).
//
// THE BOUND ON THE WIRE -- the smallest door, no IDL change:
// the reply token already travels on retCode.value; an honest mid
// appends `;lb=<17 significant digits>` to it. A conditional bound also carries
// `;contract=shipped_models`, which the parent's proof-word reader records and
// removes before the bound is split, so an inexact word remains inexact.
//---------------------------------------------------------------------------

#ifndef PF_HONEST_MIDS_H
#define PF_HONEST_MIDS_H

#include "pf_Oracle.h"   // the keys and the rules this header's readers stand on
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

#include "pf_CandidateLedger.h"

namespace pf_HonestDetail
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
}  // namespace pf_HonestDetail

/** HONEST MIDS: a rule (pf_Oracle.h). */
inline bool pf_HonestMidEnabled() { return pf_OracleHonestMid(); }

/** THE GUARD over inexact rounds: a rule (pf_Oracle.h). */
inline bool pf_InexactGuardEnabled() { return pf_OracleInexactGuard(); }

/** The re-ask limit: 3, by rule (pf_Oracle.h). */
inline int pf_ReaskLimit() { return pf_OracleReaskLimit(); }

/** A named call budget is not a setting: 0 (pf.oracle.mid_budget derives one where it is adaptive). */
inline long pf_MidBudgetCalls() { return 0L; }

/** A named seconds budget is not a setting: 0; a mid's seconds budget is always derived (pf.oracle.mid_budget: the manager files it). */
inline double pf_MidBudgetSeconds() { return 0.0; }

/** The key pf.oracle.root_round_budget (pf_Oracle.h): pricing rounds at the root; 0 = none. */
inline long pf_RootRoundBudget() { return pf_OracleRootRoundBudget(); }

/** True iff any part C switch is set (the reply token may carry a bound). */
inline bool pf_HonestAny()
{
    return pf_HonestMidEnabled() || pf_InexactGuardEnabled();
}

/** The one tolerance an honest mid certifies itself to: 1e-5 (C1). */
inline double pf_HonestTolerance() { return 1.0e-5; }

/** The suffix that carries a mid's bound beside its token. */
inline const char* pf_HonestBoundTag() { return ";lb="; }

/** `token;lb=<v>` -- or the bare token when the bound is not finite. */
inline std::string pf_HonestTokenWithBound(const std::string& token, const double bound)
{
    if (!std::isfinite(bound) || std::fabs(bound) >= 1.0e+30) return token;
    char buffer[48];
    std::snprintf(buffer, sizeof(buffer), "%.17g", bound);
    return token + pf_HonestBoundTag() + buffer;
}

/**
* Splits `token;lb=<v>` in place: \p token keeps the bare word, \p bound the
* value. Returns true iff a bound the writer could have written is present: a
* finite number below 1e30 in magnitude with nothing after it (the writer sends
* the bare token otherwise). A token with no suffix is left untouched -- every
* leaf, every non-honest mid; a suffix that is not such a number leaves the bare
* word and no bound.
*/
inline bool pf_HonestSplitToken(std::string& token, double& bound)
{
    const std::string::size_type at = token.find(pf_HonestBoundTag());
    if (at == std::string::npos) return false;
    const std::string value = token.substr(at + std::string(pf_HonestBoundTag()).size());
    token = token.substr(0, at);
    char* end = nullptr;
    const double parsed = std::strtod(value.c_str(), &end);
    if (end == value.c_str() || *end != '\0') return false;
    if (!std::isfinite(parsed) || std::fabs(parsed) >= 1.0e+30) return false;
    bound = parsed;
    return true;
}

/**
* THE PER-ROUND STATE a parent's app keeps for its ALPS subclass: what its LAST
* pricing round is (which DIP node, exact or not after any re-ask, phase I or
* II, which blocks stayed inexact, the valid bound if one is formed), and the
* campaign's budget state. Owned by pf_DecompApp; read by pf_AlpsDecompTreeNode
* through the pointer DecompAuto() hands pf_AlpsDecompModel.
*/
struct pf_GuardState
{
    long long lastRound = -1;            // the app's batch round
    long long lastRoundNode = -1;        // DIP's node index during that round
    bool lastRoundExact = true;
    bool lastRoundPhase1 = false;
    // whether ANY column of the last round improved
    // (value - alpha_b < -RedCostEpsilon) after every re-ask -- the guard's own
    // reading of "this node is fully priced out" for the eval-fathom record.
    bool lastRoundImproving = true;
    std::string lastInexactBlocks;       // "b:token,..." of the blocks left inexact
    double lastValidBound = -std::numeric_limits<double>::infinity();
    double lastPhase1Bound = -std::numeric_limits<double>::infinity();   // the last phase-I round's bound from lower endpoints
    // A child's model moved after nodes of this search had been closed or queued on bounds priced over the model it
    // held before: the search's bound is withheld to the campaign's end (pf_PricingRules.h).
    bool searchBoundWithheld = false;
    bool budgetHit = false;              // a budget ended this campaign
    std::string budgetKind;              // calls | seconds | root_rounds
    long long budgetHitRound = -1;
    // pf_ContractSettings.h, no fallback for a remote block: the campaign
    // is ENDED because a remote child is lost (its abort flag is up): every
    // remaining node is closed with its bound recorded, as a budget closes
    // them, but this is not a budget and the root does not publish
    // iteration_limit for it.
    bool lostEnd = false;
    std::string lostCause;
    long long lostRound = -1;
    // the app's column-invariant check, called by the ALPS
    // subclass before it accepts an incumbent; returns the violations found.
    // Empty with the switch unset.
    std::function<long(const char*)> columnScan;
    // PF_STOP_RESOLVABLE: the LAST round's resolvability,
    // written by the app at the end of every round.
    long long c1Node = -1;
    long long c1Round = -1;
    bool c1Exact = false;         // the round is filed exact (Optimal)
    bool c1Resolvable = false;    // every block's best column priced above -eps
    double c1MinRcSum = 0.0;      // sum_b min(0, best rc_b - alpha_b)
    double c1WorstRc = 0.0;       // the most negative block value
    double c1Eps = 0.0;
    int c1Blocks = 0;
    // PF_EXACT_INCUMBENT: the app's recomputation of a
    // candidate incumbent from its column selection. Empty unless set.
    std::function<bool(const double* x, int n, double& exactValue,
                       std::vector<double>& exactX, std::string& detail)> exactIncumbent;
    // PF_TEST_POINT_TRACE: the app's diagnosis of a DIP exception
    // thrown from a node: the master's columns against their blocks' LOCAL
    // models, and the master LP's recomposed point. Empty unless set.
    std::function<std::string(const char* what)> throwDiag;
    // pf_CandidateLedger.h, PF_POINT_ACCEPT (a rule): the app's check of a
    // candidate incumbent, memoised; empty unless set. `door` names the caller.
    std::function<const pf_CandidateInfo&(const double* x, int n, const char* door)> candidateCheck;
    // PF_REASK_EXACT: this campaign answers a re-ask: no resolvable stop.
    bool exactClosure = false;
    // The exact re-ask, rule (ii): the last round's inexact replies had their valid bounds taken: nothing more can be asked
    // of those children, so even an exact-closure campaign may stop there (its gap holds theirs, honestly).
    bool c1BoundTaken = false;
    // pf_OracleMip.h: the node a round-0 proof ended; the node PF_STOP_TOL ended.
    long long roundZeroNode = -1;
    long long stopTolNode = -1;
    // pf_WindowBound.h; PF_TERMINAL_CLAIM (a rule), extended: the ALPS subclass tells the app a node it processed
    // has CLOSED (fathomed or branched), with the master's value and the node's own bound as processNode() left them.
    // Empty unless the switch is set.
    std::function<void(long long node, bool phase2, double masterObj, double nodeBound, const char* how)> nodeClose;
};

/**
* PF_ERROR_BOUND, pf_ContractSettings.h: what a
* ROOT holds, refreshed at the end of every pricing round, for an `error`
* envelope to carry should a named failure end the run: the running valid bound
* and the best point-checked incumbent (its value, and its point as the
* published primal would name it). Owned by pf_DecompApp; filled through the
* source DecompAuto() installs (the ALPS subclass's pfRunningUpdate()).
*/
struct pf_ErrorBoundState
{
    bool boundValid = false;                        // a finite running bound exists
    double bound = -std::numeric_limits<double>::infinity();
    long long boundRound = -1;                      // the app round it is refreshed at
    long long boundNode = -1;                       // the node in process then
    double boundTrueLB = std::numeric_limits<double>::infinity();      // its parts
    double boundBestOpen = std::numeric_limits<double>::infinity();
    double boundCurrentNode = -std::numeric_limits<double>::infinity();
    double boundIncumbent = std::numeric_limits<double>::infinity();
    bool haveIncumbent = false;                     // a point-checked incumbent exists
    double incumbentValue = std::numeric_limits<double>::infinity();
    std::vector<std::pair<std::string, double> > incumbentNamed;      // its non-zero coordinates
    long long incumbentRound = -1;
    double lastCheckedValue = std::numeric_limits<double>::infinity(); // the last incumbent checked
    long pointChecks = 0;
    long pointCheckFailures = 0;
    std::string lastCheckReason;
};

/**
* What a campaign's own records concluded, filed on the app by DecompAuto()
* once ALPS has returned, and read by the mid's reply and the root's envelope.
*/
struct pf_HonestResult
{
    bool valid = false;
    double trueLB = std::numeric_limits<double>::infinity();
    double incumbent = std::numeric_limits<double>::infinity();
    double hidden = 0.0;
    long unguarded = 0;
    bool budgetHit = false;
    long pointRefused = 0;
    bool standIn = false;    // a remote block is priced on this master's own copy of it: the search's bound is that document's
};

#endif  // PF_HONEST_MIDS_H
