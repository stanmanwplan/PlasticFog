//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// The resource-child policy gate.
//
// The gate is pf_ApplyResourceChildRule() (pf_FailurePolicy.h), which
// pf_RmpService_Solver_Manager::buildBendersConfig() applies to every resource
// child's resolved spec. It tests BOTH fields of the spec, its head policy and
// its terminal disposition, and forces a spec that fails it field by field.
//
// WHAT THIS FILE CHECKS, on that function. A spec parsed from `abort` -- the
// policy the resource path's own refusal text tells an operator to use --
// passes the gate: pf_MissingSubproblemPolicySpec::parse() carries a non-Retry
// head into retryThen, so `abort` is not read as a request for Substitute. A
// spec parsed from `retry:3`, legal for a resource child (pf_FailurePolicy.h),
// keeps its policy and its retry count through the gate's forcing, which puts
// Abort in the terminal slot alone. `substitute` is still refused (the control).

#include "pf_FailurePolicy.h"

#include <iostream>
#include <string>

namespace
{

int g_Checks = 0;
int g_Failures = 0;

void check(bool condition, const std::string& what)
{
    g_Checks++;
    if (!condition)
    {
        g_Failures++;
        std::cout << "FAIL  " << what << "\n";
    }
    else
    {
        std::cout << "ok    " << what << "\n";
    }
}

const char* policyName(pf_MissingSubproblemPolicy policy)
{
    switch (policy)
    {
    case pf_MissingSubproblemPolicy::Substitute: return "Substitute";
    case pf_MissingSubproblemPolicy::Abort:      return "Abort";
    case pf_MissingSubproblemPolicy::Retry:      return "Retry";
    }
    return "?";
}

void reportSpec(const char* text, const pf_MissingSubproblemPolicySpec& spec)
{
    std::cout << "      parsed \"" << text << "\": policy=" << policyName(spec.policy)
              << " retryThen=" << policyName(spec.retryThen)
              << " retryCount=" << spec.retryCount << "\n";
}

//---------------------------------------------------------------------------
// `abort` is the policy the resource path's own refusal text names.
// A spec that parsed it must not be accused of requesting Substitute.
//---------------------------------------------------------------------------
void testAbortSurvivesTheResourceChildGate()
{
    pf_MissingSubproblemPolicySpec spec;
    check(pf_MissingSubproblemPolicySpec::parse("abort", spec),
          "the string \"abort\" parses");
    reportSpec("abort", spec);

    check(spec.policy == pf_MissingSubproblemPolicy::Abort,
          "\"abort\" resolves its head policy to Abort");

    bool forcedHere = true;
    const pf_MissingSubproblemPolicySpec ruled = pf_ApplyResourceChildRule(spec, forcedHere);
    check(!forcedHere,
          "(a) a spec parsed from \"abort\" PASSES the resource-child "
          "policy gate: the operator is not told they requested an invalid policy");
    check(ruled.policy == pf_MissingSubproblemPolicy::Abort && ruled.source == spec.source,
          "(a) and the gate returns it as it came");
}

//---------------------------------------------------------------------------
// `retry:3` is documented legal for a resource child
// (pf_FailurePolicy.h). The gate keeps the configured retry and forces
// only the terminal disposition.
//---------------------------------------------------------------------------
void testRetryIsNotDiscardedForAResourceChild()
{
    pf_MissingSubproblemPolicySpec spec;
    check(pf_MissingSubproblemPolicySpec::parse("retry:3", spec),
          "the string \"retry:3\" parses");
    reportSpec("retry:3", spec);

    check(spec.policy == pf_MissingSubproblemPolicy::Retry,
          "\"retry:3\" resolves its head policy to Retry");
    check(spec.retryCount == 3U,
          "\"retry:3\" resolves its retry count to 3");

    // THE ASSERTION IS ON THE FORCING, not on the gate. Asserting that the
    // gate passes the spec unforced would require parse("retry:3").retryThen
    // to be Abort. That conflicts with
    // the invariant testParsing() of tests/unit/pf_FailurePolicy_Tests.cpp
    // holds,
    //
    //     check(spec.retryThen == pf_MissingSubproblemPolicy::Substitute,
    //           "retry default then");
    //
    // asserted of parse("  retry  "). A bare `retry` and `retry:3` differ only
    // in an explicit count, so no implementation gives them different terminal
    // policies and no product change satisfies both. Substitute is also the
    // PRICE path's documented terminal default, and moving it would abort
    // campaigns that degrade.
    //
    // What is asserted below: the operator's
    // configured retries must SURVIVE the gate rather than be discarded with
    // it -- with `=retry:3`, the resolved policy at the child is Retry.
    bool forcedHere = false;
    const pf_MissingSubproblemPolicySpec forced = pf_ApplyResourceChildRule(spec, forcedHere);
    reportSpec("retry:3 (after the resource-child gate)", forced);
    check(forcedHere,
          "(b) the gate forces the spec: its terminal disposition is the price path's Substitute");

    check(forced.policy == pf_MissingSubproblemPolicy::Retry,
          "(b) the resource-child gate leaves a configured Retry in "
          "place -- Retry is legal for a resource child (pf_FailurePolicy.h) "
          "and must not be replaced wholesale by Abort");
    check(forced.retryCount == 3U,
          "(b) and the configured retry count of 3 survives, so a "
          "WriteFailure the operator asked to have re-published is not aborted "
          "on its first occurrence");
    check(pf_PolicyIsValidForResourceChild(forced.retryThen),
          "(b) only the terminal disposition -- the field that really "
          "was invalid for a resource child -- is forced");
}

//---------------------------------------------------------------------------
// The control. `substitute` genuinely IS invalid for a resource child
// so the gate must keep rejecting it. A repair that simply widened
// pf_PolicyIsValidForResourceChild would pass the two cases above and fail
// this one.
//---------------------------------------------------------------------------
void testSubstituteIsStillRefused()
{
    pf_MissingSubproblemPolicySpec spec;
    check(pf_MissingSubproblemPolicySpec::parse("substitute", spec),
          "control: the string \"substitute\" parses");
    reportSpec("substitute", spec);

    bool forcedHere = false;
    const pf_MissingSubproblemPolicySpec forced = pf_ApplyResourceChildRule(spec, forcedHere);
    check(forcedHere,
          "control: a spec parsed from \"substitute\" is still REFUSED by the "
          "resource-child gate");

    reportSpec("substitute (after the resource-child gate)", forced);
    check(forced.policy == pf_MissingSubproblemPolicy::Abort,
          "control: and a requested Substitute IS replaced by Abort -- the "
          "field-by-field forcing above must not have widened what survives");
}

} // namespace

int main()
{
    std::cout << "bh2u_FailurePolicy_Red test: abort and retry:3 pass the "
                 "resource-child policy gate\n";

    testAbortSurvivesTheResourceChildGate();
    testRetryIsNotDiscardedForAResourceChild();
    testSubstituteIsStillRefused();

    std::cout << g_Checks << " checks, " << g_Failures << " failures\n";
    if (g_Failures != 0)
    {
        std::cout << "bh2u_FailurePolicy_Red: RED (the finding reproduces)\n";
        return 1;
    }
    std::cout << "bh2u_FailurePolicy_Red: GREEN (the finding does not reproduce)\n";
    return 0;
}
