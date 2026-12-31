//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_Engine_Cbc -- the Cbc wrapper, and the one that holds NOTHING.
//
// THE FRESH-INSTANCE RULE IS IN THE SIGNATURE. solveMip() takes the model to
// solve as a parameter and this class has no model member, so it is not
// possible to write a caller that reuses a stale tree. That is deliberate:
// OsiCbcSolverInterface caches a CbcModel built at its first solve, rows added
// afterwards never reach the cache, and with the two round-1 feasibility cuts
// installed it reported a manifestly feasible Benders master INFEASIBLE. The
// measurement is recorded in docs/design/benders_binding.md section 5; this
// header is where the resulting rule is enforced rather than remembered.
//
// createOsi() therefore returns NULL. A caller that wanted an owned Cbc
// interface would be asking for exactly the arrangement known to
// be wrong.

#ifndef PF_ENGINE_CBC_H
#define PF_ENGINE_CBC_H

#include "pf_SolverEngine.h"

class CbcModel;

/**
 * What a finished Cbc tree concluded, in pf_EngineStatus terms. The one
 * place the Cbc exit is read; solveMip() calls it on
 * the fresh tree it built, and pf_SolverEngine_Tests calls it on a tree it
 * stopped on a limit.
 */
void pf_CbcExitToOutcome(const CbcModel& tree, int columns, pf_EngineSolveResult& out);

/**
 * Is a tree that stopped on its allowable gap a proof of its incumbent? Cbc reports such a stop as a finished
 * search, and isProvenOptimal() does not tell it from one that closed. It is a proof only where the incumbent
 * stands above the best possible value by no more than arithmetic: 1e-9 of the objective's magnitude (Cbc's own
 * default allowable gap, the one this adapter's trees carry, is 1e-10).
 */
inline bool pf_CbcGapStopIsExact(double objective, double bestPossible)
{
    const double magnitude = (objective < 0.0) ? -objective : objective;
    return objective - bestPossible <= 1.0e-9 * ((magnitude > 1.0) ? magnitude : 1.0);
}

class pf_Engine_Cbc : public pf_SolverEngineBackend
{
public:
    pf_Engine_Cbc();
    virtual ~pf_Engine_Cbc();

    virtual const char* name() const;
    virtual pf_EngineCaps caps() const;

    virtual OsiSolverInterface* createOsi(bool nameDiscipline);
    virtual pf_Status solveMip(OsiSolverInterface& model, pf_EngineSolveResult& out);
};

#endif   // PF_ENGINE_CBC_H
