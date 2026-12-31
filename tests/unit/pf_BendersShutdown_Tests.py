#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_BendersShutdown_Tests.py -- the service's cleanup retires the last Benders master and its solver: both destroyed at exit, the master pointer
# left null; the cleanup compiled with counting stand-ins.
from pathlib import Path
import re
import subprocess
import sys
import tempfile


def pf_function(pf_text, pf_name):
    if pf_text.count(pf_name) != 1:
        raise RuntimeError("Expected one function: " + pf_name)
    pf_start = pf_text.index(pf_name)
    pf_open = pf_text.index("{", pf_start)
    pf_depth = 1
    pf_end = pf_open + 1
    while pf_depth:
        pf_depth += (pf_text[pf_end] == "{") - (pf_text[pf_end] == "}")
        pf_end += 1
    return pf_text[pf_start:pf_end]


def pf_main():
    pf_root = Path(sys.argv[1])
    pf_compiler = sys.argv[2] if len(sys.argv) > 2 else "c++"
    pf_manager = (pf_root / "pf_RmpService_Solver_Manager.cpp").read_text()
    pf_master = (pf_root / "pf_BendersMaster.cpp").read_text()
    pf_release = pf_function(pf_manager,
        "void pf_RmpService_Solver_Manager::releaseModules()")
    pf_destructor = pf_function(pf_master, "pf_BendersMaster::~pf_BendersMaster()")
    pf_replace = re.search(
        r"\t\tdelete m_BendersMaster_ptr;\n(?:\t\tm_BendersMaster_ptr = nullptr;\n)?"
        r"\t\tm_BendersMaster_ptr = new pf_BendersMaster\(\);",
        pf_manager)
    if pf_replace is None:
        raise RuntimeError("Expected the resource-master replacement statements")
    pf_code = r'''
#include <cstddef>
#include <iostream>
#include <vector>
int pf_solverDestroyed = 0;
int pf_moduleDestroyed = 0;
struct OsiSolverInterface {
    ~OsiSolverInterface() { ++pf_solverDestroyed; }
};
struct pf_BendersMaster {
    OsiSolverInterface* m_Solver = nullptr;
    ~pf_BendersMaster();
};
struct pf_Rmp_Module {};
std::size_t pf_DeleteReceivedRmpModule(pf_Rmp_Module* pf_module, pf_Rmp_Module*) {
    if (!pf_module) return 0;
    ++pf_moduleDestroyed;
    delete pf_module;
    return 1;
}
struct pf_BlockSlot {
    void store(std::nullptr_t) {}
};
class pf_RmpService_Solver_Manager {
public:
    pf_BendersMaster* m_BendersMaster_ptr = nullptr;
    pf_BlockSlot m_ServiceToBlock;
    std::vector<pf_Rmp_Module*> m_RmpsToSolve;
    pf_Rmp_Module* m_RmpToSolve_ptr = nullptr;
    pf_Rmp_Module* m_ModuleInFlight_ptr = nullptr;
    void retireDecompApp(const char*) {}
    void releaseQueuedModules() {}
    void releaseModules();
    void pf_prepare() {
''' + pf_replace.group(0) + r'''
        m_BendersMaster_ptr->m_Solver = new OsiSolverInterface;
    }
};
''' + pf_destructor + "\n" + pf_release + r'''
int main() {
    int pf_failures = 0;
    const auto pf_check = [&pf_failures](const char* pf_name, int pf_actual, int pf_expected) {
        std::cout << pf_name << "=" << pf_actual << " expected=" << pf_expected << '\n';
        if (pf_actual != pf_expected) ++pf_failures;
    };
    pf_RmpService_Solver_Manager pf_manager;
    pf_manager.pf_prepare();
    pf_manager.pf_prepare();
    pf_check("replacement_destroyed", pf_solverDestroyed, 1);
    pf_manager.m_RmpToSolve_ptr = new pf_Rmp_Module;
    pf_manager.m_RmpsToSolve.push_back(pf_manager.m_RmpToSolve_ptr);
    pf_manager.releaseModules();
    pf_check("shutdown_destroyed", pf_solverDestroyed, 2);
    pf_check("master_null", pf_manager.m_BendersMaster_ptr == nullptr, 1);
    pf_check("module_destroyed", pf_moduleDestroyed, 1);
    const int pf_beforeRepeat = pf_solverDestroyed;
    pf_manager.releaseModules();
    pf_check("repeat_extra_destroyed", pf_solverDestroyed - pf_beforeRepeat, 0);
    pf_check("repeat_module_destroyed", pf_moduleDestroyed, 1);
    pf_RmpService_Solver_Manager pf_priceOnly;
    const int pf_beforePriceOnly = pf_solverDestroyed;
    pf_priceOnly.releaseModules();
    pf_check("price_only_extra_destroyed", pf_solverDestroyed - pf_beforePriceOnly, 0);
    // Clean up any allocation still retained after its ownership checks.
    delete pf_manager.m_BendersMaster_ptr;
    pf_manager.m_BendersMaster_ptr = nullptr;
    return pf_failures == 0 ? 0 : 1;
}
'''
    with tempfile.TemporaryDirectory(prefix="pf_benders_shutdown_") as pf_temporary:
        pf_cpp = Path(pf_temporary) / "pf_benders_shutdown.cpp"
        pf_binary = Path(pf_temporary) / "pf_benders_shutdown"
        pf_cpp.write_text(pf_code)
        subprocess.run([pf_compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror",
                        str(pf_cpp), "-o", str(pf_binary)], check=True)
        return subprocess.run([str(pf_binary)]).returncode


if __name__ == "__main__":
    raise SystemExit(pf_main())

