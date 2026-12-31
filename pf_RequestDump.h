//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_RequestDump.h -- THE REQUEST DUMP, behind one
// environment variable, stated exactly once.
//
// A TEST HOOK. It answers one question about
// the depth-4 plateau that a description of the stall
// leaves open: IS THE PLATEAU ALREADY PRIMAL-OPTIMAL?
//
// WHAT IS KNOWN. On STALLED (`d4_c224_n200`) under the mid column pool, the
// level-1 mid 1048 sits for 974 rounds (1171 under the pool) with its own
// restricted-master objective frozen at about 1075.958333 to 8.2e-11, while
// its sibling child answers a NEW vertex every round, priced strictly
// improving, and DIP accepts every one of them without the objective moving
// That is a complete description of the
// SYMPTOM and says nothing about whether 1075.958333 is the right answer.
//
// WHY IT MATTERS. If 1075.958333 IS the optimum of the mid's subtree under the
// objective its parent sent, then those 974 rounds are not searching for a
// better column -- there is none -- they are accumulating the dual certificate
// that proves it, and the remedy is a termination criterion, not a better search.
// If it lies ABOVE the subtree optimum, the mid is primal-stuck and the rounds
// are genuinely failing to find a column that exists.
//
// THE ONLY MISSING INPUT IS THE OBJECTIVE. The subtree's rows are in the
// instance files, which any script can read. What no stream carries is the
// exact vector the ROOT sends the mid at root round 2 -- the reduced-cost
// slice over the mid's own interface columns, plus the convexity constant
// alpha_b that defines its admission test. Without it an offline subtree solve
// would be a solve of a different problem.
//
//   PF_TEST_DUMP_REQUEST=<childServiceId>:<firstRound>[:<rounds>]  -- read by the MASTER
//       processes. On that round, for the request to that child, one
//       `phase=dumprequest` header record carrying the block, the child, the
//       round, alpha_b, the master's RedCostEpsilon and the vector's length,
//       followed by ONE record per priced column carrying the column's FULL
//       NAME and its coefficient at full precision. The full names are what
//       makes the dump joinable to the instance's own data files, which index
//       everything by (service id, option name).
//
//       It dumps EVERY request to that child on that round -- the k = 1
//       exchange and, on a farming run, each farmed exchange too -- each
//       tagged with its own k, so a reader can never mistake a perturbed
//       vector for the true one.
//
//       The round is the MASTER'S OWN round ordinal (m_BatchRound), the same
//       number every other pricing record on that stream carries, so "root
//       round 2" means the same thing here as in `phase=master; round=2`.
//
//       THE THIRD FIELD IS PART C'S SWITCH SERVING PART E, and it is one
//       number rather than a second gate. <rounds> defaults to 1, which is
//       Part C's single round; a larger value dumps that many CONSECUTIVE
//       master rounds from <firstRound>, which is how Part E gets "50 to 100
//       consecutive objectives one leaf received" -- the same records, the
//       same grammar, read by a different script. A mid at depth 4 runs
//       O(10^5) inner rounds and one round of a 200-option block is 200
//       records, so the count is MANDATORY to exceed 1 and is why the switch
//       never dumps a whole run.
//
// Read once per process, for pf_DualTrace.h's reason.

#ifndef PF_REQUEST_DUMP_H
#define PF_REQUEST_DUMP_H

#include <cstdlib>
#include <string>

/** The dump's target, parsed from PF_TEST_DUMP_REQUEST=<svc>:<round>[:<rounds>]. */
struct pf_DumpTarget
{
    bool               present   = false;
    unsigned long long serviceId = 0ULL;
    unsigned long      round     = 0UL;
    unsigned long      rounds    = 1UL;   // consecutive rounds from `round`

    /** Whether this master round is inside the dumped window. */
    bool covers(unsigned long long batchRound) const
    {
        return present
            && batchRound >= round
            && batchRound < round + rounds;
    }
};

/**
* THE DUMP GATE: the child and the master round PF_TEST_DUMP_REQUEST names, or
* `present = false` when it is unset or unreadable.
*
* THE GRAMMAR is `<subproblemServiceId>:<round>[:<rounds>]`, each decimal, the
* first two positive and `rounds` at least 1 (absent is 1) -- one child, one
* window. A dump of every child on every round of a mid that runs 95664 rounds
* would be gigabytes and would change the run's timing, which is the whole
* reason the target is mandatory rather than optional.
*/
inline pf_DumpTarget pf_DumpRequestTarget()
{
    static const pf_DumpTarget target = []() -> pf_DumpTarget
    {
        pf_DumpTarget parsed;
        const char* const raw = std::getenv("PF_TEST_DUMP_REQUEST");
        if (raw == nullptr || *raw == '\0') return parsed;
        const std::string value(raw);
        const std::string::size_type colon = value.find(':');
        if (colon == std::string::npos || colon == 0U || colon + 1U >= value.size())
        {
            return parsed;
        }
        const std::string::size_type second = value.find(':', colon + 1U);
        try
        {
            const unsigned long long service = std::stoull(value.substr(0, colon));
            const unsigned long round = (second == std::string::npos)
                ? std::stoul(value.substr(colon + 1U))
                : std::stoul(value.substr(colon + 1U, second - colon - 1U));
            unsigned long rounds = 1UL;
            if (second != std::string::npos && second + 1U < value.size())
            {
                rounds = std::stoul(value.substr(second + 1U));
                if (rounds == 0UL) rounds = 1UL;
            }
            if (service == 0ULL || round == 0UL) return parsed;
            parsed.present = true;
            parsed.serviceId = service;
            parsed.round = round;
            parsed.rounds = rounds;
        }
        catch (...)
        {
            return pf_DumpTarget();
        }
        return parsed;
    }();
    return target;
}

#endif // PF_REQUEST_DUMP_H
