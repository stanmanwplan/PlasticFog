//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_EmptyReplyOrigin.h -- A PROVEN REPLY WITH
// EMPTY SUPPORT *IS* THE ORIGIN COLUMN OF THAT BLOCK.
//
// A TEST HOOK. `PF_TEST_EMPTY_REPLY_ORIGIN` is
// default off (pf_GapTrace.h, `pf_EmptyReplyEnabled()`), read once per
// process; unset, every path below takes its plain branch.
//
// WHY IT EXISTS. On `b1_intsub` -- the `x = 2b` case -- with
// master enforcement on, three censuses from the run's own streams show it.
// None of the design review's three hypotheses held: every reply in rounds 1
// to 1000 is `proven` and un-truncated, nothing is re-admitted (the root's
// `master_cols` frozen at 13 for 999 rounds), and phase II is reached
// repeatedly. What holds is a fourth thing: the mid's correct answer is the
// ORIGIN, it travels as ONE EXPLICIT ZERO (`pf_LocalPricing.h`,
// `pf_PackOrigin`), the parent drops every zero as it must, and what is left
// is a column with NO SUPPORT -- which is neither a column the parent can
// admit nor a statement that the block has no improving column. So the root
// asks again, a thousand times; the mid's own inner campaign hits its
// ten-thousand-call ceiling (`code=mid.pricing_ceiling; ceiling=10000`); the
// mid reports a failure; and the missing-subproblem policy aborts the
// campaign.
//
// THE RULE, AT EVERY PARENT, ROOT AND MID ALIKE. A reply whose proof token is
// `proven` and whose support is EMPTY is the child saying: *"for your prices
// my optimal column is the ORIGIN."* Three things follow, and all three are
// needed -- the first two alone only move the problem:
//
//   (1) IT IS A COLUMN. Build it, do not decline it. Its cost and every
//       coefficient are zero.
//   (2) IT IS PRICED LIKE ANY OTHER COLUMN. Its own reduced cost is zero, so
//       after DIP subtracts the block's convexity dual for a
//       `DecompVar_Point` (`DecompAlgo.cpp:6420`,
//       `setReducedCost(getReducedCost() - alpha)`) its TRUE reduced cost is
//       `-alpha`. It is admitted iff that beats `-RedCostEpsilon`
//       (`DecompAlgo.cpp:5259`), exactly like a leaf's column. **IT IS NOT
//       "ALWAYS ZERO"**: it is zero only when the origin already sits in the
//       master at an optimal LP. At the first round of `b1_intsub`, where
//       `alpha = 1`, the origin's reduced cost is `-1` and it IMPROVES.
//   (3) OTHERWISE IT IS THAT BLOCK'S PROVEN MINIMUM FOR THE ROUND, so the
//       block is ANSWERED and the round may be filed EXACT. That is what lets
//       `mostNegRCvec[b]` stay at 0 for the block with DIP's own meaning --
//       "this block has no improving column" -- instead of the block being
//       left out of `blocksAnswered` and the round being re-asked forever.
//
// HOW IT IS CARRIED, "however is smallest". Nothing is added to the wire and
// no IDL changes. The reply already carries everything: the mid packs the
// origin as one explicit zero (`pf_PackOrigin`) and the proof token is already
// on `retCode.value` (`pf_ClaimStamp.h`). Two parent-side readings are all
// that is needed:
//
//   * a reply with NO variable values at all, whose token is `proven`, is the
//     origin (the explicit zero is dropped somewhere on the way, or the
//     producer sent none); and
//   * a reply whose values are all zero -- support empty after the parent's
//     own `pfIsZero` drop -- is the origin too.
//
// AND IF DIP WILL NOT TAKE AN EMPTY COLUMN, the column is given ONE EXPLICIT
// ZERO COORDINATE of the block's own, which is exactly what the origin's own
// packing does one level down. So DIP is handed a one-entry column with value
// 0.0 rather than a zero-entry one, and `DecompVar::fillDenseArr` and the
// convexity row see the same point either way.
//
// WHAT IS *NOT* RELAXED. The token must be `proven`. An `inner_truncated`, an
// `unproven`, a `best_effort` or an ABSENT token is NOT the origin and is
// declined exactly as today -- which is what keeps
// `PF_PRICING_FORCE_FALSE_EMPTY`'s manufactured empty claim out: that claim is
// not proven, and the record pf_DecompApp.cpp already carries says what filing
// it as the origin costs (an infeasible column on `pfe006`).

#ifndef PF_EMPTY_REPLY_ORIGIN_H
#define PF_EMPTY_REPLY_ORIGIN_H

#include "pf_GapTrace.h"
#include "pf_ClaimStamp.h"

#include <string>

/**
* (1) and (2): is this reply the ORIGIN column of its block?
*
* \p anyValues     the reply carried at least one variable value
* \p anyNonZero    at least one of them survived the parent's zero drop
* \p proofToken    the reply's retCode.value
*
* True iff the support is EMPTY -- either way round -- and the token is
* exactly `proven`. Pure, so the unit can pin it without a constellation.
*/
inline bool pf_ReplyIsOriginColumn(const bool anyValues,
                                      const bool anyNonZero,
                                      const std::string& proofToken)
{
    (void)anyValues;
    if (anyNonZero) return false;
    return proofToken == PF_CLAIM_TOKEN_PROVEN;
}

/**
* (2): the origin column's TRUE reduced cost at this block's convexity dual.
*
* The column's own reduced cost is zero (no coefficient, no cost), and DIP
* subtracts alpha for a DecompVar_Point, so this is what DIP will compare
* against -RedCostEpsilon. Stated as a function because "minus the convexity
* dual" is the whole of rule (2) and a reader should not have to rediscover
* the sign.
*/
inline double pf_OriginReducedCost(const double alpha)
{
    return -alpha;
}

/** (2): does the origin improve at this alpha, by DIP's own inequality? */
inline bool pf_OriginImproves(const double alpha, const double redCostEpsilon)
{
    return pf_OriginReducedCost(alpha) < -redCostEpsilon;
}

#endif // PF_EMPTY_REPLY_ORIGIN_H
