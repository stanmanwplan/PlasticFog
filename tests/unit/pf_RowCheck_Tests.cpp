//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_RowCheck_Tests.cpp -- ONE ROW OF A POINT CHECK, JUDGED (pf_RowCheck.h): the activity's outward enclosure decides
// where it can, and the row's exact activity -- the exact sum of its terms' products, each split by the two-product with
// its rounding error kept -- where it cannot. One case per process:
//
//   within          x0 + x1 = 1 at (0.5, 0.5): the whole bracket within the tolerance; nothing settled exactly
//   near_end        1 <= x0 <= 1e9 at 0.5, each side at its own scale: the near end 0.5 below the lower side by more
//                   than 1e-9 is refused, without the exact sum
//   cancellation    2^54 x0 + x1 - 2^54 x2 = 0 at (1, 1, 1): the enclosure cannot tell; the exact activity is 1, beyond
//                   the side by more than 1e-9: refused
//   balance         2^54 x0 + x1 - 2^54 x2 - x3 = 0 at (1, 1, 1, 1): the enclosure cannot tell; the exact activity is 0
//   balance_within  2^54 x0 - x1 - 2^54 x2 >= 0 at (1, 5e-10, 1): exactly -5e-10, within 1e-9: passes, residual 5e-10
//   balance_beyond  the same at (1, 2e-9, 1): exactly -2e-9, beyond 1e-9: refused
//   product_error   0.1 x >= fl(0.1 x 7) at x = 7, no tolerance: the product's rounded value meets the side, its exact
//                   value lies 2^-55 below it; the error of the two-product decides: refused
//   non_finite      a coordinate that is not a number: a violation
//   ranged          1 <= x0 <= 1e9 at 1 - 5e-10 passes at the lower side's 1e-9; at 1 - 2e-9 it is refused, which the
//                   upper side's scale (1e9 x 1e-9 = 1) would have hidden
//   unknown         a product below the exact sum's floor (1e-200 x 1e-200): no exact sum, a violation
//   record          a one-sided row met exactly names the side it is settled on; the record names the check, the
//                   rows settled and refused, and the worst row -- a refused one before any met one

#include "pf_RowCheck.h"

#include <cmath>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

namespace
{

int g_Checks = 0;
int g_Failures = 0;

void check(bool condition, const std::string& what)
{
    ++g_Checks;
    if (!condition) ++g_Failures;
    std::cout << (condition ? "ok    " : "FAIL  ") << what << "\n";
}

const double kTwo54 = 18014398509481984.0;   // 2^54
const double kNoSide = 1.0e30;

pf_RowJudgement judge(const std::vector<double>& coefficients, const std::vector<double>& x, double lower,
                      double tolLower, double upper, double tolUpper)
{
    const auto eachTerm = [&](const auto& add)
    {
        for (std::size_t k = 0U; k < coefficients.size(); ++k) add(coefficients[k], x[k]);
    };
    const pf_RowJudgement judged = pf_JudgeRow(eachTerm, lower > -1.0e20, lower, tolLower, upper < 1.0e20, upper, tolUpper);
    std::cout << std::setprecision(17) << "      violated=" << judged.violated << " settled_exactly=" << judged.settledExactly
              << " finite=" << judged.finite << " enclosure=[" << judged.low << ", " << judged.high << "]"
              << " exact_activity=" << judged.exactActivity << " residual=" << judged.residual
              << " lower_side=" << judged.lowerSide << "\n";
    return judged;
}

void caseWithin()
{
    const pf_RowJudgement j = judge({1.0, 1.0}, {0.5, 0.5}, 1.0, 1.0e-9, 1.0, 1.0e-9);
    check(!j.violated && !j.settledExactly && j.residual < 1.0e-15,
          "the whole bracket within the tolerance passes, by the enclosure alone (its width the only residual)");
}

void caseNearEnd()
{
    const pf_RowJudgement j = judge({1.0}, {0.5}, 1.0, 1.0e-9, 1.0e9, 1.0);
    check(j.violated && !j.settledExactly && j.lowerSide && j.residual == 0.5,
          "the near end beyond the side by more than the tolerance is refused, by the enclosure alone");
}

void caseCancellation()
{
    const pf_RowJudgement j = judge({kTwo54, 1.0, -kTwo54}, {1.0, 1.0, 1.0}, 0.0, 1.0e-9, 0.0, 1.0e-9);
    check(j.low < -1.0e-9 && j.high > 1.0e-9, "the enclosure of 2^54 + 1 - 2^54 cannot tell");
    check(j.violated && j.settledExactly && j.exactActivity == 1.0 && !j.lowerSide && j.residual == 1.0,
          "the exact activity, 1, is beyond the side by more than 1e-9: refused");
}

void caseBalance()
{
    const pf_RowJudgement j = judge({kTwo54, 1.0, -kTwo54, -1.0}, {1.0, 1.0, 1.0, 1.0}, 0.0, 1.0e-9, 0.0, 1.0e-9);
    check(j.low < -1.0e-9 || j.high > 1.0e-9, "the enclosure of a balance row whose large terms cancel cannot tell");
    check(!j.violated && j.settledExactly && j.exactActivity == 0.0 && j.residual == 0.0,
          "its exact activity is 0: the row is met");
}

void caseBalanceWithin()
{
    const pf_RowJudgement j = judge({kTwo54, -1.0, -kTwo54}, {1.0, 5.0e-10, 1.0}, 0.0, 1.0e-9, kNoSide, 0.0);
    check(!j.violated && j.settledExactly && j.exactActivity == -5.0e-10 && j.lowerSide && j.residual == 5.0e-10,
          "an exact activity 5e-10 below the side is within 1e-9: met, the residual recorded");
}

void caseBalanceBeyond()
{
    const pf_RowJudgement j = judge({kTwo54, -1.0, -kTwo54}, {1.0, 2.0e-9, 1.0}, 0.0, 1.0e-9, kNoSide, 0.0);
    check(j.violated && j.settledExactly && j.exactActivity == -2.0e-9 && j.lowerSide && j.residual == 2.0e-9,
          "an exact activity 2e-9 below the side is beyond 1e-9: refused");
}

void caseProductError()
{
    const double side = 0.1 * 7.0;   // the product rounded: 0.70000000000000007; the exact product of the doubles lies 2^-55 below
    const double error = std::fma(0.1, 7.0, -side);
    std::cout << std::setprecision(17) << "      fl(0.1 x 7) = " << side << ", its rounding error " << error << "\n";
    check(error < 0.0, "the product's rounding error is negative");
    const pf_RowJudgement j = judge({0.1}, {7.0}, side, 0.0, kNoSide, 0.0);
    check(j.violated && j.settledExactly && j.lowerSide,
          "with no tolerance the exact activity, below the rounded product, is beyond the side: refused");
}

void caseNonFinite()
{
    const pf_RowJudgement j = judge({1.0, 1.0}, {std::numeric_limits<double>::quiet_NaN(), 0.0}, 0.0, 1.0e-9, 1.0, 1.0e-9);
    check(j.violated && !j.finite && std::isinf(j.residual), "a coordinate that is not a number is a violation");
}

void caseRanged()
{
    const pf_RowJudgement within = judge({1.0}, {1.0 - 5.0e-10}, 1.0, 1.0e-9, 1.0e9, 1.0);
    check(!within.violated && within.lowerSide && within.residual > 0.0 && within.residual < 1.0e-9,
          "5e-10 below the lower side passes at the lower side's 1e-9");
    const pf_RowJudgement beyond = judge({1.0}, {1.0 - 2.0e-9}, 1.0, 1.0e-9, 1.0e9, 1.0);
    check(beyond.violated && beyond.lowerSide, "2e-9 below it is refused, as the farther side's scale of 1 would not");
}

// A SIDE PLUS ITS TOLERANCE IS ONE ROUNDED SUM. The row x <= 1 at x = 1 + 1e-9 (the double 1.0000000010000000827)
// with the tolerance 1e-9: x - 1 = 1.0000000827e-9 exactly, beyond 1e-9, while 1 + 1e-9 rounds to x itself, so a
// comparison of the bracket's far end with that sum finds nothing beyond. The mirror: the row x >= 2 at x = 2 - 1e-9
// (the double 1.999999999, 1.0000000827e-9 below the side), where 2 - 1e-9 rounds to x itself. Both are settled
// exactly and refused; a point exactly at the side plus its tolerance (x = 1 + 2^-30 against 2^-30) is met.
void caseRoundedLimit()
{
    const double above = 1.0 + 1.0e-9;
    const pf_RowJudgement upper = judge({1.0}, {above}, -kNoSide, 0.0, 1.0, 1.0e-9);
    check(upper.violated && !upper.lowerSide && upper.residual == above - 1.0,
          "1 + 1e-9 against x <= 1 at 1e-9: beyond by 1.0000000827e-9, refused");
    const double below = 2.0 - 1.0e-9;
    const pf_RowJudgement lower = judge({1.0}, {below}, 2.0, 1.0e-9, kNoSide, 0.0);
    check(lower.violated && lower.lowerSide && lower.residual == 2.0 - below,
          "2 - 1e-9 against x >= 2 at 1e-9: beyond by 1.0000000827e-9, refused");
    const double tolerance = std::ldexp(1.0, -30);
    const pf_RowJudgement at = judge({1.0}, {1.0 + tolerance}, -kNoSide, 0.0, 1.0, tolerance);
    check(!at.violated, "exactly at the side plus its tolerance: met");
}

void caseUnknown()
{
    const pf_RowJudgement j = judge({1.0e-200}, {1.0e-200}, 0.0, 0.0, kNoSide, 0.0);
    check(j.settledExactly && j.violated, "a product below the exact sum's floor leaves no exact sum: a violation");
}

void caseRecord()
{
    // a one-sided row (>= 0, no upper side) met exactly: the judgement names the lower side, the record its tolerance
    const auto terms = [&](const auto& add) { add(kTwo54, 1.0); add(1.0, 1.0); add(-kTwo54, 1.0); };
    const pf_RowJudgement met = pf_JudgeRow(terms, true, 0.0, 1.0e-9, false, kNoSide, 1.0e21);
    check(met.settledExactly && !met.violated && met.lowerSide && met.residual == 0.0 && met.exactActivity == 1.0,
          "a one-sided row met exactly names the side it was settled on");
    const pf_RowJudgement refused = pf_JudgeRow(terms, true, 0.0, 1.0e-9, true, 0.0, 1.0e-9);
    check(refused.settledExactly && refused.violated, "the same terms on an equality row at 0 are refused");
    const auto recordOf = [](const pf_RowExactTally& tally)
    {
        std::ostringstream captured;
        std::streambuf* const saved = std::cout.rdbuf(captured.rdbuf());
        tally.record("strict_point", 1038ULL);
        std::cout.rdbuf(saved);
        std::cout << "      " << captured.str() << (captured.str().empty() ? "(nothing written)\n" : "");
        return captured.str();
    };
    pf_RowExactTally metOnly;
    metOnly.add(met, "core:rmp_cst@a", met.lowerSide ? 1.0e-9 : 1.0e21);
    check(recordOf(metOnly) == "PF_ROW_CHECK event=settled_exactly check=strict_point service=1038 rows=1 refused=0 "
                               "worst_row=core:rmp_cst@a exact_activity=1 residual=0 tolerance=1.0000000000000001e-09\n",
          "the record names the check, the service, the rows settled and refused, and the row with its side's tolerance");
    pf_RowExactTally both;
    both.add(met, "core:rmp_cst@a", 1.0e-9);
    both.add(refused, "core:other", 1.0e-9);
    check(recordOf(both) == "PF_ROW_CHECK event=settled_exactly check=strict_point service=1038 rows=2 refused=1 "
                            "worst_row=core:other exact_activity=1 residual=1 tolerance=1.0000000000000001e-09\n",
          "the worst row it names is a refused one before any met one");
    check(recordOf(pf_RowExactTally()).empty(), "a call that settled nothing writes nothing");
}
} // namespace

int main(int argc, char** argv)
{
    const std::string which = (argc > 1) ? argv[1] : "";
    if (which == "within") caseWithin();
    else if (which == "near_end") caseNearEnd();
    else if (which == "cancellation") caseCancellation();
    else if (which == "balance") caseBalance();
    else if (which == "balance_within") caseBalanceWithin();
    else if (which == "balance_beyond") caseBalanceBeyond();
    else if (which == "product_error") caseProductError();
    else if (which == "non_finite") caseNonFinite();
    else if (which == "ranged") caseRanged();
    else if (which == "unknown") caseUnknown();
    else if (which == "rounded_limit") caseRoundedLimit();
    else if (which == "record") caseRecord();
    else
    {
        std::cout << "usage: pf_RowCheck_Tests <case> (the cases are listed at the head of the source)\n";
        return 2;
    }
    std::cout << g_Checks << " checks, " << g_Failures << " failed\n";
    return g_Failures == 0 ? 0 : 1;
}
