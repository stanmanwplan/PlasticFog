#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_WarmSourceCoordinates_Tests.py -- a retained basis point built with tiny coordinates replays with them, a distinct
# tiny point keeps its own key, and a block only the basis ledger holds is seeded: the warm seeding, compiled.
#   pf_WarmSourceCoordinates_Tests.py <source root>
"""Compile the supplied warm-cache function bodies with small dependency doubles.

This tests the source's storage/replay operations, not DIP solving or DDS.
Run with the repository root as the first argument; a C++17 compiler is required.
"""
import os as pf_os
import pathlib
import subprocess
import sys
import tempfile


def pf_braced(pf_text, pf_anchor, pf_semicolon=False):
    pf_start = pf_text.index(pf_anchor)
    pf_pos = pf_text.index("{", pf_start)
    pf_depth = 0
    pf_state = "code"
    while pf_pos < len(pf_text):
        pf_ch = pf_text[pf_pos]
        pf_next = pf_text[pf_pos:pf_pos + 2]
        if pf_state == "line":
            if pf_ch == "\n":
                pf_state = "code"
        elif pf_state == "block":
            if pf_next == "*/":
                pf_state = "code"
                pf_pos += 1
        elif pf_state in ("string", "char"):
            if pf_ch == "\\":
                pf_pos += 1
            elif (pf_state == "string" and pf_ch == '"') or (pf_state == "char" and pf_ch == "'"):
                pf_state = "code"
        elif pf_next == "//":
            pf_state = "line"
            pf_pos += 1
        elif pf_next == "/*":
            pf_state = "block"
            pf_pos += 1
        elif pf_ch == '"':
            pf_state = "string"
        elif pf_ch == "'":
            pf_state = "char"
        elif pf_ch == "{":
            pf_depth += 1
        elif pf_ch == "}":
            pf_depth -= 1
            if pf_depth == 0:
                pf_end = pf_pos + 1
                if pf_semicolon:
                    assert pf_text[pf_end] == ";"
                    pf_end += 1
                return pf_text[pf_start:pf_end]
        pf_pos += 1
    raise ValueError(pf_anchor)


PF_PRELUDE = r'''
#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <list>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
using namespace std;
#define Debug_Output 0
#define PF_RETURN_ERROR_NATIVE(pf_result, ...) return pf_result
#define PF_LOG_WARNING_NATIVE(...) do {} while (false)
using pf_RawClock = std::chrono::steady_clock;
namespace pfVar_ns {
struct var { string fullName; double pf_value = 0.0; unsigned long long id = 0; };
struct subprobSolutionVars { vector<var> varValues; };
using DecompVarList = subprobSolutionVars;
}
namespace pfDecomp_ns { struct IdxAndFn { int idx; string fn; }; }
double pf_VarValueToDouble(const pfVar_ns::var& pf_v) { return pf_v.pf_value; }
bool pfIsZero(double pf_v) { return fabs(pf_v) <= 1.0e-8; }
bool pf_EmptyReplyEnabled() { return false; }
bool pf_ReplyIsOriginColumn(bool, bool, const string&) { return false; }
bool pf_RemoteNoFallbackAudit() { return false; }
bool pf_WarmKeepBasisEnabled() { return true; }
bool pf_WarmMidsEnabled() { return true; }
bool pf_OracleEnabled() { return false; }
bool pf_OracleSeeds() { return false; }
bool pf_ContractWindowGatheredWanted() { return false; }
bool pf_ContractMidRefusedTruncates() { return true; }
double pf_MidBudgetSeconds() { return 0.0; }
bool pf_MidBudgetSAutoEnabled() { return false; }
long pf_WarmTopK() { return 4; }
size_t pf_PoolCapPerBlock() { return 512U; }
struct pf_TestContract { bool active = false; };
pf_TestContract& pf_AppContractState() { static pf_TestContract pf_v; return pf_v; }
const string& pfReducedCostTracePath() { static string pf_v; return pf_v; }
string pfReducedCostTraceFile(const string& pf_p, unsigned long long) { return pf_p; }
void pfOpenReducedCostTrace(ofstream&, const string&) {}
enum DecompSolverStatus { DecompSolStatNoSolution, DecompSolStatOptimal };
enum { DecompVar_Point };
string pfPointKey(const vector<int>&, const vector<double>&);
struct CoinPackedVector {
    vector<int> pf_indices;
    vector<double> pf_values;
    int getNumElements() const { return static_cast<int>(pf_indices.size()); }
    const int* getIndices() const { return pf_indices.data(); }
    const double* getElements() const { return pf_values.data(); }
};
struct DecompVar {
    CoinPackedVector m_s;
    double pf_reduced, pf_original;
    int pf_block = -1, pf_column = 0;
    DecompVar(const vector<int>& pf_i, const vector<double>& pf_v, double pf_r, double pf_o, int)
        : m_s{pf_i, pf_v}, pf_reduced(pf_r), pf_original(pf_o) {}
    void setBlockId(int pf_b) { pf_block = pf_b; }
    int getBlockId() const { return pf_block; }
    int getColMasterIndex() const { return pf_column; }
    double getOriginalCost() const { return pf_original; }
    string getStrHash() const { return pfPointKey(m_s.pf_indices, m_s.pf_values); }
    double pf_at(int pf_j) const {
        for (size_t pf_k = 0; pf_k < m_s.pf_indices.size(); ++pf_k)
            if (m_s.pf_indices[pf_k] == pf_j) return m_s.pf_values[pf_k];
        return 0.0;
    }
};
using DecompVarList = list<DecompVar*>;
struct DecompApp { int generateInitVars(DecompVarList&) { return 0; } };
struct DecompAlgo { vector<double> pf_lam; DecompVarList pf_vars; };
struct pf_AlgoPeek {
    static vector<double> DecompAlgo::* primMember() { return &DecompAlgo::pf_lam; }
    static DecompVarList DecompAlgo::* varsMember() { return &DecompAlgo::pf_vars; }
};
enum class pf_PointReading { Empty, Origin, Point, Unreadable };
bool pf_UnreadableReading = false;
bool pf_ReadingIsAPoint(pf_PointReading pf_reading) {
    return pf_reading == pf_PointReading::Point || pf_reading == pf_PointReading::Origin;
}
pf_PointReading pf_ReadReplyPoint(const pfVar_ns::subprobSolutionVars& pf_costs,
                    const unordered_map<string, int>& pf_names, const vector<char>* pf_own,
                    vector<int>& pf_indices, vector<double>& pf_values) {
    pf_indices.clear(); pf_values.clear();
    if (pf_UnreadableReading) return pf_PointReading::Unreadable;
    if (pf_costs.varValues.empty()) return pf_PointReading::Empty;
    for (const auto& pf_v : pf_costs.varValues) {
        if (!isfinite(pf_v.pf_value)) return pf_PointReading::Unreadable;
        if (pfIsZero(pf_v.pf_value)) continue;
        auto pf_it = pf_names.find(pf_v.fullName);
        if (pf_it == pf_names.end()) return pf_PointReading::Unreadable;
        if (pf_own && !(*pf_own)[pf_it->second]) continue;
        pf_indices.push_back(pf_it->second); pf_values.push_back(pf_v.pf_value);
    }
    return pf_indices.empty() ? pf_PointReading::Origin : pf_PointReading::Point;
}
bool pfExtractPoint(const pfVar_ns::subprobSolutionVars& pf_costs,
                    const unordered_map<string, int>& pf_names, const vector<char>* pf_own,
                    vector<int>& pf_indices, vector<double>& pf_values) {
    return pf_ReadReplyPoint(pf_costs, pf_names, pf_own, pf_indices, pf_values) == pf_PointReading::Point;
}
'''

PF_APP = r'''
struct pf_WarmBasis {
    map<int, vector<pf_PooledPoint>> points;
    unsigned long campaignsRecorded = 0, basicTotal = 0, basicNoKey = 0;
};
struct pf_TestOracleStats {
    string status;
    unsigned long basisKept = 0, basisDup = 0, basisMissing = 0, basisSeeded = 0;
    unsigned long basisRecorded = 0, basisNoKey = 0, buildRefused = 0, seeded = 0;
};
struct pf_TestManager { long long campaignHeldMs() { return 0; } };
struct pf_DecompApp : DecompApp {
    unordered_map<int, vector<pfDecomp_ns::IdxAndFn>> m_RedCostX_idx{{1, {{0, "x"}, {1, "y"}}}};
    unordered_map<string, int> m_fn_2_col{{"x", 0}, {"y", 1}};
    vector<char> pf_mask{1, 1};
    vector<double> pf_objective{1.0e9, 2.0};
    double* m_objective = pf_objective.data();
    bool m_SeedKeepTiny = false, m_DenseSizeKnown = false;
    size_t m_DenseSize = 0;
    unsigned long long m_RmpServiceId = 1, m_BatchRound = 1;
    map<int, set<string>> m_OwnedHash, m_PoolOffered;
    mutex m_OriginProposedMutex;
    set<int> m_OriginProposedBlocks, m_SeededSliceKeepsEveryEntry;
    map<string, pf_PooledPoint> m_PointOfHash;
    map<int, pfVar_ns::subprobSolutionVars> m_LastBuilt, m_SeededSlice;
    pf_ColumnPool* m_MidPool_ptr = nullptr;
    pf_WarmBasis* m_WarmBasis_ptr = nullptr;
    pf_TestManager* m_SolverManager_ptr = nullptr;
    pf_WarmCampaignStats m_Warm;
    pf_TestOracleStats m_OracleStats;
    string m_OracleCampaign = "1";
    bool m_CampaignStartSet = false, m_MipCertifiable = false;
    pf_RawClock::time_point m_CampaignStart;
    long long m_CampaignStartHeldMs = 0;
    unsigned long m_WarmTopKDropped = 0;
    void* m_Oracle_ptr = nullptr;
    set<string> m_OracleSeededHash;
    void recordDegradedBlock(int, unsigned long long, const string&) {}
    const vector<char>* ownColumnsOfBlock(int) { return &pf_mask; }
    bool oraclePlacedHere() { return false; }
    bool oracleRestrictedHere() { return false; }
    int oracleSeed(DecompVarList&) { return 0; }
    void windowGatherForBound() {}
    size_t denseVectorSize();
    DecompSolverStatus buildVarForBlock(int, const double*, unsigned long long,
        const pfVar_ns::subprobSolutionVars&, list<DecompVar*>&, const string& = "");
    int generateInitVars(DecompVarList&);
    void recordBasis(DecompAlgo*);
    void dropWarmPointsOfBlock(int);
    void pf_seed(DecompVarList&, const pfVar_ns::subprobSolutionVars&, bool);
};
'''

PF_MAIN = r'''
int main(int pf_argc, char** pf_argv) {
    if (pf_argc != 2) return 2;
    const string pf_mode = pf_argv[1];
    const bool pf_tiny = pf_mode == "tiny" || pf_mode == "tiny_only" || pf_mode == "dedup"
        || pf_mode == "tiny_distinct" || pf_mode == "unreadable";
    pf_UnreadableReading = (pf_mode == "unreadable");
    const bool pf_origin = pf_mode == "origin";
    const double pf_x = pf_origin ? 0.0 : (pf_tiny ? 5.0e-9 : 0.25);
    const double pf_y = (pf_origin || pf_mode == "tiny_only") ? 0.0 : 1.0;
    pfVar_ns::subprobSolutionVars pf_reply;
    pf_reply.varValues = {{"x", pf_x, 0}, {"y", pf_y, 1}};
    pf_ColumnPool pf_pool;
    if (pf_mode != "basis_only") {
        pfVar_ns::subprobSolutionVars pf_neighbor;
        pf_neighbor.varValues = {{"x", 1.0, 0}, {"y", 0.0, 1}};
        pf_pool.add(1, "0:1;", pf_neighbor);
    }
    pf_WarmBasis pf_basis;
    pf_DecompApp pf_previous;
    pf_previous.m_WarmBasis_ptr = &pf_basis;
    DecompVarList pf_old;
    pf_previous.pf_seed(pf_old, pf_reply, pf_tiny);
    DecompAlgo pf_algo;
    pf_algo.pf_vars = pf_old;
    pf_algo.pf_lam = {1.0};
    pf_previous.recordBasis(&pf_algo);
    pf_DecompApp pf_current;
    pf_current.pf_objective = {2.0e9, 3.0};
    pf_current.m_objective = pf_current.pf_objective.data();
    pf_current.m_WarmBasis_ptr = &pf_basis;
    pf_current.m_MidPool_ptr = &pf_pool;
    DecompVarList pf_new;
    if (pf_mode == "dedup") pf_current.pf_seed(pf_new, pf_reply, true);
    if (pf_mode == "tiny_distinct") {
        pfVar_ns::subprobSolutionVars pf_other = pf_reply;
        pf_other.varValues[0].pf_value = 7.0e-9;
        pf_current.pf_seed(pf_new, pf_other, true);
    }
    pf_current.generateInitVars(pf_new);
    double pf_replayed_x = -1.0, pf_replayed_cost = -1.0;
    unsigned pf_matches = 0;
    for (const DecompVar* pf_v : pf_new) {
        if (pf_v->pf_at(1) == pf_y && pf_v->pf_at(0) != 1.0) {
            ++pf_matches;
            pf_replayed_x = pf_v->pf_at(0);
            pf_replayed_cost = pf_v->getOriginalCost();
        }
    }
    cout << setprecision(17)
         << "PF_WARM_SOURCE mode=" << pf_mode << " basis=" << pf_basis.points[1].size()
         << " seeded=" << pf_current.m_OracleStats.basisSeeded
         << " total=" << pf_new.size() << " matches=" << pf_matches
         << " x=" << pf_replayed_x << " cost=" << pf_replayed_cost
         << " residual=" << ((pf_replayed_x < 0.0) ? -1.0 : fabs(1.0e9 * pf_replayed_x - 1.0e9 * pf_x))
         << " mode_reset=" << (!pf_current.m_SeedKeepTiny ? 1 : 0) << '\n';
    for (DecompVar* pf_v : pf_old) delete pf_v;
    for (DecompVar* pf_v : pf_new) delete pf_v;
}
'''


def pf_program(pf_root):
    pf_cpp = (pf_root / "pf_DecompApp.cpp").read_text()
    pf_pool = (pf_root / "pf_MidPool.h").read_text()
    pf_warm = (pf_root / "pf_WarmMids.h").read_text()
    pf_parts = [PF_PRELUDE]
    pf_parts.append(pf_braced(pf_pool, "struct pf_PooledPoint", True))
    pf_parts.append(pf_braced(pf_pool, "class pf_ColumnPool", True))
    pf_parts.append(pf_braced(pf_warm, "struct pf_WarmCampaignStats", True))
    pf_parts.append(PF_APP)
    # the block list the warm seeding visits, where the product names it in its own helper (pf_OracleConfirm.h)
    pf_oracle2 = (pf_root / "pf_OracleConfirm.h").read_text()
    if "inline std::vector<int> pf_WarmSeedBlocks(" in pf_oracle2:
        pf_at = pf_oracle2.index("inline std::vector<int> pf_WarmSeedBlocks(")
        pf_parts.append("#include <algorithm>\n" + pf_oracle2[pf_at:pf_oracle2.index("\n}\n", pf_at) + 3])
    for pf_anchor in (
        "std::string pfPointKey(",
        "std::size_t pf_DecompApp::denseVectorSize()",
        "DecompSolverStatus pf_DecompApp::buildVarForBlock(",
        "int pf_DecompApp::generateInitVars(",
        "void pf_DecompApp::recordBasis(",
    ):
        pf_parts.append(pf_braced(pf_cpp, pf_anchor))
    pf_seed = pf_braced(pf_cpp, "const auto seedSlice =", True)
    pf_parts.append(r'''
void pf_DecompApp::pf_seed(DecompVarList& initVars,
                          const pfVar_ns::subprobSolutionVars& pf_reply, bool keepTinyEntries) {
    const vector<double> zeroRedCost(3U, 0.0);
    auto& st = m_OracleStats;
    ostringstream perBlock;
    map<int, vector<DecompVar*>> seedVarsOfBlock;
''' + pf_seed + "\nseedSlice(1, pf_reply);\n}\n")
    pf_parts.append(PF_MAIN)
    return "\n".join(pf_parts)


def pf_main():
    pf_root = pathlib.Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="pf_warm_") as pf_tmp:
        pf_dir = pathlib.Path(pf_tmp)
        pf_source = pf_dir / "warm.cpp"
        pf_source.write_text(pf_program(pf_root))
        subprocess.run([pf_os.environ.get("CXX", "c++"), "-std=c++17", "-O0", str(pf_source), "-o", str(pf_dir / "warm")], check=True)
        pf_expected = {
            "tiny": (1, 1, 2, 1, 5e-9, 13.0, 0.0),
            "tiny_only": (1, 1, 2, 1, 5e-9, 10.0, 0.0),
            "basis_only": (1, 1, 1, 1, 0.25, 500000003.0, 0.0),
            "normal": (1, 1, 2, 1, 0.25, 500000003.0, 0.0),
            "origin": (0, 0, 1, 0, -1.0, -1.0, -1.0),
            "dedup": (1, 0, 2, 1, 5e-9, 13.0, 0.0),
            "tiny_distinct": (1, 1, 3, 2, 5e-9, 13.0, 0.0),
            "unreadable": (0, 0, 1, 0, -1.0, -1.0, -1.0),
        }
        pf_failed = []
        pf_selected = sys.argv[2:] or list(pf_expected)
        for pf_mode in pf_selected:
            if pf_mode not in pf_expected:
                raise ValueError(pf_mode)
        for pf_mode, pf_want in pf_expected.items():
            if pf_mode not in pf_selected:
                continue
            pf_done = subprocess.run([str(pf_dir / "warm"), pf_mode], text=True, capture_output=True, check=True)
            pf_line = next(pf_line for pf_line in pf_done.stdout.splitlines() if pf_line.startswith("PF_WARM_SOURCE "))
            print(pf_line)
            pf_fields = dict(pf_field.split("=", 1) for pf_field in pf_line.split()[1:])
            pf_got = tuple(float(pf_fields[pf_key]) for pf_key in ("basis", "seeded", "total", "matches", "x", "cost", "residual"))
            if pf_got != pf_want or pf_fields["mode_reset"] != "1":
                pf_failed.append(pf_mode)
        print("PF_WARM_SOURCE verdict=" + ("GREEN" if not pf_failed else "RED") + " failed=" + ",".join(pf_failed))
        return 0 if not pf_failed else 1


if __name__ == "__main__":
    sys.exit(pf_main())