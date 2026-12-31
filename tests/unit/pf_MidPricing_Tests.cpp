//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_MidPricing_Tests -- the MID injection math, checked against hand
// computation before any constellation runs.
//
// WHY THIS TEST EXISTS AND WHAT IT IS FOR.
//
// A mid answers its parent with a COLUMN. A column that is merely suboptimal
// is not a visible failure: it is a well-formed reply that the parent will
// price, and the campaign will converge to the wrong answer while every
// service reports success. There is no runtime signal to catch that. The only
// place it can be caught is here, against a feasible set small enough to
// enumerate by hand.
//
// ============================ THE FIXTURE ==================================
//
// tests/fixtures/pf003m/M_rmp.zpl. Seven binary variables:
//
//   INTERFACE (priced by the root, matched by full name):
//     PICK$1048$m1  PICK$1048$m2  PICK$1048$m3
//   INNER (never priced; must be zeroed by the injection):
//     CPICK$10048$p1  CPICK$10048$p2      (child C1)
//     CPICK$10038$q1  CPICK$10038$q2      (child C2)
//
// Structure: each child picks exactly one of its two choices; exactly one mid
// option is reported; option o forces the inner choices it is made of; and
// M's inner coupling row forbids p1 and q1 together.
//
//   m1 = (p1, q2)      m2 = (p2, q1)      m3 = (p2, q2)
//   forbidden: (p1, q1)
//
// So M's FEASIBLE SET IN INTERFACE SPACE is exactly three points -- the three
// unit vectors e(m1), e(m2), e(m3) -- and an inner campaign under reduced
// costs rc returns argmin over those three of rc . PICK.
//
// ======================= THE HAND COMPUTATION ==============================
//
// CASE A.  rc = { m1: 1.0, m2: 3.0, m3: 2.0 }
//
//     e(m1):  1.0*1 + 3.0*0 + 2.0*0  =  1.0     <-- minimum
//     e(m2):  1.0*0 + 3.0*1 + 2.0*0  =  3.0
//     e(m3):  1.0*0 + 3.0*0 + 2.0*1  =  2.0
//
//   argmin = e(m1), unique (1.0 < 2.0 < 3.0).
//   EXPECT  PICK$1048$m1 = 1, m2 = 0, m3 = 0, innerObjective = 1.0
//
// CASE B.  rc = { m1: 4.0, m2: -2.0, m3: 5.0 }
//
//     e(m1):  4.0
//     e(m2): -2.0                              <-- minimum
//     e(m3):  5.0
//
//   argmin = e(m2), unique (-2.0 < 4.0 < 5.0).
//   EXPECT  PICK$1048$m2 = 1, m1 = 0, m3 = 0, innerObjective = -2.0
//
// The two cases FLIP the basis: a different option wins and a different
// objective results, so a stuck implementation that always returns the same
// column cannot pass both.
//
// ==================== WHY THE FIXTURE HAS A NATIVE COST ====================
//
// M_rmp.zpl carries a native inner objective of 10.0 on CPICK$10048$p1. The
// D8 ruling is that an inner campaign sets the objective to the arriving
// reduced costs on matched interface columns and 0.0 on EVERY other column.
// If an implementation kept the compiled native costs, case A would become
//
//     e(m1) -> needs p1:  1.0 + 10.0 = 11.0
//     e(m2):               3.0
//     e(m3):               2.0          <-- it would return m3
//
// so a failure to apply the zeroing ruling changes case A's answer from m1 to
// m3 and this test fails. That is the whole reason the coefficient is there.
// It is confirmed against the vendored SYMPHONY binary, independently of this test
// itself: the priced model returns m1 (cost 1.0), and the not-zeroed control
// returns m3 (cost 2.0).

#include "pf_MidPricing.h"
#include "pf_DipCaps.h"

// For the column-provenance assertion below: DIP's own parameter block is what
// the check reads, so this target names DecompApp/UtilParameters directly --
// the same two headers pf_MidPricing.cpp itself uses.
#include <coin/DecompApp.h>
#include <coin/UtilParameters.h>
#include <coin/AlpsDecompParam.h>
#include <coin/Alps.h>   // AlpsExitStatus, the exit a campaign's result carries

#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace
{

int g_checks = 0;
int g_failures = 0;

void check(bool condition, const std::string& what)
{
    ++g_checks;
    if (!condition)
    {
        ++g_failures;
        std::cout << "  FAIL: " << what << "\n";
    }
}

// 1e-9 as the task specifies. The optima here are exact integers and exact
// sums of the supplied costs, so this is a real tolerance and not a hedge.
void checkClose(double produced, double expected, const std::string& what)
{
    ++g_checks;
    if (!(std::fabs(produced - expected) <= 1.0e-9))
    {
        ++g_failures;
        std::cout << "  FAIL: " << what << " -- expected " << expected
                  << ", produced " << produced << "\n";
    }
}

std::string g_fixtureDir;

std::string readFile(const std::string& path)
{
    std::ifstream in(path.c_str(), std::ios::binary);
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

pf_MidInnerArtifacts fixtureArtifacts()
{
    pf_MidInnerArtifacts artifacts;
    artifacts.workingDir = g_fixtureDir;
    artifacts.mpsFileName = "M_rmp.mps";
    artifacts.blockFileName = "M_rmp.block";
    return artifacts;
}

const char* const kM1 = "PICK$1048$m1";
const char* const kM2 = "PICK$1048$m2";
const char* const kM3 = "PICK$1048$m3";

// The fixture mid's interface: the three columns that belong to none of its
// children's blocks.
std::set<std::string> fixtureInterface()
{
    return std::set<std::string>{kM1, kM2, kM3};
}

double valueOf(const pf_MidColumn& column, const std::string& name)
{
    const auto found = column.interfaceValuesByName.find(name);
    return found == column.interfaceValuesByName.end() ? -1.0e300 : found->second;
}

//---------------------------------------------------------------------------
// The column map, read from the fixture's own compiled table.
//---------------------------------------------------------------------------
bool loadColumnMap(std::unordered_map<std::string, int>& columnMap)
{
    const std::string tbl = readFile(g_fixtureDir + "/M_rmp.tbl");
    if (tbl.empty())
    {
        std::cout << "  FAIL: could not read " << g_fixtureDir << "/M_rmp.tbl\n";
        ++g_failures;
        ++g_checks;
        return false;
    }
    const pf_Status status = readColumnMapFromTbl(tbl, columnMap);
    check(status.ok(), "the inner column map was read from the compiled table");
    check(columnMap.size() == 7U,
          "the inner model declares 7 columns, got " + std::to_string(columnMap.size()));
    check(columnMap.count(kM1) == 1U, "the table declares PICK$1048$m1");
    check(columnMap.count("CPICK$10048$p1") == 1U, "the table declares CPICK$10048$p1");
    return status.ok();
}

//---------------------------------------------------------------------------
// The zeroing ruling, asserted directly on the built vector rather than
// inferred from a solve.
//---------------------------------------------------------------------------
void testInjectionZeroesEveryNonInterfaceColumn(
    const std::unordered_map<std::string, int>& columnMap)
{
    std::cout << "-- injection: reduced costs on matched columns, 0.0 everywhere else\n";

    std::vector<std::pair<std::string, double>> reducedCosts;
    reducedCosts.emplace_back(kM1, 1.0);
    reducedCosts.emplace_back(kM2, 3.0);
    reducedCosts.emplace_back(kM3, 2.0);

    std::vector<double> objective;
    std::vector<std::string> matched;
    const pf_Status status =
        buildInjectedObjective(columnMap, reducedCosts, 7, objective, matched);

    check(status.ok(), "the injected objective was built");
    check(objective.size() == 7U, "the injected objective spans every inner column");
    check(matched.size() == 3U, "exactly the three interface names matched");

    if (objective.size() == 7U)
    {
        checkClose(objective[columnMap.at(kM1)], 1.0, "m1 carries its reduced cost");
        checkClose(objective[columnMap.at(kM2)], 3.0, "m2 carries its reduced cost");
        checkClose(objective[columnMap.at(kM3)], 2.0, "m3 carries its reduced cost");

        // The ruling. The fixture's compiled objective puts 10.0 on
        // CPICK$10048$p1; the injected vector must put 0.0 there.
        checkClose(objective[columnMap.at("CPICK$10048$p1")], 0.0,
                   "the inner column carrying a native cost of 10.0 is zeroed");
        checkClose(objective[columnMap.at("CPICK$10048$p2")], 0.0, "CPICK$10048$p2 is zeroed");
        checkClose(objective[columnMap.at("CPICK$10038$q1")], 0.0, "CPICK$10038$q1 is zeroed");
        checkClose(objective[columnMap.at("CPICK$10038$q2")], 0.0, "CPICK$10038$q2 is zeroed");
    }
}

//---------------------------------------------------------------------------
// THE ANSWER IS KEYED ON THE INTERFACE, NOT ON THE NAMES THAT ARRIVED.
//
// A parent sends only its non-zero prices. Here it sends m2 at 5.0 and m3 at
// 6.0 and nothing for m1, whose price is therefore zero: the campaign picks
// m1 (objective 0.0), the one column the request did not name. An answer
// keyed on the names that arrived would carry m2 = 0 and m3 = 0 and lose the
// chosen column.
//---------------------------------------------------------------------------
void testAnswerIsKeyedOnTheInterface(const std::unordered_map<std::string, int>& columnMap)
{
    std::cout << "-- a sparse request: rc = { m2: 5.0, m3: 6.0 } (m1 not named) -> m1, objective 0.0\n";

    std::vector<std::pair<std::string, double>> reducedCosts;
    reducedCosts.emplace_back(kM2, 5.0);
    reducedCosts.emplace_back(kM3, 6.0);

    pf_MidColumn column;
    const pf_Status status = computeMidColumn(
        fixtureArtifacts(), columnMap, reducedCosts, fixtureInterface(), pf_MidPricingPolicy(), column);
    check(status.ok(), "the sparse request's campaign succeeded");
    if (!status.ok()) return;

    std::cout << "        interface values reported = " << column.interfaceValuesByName.size()
              << ", m1 = " << valueOf(column, kM1) << "\n";
    check(column.interfaceValuesByName.count(kM1) == 1U,
          "the column the request did not name is in the answer: the key set is the interface");
    checkClose(valueOf(column, kM1), 1.0, "and it is the column the campaign chose (m1 = 1)");
    check(column.interfaceValuesByName.size() == 3U, "all three interface columns are reported");
    checkClose(column.innerObjective, 0.0, "the chosen column's price is the unnamed column's: 0.0");

    // and no column that is not of the interface goes up
    std::set<std::string> narrow;
    narrow.insert(kM1);
    pf_MidColumn narrowColumn;
    const pf_Status narrowStatus = computeMidColumn(
        fixtureArtifacts(), columnMap, reducedCosts, narrow, pf_MidPricingPolicy(), narrowColumn);
    check(narrowStatus.ok() && narrowColumn.interfaceValuesByName.size() == 1U
              && narrowColumn.interfaceValuesByName.count(kM1) == 1U,
          "an interface of one column is answered with that column alone, though two other names arrived");
}

//---------------------------------------------------------------------------
// THE RESULT SAYS HOW THE SEARCH ENDED.
//
// A campaign's result carries DIP's own exit, and any limit's exit -- nodes
// (how the price cap binds), time, solutions -- marks its column truncated.
// No document this loader can read makes a limit bind (it reads pf003m's
// compiled M_rmp only), so the limit exits are held on the rule the campaign
// applies, and the exit a converged campaign reports on the campaign itself.
//---------------------------------------------------------------------------
void testResultSaysHowTheSearchEnded(const std::unordered_map<std::string, int>& columnMap)
{
    std::cout << "-- the result carries the search's exit, and a limit's exit is a truncation\n";

    check(pf_MidExitIsALimit(AlpsExitStatusTimeLimit), "a search a time limit ended left a truncated column");
    check(pf_MidExitIsALimit(AlpsExitStatusNodeLimit), "so did one the node limit ended (how the price cap binds)");
    check(pf_MidExitIsALimit(AlpsExitStatusSolLimit), "and one a solution limit ended");
    check(!pf_MidExitIsALimit(AlpsExitStatusOptimal), "a search that ran to its end did not");

    pf_MidColumn fresh;
    check(fresh.innerExit == -1, "a result no campaign has filled says no exit");

    std::vector<std::pair<std::string, double>> reducedCosts;
    reducedCosts.emplace_back(kM1, 1.0);
    reducedCosts.emplace_back(kM2, 3.0);
    reducedCosts.emplace_back(kM3, 2.0);
    pf_MidColumn column;
    const pf_Status status = computeMidColumn(
        fixtureArtifacts(), columnMap, reducedCosts, fixtureInterface(), pf_MidPricingPolicy(), column);
    check(status.ok(), "the campaign succeeded");
    if (!status.ok()) return;
    std::cout << "        innerExit = " << column.innerExit << " (AlpsExitStatusOptimal = " << AlpsExitStatusOptimal << ")\n";
    check(column.innerExit == AlpsExitStatusOptimal,
          "a converged campaign's result says it ended Optimal");
    check(column.innerTruncated == pf_MidExitIsALimit(column.innerExit),
          "and its truncation mark is the rule's reading of that exit");
}

//---------------------------------------------------------------------------
// Case A -- see the hand computation in the file header.
//---------------------------------------------------------------------------
void testHandComputedCaseA(const std::unordered_map<std::string, int>& columnMap)
{
    std::cout << "-- case A: rc = { m1: 1.0, m2: 3.0, m3: 2.0 } -> m1, objective 1.0\n";

    std::vector<std::pair<std::string, double>> reducedCosts;
    reducedCosts.emplace_back(kM1, 1.0);
    reducedCosts.emplace_back(kM2, 3.0);
    reducedCosts.emplace_back(kM3, 2.0);

    pf_MidColumn column;
    const pf_Status status = computeMidColumn(
        fixtureArtifacts(), columnMap, reducedCosts, fixtureInterface(), pf_MidPricingPolicy(), column);

    check(status.ok(), "case A: the inner campaign succeeded");
    if (!status.ok())
    {
        std::cout << "        error: "
                  << (status.error() ? status.error()->message : std::string("(none)"))
                  << "\n";
        return;
    }

    check(column.interfaceValuesByName.size() == 3U,
          "case A: exactly the three interface columns are reported");

    checkClose(valueOf(column, kM1), 1.0, "case A: PICK$1048$m1");
    checkClose(valueOf(column, kM2), 0.0, "case A: PICK$1048$m2");
    checkClose(valueOf(column, kM3), 0.0, "case A: PICK$1048$m3");
    checkClose(column.innerObjective, 1.0, "case A: innerObjective");

    check(!column.innerTruncated,
          "case A: a converged campaign is not reported as truncated");
}

//---------------------------------------------------------------------------
// Case B -- the basis flip.
//---------------------------------------------------------------------------
void testHandComputedCaseB(const std::unordered_map<std::string, int>& columnMap)
{
    std::cout << "-- case B: rc = { m1: 4.0, m2: -2.0, m3: 5.0 } -> m2, objective -2.0\n";

    std::vector<std::pair<std::string, double>> reducedCosts;
    reducedCosts.emplace_back(kM1, 4.0);
    reducedCosts.emplace_back(kM2, -2.0);
    reducedCosts.emplace_back(kM3, 5.0);

    pf_MidColumn column;
    const pf_Status status = computeMidColumn(
        fixtureArtifacts(), columnMap, reducedCosts, fixtureInterface(), pf_MidPricingPolicy(), column);

    check(status.ok(), "case B: the inner campaign succeeded");
    if (!status.ok())
    {
        std::cout << "        error: "
                  << (status.error() ? status.error()->message : std::string("(none)"))
                  << "\n";
        return;
    }

    checkClose(valueOf(column, kM1), 0.0, "case B: PICK$1048$m1");
    checkClose(valueOf(column, kM2), 1.0, "case B: PICK$1048$m2");
    checkClose(valueOf(column, kM3), 0.0, "case B: PICK$1048$m3");
    checkClose(column.innerObjective, -2.0, "case B: innerObjective");

    check(!column.innerTruncated,
          "case B: a converged campaign is not reported as truncated");
}

//---------------------------------------------------------------------------
// A wire name with no inner column is a structured error, and EVERY such name
// is collected rather than the first.
//---------------------------------------------------------------------------
void testUnmatchedNameIsAStructuredError(
    const std::unordered_map<std::string, int>& columnMap)
{
    std::cout << "-- a reduced-cost name the inner model does not declare is refused\n";

    std::vector<std::pair<std::string, double>> reducedCosts;
    reducedCosts.emplace_back(kM1, 1.0);
    reducedCosts.emplace_back("PICK$1048$NOT_A_COLUMN", 2.0);
    reducedCosts.emplace_back("PICK$1048$ALSO_MISSING", 3.0);

    std::vector<double> objective;
    std::vector<std::string> matched;
    const pf_Status status =
        buildInjectedObjective(columnMap, reducedCosts, 7, objective, matched);

    check(!status.ok(), "an unmatched name fails rather than being dropped");
    if (status.error())
    {
        check(status.error()->code == std::string(pf_ErrorCodes::MappingFailed),
              "the failure is data.mapping_failed, got " + status.error()->code);

        // Both names, not just the first: the whole disagreement is reported
        // at once.
        const auto detail = status.error()->context.details.find("unmatched_names");
        const bool haveDetail = detail != status.error()->context.details.end();
        check(haveDetail, "the error names the unmatched columns");
        if (haveDetail)
        {
            check(detail->second.find("NOT_A_COLUMN") != std::string::npos,
                  "the first unmatched name is reported");
            check(detail->second.find("ALSO_MISSING") != std::string::npos,
                  "the second unmatched name is reported too, not just the first");
        }
    }

    // And the whole campaign refuses, rather than pricing a partial interface.
    pf_MidColumn column;
    const pf_Status campaign = computeMidColumn(
        fixtureArtifacts(), columnMap, reducedCosts, fixtureInterface(), pf_MidPricingPolicy(), column);
    check(!campaign.ok(), "the campaign itself refuses an unmatched interface");
}

//---------------------------------------------------------------------------
// The policy mapping, and innerTruncated as a MEASUREMENT.
//---------------------------------------------------------------------------
void testPolicyMapping()
{
    std::cout << "-- innerSolvePolicy maps onto TotalPriceItersLimit\n";

    pf_MidPricingPolicy converged;
    check(pf_MidPricingPolicy::fromAttributes("converged", "", converged).ok(),
          "converged parses");
    check(converged.totalPriceItersLimit() == 0,
          "converged imposes no limit (leaves DIP's COIN_INT_MAX)");

    pf_MidPricingPolicy absent;
    check(pf_MidPricingPolicy::fromAttributes("", "", absent).ok(),
          "an absent policy attribute parses as the converged default");
    check(absent.kind == pf_InnerSolvePolicyKind::Converged,
          "an absent policy attribute means converged");

    pf_MidPricingPolicy single;
    check(pf_MidPricingPolicy::fromAttributes("single_iteration", "", single).ok(),
          "single_iteration parses");
    check(single.totalPriceItersLimit() == 1,
          "single_iteration imposes TotalPriceItersLimit = 1");

    pf_MidPricingPolicy bounded;
    check(pf_MidPricingPolicy::fromAttributes("bounded_iterations", "3", bounded).ok(),
          "bounded_iterations parses with its bound");
    check(bounded.totalPriceItersLimit() == 3,
          "bounded_iterations imposes TotalPriceItersLimit = its bound");

    pf_MidPricingPolicy unbounded;
    check(!pf_MidPricingPolicy::fromAttributes("bounded_iterations", "0", unbounded).ok(),
          "bounded_iterations without a positive bound is refused");

    pf_MidPricingPolicy nonsense;
    check(!pf_MidPricingPolicy::fromAttributes("as_fast_as_possible", "", nonsense).ok(),
          "an unrecognized policy is refused rather than silently run unbounded");

    // The inner bound. The codec validates the bound as a
    // 64-bit count; the loop counts in an int (DIP's TotalPriceItersLimit). A
    // bound above INT_MAX is CLAMPED to INT_MAX, never wrapped: 4294967297 is
    // not 1 and 4294967296 is not 0 (0 would mean "impose nothing").
    pf_MidPricingPolicy wraps;
    check(pf_MidPricingPolicy::fromAttributes("bounded_iterations", "4294967297", wraps).ok(),
          "bounded_iterations parses a 64-bit bound (4294967297)");
    std::cout << "      4294967297 -> totalPriceItersLimit()=" << wraps.totalPriceItersLimit() << "\n";
    check(wraps.totalPriceItersLimit() == 2147483647,
          "4294967297 is clamped to the loop's maximum 2147483647, not wrapped to 1");
    pf_MidPricingPolicy zeroWrap;
    check(pf_MidPricingPolicy::fromAttributes("bounded_iterations", "4294967296", zeroWrap).ok(),
          "bounded_iterations parses 4294967296");
    std::cout << "      4294967296 -> totalPriceItersLimit()=" << zeroWrap.totalPriceItersLimit() << "\n";
    check(zeroWrap.totalPriceItersLimit() == 2147483647,
          "4294967296 is clamped to 2147483647, not wrapped to 0 (no limit)");
    check(wraps.iterationBoundClamped() && zeroWrap.iterationBoundClamped(),
          "both are reported clamped (the caller stamps PF_CAP_CLAMPED ... loop=inner)");
    pf_MidPricingPolicy small;
    check(pf_MidPricingPolicy::fromAttributes("bounded_iterations", "2", small).ok()
              && small.totalPriceItersLimit() == 2 && !small.iterationBoundClamped(),
          "a small bound is unchanged and not clamped");
    pf_MidPricingPolicy atMax;
    check(pf_MidPricingPolicy::fromAttributes("bounded_iterations", "2147483647", atMax).ok()
              && atMax.totalPriceItersLimit() == 2147483647 && !atMax.iterationBoundClamped(),
          "INT_MAX itself is a count the loop holds, not clamped");

    // THIS mid's own bound (pf.limits.innerIterationBound)
    // over the document-global policy. A per-binding bound makes the policy
    // bounded_iterations with that bound, whatever the document says; no
    // per-binding bound leaves the document's policy exactly as it is.
    pf_MidPricingPolicy overConverged;
    check(pf_MidPricingPolicy::fromAttributes("converged", "", "1", overConverged).ok()
              && overConverged.kind == pf_InnerSolvePolicyKind::BoundedIterations
              && overConverged.totalPriceItersLimit() == 1,
          "a per-binding bound 1 under a converged document is bounded_iterations, bound 1");
    pf_MidPricingPolicy overBounded;
    check(pf_MidPricingPolicy::fromAttributes("bounded_iterations", "5", "2", overBounded).ok()
              && overBounded.totalPriceItersLimit() == 2,
          "the per-binding bound 2 wins over the document's bound 5");
    pf_MidPricingPolicy overSingle;
    check(pf_MidPricingPolicy::fromAttributes("single_iteration", "", "3", overSingle).ok()
              && overSingle.totalPriceItersLimit() == 3,
          "the per-binding bound 3 wins over a single_iteration document");
    pf_MidPricingPolicy noLimit;
    check(pf_MidPricingPolicy::fromAttributes("converged", "", "", noLimit).ok()
              && noLimit.kind == pf_InnerSolvePolicyKind::Converged
              && noLimit.totalPriceItersLimit() == 0,
          "no per-binding bound leaves the document's converged policy unchanged");
    pf_MidPricingPolicy badLimit;
    check(!pf_MidPricingPolicy::fromAttributes("converged", "", "0", badLimit).ok(),
          "a per-binding bound of 0 is refused by the bounded arm's own rule");
}

// THE MID'S PACKAGING SEAM for an inner campaign that ended
// Infeasible. The manager feeds the reply rule the Infeasible terminal as the
// campaign's convergence: `proven` is the confirmed claim (the verdict); a
// truncated child or an unproven inner claim keeps the failure.
void testInnerInfeasibleIsAClaimOnlyOverExactChildren()
{
    check(std::string(pf_MidReplyToken(false, true, true)) == PF_CLAIM_TOKEN_PROVEN,
          "inner Infeasible, clean census -> proven: the confirmed claim");
    check(std::string(pf_MidReplyToken(true, true, true)) != PF_CLAIM_TOKEN_PROVEN,
          "inner Infeasible with a truncated column -> not proven: the failure (inner_truncated)");
    check(std::string(pf_MidReplyToken(false, true, false)) == PF_CLAIM_TOKEN_UNPROVEN,
          "inner Infeasible with an unproven inner claim -> unproven: the failure");
}

// THE TRUTHFUL RULE, and why this case expects FALSE.
//
// innerTruncated is DIP's own NodeLimit exit, the service's rule, and the
// mirror follows it. A cap of N prices max(N, phaseIRounds + 1)
// rounds: this campaign's Phase I takes two, so a bound of 1 prices 3 calls
// and the campaign CONVERGES -- Alps exits Optimal, the cap never bound. A
// `true` off the counter (3 >= 1) would be an over-report. The `true` half is
// proven where a cap does bind, at the service (probe-d3-narrow-bottom's mid
// under single_iteration: NodeLimit at 2 calls); no document this loader can
// read makes the cap bite, because it reads pf003m's compiled M_rmp only.
void testBoundedPolicyThatConvergesIsNotTruncated(
    const std::unordered_map<std::string, int>& columnMap)
{
    std::cout << "-- a bounded campaign that converges inside its cap reports innerTruncated = false\n";

    std::vector<std::pair<std::string, double>> reducedCosts;
    reducedCosts.emplace_back(kM1, 1.0);
    reducedCosts.emplace_back(kM2, 3.0);
    reducedCosts.emplace_back(kM3, 2.0);

    pf_MidPricingPolicy bounded;
    bounded.kind = pf_InnerSolvePolicyKind::BoundedIterations;
    bounded.iterationBound = 1U;

    pf_MidColumn column;
    const pf_Status status =
        computeMidColumn(fixtureArtifacts(), columnMap, reducedCosts, fixtureInterface(), bounded, column);

    // The bound is the point of the case, not the column: a truncated campaign
    // is entitled to return a worse column than a converged one.
    check(status.ok(), "the bounded campaign completed");
    if (!status.ok())
    {
        std::cout << "        error: "
                  << (status.error() ? status.error()->message : std::string("(none)"))
                  << "\n";
        return;
    }
    std::cout << "        priceCallsTotal = " << column.pricingIterations
              << ", limit = 1\n";
    check(!column.innerTruncated,
          "a bounded campaign that converged (Phase I outran the cap; DIP exited "
          "Optimal) is NOT reported as truncated");
}

//---------------------------------------------------------------------------
// Case C -- THE EMPTY REDUCED-COST VECTOR.
//
// "Every reduced cost on your columns is zero -- return any point of your
// feasible set."  computeMidColumn() ACCEPTS that message, as do the two
// other faces a mid answers on: it is the NORMAL FIRST REQUEST at every
// level, because with InitVarsLimit=0 every
// DIP campaign opens in Phase I, where the reduced cost of a block's columns
// is -u.A'' against the artificials' duals, and a block whose coupling rows
// carry no Phase-I dual is priced by exactly this vector.  The parent
// publishes only its NON-ZERO reduced costs, so "all zero" arrives as "none".
//
// A LEAF answers it -- it zeroes every objective coefficient and applies the
// arrivals, so an empty vector IS an all-zero objective -- and so does a mid.
//
// WHAT THE ANSWER MUST BE, and why the check is written the way it is: with a
// zero objective every feasible point is optimal, so pinning ONE of them would
// pin whichever vertex this build of CBC happens to reach.  The contract is
// (i) it succeeds, (ii) it reports the whole interface, (iii) the point is a
// real point of the inner feasible set -- one of the three unit vectors, since
// M_rmp's inner model picks exactly one m -- and (iv) innerObjective is 0.0.
//
// (iv) IS ALSO THE D8 TRAP, still armed.  pf003m's mid carries a NATIVE
// objective whose optimum is 10.0.  An implementation that let the compiled
// objective survive the injection would return 10.0 here, not 0.0, and would
// do it while looking like a successful campaign.
//---------------------------------------------------------------------------
void testEmptyReducedCostsArePricedAsAllZero(
    const std::unordered_map<std::string, int>& columnMap)
{
    std::cout << "-- case C: rc = {} (all zero) -> any feasible point, objective 0.0\n";

    const std::vector<std::pair<std::string, double>> reducedCosts;   // EMPTY

    pf_MidColumn column;
    const pf_Status status = computeMidColumn(
        fixtureArtifacts(), columnMap, reducedCosts, fixtureInterface(), pf_MidPricingPolicy(), column);

    check(status.ok(),
          "case C: an EMPTY reduced-cost vector is a legitimate request, not a refusal");
    if (!status.ok())
    {
        std::cout << "        error: "
                  << (status.error() ? status.error()->message : std::string("(none)"))
                  << "\n";
        return;
    }

    // THE ANSWER'S KEY SET IS THE INTERFACE, whatever arrived. An empty request
    // names no column, and the campaign still chose a point of the inner
    // feasible set: every interface column is reported, and exactly one of
    // the three -- M_rmp picks exactly one m -- is 1.
    std::cout << "        interface values reported = "
              << column.interfaceValuesByName.size() << "\n";
    check(column.interfaceValuesByName.size() == 3U,
          "case C: an empty request is answered on the whole interface -- three "
          "values, though no name arrived");
    checkClose(valueOf(column, kM1) + valueOf(column, kM2) + valueOf(column, kM3), 1.0,
          "case C: the point reported is one of the three unit vectors");

    checkClose(column.innerObjective, 0.0,
          "case C: innerObjective is 0.0 -- the D8 zeroing still holds, so the "
          "fixture's native optimum of 10.0 does not surface");

    check(!column.innerTruncated,
          "case C: a converged campaign is not reported as truncated");
}

//---------------------------------------------------------------------------
// THE COLUMN-PROVENANCE PARAMETER, asserted where the unit
// target can see it.
//
// computeMidColumn() sets InitVarsLimit=0 on the UtilParameters it hands DIP,
// and DecompApp copies the DECOMP section into m_param at construction. This
// asserts the value DIP actually ended up with, not the string we passed: the
// failure it is written against is a DIP upgrade that renames the key or moves
// its section, which a string comparison against our own input would not
// notice. Zero is what stops generateInitVars() from pricing a remote block
// from the parent's stub with DIP's built-in IP.
//---------------------------------------------------------------------------
void testInitVarsLimitIsZero()
{
    std::cout << "-- column provenance: InitVarsLimit reaches DIP as 0\n";

    UtilParameters utilParam;
    utilParam.Add(NULL, "InitVarsLimit", "0");
    DecompApp probe(utilParam);

    check(probe.m_param.InitVarsLimit == 0,
          "InitVarsLimit is 0 in DIP's own parameter block, so generateInitVars() "
          "never manufactures a column for a remote block");
}

//---------------------------------------------------------------------------
// A CAP DOES NOT OUTLIVE ITS CAMPAIGN.
//
// The RMP service files every campaign's caps into ONE UtilParameters that
// lives as long as the process, and UtilParameters::Add() never removes a
// key. So the case is two campaigns on one utilParam: a capped one, then one
// with no cap. Each key is read back through DIP's OWN parameter blocks --
// DecompParam (via DecompApp, as testInitVarsLimitIsZero does) and
// AlpsDecompParam -- so the case also fails if a key's name or section drifts.
//---------------------------------------------------------------------------
void testCapsDoNotOutliveTheirCampaign()
{
    std::cout << "-- caps: a capped campaign leaves nothing behind for the next\n";

    UtilParameters utilParam;

    pf_DipCaps capped;
    capped.priceItersLimit = 1;
    capped.timeLimitSeconds = 30.0;
    pf_FileDipCaps(utilParam, capped);
    {
        DecompApp probe(utilParam);
        AlpsDecompParam alps(utilParam);
        check(probe.m_param.TotalPriceItersLimit == 1,
              "campaign 1 (capped): TotalPriceItersLimit is the cap, 1");
        check(alps.nodeLimit == 0,
              "campaign 1 (capped): ALPS nodeLimit is 0");
        checkClose(probe.m_param.TimeLimit, 30.0,
                   "campaign 1 (capped): TimeLimit is the requested 30 s");
    }

    pf_FileDipCaps(utilParam, pf_DipCaps());
    {
        DecompApp probe(utilParam);
        AlpsDecompParam alps(utilParam);
        check(probe.m_param.TotalPriceItersLimit == COIN_INT_MAX,
              "campaign 2 (no cap): TotalPriceItersLimit is DIP's default COIN_INT_MAX, "
              "not the previous campaign's 1");
        if (probe.m_param.TotalPriceItersLimit != COIN_INT_MAX)
            std::cout << "        TotalPriceItersLimit=" << probe.m_param.TotalPriceItersLimit << "\n";
        check(alps.nodeLimit == ALPS_INT_MAX,
              "campaign 2 (no cap): ALPS nodeLimit is Alps' default ALPS_INT_MAX, not 0");
        if (alps.nodeLimit != ALPS_INT_MAX)
            std::cout << "        nodeLimit=" << alps.nodeLimit << "\n";
        check(probe.m_param.TimeLimit == DecompBigNum,
              "campaign 2 (no cap): TimeLimit is DIP's default DecompBigNum, not 30 s");
        if (probe.m_param.TimeLimit != DecompBigNum)
            std::cout << "        TimeLimit=" << probe.m_param.TimeLimit << "\n";
    }

    // And the defaults ARE what a process that never filed the keys reads.
    {
        UtilParameters fresh;
        DecompApp probe(fresh);
        AlpsDecompParam alps(fresh);
        check(probe.m_param.TotalPriceItersLimit == PF_DIP_DEFAULT_TOTAL_PRICE_ITERS_LIMIT &&
              alps.nodeLimit == PF_DIP_DEFAULT_ALPS_NODE_LIMIT &&
              probe.m_param.TimeLimit == PF_DIP_DEFAULT_TIME_LIMIT,
              "the three defaults pf_FileDipCaps() files equal what an unfiled "
              "UtilParameters reads");
    }
}

//---------------------------------------------------------------------------
// THE CAP STARTS AT THE FIRST FEASIBLE INCUMBENT.
//
// A mid's cap is filed with nodeLimit 0 (ALPS reads it once) but WITHOUT its
// price limit, which the inner app's pricing hook arms on the first round that
// has an incumbent in hand, at priceCallsTotal + N - 1 (pf_DipCaps.h). The
// filing is read back through DIP's own parameter blocks; the arming rule is
// pure and driven round by round: not applied before the incumbent, applied
// once after, and `single_iteration` is exactly the one round it arms in.
//---------------------------------------------------------------------------
void testCapArmedAtFirstIncumbent()
{
    std::cout << "-- the inner cap is armed at the first feasible incumbent\n";

    UtilParameters utilParam;
    pf_DipCaps armedAtIncumbent;
    armedAtIncumbent.priceItersLimit = 1;
    armedAtIncumbent.priceCapArmedAtIncumbent = true;
    pf_FileDipCaps(utilParam, armedAtIncumbent);
    {
        DecompApp probe(utilParam);
        AlpsDecompParam alps(utilParam);
        check(probe.m_param.TotalPriceItersLimit == COIN_INT_MAX,
              "a mid's cap files no price limit up front (DIP's default COIN_INT_MAX): "
              "nothing caps the campaign before its incumbent");
        check(alps.nodeLimit == 0,
              "and files ALPS nodeLimit 0, which ALPS reads once at search start");
    }
    pf_DipCaps root;
    root.priceItersLimit = 1;
    pf_FileDipCaps(utilParam, root);
    {
        DecompApp probe(utilParam);
        check(probe.m_param.TotalPriceItersLimit == 1,
              "the root's cap is still filed up front (maxIterations semantics unchanged)");
    }

    // single_iteration: rounds 1 and 2 have no incumbent (Phase I), round 3 does.
    pf_InnerCapArm single;
    single.roundsAfterIncumbent = 1;
    check(!pf_InnerCapArmStep(single, false, 1) && !pf_InnerCapArmStep(single, false, 2)
              && !single.armed,
          "single_iteration: not armed while there is no incumbent");
    check(pf_InnerCapArmStep(single, true, 3) && single.armed && single.armedAtPriceCall == 3
              && single.limit == 3,
          "single_iteration: armed on the first round with an incumbent, limit = that round "
          "(one round after the incumbent, this one)");
    check(!pf_InnerCapArmStep(single, true, 4) && single.limit == 3,
          "single_iteration: armed once; a later round does not move the limit");

    pf_InnerCapArm bounded;
    bounded.roundsAfterIncumbent = 2;
    check(pf_InnerCapArmStep(bounded, true, 3) && bounded.limit == 4,
          "bounded_iterations 2: armed at round 3, limit 4 -- two rounds after the incumbent");

    pf_InnerCapArm converged;
    check(!pf_InnerCapArmStep(converged, true, 3) && !converged.armed,
          "converged (N = 0): never armed");
    check(!pf_ArmInnerCapAtIncumbent(NULL, bounded),
          "the DIP adapter does nothing without an algorithm");
}

//---------------------------------------------------------------------------
// A TRUNCATED COLUMN IS NEVER EXACT, AND IS ALWAYS IMPROVING.
//
// (a) the mid's side: a truncated campaign answers only a column priced below
// alpha's floor, min(1, min over its answered columns of rc.x); anything else
// lifts the cap. (b) the parent's side: a reply carrying the truncation token
// files its round inexact; one without it (a leaf's "proven"/"unproven", or
// nothing) leaves the round exact. The worked numbers are midtrunc-d3's third
// request: rc(x1) 1, rc(x2) 3, rc(x3) 2, with x2 then x3 already answered.
//---------------------------------------------------------------------------
void testTruncatedColumnRules()
{
    std::cout << "-- a truncated column is improving or not answered, and never exact\n";

    std::vector<std::pair<std::string, double>> rc;
    rc.emplace_back("x1", 1.0);
    rc.emplace_back("x2", 3.0);
    rc.emplace_back("x3", 2.0);

    const std::vector<std::vector<std::pair<std::string, double>>> none;
    check(pf_MidAlphaFloor(rc, none) == 1.0,
          "(a) with nothing answered yet, alpha's floor is the Phase I artificial's cost, 1");

    std::vector<std::vector<std::pair<std::string, double>>> answered;
    answered.push_back({ { "x2", 1.0 } });
    answered.push_back({ { "x3", 1.0 } });
    check(pf_MidAlphaFloor(rc, answered) == 1.0,
          "(a) min(1, rc.x2 = 3, rc.x3 = 2) = 1");
    check(pf_MidPriceColumn(rc, { { "x3", 1.0 } }) == 2.0,
          "(a) a column is priced rc.x over its own entries");

    // x3 at 2 is NOT below the floor 1: not proven improving -> the cap is lifted.
    check(!pf_MidTruncatedColumnImproves(2.0, pf_MidAlphaFloor(rc, answered)),
          "(a) a truncated column priced 2 against a floor of 1 is not answered: the mid "
          "continues to convergence");
    // A column below the floor by more than the margin is answered truncated.
    std::vector<std::pair<std::string, double>> negative;
    negative.emplace_back("x1", -1.0);
    check(pf_MidTruncatedColumnImproves(pf_MidPriceColumn(negative, { { "x1", 1.0 } }), 0.0),
          "(a) a truncated column priced -1 against a floor of 0 is answered (it improves "
          "whatever alpha is)");
    check(!pf_MidTruncatedColumnImproves(-1.0e-4, 0.0),
          "(a) inside the margin (twice DIP's RedCostEpsilon) is not proven improving");

    check(pf_MidReplyIsTruncated(PF_MID_INNER_TRUNCATED_TOKEN)
              && std::string(PF_MID_INNER_TRUNCATED_TOKEN) == "inner_truncated",
          "(c) the carrier is retCode.value = inner_truncated");
    check(!pf_MidReplyIsTruncated("") && !pf_MidReplyIsTruncated("proven")
              && !pf_MidReplyIsTruncated("unproven"),
          "(c) an empty retCode or a leaf's proof token is not the carrier");
    check(!pf_MidRoundIsExact(true),
          "(b) a round holding a truncated reply is filed INEXACT (DecompSolStatFeasible)");
    check(pf_MidRoundIsExact(false),
          "(b) a round with no truncated reply stays exact (DecompSolStatOptimal)");
}

//---------------------------------------------------------------------------
// A MID STAMPS ITS OWN CLAIM. Converged with every
// closing claim proven -> `proven`; a child unproven, or an inner campaign
// that did not converge -> `unproven`; a truncated reply -> inner_truncated,
// unchanged (the truncation carrier, and never a closing claim).
//---------------------------------------------------------------------------
void testMidReplyToken()
{
    check(std::string(pf_MidReplyToken(false, true, true)) == "proven",
          " converged with every child's closing claim proven -> proven");
    check(std::string(pf_MidReplyToken(false, true, false)) == "unproven",
          " a child's closing claim unproven -> unproven");
    check(std::string(pf_MidReplyToken(false, false, true)) == "unproven",
          " an inner campaign that did not converge -> unproven");
    check(std::string(pf_MidReplyToken(true, true, true)) == PF_MID_INNER_TRUNCATED_TOKEN
              && std::string(pf_MidReplyToken(true, false, false)) == PF_MID_INNER_TRUNCATED_TOKEN,
          " a truncated reply -> inner_truncated, whatever else holds");
    check(!pf_MidReplyIsTruncated(pf_MidReplyToken(false, true, true))
              && !pf_MidReplyIsTruncated(pf_MidReplyToken(false, false, false)),
          " the parent reads a proven or unproven mid token as not truncated");

    // Clean but for best_effort claims -> best_effort; an
    // unproven claim beside one still -> unproven; truncation still first.
    check(std::string(pf_MidReplyToken(false, true, false, true)) == PF_CLAIM_TOKEN_BEST_EFFORT,
          " converged, clean but for best_effort claims -> best_effort");
    check(std::string(pf_MidReplyToken(false, false, false, true)) == "unproven",
          " best_effort claims in a campaign that did not converge -> unproven");
    check(std::string(pf_MidReplyToken(false, true, true, false)) == "proven",
          " every claim proven -> proven, unchanged");
    check(std::string(pf_MidReplyToken(true, true, false, true)) == PF_MID_INNER_TRUNCATED_TOKEN,
          " a truncated reply -> inner_truncated, whatever else holds");
    check(std::string(PF_CLAIM_TOKEN_BEST_EFFORT) != PF_CLAIM_TOKEN_PROVEN
              && !pf_MidReplyIsTruncated(PF_CLAIM_TOKEN_BEST_EFFORT),
          " best_effort is neither proven nor truncated");
}

}  // namespace

// A stamped iteration bound is a field of digits, read whole; anything else is refused, never read as another cap.
void testStampedBoundIsDigits()
{
    pf_MidPricingPolicy whole;
    check(pf_MidPricingPolicy::fromAttributes("bounded_iterations", "1000000", whole).ok()
              && whole.iterationBound == 1000000ULL,
          "a bound of digits is read whole");
    const char* const malformed[] = {"1e6", "12abc", "3.5", " 4", "+4", "0x10"};
    for (const char* sent : malformed)
    {
        pf_MidPricingPolicy policy;
        const bool taken = pf_MidPricingPolicy::fromAttributes("bounded_iterations", sent, policy).ok();
        std::cout << "      '" << sent << "' -> " << (taken ? "taken, bound " + std::to_string(policy.iterationBound) : std::string("refused"))
                  << "\n";
        check(!taken, std::string("a bound that is not a field of digits is refused: ") + sent);
    }
    pf_MidPricingPolicy perBinding;
    check(!pf_MidPricingPolicy::fromAttributes("converged", "", "1e6", perBinding).ok(),
          "and so is a per-binding bound");
}

int main(int argc, char** argv)
{
    // The fixture directory is passed by CTest so the test does not depend on
    // the working directory it happens to be launched from.
    g_fixtureDir = (argc > 1) ? argv[1] : std::string("tests/fixtures/pf003m");

    std::cout << "pf_MidPricing_Tests -- mid objective injection (D8)\n";
    std::cout << "fixture: " << g_fixtureDir << "\n";

    std::unordered_map<std::string, int> columnMap;
    if (!loadColumnMap(columnMap))
    {
        std::cout << "FAIL  pf_MidPricing_Tests: the fixture column map could not be read\n";
        return 1;
    }

    // A second argument runs one named case alone.
    const std::string only = (argc > 2) ? argv[2] : std::string();
    if (only == "interface" || only == "exit" || only == "bound_digits")
    {
        if (only == "interface") testAnswerIsKeyedOnTheInterface(columnMap);
        else if (only == "exit") testResultSaysHowTheSearchEnded(columnMap);
        else testStampedBoundIsDigits();
        std::cout << (g_failures == 0 ? "PASS" : "FAIL") << "  pf_MidPricing_Tests " << only << ": "
                  << g_failures << " failure(s)\n";
        return g_failures == 0 ? 0 : 1;
    }

    testInjectionZeroesEveryNonInterfaceColumn(columnMap);
    testPolicyMapping();
    testInnerInfeasibleIsAClaimOnlyOverExactChildren();
    testCapArmedAtFirstIncumbent();
    testTruncatedColumnRules();
    testMidReplyToken();
    testHandComputedCaseA(columnMap);
    testHandComputedCaseB(columnMap);
    testUnmatchedNameIsAStructuredError(columnMap);
    testBoundedPolicyThatConvergesIsNotTruncated(columnMap);
    testEmptyReducedCostsArePricedAsAllZero(columnMap);
    testAnswerIsKeyedOnTheInterface(columnMap);
    testResultSaysHowTheSearchEnded(columnMap);
    testInitVarsLimitIsZero();
    testCapsDoNotOutliveTheirCampaign();

    if (g_failures != 0)
    {
        std::cout << "FAIL  pf_MidPricing_Tests: " << g_failures << " of " << g_checks
                  << " check(s) failed\n";
        return 1;
    }
    std::cout << "PASS  pf_MidPricing_Tests: " << g_checks << " check(s)\n";
    return 0;
}
