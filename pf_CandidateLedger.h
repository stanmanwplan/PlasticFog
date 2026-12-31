//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_CandidateLedger.h -- the candidate's check, the exact re-ask, the budget's end and the window's bound.
// The point check at admission (record PF_POINT_ACCEPT), the exact re-ask (PF_REASK_EXACT) and the budget's end
// (PF_BUDGET_ENDS_NODE, PF_HELD_ROUND_STOP) are RULES of pf_Contract.h, and the window's bound (PF_WINDOW_BOUND) is a
// rule wherever the window exit is: no switch reads them (pf_Config.h's retired-names table names the switch each once
// had). Each is described below as it stands; where a description names a row or a number, it is the case that shows
// the rule at work.
//
//
//   THE POINT CHECK AT ADMISSION (a rule; record PF_POINT_ACCEPT) EVERY
//       candidate incumbent is checked BEFORE it becomes the incumbent, at the
//       one gate every DIP site that records an incumbent passes through
//       (pf_DecompApp::APPisUserFeasible()), so a refused point never enters
//       DIP's list, its record or its upper bound, and is never handed to ALPS:
//         - the CORE rows, each at 1e-9 x max(1, |its side|), and every column
//           bound at 1e-9 x max(1, |x_j|); integer columns at 1e-6 absolute
//           (DIP tolerates 1e-4);
//         - a LOCAL block (a true local block, or a leaf child, whose local
//           copy IS its model) against the block's own rows at
//           1e-9 x max(1, max|x_b|) over the block's part;
//         - a REMOTE block (a mid child) by the child's CONFIRMATION, the
//           candidate form below; an unanswered or declined confirmation is a
//           failure.
//       One column per block: when DIP's point fails but the selection's exact
//       point passes, the exact point is what is handed over. A candidate that
//       passes has its value recomputed from the point (c.x). A candidate that
//       fails is recorded `incumbent_refused` with its worst residual and
//       where, and the search continues; the campaign's bound is never lowered
//       to it, because true_lb is lowered only by what DIP's record and ALPS
//       hold. A candidate no better than the campaign's upper bound is not a
//       candidate: it is not recorded by DIP, and not checked.
//
//       THE CANDIDATE FORM OF CONFIRM. The plain CONFIRM reads the part as sent
//       (an absent column is 0), which on f4 -- where a parent holds a mid's
//       interface columns only -- always declines, and answers declined;unsound
//       where the child's children include mids. The candidate form
//       (pf.oracle.confirm_candidate=1) lets the child check its part against
//       its own model through what it knows: (1) when its children are all
//       leaves, the part as sent (f5's parents hold a mid's whole subtree);
//       (2) else the part must lie in the convex hull of the points this mid
//       itself replied with this submission (each one accepted under this
//       same rule at this mid, its own mid children confirming it), and the
//       completed point is put through this mid's own rows at the same
//       tolerance, integer columns at 1e-6.
//
//   PF_REASK_EXACT (a rule)    (A2) (i) A re-ask carries an exact-closure flag
//       (pf.reask.exact=1); the child's campaign for that request does not apply
//       the resolvable stop, files RedCostEpsilon at 1e-6 (the admission
//       threshold is what the stop covers for: without this the campaign
//       can only spend its budget), and runs to the EXACT_GAP rule or its
//       budget. (ii) If the child still answers inexact, the parent takes the
//       reply's valid bound into its Lagrangian bound (the honest mids' valid-bound feed),
//       counts the round as exact for the purpose of its resolvable stop -- its
//       gap holds the child's hidden gap, honestly -- and does not re-ask
//       the same request a third time. The re-ask loop stop (a rule) stays the
//       backstop and must never fire.
//
//   PF_BUDGET_ENDS_NODE (a rule)   (A3) When a budget or a window ended a campaign,
//       its held rounds end the node: DIP's TotalPriceItersLimit is filed at the
//       node's current price-call count (the lever the inner cap pulls), which
//       phaseUpdate() honours at a phase-II round whose master is feasible; if
//       the node is still running after two more held rounds -- phaseUpdate()
//       turns an INFEASIBLE master back to phase I before it reads any limit --
//       DIP's TimeLimit is filed at 0, which processNode() checks after every
//       round in any phase. The subclass then closes the node with its valid
//       bound. With it, 1000 held rounds at one node end the campaign (PF_HELD_ROUND_STOP, a rule).
//   PF_HELD_ROUND_STOP (a rule: 1000) the held-round detector, which names
//       the livelock: that many held rounds at one node end the campaign
//       with the named error protocol.held_rounds.
//
//   THE WINDOW'S BOUND (a rule; record PF_WINDOW_BOUND) A master keeps its best valid bound (the
//       running valid bound, read in phase II only: DIP's LB in phase I is a
//       bound on the phase-I objective) and the round it came from. A mid whose
//       window ended a campaign says so on the reply (`;cut=window`). At the
//       first round in which EVERY answered child is so cut -- nothing further
//       can come from below -- the master ends the campaign as a window ends
//       it; a root publishes time_limit/unproven with that bound and its best
//       point-checked incumbent, instead of racing inexact rounds to the cap.
//       The kept bound stands for any budget's end at a root. LAST RESORT, when
//       no phase-II round is ever exact and true_lb is absent: the LP over the
//       root's own core rows and local copies, a local copy being its block's
//       model or a relaxation of a whole subtree (a document whose stub is not a
//       relaxation would make this bound invalid: named in the report).
//
//   (A5) THE SUBMISSION GATE is no longer a switch of this file: it is the key
//       pf.gate.results_match_wait_s (pf_Config.h, default 60; 0 = the
//       compile-time probe and exit 6). The application's submission probe
//       waits up to that many seconds for every leg it counts, and names the
//       master (each master's results writer carries its service id in
//       USER_DATA, always). A master still unmatched past half the wait:
//       re-create the DataReader(s), then ask for its service to be restarted once;
//       else the named error transport.results_unmatched (exit 13).
//
//   `dual_only` (not a mode of pf.oracle.integer; never taken) At a placed coordinator an
//       INTEGER block gets no slice seeded (a fractional slice is not a column
//       of an integer block); the dual step still prices every child once at
//       u*, and the bound at u* is filed as always. The plan priced there ENTERS:
//       alpha*_b is raised by max(1, |alpha*_b|) in u*, since at the fused duals
//       the plan's rc - alpha is 0 (or above) and DIP would refuse it; L(u*) does
//       not read alpha. And that round never ends the node (over an unseeded master
//       it proves nothing): the next round is priced at the master's own duals,
//       DIP's phase override filed once by the algorithm subclass.
//---------------------------------------------------------------------------

#ifndef PF_CANDIDATE_LEDGER_H
#define PF_CANDIDATE_LEDGER_H

#include "pf_Oracle.h"   // the keys and the rules this header's readers stand on
#include "pf_Vocabulary.h"   // the words of a published answer
#include <cstdlib>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "pf_Contract.h"   // the point check, the exact re-ask and the budget's end are rules there, with their tolerances
#include "pf_EngineContract.h"   // the application contract over an engine's point: its state, proof word, per-constraint tolerance and TolZero rule

namespace pf_DebtsDetail
{
inline bool readFlag(const char* name)
{
    const char* const raw = std::getenv(name);
    return (raw != nullptr) && (std::string(raw) == "1");
}
inline long readCount(const char* name)
{
    const char* const raw = std::getenv(name);
    if (raw == nullptr || *raw == '\0') return 0L;
    char* end = nullptr;
    const long value = std::strtol(raw, &end, 10);
    return (end == raw || value <= 0L) ? 0L : value;
}
}  // namespace pf_DebtsDetail

/** `dual_only` is not a mode of pf.oracle.integer. */
inline bool pf_OracleIntegerDualOnly() { return false; }

/** True iff this header's settings line is written (the gate line). */
inline bool pf_DebtsAny()
{
    // the point check and the budget's end are rules, so the line is always printed
    return pf_ContractPointCheck() || pf_ContractReaskExact() || pf_ContractBudgetEndsNode()
        || pf_ContractHeldRoundStop() > 0L || pf_ContractWindowBound()
        || pf_OracleIntegerDualOnly();
}

/** The wire: two cmd_SOLVE options and one reply-token suffix. */
inline const char* const PF_CONFIRM_CANDIDATE_OPTION = "pf.oracle.confirm_candidate";
inline const char* const PF_REASK_EXACT_OPTION = "pf.reask.exact";

/** A1's verdict on one candidate point (memoised per campaign). */
struct pf_CandidateInfo
{
    bool ok = false;
    bool useExact = false;              // DIP's point failed; the one-column selection's exact point passed
    double value = 0.0;                 // c.x of the point accepted
    std::vector<double> exactX;         // the exact point, when useExact
    std::string kind;                   // one_column | fractional
    std::string where;                  // where the worst residual sat, or where it failed
    double residual = 0.0;              // the worst residual
    double tolerance = 0.0;             // the tolerance it is held to
    unsigned long basis = 0UL;          // what it is reached under: the count of copy-row armings and model regathers
    // the point it is reached on, each non-zero coordinate with the bits of its value: the memo is keyed by a hash of
    // these, and a verdict answers for this point only
    std::vector<std::pair<int, unsigned long long> > point;
};

/** A1's child side: one point this mid replied with: its whole point and what the reply carried (column, value). */
struct pf_LedgerEntry
{
    std::vector<std::pair<int, double> > full;
    std::vector<std::pair<int, double> > reply;
    bool seed = false;                  // a slice this mid CONFIRMED for its parent (the full point), not a reply
};

/** The ledger's cap, per mid per submission; the oldest goes first (counted). */
inline std::size_t pf_LedgerCap() { return 4096U; }

/** A5's test hook: PF_TEST_FAULT_RESULTS=<master>[:always]. */
inline unsigned long long pf_ResultsRepairTest(bool& always)
{
    always = false;
    const char* const raw = std::getenv("PF_TEST_FAULT_RESULTS");   // a TEST HOOK: inert unless set
    if (raw == nullptr || *raw == '\0') return 0ULL;
    const std::string v(raw);
    always = (v.find(":always") != std::string::npos);
    return std::strtoull(v.c_str(), nullptr, 10);
}

/** A5: the USER_DATA a master's results writer carries. */
inline const char* pf_ResultsMasterTag() { return "resultsmaster="; }

#endif  // PF_CANDIDATE_LEDGER_H
