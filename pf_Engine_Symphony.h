//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_Engine_Symphony -- the SYMPHONY wrapper.
//
// The price child's OsiSymSolverInterface is a VALUE member of
// pf_SubprobService_Solver_Manager, loaded once from an argv and re-stamped
// with new objective coefficients every round. This wrapper therefore takes
// that interface as a parameter rather than owning one, which leaves the
// member's lifetime with the price manager.
//
// NO WARM START, AND THAT IS SYMPHONY'S PROPERTY RATHER THAN AN OMISSION. The
// price path re-solves from scratch each round; caps() reports it truthfully
// so a reader comparing engines sees the real difference from clp rather than
// a blank.

#ifndef PF_ENGINE_SYMPHONY_H
#define PF_ENGINE_SYMPHONY_H

#include "pf_SolverEngine.h"

class pf_Engine_Symphony : public pf_SolverEngineBackend
{
public:
    pf_Engine_Symphony();
    virtual ~pf_Engine_Symphony();

    virtual const char* name() const;
    virtual pf_EngineCaps caps() const;

    virtual pf_Status loadFromArgv(OsiSolverInterface& model, int argc, char** argv);

    // caps().lp is TRUE, and this verb is what makes it true: SYMPHONY does
    // solve a continuous instance -- it is what its own branch-and-bound
    // search does at the root -- so an LP the price dispatch's LP arm sends
    // here is solved, never answered by pf_SolverEngineBackend's refusing
    // default (`engine=symphony; role=price_subproblem_lp;
    // status=not_solved`). See the block above the
    // definition for why this verb solves the caller's own container.
    virtual pf_Status solveLp(OsiSolverInterface& model, bool warmStart, pf_EngineSolveResult& out);

    virtual pf_Status solveMip(OsiSolverInterface& model, pf_EngineSolveResult& out);
};

#endif   // PF_ENGINE_SYMPHONY_H
