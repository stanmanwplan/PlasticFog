#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_CarriedScope_Tests.py -- a changed local child or a mid's own model carried in scope is met after its carrier is published, never
# NACKed for it.
#   pf_CarriedScope_Tests.py --source <pf_OpService_OverallProblem_Listener.cpp> --cxx <c++>

import argparse
from pathlib import Path
import subprocess
import tempfile


def pf_main():
    pf_parser = argparse.ArgumentParser()
    pf_parser.add_argument("--source", required=True)
    pf_parser.add_argument("--cxx", default="c++")
    pf_args = pf_parser.parse_args()
    pf_source = Path(pf_args.source).read_text()
    pf_master = pf_source.split("// A MASTER.", 1)[1].split("// A CHILD.", 1)[0]
    pf_insert = "if (haveRepublishScope) scopeMet.insert(stagingUnit.moduleId);"
    assert pf_master.count(pf_insert) == 1
    pf_from = pf_master.index("modulesWritten++;")
    # the record is formed whole in its own block and written with one insertion: the account ends where that block opens
    pf_record = pf_master.index('pf_record << "PF_DISTRIBUTION"', pf_from)
    pf_to = pf_master.rindex("{", pf_from, pf_master.rindex("std::ostringstream pf_record;", pf_from, pf_record))
    pf_account = pf_master[pf_from:pf_to]
    pf_before = pf_master[:pf_from]
    assert "if (rmpPublishResult != 0)" in pf_before
    assert "return;" in pf_before.split("if (rmpPublishResult != 0)", 1)[1]
    pf_code = r'''
#include <iostream>
#include <set>
#include <vector>
namespace pf_StagingPlan {
struct pf_StagingUnit {
    unsigned long long moduleId = 0;
    unsigned long long rmpModuleId = 0;
    unsigned long long midSubHalfModuleId = 0;
    bool isMid = false;
    bool solveLocal = false;
};
}
struct pf_Plan { std::vector<pf_StagingPlan::pf_StagingUnit> units; };
int main() {
    int pf_failures = 0;
    const auto pf_check = [&](const char* pf_name, bool pf_condition,
                              std::size_t pf_met, std::size_t pf_expected) {
        std::cout << pf_name << " met=" << pf_met << " expected=" << pf_expected
                  << " result=" << (pf_condition ? "ok" : "failed") << "\n";
        if (!pf_condition) ++pf_failures;
    };
    const auto pf_run = [&](const char* pf_name,
                            pf_StagingPlan::pf_StagingUnit stagingUnit,
                            [[maybe_unused]] const pf_Plan& stagingPlan,
                            [[maybe_unused]] const std::set<unsigned long long>& republishScope,
                            const std::set<unsigned long long>& pf_expected) {
        const bool haveRepublishScope = true;
        std::set<unsigned long long> scopeMet;
        unsigned long modulesWritten = 0;
''' + pf_insert + "\n" + pf_account + r'''
        pf_check(pf_name, scopeMet == pf_expected && modulesWritten == 1,
                 scopeMet.size(), pf_expected.size());
    };
    pf_StagingPlan::pf_StagingUnit pf_master;
    pf_master.moduleId = 11;
    pf_StagingPlan::pf_StagingUnit pf_local;
    pf_local.moduleId = 12;
    pf_local.rmpModuleId = 11;
    pf_local.solveLocal = true;
    pf_StagingPlan::pf_StagingUnit pf_other = pf_local;
    pf_other.moduleId = 13;
    pf_other.rmpModuleId = 99;
    pf_Plan pf_plan;
    pf_plan.units = {pf_master, pf_local, pf_other};
    pf_run("local", pf_master, pf_plan, {11,12}, {11,12});
    pf_run("ordinary", pf_master, pf_plan, {11}, {11});
    pf_run("foreign_carrier", pf_master, pf_plan, {11,13}, {11});
    pf_run("absent_id", pf_master, pf_plan, {11,14}, {11});
    pf_master.moduleId = 21;
    pf_master.isMid = true;
    pf_master.midSubHalfModuleId = 22;
    pf_run("mid", pf_master, pf_plan, {21,22}, {21,22});
    pf_run("mid_omitted", pf_master, pf_plan, {21}, {21});
    return pf_failures == 0 ? 0 : 1;
}
'''
    with tempfile.TemporaryDirectory(prefix="pf_carried_scope_") as pf_temporary:
        pf_directory = Path(pf_temporary)
        pf_input = pf_directory / "scope.cpp"
        pf_executable = pf_directory / "scope"
        pf_input.write_text(pf_code)
        subprocess.run([pf_args.cxx, "-std=c++17", "-Wall", "-Wextra", "-Werror",
                        str(pf_input), "-o", str(pf_executable)], check=True)
        return subprocess.run([str(pf_executable)]).returncode


if __name__ == "__main__":
    raise SystemExit(pf_main())
