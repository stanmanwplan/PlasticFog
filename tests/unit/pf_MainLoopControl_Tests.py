#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_MainLoopControl_Tests.py -- a control command waits for at most one module: the root's main loop drains its control queue at every module
# boundary, so a queue that never empties cannot defer a control indefinitely; the loop compiled from its source.
import pathlib
import subprocess
import sys
import tempfile

pf_compiler = sys.argv[2] if len(sys.argv) > 2 else "c++"

pf_source_path = pathlib.Path(sys.argv[1])
pf_source = pf_source_path.read_text()
pf_start = '\t\twhile (!g_StopRequested.load(std::memory_order_relaxed))\n'
pf_end = '\n\t\tif (g_StopRequested.load(std::memory_order_relaxed))\n\t\t{\n\t\t\tstd::cout << "\\nShutting down on signal...\\n";'
assert pf_source.count(pf_start) == 1
assert pf_source.count(pf_end) == 1
pf_loop = pf_source[pf_source.index(pf_start):pf_source.index(pf_end)]

pf_prelude = r'''
#include <atomic>
#include <chrono>
#include <cstddef>
#include <iostream>
#include <thread>
#include <vector>
std::atomic<int> g_StopRequested{0};
struct pf_Rmp_Module {};
struct pf_Queue {
    pf_Rmp_Module pf_Module;
    std::size_t pf_Depth = 16;
    bool empty() const { return pf_Depth == 0; }
    pf_Rmp_Module* takeOldest() { --pf_Depth; return &pf_Module; }
};
struct pf_Manager {
    pf_Queue& pf_QueueRef;
    int pf_ControlCalls = 0;
    int pf_Modules = 0;
    int pf_ControlBeforeFirstModule = -1;
    bool pf_StopAfterControl = false;
    void pumpControlCommands() {
        ++pf_ControlCalls;
        if (pf_StopAfterControl) g_StopRequested.store(1);
    }
    void pumpMidPricingEvents(void*) {}
    void pumpMidAllocationEvents(void*) {}
    void manage(pf_Rmp_Module*, void*) {
        if (pf_Modules == 0) pf_ControlBeforeFirstModule = (pf_ControlCalls > 0);
        ++pf_Modules;
        ++pf_QueueRef.pf_Depth;
        if (pf_Modules == 64) g_StopRequested.store(1);
    }
};
struct pf_Listener { void idleDrain() {} };
int pf_Run(bool pf_Full) {
    g_StopRequested.store(0);
    pf_Queue pf_QueueValue;
    pf_QueueValue.pf_Depth = pf_Full ? 16 : 0;
    pf_Manager pf_ManagerValue{pf_QueueValue};
    pf_ManagerValue.pf_StopAfterControl = !pf_Full;
    pf_Listener pf_ListenerValue;
    auto* utilizeRmp_ptr = &pf_QueueValue;
    auto* solverManager_ptr = &pf_ManagerValue;
    auto* childStatusListener_ptr = &pf_ListenerValue;
    void* constructsCourier_ptr = nullptr;
'''
pf_epilogue = r'''
    std::cout << "full=" << pf_Full
        << " control_before_first_module=" << pf_ManagerValue.pf_ControlBeforeFirstModule
        << " control_calls=" << pf_ManagerValue.pf_ControlCalls
        << " modules=" << pf_ManagerValue.pf_Modules
        << " queue_depth=" << pf_QueueValue.pf_Depth << '\n';
    return pf_Full ? (pf_ManagerValue.pf_ControlBeforeFirstModule == 1
        && pf_ManagerValue.pf_ControlCalls == 64 && pf_ManagerValue.pf_Modules == 64
        && pf_QueueValue.pf_Depth == 16 ? 0 : 1)
        : (pf_ManagerValue.pf_ControlCalls == 1 && pf_ManagerValue.pf_Modules == 0 ? 0 : 1);
}
int main() { return pf_Run(true) + pf_Run(false); }
'''
with tempfile.TemporaryDirectory(prefix='pf_rmp_control_') as pf_temp:
    pf_cpp = pathlib.Path(pf_temp) / 'pf_main.cpp'
    pf_binary = pathlib.Path(pf_temp) / 'pf_main'
    pf_cpp.write_text(pf_prelude + pf_loop + pf_epilogue)
    subprocess.run([pf_compiler, '-std=c++17', '-Wall', '-Wextra', '-Werror',
                    '-pthread', str(pf_cpp), '-o', str(pf_binary)], check=True)
    pf_result = subprocess.run([str(pf_binary)], timeout=5)
    sys.exit(pf_result.returncode)
