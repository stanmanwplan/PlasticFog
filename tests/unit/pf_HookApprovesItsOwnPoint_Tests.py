#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_HookApprovesItsOwnPoint_Tests.py -- DIP's Boolean feasibility hook speaks for the point it is asked about.
#
# The tail of pf_DecompApp::APPisUserFeasible and the node's candidate door (pf_AlpsDecompModel.h) are compiled from
# the product's source text with stand-ins for the candidate check's verdict. A point 0.9999996 that fails x = 1 by
# 4e-7, whose check validated the repaired point 1 in its place (useExact), is not approved by the hook; the node door
# still hands over the exact point 1 at objective 1000000; a point that passes strictly is approved; a refused point
# is approved by neither.   pf_HookApprovesItsOwnPoint_Tests.py <source root>
"""The Boolean feasibility hook and the node door, compiled from the product's source."""

import pathlib
import subprocess
import sys
import tempfile


def pf_admission_tail(pf_source):
    pf_function = pf_source.index("bool pf_DecompApp::APPisUserFeasible(")
    pf_start = pf_source.index("    if (pf_ContractPointCheck())", pf_function)
    pf_stop = pf_source.index("\n}\n", pf_start) + len("\n}\n")
    return (
        "bool pf_DecompApp::APPisUserFeasible(const double* x, int numCols, double)\n{\n"
        + pf_source[pf_start:pf_stop]
    )


def pf_node_handover(pf_source):
    pf_function = pf_source.index("inline int pf_AlpsDecompTreeNode::pfPointCheck(")
    pf_start = pf_source.index(
        '        const pf_CandidateInfo& info = pfModel->pfGuardState()->candidateCheck(x, n, "node");',
        pf_function,
    )
    pf_end = "        return info.ok ? 1 : 2;"
    pf_stop = pf_source.index(pf_end, pf_start) + len(pf_end)
    return (
        "int pf_TestNode::pf_nodeDoor(const double* x, int n)\n{\n"
        "    pf_AlpsDecompModel* const pfModel = &pf_model;\n"
        "    AlpsDecompModel* const model = pfModel;\n"
        "    const double value = 1.0e6 * x[0];\n"
        + pf_source[pf_start:pf_stop] + "\n}\n"
    )


pf_cpp_prefix = r'''
#include <cmath>
#include <functional>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

struct pf_CandidateInfo
{
    bool ok = false;
    bool useExact = false;
    std::vector<double> exactX;
    double value = 0.0;
    double residual = 0.0;
    std::string kind = "one_column";
    std::string where;
};

bool pf_ContractPointCheck() { return true; }
std::string pf_GapTraceFull(double pf_value)
{
    std::ostringstream pf_stream;
    pf_stream << std::setprecision(17) << pf_value;
    return pf_stream.str();
}

class pf_DecompApp
{
public:
    pf_CandidateInfo pf_verdict;
    const pf_CandidateInfo& checkCandidate(const double*, int, const char*)
    {
        return pf_verdict;
    }
    bool APPisUserFeasible(const double* pf_x, int pf_n, double pf_tolerance);
};

class AlpsDecompModel {};
struct pf_TestGuard
{
    std::function<const pf_CandidateInfo&(const double*, int, const char*)> candidateCheck;
};
class pf_AlpsDecompModel : public AlpsDecompModel
{
public:
    pf_TestGuard pf_guard;
    double pf_savedX = -1.0;
    double pf_savedValue = -1.0;
    pf_TestGuard* pfGuardState() { return &pf_guard; }
    void pfWriteIdentity(std::ostream&) {}
    void pfNoteAcceptedSolution(int pf_n, const double* pf_x, double pf_value)
    {
        if (pf_n != 1) throw std::string("wrong_size");
        pf_savedX = pf_x[0];
        pf_savedValue = pf_value;
    }
};
class DecompSolution
{
public:
    int pf_n;
    const double* pf_x;
    double pf_value;
    DecompSolution(int pf_size, const double* pf_point, double pf_cost)
        : pf_n(pf_size), pf_x(pf_point), pf_value(pf_cost) {}
};
class pf_TestBroker
{
public:
    double pf_value = 1.0e80;
    double getIncumbentValue() const { return pf_value; }
};
class pf_TestNode
{
public:
    pf_AlpsDecompModel pf_model;
    pf_TestBroker pf_broker;
    long long getIndex() const { return 0; }
    pf_TestBroker* getKnowledgeBroker() { return &pf_broker; }
    bool pfCheckIncumbentNoted(AlpsDecompModel*, pf_AlpsDecompModel*, const DecompSolution* pf_solution)
    {
        if (pf_solution->pf_n != 1 || pf_solution->pf_x[0] != 1.0) return false;
        if (pf_solution->pf_value >= pf_broker.pf_value) return false;
        pf_broker.pf_value = pf_solution->pf_value;
        return true;
    }
    int pf_nodeDoor(const double* pf_x, int pf_n);
};
'''

pf_cpp_suffix = r'''
int main()
{
    const double pf_original[] = {0.9999996};
    const double pf_exact[] = {1.0};
    const bool pf_originalStrict = std::fabs(pf_original[0] - 1.0) <= 1.0e-9;
    const bool pf_exactStrict = std::fabs(pf_exact[0] - 1.0) <= 1.0e-9;
    pf_DecompApp pf_app;
    pf_app.pf_verdict.ok = pf_exactStrict;
    pf_app.pf_verdict.useExact = !pf_originalStrict && pf_exactStrict;
    pf_app.pf_verdict.exactX = {1.0};
    pf_app.pf_verdict.value = 1.0e6;
    const bool pf_originalAccepted = pf_app.APPisUserFeasible(pf_original, 1, 1.0e-9);

    pf_TestNode pf_node;
    pf_node.pf_model.pf_guard.candidateCheck = [&pf_app](const double* pf_x, int pf_n, const char* pf_door)
        -> const pf_CandidateInfo& { return pf_app.checkCandidate(pf_x, pf_n, pf_door); };
    const int pf_nodeVerdict = pf_node.pf_nodeDoor(pf_original, 1);
    std::cout << std::setprecision(12)
              << "repaired_original strict=" << pf_originalStrict
              << " dip_accept=" << pf_originalAccepted
              << " original_value=" << 1.0e6 * pf_original[0] << '\n';
    std::cout << "repaired_node verdict=" << pf_nodeVerdict
              << " accepted_x=" << pf_node.pf_model.pf_savedX
              << " accepted_value=" << pf_node.pf_model.pf_savedValue << '\n';

    pf_app.pf_verdict.useExact = false;
    pf_app.pf_verdict.exactX.clear();
    const bool pf_validAccepted = pf_app.APPisUserFeasible(pf_exact, 1, 1.0e-9);
    std::cout << "valid_original strict=" << pf_exactStrict << " dip_accept=" << pf_validAccepted
              << " original_value=" << 1.0e6 * pf_exact[0] << '\n';

    pf_app.pf_verdict.ok = false;
    const bool pf_refusedAccepted = pf_app.APPisUserFeasible(pf_original, 1, 1.0e-9);
    const int pf_refusedNode = pf_node.pf_nodeDoor(pf_original, 1);
    std::cout << "refused dip_accept=" << pf_refusedAccepted
              << " node_verdict=" << pf_refusedNode << '\n';

    const bool pf_ok = !pf_originalStrict && pf_exactStrict && !pf_originalAccepted
        && pf_nodeVerdict == 1 && pf_node.pf_model.pf_savedX == 1.0
        && pf_node.pf_model.pf_savedValue == 1.0e6
        && pf_validAccepted && !pf_refusedAccepted && pf_refusedNode == 2;
    return pf_ok ? 0 : 1;
}
'''


def pf_main():
    if len(sys.argv) != 2:
        raise SystemExit("usage: pf_HookApprovesItsOwnPoint_Tests.py SOURCE_ROOT")
    pf_root = pathlib.Path(sys.argv[1])
    pf_app_source = (pf_root / "pf_DecompApp.cpp").read_text()
    pf_alps_source = (pf_root / "pf_AlpsDecompModel.h").read_text()
    with tempfile.TemporaryDirectory(prefix="pf_hook_point_") as pf_directory:
        pf_directory = pathlib.Path(pf_directory)
        pf_cpp = pf_directory / "pf_repaired_candidate.cpp"
        pf_program = pf_directory / "pf_repaired_candidate"
        pf_cpp.write_text(
            pf_cpp_prefix + pf_admission_tail(pf_app_source)
            + pf_node_handover(pf_alps_source) + pf_cpp_suffix
        )
        subprocess.run(
            ["c++", "-std=c++17", "-Wall", "-Wextra", "-pedantic",
             str(pf_cpp), "-o", str(pf_program)], check=True
        )
        pf_completed = subprocess.run([str(pf_program)], check=False)
        return pf_completed.returncode


if __name__ == "__main__":
    raise SystemExit(pf_main())