//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// Unit tests for pf_JudgeTerminal() -- the TERMINAL-UNSETTLED ARM's decision.
//
// WHAT IS BEING ASSERTED, and why it is asserted HERE. A run can
// converge and report `optimal / proved` while a terminal emptiness
// claim's certify rider is never answered, and the same hole
// shows on a lie that moves the answer (`objective -59.75` against a true
// optimum of -61.0). The guard is one decision at the end of a pricing round, and that decision is
// in pf_TerminalSettle.h rather than inline in pf_DecompApp::solveRelaxedAll()
// precisely so it can be checked against a table instead of against a
// constellation.
//
// The four claims:
//
//   1. AT A CANDIDATE TERMINAL, any unsettled claim fires the arm -- for every
//      cause in the vocabulary, because the cause is a WORD the record carries
//      and never an input to the decision.
//   2. AT A NON-CANDIDATE ROUND, the same claim fires NOTHING. An interior skip
//      costs a proof and is named residual debt; it does not end a run.
//   3. WITH EVERY CLAIM SETTLED, the arm never fires -- at a candidate terminal
//      or anywhere else. That is the TRUE terminal, the only round the
//      settlement stamp describes.
//   4. AN INLINE CLAIM WITH settled == false FIRES. `certified` is
//      assigned before the rider is issued, so `certified` is not evidence that
//      anything is read. A predicate on `certified` cannot see this case.

#include "pf_TerminalSettle.h"
#include "pf_ClaimStamp.h"

#include <cstdlib>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

namespace
{

int g_Checks = 0;

void check(bool condition, const char* what)
{
    g_Checks++;
    if (!condition)
    {
        std::cerr << "FAIL: " << what << "\n";
        std::abort();
    }
}

const unsigned long long kChildA = 10058ULL;
const unsigned long long kChildB = 10048ULL;
const unsigned long long kRound = 7ULL;

pf_ClaimView settledSkip(unsigned long long serviceId)
{
    pf_ClaimView claim;
    claim.subprobServiceId = serviceId;
    claim.round = kRound;
    claim.skipped = false;        // the interception confirmed it
    claim.certified = true;
    claim.settled = true;
    claim.claimKind = "terminal_skip";
    return claim;
}

pf_ClaimView unsettledSkip(unsigned long long serviceId, const char* cause)
{
    pf_ClaimView claim;
    claim.subprobServiceId = serviceId;
    claim.round = kRound;
    claim.skipped = true;
    claim.settled = false;
    claim.cause = cause;
    claim.claimKind = "terminal_skip";
    return claim;
}

// Certified inline, counted, and the rider never answered.
pf_ClaimView unsettledInline(unsigned long long serviceId, const char* cause)
{
    pf_ClaimView claim;
    claim.subprobServiceId = serviceId;
    claim.round = kRound;
    claim.certified = true;       // assigned BEFORE the rider is issued
    claim.skipped = false;
    claim.settled = false;
    claim.cause = cause;
    claim.claimKind = "inline_certify";
    return claim;
}

//--------------------------------------------------------------------------
// 1 and 2. Every cause fires at a candidate terminal and at no other round.
//--------------------------------------------------------------------------
void testEveryCauseFiresAtACandidateTerminalAndNowhereElse()
{
    const char* const causes[] =
        { "build_failed", "write_failed", "timeout", "reported_failure",
          "paused", "lost" };

    for (std::size_t cause_idx = 0; cause_idx < sizeof(causes) / sizeof(causes[0]);
         cause_idx++)
    {
        std::vector<pf_ClaimView> claims;
        claims.push_back(settledSkip(kChildB));
        claims.push_back(unsettledSkip(kChildA, causes[cause_idx]));

        const pf_TerminalJudgement atTerminal = pf_JudgeTerminal(true, claims);
        check(atTerminal.armFires,
            "a candidate terminal with an unsettled claim fires the arm");
        check(atTerminal.unsettled.size() == 1,
            "exactly the unsettled claim is listed");
        check(atTerminal.unsettled[0].subprobServiceId == kChildA,
            "the listed claim is the unsettled one, not the settled one");
        check(atTerminal.unsettled[0].cause == causes[cause_idx],
            "the cause the caller recorded is the cause the list carries");
        check(atTerminal.unsettled[0].claimKind == "terminal_skip",
            "the claim kind rides along with it");
        check(atTerminal.unsettled[0].round == kRound,
            "and so does the round");

        const pf_TerminalJudgement interior = pf_JudgeTerminal(false, claims);
        check(!interior.armFires,
            "the SAME unsettled claim at a NON-candidate round fires nothing");
        check(interior.unsettled.size() == 1,
            "the interior round still REPORTS the unsettled claim -- it is named debt");
    }
}

//--------------------------------------------------------------------------
// 3. Every claim settled: never, at any round.
//--------------------------------------------------------------------------
void testEverySettledNeverFires()
{
    std::vector<pf_ClaimView> claims;
    claims.push_back(settledSkip(kChildA));
    claims.push_back(settledSkip(kChildB));

    const pf_TerminalJudgement atTerminal = pf_JudgeTerminal(true, claims);
    check(!atTerminal.armFires,
        "a candidate terminal whose every claim is settled is the TRUE terminal");
    check(atTerminal.unsettled.empty(), "and it names nothing");

    const pf_TerminalJudgement interior = pf_JudgeTerminal(false, claims);
    check(!interior.armFires, "nor does a non-candidate round with the same claims");

    // No claims at all -- a round that adjudicated nothing.
    const std::vector<pf_ClaimView> none;
    check(!pf_JudgeTerminal(true, none).armFires,
        "a candidate terminal with NO claims fires nothing");
    check(pf_JudgeTerminal(true, none).unsettled.empty(),
        "and names nothing");
}

//--------------------------------------------------------------------------
// 4. An INLINE claim whose rider is never answered.
//--------------------------------------------------------------------------
void testUnansweredInlineRiderFires()
{
    std::vector<pf_ClaimView> claims;
    claims.push_back(unsettledInline(kChildB, "timeout"));

    const pf_TerminalJudgement judged = pf_JudgeTerminal(true, claims);
    check(judged.armFires,
        "an INLINE claim counted certified whose rider never answered FIRES the arm");
    check(judged.unsettled.size() == 1, "and is named");
    check(judged.unsettled[0].claimKind == "inline_certify",
        "as an inline_certify, not as a terminal skip");

    // The proof that `certified` is not evidence: the claim is certified AND
    // not skipped, which is exactly what a predicate on those two flags reads as settled.
    check(claims[0].certified && !claims[0].skipped,
        "the claim is certified and not skipped -- the old predicate's `settled`");
    check(!claims[0].settled,
        "and it is NOT settled, because no rider reply was ever read");
}

//--------------------------------------------------------------------------
// The list's spelling: one place, so the event record and the envelope cannot
// name the same set of claims differently.
//--------------------------------------------------------------------------
void testTheListSpelling()
{
    std::vector<pf_ClaimView> claims;
    claims.push_back(unsettledSkip(kChildA, "timeout"));
    claims.push_back(unsettledInline(kChildB, "reported_failure"));

    const pf_TerminalJudgement judged = pf_JudgeTerminal(true, claims);
    check(pf_TerminalUnsettledList(judged.unsettled) ==
            "10058@7:timeout,10048@7:reported_failure",
        "the list is <service>@<round>:<cause>, comma-separated, in order");

    // A claim with no cause is spelled `unknown` and never as an empty field: a
    // record that printed `10058@7:` would read as a cause of nothing.
    std::vector<pf_ClaimView> nameless;
    nameless.push_back(unsettledSkip(kChildA, ""));
    check(pf_TerminalUnsettledList(pf_JudgeTerminal(true, nameless).unsettled) ==
            "10058@7:unknown",
        "an unrecorded cause is spelled `unknown`, never as an empty field");

    check(pf_TerminalUnsettledList(std::vector<pf_TerminalUnsettled>()).empty(),
        "an empty list is an empty string");
}

//--------------------------------------------------------------------------
// WHO MAY SAY `proven`. The leaf's reply token, which
// the adjudication above reads, is stamped `proven` only by an engine whose
// caps().proofStatuses is true AND whose solve returned a proving status --
// the certifier's under a rider or an inline certification, else the pricing
// engine's -- and every closing claim carries a token in every certification
// mode, `always` included.
//
// The rule is the pure function the leaf calls, pf_ClaimProofToken()
// (pf_ClaimStamp.h). A rule that stamped
//
//   token = (mode set and not 'always')
//         ? ((riderCertified || m_LastPriceProven) ? "proven" : "unproven")
//         : ""                                      // mode always: no token
//
// fails three of these cases (measured). The mode and the rider are
// arguments here so each case reads as the situation it pins; neither
// is an input to the rule.
//--------------------------------------------------------------------------

// An engine double: what the stamp reads of the engine that produced the
// claim.
struct EngineDouble
{
    bool proofStatuses;   // caps().proofStatuses
    bool optimal;         // the solve returned pf_EngineStatus::Optimal
};

std::string leafToken(const std::string& /*certificationMode*/,
                      bool /*riderCertified*/,
                      const EngineDouble& engine)
{
    // m_LastPriceProven is pf_EngineSolveIsProven(caps, status) for the engine
    // that ran last (pf_SolverEngine.cpp, pf_EngineSolveIsProven()), before any
    // hook forces it down.
    const bool lastPriceProven = engine.proofStatuses && engine.optimal;
    return pf_ClaimProofToken(engine.proofStatuses, lastPriceProven);
}

int g_R2Failures = 0;

void expectToken(const std::string& got, const char* want, const char* what)
{
    g_Checks++;
    if (got != want)
    {
        std::cerr << "FAIL: " << what << " (got '" << got << "', want '" << want << "')\n";
        g_R2Failures++;
    }
}

void testOnlyAProvingEngineSaysProven()
{
    const EngineDouble proving = {true, true};
    const EngineDouble nonProving = {false, true};   // cuopt's shape: Optimal, no proof

    // THE CONTROL: a proving engine's claim is `proven`, before and after.
    expectToken(leafToken("terminal_only", false, proving), "proven",
        "control: a proving engine's closing claim is `proven`");

    // A certifier without proofStatuses that answered Optimal under
    // a rider is NOT a proof.
    expectToken(leafToken("terminal_only", true, nonProving), "unproven",
        "a rider answered by an engine without proofStatuses is `unproven`");

    // Mode `always` stamps a token too: a closing claim never goes out bare.
    expectToken(leafToken("always", false, nonProving), "unproven",
        "mode always: a non-proving engine's claim carries `unproven`");
    expectToken(leafToken("always", false, proving), "proven",
        "mode always: a proving engine's claim carries `proven`");

    // A certified round under a rider, answered by a PROVING certifier
    // (symphony, the certification lanes' certifier): `proven`.
    expectToken(leafToken("terminal_only", true, proving), "proven",
        "a rider answered by a proving certifier is `proven`");
    // A proving engine that did not finish (TimeLimit, not Optimal): `unproven`.
    const EngineDouble unfinished = {true, false};
    expectToken(leafToken("terminal_only", false, unfinished), "unproven",
        "a proving engine's non-proving status is `unproven`");
    // PF_PRICING_FORCE_UNPROVEN forces m_LastPriceProven down: `unproven`.
    expectToken(pf_ClaimProofToken(true, false), "unproven",
        "a round a test hook forced unproven is `unproven`");
    // No guarantee at all: the token is still stamped.
    expectToken(leafToken("", false, proving), "proven",
        "no guarantee: a proving engine's claim still carries `proven`");
}

//--------------------------------------------------------------------------
// THE THIRD WORD. A block bound best_effort stamps an
// unproven claim `best_effort`; a proven one stays `proven`; a policy-free
// block's unproven claim stays `unproven`; and the word is never `proven`.
//--------------------------------------------------------------------------
void testBestEffortIsNeverProven()
{
    expectToken(pf_ClaimProofToken(true, true, true), "proven",
        "a best_effort block's PROVEN claim is `proven` -- a proof is a proof");
    expectToken(pf_ClaimProofToken(true, false, true), "best_effort",
        "a best_effort block's round forced unproven is `best_effort`");
    expectToken(pf_ClaimProofToken(false, true, true), "best_effort",
        "a best_effort block on an engine without proofStatuses is `best_effort`");
    expectToken(pf_ClaimProofToken(true, false, false), "unproven",
        "a policy-free block's unproven claim is still `unproven`");
    expectToken(pf_ClaimProofToken(false, true), "unproven",
        "the two-argument form keeps its rule");
    expectToken(std::string(PF_CLAIM_TOKEN_BEST_EFFORT) == PF_CLAIM_TOKEN_PROVEN ? "same" : "differs",
        "differs", "`best_effort` is never the word `proven`");
}

//--------------------------------------------------------------------------
// THE CHILD'S EMPTINESS STAMP IS THE MASTER'S TEST.
// "No improving column" is objective - alpha >= -epsilon, with alpha and the
// master's RedCostEpsilon off the request's cmd_SOLVE options
// (pf_ClaimStamp.h); a request without them is alpha 0 with the child's own
// epsilon.
//--------------------------------------------------------------------------
void testTheEmptinessStampUsesAlpha()
{
    const double childEpsilon = 1e-9;     // PF_PRICING_IMPROVEMENT_EPSILON
    typedef std::vector<std::pair<std::string, std::string> > Options;

    // A request WITHOUT the entry: alpha 0, the child's epsilon -- today's stamp.
    const pf_PricingAlpha none = pf_ReadPricingAlpha(Options(), childEpsilon);
    check(!none.present && none.alpha == 0.0 && none.epsilon == childEpsilon,
        "no option: alpha 0 with the child's own epsilon");
    check(pf_NoImprovingColumn(false, 0.0, none), "alpha 0: objective 0 is no improving column");
    check(!pf_NoImprovingColumn(false, -4.0, none), "alpha 0: objective -4 improves");
    check(pf_NoImprovingColumn(true, -4.0, none), "an empty vector is no improving column");

    // negcost-certify's closing round: objective -4 at an alpha of -4 (the
    // master's own verdict on that round is "nothing improves").
    Options closing;
    closing.push_back(std::make_pair(std::string(PF_PRICING_ALPHA_OPTION), std::string("-4")));
    closing.push_back(std::make_pair(std::string(PF_PRICING_EPSILON_OPTION), std::string("0.0001")));
    const pf_PricingAlpha atAlpha = pf_ReadPricingAlpha(closing, childEpsilon);
    check(atAlpha.present && atAlpha.alpha == -4.0 && atAlpha.epsilon == 0.0001,
        "the two options are read exactly");
    check(pf_NoImprovingColumn(false, -4.0, atAlpha),
        "a negative objective AT alpha is no improving column");
    check(pf_NoImprovingColumn(false, -3.0, atAlpha),
        "a negative objective ABOVE alpha is no improving column");
    check(pf_NoImprovingColumn(false, -4.00005, atAlpha),
        "within the master's epsilon below alpha is no improving column");
    check(!pf_NoImprovingColumn(false, -4.001, atAlpha),
        "below alpha by more than epsilon improves");

    // A positive alpha: objective 0 improves (DIP admits it), as pfe001's
    // rounds showed while the stamp is zero-based.
    Options positive;
    positive.push_back(std::make_pair(std::string(PF_PRICING_ALPHA_OPTION), std::string("0.5")));
    check(!pf_NoImprovingColumn(false, 0.0, pf_ReadPricingAlpha(positive, childEpsilon)),
        "objective 0 below a positive alpha improves");
    check(pf_ReadPricingAlpha(positive, childEpsilon).epsilon == childEpsilon,
        "alpha without an epsilon option keeps the child's epsilon");

    // THE STAMP (the union): the master's test OR the zero-based one.
    // negcost-certify's closing round is claimed and so certified...
    check(pf_ChildClaimsNoImprovingColumn(false, -4.0, atAlpha, childEpsilon),
        "the stamp: objective -4 at alpha -4 is claimed");
    // ...and a Phase-I round (objective 0 at alpha 1) stays claimed, as before.
    Options phaseOne;
    phaseOne.push_back(std::make_pair(std::string(PF_PRICING_ALPHA_OPTION), std::string("1")));
    const pf_PricingAlpha one = pf_ReadPricingAlpha(phaseOne, childEpsilon);
    check(!pf_NoImprovingColumn(false, 0.0, one) &&
            pf_ChildClaimsNoImprovingColumn(false, 0.0, one, childEpsilon),
        "the stamp keeps the zero-based claim where the master's test improves");
    check(!pf_ChildClaimsNoImprovingColumn(false, -4.001, atAlpha, childEpsilon),
        "the stamp: below alpha and below zero is improving");
    check(pf_ChildClaimsNoImprovingColumn(false, 0.0, none, childEpsilon) ==
            pf_NoImprovingColumn(false, 0.0, none) &&
          pf_ChildClaimsNoImprovingColumn(false, -1.0, none, childEpsilon) ==
            pf_NoImprovingColumn(false, -1.0, none),
        "with no option (alpha 0) the stamp is today's stamp");

    // Unparsable alpha is read as absent.
    Options garbled;
    garbled.push_back(std::make_pair(std::string(PF_PRICING_ALPHA_OPTION), std::string("-4x")));
    check(!pf_ReadPricingAlpha(garbled, childEpsilon).present,
        "an unparsable alpha is read as absent (alpha 0)");
}

//--------------------------------------------------------------------------
// THE INCUMBENT IS BLOCK-PROPOSED. One block's part of a
// point DIP is about to take as an incumbent (pf_DecompApp::APPisUserFeasible).
//--------------------------------------------------------------------------
void testTheIncumbentIsBlockProposed()
{
    // A block part that is a combination of proposed columns: accepted.
    check(pf_IncumbentBlockPartProposed(false, false, true, 1.0),
        "a non-origin block part (a combination of proposed columns) is accepted");
    check(pf_IncumbentBlockPartProposed(false, false, false, 0.0),
        "a non-origin block part is accepted whatever the convexity row reads");
    // The origin with no proposal and an empty convexity row: REJECTED --
    // originstub-mixed's empty master at p=0 (every lambda 0).
    check(!pf_IncumbentBlockPartProposed(true, false, true, 0.0),
        "the origin the block never proposed, lambda 0: rejected");
    check(!pf_IncumbentBlockPartProposed(true, false, true, 0.5),
        "the origin with half a unit of lambda and no origin proposed: rejected");
    check(!pf_IncumbentBlockPartProposed(true, false, false, 0.0),
        "the origin when the convexity row cannot be read: rejected");
    // The origin after the block's origin point: accepted (origin-d3).
    check(pf_IncumbentBlockPartProposed(true, true, true, 0.0),
        "the origin after the block proposed the origin point: accepted");
    // The origin as a full convex combination of proposed points: accepted.
    check(pf_IncumbentBlockPartProposed(true, false, true, 1.0 - 5.0e-7),
        "the origin with a full convexity row (within tolerance): accepted");
}

} // namespace

int main()
{
    testEveryCauseFiresAtACandidateTerminalAndNowhereElse();
    testEverySettledNeverFires();
    testUnansweredInlineRiderFires();
    testTheListSpelling();
    testTheEmptinessStampUsesAlpha();
    testOnlyAProvingEngineSaysProven();
    testBestEffortIsNeverProven();
    testTheIncumbentIsBlockProposed();

    if (g_R2Failures != 0)
    {
        std::cerr << "pf_TerminalSettle: " << g_R2Failures << " proof-stamp check(s) failed\n";
        return 1;
    }
    std::cout << "pf_TerminalSettle tests passed (" << g_Checks << " checks)\n";
    return 0;
}
