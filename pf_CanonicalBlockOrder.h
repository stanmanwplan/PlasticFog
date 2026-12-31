//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_CanonicalBlockOrder.h -- a CANONICAL BLOCK ORDER, so
// that two instances with different NAMES are the same problem.
//
// THE BLOCK ORDER IS A RULE (pf_Config.h, pf_HostingBlockOrderByServiceId()); this file holds its record. The
// problem it settles is an ORDERING:
//
//   1. `pf_ProblemGraph_Builder::claimId()` gives every module its id as
//      `pf_ProblemInput::stableId(problem.problemId, kind, element)` --
//      FNV-1a 64 over the three strings. Its FIRST input is the PROBLEM ID.
//   2. `pf_Graph::findSubprobs(ALL_SUBS, rmp)` enumerates a master's children
//      out of `Graph::out_neighbors()`, which is a
//      `std::set<unsigned long long>` of MODULE IDS -- so in ascending module
//      id, which is ascending HASH.
//   3. That vector is `pf_StagingPlan`'s `orderedChildren` ("Block k is the
//      k-th call"), which becomes the RMP module's
//      `m_AssociatedSubprobsBlocks`, which is the service-id-to-DIP-block map
//      every pricing round is indexed by.
//
// So renaming a problem PERMUTES every master's DIP block order, and the block
// order decides which child is block 0, which `alpha_b` index each child's
// convexity dual is read from, the order columns are proposed and admitted and
// the order a round's terms are summed. Measured: two f4 instances
// differing ONLY in their name take 15 rounds and 1231 mid rounds one way and
// miss at 500 s the other, deterministically, 4 of 4 each way --
// and the first divergence is the FIRST PUBLISH OF ROUND 1, going to a
// different child on six of seven masters, exactly as the hash predicts.
//
// THE RULE: no environment variable is read. A master's children are always
// ordered as below. `the canonical block order` is retired (pf_Config.h's table
// names it, read=0); the test hook PF_TEST_BLOCK_ORDER_SEED
// (pf_BlockOrderSeed.h) permutes the order for a test.
//
// WHAT IT DOES. It sorts a master's children by the CHILD'S OWN SERVICE ID,
// which is a number the DOCUMENT states, with the module id as the tie-break
// so the order is total. Nothing else changes: the same children, the same
// models, the same data, the same placements -- only which of them is block 0.
//
// WHY THE SERVICE ID AND NOT THE DOCUMENT'S DECLARATION ORDER. A service id is
// what the document sets, what every row name in the model text carries, what
// the reply table is keyed on and what the wire records name. Declaration
// order would be a property of a JSON object's key order, which the generator
// writes sorted anyway and which no reader of the running system can see.
//
// WHAT IT IS NOT. It is NOT a claim that the hash order is wrong. A
// decomposition's block order is a free choice and any total order is
// legitimate; the defect is not that the order is arbitrary but
// that it is a function of the problem's NAME, so two instances a reader
// believes differ in one parameter in fact differ in their whole block order.
// The rule makes the order a function of the TOPOLOGY instead, which is
// what lets a lever be compared across two instances at all.

#ifndef PF_CANONICAL_BLOCK_ORDER_H
#define PF_CANONICAL_BLOCK_ORDER_H

#include <cstdlib>
#include <iostream>
#include <string>

#include "pf_Config.h"   // the rule

/**
* THE BLOCK ORDER IS A RULE (pf_Config.h, pf_HostingBlockOrderByServiceId()): a master numbers its children's
* blocks by ascending service id, the module id breaking a tie. No environment variable is read.
*/
inline bool pf_CanonicalOrderEnabled() { return pf_HostingBlockOrderByServiceId(); }

/**
* THE ANNOUNCEMENT, in the process that READS the gate.
*
* The campaign's convention is that one grep for `PF_HOOK_SETTINGS` over a run's
* streams names every switch the run set. The masters compose their own line
* and the LEAF has its own (pf_LeafGates.h) --
* but this switch is read in NEITHER: the staging walk runs in the SUBMITTING
* APPLICATION (pf_Submit_Flow). Announcing it on the master's line would be a
* claim about a process that never reads it, so it is announced here, once,
* prefixed `side=app`. The order is the rule, so every submitting
* application prints the line once.
*/
inline void pf_AnnounceCanonicalOrderGate()
{
    static bool announced = false;
    if (announced) return;
    announced = true;
    if (!pf_CanonicalOrderEnabled()) return;
    std::cout << "PF_HOOK_SETTINGS side=app canonical_order=1\n";
    std::cout.flush();
}

#endif // PF_CANONICAL_BLOCK_ORDER_H
