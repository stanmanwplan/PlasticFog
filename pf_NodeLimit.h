//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_NodeLimit.h -- A TEST HOOK: file a DIFFERENT ALPS
// `nodeLimit` for a capped campaign, so that the tree's own recorded
// measurement can be reproduced on the current build.
//
// WHY A SWITCH IS NEEDED TO ASK THE NODE LIMIT'S QUESTION AT ALL, which is an
// amendment and is a point about the configuration rather than about the code.
// `pf_RmpService_Solver_Manager.cpp`'s comment records TWO measurements on
// `d2-state-iterlimit`:
//
//     nodeLimit=1  the capped root has no branch candidate, Alps re-processes
//                  it with fresh counters four times, and the search ends
//                  `Optimal` on a spurious infeasible fathom (LB 0, UB 4);
//     nodeLimit=0  AlpsDecompTreeNode::process() leaves the root pregnant,
//                  Alps reports `Reached node limit` and exits NodeLimit.
//
// `pf_FileDipCaps()` files **0** whenever a cap is given. So the configuration
// the comment's first line describes IS NOT ONE THE CURRENT BUILD PRODUCES,
// and a clean run of `d2-state-iterlimit` today does not refute that line --
// it runs the second line's configuration and reports what the second line
// says it reports. Asking "reproduce or refute" without this switch would be
// asking the wrong question of the right instance.
//
//     PF_TEST_NODE_LIMIT=<n>
//
// Read ONCE per process. Set, a CAPPED campaign files ALPS `nodeLimit = n`
// instead of 0; an UNCAPPED campaign is untouched (it files DIP's own
// ALPS_INT_MAX exactly as before, because that is the key's default and
// filing anything else there would be a different test). Unset -- every
// inherited run -- `pf_FileDipCaps()` is byte-for-byte the plain function.
//
// IT IS AN OBSERVATION SWITCH AND NOT A REMEDY. nodeLimit 0 is the RIGHT value
// for a capped campaign and the comment says why: with the cap alone, Alps
// re-processes the capped node 0 with a fresh counter and prices a round the
// policy forbids. This switch exists to let the behaviour the comment ascribes
// to nodeLimit 1 be SEEN on this build, beside the behaviour nodeLimit 0
// produces, so that B2's verdict is a comparison of two measured
// configurations instead of a reading of one.

#ifndef PF_NODE_LIMIT_H
#define PF_NODE_LIMIT_H

#include <cstdlib>
#include <string>

/** True iff PF_TEST_NODE_LIMIT is a non-negative decimal integer. */
inline bool pf_NodeLimitDeclared()
{
    static const bool declared = []() -> bool
    {
        const char* const raw = std::getenv("PF_TEST_NODE_LIMIT");
        if (raw == nullptr || *raw == '\0') return false;
        for (const char* p = raw; *p != '\0'; ++p)
        {
            if (*p < '0' || *p > '9') return false;
        }
        return true;
    }();
    return declared;
}

/** The value to file for a CAPPED campaign, when declared. */
inline int pf_NodeLimitValue()
{
    static const int value = []() -> int
    {
        if (!pf_NodeLimitDeclared()) return 0;
        return static_cast<int>(strtol(std::getenv("PF_TEST_NODE_LIMIT"), nullptr, 10));
    }();
    return value;
}

#endif // PF_NODE_LIMIT_H
