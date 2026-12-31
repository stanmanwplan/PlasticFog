//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_ContractRules_Tests.cpp -- RULES OF THE CONTRACT THAT ARE ONE PURE FUNCTION EACH, held on that function.
//
// The services call these functions where they decide; a case here gives one of them the facts of a small example and
// holds what it answers.
//
//   pf_ContractRules_Tests seeds_close    the close at the seeds reads the ABSOLUTE gap: a master below its valid bound
//                                         beyond the tolerance does not close
//   pf_ContractRules_Tests incumbent_meets_bound   a linear root's round zero closes where its incumbent's own value
//                                         meets the valid bound within the tolerance, either side; the master's is set aside
//   pf_ContractRules_Tests seeds_close_tol    that close reads the absolute tolerance the step's own close reads
//   pf_ContractRules_Tests round_zero_offer   what that step offers: the exact point, else the admitted point, each only
//                                         where its value meets the bound; nothing where DIP's incumbent stands
//   pf_ContractRules_Tests round_zero_gate    that step runs only at a linear root admitted under the application
//                                         contract, its seed whole and every copy row armed
//   pf_ContractRules_Tests end_block      a halt's printed block carries no bound and no incumbent
//   pf_ContractRules_Tests budget_end     a budget of ANY kind that leaves neither a bound nor a checked point says nothing
//   pf_ContractRules_Tests strict_point   an inexact engine's point is read against the strict check on each bound's own scale
//   pf_ContractRules_Tests fault_tag      (run with PF_TEST_FAULT_PAIR and PF_TEST_FAULT_RESULTS set) every fault hook is
//                                         named on the run's fault tag
//   pf_ContractRules_Tests window_probe_verdict   the window probe vouches for a gathered bound on exact prices only
//   pf_ContractRules_Tests block_term     a block's term in a bound: its child's bound, or an exact price; a blank proof
//                                         word is not one
//   pf_ContractRules_Tests seed_bound     no bound formed over a model that has since moved is filed at the seeds
//   pf_ContractRules_Tests stand_in_bound a bound kept over a stand-in is earned before the first substitution of either kind
//   pf_ContractRules_Tests window_note    a bound that stands on the document's declaration carries its condition
//   pf_ContractRules_Tests window_note_probe   the window's note says what the probe at its LP did
//   pf_ContractRules_Tests column_stands  a stored column is sent for a point's part only where the two are one point
//   pf_ContractRules_Tests contract_word  a certificate without the complete trust-price round stands under shipped_models
//   pf_ContractRules_Tests live_bound     a certificate stands on its own only where the live bound L(u*) closes it
//   pf_ContractRules_Tests at_oracle      proof=at-oracle is written for a close at the seeds only
//   pf_ContractRules_Tests end_incumbent  beside the word Unknown the printed incumbent is none

#include "pf_Contract.h"
#include "pf_Oracle.h"
#include "pf_TestFault.h"
#include "pf_Vocabulary.h"

#include <limits>
#include <iostream>
#include <string>
#include <vector>

namespace
{

int g_Checks = 0;
int g_Failures = 0;

void check(bool condition, const std::string& what)
{
    g_Checks++;
    if (!condition)
    {
        g_Failures++;
        std::cout << "FAIL  " << what << "\n";
    }
    else
    {
        std::cout << "ok    " << what << "\n";
    }
}

void caseSeedsClose()
{
    const double absTol = 1.0e-6;
    // master 100 over a valid bound 100: closed
    check(pf_ContractSeedsClose(true, 0.0, 0.0, absTol, true, 100.0, 100.0), "a master at its valid bound closes");
    // master 100 over a valid bound 101: a restricted master of true columns cannot lie below a valid bound
    check(!pf_ContractSeedsClose(true, -1.0, -0.01, absTol, true, 100.0, 100.0),
          "a master BELOW its valid bound beyond the tolerance does not close");
    check(!pf_ContractSeedsClose(true, 1.0, 0.01, absTol, true, 100.0, 100.0), "a master above its bound beyond the tolerance does not close");
    check(!pf_ContractSeedsClose(false, 0.0, 0.0, absTol, true, 100.0, 100.0), "no bound: no close");
    check(!pf_ContractSeedsClose(true, 0.0, 0.0, absTol, false, 0.0, 100.0), "no accepted point: no close");
}

// Round-zero records of six linear roots whose engine point the application contract admitted at 1e-9, at
// 4,096 and 8,192 devices, where the master's own value did not meet the valid bound: the bound, the master, the
// relative gap, the absolute tolerance, the incumbent DIP held, the lowest exact point the candidate check accepted at
// the node, the admitted engine point's value (NaN: none), and what the step offers on these numbers.
struct pfRoundZeroRecord
{
    const char* name;
    double bound, master, gapRel, absTol, dipIncumbent, exactPoint, admittedPoint;
    pf_RoundZeroOffer offer;
};

const double pfNone = std::numeric_limits<double>::quiet_NaN();

const pfRoundZeroRecord pfRoundZeroRecords[] = {
    {"4,096 devices, the capacity put back", 4114.9651983336826, 4114.9651979631008, -9.0057092554059221e-11,
     4.1149651979631013e-06, pfNone, 4114.9651979631008, 4114.9651979632054, pf_RoundZeroOffer::exact_point},
    {"8,192 devices, the capacity raised everywhere", 10134.521636384608, 10134.521637620244, 1.2192345214036578e-10,
     1.0134521637620245e-05, pfNone, pfNone, 10134.521637621754, pf_RoundZeroOffer::admitted_point},
    {"8,192 devices, a demand at slot 0", 10031.346822857819, 10031.346821946721, -9.0825015584561465e-11,
     1.0031346821946722e-05, pfNone, 10031.346821947091, 10031.346821947027, pf_RoundZeroOffer::exact_point},
    {"4,096 devices, a demand at slot 10", 3446.2110500773501, 3446.2110450898635, -1.4472377128328132e-09,
     3.4462110450898637e-06, 3446.2110502952046, pfNone, 3446.2110502951914, pf_RoundZeroOffer::none},
    {"8,192 devices, a demand at slot 1", 10028.940147185371, 10028.940147844869, 6.575951649881137e-11,
     1.002894014784487e-05, pfNone, 10028.940147873769, 10028.940147873727, pf_RoundZeroOffer::exact_point},
    {"8,192 devices, a demand at slot 2", 9416.3355646490927, 9416.3355662282938, 1.6770867120403312e-10,
     9.4163355662282936e-06, pfNone, pfNone, 9416.3355662377289, pf_RoundZeroOffer::admitted_point},
};

const pfRoundZeroRecord& pfMargin() { return pfRoundZeroRecords[3]; }

void caseIncumbentMeetsBound()
{
    const pfRoundZeroRecord& m = pfMargin();
    check(pf_ContractIncumbentMeetsBound(true, m.gapRel, m.absTol, true, m.dipIncumbent, m.bound),
          "the incumbent 2.18e-07 above the bound, within the tolerance 3.45e-06, closes");
    check(!pf_ContractSeedsClose(true, m.master - m.bound, m.gapRel, m.absTol, true, m.dipIncumbent, m.master),
          "on the same numbers the close that reads the master (4.99e-06 below the bound) does not");
    for (const pfRoundZeroRecord& r : pfRoundZeroRecords)
    {
        const double value = !std::isnan(r.dipIncumbent) ? r.dipIncumbent
                                                        : (r.offer == pf_RoundZeroOffer::exact_point ? r.exactPoint : r.admittedPoint);
        check(pf_ContractIncumbentMeetsBound(true, r.gapRel, r.absTol, true, value, r.bound),
              std::string(r.name) + ": the incumbent's own value meets the bound");
    }
    // either side of the absolute tolerance, above and below the bound
    const double tol = 1.0e-6;
    check(pf_ContractIncumbentMeetsBound(true, 0.0, tol, true, tol * (1.0 - 1.0e-9), 0.0), "just inside the tolerance above the bound closes");
    check(!pf_ContractIncumbentMeetsBound(true, 0.0, tol, true, tol * (1.0 + 1.0e-9), 0.0), "just outside it above the bound does not");
    check(pf_ContractIncumbentMeetsBound(true, 0.0, tol, true, -tol * (1.0 - 1.0e-9), 0.0), "just inside the tolerance below the bound closes");
    check(!pf_ContractIncumbentMeetsBound(true, 0.0, tol, true, -tol * (1.0 + 1.0e-9), 0.0), "just outside it below the bound does not");
    check(pf_ContractIncumbentMeetsBound(true, m.gapRel, m.absTol, true, m.bound + 0.999 * m.absTol, m.bound),
          "on the bound of 3446.21: 0.999 of the tolerance above closes");
    check(!pf_ContractIncumbentMeetsBound(true, m.gapRel, m.absTol, true, m.bound + 1.001 * m.absTol, m.bound),
          "on the bound of 3446.21: 1.001 of the tolerance above does not");
    check(pf_ContractIncumbentMeetsBound(true, m.gapRel, m.absTol, true, m.bound - 0.999 * m.absTol, m.bound),
          "on the bound of 3446.21: 0.999 of the tolerance below closes");
    check(!pf_ContractIncumbentMeetsBound(true, m.gapRel, m.absTol, true, m.bound - 1.001 * m.absTol, m.bound),
          "on the bound of 3446.21: 1.001 of the tolerance below does not");
    // either side of the stop tolerance: the relative clause on the master stays
    const double stop = pf_ContractStopTol();
    check(pf_ContractIncumbentMeetsBound(true, stop * (1.0 - 1.0e-9), tol, true, 0.0, 0.0), "a master just inside the stop tolerance above the bound: closes");
    check(!pf_ContractIncumbentMeetsBound(true, stop * (1.0 + 1.0e-9), tol, true, 0.0, 0.0), "a master just outside it above the bound: does not");
    check(pf_ContractIncumbentMeetsBound(true, -stop * (1.0 - 1.0e-9), tol, true, 0.0, 0.0), "a master just inside the stop tolerance below the bound: closes");
    check(!pf_ContractIncumbentMeetsBound(true, -stop * (1.0 + 1.0e-9), tol, true, 0.0, 0.0), "a master just outside it below the bound: does not");
    // nothing in hand
    check(!pf_ContractIncumbentMeetsBound(false, 0.0, tol, true, 0.0, 0.0), "no bound: no close");
    check(!pf_ContractIncumbentMeetsBound(true, 0.0, tol, false, 0.0, 0.0), "no incumbent: no close");
    check(!pf_ContractIncumbentMeetsBound(true, 0.0, tol, true, pfNone, 0.0), "an incumbent whose value is NaN: no close");
    check(!pf_ContractIncumbentMeetsBound(true, pfNone, tol, true, 0.0, 0.0), "a relative gap that is NaN: no close");
    check(!pf_ContractIncumbentMeetsBound(true, 0.0, pfNone, true, 0.0, 0.0), "a tolerance that is NaN: no close");
    check(!pf_ContractIncumbentMeetsBound(true, 0.0, tol, true, 0.0, -std::numeric_limits<double>::infinity()), "a bound at -inf: no close");
}

void caseSeedsCloseTol()
{
    for (const pfRoundZeroRecord& r : pfRoundZeroRecords)
    {
        check(pf_ContractSeedsCloseTol(1.0e-6, true, 1.0e-9, r.master) == r.absTol,
              std::string(r.name) + ": the tolerance is the abs_tol the step's own close recorded");
    }
    check(pf_ContractSeedsCloseTol(1.0e-6, false, 1.0e-9, 3446.2110450898635) == 1.0e-6, "off the contract: the root's own absolute tolerance");
    check(pf_ContractSeedsCloseTol(1.0e-6, true, 1.0e-9, 0.5) == 1.0e-6, "a master below one: the contract's scale is its tolerance, below the root's");
    check(pf_ContractSeedsCloseTol(1.0e-5, true, 1.0e-9, 100.0) == 1.0e-5, "the larger of the two stands");
    check(pf_ContractSeedsCloseTol(1.0e-6, true, 1.0e-4, -2000.0) == 1.0e-4 * 2000.0, "the scale reads |master|");
}

void caseRoundZeroOffer()
{
    for (const pfRoundZeroRecord& r : pfRoundZeroRecords)
    {
        const bool dipHolds = !std::isnan(r.dipIncumbent);
        check(pf_ContractRoundZeroOffer(true, r.bound, r.gapRel, r.absTol, dipHolds, r.dipIncumbent, r.exactPoint, r.admittedPoint) == r.offer,
              std::string(r.name) + ": " + (r.offer == pf_RoundZeroOffer::exact_point ? "the exact point is offered"
                                                : r.offer == pf_RoundZeroOffer::admitted_point ? "the admitted point is offered"
                                                                                               : "nothing is offered: DIP's incumbent meets the bound"));
    }
    const pfRoundZeroRecord& m = pfMargin();
    const double b = m.bound, t = m.absTol, g = m.gapRel;
    const double inside = b + 0.5 * t, above = b + 2.0 * t, below = b - 2.0 * t;
    const auto offer = [&](bool dipHolds, double dip, double exact, double admitted)
    { return pf_ContractRoundZeroOffer(true, b, g, t, dipHolds, dip, exact, admitted); };
    check(offer(true, above, inside, inside) == pf_RoundZeroOffer::exact_point,
          "DIP's incumbent above the bound beyond the tolerance: the exact point that meets it is offered");
    check(offer(true, above, pfNone, inside) == pf_RoundZeroOffer::admitted_point,
          "DIP's incumbent above the bound beyond the tolerance, no exact point: the admitted point that meets it is offered");
    check(offer(true, b + 1.001 * t, inside, inside) == pf_RoundZeroOffer::exact_point, "DIP's incumbent just beyond the tolerance above: an offer");
    check(offer(true, b + 0.999 * t, inside, inside) == pf_RoundZeroOffer::none, "DIP's incumbent just within the tolerance above: nothing");
    check(offer(true, b - 0.5 * t, inside, inside) == pf_RoundZeroOffer::none, "DIP's incumbent within the tolerance below: nothing");
    check(offer(true, below, inside, inside) == pf_RoundZeroOffer::none, "DIP's incumbent below the bound beyond the tolerance: nothing");
    check(offer(true, pfNone, inside, inside) == pf_RoundZeroOffer::none, "an incumbent DIP holds whose value is NaN: nothing");
    check(offer(false, pfNone, above, inside) == pf_RoundZeroOffer::admitted_point,
          "an exact point beyond the tolerance is not offered; the admitted point within it is");
    check(offer(false, pfNone, below, pfNone) == pf_RoundZeroOffer::none, "an exact point below the bound beyond the tolerance: nothing");
    check(offer(false, pfNone, above, above) == pf_RoundZeroOffer::none, "neither point meets the bound: nothing");
    check(offer(false, pfNone, pfNone, pfNone) == pf_RoundZeroOffer::none, "no point: nothing");
    check(pf_ContractRoundZeroOffer(true, b, 2.0 * pf_ContractStopTol(), t, false, pfNone, inside, inside) == pf_RoundZeroOffer::none,
          "a master beyond the stop tolerance of the bound: nothing is offered");
    check(pf_ContractRoundZeroOffer(false, -std::numeric_limits<double>::infinity(), pfNone, t, false, pfNone, inside, inside)
              == pf_RoundZeroOffer::none,
          "no bound: nothing is offered");
}

void caseRoundZeroGate()
{
    // pf_ContractRoundZeroLinear(root, linear, admitted, armed, blocks, validated, refused, sent, confirmed, copyRowsAllImplied)
    check(pf_ContractRoundZeroLinear(true, true, true, true, 16UL, 16UL, 0UL, 16UL, 16UL, true),
          "a seed of 16 blocks, each slice validated, seeded and confirmed, every copy row armed: open");
    check(pf_ContractRoundZeroLinear(true, true, true, true, 32UL, 32UL, 0UL, 32UL, 32UL, true), "the same over 32 blocks: open");
    check(!pf_ContractRoundZeroLinear(true, true, true, true, 16UL, 16UL, 0UL, 16UL, 16UL, false),
          "a copy row the child's model does not imply: closed (the document's answer stays today's)");
    check(!pf_ContractRoundZeroLinear(false, true, true, true, 16UL, 16UL, 0UL, 16UL, 16UL, true), "a mid: closed");
    check(!pf_ContractRoundZeroLinear(true, false, true, true, 16UL, 16UL, 0UL, 16UL, 16UL, true), "a fused MIP at the node: closed");
    check(!pf_ContractRoundZeroLinear(true, true, false, true, 16UL, 16UL, 0UL, 16UL, 16UL, true), "the engine's point not admitted: closed");
    check(!pf_ContractRoundZeroLinear(true, true, true, false, 16UL, 16UL, 0UL, 16UL, 16UL, true), "round zero not armed by the plans at u*: closed");
    check(!pf_ContractRoundZeroLinear(true, true, true, true, 16UL, 15UL, 1UL, 15UL, 15UL, true), "a slice refused: closed");
    check(!pf_ContractRoundZeroLinear(true, true, true, true, 16UL, 16UL, 1UL, 16UL, 16UL, true),
          "every block's slice validated, one whose column the builder refused: closed");
    check(!pf_ContractRoundZeroLinear(true, true, true, true, 16UL, 15UL, 0UL, 15UL, 15UL, true), "a block without a validated slice: closed");
    check(!pf_ContractRoundZeroLinear(true, true, true, true, 16UL, 16UL, 0UL, 16UL, 15UL, true), "a slice its child did not confirm: closed");
    check(!pf_ContractRoundZeroLinear(true, true, true, true, 0UL, 0UL, 0UL, 0UL, 0UL, true), "no block: closed");
}

void caseEndBlock()
{
    check(pf_ContractEndBlockCarries("TimeLimit", false), "a window's end carries what it left standing");
    check(!pf_ContractEndBlockCarries("Failed", false), "a failure carries nothing");
    check(pf_ContractEndBlockCarries("Failed", true), "a failure whose bound was armed carries it");
    check(!pf_ContractEndBlockCarries("Infeasible", false), "an infeasible end carries nothing");
    check(!pf_ContractEndBlockCarries("Halted", false), "a halt leaves no bound and no incumbent standing");
}

void caseBudgetEnd()
{
    check(pf_ContractBudgetEndSaysNothing("window", false, false), "a window that left nothing says nothing");
    check(pf_ContractBudgetEndSaysNothing("root_seconds", false, false), "a seconds budget that left nothing says nothing");
    check(pf_ContractBudgetEndSaysNothing("root_rounds", false, false), "a round budget that left nothing says nothing");
    check(!pf_ContractBudgetEndSaysNothing("root_rounds", true, false), "a bound stands: the limit said something");
    check(!pf_ContractBudgetEndSaysNothing("window", false, true), "a checked point stands: the limit said something");
}

void caseStrictPoint()
{
    check(pf_OraclePointBeyondStrict(1L, 0L, 0.0), "a row beyond the strict check refuses the point");
    check(pf_OraclePointBeyondStrict(0L, 1L, 2.0e-9), "a bound beyond 1e-9 x max(1, |bound|) refuses the point");
    // a bound of 1e6 missed by 1e-7: within 1e-9 x max(1, |bound|) = 1e-3, so no bound is counted beyond the check
    check(!pf_OraclePointBeyondStrict(0L, 0L, 1.0e-7), "a bound missed by less than 1e-9 of its own size does not refuse the point");
}

void caseFaultTag()
{
    const std::string tag = pf_TestFaultTag();
    std::cout << "      fault tag: " << tag << "\n";
    check(pf_TestFaultAny(), "a run under the pair or the results hook is a run under a fault hook");
    check(tag.find("pair@1058") != std::string::npos, "the pair hook is on the tag");
    check(tag.find("results@1000") != std::string::npos, "the results hook is on the tag");
}


void caseWindowProbeVerdict()
{
    check(pf_ContractWindowProbeVerdict(4UL, 0UL, 0UL, 0UL, 0UL, 0UL) == 1, "four exact comparisons that agree vouch for the gathered bound");
    check(pf_ContractWindowProbeVerdict(4UL, 1UL, 0UL, 0UL, 0UL, 0UL) == 2, "a mismatch is a mismatch");
    check(pf_ContractWindowProbeVerdict(4UL, 0UL, 0UL, 0UL, 1UL, 0UL) == 3, "a one-sided comparison vouches for nothing");
    check(pf_ContractWindowProbeVerdict(4UL, 0UL, 1UL, 0UL, 0UL, 0UL) == 0, "an unformed comparison: the probe did not form");
    // one mid child, its price an interval [0, 10] around a true minimum of 2, the shipped minimum 5 inside it
    check(pf_ContractWindowProbeVerdict(1UL, 0UL, 0UL, 0UL, 0UL, 1UL) == 3,
          "a shipped minimum inside a child's price INTERVAL contradicts nothing and vouches for nothing");
}


void caseBlockTerm()
{
    double use = -1.0;
    check(pf_ContractBlockTerm(false, true, true, false, 0.0, true, 7.0, use) && use == 7.0, "a remote reply stamped proven: its column's value is its minimum");
    check(pf_ContractBlockTerm(false, true, false, true, 3.0, true, 7.0, use) && use == 3.0, "an inexact reply with a bound: the bound");
    check(pf_ContractBlockTerm(true, false, false, false, 0.0, true, 7.0, use) && use == 7.0, "the master's own block: its value is exact");
    check(!pf_ContractBlockTerm(false, true, false, false, 0.0, true, 7.0, use), "an inexact reply with no bound leaves the bound unformed");
    // a remote reply whose proof word is EMPTY, a feasible column worth 9 over a true minimum of 0, no bound
    check(!pf_ContractBlockTerm(false, false, false, false, 0.0, true, 9.0, use),
          "a remote reply with a blank proof word and no bound is not an exact price");
}


void caseSeedBound()
{
    pf_ContractSeedBound s = pf_ContractSeedBoundOf(false, 0.0, true, 10.0, false, false, 0.0, false);
    check(s.have && s.bound == 10.0 && std::string(s.source) == "mip", "the fused MIP's bound is filed at the seeds");
    s = pf_ContractSeedBoundOf(false, 0.0, true, 10.0, true, true, 4.0, false);
    check(s.have && s.bound == 4.0 && std::string(s.source) == "bound_lagrangian", "withheld, the trust round's L(u*) stands in");
    s = pf_ContractSeedBoundOf(true, 3.0, false, 0.0, false, false, 0.0, false);
    check(s.have && s.bound == 3.0 && std::string(s.source) == "l_ustar", "the kept plans' L(u*)");
    // a child declined the candidate `stale`: the optimum over its model today is 9, the MIP solved over the old one says 10
    s = pf_ContractSeedBoundOf(false, 0.0, true, 10.0, false, true, 9.5, true);
    check(!s.have, "after a child's model moved, no bound formed over the old model is filed");
    s = pf_ContractSeedBoundOf(true, 9.5, false, 0.0, false, false, 0.0, true);
    check(!s.have, "nor the kept plans' L(u*)");
}


void caseStandInBound()
{
    check(pf_ContractStandInBoundStands(true, 5LL, 7LL, -1LL), "a bound earned before this master's first stand-in stands");
    check(pf_ContractStandInBoundStands(true, 5LL, 7LL, 9LL), "... also when a master below substituted later");
    check(!pf_ContractStandInBoundStands(false, -1LL, 7LL, -1LL), "no kept bound: none");
    // kept at round 5, this master's own stand-in at round 7, a master below reported one at round 3
    check(!pf_ContractStandInBoundStands(true, 5LL, 7LL, 3LL),
          "a bound earned after a master below priced a stand-in does not stand");
}


void caseWindowNote()
{
    check(pf_ContractWindowNoteWritten("gathered_relaxation", "", true, false), "the gathered source says so");
    check(pf_ContractWindowNoteWritten("none", "", false, false), "no bound at all says why");
    check(!pf_ContractWindowNoteWritten("phase2_round", "", true, true), "a kept phase-II bound stands on nothing else");
    check(pf_ContractWindowNoteWritten("relaxation", "", true, false),
          "a bound that stands on the document's declaration (valid_if=copies_are_relaxations) carries its condition");
}


void caseColumnStands()
{
    const std::vector<double> column(1U, 1.0);
    check(pf_ContractColumnStandsForPart(std::vector<double>(1U, 1.0), column, 1.0e-9), "the point's part is the column: the column is sent");
    check(pf_ContractColumnStandsForPart(std::vector<double>(1U, 1.0 + 1.0e-12), column, 1.0e-9), "... also with a recomposition's noise inside the candidate's scale");
    // the parent's coordinate is 1.0000005, the child's stored column says 1, and the child's own row reads x = 1
    check(!pf_ContractColumnStandsForPart(std::vector<double>(1U, 1.0000005), column, 1.0e-9),
          "a column 5e-7 away from the point's part does not stand for it: the child is asked about the point itself");
}


// EVERY APPLICABLE CONTRACT TERM IS NAMED. An application contract and a certificate without the complete trust-price
// round both apply: the word is "app1e-9;shipped_models", not the application contract alone; each alone is named
// alone, a term is never named twice, and with neither there is no contract.
// A STAND-IN SEARCH CLAIMS NO NEGATIVE PROOF. A search that ended infeasible (exit 5) or unbounded (exit 8) with a
// block priced on the master's own copy has concluded about the copies, not the original problem: its end word is
// Unknown. The neighbors: the same exits with no stand-in keep their words, and a stand-in's optimal end stays
// Feasible as before.
void caseStandInNegative()
{
    pf_ContractEndFacts infeasible;
    infeasible.searchExit = 5;
    infeasible.standIn = true;
    pf_ContractEndFacts unbounded = infeasible;
    unbounded.searchExit = 8;
    std::cout << "      stand-in: infeasible end=" << pf_ContractEndWord(infeasible) << " unbounded end=" << pf_ContractEndWord(unbounded) << "\n";
    check(std::string(pf_ContractEndWord(infeasible)) == "Unknown", "an infeasible end over a stand-in claims no proof: Unknown");
    check(std::string(pf_ContractEndWord(unbounded)) == "Unknown", "an unbounded end over a stand-in claims no proof: Unknown");
    pf_ContractEndFacts own = infeasible;
    own.standIn = false;
    pf_ContractEndFacts ownUnbounded = unbounded;
    ownUnbounded.standIn = false;
    check(std::string(pf_ContractEndWord(own)) != "Unknown" && std::string(pf_ContractEndWord(ownUnbounded)) != "Unknown",
          "with no stand-in the same exits keep their words");
    pf_ContractEndFacts optimal;
    optimal.searchExit = 0;
    optimal.standIn = true;
    check(std::string(pf_ContractEndWord(optimal)) == "Feasible", "a stand-in's optimal end is Feasible, as before");
}

void caseContractBoth()
{
    const std::string both = pf_EnvelopeContractWord("app1e-9", true, false, false);
    std::cout << "      the application contract and the shipped models: contract=" << both << "\n";
    check(both == std::string("app1e-9;") + PF_WORD_CONTRACT_SHIPPED_MODELS, "both terms are named, the application contract first");
    check(pf_EnvelopeContractWord("app1e-9", false, false, true) == std::string("app1e-9;") + PF_WORD_CONTRACT_SHIPPED_MODELS,
          "the same when the shipped models come from a price below under contract");
    check(pf_EnvelopeContractWord("app1e-9", false, false, false) == "app1e-9", "the application contract alone is named alone");
    check(pf_EnvelopeContractWord("", true, false, false) == PF_WORD_CONTRACT_SHIPPED_MODELS, "the shipped models alone are named alone");
    check(pf_EnvelopeContractWord(std::string("app1e-9;") + PF_WORD_CONTRACT_SHIPPED_MODELS, true, false, false)
              == std::string("app1e-9;") + PF_WORD_CONTRACT_SHIPPED_MODELS, "a term already named is not named twice");
    check(pf_EnvelopeContractWord("", true, true, false).empty(), "with neither there is no contract");
}

void caseContractWord()
{
    check(pf_EnvelopeContractWord("", false, false, false).empty(), "no certificate, no application contract: no contract");
    check(pf_EnvelopeContractWord("", true, true, false).empty(), "a certificate with its complete trust-price round: no contract, the strict word");
    check(pf_EnvelopeContractWord("app1e-9", false, false, false) == "app1e-9", "the application contract is named");
    const std::string word = pf_EnvelopeContractWord("", true, false, false);
    std::cout << "      a certificate without the complete trust-price round: contract=" << (word.empty() ? std::string("<none>") : word) << "\n";
    check(word == PF_WORD_CONTRACT_SHIPPED_MODELS, "a certificate without the complete trust-price round stands under shipped_models");
    check(std::string(pf_DocumentProofStatusWord(pf_SolveStatus::Optimal, true, false, false, !word.empty())) == PF_WORD_PROOF_UNDER_CONTRACT,
          "and the document's word for it is proven_under_contract");
    check(std::string(pf_DocumentProofStatusWord(pf_SolveStatus::Optimal, true, false, false, !pf_EnvelopeContractWord("", true, true, false).empty()))
              == PF_WORD_PROOF_PROVEN, "with the complete round the word is proven");
}


void caseLiveBound()
{
    // the TWELVE's s1 as a run records it: L(u*) 132417.78666665705 beside the certified 136990.25, 3.3 per cent below
    const bool s1 = pf_LiveBoundCloses(true, 132417.78666665705, 136990.25);
    check(!s1, "a complete trust-price round whose L(u*) lies 3.3 per cent below the certified value does not close it");
    const std::string word = pf_EnvelopeContractWord("", true, s1, false);
    std::cout << "      a certificate the live bound does not close: contract=" << (word.empty() ? std::string("<none>") : word) << "\n";
    check(word == PF_WORD_CONTRACT_SHIPPED_MODELS, "that certificate stands under shipped_models");
    check(std::string(pf_DocumentProofStatusWord(pf_SolveStatus::Optimal, true, false, false, !word.empty())) == PF_WORD_PROOF_UNDER_CONTRACT,
          "and the document's word for it is proven_under_contract");
    // the radio station's: L(u*) 6.9999999999999991 beside 7, within 1e-6 x max(1, 7)
    check(pf_LiveBoundCloses(true, 6.9999999999999991, 7.0), "a live bound within the stop tolerance closes the certificate");
    check(pf_EnvelopeContractWord("", true, pf_LiveBoundCloses(true, 6.9999999999999991, 7.0), false).empty(),
          "and that certificate's word is proven, with no contract");
    // the contract page's example: a complete round, L(u*) = 0 beside a certified 10
    check(!pf_LiveBoundCloses(true, 0.0, 10.0), "the contract page's example (L(u*) = 0, certified 10) is not closed");
    check(!pf_LiveBoundCloses(false, 7.0, 7.0), "an incomplete round closes nothing, whatever its numbers");
    check(!pf_LiveBoundCloses(true, std::numeric_limits<double>::quiet_NaN(), 7.0), "no L(u*) formed closes nothing");
    check(!pf_LiveBoundCloses(true, 7.0, std::numeric_limits<double>::quiet_NaN()), "no certified value closes nothing");
    // the edge: within stop_tol x max(1, |value|) closes, beyond it does not
    const double tol = pf_ContractStopTol();
    check(pf_LiveBoundCloses(true, 1000.0 - 0.5 * tol * 1000.0, 1000.0), "half the tolerance below the certified value closes");
    check(!pf_LiveBoundCloses(true, 1000.0 - 2.0 * tol * 1000.0, 1000.0), "twice the tolerance below does not");
    check(pf_LiveBoundCloses(true, -0.5 * tol, 0.0), "at a certified value near zero the tolerance is absolute (max(1, |value|))");
    // a mid answers its parent by the same rule
    check(pf_MidUpwardProofWord(PF_WORD_PROOF_PROVEN, true, s1, false) == PF_WORD_PROOF_UNDER_CONTRACT,
          "a mid whose certificate the live bound does not close answers proven_under_contract");
    check(pf_MidUpwardProofWord(PF_WORD_PROOF_PROVEN, true, true, false) == PF_WORD_PROOF_PROVEN,
          "a mid whose certificate the live bound closes answers proven");
}

void caseAtOracle()
{
    check(pf_ContractAtOracleProof(true, true, true), "admitted, optimal, closed at the seeds: proof=at-oracle");
    check(!pf_ContractAtOracleProof(true, false, true), "not optimal: no proof is named");
    check(!pf_ContractAtOracleProof(false, true, true), "not admitted: not this proof");
    check(!pf_ContractAtOracleProof(true, true, false), "admitted, and closed later by pricing rounds: the at-oracle name is not written");
}


void caseEndIncumbent()
{
    check(pf_ContractEndPrintsIncumbent("Optimal"), "an optimal end prints its incumbent");
    check(pf_ContractEndPrintsIncumbent("Feasible"), "a feasible end prints its incumbent");
    check(pf_ContractEndPrintsIncumbent("TimeLimit"), "a limit prints the incumbent it left");
    check(!pf_ContractEndPrintsIncumbent("Unknown"), "an end that says Unknown carries no objective: its printed incumbent is none");
}


void caseEndWordSolutionLimit()
{
    pf_ContractEndFacts facts;
    facts.searchExit = 3;   // the search ended at its solution limit
    check(std::string(pf_ContractEndWord(facts)) == "SolLimit", "a solution-limit end with nothing against its incumbent prints SolLimit");
    facts.refuted = true;
    check(std::string(pf_ContractEndWord(facts)) == "Unknown", "a solution-limit end whose incumbent the bound refutes prints Unknown");
    for (int exit = 1; exit <= 4; exit++)
    {
        pf_ContractEndFacts each;
        each.searchExit = exit;
        each.refuted = true;
        check(std::string(pf_ContractEndWord(each)) == "Unknown", "a refuted incumbent is Unknown at exit " + std::to_string(exit));
    }
}

// A RANGED ROW IS MEASURED AGAINST THE SIDE IT IS BEYOND, as pf_PointViolatedSideScale states it: 1 <= x <= 1e9 at
// x = 0 is 1 below its lower side and counted at 1e-9 of that side, not hidden at 1e-9 of the farther one. No recount
// calls it: the recounts judge their rows through pf_JudgeRow (pf_RowCheck.h).
bool countedAt(double tolerance, double value, double lower, double upper)
{
    return pf_PointDistanceOutside(value, lower, upper) > tolerance * pf_PointViolatedSideScale(value, lower, upper);
}

void caseViolatedSide()
{
    check(countedAt(1.0e-9, 0.0, 1.0, 1.0e9), "1 <= x <= 1e9 at x = 0: 1 below the side it is beyond is counted");
    check(countedAt(1.0e-9, 0.0, -1.0e9, -1.0), "the reflected row -1e9 <= x <= -1 at x = 0 is counted the same");
    check(pf_PointViolatedSideScale(0.0, 1.0, 1.0e9) == 1.0 && pf_PointViolatedSideScale(2.0e9, 1.0, 1.0e9) == 1.0e9,
          "the scale is the magnitude of the side the value is beyond");
    check(!countedAt(1.0e-9, 1.0, 1.0, 1.0e9), "x = 1 is inside the row: nothing is counted");
    check(!countedAt(1.0e-9, -1.0e-9, 0.0, 1.0e9), "1e-9 below a side of 0 is at the tolerance, not beyond it");
    check(pf_PointViolatedSideScale(5.0, 0.0, 1.0e30) == 1.0, "a side past 1e20 is no side: the scale is 1");
}

void caseRecountNumbers()
{
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    check(pf_PointDistanceOutside(0.5, 0.0, 1.0) == 0.0, "a value inside its row or bound stands 0 outside");
    check(pf_PointDistanceOutside(-1.0, 0.0, 1.0) == 1.0 && pf_PointDistanceOutside(2.5, 0.0, 1.0) == 1.5,
          "a value beyond a side stands outside by its distance to that side");
    check(pf_PointDistanceOutside(nan, 0.0, 1.0) == inf, "a value that is not a number stands infinitely far outside: it is in no interval");
    check(pf_PointDistanceOutside(nan, -1.0e30, 1.0e30) == inf, "... even where the row or bound has no side at all");
    check(pf_PointDistanceOutside(inf, 0.0, 1.0e30) == inf && pf_PointDistanceOutside(-inf, -1.0e30, 1.0) == inf,
          "an infinite value is not a number a point may hold");
    check(pf_PointDistanceOutside(5.0, -1.0e30, 1.0e30) == 0.0, "a side at or beyond 1e20 is no side");
    check(pf_PointDistanceOutside(1.0 + 5.0e-7, 0.0, 1.0, 1.0e-6) == 0.0 && pf_PointDistanceOutside(1.0 + 5.0e-6, 0.0, 1.0, 1.0e-6) > 0.0,
          "within the slack of a side is inside; beyond it is the whole distance");
    check(pf_PointDistanceOutside(nan, 0.0, 1.0, 1.0e-6) == inf, "no slack admits a value that is not a number");
}

void caseEndStandIn()
{
    check(pf_ContractEndOverStandIn(true, -1LL), "a master that priced a stand-in itself ended over one");
    check(pf_ContractEndOverStandIn(false, 3LL), "so did a master below which one was priced and reported at its round 3");
    check(!pf_ContractEndOverStandIn(false, -1LL), "a campaign every block of which its own child priced did not");
    pf_ContractEndFacts facts;
    facts.searchExit = 0;
    facts.standIn = pf_ContractEndOverStandIn(false, 3LL);
    check(std::string(pf_ContractEndWord(facts)) == "Feasible",
          "an optimal search over a stand-in a master below priced prints Feasible, as its envelope says");
}

void casePrintedBound()
{
    check(pf_ContractEndPrintsIncumbent("Optimal", true), "an end that holds an incumbent prints it");
    check(!pf_ContractEndPrintsIncumbent("Infeasible", false), "an infeasible end holds no incumbent: its printed incumbent is none");
    check(!pf_ContractEndPrintsIncumbent("NodeLimit", false), "a limit that left no incumbent prints none");
    check(!pf_ContractEndPrintsIncumbent("Unknown", true), "and beside Unknown none is printed, whatever the search holds");
}

void caseSolutionOutput()
{
    check(pf_ContractSolutionOutputStands(false, "Optimal"), "an incumbent that passed its check, beside an end that stands behind it, is written and printed");
    check(!pf_ContractSolutionOutputStands(true, "TimeLimit"), "an incumbent its point check withheld is neither written to the solution file nor printed");
    check(!pf_ContractSolutionOutputStands(false, "Unknown"), "nor is one beside an end that says Unknown (a refuted incumbent)");
}

void caseWindowNoteProbe()
{
    std::string token, clause;
    pf_ContractWindowNoteProbe("-", token, clause);
    check(token.empty() && clause == "no probe ran at this LP", "no probe at the LP: the note says none ran and carries no window_probe");
    pf_ContractWindowNoteProbe("4/4_none_above_at_window_duals;one_sided=0;lp_below_integer=0;interval=1", token, clause);
    check(token == "; window_probe=4/4_none_above_at_window_duals;one_sided=0;lp_below_integer=0;interval=1",
          "a probe that ran and vouches for nothing: the note carries what it found");
    check(clause.find("no probe ran") == std::string::npos, "a probe that ran is not said not to have run");
    pf_ContractWindowNoteProbe("unformed", token, clause);
    check(token == "; window_probe=unformed" && clause.find("no probe ran") == std::string::npos,
          "a probe that formed no verdict: the note says so");
}

}   // namespace

int main(int argc, char** argv)
{
    const std::string which = (argc > 1) ? argv[1] : "";
    if (which == "seeds_close") caseSeedsClose();
    else if (which == "incumbent_meets_bound") caseIncumbentMeetsBound();
    else if (which == "seeds_close_tol") caseSeedsCloseTol();
    else if (which == "round_zero_offer") caseRoundZeroOffer();
    else if (which == "round_zero_gate") caseRoundZeroGate();
    else if (which == "end_block") caseEndBlock();
    else if (which == "budget_end") caseBudgetEnd();
    else if (which == "strict_point") caseStrictPoint();
    else if (which == "fault_tag") caseFaultTag();
    else if (which == "window_probe_verdict") caseWindowProbeVerdict();
    else if (which == "block_term") caseBlockTerm();
    else if (which == "seed_bound") caseSeedBound();
    else if (which == "stand_in_bound") caseStandInBound();
    else if (which == "window_note") caseWindowNote();
    else if (which == "column_stands") caseColumnStands();
    else if (which == "contract_word") caseContractWord();
    else if (which == "live_bound") caseLiveBound();
    else if (which == "at_oracle") caseAtOracle();
    else if (which == "end_incumbent") caseEndIncumbent();
    else if (which == "end_word_solution_limit") caseEndWordSolutionLimit();
    else if (which == "printed_bound") casePrintedBound();
    else if (which == "end_stand_in") caseEndStandIn();
    else if (which == "recount_numbers") caseRecountNumbers();
    else if (which == "violated_side") caseViolatedSide();
    else if (which == "contract_both") caseContractBoth();
    else if (which == "stand_in_negative") caseStandInNegative();
    else if (which == "solution_output") caseSolutionOutput();
    else if (which == "window_note_probe") caseWindowNoteProbe();
    else
    {
        std::cout << "usage: pf_ContractRules_Tests seeds_close|incumbent_meets_bound|seeds_close_tol|round_zero_offer|round_zero_gate|end_block|budget_end|strict_point|fault_tag|window_probe_verdict|"
                     "block_term|seed_bound|stand_in_bound|window_note|column_stands|contract_word|live_bound|at_oracle|end_incumbent|window_note_probe|"
                     "end_word_solution_limit|printed_bound|solution_output|end_stand_in|recount_numbers|violated_side|contract_both|stand_in_negative\n";
        return 2;
    }
    std::cout << g_Checks << " checks, " << g_Failures << " failed\n";
    return g_Failures == 0 ? 0 : 1;
}
