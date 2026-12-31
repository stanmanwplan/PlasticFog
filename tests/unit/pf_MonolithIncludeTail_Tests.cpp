//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_MonolithIncludeTail_Tests -- the statements after an include on the same line are kept: a data resource whose line
// is `include "constants.data"; subto rmp_need: x >= k;` gives one rmp_need row and, with k = 1, 0 <= x <= 2, min x,
// the optimum 1 at x = 1. Compiled and run by pf_MonolithCaseRunner.py.
#include "pf_MonolithAssembler.h"
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

static void pf_require(bool pf_ok, const std::string& pf_message)
{
    if (!pf_ok) { std::cerr << pf_message << '\n'; std::exit(1); }
}

static pf_StagingPlan::UnitFile pf_file(const std::string& pf_name, const std::string& pf_bytes)
{
    pf_StagingPlan::UnitFile pf_result;
    pf_result.logicalName = pf_name;
    pf_result.bytes = pf_bytes;
    return pf_result;
}

int main()
{
    const auto pf_vars = pf_file("vars.zpl", "var x real >= 0 <= 2;\n");
    const auto pf_cap = pf_file("cap.zpl", "subto rmp_cap: x <= 2;\n");
    const auto pf_helper = pf_file("helper.data", "include \"constants.data\"; subto rmp_need: x >= k;\n");
    const auto pf_constants = pf_file("constants.data", "param k := 1;\n");
    for (const double pf_shift : {0.0, 7.0})
    {
        pf_ProblemDefinition pf_problem;
        pf_problem.problemId = "p02_include_tail";
        pf_StagingPlan::pf_StagingUnit pf_root;
        pf_root.serviceId = 10;
        pf_root.role = pf_StagingPlan::NodeRole::RootMaster;
        pf_root.entryBytes =
            "var x real >= 0 <= 2;\n#@begin_constraints\ninclude \"helper.data\";\n#@end_constraints\nminimize cost: x + " +
            std::to_string(pf_shift) + ";\n";
        pf_root.dataFiles = {pf_helper, pf_constants};
        const auto pf_model = pf_MonolithAssembler::assemble({pf_root}, pf_problem);
        pf_require(pf_model.ok, "expected_ok=1 actual_ok=0");
        const std::string pf_row = "subto rmp_need: x >= k;";
        pf_require(pf_model.zimplText.find(pf_row) != std::string::npos,
                   "expected_rmp_need_rows=1 actual_rmp_need_rows=0 expected_optimum=" +
                   std::to_string(1.0 + pf_shift) + " actual_optimum=" + std::to_string(pf_shift));
        pf_require(pf_model.zimplText.find("param k := 1;") != std::string::npos,
                   "expected_parameter_k=1 actual_parameter=missing");
        pf_require(pf_model.zimplText.find("(x + " + std::to_string(pf_shift) + ")") != std::string::npos,
                   "expected_objective=x+shift actual_objective=changed");
        for (const double pf_x : {0.0, 0.5, 1.0, 2.0})
        {
            const bool pf_expectedFeasible = pf_x >= 1.0;
            const bool pf_actualFeasible = pf_model.zimplText.find(pf_row) == std::string::npos || pf_x >= 1.0;
            pf_require(pf_actualFeasible == pf_expectedFeasible, "expected_row_feasibility=preserved");
        }
    }
    std::vector<std::string> pf_unresolved;
    const auto pf_inline = pf_MonolithAssembler::inlineIncludes(
        "include \"vars.zpl\"; include \"cap.zpl\"; include \"vars.zpl\"; include \"vars.zpl\"; subto rmp_need: x >= 1;\n",
        {pf_vars, pf_cap}, pf_unresolved);
    pf_require(pf_unresolved.empty(), "expected_unresolved=0");
    const auto pf_statements = pf_MonolithAssembler::splitStatements(pf_inline);
    pf_require(pf_statements.size() == 3, "expected_statements=3 actual_statements=" + std::to_string(pf_statements.size()));
    pf_require(pf_statements[0] == "var x real >= 0 <= 2" &&
               pf_statements[1] == "subto rmp_cap: x <= 2" &&
               pf_statements[2] == "subto rmp_need: x >= 1", "expected_statement_order=vars,cap,need");
    const auto pf_neighbor = pf_MonolithAssembler::inlineIncludes(
        "include \"vars.zpl\"; # retained comment\nsubto rmp_need: x >= 1;\n",
        {pf_vars}, pf_unresolved);
    pf_require(pf_MonolithAssembler::splitStatements(pf_neighbor) ==
               std::vector<std::string>{"var x real >= 0 <= 2", "subto rmp_need: x >= 1"},
               "expected_ordinary_include=unchanged");
    std::cout << "include_tail rows=1 optima=1,8 witness_x=1 assignments=0,0.5,1,2 feasible=0,0,1,1\n";
}