//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_RootExact.h -- the integer contract closed on one tree. Every behaviour sits behind its own
// switch of its own once; each is a rule or a key of pf_Config.h (its retired-names table names the switch).
//
//   THE REFUTATION GUARD (a rule; record PF_BOUND_REFUTES; without it `x_lp_lie_cap` publishes `optimal`/`proven`
//       2561.557223335299, 12.23 below the true optimum, while the root's own dual step holds L(u*) = 2573.4033771814529
//       from the children's exact prices of their true models, 11.85 ABOVE the incumbent the lie made.) Two halves.
//       (a) The override stop guard reads the ABSOLUTE gap: `withinTol` is |master - L(u)| / max(1, |master|) <= 1e-6.
//           A master below L(u) beyond the tolerance is a contradiction, not a closed node: the round at u* that
//           admitted nothing does not end the node, and the next round is priced at the master's own duals.
//       (b) A VALID bound above a candidate incumbent by more than the stop tolerance (1e-6 x max(1, |candidate|))
//           REFUTES the candidate. "Valid" is a bound formed from the children's own exact prices: the dual step's
//           L(u*) (pf_DecompApp::solveRelaxedAllRound(), formed=1) or the trust record's L(u*) at a fused-MIP node
//           (oracleSeed(), bound_lagrangian), and the window's gathered relaxation only where a probe ran at that
//           LP and every child agreed (A5's second half); never DIP's own master bound.
//           - at the candidate door (checkCandidate(), every DIP incumbent site and the node-close rule): the
//             candidate is refused as a refused point is, nothing is asked of a child for it;
//           - an incumbent the node in process ALREADY holds when the bound is formed (DIP offers a node's initial
//             master point before its first pricing round, DecompAlgo.cpp:1700-1769, so a seeded lie is the incumbent
//             before the round at u* forms L(u*)) is taken back: out of DIP's list, its record and its upper bound
//             (pf_DecompAlgoPC::phaseUpdate()), before DIP's own "lower bound meets the upper bound" test
//             (DecompAlgo.cpp:1857-1870) reads the contradiction as a node that cannot improve;
//           - at the publish, a root whose envelope would still carry an objective below such a bound publishes
//             `unknown` with that bound instead (the last door; the unknown-carries-its-bound rule carries it).
//           Pricing goes on at the master's duals; if nothing else is found the node closes on a refused point
//           (the node-close rule), the end is `unknown`, and the unknown-carries-its-bound rule publishes the valid bound.
//       Records: PF_BOUND_REFUTES event=bound_noted | candidate_refuted | incumbent_taken_back | published_refuted;
//       `where=refuted_by=bound:<value>;source=<source>` on the PF_POINT_ACCEPT event=incumbent_refused line;
//       `within_tol_test=abs` on the guard's record; the envelope's diagnostic `bound_refutes: ...` with the counts.
//
//   THE STATUS WORD OBEYS THE GAP (a rule; record PF_STATUS_OBEYS_GAP; without it `r_mipm_easy64` is `optimal`/`proven` 5764.99999 over the
//       bound 5758.00000000003, `r_mipah_edge64` the same shape at 3.8e-6.) At the publish (publishOverallResults()), an
//       envelope that would read `optimal` while its objective lies above its own bestBound -- the search's true_lb under
//       the true-bound rule -- by more than 1e-6 x max(1, |objective|) is published `feasible` (proofStatus `unproven`),
//       the bound kept. Never the other way: no status is raised. The refused-close rule (PF_REFUSED_GAP_UNPROVEN) is the same rule
//       where a point is refused; this one asks no cause.
//       Records: PF_STATUS_OBEYS_GAP event=proof_withheld; the envelope's diagnostic `status_by=gap; gap=...`.
//
//   THE LEDGER'S LEAST DEVIATION (a rule; record PF_LEDGER_LEAST_DEVIATION; without it the hull ledger refuses a master's
//       point at the optimum's own value, `why=not_in_replied_hull;row=eligible=29`, 7 times on `r_mipm_easy64`, though DIP
//       called it IP-feasible with clean core and block rows.) THE CAUSE, read with PF_TEST_LEDGER_TRACE on that row: the part
//       IS in the hull of the mid's own replies -- a mix of two of them at 1/3 and 2/3, least max-deviation 0 to 4e-8 on
//       any column against the ledger's tolerance 5.8e-7 -- and the ledger's small CLP, posed as a FEASIBILITY problem
//       (objective zero, ranged rows 1.2e-6 wide, primal tolerance 1e-9, entries to 581), is not proven optimal, which the
//       a plain reading takes for "not in the hull". The mid's children are leaves (`route=leaf_children`), so the recursive route
//       does not exist there, and the recursion needs the completed point this LP fails to give: a recursing ledger
//       is not what the cause calls for and is not built. What is: where that LP is not proven
//       optimal, the hull is read by its LEAST MAX-DEVIATION mix over the same eligible entries (min t, |sum mu y - part|
//       <= t on every column, sum mu = 1; always feasible, so the solver's verdict decides nothing), and the part is in
//       the hull when t is within the SAME tolerance. The completed point then goes through the mid's own strict check
//       and, under pf.oracle.confirm_route=auto, down to its mid children, exactly as a mix the first LP found.
//       Records: PF_LEDGER_LEAST_DEVIATION event=hull_recovered | hull_declined; `how=hull;k=<n>;least_dev` on the
//       mid's confirm_check line and in the reply token.
//
//   PF_TEST_LEDGER_TRACE=1   (a test hook, records only) When the hull ledger declines a candidate's part (`not_in_replied_hull`),
//       the mid says why in numbers: how the part sits at its columns' bounds, how many ledger entries the bound filter
//       dropped and on which kind of column, and the least max-deviation mix over the eligible entries and over every
//       entry whose integer columns agree with the part; the parent says how many columns of the block the master mixes
//       and how small its smallest weight is. Records: PF_TEST_LEDGER_TRACE event=decline (the mid) | root_candidate.
//
//   pf.oracle.root_exact=on   (THE ROOT PRICED TO ITS END, the key's default: DIP's tail-off ends
//       node 0 of a root early -- by round 6 under a seeded root, and at round 25 in one MIP-MIDS run of three with no
//       seed and no incumbent -- and the published bound is then whatever the tree has not got past: 395849 to 409279
//       where a root priced to its end holds 414127 within 1e-6.) The exact node's whole effect at the root -- DIP's
//       MasterGapLimit = 1e-12 and TailoffLength = 2000000000 (tail-off disabled at its history-size guard), filed for
//       the root's algorithm in DecompAuto() and so in force at every node of the root's search -- applied at the ROOT of
//       every campaign whose oracle placement is not `none` (pf.oracle.placement=all, where the root itself is placed, seeded
//       by the fused MIP's point or not; and =mids|frontier, where the root is not placed and its children are: an
//       early end without a seed comes on exactly that root). Nothing is filed at a mid, and nothing under
//       pf.oracle.placement=none.
//       Record: PF_ROOT_EXACT filed MasterGapLimit=1e-12 TailoffLength=2000000000 ... (the root's stream).
//
//   pf.oracle.mip_s_mid=<s>   (THE CAPS APART: one pf.oracle.mip_s would serve the root and
//       the mids.) The fused MIP's time cap at a MID, read where a mid reads the cap (oracleSeed()'s one call
//       site, and the probe's shipped-side MIP when a mid runs it); default: the value of pf.oracle.mip_s, so
//       unset it changes nothing. The root keeps pf.oracle.mip_s. The `cap_s=` field of a node's own mip record is
//       the cap that node ran under.
//
//   pf.oracle.root_budget_guard_s=<s>   (without it, on `v3_mipm_hard64c164`, the root's budget at W - 240 fires in
//       the round in which mid 1058's window, margin 240 s, also closes; the run ends `error` with a valid bound.) The
//       root's stop rule, `elapsed + longest root round >= budget` at a round's end (solveRelaxedAll()), becomes
//       `elapsed + max(longest root round, guard) >= budget`: the root's last round ends at least the guard before the
//       budget, and so before a mid's window that closes at the budget. Default 0 = the stop rule alone, to the letter.
//       Records: `guard_s=` and `slack_s=` on PF_ROOT_BUDGET event=check and event=budget_hit, only when set.
//
//   the window bound's wording rule   (THE HONEST END'S WORD; without it `x_t_lp_tighten` records
//       an INVALID BOUND 2574.7879925660686, 1 above the truth, `valid_by=construction` where no probe ran.) Where
//       the window's gathered relaxation is published (source=gathered_relaxation) and no probe ran at that LP,
//       the published record reads `valid_if=shipped_models` and `valid_by=-`, and the envelope's note says the bound
//       is a relaxation of the document IF the models the children shipped are their own. The number is unchanged.
//
//   THE WINDOW'S PROBE (a rule where pf.contract.model_probe is on; record PF_WINDOW_PROBE) Where the window's gathered relaxation is about to
//       be published (windowBoundChoose()), its LP is solved once more with its duals kept, those duals are taken as
//       u* (dualStepPrepare(), as at a seed), every child is sent the plan path's exact price request at them, and each MID
//       child's exact minimum is compared with the minimum of the model it shipped, as the model probe compares (the same
//       tolerance, pf.contract.model_probe_tol). Every mid child agreeing: the gathered bound is published as before, recorded
//       `valid_by=construction` with `window_probe=<k>/<k>_agree_at_window_duals`. A mismatch: the gathered bound is NOT
//       published; in its place goes L(u*) from the children's own exact prices where every block's price is exact
//       (`source=window_lagrangian valid_by=children_exact_prices`: valid for any multipliers whatever is shipped), or
//       no bound where it is not formed. Where a price is lost or the window is spent nothing is said of the models:
//       the first half's wording stands.
//       LIKE WITH LIKE (what the row a5p_t_int_clean needs): the gather ships a model's integer marks only
//       under pf.oracle.integer, so on an integer block whose shipped model has none the comparison is ONE-SIDED:
//       the shipped LP minimum may lie below the child's exact (integer) minimum, never above it. Such a probe
//       contradicts nothing and vouches for nothing: the gathered bound is published as before under the first
//       half's wording, `window_probe=<k>/<k>_none_above_at_window_duals;one_sided=<n>;lp_below_integer=<m>`.
//       Records: PF_WINDOW_PROBE event=compare (per mid child) | probed; `window_probe=` on the published record.
//
//   THE PROBE BEFORE THE SEED (a rule; record PF_PROBE_FIRST; under the dual step a mismatching
//       child's SEEDED slice would not be re-checked; `x_lp_lie` would end `unknown` with a valid bound where a mip node takes the
//       plan back at the seed and ends correct.) At a node whose dual step is armed and that holds no fused-MIP point
//       (an LP node), with pf.contract.model_probe=on: before any slice is sent for confirmation every MID child is priced
//       once, exactly, at the fused LP's own duals u* (the plan path's request, as the trust record's), and the model probe compares
//       that price with the minimum of the model the child shipped. A mismatch arms that child's copy rows (the copy-row rule's
//       third ground) BEFORE its slice is confirmed, so the slice door refuses a slice that violates one whatever the
//       child answers, and nothing of a caught child is seeded. The dual step's own round then finds the comparison
//       done. Cost: one price exchange per mid child per campaign.
//       Records: PF_PROBE_FIRST event=probed; `where=probe_first` on the probe's own lines.
//
// The gate line `PF_INTEGER_SETTINGS gate ...` is printed once per RMP service when any switch of this header is set.
//---------------------------------------------------------------------------

#ifndef PF_ROOT_EXACT_H
#define PF_ROOT_EXACT_H

#include "pf_Oracle.h"   // the keys and the rules this header's readers stand on
#include <cstdlib>
#include <sstream>
#include <string>

#include "pf_ConfirmRoute.h"   // pf_ConfirmRouteDetail::flag, pf_ContractStopTol()
#include "pf_OracleMip.h"   // A4: pf.oracle.mip_s and its reader

/** PF_TEST_LEDGER_TRACE=1 (A2, records only): a hull-ledger decline says why in numbers. */
inline bool pf_LedgerDiag()
{
    static const bool on = pf_ConfirmRouteDetail::flag("PF_TEST_LEDGER_TRACE");
    return on;
}

/** THE ROOT PRICED TO ITS END: the key pf.oracle.root_exact (pf_Oracle.h), default on; true under on and under node0. */
inline bool pf_RootExact() { return pf_OracleRootExact(); }


/** The key pf.oracle.root_budget_guard_s (pf_Oracle.h), default 60: the least slack the root's stop rule leaves before its budget. */
inline double pf_RootBudgetGuardSeconds() { return pf_OracleRootBudgetGuardSeconds(); }

/** True iff this header's settings line is written (the gate line). */
inline bool pf_IntegerSettingsWritten()
{
    return pf_ContractBoundRefutes() || pf_ContractStatusObeysGap() || pf_ContractLedgerLeastDeviation() || pf_LedgerDiag()
        || pf_RootExact() || pf_OracleMipSecondsMidSet() || pf_RootBudgetGuardSeconds() > 0.0
        || pf_ContractWindowProbe() || pf_ContractWindowWording() || pf_ContractProbeFirst();
}

/** The gate line's fields, one per switch. */
inline std::string pf_IntegerSettingsText()
{
    std::ostringstream g;
    g << "bound_refutes=" << (pf_ContractBoundRefutes() ? 1 : 0)
      << " status_obeys_gap=" << (pf_ContractStatusObeysGap() ? 1 : 0)
      << " ledger_least_deviation=" << (pf_ContractLedgerLeastDeviation() ? 1 : 0)
      << " ledger_diag=" << (pf_LedgerDiag() ? 1 : 0)
      << " root_exact=" << (pf_RootExact() ? 1 : 0)
      << " oracle_mip_s=" << pf_OracleMipSeconds() << " oracle_mip_s_mid=" << pf_OracleMipSecondsMid()
      << " oracle_mip_s_mid_set=" << (pf_OracleMipSecondsMidSet() ? 1 : 0)
      << " root_budget_guard_s=" << pf_RootBudgetGuardSeconds()
      << " window_probe=" << (pf_ContractWindowProbe() ? 1 : 0)
      << " window_bound_wording=" << (pf_ContractWindowWording() ? 1 : 0)
      << " probe_first=" << (pf_ContractProbeFirst() ? 1 : 0);
    return g.str();
}

#endif  // PF_ROOT_EXACT_H
