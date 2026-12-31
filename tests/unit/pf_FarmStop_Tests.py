#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_FarmStop_Tests.py -- after a process stop the leaf's farm starts no further variant: the stop is checked before each one; the farm
# compiled from its source, stopped before and during the run.
import argparse
from pathlib import Path
import subprocess
import tempfile

pf_Parser = argparse.ArgumentParser()
pf_Parser.add_argument("--source", type=Path, required=True)
pf_Parser.add_argument("--compiler", default="c++")
pf_Args = pf_Parser.parse_args()
pf_Source = pf_Args.source.read_text()
pf_FunctionAt = pf_Source.index("void pf_SubprobService_Solver_Manager::childFarmExtraReplies()")
pf_Begin = pf_Source.index("\tif (!pf_ChildFarmEnabled()", pf_FunctionAt)
pf_End = pf_Source.index("\n", pf_Begin)
pf_Entry = pf_Source[pf_Begin:pf_End]
pf_Begin = pf_Source.index("\t\t\tconst auto worker = [&](const std::size_t w) -> void")
pf_End = pf_Source.index("\n\t\t\t};", pf_Begin) + len("\n\t\t\t};")
pf_Worker = pf_Source[pf_Begin:pf_End]
pf_Begin = pf_Source.index("\tconst pfVar_ns::DecompVarList truePrices = m_CurrentReducedCosts.reducedCosts;")
pf_End = pf_Source.index("\tm_SubprobSolution = trueSolution;", pf_Begin) + len("\tm_SubprobSolution = trueSolution;")
pf_Serial = pf_Source[pf_Begin:pf_End]
pf_Marker = "pf_RawClock::now() - roundStarted).count();"
pf_Begin = pf_Source.index(pf_Marker, pf_FunctionAt) + len(pf_Marker)
pf_End = pf_Source.index("\t\t\t// ONE RECORD PER FARMED ROUND", pf_Begin)
pf_Publication = pf_Source[pf_Begin:pf_End]
pf_Driver = r'''
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace pfVar_ns
{
    struct pf_Value { long double realValue = 7.0; };
    struct pf_Var { pf_Value value; };
    struct DecompVarList { std::vector<pf_Var> varValues{pf_Var{}}; };
    using decisionVars = DecompVarList;
    using subprobSolutionVars = DecompVarList;
}
std::atomic<int> pf_Stop{0};
const std::atomic<int>* m_StopFlag_ptr = &pf_Stop;
bool pf_StopAfterFirst = false;
bool pf_Enabled = true;
int pf_Calls = 0;
int pf_Replies = 0;
bool pf_ChildFarmEnabled() { return pf_Enabled; }
struct pf_Current { pfVar_ns::DecompVarList reducedCosts; } m_CurrentReducedCosts;
pfVar_ns::decisionVars m_SubprobSolution;
unsigned long long m_SubprobServiceId = 1ULL;
struct pf_Farm
{
    unsigned long columns = 7UL;
    unsigned long round = 1UL;
    std::uint64_t seed = 1ULL;
    double epsilon = 0.1;
};
bool pfStopRequested(const std::atomic<int>* pf_Flag)
{
    return pf_Flag != nullptr && pf_Flag->load(std::memory_order_relaxed) != 0;
}
void pf_PerturbationVector(std::uint64_t, unsigned long long, unsigned long,
                          std::uint64_t, double* pf_Out, std::size_t pf_Count)
{
    for (std::size_t pf_Index = 0; pf_Index < pf_Count; ++pf_Index) pf_Out[pf_Index] = 0.0;
}
bool runSubproblemSolve()
{
    ++pf_Calls;
    m_SubprobSolution.varValues[0].value.realValue = 99.0;
    if (pf_StopAfterFirst && pf_Calls == 1) pf_Stop.store(1, std::memory_order_relaxed);
    return true;
}
void publishFarmReply(unsigned long, const pfVar_ns::subprobSolutionVars&, bool) { ++pf_Replies; }
void childFarmSolveOne(int&, int, const std::string&, double, pfVar_ns::subprobSolutionVars&, double&, std::string&)
{
    ++pf_Calls;
    if (pf_StopAfterFirst && pf_Calls == 1) pf_Stop.store(1, std::memory_order_relaxed);
}
void pf_RunWorker()
{
    const std::size_t workers = 2U;
    std::vector<int> variants(6U);
    std::vector<std::unique_ptr<int>> m_FarmThreadModels;
    m_FarmThreadModels.emplace_back(new int(0));
    m_FarmThreadModels.emplace_back(new int(0));
    std::vector<pfVar_ns::subprobSolutionVars> answers(6U);
    std::vector<double> solveMs(6U);
    std::vector<std::string> statuses(6U);
    const std::string threadEngineName = "probe";
    const double threadLimitSeconds = 0.0;
@PF_WORKER@
    worker(0U);
}
void pf_RunSerial()
{
    const pf_Farm farm;
@PF_SERIAL@
}
void pf_RunPublication()
{
    std::vector<int> variants(6U);
    std::vector<pfVar_ns::subprobSolutionVars> answers(6U);
@PF_PUBLICATION@
}
void pf_RunEntry()
{
@PF_ENTRY@
    ++pf_Calls;
}
int main(int pf_Argc, char** pf_Argv)
{
    if (pf_Argc != 3) return 2;
    const std::string pf_Path = pf_Argv[1];
    const std::string pf_Mode = pf_Argv[2];
    pf_StopAfterFirst = pf_Mode == "after_first" || pf_Mode == "null";
    if (pf_Mode == "already_stopped") pf_Stop.store(1);
    if (pf_Mode == "null") { pf_Stop.store(1); m_StopFlag_ptr = nullptr; }
    if (pf_Mode == "disabled") pf_Enabled = false;
    if (pf_Path == "worker") pf_RunWorker();
    else if (pf_Path == "serial") pf_RunSerial();
    else if (pf_Path == "publication") pf_RunPublication();
    else pf_RunEntry();
    const int pf_Wanted = pf_Path == "publication" ? 0
        : pf_Mode == "already_stopped" || pf_Mode == "disabled" ? 0
        : pf_Path == "entry" || pf_Mode == "after_first" ? 1
        : pf_Path == "worker" ? 3 : 6;
    const int pf_WantedReplies = pf_Path == "serial" ? pf_Wanted
        : pf_Path == "publication" && pf_Mode != "already_stopped" ? 6 : 0;
    const bool pf_Restored = m_CurrentReducedCosts.reducedCosts.varValues[0].value.realValue == 7.0
        && m_SubprobSolution.varValues[0].value.realValue == 7.0;
    std::cout << "path=" << pf_Path << " mode=" << pf_Mode << " calls=" << pf_Calls
        << " expected=" << pf_Wanted << " replies=" << pf_Replies
        << " expected_replies=" << pf_WantedReplies
        << " restored=" << (pf_Restored ? 1 : 0) << "\n";
    return pf_Calls == pf_Wanted && pf_Replies == pf_WantedReplies && pf_Restored ? 0 : 1;
}
'''.replace("@PF_WORKER@", pf_Worker).replace("@PF_SERIAL@", pf_Serial).replace(
    "@PF_PUBLICATION@", pf_Publication).replace("@PF_ENTRY@", pf_Entry)

pf_Failed = False
with tempfile.TemporaryDirectory(prefix="pf_farm_stop_") as pf_Temporary:
    pf_Root = Path(pf_Temporary)
    pf_Probe = pf_Root / "pf_Probe.cpp"
    pf_Probe.write_text(pf_Driver)
    pf_Binary = pf_Root / "pf_Probe"
    subprocess.run([pf_Args.compiler, "-std=c++17", "-pthread", str(pf_Probe), "-o", str(pf_Binary)], check=True)
    for pf_Path in ["worker", "serial", "publication", "entry"]:
        pf_Modes = ["healthy", "already_stopped", "null"]
        if pf_Path in ("worker", "serial"):
            pf_Modes.append("after_first")
        if pf_Path == "entry":
            pf_Modes.append("disabled")
        for pf_Mode in pf_Modes:
            pf_Run = subprocess.run([str(pf_Binary), pf_Path, pf_Mode], text=True,
                                    capture_output=True, timeout=5, cwd=pf_Root)
            print(f"exit={pf_Run.returncode} {pf_Run.stdout.strip()}", flush=True)
            pf_Failed |= pf_Run.returncode != 0
raise SystemExit(1 if pf_Failed else 0)
