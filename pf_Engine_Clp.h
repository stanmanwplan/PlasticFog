//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_Engine_Clp -- the Clp wrapper.
//
// It constructs an OsiClpSolverInterface on request and hands OWNERSHIP to the
// caller, then operates on whatever model it is passed. It keeps no model of
// its own, because both sites it serves mutate their instance
// between solves and depend on the basis surviving: the Benders master adds a
// cut row per round (installCut) and the resource child re-pins its linking
// columns by equal bounds per round (pf_FixVariablesByAllocation). Those
// lifetimes already exist and are correct; the wrapper's job is to leave them
// alone. See pf_SolverEngine.h.

#ifndef PF_ENGINE_CLP_H
#define PF_ENGINE_CLP_H

#include "pf_SolverEngine.h"

class pf_Engine_Clp : public pf_SolverEngineBackend
{
public:
    pf_Engine_Clp();
    virtual ~pf_Engine_Clp();

    virtual const char* name() const;
    virtual pf_EngineCaps caps() const;

    virtual OsiSolverInterface* createOsi(bool nameDiscipline);
    virtual pf_Status loadFromMps(OsiSolverInterface& model, const CoinMpsIO& mps);
    virtual pf_Status solveLp(OsiSolverInterface& model, bool warmStart, pf_EngineSolveResult& out);
};

#endif   // PF_ENGINE_CLP_H
