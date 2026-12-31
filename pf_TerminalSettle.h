//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_TerminalSettle.h -- THE TERMINAL-UNSETTLED DECISION, stated exactly once,
// as a pure predicate over plain std types.
//
// THE TERMINAL INVARIANT. The invariant this header serves
// is speculative_farming.md s5.3's, and it is one sentence:
//
//     NO RUN CONVERGES ON AN UNPROVEN, UNCERTIFIED CLAIM.
//
// Without the arm below, a run breaks it: a speculative-farming document with
// no `riderTimeout` block, whose terminal certify rider is never answered,
// leaves the claim UNSETTLED, emits no settlement stamp, and still reports
// `optimal / proved` -- measured, and on a lie that can move the answer,
// `optimal / proved / gap 0.0 / objective -59.75` against a
// true optimum of -61.0, with an empty `serviceErrors[]`. The structural answer
// is an END-OF-ROUND ARM: a candidate-terminal round holding any claim whose
// rider reply is never READ ends the run with the claim named.
//
// WHY THE DECISION LIVES HERE AND NOT IN THE PRICING LOOP. The arm's decision
// is a predicate over the round's claims, and the pricing loop that owns those
// claims is inline in pf_DecompApp::solveRelaxedAll() -- a function that needs a
// live DDS constellation, a DIP algorithm object, a compiled model and two child
// services before it can be entered at all. A decision reachable only through
// all of that is a decision that can only be tested by a lane. So the decision
// lives where a seam exists: plain structs, one function, no PlasticFog
// include, testable against a table. pf_ColumnVerifier.h and pf_FailurePolicy.h
// are the precedents, and the reason is the same one.
//
// WHAT IS DELIBERATELY NOT HERE. The RESPONSE. This header says whether the arm
// fires and which claims are unsettled; it does not end a run, publish an error,
// name an error code or touch a ledger. Ending the run is
// pf_RmpService_Solver_Manager::failRunOnUnsettledClaim()'s, for the reason
// rider_timeouts.md s3 gives: detection and response are different questions and
// the code should not let them share a statement.
//
// WHAT "SETTLED" MEANS, and it is the whole point of the flag. A claim is
// SETTLED when a rider reply FOR THAT CLAIM IS READ -- either verdict. It is
// not "a rider is published", not "the claim is chosen for inline
// certification", and not "the claim is no longer skipped". Measured
// why: `claim.certified = true` is assigned BEFORE the rider is issued, so an
// inline rider that never answers would leave the claim counted as certified
// and make the settlement stamp itself false.
//
// HEADER-ONLY, std types only, no PlasticFog include -- usable from the master
// and from a DDS-free unit target alike.

#ifndef PF_TERMINAL_SETTLE_H
#define PF_TERMINAL_SETTLE_H

#include <sstream>
#include <string>
#include <vector>

/**
* One claim of one round, as the decision needs to see it.
*
* A copy of what the pricing loop holds, not a reference into it: the decision
* is a function of values and must not be able to change the round.
*/
struct pf_ClaimView
{
    unsigned long long subprobServiceId = 0ULL;
    unsigned long long round = 0ULL;

    /** The child proved its own negative claim. Such claims are never ledgered. */
    bool proven = false;

    /** Certified -- inline by policy, or at the terminal interception. */
    bool certified = false;

    /** Debt owed: the policy deferred this claim to the interception. */
    bool skipped = false;

    /**
    * A RIDER REPLY FOR THIS CLAIM IS READ, either verdict. The one fact the
    * arm turns on. See the note above on why it is not derivable from the
    * other three.
    */
    bool settled = false;

    /**
    * WHY no reply is read, from the arm's vocabulary:
    * build_failed | write_failed | timeout | reported_failure | paused | lost.
    * Empty while no rider is owed.
    */
    std::string cause;

    /** WHY a rider is owed: terminal_skip | sampled_skip | inline_certify. */
    std::string claimKind;
};

/** One entry of the arm's list: a claim that is owed a rider and got no reply. */
struct pf_TerminalUnsettled
{
    unsigned long long subprobServiceId = 0ULL;
    unsigned long long round = 0ULL;
    std::string cause;
    std::string claimKind;
};

/** The decision. */
struct pf_TerminalJudgement
{
    /** The run must END, with the first entry of `unsettled` named. */
    bool armFires = false;

    /** Every unsettled claim of the round, in the order the caller supplied. */
    std::vector<pf_TerminalUnsettled> unsettled;
};

/**
* THE ARM'S DECISION.
*
* `armFires` is true iff the round is a CANDIDATE TERMINAL and at least one of
* its claims is not settled. Both halves are load-bearing:
*
*   * a NON-candidate round with an unsettled claim is an ordinary interior skip.
*     It costs a proof, it is named residual debt, and the run continues -- which
*     is the standing every other interior skip has.
*   * a candidate terminal with every claim settled is the TRUE terminal. That,
*     and only that, is the round the settlement stamp describes.
*
* It is NOT gated on whether a settlement stamp has already been emitted. The
* stamp is once-only and a master that branches may price further rounds after
* it; an invariant that switched itself off after
* the first terminal round would be a mode, and s5.3 says there is none.
*/
inline pf_TerminalJudgement pf_JudgeTerminal(
    bool candidateTerminal,
    const std::vector<pf_ClaimView>& claims)
{
    pf_TerminalJudgement out;

    for (std::size_t claim_idx = 0; claim_idx < claims.size(); claim_idx++)
    {
        const pf_ClaimView& claim = claims[claim_idx];
        if (claim.settled)
        {
            continue;
        }

        pf_TerminalUnsettled entry;
        entry.subprobServiceId = claim.subprobServiceId;
        entry.round = claim.round;
        entry.cause = claim.cause;
        entry.claimKind = claim.claimKind;
        out.unsettled.push_back(entry);
    }

    out.armFires = candidateTerminal && !out.unsettled.empty();
    return out;
}

/**
* The unsettled list's spelling, for the arm's log line and for the named error's
* detail: `<service>@<round>:<cause>`, comma-separated, in the order given.
*
* One place, so the event record and the envelope cannot name the same set of
* claims differently.
*/
inline std::string pf_TerminalUnsettledList(
    const std::vector<pf_TerminalUnsettled>& unsettled)
{
    std::ostringstream text;
    for (std::size_t entry_idx = 0; entry_idx < unsettled.size(); entry_idx++)
    {
        if (entry_idx != 0)
        {
            text << ",";
        }
        text << unsettled[entry_idx].subprobServiceId
             << "@" << unsettled[entry_idx].round
             << ":" << (unsettled[entry_idx].cause.empty()
                            ? std::string("unknown") : unsettled[entry_idx].cause);
    }
    return text.str();
}

#endif   // PF_TERMINAL_SETTLE_H
