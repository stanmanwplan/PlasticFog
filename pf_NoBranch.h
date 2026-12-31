//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_NoBranch.h -- NO BRANCHING ANYWHERE, so
// an INTEGER-leaf measurement is a measurement of something this release can
// compute soundly.
//
// A TEST HOOK (PF_TEST_NO_BRANCH).
//
// WHY IT EXISTS. Part C gives f4's PLAN leaves a BINARY plan choice, which
// makes each leaf block a MIP. The obvious thing to then measure is the
// branch-and-price INTEGER optimum -- and this release cannot soundly compute
// it. `pf_RmpService_Solver_Manager.cpp`'s fractional-root guard is
// DETECTION-ONLY, and `pf_MidPricing.cpp` states the reason in its own words:
// "a mid's answer is a COLUMN its parent will keep, so a column priced under a
// branching decision the mid's own children never saw would enter the parent's
// master as if it were a point of the child's true feasible set -- exactly the
// provenance violation the column-provenance rule closes". The guard is
// detection-only because refusing would refuse `pf001`/`pf002`/`pf002g`, whose
// roots branch on every run. **So an integral run that BRANCHES is not
// evidence of a correct answer, and a lever comparison over such runs is a
// comparison of two wrong answers.**
//
// WHAT IT DOES. `PF_TEST_NO_BRANCH=1` files ALPS `nodeLimit = 0` for EVERY
// master of the process -- the root included, which a declared
// `--inner-iteration-bound` does not reach (`pf_ProblemGraph_Builder`'s
// `stampMasterLimits` stamps only a node whose role is Mid, and pf_DipCaps.h
// says in as many words that "the root's cap never sets it"). With nodeLimit 0
// `AlpsDecompTreeNode::process()` leaves node 0 pregnant and Alps exits
// `AlpsExitStatusNodeLimit`, so the search stops at the ROOT NODE's
// Dantzig-Wolfe relaxation and no branching decision is ever taken anywhere in
// the tree.
//
// WHAT THE RUN THEN REPORTS, said plainly: the root node's DW bound over the
// blocks' convex hulls -- a RELAXATION of the integer problem, not its
// optimum. It is an upper bound on nothing and a LOWER bound on the integer
// optimum (for a minimization), and it is above the monolith's LP relaxation.
// Part C therefore scores the integral rows on ROUNDS and `rounds_span_s` to
// reach that bound, checks that every ARM reaches the SAME bound, and checks
// the bound lies between the monolith's LP-relaxation optimum and its MIP
// optimum -- a sandwich, not an oracle. The report labels the cell
// "relaxation, not oracle-verified" and `perf_run.sh`'s verdict on those rows
// is reported as the miss it honestly is.
//
// AND THE SEMANTICS A NON-BRANCHING MID RETURNS. A mid that cannot branch
// answers with relaxation points: with x = 2b and b binary, under a mid row
// x <= 1 the relaxation admits x = 1 (b = 0.5), which is a point of the
// relaxed child and not of the integer one. That is exactly why the number
// this configuration produces is called a bound and not an answer.
//
// THE GATE RULE: PF_TEST_NO_BRANCH=1, read ONCE per process into a
// function-local static. Unset, and nothing below is reached: pf_FileDipCaps
// files what it always filed.

#ifndef PF_NO_BRANCH_H
#define PF_NO_BRANCH_H

#include <cstdlib>
#include <string>

/**
* THE GATE: true iff PF_TEST_NO_BRANCH is exactly "1" in this process's
* environment. Read once per process.
*/
inline bool pf_NoBranchEnabled()
{
    static const bool enabled = []() -> bool
    {
        const char* const raw = std::getenv("PF_TEST_NO_BRANCH");
        return (raw != nullptr) && (std::string(raw) == "1");
    }();
    return enabled;
}

#endif // PF_NO_BRANCH_H
