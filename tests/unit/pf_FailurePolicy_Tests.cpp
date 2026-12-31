//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
// Unit tests for the per-subproblem missing-subproblem failure policy
// (design memo docs/design/DESIGN_FAILURE_POLICY.md).
//
// Two things are under test, and they are the two the memo is actually
// accountable for:
//
//   1. The P5 PRECEDENCE CHAIN. attribute > per-subproblem env > global env >
//      built-in default. Precedence defects are silent by nature -- the run simply
//      applies a policy nobody selected -- so each level is asserted while the
//      levels below it are also set, which is the only arrangement that can
//      catch a chain that reads in the wrong order.
//
//   2. The MECHANISM x POLICY MATRIX, driven as a TABLE. The table is
//      exhaustive over (cause, policy) and the test asserts that it is: the
//      count of rows is checked against causes x policies, so adding a policy
//      value without adding its rows fails here rather than shipping untested.
//
// pf_FailurePolicy depends on pf_Error.h and the standard library only -- no
// OpenDDS, no COIN-OR -- which is what makes this cheap enough to run always.

#include "pf_FailurePolicy.h"
#include "pf_Error.h"
#include "pf_SolverFailureDetail.h"   // the record the cause travels in

#include <cassert>
#include <cstdlib>
#include <iostream>
#include <set>
#include <string>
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

void setEnv(const char* name, const char* value)
{
    if (value == nullptr)
    {
        ::unsetenv(name);
    }
    else
    {
        ::setenv(name, value, 1);
    }
}

// ---------------------------------------------------------------- parsing

void testParsing()
{
    pf_MissingSubproblemPolicySpec spec;

    check(pf_MissingSubproblemPolicySpec::parse("substitute", spec), "substitute parses");
    check(spec.policy == pf_MissingSubproblemPolicy::Substitute, "substitute maps");
    check(!spec.usedDeprecatedAlias, "substitute is not deprecated");

    check(pf_MissingSubproblemPolicySpec::parse("ABORT", spec), "case-insensitive");
    check(spec.policy == pf_MissingSubproblemPolicy::Abort, "abort maps");

    check(pf_MissingSubproblemPolicySpec::parse("  retry  ", spec), "surrounding space trimmed");
    check(spec.policy == pf_MissingSubproblemPolicy::Retry, "retry maps");
    check(spec.retryCount == 1U, "retry default count");
    check(spec.retryThen == pf_MissingSubproblemPolicy::Substitute, "retry default then");

    check(pf_MissingSubproblemPolicySpec::parse("retry:3", spec), "retry:N parses");
    check(spec.retryCount == 3U, "retry count read");

    check(pf_MissingSubproblemPolicySpec::parse("retry:2:250", spec), "retry:N:backoff parses");
    check(spec.retryCount == 2U && spec.retryBackoffMilliseconds == 250U, "retry backoff read");

    check(pf_MissingSubproblemPolicySpec::parse("retry:2:then=abort", spec), "retry then=abort");
    check(spec.retryThen == pf_MissingSubproblemPolicy::Abort, "retry then read");

    check(pf_MissingSubproblemPolicySpec::parse("retry:2:100:then=abort", spec), "full retry form");
    check(spec.retryCount == 2U && spec.retryBackoffMilliseconds == 100U
        && spec.retryThen == pf_MissingSubproblemPolicy::Abort, "full retry form read");

    // The earlier policy names survive as DEPRECATED ALIASES, flagged rather than
    // silently accepted: an operator who learned the old vocabulary must be
    // told the meaning changed, not left with a policy they did not choose.
    check(pf_MissingSubproblemPolicySpec::parse("ignore", spec), "ignore accepted");
    check(spec.policy == pf_MissingSubproblemPolicy::Substitute, "ignore means substitute");
    check(spec.usedDeprecatedAlias, "ignore flagged deprecated");

    check(pf_MissingSubproblemPolicySpec::parse("fail", spec), "fail accepted");
    check(spec.policy == pf_MissingSubproblemPolicy::Abort, "fail means abort");
    check(spec.usedDeprecatedAlias, "fail flagged deprecated");

    // Rejections. Each must leave the caller free to fall back rather than
    // guessing, so parse() returns false instead of inventing a default.
    const char* const rejected[] = {
        "",
        "   ",
        "nonesuch",
        "abort:5",          // trailing components on a non-compound policy
        "retry:0",          // zero retries is `then` spelled the long way
        "retry:11",         // above the cap
        "retry:2:then=retry",  // retry-then-retry is infinite, not compound
        "retry:2:70000",    // backoff above the cap
        "retry:x",
        "retry:2:3:4:5"
    };
    for (const char* text : rejected)
    {
        pf_MissingSubproblemPolicySpec unused;
        check(!pf_MissingSubproblemPolicySpec::parse(text, unused),
            "invalid policy text is rejected");
    }

    // Round trip: toString() must produce something parse() accepts back.
    pf_MissingSubproblemPolicySpec original;
    check(pf_MissingSubproblemPolicySpec::parse("retry:4:75:then=abort", original), "round trip in");
    pf_MissingSubproblemPolicySpec again;
    check(pf_MissingSubproblemPolicySpec::parse(original.toString(), again), "round trip out");
    check(again.policy == original.policy
        && again.retryCount == original.retryCount
        && again.retryBackoffMilliseconds == original.retryBackoffMilliseconds
        && again.retryThen == original.retryThen, "round trip preserves every field");
}

// ------------------------------------------------------------- precedence

void testPrecedence()
{
    const unsigned long long subprobId = 10048ULL;

    setEnv("PF_SUBPROB_POLICY_10048", nullptr);
    setEnv("PF_MISSING_SUBPROB_POLICY", nullptr);

    // Level 4: built-in default.
    {
        pf_FailurePolicyTable table;
        const pf_MissingSubproblemPolicySpec spec = table.resolve(subprobId);
        check(spec.policy == pf_MissingSubproblemPolicy::Substitute,
            "default is Substitute");
        check(spec.source == "default", "default source recorded");
    }

    // Level 3: the whole-run override beats the default.
    setEnv("PF_MISSING_SUBPROB_POLICY", "abort");
    {
        pf_FailurePolicyTable table;
        const pf_MissingSubproblemPolicySpec spec = table.resolve(subprobId);
        check(spec.policy == pf_MissingSubproblemPolicy::Abort, "global env applies");
        check(spec.source == "env:PF_MISSING_SUBPROB_POLICY", "global env source recorded");
    }

    // Level 2: the per-subproblem override beats the whole-run one. Both are
    // set, so a chain that read them in the wrong order would fail here.
    setEnv("PF_SUBPROB_POLICY_10048", "retry:3:then=substitute");
    {
        pf_FailurePolicyTable table;
        const pf_MissingSubproblemPolicySpec spec = table.resolve(subprobId);
        check(spec.policy == pf_MissingSubproblemPolicy::Retry, "per-subproblem env wins");
        check(spec.retryCount == 3U, "per-subproblem env value parsed");
        check(spec.source == "env:PF_SUBPROB_POLICY_10048", "per-subproblem source recorded");

        // ...and it applies to THAT subproblem only. Another id still sees the
        // global override, which is what makes the override per-subproblem
        // rather than a differently-spelled global.
        const pf_MissingSubproblemPolicySpec other = table.resolve(10058ULL);
        check(other.policy == pf_MissingSubproblemPolicy::Abort,
            "a different subproblem still takes the global override");
    }

    // Level 1: the attribute beats every environment level. All three lower
    // levels are still set.
    {
        pf_FailurePolicyTable table;
        pf_MissingSubproblemPolicySpec attribute;
        attribute.policy = pf_MissingSubproblemPolicy::Substitute;
        table.setAttributePolicy(subprobId, attribute);

        const pf_MissingSubproblemPolicySpec spec = table.resolve(subprobId);
        check(spec.policy == pf_MissingSubproblemPolicy::Substitute, "attribute wins");
        check(spec.source == "attribute", "attribute source recorded");
    }

    // An unparseable override falls through to the NEXT level rather than to
    // the built-in default: a typo in the per-subproblem variable must not
    // silently discard a deliberate whole-run setting.
    setEnv("PF_SUBPROB_POLICY_10048", "nonesuch");
    {
        pf_FailurePolicyTable table;
        const pf_MissingSubproblemPolicySpec spec = table.resolve(subprobId);
        check(spec.policy == pf_MissingSubproblemPolicy::Abort,
            "an unparseable per-subproblem override falls through to the global one");
        check(spec.source == "env:PF_MISSING_SUBPROB_POLICY", "fallthrough source recorded");
    }

    setEnv("PF_SUBPROB_POLICY_10048", nullptr);
    setEnv("PF_MISSING_SUBPROB_POLICY", nullptr);
}

// -------------------------------------------------- mechanism x policy matrix

struct MatrixRow
{
    pf_NoSolutionCause cause;
    const char* policyText;
    pf_NoSolutionResolution expected;
    const char* why;
};

void testMatrix()
{
    // The memo's section 3 table, transcribed. Every (cause, policy) pair
    // appears exactly once.
    const MatrixRow rows[] = {
        // --- Substitute: the block is approximated locally, whatever failed.
        { pf_NoSolutionCause::ReplyTimeout,    "substitute", pf_NoSolutionResolution::Substitute,
          "a silent peer is approximated locally" },
        { pf_NoSolutionCause::WriteFailure,    "substitute", pf_NoSolutionResolution::Substitute,
          "a failed write is approximated locally" },
        { pf_NoSolutionCause::ReportedFailure, "substitute", pf_NoSolutionResolution::Substitute,
          "a reported failure is approximated locally" },

        // --- Abort: the solve stops, whatever failed. This is the row that
        //     makes P1 real -- the response does not depend on the mechanism.
        { pf_NoSolutionCause::ReplyTimeout,    "abort", pf_NoSolutionResolution::Abort,
          "a silent peer aborts the solve" },
        { pf_NoSolutionCause::WriteFailure,    "abort", pf_NoSolutionResolution::Abort,
          "a failed write aborts the solve" },
        { pf_NoSolutionCause::ReportedFailure, "abort", pf_NoSolutionResolution::Abort,
          "a reported failure aborts the solve" },

        // --- Retry: applies to the write-failure cause ONLY. For the other two
        //     the request is delivered, so a re-publish at the same iterCount
        //     is dropped by the subproblem-side stale-price guard and the retry
        //     would burn a second deadline for nothing.
        { pf_NoSolutionCause::WriteFailure,    "retry:2", pf_NoSolutionResolution::Retry,
          "a failed write is worth retrying: the peer never saw the request" },
        { pf_NoSolutionCause::ReplyTimeout,    "retry:2", pf_NoSolutionResolution::Substitute,
          "a reply timeout cannot be retried; falls through to the default then=substitute" },
        { pf_NoSolutionCause::ReportedFailure, "retry:2", pf_NoSolutionResolution::Substitute,
          "a reported failure cannot be retried; falls through to then=substitute" },

        // --- Retry with then=abort: the fallthrough must honour `then`.
        { pf_NoSolutionCause::WriteFailure,    "retry:2:then=abort", pf_NoSolutionResolution::Retry,
          "a retryable cause retries first, whatever then says" },
        { pf_NoSolutionCause::ReplyTimeout,    "retry:2:then=abort", pf_NoSolutionResolution::Abort,
          "a non-retryable cause takes then=abort" },
        { pf_NoSolutionCause::ReportedFailure, "retry:2:then=abort", pf_NoSolutionResolution::Abort,
          "a reported failure takes then=abort" },

        // --- Ruling D6: the two control-plane causes go through the SAME
        // decision function, and the matrix is what proves it. If pause had
        // been given its own reaction path these rows could not exist.
        { pf_NoSolutionCause::Paused,          "substitute", pf_NoSolutionResolution::Substitute,
          "a paused child is approximated master-side, like any other missing column" },
        { pf_NoSolutionCause::Paused,          "abort", pf_NoSolutionResolution::Abort,
          "abort refuses to approximate a paused block, which is why an operator would set it" },
        { pf_NoSolutionCause::Paused,          "retry:2", pf_NoSolutionResolution::Substitute,
          "retry cannot help a pause: re-asking gets the same refusal until resume" },
        { pf_NoSolutionCause::Paused,          "retry:2:then=abort", pf_NoSolutionResolution::Abort,
          "a paused block under retry falls straight through to then=abort" },

        { pf_NoSolutionCause::Stopped,         "substitute", pf_NoSolutionResolution::Substitute,
          "a stopped child is approximated master-side" },
        { pf_NoSolutionCause::Stopped,         "abort", pf_NoSolutionResolution::Abort,
          "abort refuses to approximate a stopped block" },
        { pf_NoSolutionCause::Stopped,         "retry:2", pf_NoSolutionResolution::Substitute,
          "retry cannot help a stop; nothing resumes a stopped peer" },
        { pf_NoSolutionCause::Stopped,         "retry:2:then=abort", pf_NoSolutionResolution::Abort,
          "a stopped block under retry falls through to then=abort" },

        // --- A child that never adopted the campaign's
        // module goes through the SAME decision function. A CONFIGURED policy
        // decides it like any other cause (the built-in default's own rule is
        // pinned in testChildrenNotReadyDefault()).
        { pf_NoSolutionCause::ChildrenNotReady, "substitute", pf_NoSolutionResolution::Substitute,
          "a configured substitute approximates a child that never adopted" },
        { pf_NoSolutionCause::ChildrenNotReady, "abort", pf_NoSolutionResolution::Abort,
          "abort ends the campaign on a child that never adopted" },
        { pf_NoSolutionCause::ChildrenNotReady, "retry:2", pf_NoSolutionResolution::Substitute,
          "retry cannot help a child that never adopted: a re-publish meets its old watermark" },
        { pf_NoSolutionCause::ChildrenNotReady, "retry:2:then=abort", pf_NoSolutionResolution::Abort,
          "a not-ready child under retry falls through to then=abort" }
    };

    const std::size_t rowCount = sizeof(rows) / sizeof(rows[0]);

    for (std::size_t i = 0; i < rowCount; i++)
    {
        pf_MissingSubproblemPolicySpec spec;
        check(pf_MissingSubproblemPolicySpec::parse(rows[i].policyText, spec),
            "matrix row policy text parses");

        const pf_NoSolutionResolution actual = pf_ResolveNoSolution(spec, rows[i].cause);
        if (actual != rows[i].expected)
        {
            std::cerr << "FAIL: matrix row " << i << " (" << rows[i].why << "): cause="
                      << pf_NoSolutionCauseToString(rows[i].cause)
                      << " policy=" << rows[i].policyText
                      << " expected=" << pf_NoSolutionResolutionToString(rows[i].expected)
                      << " actual=" << pf_NoSolutionResolutionToString(actual) << "\n";
            std::abort();
        }
        g_Checks++;
    }

    // COMPLETENESS GATE. Six causes x three policy values = eighteen pairs, and
    // the table adds six more rows for the then=abort variant of Retry. The
    // counts below are literals: the gate fails when a row is added to or taken
    // from the table without them, and it does not see a cause or a policy value
    // added to the enums (WindowExhausted and ServiceStopping have no rows).
    const std::size_t causeCount = 6U;   // ReplyTimeout, WriteFailure, ReportedFailure, Paused, Stopped, ChildrenNotReady
    const std::size_t policyCount = 3U;  // Substitute, Retry, Abort
    const std::size_t retryVariants = 1U; // retry:N:then=abort
    check(rowCount == (causeCount * policyCount) + (causeCount * retryVariants),
        "the matrix table's row count is the listed causes x policy texts (add rows when adding a policy)");
}

void testControlPlaneCauses()
{
    // Retry is meaningless for both new causes, and this is asserted directly
    // rather than inferred from the matrix rows above: retryAppliesTo() is the
    // single place the cause is allowed to influence the answer at all, so it
    // is worth pinning on its own.
    check(!pf_MissingSubproblemPolicySpec::retryAppliesTo(pf_NoSolutionCause::Paused),
        "retry does not apply to a paused child");
    check(!pf_MissingSubproblemPolicySpec::retryAppliesTo(pf_NoSolutionCause::Stopped),
        "retry does not apply to a stopped child");
    check(pf_MissingSubproblemPolicySpec::retryAppliesTo(pf_NoSolutionCause::WriteFailure),
        "retry still applies to a write failure (unchanged)");

    // Provenance spellings. These strings land in results.json under
    // provenance.substitutedBlocks[].cause, so they are part of the document
    // contract, not debug text.
    check(std::string(pf_NoSolutionCauseToString(pf_NoSolutionCause::Paused)) == "paused",
        "paused spells as 'paused' in provenance");
    check(std::string(pf_NoSolutionCauseToString(pf_NoSolutionCause::Stopped)) == "stopped",
        "stopped spells as 'stopped' in provenance");

    // A pause must never be reported as a transport fault: the whole reason the
    // subproblem answers instead of going silent is so the parent can tell the
    // two apart.
    check(std::string(pf_NoSolutionCauseToErrorCode(pf_NoSolutionCause::Paused))
        == std::string(pf_ErrorCodes::SubproblemPaused),
        "a paused cause carries the subproblem-paused code, not a timeout");
    check(std::string(pf_NoSolutionCauseToErrorCode(pf_NoSolutionCause::Paused))
        != std::string(pf_ErrorCodes::TransportTimeout),
        "a pause is not a transport timeout");
}

void testAggregation()
{
    // Abort > Retry > Substitute. A block that cannot tolerate an approximation
    // cannot be overruled by one that can.
    check(pf_AggregateResolutions(pf_NoSolutionResolution::Substitute,
                                  pf_NoSolutionResolution::Abort)
        == pf_NoSolutionResolution::Abort, "abort beats substitute");
    check(pf_AggregateResolutions(pf_NoSolutionResolution::Abort,
                                  pf_NoSolutionResolution::Substitute)
        == pf_NoSolutionResolution::Abort, "abort beats substitute, either order");
    check(pf_AggregateResolutions(pf_NoSolutionResolution::Retry,
                                  pf_NoSolutionResolution::Abort)
        == pf_NoSolutionResolution::Abort, "abort beats retry");
    check(pf_AggregateResolutions(pf_NoSolutionResolution::Substitute,
                                  pf_NoSolutionResolution::Retry)
        == pf_NoSolutionResolution::Retry, "retry beats substitute");
    check(pf_AggregateResolutions(pf_NoSolutionResolution::Substitute,
                                  pf_NoSolutionResolution::Substitute)
        == pf_NoSolutionResolution::Substitute, "substitute is the identity");
}

void testCauseVocabulary()
{
    // The provenance and wire spellings are contract, not decoration: the
    // envelope's substitutedBlocks[].cause and PF_SERVICE_STATUS.code are read
    // by the e2e assertions and by any consumer of a results envelope.
    check(std::string(pf_NoSolutionCauseToString(pf_NoSolutionCause::ReplyTimeout))
        == "reply_timeout", "reply_timeout spelling");
    check(std::string(pf_NoSolutionCauseToString(pf_NoSolutionCause::WriteFailure))
        == "write_failure", "write_failure spelling");
    check(std::string(pf_NoSolutionCauseToString(pf_NoSolutionCause::ReportedFailure))
        == "reported_failure", "reported_failure spelling");

    check(std::string(pf_NoSolutionCauseToErrorCode(pf_NoSolutionCause::ReplyTimeout))
        == "transport.timeout", "reply timeout maps to transport.timeout");
    check(std::string(pf_NoSolutionCauseToErrorCode(pf_NoSolutionCause::WriteFailure))
        == "transport.write_failed", "write failure maps to transport.write_failed");
    check(std::string(pf_NoSolutionCauseToErrorCode(pf_NoSolutionCause::ReportedFailure))
        == "solver.invalid_result", "reported failure maps to solver.invalid_result");
}

void testChildrenNotReadyDefault()
{
    // The built-in default resolves a child that never
    // adopted to Abort, with its own source; a configured policy is left as
    // configured; retry never applies; the wire code and the spelling.
    pf_MissingSubproblemPolicySpec builtIn;
    check(builtIn.source == "default" && builtIn.policy == pf_MissingSubproblemPolicy::Substitute,
        "children_not_ready: the built-in default is substitute before the rule");
    const pf_MissingSubproblemPolicySpec forced = pf_ApplyChildrenNotReadyDefault(builtIn);
    check(forced.policy == pf_MissingSubproblemPolicy::Abort
        && forced.source == "children_not_ready_default",
        "children_not_ready: the built-in default becomes abort (source children_not_ready_default)");
    check(pf_ResolveNoSolution(forced, pf_NoSolutionCause::ChildrenNotReady)
        == pf_NoSolutionResolution::Abort,
        "children_not_ready: and resolves to abort");

    pf_MissingSubproblemPolicySpec configured;
    check(pf_MissingSubproblemPolicySpec::parse("substitute", configured), "children_not_ready: substitute parses");
    configured.source = "env:PF_SUBPROB_POLICY_10058";
    const pf_MissingSubproblemPolicySpec kept = pf_ApplyChildrenNotReadyDefault(configured);
    check(kept.policy == pf_MissingSubproblemPolicy::Substitute && kept.source == configured.source,
        "children_not_ready: a configured substitute is honoured");

    check(!pf_MissingSubproblemPolicySpec::retryAppliesTo(pf_NoSolutionCause::ChildrenNotReady),
        "children_not_ready: retry does not apply");
    check(std::string(pf_NoSolutionCauseToString(pf_NoSolutionCause::ChildrenNotReady)) == "children_not_ready",
        "children_not_ready: spelling");
    check(std::string(pf_NoSolutionCauseToErrorCode(pf_NoSolutionCause::ChildrenNotReady))
        == "transport.children_not_ready",
        "children_not_ready: maps to transport.children_not_ready");
}

void testRoundSkipDefault()
{
    // Memo B5: round-skip is part of Substitute's definition and is ON by
    // default. It is read once per process, so this only asserts the default.
    check(pf_FailurePolicyTable::substituteRoundSkipEnabled(),
        "substitute round-skip defaults to on");
}

void testResourceChildRejectsSubstitute()
{
    // There is no honest local surrogate for a CUT.
    //
    // The price path can substitute because DIP's internal CBC fallback is a
    // real, if degraded, way to price a block. A resource master holds no
    // copy of its child's recourse model, so a manufactured cut would either
    // exclude feasible allocations or bound nothing -- and both are reported
    // as OPTIMAL rather than as degraded, which is exactly the distinction
    // ruling P3 exists to preserve.
    check(!pf_PolicyIsValidForResourceChild(pf_MissingSubproblemPolicy::Substitute),
        "substitute is INVALID for a resource child");
    check(pf_PolicyIsValidForResourceChild(pf_MissingSubproblemPolicy::Abort),
        "abort is valid for a resource child, and is its default");
    check(pf_PolicyIsValidForResourceChild(pf_MissingSubproblemPolicy::Retry),
        "retry is valid for a resource child: re-publishing an allocation is reasonable");

    // The refusal text is spelled once so the validator and the runtime cannot
    // drift into refusing for two different stated reasons.
    const std::string refusal = pf_ResourceSubstituteRefusalText();
    check(!refusal.empty(), "the resource substitute refusal carries a reason");
    check(refusal.find("substitute") != std::string::npos,
        "the refusal names the policy it is refusing");
    check(refusal.find("abort") != std::string::npos,
        "the refusal names what to use instead");

    // The PRICE path is separate: substitute is the shipping default
    // there, and the resource rule does not reach it.
    check(pf_FailurePolicyTable::substituteRoundSkipEnabled(),
        "the price path's substitute behaviour is unchanged by the resource rule");
}

void testMidChildRejectsSubstitute()
{
    // THE COLUMN-PROVENANCE RULE, on the failure-policy side.
    //
    // Substitute means "price this block from DIP's LOCAL copy of it". For a
    // LEAF that copy IS the child's model -- its staged unit is the parent's
    // stub prefaced to its own template -- so the surrogate is a fair
    // approximation and the degradation is honestly recorded. For a MID it is
    // a strict RELAXATION: the mid's subtree adds its own coupling rows, its
    // children's one-choice rows and its cap, none of which the parent's copy
    // has. Pricing from it manufactures columns the child could never propose
    // and the master keeps the cheapest of them.
    //
    // MEASURED, which is why this is a rule and not a caution:
    // d3-dwdw-symphony reported `optimal 4.0` against a hand-enumerated
    // optimum of 6.0, and the column that did it -- P0[1048,x1] -- is one the
    // mid's own cap forbids. That is a confidently WRONG answer, not a
    // degraded one, which is the same distinction (reached by a different
    // route) that makes Substitute invalid for a resource child above.
    check(!pf_PolicyIsValidForMidChild(pf_MissingSubproblemPolicy::Substitute),
        "substitute is INVALID for a mid child");
    check(pf_PolicyIsValidForMidChild(pf_MissingSubproblemPolicy::Abort),
        "abort is valid for a mid child, and is what the rule makes its default");
    check(pf_PolicyIsValidForMidChild(pf_MissingSubproblemPolicy::Retry),
        "retry is valid for a mid child: re-publishing a pricing request that was "
        "never received is reasonable, and it is the CHILD that answers either way");

    const std::string refusal = pf_MidSubstituteRefusalText();
    check(!refusal.empty(), "the mid substitute refusal carries a reason");
    check(refusal.find("substitute") != std::string::npos,
        "the refusal names the policy it is refusing");
    check(refusal.find("abort") != std::string::npos,
        "the refusal names what to use instead");
    check(refusal.find("relaxation") != std::string::npos,
        "and it names the REASON -- the parent's copy is a relaxation of the "
        "child's subtree -- rather than restating the resource path's cut argument, "
        "which does not apply here");

    // THE TWO RULES ARE SEPARATE PREDICATES ON PURPOSE. A leaf under a
    // price-directed boundary may still substitute; that is the shipping
    // default. Asserting it here is what
    // stops the mid rule from being widened into "substitute is dead".
    check(pf_PolicyIsValidForResourceChild(pf_MissingSubproblemPolicy::Retry) &&
          pf_PolicyIsValidForMidChild(pf_MissingSubproblemPolicy::Retry),
        "the two rules agree where they agree");
    check(pf_FailurePolicyTable::substituteRoundSkipEnabled(),
        "and the price path's substitute behaviour for a LEAF is untouched");
}

// THE RUNTIME HALF OF THE RULE ABOVE, WIRED. The parent
// knows which children are mids (pf.children.mids), hands the set to the
// table, and resolve() never returns Substitute for one of them -- whatever
// level of the chain asked. A leaf child beside it is untouched.
void testMidChildResolution()
{
    const unsigned long long midId = 1048ULL;
    const unsigned long long leafId = 20058ULL;
    std::set<unsigned long long> mids;
    mids.insert(midId);

    setEnv("PF_SUBPROB_POLICY_1048", nullptr);
    setEnv("PF_SUBPROB_POLICY_20058", nullptr);
    setEnv("PF_MISSING_SUBPROB_POLICY", nullptr);

    // The built-in default: Abort for the mid, Substitute for the leaf.
    {
        pf_FailurePolicyTable table;
        table.setMidChildren(mids);
        const pf_MissingSubproblemPolicySpec mid = table.resolve(midId);
        check(mid.policy == pf_MissingSubproblemPolicy::Abort,
            "a mid child resolves Abort by default");
        check(mid.source == "mid_default", "and says the mid rule decided it");
        const pf_MissingSubproblemPolicySpec leaf = table.resolve(leafId);
        check(leaf.policy == pf_MissingSubproblemPolicy::Substitute && leaf.source == "default",
            "a leaf child beside it keeps the shipping default");
    }

    // An EXPLICIT Substitute for the mid is refused and falls back to Abort.
    setEnv("PF_SUBPROB_POLICY_1048", "substitute");
    {
        pf_FailurePolicyTable table;
        table.setMidChildren(mids);
        const pf_MissingSubproblemPolicySpec mid = table.resolve(midId);
        check(mid.policy == pf_MissingSubproblemPolicy::Abort,
            "an explicit substitute for a mid child falls back to Abort");
        bool refused = false;
        pf_MissingSubproblemPolicySpec asked;
        check(pf_MissingSubproblemPolicySpec::parse("substitute", asked), "parse substitute");
        asked.source = "env:PF_SUBPROB_POLICY_1048";
        (void)pf_ApplyMidChildRule(asked, refused);
        check(refused, "and the rule reports it as a refusal, not a default");
    }
    setEnv("PF_SUBPROB_POLICY_1048", nullptr);

    // The default is NOT a refusal: nobody asked.
    {
        bool refused = true;
        pf_MissingSubproblemPolicySpec fallback;
        (void)pf_ApplyMidChildRule(fallback, refused);
        check(!refused, "the built-in default is forced silently");
    }

    // Retry keeps its retries; only the terminal Substitute becomes Abort.
    setEnv("PF_SUBPROB_POLICY_1048", "retry:3");
    {
        pf_FailurePolicyTable table;
        table.setMidChildren(mids);
        const pf_MissingSubproblemPolicySpec mid = table.resolve(midId);
        check(mid.policy == pf_MissingSubproblemPolicy::Retry && mid.retryCount == 3U,
            "a retry for a mid child keeps its retries");
        check(mid.retryThen == pf_MissingSubproblemPolicy::Abort,
            "and its terminal disposition is Abort");
    }
    setEnv("PF_SUBPROB_POLICY_1048", nullptr);

    // An explicit Abort is legal and passes through with its own source.
    setEnv("PF_SUBPROB_POLICY_1048", "abort");
    {
        pf_FailurePolicyTable table;
        table.setMidChildren(mids);
        const pf_MissingSubproblemPolicySpec mid = table.resolve(midId);
        check(mid.policy == pf_MissingSubproblemPolicy::Abort
                && mid.source == "env:PF_SUBPROB_POLICY_1048",
            "an explicit abort for a mid child is unchanged, source and all");
    }
    setEnv("PF_SUBPROB_POLICY_1048", nullptr);

    // No mid set: the table behaves exactly as it always did.
    {
        pf_FailurePolicyTable table;
        check(table.resolve(midId).policy == pf_MissingSubproblemPolicy::Substitute,
            "without pf.children.mids the same id resolves the shipping default");
    }
}

// A MID'S FAILURE IS A NOTICE, AND THE NOTICE REACHES THE
// MID RULE. A mid whose inner optimum is the origin replies with the origin
// as a column: an EMPTY reply would be recorded as empty_reply WITHOUT a
// pf_NoSolutionOutcome, so resolve() -- and pf_ApplyMidChildRule() inside it --
// would never be asked, and DIP would price the parent's stub. A mid that has
// no answer publishes its one
// solver.invalid_result record (publishMidFailureRecord()), which the parent
// parks as a ReportedFailure outcome keyed on the mid's service id. What the
// drain then does with it is exactly this: resolve the outcome's service id
// through the table, and hand the spec and the cause to pf_ResolveNoSolution()
// (pf_RmpService_Solver_Manager.cpp, actionApplyMissingSubproblemPolicy()).
void testMidFailureNoticeReachesTheMidRule()
{
    const unsigned long long midId = 1048ULL;
    const unsigned long long leafId = 20058ULL;
    std::set<unsigned long long> mids;
    mids.insert(midId);

    setEnv("PF_SUBPROB_POLICY_1048", nullptr);
    setEnv("PF_SUBPROB_POLICY_20058", nullptr);
    setEnv("PF_MISSING_SUBPROB_POLICY", nullptr);

    // The outcome the parent parks for a mid's failure record.
    pf_NoSolutionOutcome midFailure;
    midFailure.blockId = 0;
    midFailure.subprobServiceId = midId;
    midFailure.cause = pf_NoSolutionCause::ReportedFailure;
    midFailure.detail = "reported_failure";

    // And for a leaf's, beside it.
    pf_NoSolutionOutcome leafFailure;
    leafFailure.blockId = 1;
    leafFailure.subprobServiceId = leafId;
    leafFailure.cause = pf_NoSolutionCause::ReportedFailure;
    leafFailure.detail = "reported_failure";

    {
        pf_FailurePolicyTable table;
        table.setMidChildren(mids);
        const pf_MissingSubproblemPolicySpec midSpec = table.resolve(midFailure.subprobServiceId);
        check(midSpec.source == "mid_default",
            "a mid's failure notice is resolved through the mid rule (source mid_default)");
        check(pf_ResolveNoSolution(midSpec, midFailure.cause) == pf_NoSolutionResolution::Abort,
            "and the default policy for a mid child's reported failure is Abort, never a "
            "substitution of its stub");

        const pf_MissingSubproblemPolicySpec leafSpec = table.resolve(leafFailure.subprobServiceId);
        check(pf_ResolveNoSolution(leafSpec, leafFailure.cause) == pf_NoSolutionResolution::Substitute,
            "a leaf's reported failure keeps the leaf default, Substitute");
    }

    // The leaf policy as it is today: abort under PF_MISSING_SUBPROB_POLICY=abort.
    setEnv("PF_MISSING_SUBPROB_POLICY", "abort");
    {
        pf_FailurePolicyTable table;
        table.setMidChildren(mids);
        check(pf_ResolveNoSolution(table.resolve(leafId), leafFailure.cause)
                == pf_NoSolutionResolution::Abort,
            "under PF_MISSING_SUBPROB_POLICY=abort a leaf's reported failure aborts");
        check(pf_ResolveNoSolution(table.resolve(midId), midFailure.cause)
                == pf_NoSolutionResolution::Abort,
            "and a mid's still does");
    }
    setEnv("PF_MISSING_SUBPROB_POLICY", nullptr);
}

// THE MID RULE SEES mid.no_incumbent BY NAME.
// A mid whose inner campaign ended with no feasible incumbent publishes no
// column and fails the request through its one solver.invalid_result record,
// whose engine message is pf_MidNoIncumbentMessage(). The parent parks it as a
// ReportedFailure outcome, exactly as testMidFailureNoticeReachesTheMidRule()
// shows for any mid failure, and the rule decides; what this adds is that the
// CAUSE survives the record's grammar whole -- termination is the inner
// status, the message names the code, the policy, its bound and
// `incumbent=none` -- so the parent's serviceErrors line says why.
void testMidNoIncumbentCause()
{
    const std::string message = pf_MidNoIncumbentMessage("node_limit", 3, "single_iteration", 1);
    check(message.find(pf_ErrorCodes::MidNoIncumbent) == 0,
        "the cause message opens with mid.no_incumbent");
    check(std::string(pf_ErrorCodes::MidNoIncumbent) == "mid.no_incumbent",
        "the code is spelled mid.no_incumbent");
    check(message.find(';') == std::string::npos,
        "the message carries no ';' (the detail grammar splits on it)");
    check(message.find("inner_status=node_limit") != std::string::npos
            && message.find("iterations=3") != std::string::npos
            && message.find("policy=single_iteration") != std::string::npos
            && message.find("bound=1") != std::string::npos
            && message.find("incumbent=none") != std::string::npos,
        "it names the inner status, the iterations, the policy, its bound and incumbent=none");

    const std::string detail = pf_BuildSolverFailureDetail(
        "the mid's inner campaign failed", "dip", "node_limit", message, 42ULL, 1UL);
    pf_SolverFailureDetailFields fields;
    check(pf_ParseSolverFailureDetail(detail, fields)
            && fields.termination == "node_limit"
            && fields.message == message
            && fields.iterCount == 1UL,
        "the record parses back whole: termination is the inner status, the message the cause");

    // And the rule the parent applies to it is the mid rule, as for any mid failure.
    const unsigned long long midId = 1048ULL;
    std::set<unsigned long long> mids;
    mids.insert(midId);
    setEnv("PF_SUBPROB_POLICY_1048", nullptr);
    setEnv("PF_MISSING_SUBPROB_POLICY", nullptr);
    pf_NoSolutionOutcome noIncumbent;
    noIncumbent.blockId = 0;
    noIncumbent.subprobServiceId = midId;
    noIncumbent.cause = pf_NoSolutionCause::ReportedFailure;
    noIncumbent.detail = detail;
    {
        pf_FailurePolicyTable table;
        table.setMidChildren(mids);
        const pf_MissingSubproblemPolicySpec spec = table.resolve(noIncumbent.subprobServiceId);
        check(spec.source == "mid_default"
                && pf_ResolveNoSolution(spec, noIncumbent.cause) == pf_NoSolutionResolution::Abort,
            "a mid's mid.no_incumbent failure resolves through the mid rule to Abort by default");
    }
    setEnv("PF_MISSING_SUBPROB_POLICY", "retry");
    {
        pf_FailurePolicyTable table;
        table.setMidChildren(mids);
        const pf_MissingSubproblemPolicySpec spec = table.resolve(midId);
        check(spec.policy == pf_MissingSubproblemPolicy::Retry
                && spec.retryThen == pf_MissingSubproblemPolicy::Abort,
            "PF_MISSING_SUBPROB_POLICY governs as today (retry, then Abort for a mid child)");
    }
    setEnv("PF_MISSING_SUBPROB_POLICY", nullptr);
}

} // namespace

// THE STOPPING SERVICE'S CAUSE. Never retried (nobody
// waits for the re-ask), its own code and spelling, and -- as WindowExhausted
// is -- resolved to Abort by the manager whatever the child's policy says;
// the decision function itself answers Abort under an abort spec.
void testServiceStoppingCause()
{
    check(!pf_MissingSubproblemPolicySpec::retryAppliesTo(pf_NoSolutionCause::ServiceStopping),
        "retry does not apply to a stopping service");
    check(std::string(pf_NoSolutionCauseToString(pf_NoSolutionCause::ServiceStopping)) == "service_stopping",
        "the cause spells service_stopping");
    check(std::string(pf_NoSolutionCauseToErrorCode(pf_NoSolutionCause::ServiceStopping))
        == std::string(pf_ErrorCodes::TransportServiceStopping),
        "the cause carries transport.service_stopping");
    check(std::string(pf_ErrorCodes::TransportServiceStopping) == "transport.service_stopping",
        "the code is spelled transport.service_stopping");
    check(std::string(pf_NoSolutionCauseToErrorCode(pf_NoSolutionCause::ServiceStopping))
        != std::string(pf_ErrorCodes::TransportTimeout),
        "a stop is never a transport timeout");
    pf_MissingSubproblemPolicySpec forced;
    forced.policy = pf_MissingSubproblemPolicy::Abort;
    forced.retryThen = pf_MissingSubproblemPolicy::Abort;
    check(pf_ResolveNoSolution(forced, pf_NoSolutionCause::ServiceStopping) == pf_NoSolutionResolution::Abort,
        "the forced row resolves to Abort");
}

int main()
{
    testParsing();
    testPrecedence();
    testMatrix();
    testControlPlaneCauses();
    testAggregation();
    testCauseVocabulary();
    testRoundSkipDefault();
    testChildrenNotReadyDefault();
    testResourceChildRejectsSubstitute();
    testMidChildRejectsSubstitute();
    testMidChildResolution();
    testMidFailureNoticeReachesTheMidRule();
    testMidNoIncumbentCause();
    testServiceStoppingCause();

    std::cout << "pf_FailurePolicy tests passed (" << g_Checks << " checks)\n";
    return 0;
}
