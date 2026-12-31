//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_PoolPersist.h -- KEEP A MID'S BANKED
// POINTS ACROSS A `pf.problem_update.v1`.
//
// A TEST HOOK (PF_TEST_POOL_PERSIST).
//
// WHAT IT CHANGES, AND IT IS ONE BRANCH. The mid's pool
// (`pf_ColumnPool::clearForSubmission`, pf_MidPool.h:224) is cleared
// when the CAMPAIGN TOKEN changes, and the comment at its one call site states
// the rule and its reason: "a new submission or an adopted module update is a
// different polyhedron, and a pooled point is a point of the one it came
// from. Cleared there and nowhere else, announced once per clear so the stream
// says it happened." With this gate set, the clear is SKIPPED and the pool
// carries into the campaign the update starts -- and the record says KEPT
// rather than going silent, so a reader cannot mistake one for the other.
//
// WHY THE RULE IT SUSPENDS IS RIGHT IN GENERAL AND SAFE FOR PART D's UPDATE.
// The rule is right: a pooled point is a point of a CHILD's polyhedron, and a
// point of one polyhedron is not a point of another. Part D's update changes
// the ROOT's demand row and nothing else -- `rdem` and `rbud` are read from
// `rmp.data` by exactly two models, the root's own `Pf_<id>.zpl` and the
// MONOLITH twin, and by no mid and no leaf (grep over the instance says so).
// So after the update:
//
//   * every CHILD's model is byte-identical, so every banked point is still a
//     point of the polyhedron it came from -- which is the premise the rule
//     protects, and here it holds;
//   * the BLOCK ORDER is unchanged, so a point banked under block k is still
//     block k's. A module id is `stableId(problem.problemId, kind, element)`
//     and an update does not change `/problem/id` -- it changes the revision,
//     which is NOT one of the hash's three inputs (pf_BlockOrderSeed.h). A pool
//     carried across a change that DID move the block order would
//     mis-associate every point, and this gate does not detect that;
//   * and nothing is admitted on trust anyway: a pooled point is offered as a
//     PROPOSAL and re-priced at its TRUE reduced cost against the round's own
//     dual vector, through `pf_VerifyColumn` at the block's true `alpha_b`,
//     with DIP's own acceptance the final arbiter. The pool is a source of
//     CANDIDATES, not of costs.
//
// So the saving it measures is leaf solves and round trips, and the
// correctness of the answer is still decided by the same inequality as
// without it. What the gate must NOT be read as is a general licence: on an update
// that touches a child's model or the topology it would be wrong, and the
// header says so rather than leaving it to be inferred.
//
// THE GATE RULE: PF_TEST_POOL_PERSIST=1, read ONCE per process into a
// function-local static. Unset, or anything else, and the clear happens
// exactly as it does today.

#ifndef PF_POOL_PERSIST_H
#define PF_POOL_PERSIST_H

#include <cstdlib>
#include <string>

/**
* THE GATE: true iff PF_TEST_POOL_PERSIST is exactly "1" in this process's
* environment. Read once per process.
*/
inline bool pf_PoolPersistEnabled()
{
    static const bool enabled = []() -> bool
    {
        const char* const raw = std::getenv("PF_TEST_POOL_PERSIST");
        return (raw != nullptr) && (std::string(raw) == "1");
    }();
    return enabled;
}

#endif // PF_POOL_PERSIST_H
