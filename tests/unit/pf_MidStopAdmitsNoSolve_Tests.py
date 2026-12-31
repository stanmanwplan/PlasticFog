#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_MidStopAdmitsNoSolve_Tests.py -- after a process stop the mid's drain admits no further solve: the stop is checked before and after each dequeue;
# the drain compiled from its source, stopped at each point in turn.
import pathlib
import subprocess
import sys
import tempfile

pf_compiler = sys.argv[2] if len(sys.argv) > 2 else "c++"

pf_root = pathlib.Path(sys.argv[1])
pf_source = (pf_root / 'pf_RmpService_Solver_Manager.cpp').read_text()
pf_prefixes = []
for pf_name, pf_queue in [('pumpMidPricingEvents', 'm_MidEventQueue_ptr'),
                          ('pumpMidAllocationEvents', 'm_MidAllocationQueue_ptr')]:
    pf_section = pf_source.split('void pf_RmpService_Solver_Manager::' + pf_name + '(', 1)[1]
    pf_start = pf_section.index('\twhile (')
    pf_end = pf_section.index('\t\tif (event.kind', pf_start)
    pf_prefix = pf_section[pf_start:pf_end]
    pf_prefixes.append(pf_prefix)
pf_prelude = r'''
#include <atomic>
#include <iostream>
struct pf_SubprobEvent {};
struct pf_Queue {
    std::atomic<int>& pf_Stop;
    int pf_Left = 2;
    bool pf_StopOnPop = false;
    bool waitForEvent(pf_SubprobEvent&, int) {
        if (pf_Left == 0) return false;
        --pf_Left;
        if (pf_StopOnPop) pf_Stop.store(1);
        return true;
    }
};
struct pf_Manager {
    std::atomic<int> pf_Stop{0};
    pf_Queue pf_QueueValue{pf_Stop};
    pf_Queue* m_MidEventQueue_ptr = &pf_QueueValue;
    pf_Queue* m_MidAllocationQueue_ptr = &pf_QueueValue;
    int pf_Started = 0;
    bool pf_StopOnSolve = false;
    bool stopRequested() const { return pf_Stop.load() != 0; }
    void pf_Price() {
        pf_SubprobEvent event;
'''
pf_middle = r'''
        ++pf_Started;
        if (pf_StopOnSolve) pf_Stop.store(1);
        }
    }
    void pf_Allocate() {
        pf_SubprobEvent event;
'''
pf_tail = r'''
        ++pf_Started;
        if (pf_StopOnSolve) pf_Stop.store(1);
        }
    }
};
int main() {
    int pf_Errors = 0;
    for (int pf_Face = 0; pf_Face < 2; ++pf_Face) {
        for (int pf_Case = 0; pf_Case < 4; ++pf_Case) {
            pf_Manager pf_Owner;
            if (pf_Case == 0) pf_Owner.pf_Stop.store(1);
            pf_Owner.pf_QueueValue.pf_StopOnPop = pf_Case == 1;
            pf_Owner.pf_StopOnSolve = pf_Case == 2;
            if (pf_Face == 0) pf_Owner.pf_Price();
            else pf_Owner.pf_Allocate();
            const int pf_Wanted = pf_Case < 2 ? 0 : pf_Case == 2 ? 1 : 2;
            std::cout << "face=" << pf_Face << " case=" << pf_Case
                << " started=" << pf_Owner.pf_Started << " expected=" << pf_Wanted << '\n';
            if (pf_Owner.pf_Started != pf_Wanted) ++pf_Errors;
        }
    }
    return pf_Errors == 0 ? 0 : 1;
}
'''
with tempfile.TemporaryDirectory(prefix='pf_rmp_stop_') as pf_temp:
    pf_cpp = pathlib.Path(pf_temp) / 'pf_stop.cpp'
    pf_binary = pathlib.Path(pf_temp) / 'pf_stop'
    pf_cpp.write_text(pf_prelude + pf_prefixes[0] + pf_middle + pf_prefixes[1] + pf_tail)
    subprocess.run([pf_compiler, '-std=c++17', '-Wall', '-Wextra', '-Werror', '-pthread',
                    str(pf_cpp), '-o', str(pf_binary)], check=True)
    pf_result = subprocess.run([str(pf_binary)], timeout=5)
    sys.exit(pf_result.returncode)
