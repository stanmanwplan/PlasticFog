//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_WindowBound.cpp -- the one solver call (pf_WindowBound.h): a cold LP by CLP, in a fresh
// OsiClpSolverInterface (what DIP's own factory returns for its LPs). Entered only where the window's bound falls
// back on a relaxation (the window's bound with a gathered model set, or the document's copies at the catch).

#include "pf_WindowBound.h"

#include <coin/CoinPackedMatrix.hpp>
#include <coin/OsiClpSolverInterface.hpp>

bool pf_WindowBoundColdLp(const CoinPackedMatrix& matrix, const double* colLB, const double* colUB, const double* objective,
                      const double* rowLB, const double* rowUB, double& value, std::string& status, long& iterations,
                      double limitSeconds)
{
    value = 0.0;
    iterations = 0L;
    OsiClpSolverInterface si;
    si.messageHandler()->setLogLevel(0);
    si.setHintParam(OsiDoReducePrint, true, OsiHintTry);
    si.loadProblem(matrix, colLB, colUB, objective, rowLB, rowUB);
    const bool limited = (limitSeconds > 0.0);
    if (limited) si.getModelPtr()->setMaximumWallSeconds(limitSeconds);
    si.initialSolve();
    iterations = static_cast<long>(si.getIterationCount());
    if (si.isProvenOptimal())
    {
        value = si.getObjValue();
        status = "optimal";
        return true;
    }
    // the engine's own verdict says the limit ended the solve, never a clock read after it returns
    if (limited && si.getModelPtr()->status() == 3 && si.getModelPtr()->secondaryStatus() == 9)
    {
        status = "time_limit";
        return false;
    }
    status = si.isProvenPrimalInfeasible() ? "infeasible"
        : si.isProvenDualInfeasible() ? "unbounded"
        : si.isIterationLimitReached() ? "iteration_limit"
        : si.isAbandoned() ? "abandoned" : "not_optimal";
    return false;
}
