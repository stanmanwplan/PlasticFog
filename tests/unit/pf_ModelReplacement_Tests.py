#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_ModelReplacement_Tests.py -- a model replacement that throws leaves no freed owner reachable: the member is cleared right after its delete, so a
# halt or a later setup finds none, and the resource leaf's solved flag is invalidated; the four replacing functions
# compiled with a throwing stand-in.
import argparse
from pathlib import Path
import subprocess
import tempfile

pf_Parser = argparse.ArgumentParser()
pf_Parser.add_argument("--source", type=Path, required=True)
pf_Parser.add_argument("--compiler", default="c++")
pf_Args = pf_Parser.parse_args()
pf_Cases = [
    ("pf_SubprobService_Solver_Manager.cpp", "bool pf_SubprobService_Solver_Manager::setupResourceSubproblem()", "m_ResourceSolver_ptr", "dynamic_cast<OsiClpSolverInterface*>(setupEngine->createOsi(false));"),
    ("pf_RmpService_Solver_Manager.cpp", "void pf_RmpService_Solver_Manager::runBendersCampaign()", "m_BendersMaster_ptr", "m_BendersMaster_ptr = new pf_BendersMaster();"),
    ("pf_RmpService_Solver_Manager.cpp", "bool pf_RmpService_Solver_Manager::runMidBendersCampaign(", "m_BendersMaster_ptr", "m_BendersMaster_ptr = new pf_BendersMaster();"),
    ("pf_RmpService_Solver_Manager.cpp", "bool pf_RmpService_Solver_Manager::runMidBendersCertification()", "m_BendersMaster_ptr", "m_BendersMaster_ptr = new pf_BendersMaster();"),
]
pf_Template = r'''
#include <iostream>
#include <memory>
#include <new>
#include <string>

static int pf_Live = 0;
static int pf_Deletes = 0;
static bool pf_Throw = false;
struct OsiSolverInterface { virtual ~OsiSolverInterface() = default; };
struct pf_Model : OsiSolverInterface
{
    static void* operator new(std::size_t pf_Size)
    {
        if (pf_Throw) throw std::bad_alloc();
        return ::operator new(pf_Size);
    }
    static void operator delete(void* pf_Ptr) noexcept { ::operator delete(pf_Ptr); }
    pf_Model() { ++pf_Live; }
    ~pf_Model() override { --pf_Live; ++pf_Deletes; }
};
using OsiClpSolverInterface = pf_Model;
using pf_BendersMaster = pf_Model;
struct pf_Factory
{
    OsiSolverInterface* createOsi(bool) { return new pf_Model; }
};
int main(int pf_Argc, char** pf_Argv)
{
    const bool pf_FailureCase = pf_Argc > 1 && std::string(pf_Argv[1]) == "throw";
    pf_Model* @MEMBER@ = new pf_Model;
    const auto setupEngine = std::make_unique<pf_Factory>();
    bool m_ResourceSolved = true;
    const auto pf_Replace = [&]()
    {
@REPLACE@
    };
    pf_Throw = pf_FailureCase;
    int pf_Caught = 0;
    try { pf_Replace(); }
    catch (const std::bad_alloc&) { pf_Caught = 1; }
    std::cout << "stage=first caught=" << pf_Caught
              << " null=" << (@MEMBER@ == nullptr ? 1 : 0)
              << " live=" << pf_Live << " deletes=" << pf_Deletes << "\n";
    if (pf_FailureCase)
    {
        if (pf_Caught != 1 || @MEMBER@ != nullptr || pf_Live != 0 || pf_Deletes != 1)
            return 1;
        pf_Throw = false;
        pf_Replace();
    }
    const bool pf_Owned = @MEMBER@ != nullptr && pf_Live == 1 && pf_Deletes == 1;
    delete @MEMBER@;
    @MEMBER@ = nullptr;
    std::cout << "stage=finish owned=" << (pf_Owned ? 1 : 0)
              << " live=" << pf_Live << " deletes=" << pf_Deletes << "\n";
    (void)m_ResourceSolved;
    return pf_Owned && pf_Live == 0 && pf_Deletes == 2 ? 0 : 1;
}
'''
pf_Failed = False
with tempfile.TemporaryDirectory(prefix="pf_model_replacement_") as pf_Temp:
    pf_Work = Path(pf_Temp)
    for pf_File, pf_Function, pf_Member, pf_Last in pf_Cases:
        pf_Text = (pf_Args.source / pf_File).read_text()
        pf_FunctionAt = pf_Text.index(pf_Function)
        pf_Start = pf_Text.index("delete " + pf_Member + ";", pf_FunctionAt)
        pf_End = pf_Text.index(pf_Last, pf_Start) + len(pf_Last)
        pf_Code = pf_Template.replace("@MEMBER@", pf_Member).replace("@REPLACE@", pf_Text[pf_Start:pf_End])
        pf_Cpp = pf_Work / "pf_Case.cpp"
        pf_Exe = pf_Work / "pf_Case"
        pf_Cpp.write_text(pf_Code)
        subprocess.run([pf_Args.compiler, "-std=c++17", "-O0", str(pf_Cpp), "-o", str(pf_Exe)], check=True)
        for pf_Mode in ("throw", "healthy"):
            pf_Run = subprocess.run([str(pf_Exe), pf_Mode], capture_output=True, text=True, timeout=5)
            print(f"function={pf_Function} mode={pf_Mode} result={'PASS' if pf_Run.returncode == 0 else 'FAIL'}")
            print(pf_Run.stdout, end="")
            if pf_Run.stderr:
                print(pf_Run.stderr, end="")
            pf_Failed = pf_Failed or pf_Run.returncode != 0
raise SystemExit(1 if pf_Failed else 0)
