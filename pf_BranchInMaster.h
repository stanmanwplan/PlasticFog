//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_BranchInMaster.h -- ENFORCE A BRANCHING
// DECISION IN THE MASTER, so a remote child is priced WITH the branch.
//
// A RULE, ALWAYS IN FORCE, AND TWO TEST HOOKS (PF_TEST_BRANCH_TRACE, PF_TEST_INIT_VARS_LIMIT).
//
// WHY IT EXISTS. DIP enforces a branching decision in the SUBPROBLEM by
// default (`BranchEnforceInSubProb = 1`, DecompParam.h setDefaults()) by
// bounding its LOCAL copy of the block -- `DecompAlgo::solveRelaxed` calls
// `subModel.setActiveColBounds(m_colLBNode, m_colUBNode)` only
// `if (m_param.BranchEnforceInSubProb)` (DecompAlgo.cpp:6470). Under the
// column-provenance rule the remote children are the only proposers of
// columns and NONE of them reads that local copy, so the moment a master's
// DW relaxation is fractional and DIP branches, every column priced below
// that node ignores the branch: the search can cut off the true optimum and
// still report `optimal`. `pf_DecompApp.h`'s FRACTIONAL-ROOT GUARD records
// that this happens; it does not prevent it.
//
// WHAT THE RULE DOES (its record: `PF_BRANCH_IN_MASTER`). It files, on the process's one
// UtilParameters at the site App_Rmp_Service.cpp files the two
// lines the guard needs:
//
//     BranchEnforceInMaster  = 1
//     BranchEnforceInSubProb = 0
//
// BOTH, because `DecompAlgo`'s constructor THROWS unless exactly one of them
// is true (DecompAlgo.h:1046-1055). The UtilParameters is the one every app
// and algorithm of the process is built from -- the root's `dipSolver()` and
// every mid's inner campaign alike -- so one filing covers every master.
//
// WHAT CHANGES INSIDE DIP, read from its source and not assumed:
// `createMasterProblem` then sets `m_nRowsBranch = 2 * nIntVars` and calls
// `coreMatrixAppendColBounds()`, which appends one row per integer core
// column for `x <= u` and one for `x >= l` to `modelCore->M` -- DIP's own
// comment on that line is "append as actual rows to A'' (duals used in
// pricing)" (DecompAlgo.cpp:1455). Since `generateVarsCalcRedCost` forms
// `redCostX = origObjective - M^T u` from that same matrix
// (DecompAlgo.cpp:4532-4546) and `generateVars` hands THAT array to
// `solveRelaxedAll` (DecompAlgo.cpp:4795), a branching decision reaches every
// remote child as a term in its own pricing objective, with no message-format
// change and no change to any child's feasible set.
//
// THE ROOT IS UNAFFECTED BY CONSTRUCTION. At the root node
// `AlpsDecompTreeNode::process` relaxes every branch row to (-inf, +inf)
// (AlpsDecompTreeNode.cpp:233), and an instance whose core model has NO
// integer column gets no branch rows at all. That is why part A's identity
// proof is possible: with nothing branching, the trajectory must not move.
//
// WHAT `PF_TEST_BRANCH_TRACE=1` DOES. It writes the VERIFICATION RECORD part A
// asks for: at every master, at each node other than the root, on the FIRST
// pricing round of that node, one `PF_BRANCH_TRACE_NODE` line carrying
// the node id and depth, every branching row in force, and the difference
// between the objective the round's requests carry and the same master's
// reduced costs recomputed WITHOUT the branching rows' duals. If master
// enforcement works, that difference is exactly `-(u_ub(j) + u_lb(j))` on the
// branched integer columns and zero everywhere else -- which the record states
// as a residual so a reader does not have to take the identity on trust. It
// also writes one `PF_BRANCH_TRACE_TERMINAL` line per campaign carrying
// the terminal accessors the branch record classifies, including the one the
// bound trace does not read (`getMasterOSI()->getObjValue()`).
//
// THE GATE RULE: each variable is read ONCE per process into a function-local
// static. Unset, nothing below is reached and every earlier switch keeps its
// meaning.

#ifndef PF_BRANCH_IN_MASTER_H
#define PF_BRANCH_IN_MASTER_H

#include "pf_Oracle.h"   // the keys and the rules this header's readers stand on
#include <cstdlib>
#include <string>

/** DIP'S BRANCHING IS ENFORCED IN THE MASTER: a rule (pf_Oracle.h), always in force. */
inline bool pf_BranchInMasterEnabled() { return pf_OracleBranchInMaster(); }

/**
* THE INSTRUMENT'S GATE: true iff PF_TEST_BRANCH_TRACE is exactly "1". It is
* independent of the switch above on purpose -- the trace run with the switch
* OFF is the control that says what today's build does at a branched node.
*/
inline bool pf_BranchTraceEnabled()
{
    static const bool enabled = []() -> bool
    {
        const char* const raw = std::getenv("PF_TEST_BRANCH_TRACE");
        return (raw != nullptr) && (std::string(raw) == "1");
    }();
    return enabled;
}

/**
* THE GUARD COMMENT'S 4.0-AGAINST-5.0.
*
* `pf_RmpService_Solver_Manager.cpp` files `InitVarsLimit = 0` -- the
* COLUMN-PROVENANCE RULE -- and its comment there says in as many words what
* the other value does: with DIP's own `generateInitVars()` running, its
* BUILT-IN IP over the parent's LOCAL STUB of a mid manufactures a column the
* mid's own subtree forbids ("on d3-dwdw-symphony the stub is the single row
* `P0[1048,x1]+P0[1048,x2]+P0[1048,x3] == 1`, the init IP buys the cheapest
* point x1, and x1 is exactly what the mid's own cap forbids; the root keeps
* that column, no reply undercuts it, and DIP reports `Optimal 4` against a
* truth of 6"). The fractional-root guard's own comment records
* `d6-dwdw-symphony` once reporting 4.0 against its oracle 5.0 "with or
* without DIP's own init columns", so the configuration has to be RUN to be
* told apart from a branching result.
*
* `PF_TEST_INIT_VARS_LIMIT=<n>` with n >= 0 files `InitVarsLimit = n` into the
* `PRICE_AND_CUT` SECTION, which `DecompParam::getSettings()` reads AFTER the
* DECOMP section the committed line files into (DecompParam.h:458-470) -- so
* the committed `0` is overridden without editing the committed line and
* without touching any vendor source. Unset, nothing is filed and the
* column-provenance rule stands exactly as committed.
*
* -1 means "not declared".
*/
inline long pf_InitVarsLimit()
{
    static const long value = []() -> long
    {
        const char* const raw = std::getenv("PF_TEST_INIT_VARS_LIMIT");
        if (raw == nullptr || raw[0] == '\0') return -1L;
        char* end = nullptr;
        const long parsed = std::strtol(raw, &end, 10);
        if (end == raw || *end != '\0' || parsed < 0L || parsed > 1000000L) return -1L;
        return parsed;
    }();
    return value;
}

#endif // PF_BRANCH_IN_MASTER_H
