//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_ColumnVerifier_Tests -- the admission arithmetic, and its BOUNDARY.
//
// WHY THIS TARGET EXISTS. pf_VerifyColumn is the one place a column produced by
// a process the master does not trust becomes a column the master will build a
// DecompVar from. Everything speculative rests on it, and it
// is pure arithmetic -- so it can be pinned exactly, with no constellation, no
// solver, no document and no DDS domain, which is precisely why it should be.
//
// THE BOUNDARY TABLE IS THE POINT. A verifier that is right in the middle of
// its range and wrong at its threshold is a verifier that admits a
// non-improving column once per run, and column generation that admits
// non-improving columns cycles. So the table below straddles
// `threshold - tolerance` on BOTH SIDES at several magnitudes, using
// std::nextafter to step exactly one representable double, and asserts the
// expected outcome of every row.
//
// TWO OF THE ROWS ARE pfe006's OWN NUMBERS, taken from the hand trace in
// tests/fixtures/pfe006/README.md: the round-2 admission of child B's column
// b2, and the round-6 terminal rejection where the folded cost and the
// convexity dual are both exactly zero. A boundary table of invented numbers
// proves the code; a boundary table that contains the fixture's numbers proves
// the code against the thing it will be asked.

#include "pf_ColumnVerifier.h"

#include <cmath>
#include <cstdio>
#include <iostream>
#include <limits>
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

std::string exact(double v)
{
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, "%.17g", v);
    return std::string(buffer);
}

// DIP's own default: DecompParam.h sets RedCostEpsilon = 0.0001.
const double DIP_RED_COST_EPSILON = 0.0001;

//==========================================================================
// 1 -- The three verdicts, one clear case each.
//==========================================================================

void testAdmit()
{
    std::cout << "\n-- ADMIT: a column that improves against the TRUE vector --\n";

    // pfe006, round 2, child B. The true folded reduced-cost vector is
    // (7, -17.5, -17, -13.5, -4.5, 7) and the convexity dual alpha_B is 7.
    const std::vector<double> reducedCost = {7.0, -17.5, -17.0, -13.5, -4.5, 7.0};
    const std::vector<int> indices = {1};        // b2, the k = 1 answer
    const std::vector<double> values = {1.0};

    const pf_ColumnVerification v =
        pf_VerifyColumn(indices, values, reducedCost, 7.0, DIP_RED_COST_EPSILON);
    std::cout << "      trueReducedCost = " << exact(v.trueReducedCost)
              << "  verdict = " << pf_ColumnVerdictName(v.verdict) << "\n";
    check(v.verdict == pf_ColumnVerdict::ADMIT, "pfe006 R2 b2: ADMIT");
    check(v.trueReducedCost == -17.5, "pfe006 R2 b2: the recomputed cost is -17.5");
    check(!v.claimChecked, "no claim was supplied, so none was checked");

    // The SPECULATIVE column of the same round: b3, which the k = 3 perturbed
    // exchange proposes and which the true vector also improves on. This is the
    // whole farm in one assertion -- a candidate generated from a vector the
    // master never trusted, admitted because the TRUE vector says so.
    const std::vector<int> speculative = {2};
    const pf_ColumnVerification s =
        pf_VerifyColumn(speculative, values, reducedCost, 7.0, DIP_RED_COST_EPSILON);
    check(s.verdict == pf_ColumnVerdict::ADMIT, "pfe006 R2 b3 (farmed at k = 3): ADMIT");
    check(s.trueReducedCost == -17.0, "pfe006 R2 b3: the recomputed cost is -17.0");
}

void testRejectNonimproving()
{
    std::cout << "\n-- REJECT_NONIMPROVING: benign, expected, counted --\n";

    // pfe006, round 6, the TERMINAL round. The folded costs of b4 and b5 are
    // both exactly 0 and alpha_B is exactly 0, so nothing improves and the run
    // converges. This is the row that decides convergence on this fixture.
    const std::vector<double> reducedCost = {34.0, 5.0, 1.0, 0.0, 0.0, 7.0};
    const std::vector<int> indices = {3};
    const std::vector<double> values = {1.0};

    const pf_ColumnVerification v =
        pf_VerifyColumn(indices, values, reducedCost, 0.0, DIP_RED_COST_EPSILON);
    std::cout << "      trueReducedCost = " << exact(v.trueReducedCost)
              << "  verdict = " << pf_ColumnVerdictName(v.verdict) << "\n";
    check(v.verdict == pf_ColumnVerdict::REJECT_NONIMPROVING,
          "pfe006 R6 b4 at alpha = 0: REJECT_NONIMPROVING -- the run converges here");

    // A candidate a perturbed view liked and the true view does not: b6 at
    // round 2, folded cost +7 against alpha_B = 7.
    const std::vector<double> round2 = {7.0, -17.5, -17.0, -13.5, -4.5, 7.0};
    const std::vector<int> b6 = {5};
    const pf_ColumnVerification w =
        pf_VerifyColumn(b6, values, round2, 7.0, DIP_RED_COST_EPSILON);
    check(w.verdict == pf_ColumnVerdict::REJECT_NONIMPROVING,
          "a farmed candidate the true vector does not want: REJECT_NONIMPROVING");
    check(w.trueReducedCost == 7.0, "and its recomputed cost is reported, not hidden");
}

void testRejectCostMismatch()
{
    std::cout << "\n-- REJECT_COST_MISMATCH: the fraud branch (must be 0 in-system) --\n";

    const std::vector<double> reducedCost = {7.0, -17.5, -17.0, -13.5, -4.5, 7.0};
    const std::vector<int> indices = {1};
    const std::vector<double> values = {1.0};

    // A child claims -25.0 for a column whose true reduced cost is -17.5. The
    // column IMPROVES, so a verifier that tested improvement first would admit
    // it and the defect would never surface. The order of the tests is what
    // catches it.
    const pf_ColumnVerification v = pf_VerifyColumn(
        indices, values, reducedCost, 7.0, DIP_RED_COST_EPSILON, -25.0, 1e-6, true);
    std::cout << "      claimed = -25  recomputed = " << exact(v.trueReducedCost)
              << "  discrepancy = " << exact(v.discrepancy)
              << "  verdict = " << pf_ColumnVerdictName(v.verdict) << "\n";
    check(v.verdict == pf_ColumnVerdict::REJECT_COST_MISMATCH,
          "a claim that disagrees with the recomputation: REJECT_COST_MISMATCH");
    check(v.claimChecked, "the claim was checked");
    check(v.discrepancy == -7.5, "the SIGNED discrepancy is claimed - recomputed");
    check(v.verdict != pf_ColumnVerdict::REJECT_NONIMPROVING,
          "and it is NOT reported as non-improving: the two are never conflated");

    // An HONEST claim on the same column is admitted, so the branch above is
    // testing the disagreement rather than the presence of a claim.
    const pf_ColumnVerification h = pf_VerifyColumn(
        indices, values, reducedCost, 7.0, DIP_RED_COST_EPSILON, -17.5, 1e-6, true);
    check(h.verdict == pf_ColumnVerdict::ADMIT, "an honest claim on the same column: ADMIT");
    check(h.discrepancy == 0.0, "an honest claim has zero discrepancy");

    // A claim that disagrees on a column that does NOT improve is still a
    // mismatch, not a non-improvement: the defect is the disagreement.
    const std::vector<int> b6 = {5};
    const pf_ColumnVerification m = pf_VerifyColumn(
        b6, values, reducedCost, 7.0, DIP_RED_COST_EPSILON, -100.0, 1e-6, true);
    check(m.verdict == pf_ColumnVerdict::REJECT_COST_MISMATCH,
          "a mismatched claim on a non-improving column is still REJECT_COST_MISMATCH");

    // The claim tolerance is honoured: a difference inside it is not a mismatch.
    const pf_ColumnVerification t = pf_VerifyColumn(
        indices, values, reducedCost, 7.0, DIP_RED_COST_EPSILON, -17.5 + 1e-9, 1e-6, true);
    check(t.verdict == pf_ColumnVerdict::ADMIT,
          "a discrepancy inside the claim tolerance is not a mismatch");
}

//==========================================================================
// 2 -- THE TOLERANCE BOUNDARY TABLE.
//==========================================================================

struct BoundaryRow
{
    const char* label;
    double threshold;
    double tolerance;
    double value;              // the point's single reduced cost, at weight 1
    pf_ColumnVerdict expected;
};

void testTheBoundaryTable()
{
    std::cout << "\n-- THE TOLERANCE BOUNDARY TABLE --\n";
    std::cout << "   ADMIT iff trueReducedCost < threshold - tolerance\n";

    // Five magnitudes, spanning ten orders and both signs. For each, the exact
    // limit (threshold - tolerance) and the two representable doubles either
    // side of it.
    const double thresholds[] = {0.0, 1.0, 1000.0, 1000000.0, -1000000.0};
    const double tol = DIP_RED_COST_EPSILON;

    std::vector<BoundaryRow> rows;
    for (double threshold : thresholds)
    {
        const double limit = threshold - tol;
        rows.push_back({"one ulp BELOW the limit", threshold, tol,
                        std::nextafter(limit, -std::numeric_limits<double>::infinity()),
                        pf_ColumnVerdict::ADMIT});
        rows.push_back({"EXACTLY at the limit", threshold, tol, limit,
                        pf_ColumnVerdict::REJECT_NONIMPROVING});
        rows.push_back({"one ulp ABOVE the limit", threshold, tol,
                        std::nextafter(limit, std::numeric_limits<double>::infinity()),
                        pf_ColumnVerdict::REJECT_NONIMPROVING});
    }

    // A zero tolerance: the test becomes strict less-than against the threshold.
    rows.push_back({"zero tolerance, just below threshold", 5.0, 0.0,
                    std::nextafter(5.0, -std::numeric_limits<double>::infinity()),
                    pf_ColumnVerdict::ADMIT});
    rows.push_back({"zero tolerance, exactly at threshold", 5.0, 0.0, 5.0,
                    pf_ColumnVerdict::REJECT_NONIMPROVING});
    // A LARGER tolerance TIGHTENS the test: the limit moves down, so a column
    // that beats the threshold but not by enough is refused.
    rows.push_back({"tolerance 1.0 tightens: 3.9 beats limit 4.0", 5.0, 1.0, 3.9,
                    pf_ColumnVerdict::ADMIT});
    rows.push_back({"tolerance 1.0 tightens: 4.0 is exactly the limit", 5.0, 1.0, 4.0,
                    pf_ColumnVerdict::REJECT_NONIMPROVING});
    rows.push_back({"tolerance 1.0 tightens: 4.5 beats threshold, not limit", 5.0, 1.0, 4.5,
                    pf_ColumnVerdict::REJECT_NONIMPROVING});
    // A NEGATIVE tolerance LOOSENS it, which is legal and is stated rather than
    // forbidden: the limit moves UP, so a column that does not beat the
    // threshold at all is admitted.
    rows.push_back({"tolerance -1.0 loosens: 5.5 is above threshold 5.0", 5.0, -1.0, 5.5,
                    pf_ColumnVerdict::ADMIT});
    rows.push_back({"tolerance -1.0 loosens: 6.5 is above limit 6.0", 5.0, -1.0, 6.5,
                    pf_ColumnVerdict::REJECT_NONIMPROVING});

    std::printf("      %-42s %-14s %-10s %-26s %s\n",
                "row", "threshold", "tolerance", "trueReducedCost", "verdict");
    for (const BoundaryRow& row : rows)
    {
        const std::vector<double> reducedCost = {row.value};
        const std::vector<int> indices = {0};
        const std::vector<double> values = {1.0};
        const pf_ColumnVerification v = pf_VerifyColumn(
            indices, values, reducedCost, row.threshold, row.tolerance);
        std::printf("      %-42s %-14s %-10s %-26s %s\n",
                    row.label, exact(row.threshold).c_str(), exact(row.tolerance).c_str(),
                    exact(v.trueReducedCost).c_str(), pf_ColumnVerdictName(v.verdict));
        check(v.verdict == row.expected,
              std::string("boundary [") + row.label + " @ threshold " +
                  exact(row.threshold) + "]");
    }
}

//==========================================================================
// 3 -- The stated edge cases: duplicate support, the empty point, malformed.
//==========================================================================

void testDuplicateSupport()
{
    std::cout << "\n-- duplicate support ACCUMULATES (the header states it) --\n";

    const std::vector<double> reducedCost = {-2.0, 5.0};
    const std::vector<int> indices = {0, 0, 1};
    const std::vector<double> values = {1.0, 3.0, 0.5};

    // -2*1 + -2*3 + 5*0.5 = -2 - 6 + 2.5 = -5.5
    const pf_ColumnVerification v =
        pf_VerifyColumn(indices, values, reducedCost, 0.0, DIP_RED_COST_EPSILON);
    std::cout << "      trueReducedCost = " << exact(v.trueReducedCost) << "\n";
    check(v.trueReducedCost == -5.5,
          "a repeated index contributes every time it appears (-2 -6 +2.5 = -5.5)");
    check(v.verdict == pf_ColumnVerdict::ADMIT, "and the accumulated column is admitted");

    // The "keep the last value" alternative would give -2*3 + 5*0.5 = -3.5.
    check(v.trueReducedCost != -3.5,
          "it is NOT the last-value-wins reading, which would give -3.5");
}

void testEmptyPoint()
{
    std::cout << "\n-- the empty point has a DEFINED outcome --\n";

    const std::vector<double> reducedCost = {1.0, 2.0, 3.0};
    const std::vector<int> none;
    const std::vector<double> nothing;

    const pf_ColumnVerification improving =
        pf_VerifyColumn(none, nothing, reducedCost, 5.0, DIP_RED_COST_EPSILON);
    check(improving.trueReducedCost == 0.0, "an empty support sums to exactly 0.0");
    check(improving.verdict == pf_ColumnVerdict::ADMIT,
          "the zero point IMPROVES when 0 < threshold - tolerance");

    const pf_ColumnVerification notImproving =
        pf_VerifyColumn(none, nothing, reducedCost, 0.0, DIP_RED_COST_EPSILON);
    check(notImproving.verdict == pf_ColumnVerdict::REJECT_NONIMPROVING,
          "and does not when it is not: no special case, just the arithmetic");

    // The empty point is not a malformed point: both arrays are empty and
    // consistent.
    check(notImproving.verdict != pf_ColumnVerdict::REJECT_MALFORMED,
          "an empty point is not a malformed point");
}

void testMalformed()
{
    std::cout << "\n-- REJECT_MALFORMED: the verifier distrusts its input --\n";

    const std::vector<double> reducedCost = {1.0, 2.0, 3.0};

    const pf_ColumnVerification sizes = pf_VerifyColumn(
        std::vector<int>{0, 1}, std::vector<double>{1.0}, reducedCost, 5.0, 0.0);
    check(sizes.verdict == pf_ColumnVerdict::REJECT_MALFORMED,
          "indices and values of different lengths: REJECT_MALFORMED");

    const pf_ColumnVerification high = pf_VerifyColumn(
        std::vector<int>{3}, std::vector<double>{1.0}, reducedCost, 5.0, 0.0);
    check(high.verdict == pf_ColumnVerdict::REJECT_MALFORMED,
          "an index at the vector's length: REJECT_MALFORMED, not a read past the end");

    const pf_ColumnVerification negative = pf_VerifyColumn(
        std::vector<int>{-1}, std::vector<double>{1.0}, reducedCost, 5.0, 0.0);
    check(negative.verdict == pf_ColumnVerdict::REJECT_MALFORMED,
          "a negative index: REJECT_MALFORMED");

    // A malformed point is malformed EVEN IF the in-range part would improve --
    // the verifier does not report a verdict about a point it could not read.
    const pf_ColumnVerification mixed = pf_VerifyColumn(
        std::vector<int>{0, 9}, std::vector<double>{-100.0, 1.0}, reducedCost, 5.0, 0.0);
    check(mixed.verdict == pf_ColumnVerdict::REJECT_MALFORMED,
          "a point with one bad index is malformed however good the rest looks");

    // An empty dense vector with a nonempty support is malformed too.
    const pf_ColumnVerification noVector = pf_VerifyColumn(
        std::vector<int>{0}, std::vector<double>{1.0}, std::vector<double>{}, 5.0, 0.0);
    check(noVector.verdict == pf_ColumnVerdict::REJECT_MALFORMED,
          "a support against an empty reduced-cost vector: REJECT_MALFORMED");
}

void testVerdictNames()
{
    std::cout << "\n-- one spelling per verdict --\n";
    check(std::string(pf_ColumnVerdictName(pf_ColumnVerdict::ADMIT)) == "admitted",
          "ADMIT spells 'admitted'");
    check(std::string(pf_ColumnVerdictName(pf_ColumnVerdict::REJECT_NONIMPROVING)) ==
              "rejected_nonimproving",
          "REJECT_NONIMPROVING spells 'rejected_nonimproving' (the farm stamp field)");
    check(std::string(pf_ColumnVerdictName(pf_ColumnVerdict::REJECT_COST_MISMATCH)) ==
              "rejected_cost",
          "REJECT_COST_MISMATCH spells 'rejected_cost' (the farm stamp field)");
    check(std::string(pf_ColumnVerdictName(pf_ColumnVerdict::REJECT_MALFORMED)) ==
              "rejected_malformed",
          "REJECT_MALFORMED spells 'rejected_malformed'");
}

} // namespace

int main()
{
    std::cout << "pf_ColumnVerifier_Tests\n";

    testAdmit();
    testRejectNonimproving();
    testRejectCostMismatch();
    testTheBoundaryTable();
    testDuplicateSupport();
    testEmptyPoint();
    testMalformed();
    testVerdictNames();

    std::cout << "----\n";
    if (g_Failures != 0)
    {
        std::cout << "FAIL  pf_ColumnVerifier_Tests: " << g_Failures
                  << " of " << g_Checks << " check(s) failed\n";
        return 1;
    }
    std::cout << "PASS  pf_ColumnVerifier_Tests: " << g_Checks << " check(s)\n";
    return 0;
}
