//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_RootWarmStart_Tests.cpp -- the root's start across revisions (pf_RootStart.h): on the fused LP the root of the x_lp
// row assembles (tests/fixtures/root_warm/) and its data revisions, and through the cuOpt stub.
//   pf_RootWarmStart_Tests decide <fixture>   a data change (sides, bounds, costs) starts warm with its moved columns and
//                                             rows named, and the same matrix built in another order is the same; a
//                                             changed coefficient, a dropped row and nothing kept start cold, named
//   pf_RootWarmStart_Tests patch <fixture>    the kept solver patched with a revision holds the LP a cold load of it
//                                             holds, to the bit; so does the cold path's load from the kept shape
//   pf_RootWarmStart_Tests warm_fail <fixture>  a data change no point satisfies, on a two-column LP and on the
//                                             fixture (one row asked for more than its columns' bounds allow): HiGHS's
//                                             run on its kept object does not end optimal and the revision is solved
//                                             again cold on a fresh object, whose word stands; the next revision is
//                                             served warm on that object
//   pf_RootWarmStart_Tests exact <fixture>    CLP resumed from its kept basis and HiGHS on its kept object answer each
//                                             data revision as a cold solve does: both admitted under the contract, the
//                                             same optimum; a change of structure gives HiGHS a new object
//   pf_RootWarmStart_Tests stub <stub> <stub without the setters>   PDLP is handed the last answer's point through
//                                             the two setters, and each reason it is not is named
//   pf_RootWarmStart_Tests corrupt <stub>     a warm point the test hook (PF_TEST_FAULT_WARM=corrupt@1038, armed for
//                                             the root 1038 alone) moves is refused, the GPU engine solves again
//                                             without the point, and the answer and its word are a cold start's
//   pf_RootWarmStart_Tests threw <stub that throws>  the library's solve throws (PF_STUB_THROW=solve, solve_other), cold
//                                             and warm: the solve is the engine's failure, not optimal, recorded with
//                                             the exception's text; a warm one is solved again cold, which throws too,
//                                             the hold left as given; a warm one that throws (solve_once) and the cold
//                                             solve that answers it: the record keeps the exception's status and text;
//                                             the exact engine answers the same LP
//   pf_RootWarmStart_Tests gpu <fixture>      the installed cuOpt (PF_CUOPT_LIB) on the fixture: PDLP handed the base
//                                             answer's point admits the answer a cold PDLP solve admits, and a
//                                             corrupted warm point is answered as a cold start is; 77 where the probe
//                                             does not pass
//   pf_RootWarmStart_Tests unchanged <fixture>  the same LP under the same costs again, as the seed adopts it: the kept
//                                             answer is carried forward with no engine run (cuOpt unavailable to the
//                                             process), its point and objective the kept ones to the bit and its check
//                                             run at the new revision; a moved cost, side, bound or coefficient, an
//                                             answer of an LP before the last and no answer are solved; a carried point
//                                             the check refuses is refused; CLP's is carried as CLP's
//   pf_RootWarmStart_Tests gpu_own <fixture>  the installed cuOpt on the fixture's LP: PDLP handed its own answer's
//                                             primal and duals, as the getters returned them, ends within a tenth of
//                                             the cold solve's iterations, and handed the duals negated it does not:
//                                             the setters read the getters' conventions; 77 where the probe does not
//                                             pass
// Every mode runs under an application contract (pf.oracle.point_contract): 1e-6, and 1e-4 for the installed cuOpt,
// whose tolerances are filed at 1e-6, as the GPU root's contract lane runs it.
// Exit 0 when the mode's checks hold, 1 when one fails, 2 on a usage error, 77 skipped.

#include "pf_EngineContract.h"
#include "pf_Engine_CuOpt.h"
#include "pf_OracleEngine.h"
#include "pf_RootStart.h"
#include "pf_TestFault.h"

#include <coin/CoinMpsIO.hpp>
#include <coin/CoinPackedMatrix.hpp>
#include <coin/CoinPackedVector.hpp>
#include <coin/OsiClpSolverInterface.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <unistd.h>
#include <vector>

namespace
{
int g_Failures = 0;

void check(bool ok, const std::string& what)
{
    std::cout << (ok ? "PASS  " : "FAIL  ") << what << "\n";
    if (!ok) g_Failures++;
}

bool sameBits(double a, double b)
{
    return std::memcmp(&a, &b, sizeof(double)) == 0;
}

bool sameArray(const double* a, const double* b, int n)
{
    return n <= 0 || std::memcmp(a, b, static_cast<std::size_t>(n) * sizeof(double)) == 0;
}

/** An LP as the seed assembles one: the matrix by column, the bounds and sides, the costs. */
struct Lp
{
    CoinPackedMatrix M;
    std::vector<double> colLower, colUpper, cost, rowLower, rowUpper;
    int rows() const { return M.getNumRows(); }
    int cols() const { return M.getNumCols(); }
};

/** The fixture: the fused LP the x_lp row's root assembled, as the oracle's dump wrote it (README.md beside it). */
bool readFixture(const std::string& path, Lp& lp)
{
    CoinMpsIO mps;
    mps.messageHandler()->setLogLevel(0);
    if (mps.readMps(path.c_str(), "") != 0) return false;
    lp.M = *mps.getMatrixByCol();
    const int cols = mps.getNumCols(), rows = mps.getNumRows();
    lp.colLower.assign(mps.getColLower(), mps.getColLower() + cols);
    lp.colUpper.assign(mps.getColUpper(), mps.getColUpper() + cols);
    lp.cost.assign(mps.getObjCoefficients(), mps.getObjCoefficients() + cols);
    lp.rowLower.assign(mps.getRowLower(), mps.getRowLower() + rows);
    lp.rowUpper.assign(mps.getRowUpper(), mps.getRowUpper() + rows);
    return rows > 0 && cols > 0;
}

pf_FusedShape shapeOf(const Lp& lp)
{
    return pf_FusedShapeOf(lp.M, lp.colLower.data(), lp.colUpper.data(), lp.rowLower.data(), lp.rowUpper.data());
}

void load(OsiClpSolverInterface& si, const Lp& lp)
{
    si.messageHandler()->setLogLevel(0);
    si.loadProblem(lp.M, lp.colLower.data(), lp.colUpper.data(), lp.cost.data(), lp.rowLower.data(), lp.rowUpper.data());
}

/** The revisions of the fixture. A data change: `demand` (the root's demand row, 321 at the base, at 330: the x_lp
 *  lanes' revision), `limits` (every tenth of the columns bounded by 0 and 1, its upper bound at a half), `prices` (the
 *  first two columns with a non-zero cost, their costs by 1.5), `mixed` (the three). A change of structure:
 *  `coefficient` (one entry of the matrix), `row_dropped` (the last row). */
Lp revised(const Lp& base, const std::string& change)
{
    Lp lp = base;
    const bool mixed = (change == "mixed");
    if (change == "demand" || mixed) lp.rowLower[0] = 330.0;
    if (change == "limits" || mixed)
    {
        int seen = 0;
        for (int j = 0; j < lp.cols(); ++j)
        {
            const std::size_t k = static_cast<std::size_t>(j);
            if (lp.colLower[k] == 0.0 && lp.colUpper[k] == 1.0 && (seen++ % 10) == 0) lp.colUpper[k] = 0.5;
        }
    }
    if (change == "prices" || mixed)
    {
        int moved = 0;
        for (std::size_t k = 0U; k < lp.cost.size() && moved < 2; ++k)
        {
            if (lp.cost[k] != 0.0)
            {
                lp.cost[k] *= 1.5;
                moved++;
            }
        }
    }
    if (change == "coefficient") lp.M.modifyCoefficient(0, 0, 1.25);
    if (change == "row_dropped")
    {
        const int last = lp.rows() - 1;
        lp.M.deleteRows(1, &last);
        lp.rowLower.pop_back();
        lp.rowUpper.pop_back();
    }
    return lp;
}

/** Every row and bound of `lp` within tol x max(1, |side|) at x: the contract's rule (pf_EngineContract.h). */
bool admitted(const Lp& lp, const double* x, double tol)
{
    std::vector<double> activity(static_cast<std::size_t>(lp.rows()), 0.0);
    lp.M.times(x, activity.data());
    const double big = 1.0e30;
    for (int i = 0; i < lp.rows(); ++i)
    {
        const std::size_t k = static_cast<std::size_t>(i);
        const double lo = lp.rowLower[k], up = lp.rowUpper[k];
        if (lo > -big && activity[k] < lo - tol * std::max(1.0, std::fabs(lo))) return false;
        if (up < big && activity[k] > up + tol * std::max(1.0, std::fabs(up))) return false;
    }
    for (int j = 0; j < lp.cols(); ++j)
    {
        const std::size_t k = static_cast<std::size_t>(j);
        const double lo = lp.colLower[k], up = lp.colUpper[k];
        if (lo > -big && x[j] < lo - tol * std::max(1.0, std::fabs(lo))) return false;
        if (up < big && x[j] > up + tol * std::max(1.0, std::fabs(up))) return false;
    }
    return true;
}

bool sameOptimum(double a, double b, double tol)
{
    return std::isfinite(a) && std::isfinite(b) && std::fabs(a - b) <= tol * std::max(1.0, std::fabs(b));
}

/** The seed's word for an inexact engine's answer: the contract's proof word where its point is admitted. */
std::string wordOf(const pf_EngineSolve& e)
{
    if (!e.optimal) return "not_optimal";
    return pf_EnginePointRefused(e) ? std::string("refused") : pf_AppContractProofWord();
}

pf_EngineChoice choiceOf(pf_OracleEngine engine)
{
    pf_EngineChoice c;
    c.engine = engine;
    return c;
}

const char* const kChanges[] = {"demand", "limits", "prices", "mixed"};

int decide(const std::string& fixture)
{
    Lp base;
    if (!readFixture(fixture, base)) { std::cerr << "cannot read " << fixture << "\n"; return 2; }
    const pf_FusedShape kept = shapeOf(base);
    pf_RootStartDecision d = pf_DecideRootStart(pf_FusedShape(), kept);
    check(!d.warm && d.why == "first", "with nothing kept the start is cold, named first");
    d = pf_DecideRootStart(kept, shapeOf(base));
    check(d.warm && d.why == "data" && d.movedCols.empty() && d.movedRows.empty(),
          "the same LP again starts warm, nothing moved");
    // the same matrix built row by row, and by column with each column's entries in descending row order
    CoinPackedMatrix byRow;
    byRow.reverseOrderedCopyOf(base.M);
    d = pf_DecideRootStart(kept, pf_FusedShapeOf(byRow, base.colLower.data(), base.colUpper.data(), base.rowLower.data(),
                                                 base.rowUpper.data()));
    check(d.warm && d.why == "data", "the same matrix built row by row is the same LP: warm");
    CoinPackedMatrix descending(true, 0, 0);
    descending.setDimensions(base.rows(), 0);
    for (int j = 0; j < base.cols(); ++j)
    {
        const CoinShallowPackedVector column = base.M.getVector(j);
        std::vector<int> index(column.getIndices(), column.getIndices() + column.getNumElements());
        std::vector<double> value(column.getElements(), column.getElements() + column.getNumElements());
        std::reverse(index.begin(), index.end());
        std::reverse(value.begin(), value.end());
        descending.appendCol(static_cast<int>(index.size()), index.data(), value.data());
    }
    d = pf_DecideRootStart(kept, pf_FusedShapeOf(descending, base.colLower.data(), base.colUpper.data(),
                                                 base.rowLower.data(), base.rowUpper.data()));
    check(d.warm && d.why == "data", "the same matrix with each column's entries in another order is the same LP: warm");
    d = pf_DecideRootStart(kept, shapeOf(revised(base, "demand")));
    check(d.warm && d.why == "data" && d.movedRows == std::vector<int>{0} && d.movedCols.empty(),
          "demand: warm, the demand row's side moved and nothing else");
    const Lp limits = revised(base, "limits");
    std::vector<int> capped;
    for (int j = 0; j < base.cols(); ++j)
        if (!sameBits(limits.colUpper[static_cast<std::size_t>(j)], base.colUpper[static_cast<std::size_t>(j)])) capped.push_back(j);
    d = pf_DecideRootStart(kept, shapeOf(limits));
    check(!capped.empty() && d.warm && d.why == "data" && d.movedCols == capped && d.movedRows.empty(),
          "limits: warm, the " + std::to_string(capped.size()) + " capped columns moved and no row");
    d = pf_DecideRootStart(kept, shapeOf(revised(base, "prices")));
    check(d.warm && d.why == "data" && d.movedCols.empty() && d.movedRows.empty(),
          "prices: warm, no bound or side moved (the costs are every solve's own)");
    d = pf_DecideRootStart(kept, shapeOf(revised(base, "mixed")));
    check(d.warm && d.movedRows == std::vector<int>{0} && d.movedCols == capped, "mixed: warm, the demand row and the capped columns");
    d = pf_DecideRootStart(kept, shapeOf(revised(base, "coefficient")));
    check(!d.warm && d.why == "structure", "a changed coefficient: cold, named structure");
    d = pf_DecideRootStart(kept, shapeOf(revised(base, "row_dropped")));
    check(!d.warm && d.why == "dimensions", "a dropped row: cold, named dimensions");
    check(d.ms >= 0.0, "the comparison's wall is on the decision");
    return g_Failures == 0 ? 0 : 1;
}

int patch(const std::string& fixture)
{
    Lp base;
    if (!readFixture(fixture, base)) { std::cerr << "cannot read " << fixture << "\n"; return 2; }
    for (const char* change : {"demand", "limits", "mixed"})
    {
        const Lp rev = revised(base, change);
        const pf_FusedShape fresh = shapeOf(rev);
        const pf_RootStartDecision d = pf_DecideRootStart(shapeOf(base), fresh);
        OsiClpSolverInterface kept;
        load(kept, base);
        kept.initialSolve();
        const long written = pf_PatchFusedLp(kept, fresh);
        check(written == static_cast<long>(d.movedCols.size() + d.movedRows.size()),
              std::string(change) + ": the patch writes the " + std::to_string(written) + " bounds and sides that moved");
        OsiClpSolverInterface loaded;
        load(loaded, rev);
        check(sameArray(kept.getColLower(), loaded.getColLower(), rev.cols())
              && sameArray(kept.getColUpper(), loaded.getColUpper(), rev.cols())
              && sameArray(kept.getRowLower(), loaded.getRowLower(), rev.rows())
              && sameArray(kept.getRowUpper(), loaded.getRowUpper(), rev.rows()),
              std::string(change) + ": the patched solver's bounds and sides are a cold load's, to the bit");
        const pf_FusedShape a = pf_FusedShapeOf(*kept.getMatrixByCol(), kept.getColLower(), kept.getColUpper(),
                                                kept.getRowLower(), kept.getRowUpper());
        const pf_FusedShape b = pf_FusedShapeOf(*loaded.getMatrixByCol(), loaded.getColLower(), loaded.getColUpper(),
                                                loaded.getRowLower(), loaded.getRowUpper());
        check(a.start == b.start && a.index == b.index
              && std::memcmp(a.value.data(), b.value.data(), a.value.size() * sizeof(double)) == 0
              && a.value.size() == b.value.size(),
              std::string(change) + ": its matrix is a cold load's, entry for entry");
        check(pf_PatchFusedLp(kept, fresh) == 0L, std::string(change) + ": patched again, nothing is written");
        OsiClpSolverInterface cold;
        cold.messageHandler()->setLogLevel(0);
        pf_LoadFusedLp(cold, fresh, rev.cost.data());
        check(sameArray(cold.getColLower(), loaded.getColLower(), rev.cols())
              && sameArray(cold.getColUpper(), loaded.getColUpper(), rev.cols())
              && sameArray(cold.getRowLower(), loaded.getRowLower(), rev.rows())
              && sameArray(cold.getRowUpper(), loaded.getRowUpper(), rev.rows())
              && sameArray(cold.getObjCoefficients(), loaded.getObjCoefficients(), rev.cols())
              && cold.getNumElements() == loaded.getNumElements(),
              std::string(change) + ": the cold path's load from the kept shape is a cold load's");
    }
    return g_Failures == 0 ? 0 : 1;
}

int exact(const std::string& fixture)
{
    Lp base;
    if (!readFixture(fixture, base)) { std::cerr << "cannot read " << fixture << "\n"; return 2; }
    const double contract = pf_OraclePointContract();
    check(contract > 0.0, "an application contract is named: " + pf_OraclePointContractText());
    for (const char* change : kChanges)
    {
        const Lp rev = revised(base, change);
        const pf_RootStartDecision d = pf_DecideRootStart(shapeOf(base), shapeOf(rev));
        // CLP. The cold path: a solver loaded with the revision, solved from nothing. The warm path, as the seed takes
        // it: the kept solver solved at the base, patched, costed and resumed from its basis.
        OsiClpSolverInterface cold;
        load(cold, rev);
        cold.initialSolve();
        OsiClpSolverInterface warm;
        load(warm, base);
        warm.initialSolve();
        (void)pf_PatchFusedLp(warm, shapeOf(rev));
        warm.setObjective(rev.cost.data());
        warm.setHintParam(OsiDoDualInResolve, !(d.movedCols.empty() && d.movedRows.empty()), OsiHintDo);
        warm.resolve();
        check(cold.isProvenOptimal() && warm.isProvenOptimal(), std::string(change) + ": CLP cold and warm end optimal");
        check(admitted(rev, cold.getColSolution(), contract) && admitted(rev, warm.getColSolution(), contract),
              std::string(change) + ": CLP's cold and warm points are admitted under the contract");
        check(sameOptimum(warm.getObjValue(), cold.getObjValue(), 1.0e-9),
              std::string(change) + ": CLP warm answers the cold optimum");
        std::cout << "      clp " << change << ": cold " << cold.getIterationCount() << " iterations, warm "
                  << warm.getIterationCount() << "; objective " << cold.getObjValue() << "\n";
        // HiGHS. The hold primed by the base's solve, as the root's first revision leaves it; then the revision on it,
        // and a cold solve of the revision with no hold.
        pf_RootHold hold;
        hold.model = 1UL;
        OsiClpSolverInterface atBase;
        load(atBase, base);
        pf_EngineSolve first;
        const bool firstOk = pf_EngineSolveFused(&atBase, choiceOf(pf_OracleEngine::Highs), first, &hold);
        check(firstOk && first.optimal && first.start == "cold" && first.startWhy == "new" && hold.highs
              && hold.highsModel == 1UL, std::string(change) + ": HiGHS's first solve makes the object the hold keeps");
        OsiClpSolverInterface atRev;
        load(atRev, rev);
        pf_EngineSolve highsWarm;
        const bool warmOk = pf_EngineSolveFused(&atRev, choiceOf(pf_OracleEngine::Highs), highsWarm, &hold);
        OsiClpSolverInterface atRevCold;
        load(atRevCold, rev);
        pf_EngineSolve highsCold;
        const bool coldOk = pf_EngineSolveFused(&atRevCold, choiceOf(pf_OracleEngine::Highs), highsCold, nullptr);
        check(warmOk && highsWarm.start == "warm" && highsWarm.startWhy == "kept",
              std::string(change) + ": HiGHS solves the revision on the kept object, warm");
        check(coldOk && highsCold.start == "cold" && highsWarm.optimal && highsCold.optimal,
              std::string(change) + ": HiGHS warm and cold end optimal");
        check(!pf_EnginePointRefused(highsWarm) && !pf_EnginePointRefused(highsCold),
              std::string(change) + ": HiGHS's warm and cold points are admitted under the contract (the product's check)");
        check(sameOptimum(highsWarm.objective, highsCold.objective, 1.0e-9)
              && sameOptimum(highsCold.objective, cold.getObjValue(), 1.0e-9),
              std::string(change) + ": HiGHS warm answers the cold optimum, CLP's");
        std::cout << "      highs " << change << ": cold " << highsCold.iterations << " iterations, warm "
                  << highsWarm.iterations << "\n";
    }
    // a change of structure: the seed moves the generation, and HiGHS makes a new object
    pf_RootHold hold;
    hold.model = 1UL;
    OsiClpSolverInterface atBase;
    load(atBase, base);
    pf_EngineSolve first;
    (void)pf_EngineSolveFused(&atBase, choiceOf(pf_OracleEngine::Highs), first, &hold);
    const std::shared_ptr<Highs> before = hold.highs;
    hold.model++;
    OsiClpSolverInterface atStructure;
    load(atStructure, revised(base, "coefficient"));
    pf_EngineSolve structure;
    const bool ok = pf_EngineSolveFused(&atStructure, choiceOf(pf_OracleEngine::Highs), structure, &hold);
    check(ok && structure.start == "cold" && structure.startWhy == "new" && hold.highs && hold.highs != before
          && hold.highsModel == hold.model, "a change of structure: HiGHS solves on a new object, kept for the next");
    return g_Failures == 0 ? 0 : 1;
}

/** Shape A of the cuOpt stub (its README): minimize 2x + 2y subject to x + y >= 3, 0 <= x, y <= 10. */
void loadShapeA(OsiClpSolverInterface& si)
{
    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, 2);
    CoinPackedVector row;
    row.insert(0, 1.0);
    row.insert(1, 1.0);
    matrix.appendRow(row);
    si.messageHandler()->setLogLevel(0);
    const double lower[2] = {0.0, 0.0};
    const double upper[2] = {10.0, 10.0};
    const double cost[2] = {2.0, 2.0};
    const double rowLower[1] = {3.0};
    const double rowUpper[1] = {si.getInfinity()};
    si.loadProblem(matrix, lower, upper, cost, rowLower, rowUpper);
}

std::vector<std::string> linesOf(const std::string& path)
{
    std::vector<std::string> lines;
    std::ifstream in(path.c_str());
    std::string line;
    while (std::getline(in, line)) lines.push_back(line);
    return lines;
}

long countStarting(const std::vector<std::string>& lines, const std::string& prefix)
{
    long n = 0L;
    for (const std::string& line : lines) if (line.compare(0, prefix.size(), prefix) == 0) n++;
    return n;
}

void useStub(const std::string& path)
{
    setenv("PF_CUOPT_LIB", path.c_str(), 1);
    unsetenv("PF_CUOPT_FORCE_UNAVAILABLE");
    unsetenv("PF_STUB_FAIL_GETTER");
    unsetenv("PF_STUB_FORCE_TIME_LIMIT");
    unsetenv("PF_STUB_REFUSE_PARAM");
}

std::string paramFile()
{
    const char* const tmp = std::getenv("TMPDIR");
    std::string pattern = std::string((tmp != nullptr && tmp[0] != '\0') ? tmp : "/tmp") + "/pf_root_warm_XXXXXX";
    std::vector<char> name(pattern.begin(), pattern.end());
    name.push_back('\0');
    const int fd = mkstemp(name.data());
    if (fd < 0) return std::string();
    close(fd);
    setenv("PF_CUOPT_STUB_PARAM_FILE", name.data(), 1);
    return std::string(name.data());
}

int stub(const std::string& stubPath, const std::string& withoutSetters)
{
    useStub(stubPath);
    const std::string params = paramFile();
    if (params.empty()) return 2;
    OsiClpSolverInterface a;
    loadShapeA(a);
    const pf_EngineChoice pdlp = choiceOf(pf_OracleEngine::CuOptPdlp);
    pf_RootHold hold;
    hold.model = 1UL;
    hold.givePoint = true;
    pf_EngineSolve s;
    bool ok = pf_EngineSolveFused(&a, pdlp, s, &hold);
    check(ok && s.optimal && s.start == "cold" && s.startWhy == "no_point"
          && countStarting(linesOf(params), "initial_") == 0L, "no answer kept yet: the solve starts cold, named no_point");
    hold.x = s.x;
    hold.y = s.y;
    hold.pointModel = hold.model;
    ok = pf_EngineSolveFused(&a, pdlp, s, &hold);
    std::vector<std::string> lines = linesOf(params);
    check(ok && s.optimal && s.start == "warm" && s.startWhy == "given",
          "the last answer's point kept: PDLP starts warm from it, named given");
    check(std::find(lines.begin(), lines.end(), "initial_primal_solution=2:2.25,0.75") != lines.end()
          && std::find(lines.begin(), lines.end(), "initial_dual_solution=1:1.5,1.5") != lines.end(),
          "the setters were handed that answer's primal (2.25, 0.75) and dual (1.5)");
    const long given = countStarting(lines, "initial_");
    hold.givePoint = false;
    hold.withheld = "exact";
    ok = pf_EngineSolveFused(&a, pdlp, s, &hold);
    check(ok && s.start == "cold" && s.startWhy == "exact" && countStarting(linesOf(params), "initial_") == given,
          "pf.oracle.root_warm=exact: no point handed over, named exact");
    hold.givePoint = true;
    ok = pf_EngineSolveFused(&a, choiceOf(pf_OracleEngine::CuOptBarrier), s, &hold);
    check(s.start == "cold" && s.startWhy == "barrier" && countStarting(linesOf(params), "initial_") == given,
          "the barrier method: no point handed over (the setters serve PDLP alone), named barrier");
    hold.model++;
    ok = pf_EngineSolveFused(&a, pdlp, s, &hold);
    check(ok && s.start == "cold" && s.startWhy == "no_point", "a change of structure: the point kept is of another LP, named no_point");
    hold.pointModel = hold.model;
    setenv("PF_STUB_REFUSE_PARAM", "initial_primal_solution", 1);
    ok = pf_EngineSolveFused(&a, pdlp, s, &hold);
    check(ok && s.optimal && s.start == "cold" && s.startWhy == "refused_primal",
          "a primal the library refuses: the solve is made cold, named refused_primal");
    setenv("PF_STUB_REFUSE_PARAM", "initial_dual_solution", 1);
    ok = pf_EngineSolveFused(&a, pdlp, s, &hold);
    check(ok && s.optimal && s.start == "primal" && s.startWhy == "refused_dual",
          "duals the library refuses: the solve starts from the primal alone, named refused_dual");
    unsetenv("PF_STUB_REFUSE_PARAM");
    hold.x.push_back(1.0);
    ok = pf_EngineSolveFused(&a, pdlp, s, &hold);
    check(ok && s.start == "cold" && s.startWhy == "size_mismatch", "a point of other sizes: not handed over, named size_mismatch");
    hold.x.pop_back();
    // the zero-cost stub, which has no setters, answers shape A at zero costs
    useStub(withoutSetters);
    a.setObjCoeff(0, 0.0);
    a.setObjCoeff(1, 0.0);
    ok = pf_EngineSolveFused(&a, pdlp, s, &hold);
    check(ok && s.optimal && s.start == "cold" && s.startWhy == "setters_missing",
          "a library without the setters: the solve is made cold, named setters_missing");
    std::remove(params.c_str());
    return g_Failures == 0 ? 0 : 1;
}

int corrupt(const std::string& stubPath)
{
    useStub(stubPath);
    const std::string params = paramFile();
    if (params.empty()) return 2;
    OsiClpSolverInterface a;
    loadShapeA(a);
    const pf_EngineChoice pdlp = choiceOf(pf_OracleEngine::CuOptPdlp);
    pf_EngineSolve cold;
    const bool coldOk = pf_EngineSolveFused(&a, pdlp, cold, nullptr);
    check(coldOk && cold.optimal && !pf_EnginePointRefused(cold), "the cold path: the answer is admitted under the contract");
    // the hook, as the seed reads it for its own service
    check(pf_TestFaultWarmIs("corrupt", 1038ULL) && !pf_TestFaultWarmIs("corrupt", 1048ULL) && pf_TestFaultAny()
          && pf_TestFaultMalformed().empty() && pf_TestFaultTag().find("warm_corrupt@1038") != std::string::npos,
          "PF_TEST_FAULT_WARM=corrupt@1038 arms the root 1038 alone and is named in the fault tag");
    pf_RootHold hold;
    hold.model = 1UL;
    hold.pointModel = 1UL;
    hold.x = cold.x;
    hold.y = cold.y;
    hold.givePoint = true;
    hold.corruptWarmPoint = pf_TestFaultWarmIs("corrupt", 1038ULL);
    pf_EngineSolve warm;
    const bool ok = pf_EngineSolveFused(&a, pdlp, warm, &hold);
    check(warm.corrupted == "col=0 from=2.25 to=20", "the hook moved the warm answer's first bounded column past its bound: "
          + warm.corrupted);
    check(warm.warmNote.find("warm_optimal=1") != std::string::npos
          && warm.warmNote.find("warm_bounds_beyond_tol=1") != std::string::npos,
          "the check refused the warm point, its bound beyond the contract: " + warm.warmNote);
    check(ok && warm.start == "cold" && warm.startWhy == "warm_refused", "the GPU engine solved again without the point");
    const std::vector<std::string> lines = linesOf(params);
    check(countStarting(lines, "initial_primal_solution=") == 1L && countStarting(lines, "initial_dual_solution=") == 1L,
          "one point handed over, the warm solve's: the solve again was made without it");
    check(warm.optimal && !pf_EnginePointRefused(warm) && sameBits(warm.objective, cold.objective),
          "the answer is admitted, the cold path's optimum to the bit");
    check(wordOf(warm) == wordOf(cold) && wordOf(cold) == pf_AppContractProofWord(),
          "the word is a cold start's: " + wordOf(warm));
    hold.corruptWarmPoint = false;
    pf_EngineSolve clean;
    (void)pf_EngineSolveFused(&a, pdlp, clean, &hold);
    check(clean.start == "warm" && clean.corrupted.empty() && wordOf(clean) == wordOf(cold),
          "without the hook the warm point is admitted as it is, the same word");
    std::remove(params.c_str());
    return g_Failures == 0 ? 0 : 1;
}

/** The library's solve throws (the stub that throws, PF_STUB_THROW): the exception does not leave the solve, which is the
 *  engine's failure -- not optimal, status exception, the exception's text as its why -- the failure the way back
 *  (pf_ExactFallback.h) answers with the exact engine; a warm solve that throws is solved again cold, which throws too,
 *  and the hold is left as given. The exact engine answers the same LP. */
int threw(const std::string& stubPath)
{
    useStub(stubPath);
    unsetenv("PF_STUB_THROW");
    OsiClpSolverInterface a;
    loadShapeA(a);
    const pf_EngineChoice pdlp = choiceOf(pf_OracleEngine::CuOptPdlp);
    pf_EngineSolve answered;
    check(pf_EngineSolveFused(&a, pdlp, answered, nullptr) && answered.optimal && answered.haveValues,
          "with nothing thrown the library answers shape A");
    const char* const kinds[2][2] = {{"solve", "exception: the stub's solve threw"}, {"solve_other", "exception: unknown"}};
    for (const auto& kind : kinds)
    {
        setenv("PF_STUB_THROW", kind[0], 1);
        for (int warm = 0; warm < 2; ++warm)
        {
            const std::string tag = std::string("PF_STUB_THROW=") + kind[0] + (warm ? ", warm" : ", cold");
            pf_RootHold hold;
            hold.model = 1UL;
            hold.pointModel = 1UL;
            hold.x = answered.x;
            hold.y = answered.y;
            hold.givePoint = true;
            const std::string withheld = hold.withheld;
            pf_EngineSolve s;
            bool ok = true;
            try
            {
                ok = pf_EngineSolveFused(&a, pdlp, s, warm ? &hold : nullptr);
            }
            catch (...)
            {
                check(false, tag + ": the exception leaves the engine's solve");
                continue;
            }
            check(!ok && !s.optimal && s.status == "exception" && s.why == kind[1],
                  tag + ": the engine's failure, not optimal, recorded with the exception's text (" + s.status + ", " + s.why
                  + ")");
            if (warm)
                check(s.start == "cold" && s.startWhy == "warm_failed" && hold.givePoint && hold.withheld == withheld,
                      tag + ": solved again cold (" + s.startWhy + "), the hold left as given");
        }
    }
    // a warm solve that throws and the cold solve after it that answers: the answer is the cold solve's, and the record
    // of the warm solve set aside keeps the exception's status and its text
    setenv("PF_STUB_THROW", "solve_once", 1);
    {
        pf_RootHold hold;
        hold.model = 1UL;
        hold.pointModel = 1UL;
        hold.x = answered.x;
        hold.y = answered.y;
        hold.givePoint = true;
        pf_EngineSolve s;
        bool ok = false;
        try
        {
            ok = pf_EngineSolveFused(&a, pdlp, s, &hold);
        }
        catch (...)
        {
            check(false, "PF_STUB_THROW=solve_once, warm: the exception leaves the engine's solve");
        }
        check(ok && s.optimal && s.start == "cold" && s.startWhy == "warm_failed",
              "PF_STUB_THROW=solve_once, warm: the warm solve throws and the cold solve answers (" + s.start + ", "
              + s.startWhy + ")");
        check(s.warmNote.find("warm_status=exception ") != std::string::npos
                  && s.warmNote.find("warm_why=\"exception: the stub's solve threw\"") != std::string::npos,
              "PF_STUB_THROW=solve_once, warm: the record keeps the exception's status and its text (" + s.warmNote + ")");
    }
    unsetenv("PF_STUB_THROW");
    pf_EngineSolve exactAnswer;
    check(pf_EngineSolveFused(&a, choiceOf(pf_OracleEngine::Highs), exactAnswer, nullptr) && exactAnswer.optimal
          && std::fabs(exactAnswer.objective - 6.0) <= 1.0e-9, "the exact engine answers the same LP: optimal, 6");
    return g_Failures == 0 ? 0 : 1;
}

/** cuOpt's own count of a solve's iterations, from the closing line of the log it wrote (`log_file`): "Status: ...
 *  Iterations: <n>  Time: ..."; -1 where there is none. */
long iterationsIn(const std::string& log)
{
    std::ifstream in(log.c_str());
    std::string line;
    long n = -1L;
    while (std::getline(in, line))
    {
        const std::string::size_type at = line.find("Iterations:");
        if (line.compare(0, 7, "Status:") == 0 && at != std::string::npos) n = std::atol(line.c_str() + at + 11);
    }
    return n;
}

int gpuOwn(const std::string& fixture)
{
    const char* const lib = std::getenv("PF_CUOPT_LIB");
    if (lib == nullptr || lib[0] == '\0' || !pf_Engine_CuOpt::probeOk())
    {
        std::cout << "SKIP  no installed cuOpt runs here (PF_CUOPT_LIB " << (lib != nullptr ? lib : "unset")
                  << ", probe " << pf_Engine_CuOpt::probeOutcome() << ")\n";
        return 77;
    }
    Lp base;
    if (!readFixture(fixture, base)) { std::cerr << "cannot read " << fixture << "\n"; return 2; }
    char dir[] = "/tmp/pf_RootWarmStart_own_XXXXXX";
    if (::mkdtemp(dir) == nullptr) { std::cerr << "cannot make a directory for cuOpt's logs\n"; return 2; }
    const std::string logs(dir);
    pf_EngineChoice pdlp = choiceOf(pf_OracleEngine::CuOptPdlp);
    // the LP solved cold; then the same LP from that answer's point, the duals as the getter returned them; then from
    // the same primal with the duals negated
    pdlp.logFile = logs + "/cold.log";
    OsiClpSolverInterface atCold;
    load(atCold, base);
    pf_EngineSolve cold;
    const bool coldOk = pf_EngineSolveFused(&atCold, pdlp, cold, nullptr);
    pf_RootHold hold;
    hold.model = 1UL;
    hold.givePoint = true;
    hold.x = cold.x;
    hold.y = cold.y;
    hold.pointModel = hold.model;
    pdlp.logFile = logs + "/own.log";
    OsiClpSolverInterface atOwn;
    load(atOwn, base);
    pf_EngineSolve own;
    const bool ownOk = coldOk && pf_EngineSolveFused(&atOwn, pdlp, own, &hold);
    pf_RootHold negated;
    negated.model = 1UL;
    negated.givePoint = true;
    negated.x = cold.x;
    negated.y = cold.y;
    for (std::size_t i = 0U; i < negated.y.size(); ++i) negated.y[i] = -negated.y[i];
    negated.pointModel = negated.model;
    pdlp.logFile = logs + "/negated.log";
    OsiClpSolverInterface atNegated;
    load(atNegated, base);
    pf_EngineSolve neg;
    const bool negOk = coldOk && pf_EngineSolveFused(&atNegated, pdlp, neg, &negated);
    const long nCold = iterationsIn(logs + "/cold.log");
    const long nOwn = iterationsIn(logs + "/own.log");
    const long nNeg = iterationsIn(logs + "/negated.log");
    std::cout << "      cuopt pdlp, the fixture's LP: cold " << nCold << " iterations " << cold.solveMs << " ms; its own"
              << " answer's point " << nOwn << " iterations " << own.solveMs << " ms; the duals negated " << nNeg
              << " iterations " << neg.solveMs << " ms\n";
    check(coldOk && cold.optimal && cold.haveValues && nCold > 0, "the cold solve ends optimal and its log counts its iterations");
    check(ownOk && own.start == "warm" && own.startWhy == "given" && own.optimal && !pf_EnginePointRefused(own),
          "PDLP was handed its own answer's point and its answer is admitted");
    check(nOwn >= 0 && nCold > 0 && 10L * nOwn <= nCold,
          "from its own answer's primal and duals it ends within a tenth of the cold solve's iterations");
    check(negOk && neg.startWhy == "given" && nNeg >= 0 && 2L * nNeg > nCold,
          "handed the same primal with the duals negated it takes more than half the cold solve's iterations: the "
          "setter reads the duals as the getter returns them");
    for (const char* f : {"/cold.log", "/own.log", "/own_cold.log", "/negated.log", "/negated_cold.log"}) std::remove((logs + f).c_str());
    ::rmdir(dir);
    return g_Failures == 0 ? 0 : 1;
}

int gpu(const std::string& fixture)
{
    const char* const lib = std::getenv("PF_CUOPT_LIB");
    if (lib == nullptr || lib[0] == '\0' || !pf_Engine_CuOpt::probeOk())
    {
        std::cout << "SKIP  no installed cuOpt runs here (PF_CUOPT_LIB " << (lib != nullptr ? lib : "unset")
                  << ", probe " << pf_Engine_CuOpt::probeOutcome() << ")\n";
        return 77;
    }
    Lp base;
    if (!readFixture(fixture, base)) { std::cerr << "cannot read " << fixture << "\n"; return 2; }
    const double contract = pf_OraclePointContract();
    const pf_EngineChoice pdlp = choiceOf(pf_OracleEngine::CuOptPdlp);
    const Lp rev = revised(base, "demand");
    OsiClpSolverInterface exactRev;
    load(exactRev, rev);
    exactRev.initialSolve();
    // the base, cold; the point the root keeps is its answer where admitted, else the way back's (CLP's)
    pf_RootHold hold;
    hold.model = 1UL;
    hold.givePoint = true;
    OsiClpSolverInterface atBase;
    load(atBase, base);
    pf_EngineSolve first;
    const bool firstOk = pf_EngineSolveFused(&atBase, pdlp, first, &hold);
    if (firstOk && first.optimal && !pf_EnginePointRefused(first))
    {
        hold.x = first.x;
        hold.y = first.y;
    }
    else
    {
        OsiClpSolverInterface back;
        load(back, base);
        back.initialSolve();
        hold.x.assign(back.getColSolution(), back.getColSolution() + base.cols());
        hold.y.assign(back.getRowPrice(), back.getRowPrice() + base.rows());
    }
    hold.pointModel = hold.model;
    OsiClpSolverInterface atRev;
    load(atRev, rev);
    pf_EngineSolve warm;
    const bool warmOk = pf_EngineSolveFused(&atRev, pdlp, warm, &hold);
    OsiClpSolverInterface atRevCold;
    load(atRevCold, rev);
    pf_EngineSolve cold;
    const bool coldOk = pf_EngineSolveFused(&atRevCold, pdlp, cold, nullptr);
    check(warmOk && warm.start == "warm" && warm.startWhy == "given", "PDLP was handed the base answer's point: warm");
    check(coldOk && cold.optimal && warm.optimal && !pf_EnginePointRefused(warm) && !pf_EnginePointRefused(cold),
          "PDLP's warm and cold answers to the revision are admitted under the contract");
    check(sameOptimum(warm.objective, exactRev.getObjValue(), contract) && sameOptimum(cold.objective, exactRev.getObjValue(), contract),
          "both are the revision's optimum within the contract's scale");
    check(wordOf(warm) == wordOf(cold), "the same word: " + wordOf(warm));
    std::cout << "      cuopt pdlp demand: cold " << cold.iterations << " iterations " << cold.solveMs << " ms, warm "
              << warm.iterations << " iterations " << warm.solveMs << " ms; objectives " << cold.objective << " "
              << warm.objective << " (exact " << exactRev.getObjValue() << ")\n";
    hold.corruptWarmPoint = true;
    OsiClpSolverInterface atRevHook;
    load(atRevHook, rev);
    pf_EngineSolve hooked;
    const bool hookedOk = pf_EngineSolveFused(&atRevHook, pdlp, hooked, &hold);
    check(hookedOk && !hooked.corrupted.empty() && hooked.start == "cold" && hooked.startWhy == "warm_refused"
          && hooked.optimal && !pf_EnginePointRefused(hooked) && wordOf(hooked) == wordOf(cold),
          "a corrupted warm point is refused and answered as a cold start is, the same word: " + hooked.corrupted);
    return g_Failures == 0 ? 0 : 1;
}
}   // namespace

/** What the seed keeps of an answer it admits to its hold (pf_DecompApp::oracleSeed()): the point, and the answer whole. */
void keepAnswer(pf_RootHold& hold, const OsiSolverInterface& si, const pf_EngineSolve& e, bool clp, bool inexact)
{
    hold.x = e.x;
    hold.y = e.y;
    hold.pointModel = hold.model;
    hold.answerLp = hold.lp;
    hold.answerCosts.assign(si.getObjCoefficients(), si.getObjCoefficients() + si.getNumCols());
    hold.answerObjective = e.objective;
    hold.answerEngine = e.engine;
    hold.answerStatus = e.status;
    hold.answerClp = clp;
    hold.answerInexact = inexact;
}

/** The LP `lp` adopted against `kept`, as pf_OracleLP::adoptWithStart() adopts it: one more LP, and its start. */
pf_RootStartDecision adoptAgain(pf_RootHold& hold, const Lp& kept, const Lp& lp)
{
    hold.lp++;
    return pf_DecideRootStart(shapeOf(kept), shapeOf(lp));
}

int unchanged(const std::string& fixture)
{
    Lp base;
    if (!readFixture(fixture, base)) { std::cerr << "cannot read " << fixture << "\n"; return 2; }
    // no engine of the GPU can run in this process: a carried answer that called one would not be an answer
    setenv("PF_CUOPT_FORCE_UNAVAILABLE", "1", 1);
    setenv("PF_CUOPT_LIB", "/nonexistent/libcuopt.so", 1);
    // the base: adopted first (one LP), solved by HiGHS, its answer kept as the seed keeps it
    pf_RootHold hold;
    hold.model = 1UL;
    hold.lp = 1UL;
    OsiClpSolverInterface atBase;
    load(atBase, base);
    pf_EngineSolve first;
    const bool firstOk = pf_EngineSolveFused(&atBase, choiceOf(pf_OracleEngine::Highs), first, &hold);
    check(firstOk && first.optimal && first.haveValues, "the base: HiGHS answers it");
    keepAnswer(hold, atBase, first, false, false);
    // the same LP and costs again
    pf_RootStartDecision d = adoptAgain(hold, base, base);
    OsiClpSolverInterface atSame;
    load(atSame, base);
    check(d.warm && d.why == "data" && d.movedCols.empty() && d.movedRows.empty()
          && pf_RootAnswerCarries(d, hold, atSame.getObjCoefficients(), atSame.getNumCols(), atSame.getNumRows()),
          "the same LP under the same costs again: unchanged, the kept answer carries");
    pf_EngineChoice highs = choiceOf(pf_OracleEngine::Highs);
    highs.chosenBy = "unchanged";
    const std::shared_ptr<Highs> heldHighs = hold.highs;
    const unsigned long heldHighsModel = hold.highsModel;
    pf_EngineSolve carried;
    const bool carriedOk = pf_EngineCarryKept(&atSame, highs, hold, carried);
    check(carriedOk && carried.optimal && carried.haveValues && carried.engine == "highs" && carried.status == first.status,
          "carried: HiGHS's answer with its status word (" + carried.status + ")");
    check(carried.x.size() == first.x.size() && carried.y.size() == first.y.size()
          && sameArray(carried.x.data(), first.x.data(), static_cast<int>(first.x.size()))
          && sameArray(carried.y.data(), first.y.data(), static_cast<int>(first.y.size()))
          && sameBits(carried.objective, first.objective),
          "carried: the kept primal, duals and objective, to the bit");
    check(carried.iterations == 0L && carried.solveMs == 0.0 && carried.start == "none" && carried.startWhy == "unchanged"
          && hold.highs == heldHighs && hold.highsModel == heldHighsModel,
          "carried: no engine ran (no iteration, no time, the kept HiGHS object the same, of the same generation)");
    pf_RootHold bare = hold;
    bare.highs.reset();
    pf_EngineSolve carriedBare;
    check(pf_EngineCarryKept(&atSame, highs, bare, carriedBare)
          && sameArray(carriedBare.x.data(), first.x.data(), static_cast<int>(first.x.size()))
          && sameBits(carriedBare.objective, first.objective),
          "carried with no HiGHS object held at all: the same answer (it needs no engine)");
    check(carried.primalViolRows == first.primalViolRows && carried.primalViolRowsApp == first.primalViolRowsApp
          && carried.boundViolRows == first.boundViolRows && carried.boundViolRowsApp == first.boundViolRowsApp
          && sameBits(carried.primalViolMax, first.primalViolMax) && !pf_EnginePointRefused(carried),
          "carried: its check runs at the new revision and finds what it found at the base: admitted under the contract");
    // the GPU's kept answer: the same point carried as PDLP's, where no GPU engine can run
    pf_EngineChoice pdlp = choiceOf(pf_OracleEngine::CuOptPdlp);
    pf_EngineSolve refusedHere;
    OsiClpSolverInterface atSameGpu;
    load(atSameGpu, base);
    check(!pf_EngineSolveFused(&atSameGpu, pdlp, refusedHere, nullptr),
          "this process cannot run cuOpt: a PDLP solve is refused (" + refusedHere.status + ")");
    pf_EngineSolve carriedGpu;
    check(pf_EngineCarryKept(&atSameGpu, pdlp, hold, carriedGpu) && carriedGpu.optimal && carriedGpu.engine == "cuopt_pdlp"
          && sameArray(carriedGpu.x.data(), first.x.data(), static_cast<int>(first.x.size()))
          && !pf_EnginePointRefused(carriedGpu),
          "a PDLP answer is carried with no GPU engine, and its point is checked and admitted");
    // a kept point that this revision's check refuses: carried, then refused, as a refused point is
    pf_RootHold moved = hold;
    double worst = 0.0;
    std::size_t pick = 0U;
    for (std::size_t k = 0U; k < moved.x.size(); ++k) if (std::fabs(moved.x[k]) > worst) { worst = std::fabs(moved.x[k]); pick = k; }
    moved.x[pick] += 1.0 + worst;
    pf_EngineSolve carriedMoved;
    check(pf_RootAnswerCarries(d, moved, atSame.getObjCoefficients(), atSame.getNumCols(), atSame.getNumRows())
          && pf_EngineCarryKept(&atSame, pdlp, moved, carriedMoved) && pf_EnginePointRefused(carriedMoved),
          "a kept point the check refuses at the new revision is carried and refused, as a refused point is");
    // CLP's kept solution: carried as CLP's, its own status standing for it (no check runs on it, as at its solve)
    pf_RootHold clpHold = hold;
    OsiClpSolverInterface clpBase;
    load(clpBase, base);
    clpBase.initialSolve();
    pf_EngineSolve clpAnswer;
    clpAnswer.engine = "clp";
    clpAnswer.objective = clpBase.getObjValue();
    clpAnswer.x.assign(clpBase.getColSolution(), clpBase.getColSolution() + clpBase.getNumCols());
    clpAnswer.y.assign(clpBase.getRowPrice(), clpBase.getRowPrice() + clpBase.getNumRows());
    keepAnswer(clpHold, clpBase, clpAnswer, true, false);
    clpHold.answerLp = hold.answerLp;   // the base's answer, as the answers above
    pf_EngineSolve carriedClp;
    check(pf_RootAnswerCarries(d, clpHold, atSame.getObjCoefficients(), atSame.getNumCols(), atSame.getNumRows())
          && pf_EngineCarryKept(&atSame, choiceOf(pf_OracleEngine::Clp), clpHold, carriedClp) && carriedClp.engine == "clp"
          && carriedClp.primalViolRows == -1L && sameBits(carriedClp.objective, clpBase.getObjValue()),
          "CLP's kept solution is carried as CLP's, with its objective, no check run on it");
    // each change is solved
    for (const char* change : {"prices", "demand", "limits", "coefficient", "row_dropped"})
    {
        pf_RootHold h = hold;
        const Lp rev = revised(base, change);
        const pf_RootStartDecision dr = adoptAgain(h, base, rev);
        OsiClpSolverInterface atRev;
        load(atRev, rev);
        check(!pf_RootAnswerCarries(dr, h, atRev.getObjCoefficients(), atRev.getNumCols(), atRev.getNumRows()),
              std::string(change) + ": the revision moved something, and it is solved");
    }
    {
        pf_RootHold h = hold;
        h.lp++;   // an LP adopted after the kept answer's, whose solve kept no answer
        const pf_RootStartDecision dr = adoptAgain(h, base, base);
        check(!pf_RootAnswerCarries(dr, h, atSame.getObjCoefficients(), atSame.getNumCols(), atSame.getNumRows()),
              "an answer of an LP before the last: solved");
        pf_RootHold none;
        none.lp = 2UL;
        check(!pf_RootAnswerCarries(d, none, atSame.getObjCoefficients(), atSame.getNumCols(), atSame.getNumRows()),
              "no answer kept: solved");
    }
    // the carried answer, kept again as the seed keeps every answer, carries at the next unchanged revision too
    {
        pf_RootHold h = hold;
        keepAnswer(h, atSame, carried, false, false);
        const pf_RootStartDecision again = adoptAgain(h, base, base);
        check(pf_RootAnswerCarries(again, h, atSame.getObjCoefficients(), atSame.getNumCols(), atSame.getNumRows()),
              "a carried answer, kept again, carries at the next unchanged revision");
    }
    return g_Failures == 0 ? 0 : 1;
}

/** A row of `lp` whose columns' bounds hold its activity below a finite maximum, and that maximum; -1 where none is. */
int rowBoundedAbove(const Lp& lp, double& mostOut)
{
    CoinPackedMatrix byRow;
    byRow.reverseOrderedCopyOf(lp.M);
    for (int i = 0; i < byRow.getNumRows(); ++i)
    {
        const CoinBigIndex first = byRow.getVectorStarts()[i];
        const int length = byRow.getVectorLengths()[i];
        double most = 0.0;
        bool finite = length > 0;
        for (int k = 0; k < length && finite; ++k)
        {
            const std::size_t j = static_cast<std::size_t>(byRow.getIndices()[first + k]);
            const double a = byRow.getElements()[first + k];
            const double bound = (a > 0.0) ? lp.colUpper[j] : lp.colLower[j];
            finite = std::fabs(bound) < 1.0e30;
            most += a * bound;
        }
        if (finite)
        {
            mostOut = most;
            return i;
        }
    }
    return -1;
}

/** min x + 2y subject to x + y >= d, 0 <= x, y <= 5: d moves 2 -> 3 (warm), 3 -> 11 (no point satisfies it),
 *  11 -> 4, each a data change solved on the hold HiGHS keeps. */
void warmFailSmall()
{
    OsiClpSolverInterface si;
    si.messageHandler()->setLogLevel(0);
    CoinPackedMatrix M(false, 0.0, 0.0);
    M.setDimensions(0, 2);
    CoinPackedVector row;
    row.insert(0, 1.0);
    row.insert(1, 1.0);
    M.appendRow(row);
    const double lb[2] = {0.0, 0.0}, ub[2] = {5.0, 5.0}, c[2] = {1.0, 2.0};
    const double rlo[1] = {2.0}, rup[1] = {si.getInfinity()};
    si.loadProblem(M, lb, ub, c, rlo, rup);
    const pf_EngineChoice highs = choiceOf(pf_OracleEngine::Highs);
    pf_RootHold hold;
    hold.model = 1UL;
    pf_EngineSolve first;
    bool ok = pf_EngineSolveFused(&si, highs, first, &hold);
    check(ok && first.optimal && first.start == "cold" && first.startWhy == "new" && hold.highs
          && sameOptimum(first.objective, 2.0, 1.0e-9), "x + y >= 2: the first solve is cold, on a new object the hold keeps; 2");
    si.setRowBounds(0, 3.0, si.getInfinity());
    pf_EngineSolve warm;
    ok = pf_EngineSolveFused(&si, highs, warm, &hold);
    check(ok && warm.optimal && warm.start == "warm" && warm.startWhy == "kept" && sameOptimum(warm.objective, 3.0, 1.0e-9),
          "x + y >= 3: a data change, solved warm on the kept object; 3");
    const std::weak_ptr<Highs> kept = hold.highs;
    si.setRowBounds(0, 11.0, si.getInfinity());
    pf_EngineSolve failed;
    ok = pf_EngineSolveFused(&si, highs, failed, &hold);
    check(ok && !failed.optimal && failed.status == "Infeasible", "x + y >= 11 with x, y <= 5: not answered optimal; " + failed.status);
    check(failed.start == "cold" && failed.startWhy.compare(0, 11, "kept_ended_") == 0 && failed.warmMs > 0.0,
          "its run on the kept object did not end optimal and it was solved again cold: start=" + failed.start + " start_why="
          + failed.startWhy);
    check(hold.highs && kept.expired(), "on a fresh object, which the hold keeps; the object it held is gone");
    si.setRowBounds(0, 4.0, si.getInfinity());
    pf_EngineSolve again;
    ok = pf_EngineSolveFused(&si, highs, again, &hold);
    check(ok && again.optimal && again.start == "warm" && again.startWhy == "kept" && sameOptimum(again.objective, 4.0, 1.0e-9),
          "x + y >= 4: the next revision is solved warm on that object; 4");
}

int warmFail(const std::string& fixture)
{
    warmFailSmall();
    Lp base;
    if (!readFixture(fixture, base)) { std::cerr << "cannot read " << fixture << "\n"; return 2; }
    const pf_EngineChoice highs = choiceOf(pf_OracleEngine::Highs);
    pf_RootHold hold;
    hold.model = 1UL;
    OsiClpSolverInterface atBase;
    load(atBase, base);
    pf_EngineSolve first;
    const bool firstOk = pf_EngineSolveFused(&atBase, highs, first, &hold);
    check(firstOk && first.optimal && first.start == "cold" && first.startWhy == "new" && hold.highs,
          "HiGHS's first solve makes the object the hold keeps");
    // a data change no point satisfies: one row's lower side above what its columns' bounds allow
    double most = 0.0;
    const int row = rowBoundedAbove(base, most);
    check(row >= 0, "the fixture has a row whose columns' bounds hold its activity below a finite maximum");
    if (row < 0) return 1;
    Lp beyond = base;
    const std::size_t r = static_cast<std::size_t>(row);
    beyond.rowLower[r] = most + 1.0;
    beyond.rowUpper[r] = std::max(beyond.rowUpper[r], most + 1.0);
    const pf_RootStartDecision d = pf_DecideRootStart(shapeOf(base), shapeOf(beyond));
    check(d.warm && d.why == "data" && d.movedCols.empty() && d.movedRows.size() == 1U && d.movedRows[0] == row,
          "the revision is a data change of that one row's sides: the root starts it warm");
    const std::weak_ptr<Highs> kept = hold.highs;
    OsiClpSolverInterface atBeyond;
    load(atBeyond, beyond);
    pf_EngineSolve failed;
    const bool failedOk = pf_EngineSolveFused(&atBeyond, highs, failed, &hold);
    check(failedOk && !failed.optimal, "the revision no point satisfies is not answered optimal: " + failed.status);
    check(failed.start == "cold" && failed.startWhy.compare(0, 11, "kept_ended_") == 0 && failed.warmMs > 0.0,
          "its run on the kept object did not end optimal and it was solved again cold: start=" + failed.start
          + " start_why=" + failed.startWhy);
    check(hold.highs && kept.expired() && hold.highsModel == hold.model,
          "on a fresh object, which the hold keeps; the object it held is gone");
    OsiClpSolverInterface atBeyondCold;
    load(atBeyondCold, beyond);
    pf_EngineSolve cold;
    const bool coldOk = pf_EngineSolveFused(&atBeyondCold, highs, cold, nullptr);
    check(coldOk && !cold.optimal && cold.status == failed.status,
          "its word is the one a solve with nothing kept gives: " + failed.status + " / " + cold.status);
    // the base again, a data change back: served on the object kept after the cold solve
    OsiClpSolverInterface again;
    load(again, base);
    pf_EngineSolve back;
    const bool backOk = pf_EngineSolveFused(&again, highs, back, &hold);
    check(backOk && back.optimal && back.start == "warm" && back.startWhy == "kept",
          "the next revision is solved warm on that object: start=" + back.start + " start_why=" + back.startWhy);
    check(sameOptimum(back.objective, first.objective, 1.0e-9), "and answers the first solve's optimum");
    std::cout << "      row " << row << " asked for " << (most + 1.0) << " where its columns allow " << most << "; warm "
              << failed.startWhy << "; " << first.objective << " / " << back.objective << "\n";
    return g_Failures == 0 ? 0 : 1;
}

int main(int argc, char** argv)
{
    if (argc < 3) return 2;
    const std::string mode = argv[1];
    // the application contract every mode runs under, read once by the process's configuration
    setenv("PF_CONFIG", (mode == "gpu" || mode == "gpu_own") ? "pf.oracle.point_contract=1e-4;pf.oracle.engine_tol=1e-6"
                                                             : "pf.oracle.point_contract=1e-6", 1);
    if (mode == "decide") return decide(argv[2]);
    if (mode == "patch") return patch(argv[2]);
    if (mode == "exact") return exact(argv[2]);
    if (mode == "warm_fail") return warmFail(argv[2]);
    if (mode == "stub" && argc == 4) return stub(argv[2], argv[3]);
    if (mode == "corrupt")
    {
        setenv("PF_TEST_FAULT_WARM", "corrupt@1038", 1);
        return corrupt(argv[2]);
    }
    if (mode == "threw") return threw(argv[2]);
    if (mode == "gpu") return gpu(argv[2]);
    if (mode == "gpu_own") return gpuOwn(argv[2]);
    if (mode == "unchanged") return unchanged(argv[2]);
    return 2;
}
