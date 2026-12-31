//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_MonolithIdentifierCollision_Tests -- a generated name that an authored name already uses is refused rather than
// merging two variables: an authored s20_p in [0, 2] and a private p in [0, 2] with p >= 1, min s20_p (independent
// optimum 0 at (0, 1)), refused; a shared interface p stays one variable. Compiled and run by pf_MonolithCaseRunner.py.
#include "pf_MonolithAssembler.h"
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

static void pf_require(bool pf_ok, const std::string& pf_message)
{
    if (!pf_ok) { std::cerr << pf_message << '\n'; std::exit(1); }
}

static pf_StagingPlan::pf_StagingUnit pf_root(const std::string& pf_name, int pf_shift)
{
    pf_StagingPlan::pf_StagingUnit pf_result;
    pf_result.role = pf_StagingPlan::NodeRole::RootMaster;
    pf_result.serviceId = 10;
    pf_result.entryBytes = "var " + pf_name + " real >= 0 <= 2;\nminimize cost: " +
                           pf_name + " + " + std::to_string(pf_shift) + ";\n";
    return pf_result;
}

static pf_StagingPlan::pf_StagingUnit pf_mid(unsigned long long pf_id, const std::string& pf_extra = "")
{
    pf_StagingPlan::pf_StagingUnit pf_result;
    pf_result.role = pf_StagingPlan::NodeRole::MidMasterHalf;
    pf_result.serviceId = pf_id;
    pf_result.parentRmpServiceId = 10;
    pf_result.level = 1;
    pf_result.entryBytes = pf_extra +
        "var p real >= 0 <= 2;\nsubto rmp_need: p >= 1;\nminimize cost: 0*p;\n";
    return pf_result;
}

int main()
{
    pf_ProblemDefinition pf_problem;
    pf_problem.problemId = "p02_identifier_collision";
    for (int pf_shift : {0, 7})
    {
        const auto pf_parent = pf_root("s20_p", pf_shift);
        const auto pf_child = pf_mid(20, "var s20_p real >= 0 <= 2;\n");
        for (bool pf_reverse : {false, true})
        {
            const auto pf_model = pf_MonolithAssembler::assemble(
                pf_reverse ? std::vector<pf_StagingPlan::pf_StagingUnit>{pf_child,pf_parent}
                           : std::vector<pf_StagingPlan::pf_StagingUnit>{pf_parent,pf_child}, pf_problem);
            pf_require(!pf_model.ok,
                       "expected_ok=0 actual_ok=1 independent_optimum=" + std::to_string(pf_shift) +
                       " merged_optimum=" + std::to_string(pf_shift+1));
            pf_require(pf_model.zimplText.empty() && pf_model.refusals.size() == 1 &&
                       pf_model.refusals[0].code == "monolith.unsupported_shape" &&
                       pf_model.refusals[0].message.find("collides") != std::string::npos,
                       "expected_refusal=monolith.unsupported_shape actual_refusal=missing_or_other");
        }
        const auto pf_shared = pf_MonolithAssembler::assemble({pf_root("p",pf_shift),pf_mid(20)},pf_problem);
        pf_require(pf_shared.ok && pf_shared.zimplText.find("subto s20_rmp_need: p >= 1;") != std::string::npos,
                   "expected_shared_variable_ok=1");
        const auto pf_siblings = pf_MonolithAssembler::assemble({pf_root("a",pf_shift),pf_mid(20),pf_mid(30)},pf_problem);
        pf_require(pf_siblings.ok &&
                   pf_siblings.zimplText.find("var s20_p real >= 0 <= 2;") != std::string::npos &&
                   pf_siblings.zimplText.find("var s30_p real >= 0 <= 2;") != std::string::npos,
                   "expected_private_sibling_columns=2");
    }
    std::cout << "identifier_collision ok=0 code=monolith.unsupported_shape original_optima=0,7 shared_optima=1,8 sibling_columns=2\n";
}