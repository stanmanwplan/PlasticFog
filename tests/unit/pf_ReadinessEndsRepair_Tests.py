#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_ReadinessEndsRepair_Tests.py -- a readiness wait that ended its campaign starts no match or repair of the
# children, and a match takes only the children that answered ready and hold no outcome of their own.
#
# pf_DecompApp::awaitRemoteChildren is compiled from the product's source text with stand-ins for the manager and
# the module (the function reads nothing else), and run over two children (blocks 0 and 1, services 2000 and 2001):
#   the window spent, a stop, an abandon, an abort    -> no match
#   block 0 not ready                                  -> one match of block 1 (2001) only
#   block 0 holding an outcome of its own              -> one match of block 1 (2001) only
#   both ready                                         -> one match of both
#   pf_ReadinessEndsRepair_Tests.py <source root> <c++ compiler>
import pathlib
import subprocess
import sys
import tempfile


def body(text, signature):
    """The whole definition that starts at signature (braces matched outside comments and strings)."""
    begin = text.index(signature)
    i = text.index('{', begin)
    depth, state = 0, 'code'
    while i < len(text):
        c, two = text[i], text[i:i + 2]
        if state == 'line':
            if c == '\n':
                state = 'code'
        elif state == 'block':
            if two == '*/':
                state, i = 'code', i + 1
        elif state in ('"', "'"):
            if c == '\\':
                i += 1
            elif c == state:
                state = 'code'
        elif two == '//':
            state, i = 'line', i + 1
        elif two == '/*':
            state, i = 'block', i + 1
        elif c in ('"', "'"):
            state = c
        elif c == '{':
            depth += 1
        elif c == '}':
            depth -= 1
            if depth == 0:
                return text[begin:i + 1]
        i += 1
    raise RuntimeError('unterminated function ' + signature)


STANDINS = r'''
#include <algorithm>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
using std::pair;
struct pf_WaitLimit { long seconds = 0; };
struct pf_ReplyDeadlineBound { bool exhausted = false; };
class pf_Rmp_Module {
public:
    std::unordered_map<int, pair<unsigned long long, unsigned long long>> m_AssociatedBlocksSubprobs;
    void snapshotAssociatedSubprobsBlocks() {}
};
class pf_RmpService_Solver_Manager {
public:
    bool stopping = false, abandoned = false, aborting = false;
    pf_ReplyDeadlineBound budget;
    std::map<int, std::string> notReady;
    std::set<int> pending;
    void awaitResumeAtRoundBoundary() {}
    void endCampaignIfHalted(const char*) {}
    void publishServiceToBlock() {}
    bool blockIsSubstituted(int) const { return false; }
    bool blockHasPendingNoSolution(int block) const { return pending.count(block) != 0U; }
    bool stopRequested() const { return stopping; }
    bool abortRequested() const { return aborting; }
    bool campaignAbandoned() const { return abandoned; }
    pf_ReplyDeadlineBound waitBudget(const char*, bool) const { return budget; }
    pf_ReplyDeadlineBound waitBudget(const char*, const pf_WaitLimit&, bool) const { return budget; }
    std::map<int, std::string> awaitChildrenReady(const std::vector<pair<int, unsigned long long>>&, const char*)
    {
        return notReady;
    }
};
class pf_DecompApp {
public:
    bool m_ReadinessAwaited = false;
    pf_RmpService_Solver_Manager* m_SolverManager_ptr = nullptr;
    pf_Rmp_Module* m_RmpToSolve_ptr = nullptr;
    std::set<int> m_LocalBlocks;
    std::map<int, std::string> m_NotReadyBlocks;
    int matchCalls = 0;
    std::vector<pair<int, unsigned long long>> matched;
    void matchAudit(const std::vector<pair<int, unsigned long long>>& children)
    {
        ++matchCalls;
        matched = children;
    }
    void awaitRemoteChildren(const std::vector<int>&, const char*);
};
'''

MAIN = r'''
int main()
{
    const char* names[] = {"window_spent", "stop", "abandon", "abort", "block0_not_ready", "block0_outcome", "both_ready"};
    // matches with at least one child, and the children of the match
    const int wantCalls[] = {0, 0, 0, 0, 1, 1, 1};
    const std::size_t wantChildren[] = {0U, 0U, 0U, 0U, 1U, 1U, 2U};
    int failures = 0;
    for (int c = 0; c != 7; ++c)
    {
        pf_RmpService_Solver_Manager manager;
        pf_Rmp_Module module;
        module.m_AssociatedBlocksSubprobs = {{0, {200ULL, 2000ULL}}, {1, {201ULL, 2001ULL}}};
        pf_DecompApp app;
        app.m_SolverManager_ptr = &manager;
        app.m_RmpToSolve_ptr = &module;
        if (c == 0) manager.budget.exhausted = true;
        if (c == 1) manager.stopping = true;
        if (c == 2) manager.abandoned = true;
        if (c == 3) manager.aborting = true;
        if (c == 4) manager.notReady[0] = "reason=peer_lost";
        if (c == 5) manager.pending.insert(0);
        app.awaitRemoteChildren({0, 1}, "price");
        const int calls = (app.matchCalls > 0 && !app.matched.empty()) ? 1 : 0;
        const bool ok = calls == wantCalls[c] && (calls == 0 || app.matched.size() == wantChildren[c])
            && (wantChildren[c] != 1U || app.matched.front().second == 2001ULL);
        std::cout << (ok ? "ok    " : "FAIL  ") << names[c] << ": matches=" << calls << " children="
                  << (calls == 0 ? 0U : app.matched.size()) << " (want " << wantCalls[c] << ", " << wantChildren[c] << ")\n";
        if (!ok) ++failures;
    }
    return failures == 0 ? 0 : 1;
}
'''


def main():
    root = pathlib.Path(sys.argv[1])
    cxx = sys.argv[2] if len(sys.argv) > 2 else 'c++'
    source = STANDINS + body((root / 'pf_DecompApp.cpp').read_text(), 'void pf_DecompApp::awaitRemoteChildren(') + MAIN
    with tempfile.TemporaryDirectory(prefix='pf_readiness_') as tmp:
        unit = pathlib.Path(tmp) / 'case.cpp'
        binary = pathlib.Path(tmp) / 'case'
        unit.write_text(source)
        subprocess.run([cxx, '-std=c++17', str(unit), '-o', str(binary)], check=True)
        return subprocess.run([str(binary)], check=False).returncode


if __name__ == '__main__':
    raise SystemExit(main())
