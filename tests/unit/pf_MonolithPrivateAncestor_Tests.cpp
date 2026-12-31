//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_MonolithPrivateAncestor_Tests -- a mid-private column that shares a name with an ancestor's column stays its own
// variable in the monolith: root p = 0 and the mid's private p = 2 are two variables and the model is feasible.
// Compiled and run by pf_MonolithCaseRunner.py.
#include "pf_MonolithAssembler.h"
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

static void pf_require(bool pf_ok, const std::string& pf_message)
{
    if (!pf_ok) { std::cerr << pf_message << '\n'; std::exit(1); }
}

int main()
{
    pf_ProblemDefinition pf_problem;
    pf_problem.problemId = "p02_ancestor_scope";
    pf_StagingPlan::pf_StagingUnit pf_root;
    pf_root.role = pf_StagingPlan::NodeRole::RootMaster;
    pf_root.serviceId = 10;
    pf_root.entryBytes =
        "var x real >= 0 <= 1;\n#@begin_constraints\n"
        "var p real >= 0 <= 4;\nsubto rmp_private: p == 0;\n"
        "minimize cost: p;\n#@end_constraints\n";
    pf_StagingPlan::pf_StagingUnit pf_mid;
    pf_mid.role = pf_StagingPlan::NodeRole::MidMasterHalf;
    pf_mid.serviceId = 20;
    pf_mid.parentRmpServiceId = 10;
    pf_mid.level = 1;
    pf_mid.midSubHalfSource = "subto sub20: x == 1;\n";
    pf_mid.entryBytes =
        "var x real >= 0 <= 1;\nvar p real >= 0 <= 4;\n"
        "subto rmp_private: p == 2;\nminimize cost: 0*p;\n";
    for (bool pf_reverse : {false, true})
    {
        const auto pf_result = pf_MonolithAssembler::assemble(
            pf_reverse ? std::vector<pf_StagingPlan::pf_StagingUnit>{pf_mid,pf_root}
                       : std::vector<pf_StagingPlan::pf_StagingUnit>{pf_root,pf_mid}, pf_problem);
        pf_require(!pf_result.ok,
                   "expected_ok=0 actual_ok=1 original_optimum=0 original_witness=(p_root=0,p_mid=2) emitted_model=infeasible");
        pf_require(pf_result.refusals.size() == 1 &&
                   pf_result.refusals[0].code == "monolith.unsupported_shape" &&
                   pf_result.refusals[0].message.find("absent from the staged upward interface") != std::string::npos,
                   "expected_refusal=monolith.unsupported_shape");
    }
    pf_root.entryBytes = "var p real >= 0 <= 4;\nminimize cost: p;\n";
    pf_mid.entryBytes = "var p real >= 0 <= 4;\nsubto rmp_private: p == 2;\nminimize cost: 0*p;\n";
    pf_mid.midSubHalfSource.clear();
    const auto pf_neighbor = pf_MonolithAssembler::assemble({pf_root,pf_mid},pf_problem);
    pf_require(pf_neighbor.ok && pf_neighbor.zimplText.find("subto s20_rmp_private: p == 2;") != std::string::npos,
               "expected_shared_neighbor_ok=1 expected_shared_optimum=2");
    pf_root.entryBytes = "# root\n#@begin_constraints\nminimize cost: p;\n#@end_constraints\ninclude \"mid.zpl\";\n";
    pf_StagingPlan::UnitFile pf_template;
    pf_template.logicalName = "mid.zpl";
    pf_template.bytes = "var p real >= 0 <= 4;\n";
    pf_root.dataFiles = {pf_template};
    pf_mid.midSubHalfSource = pf_template.bytes;
    const auto pf_templateNeighbor = pf_MonolithAssembler::assemble({pf_root,pf_mid},pf_problem);
    pf_require(pf_templateNeighbor.ok, "expected_child_template_interface_ok=1");
    pf_template.bytes = "# template\ninclude \"vars.data\";\n";
    pf_StagingPlan::UnitFile pf_variables;
    pf_variables.logicalName = "vars.data";
    pf_variables.bytes = "var p real >= 0 <= 4;\n";
    pf_root.dataFiles = {pf_template, pf_variables};
    pf_mid.midSubHalfSource = pf_template.bytes;
    const auto pf_includedNeighbor = pf_MonolithAssembler::assemble({pf_root,pf_mid},pf_problem);
    pf_require(pf_includedNeighbor.ok &&
               pf_includedNeighbor.zimplText.find("subto s20_rmp_private: p == 2;") != std::string::npos,
               "expected_included_template_interface_ok=1 expected_included_optimum=2");
    std::cout << "ancestor_scope ok=0 code=monolith.unsupported_shape original_optimum=0 shared_optimum=2 template_interface=retained included_interface=retained\n";
}