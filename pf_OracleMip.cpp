//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_OracleMip.cpp -- the fused MIP (pf_OracleMip.h). CBC through the
// Clp interface, the arrangement pf_Engine_Cbc.cpp states and uses (a fresh tree over a Clp-held
// model, no OsiCbcSolverInterface). Entered only where pf.oracle.integer puts the fused MIP (mip; mip_nodes at a node whose subtree holds an integer column).

#include "pf_Clock.h"
#include "pf_OracleMip.h"

#include <coin/CbcModel.hpp>
#include <coin/CoinPackedMatrix.hpp>
#include <coin/OsiClpSolverInterface.hpp>

#include <chrono>
#include <cmath>
#include <cstddef>

void pf_OracleMipSolve(const OsiSolverInterface& lp, const std::vector<char>& integer, double capSeconds,
                          double gap, const std::vector<double>* warm, pf_OracleMipResult& out,
                          double polishLimitSeconds)
{
    out = pf_OracleMipResult();
    const pf_RawClock::time_point t0 = pf_RawClock::now();
    const int nCols = lp.getNumCols();

    OsiClpSolverInterface model;
    model.messageHandler()->setLogLevel(0);
    model.loadProblem(*lp.getMatrixByCol(), lp.getColLower(), lp.getColUpper(), lp.getObjCoefficients(),
                      lp.getRowLower(), lp.getRowUpper());
    for (int j = 0; j < nCols && static_cast<std::size_t>(j) < integer.size(); j++)
    {
        if (integer[static_cast<std::size_t>(j)] != 0) model.setInteger(j);
    }
    CbcModel tree(model);
    tree.setLogLevel(0);
    tree.messageHandler()->setLogLevel(0);
    tree.setUseElapsedTime(true);
    tree.setMaximumSeconds(capSeconds);
    tree.setAllowableFractionGap(gap);
    // The proof's own arithmetic: a node within this increment of the incumbent is pruned. CBC's default (1e-5) on an
    // objective of 1e5 is 1e-10 relative, and at a reduced-cost objective near 0 it would be the only thing that decides;
    // the increment is taken down to the tolerance the contract scores at.
    tree.setCutoffIncrement(1.0e-7);
    tree.setAllowableGap(1.0e-9);
    if (warm != nullptr && static_cast<int>(warm->size()) == nCols)
    {
        double value = 0.0;
        const double* const c = lp.getObjCoefficients();
        for (int j = 0; j < nCols; j++) value += c[j] * (*warm)[static_cast<std::size_t>(j)];
        tree.setBestSolution(warm->data(), nCols, value, true);
    }
    tree.branchAndBound();
    out.ms = std::chrono::duration<double, std::milli>(pf_RawClock::now() - t0).count();
    out.nodes = static_cast<long>(tree.getNodeCount());
    out.iterations = static_cast<long>(tree.getIterationCount());
    out.secondaryStatus = tree.secondaryStatus();
    const bool haveIncumbent = (tree.bestSolution() != nullptr);
    if (haveIncumbent)
    {
        out.objective = tree.getObjValue();
        out.bound = tree.getBestPossibleObjValue();
        out.gapRel = (out.objective - out.bound) / std::fmax(1.0, std::fabs(out.objective));
    }
    if (haveIncumbent && tree.isProvenOptimal())
    {
        // CbcModel.cpp (the end of branchAndBound()): secondary status 2 = stopped on the gap, CBC's best possible kept;
        // 0 = the search completed, a proof whatever gap is allowed (the allowed gap is a stopping test, not a pruning rule).
        const bool stoppedOnGap = (tree.secondaryStatus() == 2);
        out.proven = !stoppedOnGap;
        out.status = out.proven ? "optimal" : "feasible_gap";
    }
    else if (haveIncumbent)
    {
        out.status = "capped_incumbent";
    }
    else if (tree.isProvenInfeasible())
    {
        out.status = "infeasible";
    }
    else
    {
        out.status = tree.isSecondsLimitReached() ? "capped_no_point" : "stopped_no_point";
    }
    if (!haveIncumbent) return;
    pf_OracleMipPolish(lp, integer, tree.bestSolution(), out, polishLimitSeconds);
}

//-----------------------------------------------------------------------
// THE POLISH. An engine's integers are integers to its tolerance, and a plan must be one
// exactly: each is rounded and pinned, and the remaining columns re-solved over the
// integers so pinned, at a primal tolerance below the check's.
//-----------------------------------------------------------------------
void pf_OracleMipPolish(const OsiSolverInterface& lp, const std::vector<char>& integer, const double* raw,
                        pf_OracleMipResult& out, double polishLimitSeconds)
{
    const pf_RawClock::time_point p0 = pf_RawClock::now();
    const int nCols = lp.getNumCols();
    std::vector<double> rounded(static_cast<std::size_t>(nCols), 0.0);
    OsiClpSolverInterface fixedLp;
    fixedLp.messageHandler()->setLogLevel(0);
    fixedLp.loadProblem(*lp.getMatrixByCol(), lp.getColLower(), lp.getColUpper(), lp.getObjCoefficients(),
                        lp.getRowLower(), lp.getRowUpper());
    for (int j = 0; j < nCols; j++)
    {
        rounded[static_cast<std::size_t>(j)] = raw[j];
        if (static_cast<std::size_t>(j) < integer.size() && integer[static_cast<std::size_t>(j)] != 0)
        {
            const double v = std::round(raw[j]);
            const double dev = std::fabs(raw[j] - v);
            if (dev > out.intDevMax) out.intDevMax = dev;
            rounded[static_cast<std::size_t>(j)] = v;
            fixedLp.setColBounds(j, v, v);
        }
    }
    fixedLp.setDblParam(OsiPrimalTolerance, 1.0e-9);
    // the polish is an engine solve like any other of the oracle's: it runs under the engine's limit
    const bool polishLimited = (polishLimitSeconds > 0.0);
    if (polishLimited) fixedLp.getModelPtr()->setMaximumWallSeconds(polishLimitSeconds);
    fixedLp.initialSolve();
    out.polishOk = fixedLp.isProvenOptimal();
    out.polishLimitSeconds = polishLimited ? polishLimitSeconds : 0.0;
    out.polishTimedOut = polishLimited && fixedLp.getModelPtr()->status() == 3 && fixedLp.getModelPtr()->secondaryStatus() == 9;   // the engine's verdict
    if (out.polishOk)
    {
        out.x.assign(fixedLp.getColSolution(), fixedLp.getColSolution() + nCols);
        for (int j = 0; j < nCols; j++)
        {
            if (static_cast<std::size_t>(j) < integer.size() && integer[static_cast<std::size_t>(j)] != 0)
            {
                out.x[static_cast<std::size_t>(j)] = rounded[static_cast<std::size_t>(j)];
            }
        }
        out.polished = fixedLp.getObjValue();
        out.havePoint = true;
    }
    out.polishMs = std::chrono::duration<double, std::milli>(pf_RawClock::now() - p0).count();
}
