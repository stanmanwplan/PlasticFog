#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_QueuedModuleOwnership_Tests.py -- a queued mid module retired on any of its three paths (held and dropped, adopted and dropped, left at shutdown)
# frees its data collections with it: the RMP manager's mid-module queue compiled with destructor-counting collections.
import pathlib
import subprocess
import sys
import tempfile


def pf_function(pf_source, pf_name):
    pf_start = pf_source.index(pf_name)
    pf_brace = pf_source.index('{', pf_start)
    pf_depth = 1
    pf_end = pf_brace + 1
    while pf_depth:
        pf_depth += (pf_source[pf_end] == '{') - (pf_source[pf_end] == '}')
        pf_end += 1
    return pf_source[pf_start:pf_end]


pf_root = pathlib.Path(sys.argv[1])
pf_manager = (pf_root / 'pf_RmpService_Solver_Manager.cpp').read_text()
pf_module = (pf_root / 'pf_Rmp_Module.cpp').read_text()
pf_release = pf_function(pf_manager, 'void pf_RmpService_Solver_Manager::releaseQueuedModules()')
pf_loops = []
for pf_name in ('bool pf_RmpService_Solver_Manager::holdQueuedMidModule(',
                'void pf_RmpService_Solver_Manager::adoptQueuedMidModule('):
    pf_body = pf_function(pf_manager, pf_name)
    pf_loops.append(pf_function(pf_body, 'for (const pfQueuedRmpModule& gone : passed)'))
pf_delete = pf_function(pf_module, 'std::size_t pf_DeleteReceivedRmpModule(')
pf_destructor = pf_function(pf_module, 'pf_Rmp_Module::~pf_Rmp_Module()')
pf_code = r'''
#include <algorithm>
#include <cstddef>
#include <deque>
#include <iostream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>
#define PF_LOG_INFO_NATIVE(...) ((void)0)
using std::vector;
int pf_destroyed = 0;
struct pf_DataCollection_Module { ~pf_DataCollection_Module() { ++pf_destroyed; } };
struct pf_Rmp_Module {
    vector<pf_DataCollection_Module*> pf_collections;
    ~pf_Rmp_Module();
    vector<pf_DataCollection_Module*> getDataCollections() const { return pf_collections; }
    void clearDataCollections() { pf_collections.clear(); }
    unsigned long long getId() const { return 7; }
};
struct pfQueuedRmpModule {
    pf_Rmp_Module* module_ptr = nullptr;
    std::string campaign = "A";
    unsigned long long revision = 1;
    int heldAt = 0;
};
int pfAdmissionSinceMs(int) { return 0; }
std::mutex g_QueuedRmpMutex;
std::map<const void*, std::deque<pfQueuedRmpModule>> g_QueuedRmpModules;
class pf_RmpService_Solver_Manager {
public:
    void releaseQueuedModules();
};
'''
pf_code += pf_destructor + '\n' + pf_delete + '\n' + pf_release + '\n'
for pf_i, pf_loop in enumerate(pf_loops):
    pf_code += 'void pf_drop' + str(pf_i) + '(const std::vector<pfQueuedRmpModule>& passed) {\n'
    pf_code += 'const unsigned long long m_RmpServiceId = 2; const std::string campaign = "B";\n'
    pf_code += pf_loop + '\n}\n'
pf_code += r'''
pf_Rmp_Module* pf_newModule(std::vector<pf_DataCollection_Module*>& pf_allocated) {
    auto* pf_module = new pf_Rmp_Module;
    auto* pf_collection = new pf_DataCollection_Module;
    pf_module->pf_collections.push_back(pf_collection);
    pf_allocated.push_back(pf_collection);
    return pf_module;
}
int main() {
    int pf_failures = 0;
    const auto pf_check = [&pf_failures](const char* pf_name, int pf_actual, int pf_expected) {
        std::cout << pf_name << "=" << pf_actual << " expected=" << pf_expected << '\n';
        if (pf_actual != pf_expected) ++pf_failures;
    };
    for (int pf_i = 0; pf_i < 2; ++pf_i) {
        std::vector<pf_DataCollection_Module*> pf_allocated;
        const int pf_before = pf_destroyed;
        pf_Rmp_Module* pf_chosen = pf_newModule(pf_allocated);
        pf_Rmp_Module* pf_old = pf_newModule(pf_allocated);
        std::vector<pfQueuedRmpModule> pf_dropped{{pf_old, "A", 1, 0}};
        if (pf_i == 0) pf_drop0(pf_dropped); else pf_drop1(pf_dropped);
        const int pf_delta = pf_destroyed - pf_before;
        pf_check(pf_i == 0 ? "hold_drop_collections" : "adopt_drop_collections", pf_delta, 1);
        pf_check("chosen_collection_count", static_cast<int>(pf_chosen->getDataCollections().size()), 1);
        if (pf_delta == 0) delete pf_allocated[1];
        (void)pf_DeleteReceivedRmpModule(pf_chosen, nullptr);
    }
    pf_RmpService_Solver_Manager pf_manager;
    std::vector<pf_DataCollection_Module*> pf_allocated;
    g_QueuedRmpModules[&pf_manager].push_back({pf_newModule(pf_allocated), "B", 1, 0});
    g_QueuedRmpModules[&pf_manager].push_back({pf_newModule(pf_allocated), "C", 1, 0});
    const int pf_before = pf_destroyed;
    pf_manager.releaseQueuedModules();
    const int pf_delta = pf_destroyed - pf_before;
    pf_check("shutdown_collections", pf_delta, 2);
    pf_check("remaining_queues", static_cast<int>(g_QueuedRmpModules.size()), 0);
    if (pf_delta == 0) for (auto* pf_collection : pf_allocated) delete pf_collection;
    return pf_failures ? 1 : 0;
}
'''
with tempfile.TemporaryDirectory() as pf_directory:
    pf_dir = pathlib.Path(pf_directory)
    pf_cpp = pf_dir / 'pf_queue_ownership.cpp'
    pf_binary = pf_dir / 'pf_queue_ownership'
    pf_cpp.write_text(pf_code)
    subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-pthread', str(pf_cpp), '-o', str(pf_binary)], check=True)
    sys.exit(subprocess.run([str(pf_binary)]).returncode)
