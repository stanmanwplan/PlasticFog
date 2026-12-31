//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_EngineContract.cpp -- pf_EngineContract.h: part T: THE TRACE OF A POINT. A dry run of the stages an inexact
// engine's primal would go through if it were seeded; records only, nothing here seeds, files or changes anything.
// Nothing here runs with PF_TEST_ENGINE_TRACE unset.

#include "pf_EngineContract.h"
#include "pf_PointRules.h"
#include "pf_RowCheck.h"

#include <coin/CoinPackedMatrix.hpp>
#include <coin/CoinPackedVector.hpp>
#include <coin/CoinShallowPackedVector.hpp>
#include <coin/OsiClpSolverInterface.hpp>
#include <coin/OsiSolverInterface.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <sstream>

namespace
{
/**
 * One row at one point, judged as every point check judges it (pf_RowCheck.h), at 1e-9 and at 1e-6 of max(1, |side|)
 * on each side: the outward enclosure decides where it can, and a side it leaves uncertain is settled by the row's exact
 * activity. `distance` is how far the row stands past the side it is judged against at 1e-9 (0 inside), `side` that
 * side's scale. A side at or beyond 1e20 in magnitude is no side (pf_PointRules.h). Rows settled exactly at 1e-9 are
 * counted in `exact` for the record.
 */
struct JudgedRow
{
    double distance = 0.0;
    double side = 1.0;
    bool strict = false;
    bool app = false;
};

JudgedRow judgeRow(const CoinShallowPackedVector& row, const double* x, std::size_t n, double lb, double ub, int r,
                   pf_RowExactTally& exact)
{
    const auto terms = [&row, x, n](const auto& add)
    {
        for (int k = 0; k < row.getNumElements(); k++)
        {
            const int j = row.getIndices()[k];
            if (j >= 0 && static_cast<std::size_t>(j) < n) add(row.getElements()[k], x[static_cast<std::size_t>(j)]);
        }
    };
    const bool hasLower = lb > -1.0e20, hasUpper = ub < 1.0e20;
    const double lowerScale = hasLower ? std::max(1.0, std::fabs(lb)) : 1.0;
    const double upperScale = hasUpper ? std::max(1.0, std::fabs(ub)) : 1.0;
    const pf_RowJudgement strict = pf_JudgeRow(terms, hasLower, lb, 1.0e-9 * lowerScale, hasUpper, ub, 1.0e-9 * upperScale);
    const pf_RowJudgement app = pf_JudgeRow(terms, hasLower, lb, 1.0e-6 * lowerScale, hasUpper, ub, 1.0e-6 * upperScale);
    JudgedRow out;
    out.side = strict.lowerSide ? lowerScale : upperScale;
    out.distance = strict.residual;
    out.strict = strict.violated;
    out.app = app.violated;
    exact.add(strict, std::to_string(r), 1.0e-9 * out.side);
    return out;
}

/** The residuals of a set of rows at one point. */
struct RowTally
{
    double worst = 0.0;
    int worstRow = -1;
    double worstSide = 1.0;
    long strict = 0L;       // rows beyond 1e-9 x max(1, |side|)
    long app = 0L;          // rows beyond 1e-6 x max(1, |side|)
    long rows = 0L;
    void note(int r, const JudgedRow& judged)
    {
        rows++;
        if (judged.distance > worst) { worst = judged.distance; worstRow = r; worstSide = judged.side; }
        if (judged.strict) strict++;
        if (judged.app) app++;
    }
};

std::string nameOf(const std::vector<std::string>& names, int i)
{
    if (i >= 0 && static_cast<std::size_t>(i) < names.size() && !names[static_cast<std::size_t>(i)].empty())
    {
        std::string n = names[static_cast<std::size_t>(i)];
        for (std::size_t k = 0U; k < n.size(); k++) if (n[k] == ' ' || n[k] == '"') n[k] = '_';
        return n;
    }
    return std::to_string(i);
}

/** One recomposed master point's residuals over the core rows; `mo` marks the master-only columns. */
struct MasterResidual
{
    RowTally tally;
    long strictWithMo = 0L;
    bool worstHasMo = false;
    std::string list;       // the first rows beyond 1e-9: index:name:residual:mo
};

MasterResidual coreResidual(const CoinPackedMatrix& byRow, int nCoreRows, const double* rowLB, const double* rowUB,
                            const std::vector<double>& xhat, const std::vector<char>& mo, const std::vector<std::string>& rowNames)
{
    MasterResidual out;
    std::ostringstream list;
    list.precision(6);
    int listed = 0;
    pf_RowExactTally exact;
    for (int r = 0; r < nCoreRows; r++)
    {
        const CoinShallowPackedVector row = byRow.getVector(r);
        const int* const ind = row.getIndices();
        bool hasMo = false;
        for (int k = 0; k < row.getNumElements(); k++)
        {
            const int j = ind[k];
            if (j < 0 || static_cast<std::size_t>(j) >= xhat.size()) continue;
            if (mo[static_cast<std::size_t>(j)]) hasMo = true;
        }
        const JudgedRow judged = judgeRow(row, xhat.data(), xhat.size(), rowLB[r], rowUB[r], r, exact);
        const double v = judged.distance;
        const int before = out.tally.worstRow;
        out.tally.note(r, judged);
        if (out.tally.worstRow != before) out.worstHasMo = hasMo;
        if (judged.strict)
        {
            if (hasMo) out.strictWithMo++;
            if (listed < 12)
            {
                list << (listed ? "," : "") << r << ":" << nameOf(rowNames, r) << ":" << v << ":mo" << (hasMo ? 1 : 0);
                listed++;
            }
        }
    }
    out.list = list.str().empty() ? std::string("-") : list.str();
    exact.record("engine_trace");
    return out;
}

/**
 * DIP's master over ONE column per block (the block's slice) and the master-only columns: the LP createMasterProblem()
 * would hold after the seeds, each column's core coefficients A''s packed as DIP packs them (kept iff |a| > tolZero),
 * its convexity coefficient 1; solved by CLP. Returns the master-only columns' values and the weights.
 */
struct MasterSolve
{
    bool solved = false;
    std::string status = "-";
    double objective = std::numeric_limits<double>::quiet_NaN();
    std::vector<double> mo;         // by position in the master-only list
    std::vector<double> lambda;     // by block position
    long dropped = 0L;
    double droppedSum = 0.0;
};

MasterSolve masterOverSlices(const pf_TraceInput& in, const CoinPackedMatrix& byCol, const std::vector<int>& moCols,
                             const std::vector<std::vector<double> >& denseCols, const std::vector<double>& colCost, double tolZero)
{
    MasterSolve out;
    const int nB = static_cast<int>(in.blocks.size());
    const int nMO = static_cast<int>(moCols.size());
    const int nRows = in.nCoreRows + nB;
    CoinPackedMatrix M(true, 0.0, 0.0);
    M.setDimensions(nRows, 0);
    std::vector<double> clb, cub, obj;
    for (int q = 0; q < nMO; q++)
    {
        const int j = moCols[static_cast<std::size_t>(q)];
        const CoinShallowPackedVector col = byCol.getVector(j);
        CoinPackedVector v;
        for (int k = 0; k < col.getNumElements(); k++)
            if (col.getIndices()[k] < in.nCoreRows) v.insert(col.getIndices()[k], col.getElements()[k]);
        M.appendCol(v);
        clb.push_back(in.colLB[j]);
        cub.push_back(in.colUB[j]);
        obj.push_back(in.objective[j]);
    }
    for (int b = 0; b < nB; b++)
    {
        const std::vector<double>& dense = denseCols[static_cast<std::size_t>(b)];
        CoinPackedVector v;
        for (int r = 0; r < in.nCoreRows; r++)
        {
            const double a = dense[static_cast<std::size_t>(r)];
            if (std::fabs(a) > tolZero) v.insert(r, a);     // UtilPackedVectorFromDense(): kept iff fabs(a) > etol
            else if (a != 0.0) { out.dropped++; out.droppedSum += std::fabs(a); }
        }
        v.insert(in.nCoreRows + b, 1.0);
        M.appendCol(v);
        clb.push_back(0.0);
        cub.push_back(1.0e30);
        obj.push_back(colCost[static_cast<std::size_t>(b)]);
    }
    std::vector<double> rlb(static_cast<std::size_t>(nRows), 1.0), rub(static_cast<std::size_t>(nRows), 1.0);
    for (int r = 0; r < in.nCoreRows; r++)
    {
        rlb[static_cast<std::size_t>(r)] = (in.rowLB[r] <= -1.0e20) ? -1.0e30 : in.rowLB[r];
        rub[static_cast<std::size_t>(r)] = (in.rowUB[r] >= 1.0e20) ? 1.0e30 : in.rowUB[r];
    }
    for (std::size_t q = 0U; q < clb.size(); q++)
    {
        if (clb[q] <= -1.0e20) clb[q] = -1.0e30;
        if (cub[q] >= 1.0e20) cub[q] = 1.0e30;
    }
    OsiClpSolverInterface lp;
    lp.messageHandler()->setLogLevel(0);
    lp.setHintParam(OsiDoReducePrint, true, OsiHintTry);
    lp.loadProblem(M, clb.data(), cub.data(), obj.data(), rlb.data(), rub.data());
    lp.initialSolve();
    out.status = lp.isProvenOptimal() ? "optimal" : lp.isProvenPrimalInfeasible() ? "infeasible"
        : lp.isProvenDualInfeasible() ? "unbounded" : "not_optimal";
    out.solved = lp.isProvenOptimal();
    if (!out.solved) return out;
    out.objective = lp.getObjValue();
    const double* const s = lp.getColSolution();
    out.mo.assign(s, s + nMO);
    out.lambda.assign(s + nMO, s + nMO + nB);
    return out;
}
}   // namespace

void pf_EngineTraceRun(const pf_TraceInput& in)
{
    if (in.si == nullptr || in.x == nullptr || in.coreM == nullptr || in.rowLB == nullptr || in.rowUB == nullptr
        || in.colLB == nullptr || in.colUB == nullptr || in.objective == nullptr) return;
    const OsiSolverInterface* const si = in.si;
    const int rows = si->getNumRows(), cols = si->getNumCols();
    const double* const x = in.x;
    std::ostringstream head;
    head << " service=" << in.service << " campaign=" << in.campaign << " engine=" << in.engine << " role=" << in.role;
    const std::string H = head.str();

    //------------------------------------------------------------------ stage 1: the raw engine x on the fused LP
    const double* const rlb = si->getRowLower();
    const double* const rub = si->getRowUpper();
    const double* const clb = si->getColLower();
    const double* const cub = si->getColUpper();
    const CoinPackedMatrix* const lpByRow = si->getMatrixByRow();
    std::vector<JudgedRow> judgedRows(static_cast<std::size_t>(rows));
    pf_RowExactTally exactRows;
    RowTally all, coreT;
    for (int r = 0; r < rows; r++)
    {
        judgedRows[static_cast<std::size_t>(r)] =
            judgeRow(lpByRow->getVector(r), x, static_cast<std::size_t>(cols), rlb[r], rub[r], r, exactRows);
        all.note(r, judgedRows[static_cast<std::size_t>(r)]);
        if (r < in.nCoreRows) coreT.note(r, judgedRows[static_cast<std::size_t>(r)]);
    }
    exactRows.record("engine_trace");
    double bworst = 0.0;
    long bstrict = 0L, bapp = 0L;
    for (int j = 0; j < cols; j++)
    {
        double v = 0.0, at = 0.0;
        if (clb[j] > -si->getInfinity() && x[j] < clb[j]) { v = clb[j] - x[j]; at = clb[j]; }
        if (cub[j] < si->getInfinity() && x[j] > cub[j] && x[j] - cub[j] > v) { v = x[j] - cub[j]; at = cub[j]; }
        if (v > bworst) bworst = v;
        if (v > 1.0e-9 * std::max(1.0, std::fabs(at))) bstrict++;
        if (v > 1.0e-6 * std::max(1.0, std::fabs(at))) bapp++;
    }
    {
        std::ostringstream o;
        o.precision(17);
        o << "PF_TEST_ENGINE_TRACE event=stage1" << H << " lp_rows=" << rows << " lp_cols=" << cols << " core_rows=" << in.nCoreRows
          << " own_cols=" << in.nCols << " worst_row_viol=" << all.worst << " worst_row=" << all.worstRow
          << " worst_row_is_core=" << ((all.worstRow >= 0 && all.worstRow < in.nCoreRows) ? 1 : 0) << " worst_row_side=" << all.worstSide
          << " rows_beyond_1e-9=" << all.strict << " rows_beyond_1e-6=" << all.app
          << " core_worst_viol=" << coreT.worst << " core_rows_beyond_1e-9=" << coreT.strict << " core_rows_beyond_1e-6=" << coreT.app
          << " worst_bound_viol=" << bworst << " bounds_beyond_1e-9=" << bstrict << " bounds_beyond_1e-6=" << bapp << "\n";
        std::cout << o.str();
    }

    //------------------------------------------------------------------ stage 2: each block's slice against its own rows
    RowTally blocksT;
    for (std::size_t bi = 0U; bi < in.blocks.size(); bi++)
    {
        const pf_TraceBlock& b = in.blocks[bi];
        RowTally t;
        for (int r = b.rowFirst; r < b.rowLast && r < rows; r++)
        {
            t.note(r, judgedRows[static_cast<std::size_t>(r)]);
            blocksT.note(r, judgedRows[static_cast<std::size_t>(r)]);
        }
        double xmax = 0.0, bw = 0.0;
        long bs = 0L;
        const auto bound = [&](int j)
        {
            if (j < 0 || j >= cols) return;
            if (std::fabs(x[j]) > xmax) xmax = std::fabs(x[j]);
            double v = 0.0;
            if (clb[j] > -si->getInfinity() && x[j] < clb[j]) v = clb[j] - x[j];
            if (cub[j] < si->getInfinity() && x[j] > cub[j]) v = std::max(v, x[j] - cub[j]);
            if (v > bw) bw = v;
            if (v > 1.0e-9 * std::max(1.0, std::fabs(x[j]))) bs++;
        };
        for (std::size_t k = 0U; k < b.own.size(); k++) bound(b.own[k]);
        for (std::size_t k = 0U; k < b.extra.size(); k++) bound(b.extra[k]);
        const double sliceTol = 1.0e-7 * std::max(1.0, xmax);      // the slice tolerance (pf_OracleSliceTol)
        std::ostringstream o;
        o.precision(17);
        o << "PF_TEST_ENGINE_TRACE event=stage2" << H << " block=" << b.id << " child_is_mid=" << (b.mid ? 1 : 0)
          << " gathered=" << (b.gathered ? 1 : 0) << " block_rows=" << (b.rowLast - b.rowFirst) << " own_cols=" << b.own.size()
          << " extra_cols=" << b.extra.size() << " worst_row_viol=" << t.worst << " worst_row=" << t.worstRow
          << " rows_beyond_1e-9=" << t.strict << " rows_beyond_1e-6=" << t.app << " worst_bound_viol=" << bw
          << " bounds_beyond_1e-9=" << bs << " slice_tol=" << sliceTol
          << " validated_at_slice_tol=" << ((t.worst <= sliceTol && bw <= sliceTol) ? 1 : 0) << "\n";
        std::cout << o.str();
    }
    {
        std::ostringstream o;
        o.precision(17);
        o << "PF_TEST_ENGINE_TRACE event=stage2_sum" << H << " blocks=" << in.blocks.size() << " block_rows=" << blocksT.rows
          << " worst_row_viol=" << blocksT.worst << " worst_row=" << blocksT.worstRow << " rows_beyond_1e-9=" << blocksT.strict
          << " rows_beyond_1e-6=" << blocksT.app << "\n";
        std::cout << o.str();
    }

    //------------------------------------------------------------------ stage 3: the slice as it would leave the process
    // The paths, from the code (pf_DecompApp.cpp, Messenger.idl, pf_SubtreeModel.h); the round trips MEASURED on the values.
    double lossLongDouble = 0.0, lossText17 = 0.0, lossText6 = 0.0, lossText6Rel = 0.0;
    long values = 0L;
    for (std::size_t bi = 0U; bi < in.blocks.size(); bi++)
    {
        const pf_TraceBlock& b = in.blocks[bi];
        for (std::size_t k = 0U; k < b.own.size(); k++)
        {
            const int j = b.own[k];
            if (j < 0 || j >= in.nCols || x[j] == 0.0) continue;
            values++;
            const long double wire = static_cast<long double>(x[j]);            // pfVar_ns::varValue::realValue
            lossLongDouble = std::max(lossLongDouble, std::fabs(static_cast<double>(wire) - x[j]));
            char buf[64];
            std::snprintf(buf, sizeof(buf), "%.17g", x[j]);                     // the gathered model text's number form
            lossText17 = std::max(lossText17, std::fabs(std::strtod(buf, nullptr) - x[j]));
            std::snprintf(buf, sizeof(buf), "%g", x[j]);                        // NOT on any path: the scale of a six-digit form
            const double l6 = std::fabs(std::strtod(buf, nullptr) - x[j]);
            lossText6 = std::max(lossText6, l6);
            lossText6Rel = std::max(lossText6Rel, l6 / std::max(1.0e-300, std::fabs(x[j])));
        }
    }
    {
        std::ostringstream o;
        o.precision(17);
        o << "PF_TEST_ENGINE_TRACE event=stage3" << H << " slice_values=" << values
          << " path_seed=in_process:oracleSeed()->seedSlice()->buildVarForBlock():pfVar_ns::var.value.realValue=x[j]:long_double:no_text"
          << " path_confirm=price_channel:oracleConfirmSlice():pfVar_ns::var.value.realValue:IDL_long_double(Messenger.idl:varValue):binary"
          << " path_plan_reply=price_channel:subprobSolutionVars.varValues:IDL_long_double:binary:read_by_pf_VarValueToDouble()"
          << " path_candidate_part=price_channel:checkCandidate():v.value.realValue=partSource[idx]:binary"
          << " path_model_text=gather_channel:pf_SubtreeModel.h:putNumber():%.17g"
          << " roundtrip_loss_long_double=" << lossLongDouble << " roundtrip_loss_text_17g=" << lossText17
          << " hypothetical_loss_6_digit_g_abs=" << lossText6 << " hypothetical_loss_6_digit_g_rel=" << lossText6Rel
          << " six_digit_format_on_any_path=0\n";
        std::cout << o.str();
    }

    //------------------------------------------------------------------ stage 4: the column as DIP would store it
    CoinPackedMatrix byColCopy, byRowCopy;
    const CoinPackedMatrix* byCol = in.coreM;
    const CoinPackedMatrix* byRow = in.coreM;
    if (in.coreM->isColOrdered()) { byRowCopy.reverseOrderedCopyOf(*in.coreM); byRow = &byRowCopy; }
    else { byColCopy.reverseOrderedCopyOf(*in.coreM); byCol = &byColCopy; }
    std::vector<char> owned(static_cast<std::size_t>(in.nCols), 0);
    std::vector<std::vector<double> > denseCols(in.blocks.size());
    std::vector<double> colCost(in.blocks.size(), 0.0);
    long totalEntries = 0L, totalLe8 = 0L, totalLt6 = 0L, totalMasterNnz = 0L, totalMasterDropped = 0L;
    double totalSumLe8 = 0.0, totalSumLt6 = 0.0, totalMasterDroppedSum = 0.0, masterDroppedMax = 0.0;
    for (std::size_t bi = 0U; bi < in.blocks.size(); bi++)
    {
        const pf_TraceBlock& b = in.blocks[bi];
        long entries = 0L, le8 = 0L, lt6 = 0L;
        double sumLe8 = 0.0, sumLt6 = 0.0;
        std::vector<double>& dense = denseCols[bi];
        dense.assign(static_cast<std::size_t>(in.nCoreRows), 0.0);
        for (std::size_t k = 0U; k < b.own.size(); k++)
        {
            const int j = b.own[k];
            if (j < 0 || j >= in.nCols) continue;
            owned[static_cast<std::size_t>(j)] = 1;
            const double v = x[j];
            if (v == 0.0) continue;
            entries++;
            if (std::fabs(v) <= in.pfZero) { le8++; sumLe8 += std::fabs(v); }
            if (std::fabs(v) < 1.0e-6) { lt6++; sumLt6 += std::fabs(v); }
            colCost[bi] += in.objective[j] * v;
            const CoinShallowPackedVector col = byCol->getVector(j);
            for (int q = 0; q < col.getNumElements(); q++)
                if (col.getIndices()[q] < in.nCoreRows) dense[static_cast<std::size_t>(col.getIndices()[q])] += col.getElements()[q] * v;
        }
        long nnz = 0L, dropped = 0L;
        double droppedSum = 0.0, droppedMax = 0.0;
        for (int r = 0; r < in.nCoreRows; r++)
        {
            const double a = dense[static_cast<std::size_t>(r)];
            if (a == 0.0) continue;
            nnz++;
            if (!(std::fabs(a) > in.tolZero)) { dropped++; droppedSum += std::fabs(a); droppedMax = std::max(droppedMax, std::fabs(a)); }
        }
        totalEntries += entries; totalLe8 += le8; totalLt6 += lt6; totalSumLe8 += sumLe8; totalSumLt6 += sumLt6;
        totalMasterNnz += nnz; totalMasterDropped += dropped; totalMasterDroppedSum += droppedSum; masterDroppedMax = std::max(masterDroppedMax, droppedMax);
        std::ostringstream o;
        o.precision(17);
        o << "PF_TEST_ENGINE_TRACE event=stage4" << H << " block=" << b.id << " slice_entries=" << entries
          << " entries_le_1e-8=" << le8 << " sum_le_1e-8=" << sumLe8 << " reply_path_drops_them=" << (in.keepTiny ? 0 : 1)
          << " entries_lt_1e-6=" << lt6 << " sum_lt_1e-6=" << sumLt6
          << " decompvar_ctor=DecompVar(ind,els,redCost,origCost,type):setVector:keeps_every_entry"
          << " decompvar_stored=" << (in.keepTiny ? entries : (entries - le8))
          << " master_col_nnz=" << nnz << " master_col_dropped_at_tolzero=" << dropped << " master_col_dropped_sum=" << droppedSum
          << " master_col_dropped_max=" << droppedMax << " dip_tolzero=" << in.tolZero << "\n";
        std::cout << o.str();
    }
    {
        std::ostringstream o;
        o.precision(17);
        o << "PF_TEST_ENGINE_TRACE event=stage4_sum" << H << " blocks=" << in.blocks.size() << " slice_entries=" << totalEntries
          << " entries_le_1e-8=" << totalLe8 << " sum_le_1e-8=" << totalSumLe8 << " entries_lt_1e-6=" << totalLt6 << " sum_lt_1e-6=" << totalSumLt6
          << " master_col_nnz=" << totalMasterNnz << " master_col_dropped_at_tolzero=" << totalMasterDropped
          << " master_col_dropped_sum=" << totalMasterDroppedSum << " master_col_dropped_max=" << masterDroppedMax
          << " dip_tolzero=" << in.tolZero
          << " where=DecompAlgo.cpp:createMasterProblem()/addVarsToPool():UtilPackedVectorFromDense(denseCol,m_param.TolZero)\n";
        std::cout << o.str();
    }

    //------------------------------------------------------------------ stage 5: the recomposed master point, four ways
    std::vector<int> moCols;
    std::vector<char> mo(static_cast<std::size_t>(in.nCols), 0);
    for (int j = 0; j < in.nCols; j++)
        if (!owned[static_cast<std::size_t>(j)]) { moCols.push_back(j); mo[static_cast<std::size_t>(j)] = 1; }
    std::vector<double> xhat(x, x + in.nCols);      // the blocks' coordinates are the columns' own entries in every variant
    const auto report = [&](const char* variant, const MasterResidual& res, const MasterSolve* ms) -> void
    {
        std::ostringstream o;
        o.precision(17);
        o << "PF_TEST_ENGINE_TRACE event=stage5" << H << " variant=" << variant << " master_rows=" << in.nCoreRows
          << " master_only_cols=" << moCols.size();
        if (ms != nullptr)
        {
            double lmin = 1.0e300, lmax = -1.0e300;
            for (std::size_t q = 0U; q < ms->lambda.size(); q++) { lmin = std::min(lmin, ms->lambda[q]); lmax = std::max(lmax, ms->lambda[q]); }
            o << " master_status=" << ms->status << " master_obj=" << ms->objective << " lambda_min=" << (ms->lambda.empty() ? 0.0 : lmin)
              << " lambda_max=" << (ms->lambda.empty() ? 0.0 : lmax) << " coefficients_dropped=" << ms->dropped << " dropped_sum=" << ms->droppedSum;
        }
        o << " worst_resid=" << res.tally.worst << " worst_row=" << res.tally.worstRow << " worst_row_name=" << nameOf(in.rowNames, res.tally.worstRow)
          << " worst_row_side=" << res.tally.worstSide << " worst_row_has_master_only=" << (res.worstHasMo ? 1 : 0)
          << " rows_beyond_1e-9=" << res.tally.strict << " rows_beyond_1e-9_with_master_only=" << res.strictWithMo
          << " rows_beyond_1e-6=" << res.tally.app << " rows=" << res.list << "\n";
        std::cout << o.str();
    };
    // (i) the master-only columns at the engine's own values
    const MasterResidual rEngine = coreResidual(*byRow, in.nCoreRows, in.rowLB, in.rowUB, xhat, mo, in.rowNames);
    report("engine_mo", rEngine, nullptr);
    // (ii) DIP's master over the truncated columns; (iii) over the exact columns
    const MasterSolve mTrunc = masterOverSlices(in, *byCol, moCols, denseCols, colCost, in.tolZero);
    MasterResidual rTrunc;
    if (mTrunc.solved)
    {
        std::vector<double> xh(xhat);
        for (std::size_t q = 0U; q < moCols.size(); q++) xh[static_cast<std::size_t>(moCols[q])] = mTrunc.mo[q];
        rTrunc = coreResidual(*byRow, in.nCoreRows, in.rowLB, in.rowUB, xh, mo, in.rowNames);
    }
    report("dip_master_truncated", rTrunc, &mTrunc);
    const MasterSolve mExact = masterOverSlices(in, *byCol, moCols, denseCols, colCost, 0.0);
    MasterResidual rExact;
    if (mExact.solved)
    {
        std::vector<double> xh(xhat);
        for (std::size_t q = 0U; q < moCols.size(); q++) xh[static_cast<std::size_t>(moCols[q])] = mExact.mo[q];
        rExact = coreResidual(*byRow, in.nCoreRows, in.rowLB, in.rowUB, xh, mo, in.rowNames);
    }
    report("master_exact_columns", rExact, &mExact);
    // (iv) every free master-only column one equality row pins, recomputed from the slices' entries in that row
    long recomputed = 0L;
    {
        std::vector<double> xh(xhat);
        for (std::size_t q = 0U; q < moCols.size(); q++)
        {
            const int j = moCols[q];
            if (!(in.colLB[j] <= -1.0e20 && in.colUB[j] >= 1.0e20)) continue;
            const CoinShallowPackedVector col = byCol->getVector(j);
            for (int k = 0; k < col.getNumElements(); k++)
            {
                const int r = col.getIndices()[k];
                const double a = col.getElements()[k];
                if (r >= in.nCoreRows || a == 0.0 || !(in.rowLB[r] > -1.0e20 && in.rowLB[r] == in.rowUB[r])) continue;
                const CoinShallowPackedVector row = byRow->getVector(r);
                double rest = 0.0;
                bool otherMo = false;
                for (int t = 0; t < row.getNumElements(); t++)
                {
                    const int c = row.getIndices()[t];
                    if (c == j || c < 0 || c >= in.nCols) continue;
                    if (mo[static_cast<std::size_t>(c)]) { otherMo = true; break; }
                    rest += row.getElements()[t] * xh[static_cast<std::size_t>(c)];
                }
                if (otherMo) continue;
                xh[static_cast<std::size_t>(j)] = (in.rowLB[r] - rest) / a;
                recomputed++;
                break;
            }
        }
        const MasterResidual rAgg = coreResidual(*byRow, in.nCoreRows, in.rowLB, in.rowUB, xh, mo, in.rowNames);
        report("aggregates_from_slices", rAgg, nullptr);
        // the verdict, from the numbers
        const bool lossy = (lossLongDouble > 0.0 || lossText17 > 0.0);
        const char* cause = "none";
        if (rEngine.tally.strict > 0L) cause = "a";
        else if (lossy) cause = "c";
        else if (mTrunc.solved && rTrunc.tally.strict > 0L && mExact.solved && rExact.tally.strict == 0L) cause = "b";
        else if (mExact.solved && rExact.tally.strict > 0L && rAgg.tally.strict == 0L) cause = "d";
        else if (!mTrunc.solved) cause = "master_not_solved";
        else if (rTrunc.tally.strict > 0L) cause = "unresolved";
        std::ostringstream o;
        o.precision(17);
        o << "PF_TEST_ENGINE_TRACE event=verdict" << H << " cause=" << cause
          << " legend=a:the_solver's;b:sparsification(DIP's_master_column_at_TolZero);c:representation_digits;d:the_aggregates';none:passes_1e-9"
          << " stage1_worst=" << all.worst << " stage1_rows_beyond_1e-9=" << all.strict
          << " stage5_engine_mo_worst=" << rEngine.tally.worst << " stage5_dip_truncated_worst=" << rTrunc.tally.worst
          << " stage5_exact_columns_worst=" << rExact.tally.worst << " stage5_aggregates_worst=" << rAgg.tally.worst
          << " free_master_only_recomputed=" << recomputed << " master_coefficients_dropped=" << totalMasterDropped
          << " master_dropped_sum=" << totalMasterDroppedSum << " dip_tolzero=" << in.tolZero
          << " app_scale_ok_engine_mo=" << ((rEngine.tally.app == 0L) ? 1 : 0)
          << " app_scale_ok_dip_master=" << ((mTrunc.solved && rTrunc.tally.app == 0L) ? 1 : 0)
          << " strict_ok_dip_master=" << ((mTrunc.solved && rTrunc.tally.strict == 0L) ? 1 : 0)
          << " app_scale_ok_fused_lp=" << ((all.app == 0L && bapp == 0L) ? 1 : 0) << "\n";
        std::cout << o.str();
    }
    std::cout.flush();
}
