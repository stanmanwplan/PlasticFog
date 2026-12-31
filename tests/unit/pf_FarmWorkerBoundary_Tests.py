#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_FarmWorkerBoundary_Tests.py -- a speculative farm worker whose solve throws drops only its own candidate: the leaf's worker code compiled whole, the
# other candidates complete, every worker is joined, nothing terminates the leaf.
import pathlib
import subprocess
import sys
import tempfile


def pf_main():
    pf_root = pathlib.Path(sys.argv[1]).resolve()
    pf_compiler = sys.argv[2] if len(sys.argv) > 2 else "c++"
    pf_text = (pf_root / "pf_SubprobService_Solver_Manager.cpp").read_text()
    pf_start = "\t\t\tconst auto worker = [&](const std::size_t w) -> void\n"
    pf_end = "\n\t\t\tconst double roundMs ="
    if pf_text.count(pf_start) != 1:
        print("FAIL production worker anchor count")
        return 1
    pf_begin = pf_text.index(pf_start)
    pf_stop = pf_text.index(pf_end, pf_begin)
    pf_region = pf_text[pf_begin:pf_stop]
    pf_header = '#include "pf_GuardedThreads.h"\n' if "pf_RunOnWorkers" in pf_region else ""
    pf_code = r'''
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
using pf_RawClock = std::chrono::steady_clock;
struct pf_Answer { std::vector<int> varValues; };
#include <atomic>
// the leaf's stop check (pf_StopWait.h) on a flag this fixture never sets: the worker's own boundary is what is tested
static const std::atomic<int>* m_StopFlag_ptr = nullptr;
inline bool pfStopRequested(const std::atomic<int>* pf_flag) { return pf_flag != nullptr && pf_flag->load() != 0; }
''' + pf_header + r'''
int main(int pf_argc, char** pf_argv)
{
    std::set_terminate([] {
        std::fputs("FARM_TERMINATED\n", stderr);
        std::_Exit(86);
    });
    const int pf_throwJob = pf_argc > 1 ? std::atoi(pf_argv[1]) : -1;
    const std::vector<int> variants{0, 1, 2, 3};
    std::vector<pf_Answer> answers(variants.size());
    std::vector<double> solveMs(variants.size(), 0.0);
    std::vector<std::string> statuses(variants.size());
    std::vector<std::unique_ptr<int>> m_FarmThreadModels;
    m_FarmThreadModels.emplace_back(new int(0));
    m_FarmThreadModels.emplace_back(new int(1));
    const std::size_t workers = 2;
    const std::string threadEngineName = "test";
    const double threadLimitSeconds = 0.0;
    const auto childFarmSolveOne = [&](int&, int pf_job, const std::string&,
        double, pf_Answer& pf_answer, double& pf_ms, std::string& pf_status)
    {
        pf_answer.varValues.push_back(-99);
        if (pf_job == pf_throwJob) throw std::runtime_error("solver exception");
        pf_answer.varValues[0] = 10 + pf_job;
        pf_ms = 1.0;
        pf_status = "optimal";
    };
''' + pf_region + r'''
    int pf_completed = 0, pf_failed = 0, pf_partial = 0;
    for (std::size_t pf_j = 0; pf_j < answers.size(); ++pf_j)
    {
        if (answers[pf_j].varValues.empty())
        {
            ++pf_failed;
            if (statuses[pf_j] != "solve_failed") ++pf_partial;
        }
        else if (answers[pf_j].varValues.size() == 1 &&
                 answers[pf_j].varValues[0] == 10 + static_cast<int>(pf_j))
        {
            ++pf_completed;
        }
        else ++pf_partial;
    }
    std::printf("completed_candidates=%d failed_candidates=%d partial_candidates=%d\n",
                pf_completed, pf_failed, pf_partial);
    return pf_partial != 0 || pf_failed != (pf_throwJob >= 0 ? 1 : 0);
}
'''
    with tempfile.TemporaryDirectory(prefix="pf_farm_boundary_") as pf_temp:
        pf_temp = pathlib.Path(pf_temp)
        pf_cpp = pf_temp / "pf_probe.cpp"
        pf_exe = pf_temp / "pf_probe"
        pf_cpp.write_text(pf_code)
        pf_build = subprocess.run([pf_compiler, "-std=c++17", "-pthread", "-I", str(pf_root),
                                   str(pf_cpp), "-o", str(pf_exe)], capture_output=True, text=True)
        if pf_build.returncode != 0:
            print("FAIL production worker compile")
            print(pf_build.stderr)
            return 1
        pf_bad = False
        for pf_job, pf_expected in [(-1, "completed_candidates=4 failed_candidates=0 partial_candidates=0"),
                                    (1, "completed_candidates=3 failed_candidates=1 partial_candidates=0"),
                                    (0, "completed_candidates=3 failed_candidates=1 partial_candidates=0")]:
            pf_run = subprocess.run([str(pf_exe), str(pf_job)], capture_output=True, text=True, timeout=10)
            pf_ok = pf_run.returncode == 0 and pf_run.stdout.strip() == pf_expected
            print(("PASS" if pf_ok else "FAIL") + " throw_job=" + str(pf_job) +
                  " exit=" + str(pf_run.returncode) + " output=" + pf_run.stdout.strip() +
                  " stderr=" + pf_run.stderr.strip())
            pf_bad = pf_bad or not pf_ok
        return 1 if pf_bad else 0


if __name__ == "__main__":
    sys.exit(pf_main())
