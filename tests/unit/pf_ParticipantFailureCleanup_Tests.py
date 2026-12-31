#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_ParticipantFailureCleanup_Tests.py -- a participant whose creation fails still has its factory shut down and its wrapper released, in each of the five
# mains, the exit guard armed with the code the branch returns; a successful creation continues as before, the guard unarmed.
import argparse
import pathlib
import re
import subprocess
import tempfile


pf_parser = argparse.ArgumentParser()
pf_parser.add_argument("--source", required=True)
pf_parser.add_argument("--compiler", default="c++")
pf_args = pf_parser.parse_args()
pf_root = pathlib.Path(pf_args.source).resolve()
pf_files = (
    "App_Register_Service.cpp",
    "App_OverallProblem_Service.cpp",
    "App_Rmp_Service.cpp",
    "App_Subprob_Service.cpp",
    "App.cpp",
)
pf_pattern = re.compile(
    r"\t\tif \((?:pfParticipant_ptr|participant_ptr)->setParticipant"
    r"\(domain_ptr, argc, argv\) != 0\)\n\t\t\{\n.*?\n\t\t\}",
    re.DOTALL,
)
pf_prelude = r'''
#include "pf_TeardownList.h"
#include <iostream>
#include <string>

static int pf_StartupResult = 1;
static int pf_Shutdowns = 0;
static int pf_Destroyed = 0;
static std::string pf_Order;
struct pf_Domain
{
    ~pf_Domain() { ++pf_Destroyed; pf_Order += "D"; }
};
struct pf_Participant
{
    int setParticipant(pf_Domain*, int, char**) { return pf_StartupResult; }
    ~pf_Participant() { ++pf_Destroyed; pf_Order += "P"; }
};
struct pf_ServiceParticipant
{
    void shutdown() { ++pf_Shutdowns; pf_Order += "S"; }
};
static pf_ServiceParticipant pf_Service;
static pf_ServiceParticipant* TheServiceParticipant = &pf_Service;
static pf_Participant* pf_KeptParticipant = nullptr;
static pf_Domain* pf_KeptDomain = nullptr;
static int pf_ArmedCode = -1;
namespace pf_ExitGuard
{
// the guard's two calls, standing in: the code the process ends with, and the vendor's shutdown run in place
inline void arm(int pf_Code, const char*) { pf_ArmedCode = pf_Code; }
template<class pf_Shutdown> void runVendorShutdown(pf_Shutdown pf_Call) { pf_Call(); }
}

static int pf_RunBranch()
{
    int argc = 0;
    char** argv = nullptr;
    pf_TeardownList owned;
    pf_Domain* domain_ptr = owned.adopt(new pf_Domain);
    pf_Participant* participant_ptr = owned.adopt(new pf_Participant);
    pf_Participant* pfParticipant_ptr = participant_ptr;
    pf_KeptParticipant = participant_ptr;
    pf_KeptDomain = domain_ptr;
'''
pf_epilogue = r'''
    const bool pf_Untouched = pf_Shutdowns == 0 && pf_Destroyed == 0;
    owned.releaseAll();
    return pf_Untouched ? 17 : 18;
}

int main()
{
    const int pf_FailedCode = pf_RunBranch();
    const bool pf_FailureOk = pf_FailedCode == 1 && pf_Shutdowns == 1
        && pf_Destroyed == 2 && pf_Order == "SPD" && pf_ArmedCode == pf_FailedCode;
    std::cout << "case=failed_creation exit=" << pf_FailedCode
              << " armed=" << pf_ArmedCode
              << " shutdowns=" << pf_Shutdowns
              << " destroyed=" << pf_Destroyed
              << " order=" << (pf_Order.empty() ? "none" : pf_Order) << "\n";
    if (pf_Destroyed == 0)
    {
        delete pf_KeptParticipant;
        delete pf_KeptDomain;
    }
    pf_StartupResult = 0;
    pf_Shutdowns = 0;
    pf_Destroyed = 0;
    pf_Order.clear();
    pf_ArmedCode = -1;
    const int pf_SuccessCode = pf_RunBranch();
    const bool pf_SuccessOk = pf_SuccessCode == 17 && pf_Shutdowns == 0
        && pf_Destroyed == 2 && pf_Order == "PD" && pf_ArmedCode == -1;
    std::cout << "case=successful_creation continuation="
              << (pf_SuccessCode == 17 ? 1 : 0)
              << " premature_shutdowns=" << pf_Shutdowns << "\n";
    return pf_FailureOk && pf_SuccessOk ? 0 : 1;
}
'''
pf_failed = False
with tempfile.TemporaryDirectory(prefix="pf_participant_cleanup_") as pf_temp:
    pf_work = pathlib.Path(pf_temp)
    for pf_file in pf_files:
        pf_source = (pf_root / pf_file).read_text()
        pf_matches = pf_pattern.findall(pf_source)
        if len(pf_matches) != 1:
            raise RuntimeError(f"{pf_file}: expected one startup branch, got {len(pf_matches)}")
        pf_cpp = pf_work / "pf_case.cpp"
        pf_exe = pf_work / "pf_case"
        pf_cpp.write_text(pf_prelude + pf_matches[0] + "\n" + pf_epilogue)
        subprocess.run(
            [pf_args.compiler, "-std=c++17", "-O0", "-I", str(pf_root),
             str(pf_cpp), "-o", str(pf_exe)],
            check=True,
        )
        pf_run = subprocess.run([str(pf_exe)], capture_output=True, text=True, timeout=5)
        print(f"file={pf_file} result={'PASS' if pf_run.returncode == 0 else 'FAIL'}")
        print(pf_run.stdout, end="")
        if pf_run.stderr:
            print(pf_run.stderr, end="")
        pf_failed = pf_failed or pf_run.returncode != 0
raise SystemExit(1 if pf_failed else 0)
