//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_BlockOrderSeed.h -- a FAMILY of block orders that
// are all independent of the problem's NAME, so that "does this instance
// stall?" can be asked as a RATE over orders instead of as an anecdote about
// the one order a hash happened to draw.
//
// A TEST HOOK, inert unless set. It sits beside pf_CanonicalBlockOrder.h at the
// same site (pf_StagingPlan_Graph.cpp) because it is the same decision: WHICH
// CHILD IS BLOCK 0.
//
// WHY IT EXISTS. Without a rule, every master's DIP block order is a
// permutation induced by FNV-1a of `/problem/id` (claimId() -> stableId() ->
// a std::set of module ids -> pf_StagingPlan's "block k is the k-th call"), so
// renaming an f4 problem is worth the difference between 15 rounds at the
// oracle and a 500-second miss. `the canonical block order` removes the
// dependence by ordering a master's children by the CHILD's own service id --
// a number the TOPOLOGY states. But the
// canonical order is "a REPRODUCIBLE order, not a better one": on one
// instance it takes 21 rounds where the lucky hash order takes 15.
//
// ONE ORDER CANNOT ANSWER THE QUESTION. "Will deep nesting work in
// practice?" is a question about a DISTRIBUTION -- over instances AND over
// block orders -- and with only the hash order and the canonical order
// available there are exactly two samples per instance, one of which is a
// function of the instance's name and therefore not comparable with any other
// instance's. This gate manufactures as many name-independent orders per
// instance as a row wants:
//
//     PF_TEST_BLOCK_ORDER_SEED=<s>
//
//       s = 0   the rule's order (ascending service id; pf_Config.h)
//       s > 0   the rule's order, then a deterministic Fisher-Yates
//               shuffle of each master's children, seeded by (s, that
//               master's own service id)
//
// The seed is read ONCE per process into a function-local static. Unset, or 0,
// a master's children keep the rule's order.
//
// WHY (s, THE MASTER'S SERVICE ID) AND NOT (s) ALONE. A single stream drawn
// for the whole document would make a master's order depend on how many
// masters were walked before it, which is `findRmps` order, which is a
// std::set of module ids -- the very hash this gate exists to escape. Seeding
// per master from a number the DOCUMENT states keeps every master's
// permutation a function of (s, topology) and of nothing else, so two
// instances of the same shape under the same s get the SAME permutation
// pattern whatever they are called.
//
// THE PRNG IS NAMED AND SET: SplitMix64 (Vigna's reference form, the three
// constants below), with one warm-up draw so a small s does not leave a
// near-identical state. It is fifteen lines and it is written out here rather
// than taken from <random> precisely so that an offline reader can
// re-implement it and PREDICT a run's block order -- which is how the block-order measurement's
// `apredict.py` scored the hash order 168 of 168, and the same instrument is
// what makes this gate checkable rather than merely deterministic.
//
// CORRECTNESS MUST NOT DEPEND ON IT. A decomposition's block order is a free
// choice: any total order on a master's children is a legitimate
// decomposition, and every objective must still match its oracle under every
// seed. That is a CLAIM THIS GATE IS USED TO TEST, not an assumption it is
// allowed to make -- if an objective moves with s, the defect is in the
// solver and the gate has found it.

#ifndef PF_BLOCK_ORDER_SEED_H
#define PF_BLOCK_ORDER_SEED_H

#include <sstream>
#include <cstdlib>
#include <iostream>
#include <string>

/**
* THE TEST HOOK PF_TEST_BLOCK_ORDER_SEED=<s>: is it declared? Unset, or 0, is the rule's order (ascending service
* id); s > 0 shuffles each master's children from that order, which is how a test shows that the answer does not
* depend on the block order. Read once per process.
*/
inline bool pf_BlockOrderSeedDeclared()
{
    static const bool declared = []() -> bool
    {
        const char* const raw = std::getenv("PF_TEST_BLOCK_ORDER_SEED");
        if (raw == nullptr) return false;
        const std::string text(raw);
        if (text.empty()) return false;
        for (std::size_t i = 0; i < text.size(); ++i)
        {
            if (text[i] < '0' || text[i] > '9') return false;
        }
        return true;
    }();
    return declared;
}

/**
* THE GATE, PART TWO: the seed itself. 0 when undeclared or when declared as
* 0 -- in both of which cases nothing is shuffled. Read once per process.
*/
inline unsigned long long pf_BlockOrderSeedValue()
{
    static const unsigned long long seed = []() -> unsigned long long
    {
        if (!pf_BlockOrderSeedDeclared()) return 0ULL;
        const char* const raw = std::getenv("PF_TEST_BLOCK_ORDER_SEED");
        return strtoull(raw, nullptr, 10);
    }();
    return seed;
}

/**
* SplitMix64, Vigna's reference form. Advances `x` and returns one draw.
*/
inline unsigned long long pf_SplitMix64(unsigned long long& x)
{
    unsigned long long z = (x += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

/**
* THE STARTING STATE for ONE master's shuffle: a function of the seed and of
* that master's own service id, and of nothing else. One warm-up draw.
*/
inline unsigned long long pf_BlockOrderState(unsigned long long seed,
                                                unsigned long long masterServiceId)
{
    unsigned long long x = 0x9E3779B97F4A7C15ULL * seed + masterServiceId;
    (void) pf_SplitMix64(x);
    return x;
}

/**
* A DRAW IN [0, bound), by rejection so the result is UNBIASED -- a modulo of
* a 64-bit draw is not, and a biased shuffle would make a "random order" a
* slightly preferred order, which is exactly the kind of thing this campaign
* has had to go back and re-measure before.
*/
inline unsigned long long pf_BlockOrderBelow(unsigned long long& state,
                                                unsigned long long bound)
{
    if (bound <= 1ULL) return 0ULL;
    const unsigned long long limit = (~0ULL) - ((~0ULL) % bound) - 1ULL;
    unsigned long long draw = pf_SplitMix64(state);
    while (draw > limit) draw = pf_SplitMix64(state);
    return draw % bound;
}

/**
* THE ANNOUNCEMENT, in the process that READS the gate -- the SUBMITTING
* APPLICATION, for the same reason pf_CanonicalBlockOrder.h announces there: the
* runtime staging walk is the OverallProblem service's and is neither a
* master's nor a leaf's. A run with the gate off prints nothing at all.
*/
inline void pf_AnnounceBlockOrderSeedGate()
{
    static bool announced = false;
    if (announced) return;
    announced = true;
    if (!pf_BlockOrderSeedDeclared()) return;
    {
        std::ostringstream pf_record;
        pf_record.copyfmt(std::cout);
        pf_record << "PF_HOOK_SETTINGS side=app block_order_seed=" << pf_BlockOrderSeedValue()
                  << "\n";
        std::cout << pf_record.str();
    }
    std::cout.flush();
}

#endif // PF_BLOCK_ORDER_SEED_H
