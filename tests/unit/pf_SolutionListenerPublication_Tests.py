#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_SolutionListenerPublication_Tests.py -- the pricing reply listener reads its manager pointer as one atomic load per callback while the application thread
# publishes it: the listener's source compiled with stand-ins, a publisher and a callback thread run against each other,
# both observed; built under ThreadSanitizer and run with address randomisation off for itself (as
# tests/tools/sanitizer/tsan_run.sh runs it), the run reports no data race.
from pathlib import Path
import platform
import re
import shutil
import subprocess
import sys
import tempfile


def pf_main():
    pf_root = Path(sys.argv[1]).resolve()
    pf_compiler = sys.argv[2] if len(sys.argv) > 2 else "c++"
    pf_header = (pf_root / "pf_SubprobSolution_Listener.h").read_text()
    pf_source = (pf_root / "pf_SubprobSolution_Listener.cpp").read_text()
    pf_members = re.findall(
        r"^    (?:std::atomic<pf_RmpService_Solver_Manager\*>|"
        r"pf_RmpService_Solver_Manager\*) m_SolverManager_ptr[^\n]*;",
        pf_header, re.MULTILINE)
    if len(pf_members) != 1:
        raise RuntimeError("Expected one manager pointer declaration")
    pf_matched = pf_source.split(
        "void pf_SubprobSolution_Listener::on_subscription_matched", 1)[1]
    pf_matched = ("void pf_SubprobSolution_Listener::on_subscription_matched" +
                  pf_matched.split("void pf_SubprobSolution_Listener::on_sample_lost", 1)[0])
    pf_setter = pf_source.split(
        "void pf_SubprobSolution_Listener::setSolverManager", 1)[1]
    pf_setter = "void pf_SubprobSolution_Listener::setSolverManager" + pf_setter
    pf_program = r'''
#include <atomic>
#include <iostream>
#include <thread>
namespace DDS
{
using DataReader_ptr = void*;
constexpr long long HANDLE_NIL = 0;
struct SubscriptionMatchedStatus
{
    long long last_publication_handle = 1;
    int current_count_change = -1;
};
}
enum class pf_PeerTransition { Unmatched };
struct pf_PeerLiveness
{
    using Handle = long long;
    std::atomic<int> pf_events{0};
    bool markLost(Handle, pf_PeerTransition) { ++pf_events; return true; }
    bool markAlive(Handle) { ++pf_events; return true; }
};
struct pf_RmpService_Solver_Manager
{
    pf_PeerLiveness pf_peers;
    pf_PeerLiveness& peerLiveness() { return pf_peers; }
};
class pf_SubprobSolution_Listener
{
''' + pf_members[0] + r'''
public:
    void on_subscription_matched(DDS::DataReader_ptr,
        const DDS::SubscriptionMatchedStatus&);
    void setSolverManager(pf_RmpService_Solver_Manager*);
};
''' + pf_matched + pf_setter + r'''
int main()
{
    pf_RmpService_Solver_Manager pf_manager;
    pf_SubprobSolution_Listener pf_listener;
    DDS::SubscriptionMatchedStatus pf_status;
    pf_listener.on_subscription_matched(nullptr, pf_status);
    const int pf_cold = pf_manager.pf_peers.pf_events.load();
    pf_listener.setSolverManager(&pf_manager);
    pf_listener.on_subscription_matched(nullptr, pf_status);
    const int pf_installed = pf_manager.pf_peers.pf_events.load();
    pf_SubprobSolution_Listener pf_concurrent;
    std::atomic<int> pf_start{0};
    std::thread pf_writer([&]() {
        ++pf_start;
        while (pf_start.load() != 2) {}
        for (int pf_index = 0; pf_index < 100000; ++pf_index)
            pf_concurrent.setSolverManager(&pf_manager);
    });
    std::thread pf_reader([&]() {
        ++pf_start;
        while (pf_start.load() != 2) {}
        for (int pf_index = 0; pf_index < 100000; ++pf_index)
            pf_concurrent.on_subscription_matched(nullptr, pf_status);
    });
    pf_writer.join();
    pf_reader.join();
    std::cout << "cold=" << pf_cold << " installed=" << pf_installed
              << " completed=1\n";
    return pf_cold == 0 && pf_installed == 1 ? 0 : 1;
}
'''
    with tempfile.TemporaryDirectory(prefix="pf_listener_publication_") as pf_tmp:
        pf_cpp = Path(pf_tmp) / "pf_listener_publication.cpp"
        pf_exe = Path(pf_tmp) / "pf_listener_publication"
        pf_cpp.write_text(pf_program)
        subprocess.run([pf_compiler, "-std=c++17", "-pthread", "-g", "-O1",
                        "-fsanitize=thread", "-Wall", "-Wextra",
                        str(pf_cpp), "-o", str(pf_exe)], check=True)
        # run the tree's way (tests/tools/sanitizer/tsan_run.sh): address randomisation off for this process alone,
        # without which ThreadSanitizer stops on an unexpected memory mapping
        pf_prefix = ["setarch", platform.machine(), "-R"] if shutil.which("setarch") else []
        pf_run = subprocess.run(pf_prefix + [str(pf_exe)], text=True, capture_output=True)
        print(pf_run.stdout, end="")
        print(pf_run.stderr, end="", file=sys.stderr)
        pf_races = pf_run.stderr.count("WARNING: ThreadSanitizer: data race")
        print(f"tsan_race_reports={pf_races}")
        return 0 if pf_run.returncode == 0 and pf_races == 0 else 1


if __name__ == "__main__":
    raise SystemExit(pf_main())
