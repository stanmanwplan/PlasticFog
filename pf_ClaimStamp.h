//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_ClaimStamp.h -- the leaf's closing-claim stamps.
//
// Header-only and std-types-only, like pf_TerminalSettle.h and
// pf_ColumnVerifier.h, so the rules below are pinned by a unit that runs
// without DDS (tests/unit/pf_TerminalSettle_Tests.cpp, the claim
// adjudication's unit, beside the rule that reads what these stamps write).
//
// THE EMPTINESS STAMP USES ALPHA.
//
//   The master admits a block's point iff its raw reduced cost rc satisfies
//
//       rc < alpha_b - RedCostEpsilon            (pf_DecompApp.cpp, the
//                                                 adjudication inequality)
//
//   so a round has NO IMPROVING COLUMN iff rc - alpha_b >= -RedCostEpsilon.
//   The child's own test, rc >= -PF_PRICING_IMPROVEMENT_EPSILON, agrees with
//   the master's only where alpha is 0, so the child is sent alpha.
//
//   THE CARRIER. The master puts alpha_b and its RedCostEpsilon on the
//   request as two OPTIONS OF ITS cmd_SOLVE COMMAND (Messenger.idl
//   pf_Command.options, a sequence of (option, value) strings). That field
//   exists on every REDUCED_COSTS sample, and the listener copies it through
//   (pf_ReducedCosts_Listener.cpp); otherwise the child reads the request's
//   commands only for cmd_CERTIFY. It cannot be
//   confused with a column -- a column is an entry of the request's `prices`
//   list, never a command option -- and it carries the double exactly, as
//   text, where a `prices` entry would carry an IDL float. It needs no IDL
//   field of its own. The correlation id rides retCode.value, which the
//   options leave alone.
//
//   THE STAMP is the master's test OR the child's zero-based test
//   (pf_ChildClaimsNoImprovingColumn says why, measured): it never
//   under-flags against either, so every round the master judges closing is
//   certified in mode `always`, and so is every round the zero-based test
//   flags.
//
//   A REQUEST WITHOUT THE OPTIONS (a unit, an older master; the master always
//   sends them) is read as alpha 0 with the child's own epsilon: the stamp is
//   then the zero-based test alone.
#ifndef PF_CLAIM_STAMP_H
#define PF_CLAIM_STAMP_H

#include <cmath>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

/** The cmd_SOLVE option that carries the block's convexity dual alpha_b. */
inline const char* const PF_PRICING_ALPHA_OPTION = "pf.pricing.alpha";

/** The cmd_SOLVE option that carries the master's RedCostEpsilon. */
inline const char* const PF_PRICING_EPSILON_OPTION = "pf.pricing.red_cost_epsilon";

/** What the child knows of the master's admission test for this request. */
struct pf_PricingAlpha
{
    bool   present = false;   // the request carried alpha_b
    double alpha   = 0.0;     // alpha_b, or 0 when absent
    double epsilon = 0.0;     // the master's RedCostEpsilon, or the fallback
};

/**
* Read alpha_b and the master's epsilon from one command's options. An absent
* or unparsable alpha is alpha 0 with \p fallbackEpsilon; an absent or
* unparsable epsilon beside a present alpha is \p fallbackEpsilon.
*/
inline pf_PricingAlpha pf_ReadPricingAlpha(
    const std::vector<std::pair<std::string, std::string>>& options,
    double fallbackEpsilon)
{
    pf_PricingAlpha read;
    read.epsilon = fallbackEpsilon;
    for (std::size_t i = 0; i < options.size(); ++i)
    {
        const std::string& value = options[i].second;
        if (value.empty()) continue;
        char* end = nullptr;
        const double parsed = std::strtod(value.c_str(), &end);
        if (end == nullptr || *end != '\0') continue;
        if (options[i].first == PF_PRICING_ALPHA_OPTION)
        {
            read.present = true;
            read.alpha = parsed;
        }
        else if (options[i].first == PF_PRICING_EPSILON_OPTION && parsed >= 0.0)
        {
            read.epsilon = parsed;
        }
    }
    if (!read.present)
    {
        read.alpha = 0.0;
        read.epsilon = fallbackEpsilon;
    }
    return read;
}

/**
* THE MASTER'S TEST, one level down: an empty vector, or
* objective - alpha >= -epsilon. This is "nothing improves" exactly as the
* adjudication and DIP judge it.
*/
inline bool pf_NoImprovingColumn(bool emptyVector, double objective, const pf_PricingAlpha& alpha)
{
    return emptyVector || (objective - alpha.alpha >= -alpha.epsilon);
}

/**
* THE CHILD'S STAMP -- what `no_improving_column` records and what the inline
* certification (mode `always`) is gated on: the master's test above, OR the
* child's zero-based test (objective >= -childEpsilon).
*
* WHY THE UNION, MEASURED rather than assumed. The stamp exists
* to decide which rounds are certified, and certification can only be wrong by
* certifying too LITTLE: an over-flagged round is re-solved by an exact engine
* whose answer replaces the candidate's. The zero-based test alone
* UNDER-flagged -- a closing round with a negative objective not below alpha
* (negcost-certify: objective -4 at alpha -4) would be called improving and never
* certified. The master's test alone corrects that but drops rounds the
* zero-based test flags: at DIP's Phase I rounds alpha is 1, so a round with
* objective 0 IS improving, and under it negcost-certify, poscost-certify and
* pfe-certify each lose the certifications of their first two rounds (3
* records to 1). The union keeps every round the zero-based test certifies and adds
* every round the master calls non-improving, so it never under-flags against
* either. Every round the master judges closing is certified.
*/
inline bool pf_ChildClaimsNoImprovingColumn(
    bool emptyVector, double objective, const pf_PricingAlpha& alpha, double childEpsilon)
{
    return pf_NoImprovingColumn(emptyVector, objective, alpha)
        || objective >= -childEpsilon;
}

//---------------------------------------------------------------------------
// WHO MAY SAY `proven`.
//
//   The reply's retCode.value carries the closing claim's proof token. It is
//   `proven` only when the ENGINE THAT PRODUCED THE CLAIM -- the certifier,
//   when a rider or the inline certification re-solved the round, else the
//   pricing engine -- reports caps().proofStatuses AND its solve returned a
//   proving status (pf_EngineSolveIsProven: Optimal), and no test hook forced
//   it down. Anything else is `unproven`. A rider does not make a claim
//   proven "by construction", whatever engine answered it. And every reply
//   carries a token, in every certification mode, `always` and none
//   included: an empty retCode is, to the master, a claim nobody stamped.
//
// THE THIRD WORD, `best_effort`. A block whose
//   binding says `solver.guarantee.requirement: best_effort` is the author's
//   declaration that an unproven answer from it is wanted. The leaf holds its
//   own binding (pf.solver.guarantee.requirement on its module), so it says so
//   on the claim: an UNPROVEN claim of a best_effort block is stamped
//   `best_effort` instead of `unproven`; a PROVEN one is `proven` (a
//   proof is a proof whatever the requirement). The word is NEVER proven: every
//   reader that asks `== proven` (the rider confirmation, the policy block's
//   adjudication) reads it unproven, and the closing-claim census reads it as
//   the one exemption -- the campaign settles `feasible`, unproven, never
//   `optimal`. A mid whose inner census is clean but for best_effort claims
//   replies the same word (pf_MidReplyToken).
//---------------------------------------------------------------------------

/** The closing claim's proof tokens (the adjudication reads "proven"). */
inline const char* const PF_CLAIM_TOKEN_PROVEN = "proven";
inline const char* const PF_CLAIM_TOKEN_UNPROVEN = "unproven";
inline const char* const PF_CLAIM_TOKEN_BEST_EFFORT = "best_effort";

/**
* The token for a claim the engine that produced it answered.
*   engineProofStatuses  that engine's caps().proofStatuses
*   solveProved          its solve returned a proving status and no hook
*                        forced the round unproven (the leaf's
*                        m_LastPriceProven)
*   bestEffort           the block's own binding asks
*                        best_effort; an unproven claim says so
*/
inline const char* pf_ClaimProofToken(bool engineProofStatuses, bool solveProved, bool bestEffort = false)
{
    if (engineProofStatuses && solveProved) return PF_CLAIM_TOKEN_PROVEN;
    return bestEffort ? PF_CLAIM_TOKEN_BEST_EFFORT : PF_CLAIM_TOKEN_UNPROVEN;
}

/** A sent point certifies its price only within the stated slack of the valid bound. */
inline bool pf_SentPriceMatchesBound(double pf_Price, double pf_Bound, double pf_Slack)
{
    return std::isfinite(pf_Price) && std::isfinite(pf_Bound)
        && std::fabs(pf_Bound) < 1.0e+30
        && std::isfinite(pf_Slack) && pf_Slack >= 0.0
        && std::fabs(pf_Price - pf_Bound) <= pf_Slack;
}

//---------------------------------------------------------------------------
// THE INCUMBENT IS BLOCK-PROPOSED.
//
//   pf_DecompApp::APPisUserFeasible() asks this of every block of a point DIP
//   is about to take as an incumbent. A block part that is not the origin is
//   a combination of the columns the block proposed (the master holds no
//   other columns of it). A block part that IS the origin is accepted only if
//   the block proposed the origin (an origin point of its own), or its convexity
//   row holds at least one unit of structural lambda -- then the origin is a
//   convex combination of proposed points. Otherwise it is the empty master's
//   recomposition (every lambda 0), a point no block proposed.
//---------------------------------------------------------------------------

/** The tolerance on a convexity row's structural lambda. */
inline const double PF_CONVEXITY_FULL_TOLERANCE = 1.0e-6;

/**
* Whether one block's part of an incumbent is block-proposed.
*   atOrigin        every one of the block's own columns is zero in the point
*   originProposed  the block proposed the origin as a column
*   lambdaRead      the block's convexity row could be read in the master
*   lambdaSum       the structural lambda that row holds
*/
inline bool pf_IncumbentBlockPartProposed(
    bool atOrigin, bool originProposed, bool lambdaRead, double lambdaSum)
{
    if (!atOrigin || originProposed) return true;
    return lambdaRead && lambdaSum >= 1.0 - PF_CONVEXITY_FULL_TOLERANCE;
}

#endif  // PF_CLAIM_STAMP_H
