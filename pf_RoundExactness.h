//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_RoundExactness.h -- THE EXACTNESS GAP, behind
// three environment variables, stated exactly once.
//
// A TEST HOOK AND A RULE. They settle a CORRECTNESS
// question an independent review raised about how a pricing round is filed
// exact, before any further performance work.
//
// THE CLAIM UNDER TEST. pf_DecompApp::solveRelaxedAll() starts a round with
// `roundInexact = false` and sets it true in exactly ONE place -- a mid's
// truncated reply (pf_MidReplyIsTruncated(replyToken)) -- and the return files
// DecompSolStatOptimal while the flag is still false. DIP then sets
// m_isColGenExact = (status == Optimal) (DecompAlgo.cpp, solveRelaxed()) and
// moves the Dantzig-Wolfe bound ONLY on an exact round:
//
//     if (m_isColGenExact && m_rrIterSinceAll == 0 && m_status == STAT_FEASIBLE)
//        isGapTight = updateObjBound(mostNegRC);                 // generateVars()
//     ...
//     zDW_LB = getMasterObjValue() + mostNegRC;  setObjBound(zDW_LB, ...)
//
// where mostNegRC is the SUM over blocks of each block's most negative returned
// reduced cost after DIP subtracts that block's alpha_b, clamped at 0. The DW
// bound zDW_RMP + RC* is valid only if RC* really is the MINIMUM of each
// block's pricing problem -- DecompAlgo.cpp says so in the comment above
// updateObjBound(): `assuming the relaxation subproblem was solved exactly`.
//
// A LEAF REPLY WHOSE PROOF TOKEN IS NOT `proven` IS EXACTLY THE CASE THAT
// ASSUMPTION EXCLUDES. pf_ClaimStamp.h's token is `unproven` whenever the
// engine that produced the answer does not report caps().proofStatuses or its
// solve did not return a proving status, and `best_effort` when the block's own
// binding asked for an unproven answer; cuOpt declares proofStatuses = false,
// and a leaf stopped at its declared time limit answers unproven too. Such a
// leaf may return an IMPROVING column that is not its minimum, and today's code
// files that round Optimal, so its reduced cost feeds DIP's bound as if it were
// the minimum.
//
//   PF_TEST_FAULT_UNPROVEN=<subproblemServiceId>:<round>  -- THE INJECTION
//       (A1), read by the SUBPROBLEM processes. On the named child's round
//       <round> (the request's own iterCount) the leaf solves its true pricing
//       problem as usual and LOGS the true minimum, then returns instead a
//       FEASIBLE column that is improving but NOT the minimum, with its proof
//       token forced to `unproven`.
//
//       HOW THE SECOND-BEST VERTEX IS OBTAINED, and why this way. The leaf's
//       model is the only description of its feasible set this process holds,
//       and the engine seam is the only thing that can search it. So the
//       injection re-solves the SAME model with the chosen option's column
//       pinned to zero (its upper bound set to 0, restored immediately after):
//       the optimum of that restricted problem is the best vertex that does not
//       use the option the true optimum used. For f1's choose-one leaves --
//       `sum_j x_j = 1`, x >= 0, whose vertices ARE the unit vectors and whose
//       objective at vertex j is exactly redCost_j -- that is precisely the
//       SECOND-MOST-NEGATIVE VERTEX, which is what the hook asks for. No new
//       solver, no hand-built point, and the point is feasible BY
//       CONSTRUCTION because an engine proved it optimal for a restriction of
//       the leaf's own model.
//
//       IT ONLY EVER MAKES A ROUND WORSE AND LESS PROVEN, which is the same
//       one-directional rule PF_PRICING_FORCE_UNPROVEN follows: the injected
//       objective is strictly ABOVE the true minimum and the token it carries
//       is never `proven`. There is deliberately no way to inject a BETTER
//       column or a `proven` token.
//
//       IF THE ROUND HAS NO SECOND IMPROVING VERTEX the injection does not
//       fire and the round is answered exactly as it would have been; the leaf
//       tries again on the next round, and injects at most ONCE per process.
//       The hook asks for that ("if no second improving vertex exists that
//       round, the next round that has one").
//
//   PF_TEST_BOUND_TRACE=1  -- THE ASSERTION'S INSTRUMENT (A2), read by the
//       MASTER processes. One record at the top of every pricing round
//       carrying DIP's own node lower bound as the PREVIOUS round left it
//       (DecompAlgo::getObjBestBoundLB(), public), the master objective
//       (getMasterObjValue()) and DIP's price-call counter; and one record at
//       the end of the round carrying the status the hook filed and the
//       application's own reconstruction of mostNegRC -- the sum over answering
//       blocks of min(0, rc_b) at the block's own alpha_b, which is the
//       arithmetic DIP will do a moment later. Reading the bound at the TOP of
//       round R+1 is what makes "did the bound move ON round R" observable from
//       an application: updateObjBound() runs inside DIP's generateVars()
//       AFTER this hook has returned.
//
//   the exact-round rule  -- THE EXACT ROUND, read by the MASTER
//       processes. A round is INEXACT if any answered block's k = 1 reply
//       carries a token other than `proven`. A truncated mid reply remains
//       inexact exactly as today (inner_truncated is not `proven`, so the
//       existing rule is a special case of this one), and a reply that carries
//       no token at all is a claim nobody stamped and so is not `proven`
//       either (pf_ClaimStamp.h states that reading). The round's columns
//       still enter the master -- DIP pushes every column whose reduced cost
//       beats -RedCostEpsilon whatever the status -- so the rule withholds the
//       BOUND MOVE and nothing else.
//
// Each gate is read ONCE per process, into a function-local static, for the
// reason pf_DualTrace.h gives: a getenv on a pricing path is a per-round
// cost and a per-round chance for two rounds of one run to disagree about what
// the run is doing.

#ifndef PF_ROUND_EXACTNESS_H
#define PF_ROUND_EXACTNESS_H

#include "pf_Oracle.h"   // the keys and the rules this header's readers stand on
#include <cstdlib>
#include <string>

#include "pf_ClaimStamp.h"

/** The injection's target, parsed from PF_TEST_FAULT_UNPROVEN=<svc>:<round>. */
struct pf_InjectTarget
{
    bool               present   = false;
    unsigned long long serviceId = 0ULL;
    unsigned long      round     = 0UL;
};

/**
* THE INJECTION GATE: the child and the round PF_TEST_FAULT_UNPROVEN names, or
* `present = false` when it is unset or unreadable. Read once per process.
*
* THE GRAMMAR is exactly `<subproblemServiceId>:<round>`, both decimal and both
* positive -- one child, one round, no list and no wildcard, so a run can name
* only the one block the assertion is about. Anything else is unset.
*/
inline pf_InjectTarget pf_InjectUnprovenTarget()
{
    static const pf_InjectTarget target = []() -> pf_InjectTarget
    {
        pf_InjectTarget parsed;
        const char* const raw = std::getenv("PF_TEST_FAULT_UNPROVEN");
        if (raw == nullptr || *raw == '\0') return parsed;
        const std::string value(raw);
        const std::string::size_type colon = value.find(':');
        if (colon == std::string::npos || colon == 0U || colon + 1U >= value.size())
        {
            return parsed;
        }
        try
        {
            const unsigned long long service = std::stoull(value.substr(0, colon));
            const unsigned long round = std::stoul(value.substr(colon + 1U));
            if (service == 0ULL || round == 0UL) return parsed;
            parsed.present = true;
            parsed.serviceId = service;
            parsed.round = round;
        }
        catch (...)
        {
            return pf_InjectTarget();
        }
        return parsed;
    }();
    return target;
}

/**
* THE BOUND TRACE GATE: true iff PF_TEST_BOUND_TRACE is exactly "1".
* Read once per process.
*/
inline bool pf_BoundTraceEnabled()
{
    static const bool enabled = []() -> bool
    {
        const char* const raw = std::getenv("PF_TEST_BOUND_TRACE");
        return (raw != nullptr) && (std::string(raw) == "1");
    }();
    return enabled;
}

/** THE EXACT ROUND: a rule (pf_Oracle.h), always in force. */
inline bool pf_ExactRoundEnabled() { return pf_OracleExactRound(); }

/**
* THE RULE, as one pure function so the unit can pin it: does this k = 1
* reply token leave the round exact? Only `proven` does. An empty token is a
* claim nobody stamped and is NOT proven; `inner_truncated`, `unproven` and
* `best_effort` are not proven either, which makes today's truncation rule a
* special case of this one rather than a second rule beside it.
*/
inline bool pf_ReplyTokenKeepsRoundExact(const std::string& retCodeValue)
{
    return retCodeValue == PF_CLAIM_TOKEN_PROVEN;
}

#endif // PF_ROUND_EXACTNESS_H
