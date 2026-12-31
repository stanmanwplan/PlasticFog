#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_SolutionFileRetired_Tests.py -- a campaign's start removes an earlier campaign's .sol file at the path the writer
# spells, so a campaign that ends with no incumbent leaves no earlier answer behind.
#
# The entry of DecompAuto (pf_RmpService_Solver_Manager.cpp, up to its first parameter) is compiled from the product's
# source with stand-ins for DIP's parameters: an earlier answer.sol (objective 7) is gone after the start of each of
# three successors (infeasible, no incumbent at the limit, an exception); the default path <cwd>/Pf.mps.sol the same;
# SolutionOutputToFile off keeps an existing file; a successor's own file (objective 9) stands; a path that cannot be
# removed (a directory) is recorded and does not fail the solve.   pf_SolutionFileRetired_Tests.py <source root> [c++]
import pathlib
import subprocess
import sys
import tempfile

pf_root = pathlib.Path(sys.argv[1])
pf_source = (pf_root / 'pf_RmpService_Solver_Manager.cpp').read_text()
pf_start = pf_source.index('void DecompAuto(')
pf_body = pf_source.index('{', pf_start) + 1
pf_end = pf_source.index('\tutilParam.Add(NULL, "doPriceCut", "1");', pf_body)
pf_entry = pf_source[pf_body:pf_end]
pf_code = r'''
#include <cerrno>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
struct UtilException : std::runtime_error {
    UtilException(const char* pf_message, const char*, const char*) : std::runtime_error(pf_message) {}
};
struct pf_Parameters {
    bool SolutionOutputToFile = true;
    std::string SolutionOutputFileName = "answer.sol";
    std::string CurrentWorkingDir = ".";
};
struct DecompApp {
    pf_Parameters m_param;
    std::string getInstanceName() const { return "models/Pf.mps"; }
};
std::string UtilDirSlash() { return "/"; }
'''
pf_code += 'void pf_begin(DecompApp* milp_ptr) {\n(void)milp_ptr;\n' + pf_entry + '\n}\n'
pf_code += r'''
int main() {
    int pf_failures = 0;
    const auto pf_check = [&pf_failures](const char* pf_name, bool pf_got, bool pf_want) {
        std::cout << pf_name << "=" << (pf_got ? 1 : 0) << " expected=" << (pf_want ? 1 : 0) << '\n';
        if (pf_got != pf_want) ++pf_failures;
    };
    DecompApp pf_app;
    for (const char* pf_exit : {"infeasible", "time_limit_no_incumbent", "exception"}) {
        { std::ofstream pf_old("answer.sol"); pf_old << "=obj= 7\nx 1\n"; }
        pf_begin(&pf_app);
        pf_check(pf_exit, std::filesystem::exists("answer.sol"), false);
    }
    pf_app.m_param.SolutionOutputFileName.clear();
    { std::ofstream pf_old("Pf.mps.sol"); pf_old << "=obj= 7\n"; }
    pf_begin(&pf_app);
    pf_check("default_path", std::filesystem::exists("Pf.mps.sol"), false);
    pf_app.m_param.SolutionOutputFileName = "answer.sol";
    pf_app.m_param.SolutionOutputToFile = false;
    { std::ofstream pf_old("answer.sol"); pf_old << "=obj= 7\n"; }
    pf_begin(&pf_app);
    pf_check("disabled_keeps_existing", std::filesystem::exists("answer.sol"), true);
    pf_app.m_param.SolutionOutputToFile = true;
    pf_begin(&pf_app);
    { std::ofstream pf_current("answer.sol"); pf_current << "=obj= 9\n"; }
    std::ifstream pf_current("answer.sol"); std::string pf_label; int pf_value = 0;
    pf_current >> pf_label >> pf_value;
    pf_check("new_answer", pf_label == "=obj=" && pf_value == 9, true);
    std::filesystem::create_directory("occupied.sol");
    { std::ofstream pf_child("occupied.sol/child"); pf_child << "x"; }
    pf_app.m_param.SolutionOutputFileName = "occupied.sol";
    bool pf_threw = false;
    try { pf_begin(&pf_app); } catch (...) { pf_threw = true; }
    pf_check("unremovable_path_does_not_fail_the_solve", pf_threw, false);
    pf_check("unremovable_path_stands", std::filesystem::exists("occupied.sol/child"), true);
    return pf_failures ? 1 : 0;
}
'''
with tempfile.TemporaryDirectory() as pf_directory:
    pf_dir = pathlib.Path(pf_directory)
    pf_cpp = pf_dir / 'pf_solution_retirement.cpp'
    pf_binary = pf_dir / 'pf_solution_retirement'
    pf_cpp.write_text(pf_code)
    subprocess.run([sys.argv[2] if len(sys.argv) > 2 else 'c++', '-std=c++17', '-Wall', '-Wextra', str(pf_cpp), '-o', str(pf_binary)], check=True)
    sys.exit(subprocess.run([str(pf_binary)], cwd=pf_dir).returncode)