#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_AuxiliarySolveCap_Tests.py -- an auxiliary LP solve of the oracle (the model probe's, the least-deviation mix's)
# runs under the engine limit the request names (pf.oracle.engine_s), and under no limit where none is named: never the
# default form the fused LP takes by its rows; a solve the limit ended says so. pfSolveFusedClp, probeShippedMin and
# pfLedgerMinDeviation are compiled from pf_DecompApp.cpp with stand-ins, and the hull check's no-claim condition is
# read from it: a mix the limit ended keeps that verdict, so the hull names the model not solved.
#   pf_AuxiliarySolveCap_Tests.py --source <pf_DecompApp.cpp> [--compiler <c++>]
import argparse
import pathlib
import subprocess
import tempfile


def pf_body(pf_text, pf_signature):
    pf_begin = pf_text.index(pf_signature)
    pf_open = pf_text.index('{', pf_begin)
    pf_depth = 0
    pf_state = 'code'
    pf_i = pf_open
    while pf_i < len(pf_text):
        pf_c = pf_text[pf_i]
        pf_n = pf_text[pf_i:pf_i + 2]
        if pf_state == 'line':
            if pf_c == '\n':
                pf_state = 'code'
        elif pf_state == 'block':
            if pf_n == '*/':
                pf_state = 'code'
                pf_i += 1
        elif pf_state in ('"', "'"):
            if pf_c == '\\':
                pf_i += 1
            elif pf_c == pf_state:
                pf_state = 'code'
        elif pf_n == '//':
            pf_state = 'line'
            pf_i += 1
        elif pf_n == '/*':
            pf_state = 'block'
            pf_i += 1
        elif pf_c in ('"', "'"):
            pf_state = pf_c
        elif pf_c == '{':
            pf_depth += 1
        elif pf_c == '}':
            pf_depth -= 1
            if pf_depth == 0:
                return pf_text[pf_begin:pf_i + 1]
        pf_i += 1
    raise RuntimeError('unterminated function')



pf_common = r'''
#include "pf_Clock.h"
#include "pf_ReplyDeadline.h"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
using std::pair;
'''

pf_probe_types = r'''
using CoinBigIndex = long;
constexpr int OsiDoReducePrint = 1;
constexpr int OsiHintTry = 1;
static double pf_observedLimit = -1.0;
// the engine's verdict on the solve (CLP: 0 optimal, 1 primal infeasible, 3 stopped; secondary 9: by its wall limit) and
// whether the wall clock had passed the deadline when the solve returned -- set per case
static int g_status = 0, g_secondary = 0;
static bool g_clockPast = false;
struct pf_FakeClp {
    double pf_limit = -1.0;
    void setMaximumWallSeconds(double pf_value) { pf_limit = pf_value; }
    bool hitMaximumIterations() const { return g_clockPast; }
    int status() const { return g_status; }
    int secondaryStatus() const { return g_secondary; }
};
struct pf_FakeHandler { void setLogLevel(int) {} };
class CoinPackedVector {
public:
    void insert(int, double) {}
};
class CoinPackedMatrix {
public:
    CoinPackedMatrix(bool, const int*, const int*, const double*, CoinBigIndex) {}
    CoinPackedMatrix(bool, int, int) {}
    void setDimensions(int, int) {}
    void appendCol(const CoinPackedVector&) {}
};
struct pf_LedgerEntry { std::vector<std::pair<int, double>> reply; };
class OsiSolverInterface {
public:
    virtual ~OsiSolverInterface() = default;
    virtual void initialSolve() = 0;
    virtual void resolve() = 0;
    virtual bool isProvenOptimal() const = 0;
};
class OsiClpSolverInterface : public OsiSolverInterface {
public:
    pf_FakeClp pf_model;
    pf_FakeHandler pf_handler;
    pf_FakeClp* getModelPtr() { return &pf_model; }
    pf_FakeHandler* messageHandler() { return &pf_handler; }
    void setHintParam(int, bool, int) {}
    void loadProblem(const CoinPackedMatrix&, const double*, const double*, const double*, const double*, const double*) {}
    void initialSolve() override { pf_observedLimit = pf_model.pf_limit; }
    void resolve() override { initialSolve(); }
    bool isProvenOptimal() const override { return g_status == 0; }
    bool isProvenPrimalInfeasible() const { return g_status == 1; }
    bool isProvenDualInfeasible() const { return false; }
    double getObjValue() const { return 5.0; }
    const double* getColSolution() const { static const double pf_solution[8] = {0.0}; return pf_solution; }
    int getNumRows() const { return 1; }
};
struct pf_GatheredModel {
    std::vector<std::string> colNames;
    std::vector<int> colInt;
    std::vector<double> colLB, colUB, rowLB, rowUB;
    std::vector<std::vector<pair<int, double>>> rows;
};
struct pf_GatheredModels { std::map<int, pf_GatheredModel> byBlock; };
namespace pfDecomp_ns { struct IdxAndFn { int idx = 0; }; }
struct pf_OracleMipResult {
    bool havePoint = false, proven = false, polishOk = false;
    double polished = 0.0, objective = 0.0;
    std::string status;
};
inline bool pf_ContractModelProbeCapSet() { return false; }
inline double pf_ContractModelProbeCapSeconds() { return 1.0; }
inline double pf_OracleEngineSecondsFor(long) { return 300.0; }   // the default form: never the probe's
static double g_namedLimit = 0.0;
inline double pf_OracleEngineSecondsNamed() { return g_namedLimit; }
template<class... pf_Args> void pf_OracleMipSolve(pf_Args&&...) {}
class pf_DecompApp {
public:
    pf_GatheredModels* m_Gathered_ptr = nullptr;
    std::vector<double> m_DualRc;
    std::unordered_map<int, std::vector<pfDecomp_ns::IdxAndFn>> m_RedCostX_idx;
    std::unordered_map<std::string, int> m_fn_2_col;
    double oracleMipCapHere() const { return 1.0; }
    bool probeShippedMin(int, double&, std::string&, double&, std::string&);
};
'''

pf_main = r"""
int main() {
    pf_GatheredModels pf_models;
    pf_GatheredModel& pf_model = pf_models.byBlock[0];
    pf_model.colNames = {"x"};
    pf_model.colInt = {0};
    pf_model.colLB = {0.0}; pf_model.colUB = {10.0};
    pf_model.rowLB = {0.0}; pf_model.rowUB = {10.0};
    pf_model.rows = {{{0, 1.0}}};
    pf_DecompApp pf_app;
    pf_app.m_Gathered_ptr = &pf_models;
    pf_app.m_DualRc = {1.0};
    pf_app.m_RedCostX_idx[0] = {{0}};
    pf_app.m_fn_2_col["x"] = 0;
    bool pf_ok = true;
    for (const double pf_named : {1.0, 0.0})
    {
        g_namedLimit = pf_named;
        pf_observedLimit = -2.0;
        double pf_value = 0.0, pf_ms = 0.0;
        std::string pf_kind, pf_why;
        const bool pf_have = pf_app.probeShippedMin(0, pf_value, pf_kind, pf_ms, pf_why);
        const double pf_expected = pf_named > 0.0 ? pf_named : -1.0;   // -1: no limit filed
        const bool pf_case = pf_have && pf_value == 5.0 && pf_kind == "lp" && pf_observedLimit == pf_expected;
        std::cout << "named_limit=" << pf_named << " limit_at_entry=" << pf_observedLimit << " expected=" << pf_expected
                  << " ok=" << pf_case << '\n';
        pf_ok = pf_ok && pf_case;
    }
    // Under a limit below the engine's first check of its deadline the clock has passed it whatever ended the solve: the
    // engine's own verdict decides whether the limit ended it, and a check it ended names the model not solved, with the
    // limit; a solve the engine ended otherwise keeps its own reason.
    g_namedLimit = 1.0e-9;
    g_clockPast = true;
    for (const int pf_verdict : {3, 1})
    {
        g_status = pf_verdict;
        g_secondary = pf_verdict == 3 ? 9 : 0;
        double pf_value = 0.0, pf_ms = 0.0;
        std::string pf_kind, pf_why;
        const bool pf_have = pf_app.probeShippedMin(0, pf_value, pf_kind, pf_ms, pf_why);
        const std::string pf_wanted = pf_verdict == 3 ? "model_not_solved;limit_s=1e-09" : "lp_infeasible";
        const bool pf_case = !pf_have && pf_why == pf_wanted;
        std::cout << "named_limit=1e-09 engine_status=" << g_status << " secondary=" << g_secondary << " clock_past=1 why="
                  << pf_why << " expected=" << pf_wanted << " ok=" << pf_case << '\n';
        pf_ok = pf_ok && pf_case;
    }
    // THE LEAST-DEVIATION MIX KEEPS ITS VERDICT: under the named limit the engine ends the mix's solve by its wall limit
    // (status 3, secondary 9): no mix is returned and the limit is kept beside it; one it ended otherwise keeps none.
    {
        const std::map<int, double> pf_part = {{0, 1.0}, {1, 0.0}};
        pf_LedgerEntry pf_a, pf_b;
        pf_a.reply = {{0, 1.0}};
        pf_b.reply = {{1, 1.0}};
        const std::vector<const pf_LedgerEntry*> pf_entries = {&pf_a, &pf_b};
        g_namedLimit = 1.0e-9;
        g_clockPast = true;
        for (const int pf_verdict : {3, 1})
        {
            g_status = pf_verdict;
            g_secondary = pf_verdict == 3 ? 9 : 0;
            double pf_t = 0.0, pf_worstDev = 0.0;
            int pf_worstCol = -1, pf_positive = 0;
            std::vector<double> pf_mu;
            bool pf_limitEnded = pf_verdict != 3;
            const bool pf_solved = pfLedgerMinDeviation(pf_part, pf_entries, pf_t, pf_worstCol, pf_worstDev, pf_positive,
                                                           &pf_mu, false, &pf_limitEnded);
            const bool pf_case = !pf_solved && pf_limitEnded == (pf_verdict == 3);
            std::cout << "mix engine_status=" << g_status << " secondary=" << g_secondary << " solved=" << pf_solved
                      << " limit_ended=" << pf_limitEnded << " ok=" << pf_case << '\n';
            pf_ok = pf_ok && pf_case;
        }
        // the hull check: its first LP proven infeasible (the limit did not end it), its mix ended by the limit
        const bool pf_hullLimitEnded = false, pf_leastSolved = false, pf_leastLimitEnded = true;
        const bool pf_noClaim = PF_HULL_NO_CLAIM;
        std::cout << "hull first_lp_limit_ended=0 mix_solved=0 mix_limit_ended=1 no_claim=" << pf_noClaim
                  << " (model_not_solved;limit_s=, never not_in_replied_hull)" << '\n';
        pf_ok = pf_ok && pf_noClaim;
    }
    return pf_ok ? 0 : 1;
}
"""


pf_parser = argparse.ArgumentParser()
pf_parser.add_argument("--source", required=True)
pf_parser.add_argument("--compiler", default="c++")
pf_args = pf_parser.parse_args()
pf_text = pathlib.Path(pf_args.source).read_text()
pf_root = pathlib.Path(pf_args.source).resolve().parent
pf_mix = pf_body(pf_text, "static bool pfLedgerMinDeviation(")
if "bool* limitEnded" not in pf_mix[:pf_mix.index("{")]:
    print("RED the least-deviation mix's solve keeps no verdict of its own: a mix the limit ended reads as not_in_replied_hull")
    raise SystemExit(1)
pf_condition = None
for pf_line in pf_text.splitlines():
    pf_stripped = pf_line.strip()
    if pf_stripped.startswith("if (") and "pf_hullLimitEnded && !pf_leastSolved" in pf_stripped:
        pf_condition = pf_stripped[len("if "):]
if pf_condition is None:
    raise SystemExit("the hull check's no-claim condition is not in the source")
pf_cpp = pf_common + pf_probe_types + "#define PF_HULL_NO_CLAIM " + pf_condition + "\n" + pf_body(pf_text, "static bool pfSolveFusedClp(")
pf_cpp += "\n" + pf_body(pf_text, "bool pf_DecompApp::probeShippedMin(") + "\n" + pf_mix + pf_main
with tempfile.TemporaryDirectory(prefix="pf_aux_cap_") as pf_dir:
    pf_source = pathlib.Path(pf_dir) / "pf_test.cpp"
    pf_binary = pathlib.Path(pf_dir) / "pf_test"
    pf_source.write_text(pf_cpp)
    subprocess.run([pf_args.compiler, "-std=c++17", "-O0", "-I", str(pf_root), str(pf_source), "-o", str(pf_binary)], check=True)
    raise SystemExit(subprocess.run([str(pf_binary)], check=False).returncode)
