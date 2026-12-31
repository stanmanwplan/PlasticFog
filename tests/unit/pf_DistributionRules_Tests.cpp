//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_DistributionRules_Tests.cpp -- RULES OF THE DISTRIBUTOR'S ANSWERS (pf_DistributionRules.h), held on the functions
// the OverallProblem service and the client call.
//
//   pf_DistributionRules_Tests nack_category   a refusal is published under the category its code names
//   pf_DistributionRules_Tests nack_written    an abandoned update says how many modules were already written
//   pf_DistributionRules_Tests scope_met       an update is distributed only when its scope's modules are the graph's

#include "pf_DistributionRules.h"

#include <iostream>
#include <set>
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

void caseNackCategory()
{
    check(std::string(pf_NackCategoryOf("transport.write_failed")) == "transport", "a module that could not be written is a transport refusal");
    check(std::string(pf_NackCategoryOf("transport.module_unmatched")) == "transport",
          "a module no reader matched is a transport refusal too: the category is the code's own");
    check(std::string(pf_NackCategoryOf("validation.invalid_data")) == "validation", "a malformed sample is a validation refusal");
    check(std::string(pf_NackCategoryOf("transportation")) == "validation" && std::string(pf_NackCategoryOf("")) == "validation",
          "a code that only resembles the word, or none, is not a transport code");
}

void caseNackWritten()
{
    const std::string abandoned = "overall_problem_id=7; module=subprob_module; module_id=31; service_id=10048; return_code=1; "
                                  "the module could not be written, so the distribution was abandoned; written=2";
    check(pf_NackWrittenCount(abandoned) == 2UL, "a refusal's detail says two modules had been written before it");
    check(pf_NackWrittenCount("overall_problem_id=7; reason=malformed") == 0UL, "a refusal that says nothing of it wrote none");
    check(pf_NackWrittenCount("overwritten=9; written=0") == 0UL, "a longer word that ends in the field's letters is not the field");
    const std::string none = pf_UpdateRefusalSentence(0UL);
    const std::string some = pf_UpdateRefusalSentence(pf_NackWrittenCount(abandoned));
    std::cout << "      " << some.substr(0U, some.find('\n')) << "\n";
    check(none.find("it was not") != std::string::npos && none.find("delivered") != std::string::npos,
          "an update refused before any module was written is said not delivered");
    check(some.find("INCOMPLETE") != std::string::npos && some.find("2 of its module(s)") != std::string::npos
              && some.find("not\n       delivered") == std::string::npos,
          "an update abandoned after two modules were written is said INCOMPLETE, never \"not delivered\"");
}

void caseScopeMet()
{
    std::set<unsigned long long> scope;
    scope.insert(11ULL);
    scope.insert(12ULL);
    std::set<unsigned long long> met;
    met.insert(11ULL);
    check(pf_ScopeModuleNotMet(scope, met) == 12ULL, "a scope naming a module the graph's walk did not meet names it");
    met.insert(12ULL);
    check(pf_ScopeModuleNotMet(scope, met) == 0ULL, "a scope whose every module was met is distributed");
    check(pf_ScopeModuleNotMet(std::set<unsigned long long>(), met) == 0ULL, "an empty scope names nothing");
}

}   // namespace

int main(int argc, char** argv)
{
    const std::string which = (argc > 1) ? argv[1] : "";
    if (which == "nack_category") caseNackCategory();
    else if (which == "nack_written") caseNackWritten();
    else if (which == "scope_met") caseScopeMet();
    else
    {
        std::cout << "usage: pf_DistributionRules_Tests nack_category|nack_written|scope_met\n";
        return 2;
    }
    std::cout << g_Checks << " checks, " << g_Failures << " failed\n";
    return g_Failures == 0 ? 0 : 1;
}
