//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_Engine_Highs -- the HiGHS backend for the engine seam.
//
// THE ONE STRUCTURAL DIFFERENCE FROM THE OTHER THREE WRAPPERS.
//
// clp, cbc and symphony all wrap an engine that speaks Osi natively: the
// caller's OsiSolverInterface IS the model those engines solve, so after a
// solve the caller reads its answers straight off it. HiGHS speaks its own
// interface. This wrapper therefore:
//
//   1. READS the caller's Osi model -- dimensions, bounds, objective, sense
//      and the row-wise matrix -- and builds an equivalent HighsLp;
//   2. solves the HiGHS copy;
//   3. reports everything back through pf_EngineSolveResult, INCLUDING the
//      duals, the Farkas ray and the reduced costs, which is the transport
//      that struct carries for exactly this reason.
//
// THE CALLER'S MODEL IS NEVER MUTATED. Not its bounds, not its basis, not its
// solution. That is deliberate and it is what keeps this wrapper safe to add
// while the seam's Osi sites are untouched: a caller that solves with clp and a
// caller that solves with highs both hand over the same model and get their
// answer back the same way, and the second one simply leaves no trace on it.
// It also means this engine cannot warm start -- see caps() below, which says
// so rather than letting a caller find out.
//
// FRESH INSTANCE PER SOLVE, like cbc and for the same reason. There is no
// Highs member on this class; each solve constructs one on the stack and
// destroys it. There is nowhere to cache a stale basis or a stale tree.
//
// THE ORIENTATION IS NOT ASSUMED, IT IS MEASURED. HiGHS v1.15.1 returns row
// duals and dual rays already in this build's convention for >= rows in a
// minimization -- measured on the 2x2 of docs/design/benders_cut_algebra.md by
// tests/unit/pf_EngineHighs_MathGate_Tests.cpp, which ran and passed BEFORE
// this file. The normalization applied below is therefore an
// identity on >= rows; it exists for the 'L' rows that a future model will
// carry, and it is the SAME rule pf_BendersCuts applies to Osi output so the
// two engines cannot drift apart in sign.

#ifndef PF_ENGINE_HIGHS_H
#define PF_ENGINE_HIGHS_H

#include "pf_SolverEngine.h"

/**
 * The HiGHS backend. Registered as "highs"; REFUSED at submit, which is a
 * separate decision and deliberately stays separate -- see
 * pf_SolverEngineRegistry::isExecutable().
 */
class pf_Engine_Highs : public pf_SolverEngineBackend
{
public:
    pf_Engine_Highs();
    virtual ~pf_Engine_Highs();

    virtual const char* name() const;
    virtual pf_EngineCaps caps() const;

    /**
     * NULL, by design and for a different reason than cbc's.
     *
     * There is no OsiHighsSolverInterface in this build, so there is no Osi
     * object of "this engine's kind" to hand back. The model container stays
     * whatever the site already builds -- clp, per the standing rule that the
     * Benders master is held in Clp -- and this engine reads it. Returning
     * something of another engine's kind would be a lie about ownership.
     */
    virtual OsiSolverInterface* createOsi(bool nameDiscipline);

    /**
     * Solve the caller's model as an LP through HiGHS.
     *
     * Fills status, objective and primal like every other wrapper, and ALSO
     * fills the result's transport fields: duals and reduced costs on a solved LP, and
     * the Farkas ray when the LP is proven infeasible. All of them are
     * oriented into this build's >= convention before they are handed over.
     *
     * `warmStart` is ACCEPTED AND IGNORED, and that is reported honestly rather
     * than silently: a fresh Highs is constructed per solve, so there is no
     * previous basis to resume, and caps().warmStartPrimal /
     * caps().warmStartDual are both false so a caller can see it in advance.
     */
    virtual pf_Status solveLp(OsiSolverInterface& model, bool warmStart, pf_EngineSolveResult& out);

    /**
     * Solve the caller's model as a MIP through HiGHS.
     *
     * Integrality comes from the caller's model (isInteger() per column). No
     * duals or ray are filled: HiGHS reports dual_valid=false on a MIP, and
     * branch-and-bound multipliers certify nothing -- the same rule
     * docs/design/benders_binding.md s7.2 states for Cbc in prose, here backed
     * by the solver's own admission, as the math gate measures.
     */
    virtual pf_Status solveMip(OsiSolverInterface& model, pf_EngineSolveResult& out);

    /**
     * FALSE, and it is the whole reason the transport exists. This wrapper
     * reads the caller's model, solves a HighsLp copy, and leaves the caller's
     * model exactly as it found it -- so there is nothing on that model to read
     * after a solve, and a consumer that tried would get the previous solve's
     * values or nothing. See pf_SolverEngine.h for the branch this gates.
     */
    virtual bool solvesCallerModel() const;

private:
    pf_Engine_Highs(const pf_Engine_Highs&);
    pf_Engine_Highs& operator=(const pf_Engine_Highs&);
};

/**
 * THE PERSISTENT MODEL'S GATE, DECLARED SO THE LEAF CAN ANNOUNCE IT.
 *
 * True iff PF_TEST_HIGHS_PERSIST is exactly "1" in this process's environment,
 * read once per process into a function-local static. The adapter in
 * pf_Engine_Highs.cpp is its only behavioural consumer; this declaration
 * exists for pf_LeafGates.h: without it this
 * switch would appear on no PF_HOOK_SETTINGS line anywhere, because the master
 * composes that line and the leaf's engine exported nothing to compose it
 * from. Nothing about the switch's meaning or default changes.
 */
bool pf_HighsPersistEnabled();

#endif   // PF_ENGINE_HIGHS_H
