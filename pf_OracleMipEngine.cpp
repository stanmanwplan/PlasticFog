//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_OracleMipEngine.cpp -- pf_OracleMipEngine.h: the root's fused MIP on the GPU, the check and the polish of the
// engine's point, the way back to CBC, and the test hook that alters the point before the check.

#include "pf_OracleMipEngine.h"

#include "pf_Clock.h"
#include "pf_TestFault.h"

#include <coin/CoinPackedMatrix.hpp>
#include <coin/OsiSolverInterface.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <sstream>

namespace
{
double msSince(const pf_RawClock::time_point& t0)
{
    return std::chrono::duration<double, std::milli>(pf_RawClock::now() - t0).count();
}

/** PF_TEST_FAULT_MIP_POINT=fractional: the first integer column that can move by a half within its bounds is moved. */
std::string moveHalf(const OsiSolverInterface& lp, const std::vector<char>& integer, std::vector<double>& x)
{
    const double* const lower = lp.getColLower();
    const double* const upper = lp.getColUpper();
    for (std::size_t j = 0U; j < x.size() && j < integer.size(); ++j)
    {
        if (integer[j] == 0) continue;
        double to = x[j] + 0.5;
        if (to > upper[j]) to = x[j] - 0.5;
        if (to < lower[j] || to > upper[j]) continue;
        std::ostringstream moved;
        moved.precision(17);
        moved << "col=" << j << " from=" << x[j] << " to=" << to;
        x[j] = to;
        return moved.str();
    }
    return "col=none";
}

/** PF_TEST_FAULT_MIP_POINT=row: the first column whose move by one within its bounds puts a row beyond its tolerance. */
std::string moveOne(const OsiSolverInterface& lp, std::vector<double>& x, double rowTol)
{
    const double infinity = lp.getInfinity();
    const double* const lower = lp.getColLower();
    const double* const upper = lp.getColUpper();
    const double* const rowLower = lp.getRowLower();
    const double* const rowUpper = lp.getRowUpper();
    const CoinPackedMatrix* const byRow = lp.getMatrixByRow();
    for (int i = 0; i < lp.getNumRows(); ++i)
    {
        const CoinShallowPackedVector row = byRow->getVector(i);
        double activity = 0.0;
        for (int k = 0; k < row.getNumElements(); ++k)
            activity += row.getElements()[k] * x[static_cast<std::size_t>(row.getIndices()[k])];
        const double tolLower = rowTol * std::max(1.0, std::fabs(rowLower[i]));
        const double tolUpper = rowTol * std::max(1.0, std::fabs(rowUpper[i]));
        for (int k = 0; k < row.getNumElements(); ++k)
        {
            const std::size_t j = static_cast<std::size_t>(row.getIndices()[k]);
            for (const double step : {1.0, -1.0})
            {
                const double to = x[j] + step;
                if (to < lower[j] || to > upper[j]) continue;
                const double moved = activity + row.getElements()[k] * step;
                const bool beyond = (rowLower[i] > -infinity && moved < rowLower[i] - tolLower)
                                    || (rowUpper[i] < infinity && moved > rowUpper[i] + tolUpper);
                if (!beyond) continue;
                std::ostringstream said;
                said.precision(17);
                said << "row=" << i << " col=" << j << " from=" << x[j] << " to=" << to << " activity_from=" << activity
                     << " activity_to=" << moved;
                x[j] = to;
                return said.str();
            }
        }
    }
    return "row=none";
}
}   // namespace

void pf_OracleRootMipSolve(const OsiSolverInterface& lp, const std::vector<char>& integer, const pf_OracleMipEngineAsk& ask,
                           pf_OracleMipResult& out, pf_OracleMipEngineRecord& record)
{
    record = pf_OracleMipEngineRecord();
    out = pf_OracleMipResult();
    const pf_RawClock::time_point t0 = pf_RawClock::now();
    const bool solved = pf_EngineSolveFusedMip(lp, integer, ask.capSeconds, ask.gap, ask.heuristicsOnly, ask.logFile, record.gpu);
    if (!solved) record.why = "engine_failed";
    else if (!record.gpu.havePoint) record.why = "no_point";
    else
    {
        // the engine's point as read back; the test hook alters this copy, never the record's
        std::vector<double> point = record.gpu.x;
        const char* kind = nullptr;
        if (pf_TestFaultMipPointIs("fractional", ask.service)) kind = "fractional";
        else if (pf_TestFaultMipPointIs("row", ask.service)) kind = "row";
        if (kind != nullptr)
        {
            record.fault = (std::string(kind) == "fractional") ? moveHalf(lp, integer, point) : moveOne(lp, point, ask.rowTol);
            std::ostringstream said;
            said << "PF_TEST_FAULT event=mip_point_" << kind << " service=" << ask.service << " " << record.fault << "\n";
            std::cout << said.str();
        }
        record.judged = pf_JudgeMipPoint(lp, integer, point, ask.rowTol, ask.intTol);
        if (!record.judged.admitted) record.why = "point_refused";
        else
        {
            pf_OracleMipPolish(lp, integer, point.data(), out, ask.polishLimitSeconds);
            if (!out.havePoint) record.why = "polish_failed";
            else
            {
                record.admitted = true;
                record.why = "admitted";
                // not proven and with no bound: the engine's termination and its bound are not read
                out.status = "engine_point";
                out.engine = record.gpu.engine;
                out.proven = false;
                out.objective = record.judged.value;
                out.ms = record.gpu.solveMs;
            }
        }
    }
    record.engineMs = msSince(t0);
    if (record.admitted) return;
    const pf_RawClock::time_point b0 = pf_RawClock::now();
    pf_OracleMipSolve(lp, integer, ask.capSeconds, ask.gap, nullptr, out, ask.polishLimitSeconds);
    record.fellBack = true;
    record.fallbackMs = msSince(b0);
}
