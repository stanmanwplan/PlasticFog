#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_IntegerLiftConfirmation_Tests.py -- a mixed ledger point is confirmed only by asking every mid child for an integer
# lift; a single stored point keeps its witness; integer endpoints confirm as before: the confirmation compiled.
#   pf_IntegerLiftConfirmation_Tests.py <source root>
import pathlib
import subprocess
import sys
import tempfile

pf_root = pathlib.Path(sys.argv[1])
pf_source = (pf_root / 'pf_DecompApp.cpp').read_text()
def pf_extract(pf_start, pf_end):
    pf_at = pf_source.index(pf_start)
    return pf_source[pf_at:pf_source.index(pf_end, pf_at)]
pf_strict = pf_extract('bool pf_DecompApp::strictPoint(', '\nconst pf_CandidateInfo& pf_DecompApp::checkCandidate(')
pf_confirm = pf_extract('pf_ConfirmVerdict pf_DecompApp::candidateConfirmCheck(', '\n// A2: this campaign answers a re-ask:')
pf_contract = (pf_root / 'pf_Contract.h').read_text()
pf_rule_start = pf_contract.index('inline bool pf_ContractColumnStandsForPart(')
pf_rule_end = pf_contract.index('{', pf_rule_start) + 1
pf_depth = 1
while pf_depth:
    pf_depth += {'{': 1, '}': -1}.get(pf_contract[pf_rule_end], 0)
    pf_rule_end += 1
pf_rule = pf_contract[pf_rule_start:pf_rule_end]   # the parent's 'stands for', which the confirmation applies
pf_cpp = r'''
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <deque>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
using pf_RawClock = std::chrono::steady_clock;
struct CoinShallowPackedVector {
    std::vector<int> pf_index;
    std::vector<double> pf_value;
    int getNumElements() const { return static_cast<int>(pf_index.size()); }
    const int* getIndices() const { return pf_index.data(); }
    const double* getElements() const { return pf_value.data(); }
};
struct CoinPackedVector : CoinShallowPackedVector {
    void insert(int pf_i, double pf_v) { pf_index.push_back(pf_i); pf_value.push_back(pf_v); }
};
struct CoinPackedMatrix {
    std::vector<CoinPackedVector> pf_rows;
    int pf_columns = 0;
    CoinPackedMatrix(bool = false, int = 0, int = 0) {}
    void setDimensions(int pf_n, int pf_m) { pf_rows.resize(pf_n); pf_columns = pf_m; }
    void appendCol(const CoinPackedVector& pf_c) {
        for (int pf_i = 0; pf_i < pf_c.getNumElements(); ++pf_i)
            pf_rows.at(pf_c.getIndices()[pf_i]).insert(pf_columns, pf_c.getElements()[pf_i]);
        ++pf_columns;
    }
    int getNumRows() const { return static_cast<int>(pf_rows.size()); }
    CoinShallowPackedVector getVector(int pf_i) const { return pf_rows.at(pf_i); }
};
struct DecompConstraintSet {
    CoinPackedMatrix pf_matrix;
    CoinPackedMatrix* M = &pf_matrix;
    std::vector<double> colLB, colUB, rowLB, rowUB;
    std::vector<int> integerVars, m_sparseToOrig;
    std::vector<std::string> pf_rowNames;
    int nBaseRowsOrig = 0;
    int getNumCols() const { return static_cast<int>(colLB.size()); }
    int getNumRows() const { return pf_matrix.getNumRows(); }
    bool isSparse() const { return false; }
    const std::vector<std::string>& getRowNames() const { return pf_rowNames; }
};
struct DecompModel {
    DecompConstraintSet* pf_model = nullptr;
    DecompConstraintSet* getModel() const { return pf_model; }
};
struct ClpSimplex {
    int status() const { return 0; }
    int secondaryStatus() const { return 0; }
    double sumPrimalInfeasibilities() const { return 0; }
    int numberPrimalInfeasibilities() const { return 0; }
};
constexpr int OsiPrimalTolerance = 0;
struct OsiClpSolverInterface {
    struct pf_Handler { void setLogLevel(int) {} } pf_handler;
    bool pf_ok = false;
    std::vector<double> pf_solution;
    ClpSimplex pf_model;
    pf_Handler* messageHandler() { return &pf_handler; }
    void setDblParam(int, double) {}
    void loadProblem(const CoinPackedMatrix& pf_m, const double* pf_l, const double* pf_u,
                     const double*, const double* pf_rl, const double* pf_ru) {
        if (pf_m.pf_columns != 2) throw std::runtime_error("This fixture requires exactly two hull columns");
        double pf_lo = std::max(pf_l[0], 1.0 - pf_u[1]);
        double pf_hi = std::min(pf_u[0], 1.0 - pf_l[1]);
        for (int pf_r = 0; pf_r < pf_m.getNumRows(); ++pf_r) {
            double pf_a[2] = {0, 0};
            const auto pf_row = pf_m.getVector(pf_r);
            for (int pf_k = 0; pf_k < pf_row.getNumElements(); ++pf_k)
                pf_a[pf_row.getIndices()[pf_k]] += pf_row.getElements()[pf_k];
            const double pf_d = pf_a[0] - pf_a[1];
            if (pf_d == 0) {
                if (pf_a[1] < pf_rl[pf_r] || pf_a[1] > pf_ru[pf_r]) { pf_lo = 1; pf_hi = 0; }
                continue;
            }
            double pf_v0 = (pf_rl[pf_r] - pf_a[1]) / pf_d;
            double pf_v1 = (pf_ru[pf_r] - pf_a[1]) / pf_d;
            if (pf_v0 > pf_v1) std::swap(pf_v0, pf_v1);
            pf_lo = std::max(pf_lo, pf_v0); pf_hi = std::min(pf_hi, pf_v1);
        }
        pf_ok = pf_lo <= pf_hi;
        const double pf_mu = (pf_lo + pf_hi) / 2;
        pf_solution = {pf_mu, 1 - pf_mu};
    }
    void initialSolve() {}
    bool isProvenOptimal() const { return pf_ok; }
    bool isProvenPrimalInfeasible() const { return !pf_ok; }
    bool isAbandoned() const { return false; }
    int getIterationCount() const { return 0; }
    const double* getColSolution() const { return pf_solution.data(); }
    ClpSimplex* getModelPtr() { return &pf_model; }
};
// the oracle's bounded solve under its named engine limit, reduced to this fixture: no limit is named, so the solve
// is the plain cold one and never ends on a limit
inline double pf_OracleEngineSecondsNamed() { return 0.0; }
static bool pfSolveFusedClp(OsiClpSolverInterface* pf_si, bool, double) { pf_si->initialSolve(); return false; }
struct pf_LedgerEntry { std::vector<std::pair<int,double>> full, reply; bool seed = false; };
struct pf_ConfirmVerdict {
    bool confirmed = false, unsound = false, timedOut = false;
    double worstResidual = 0, recurseMs = 0;
    std::string worstRow, why;
    unsigned long namesGiven = 0, unknownNames = 0, rowsChecked = 0;
    unsigned long childrenAsked = 0, childrenConfirmed = 0, childrenTimedOut = 0, childrenDeclined = 0;
    int depth = 1, declinedDepth = 0;
    unsigned long long decliningNode = 0;
};
namespace pfDecomp_ns { struct IdxAndFn { int idx; std::string fn; }; }
namespace pfVar_ns {
    enum class varType { REAL };
    struct var { unsigned long long id = 0; std::string fullName; varType type = varType::REAL;
                 struct { long double realValue = 0; } value; };
    struct subprobSolutionVars { std::vector<var> varValues; };
}
struct pf_ContractState { double requestScale = 0; unsigned long requestScaleUsed = 0; bool active = false; };
pf_ContractState& pf_AppContractState() { static pf_ContractState pf_s; return pf_s; }
double pf_EnginePointAccept() { return 0; }
double pf_ContractCandidateRowTolScale() { return 1e-9; }
double pf_ContractIntTol() { return 1e-6; }
bool pf_ContractCopyRowRule() { return false; }
bool pf_ContractLedgerLeastDeviation() { return false; }
bool pf_LedgerDiag() { return false; }
long pf_ConfirmWaitMs() { return 5000; }
constexpr const char* PF_ORACLE_CONFIRMED_TOKEN = "confirmed";
constexpr const char* PF_ORACLE_STALE_WORD = ";stale";
template<class... pf_Args> void pfLedgerDiagDecline(pf_Args&&...) {}
bool pfLedgerMinDeviation(const std::map<int,double>&,
    const std::vector<const pf_LedgerEntry*>&,double&,int&,double&,int&,std::vector<double>*,bool = false,
    bool* limitEnded = nullptr) { if (limitEnded != nullptr) *limitEnded = false; return false; }
class pf_DecompApp {
public:
    void pf_forgetChildModel(int) {}   // the stale path's retirement, not entered by these cases
    struct pf_TestOracle { void dropAssembled() {} };
    pf_TestOracle* m_Oracle_ptr = nullptr;   // the root's fused oracle, dropped on a stale reply: none here
    DecompModel m_modelCore;
    std::map<int, DecompModel> m_modelRelax;
    std::unordered_map<std::string,int> m_fn_2_col;
    std::unordered_map<int,std::vector<pfDecomp_ns::IdxAndFn>> m_RedCostX_idx;
    unsigned long long m_RmpServiceId = 0;
    bool m_ReadinessAwaited = false;
    std::map<int,pf_DecompApp*> pf_children;
    std::deque<pf_LedgerEntry> pf_ledger;
    struct pf_Copy { unsigned long long child = 0; };
    const CoinPackedMatrix* rowOrdered(CoinPackedMatrix* pf_m) { return pf_m; }
    pf_Copy copyRowBlock(int) { return {}; }
    bool copyRowViolation(int,const double*,int,double&,double&,std::string&,double&,double&,double&) { return false; }
    bool oracleChildIsMid(int pf_b) const { return pf_children.count(pf_b) != 0; }
    std::vector<int> blocksWithMidChildren() {
        std::vector<int> pf_result;
        for (const auto& pf_c : pf_children) pf_result.push_back(pf_c.first);
        return pf_result;
    }
    void awaitRemoteChildren(const std::vector<int>&,const char*) { m_ReadinessAwaited = true; }
    bool strictPoint(const double*,int,double&,double&,std::string&);
    pf_ConfirmVerdict candidateConfirmCheck(const std::vector<std::pair<std::string,double>>&,
        double,const std::deque<pf_LedgerEntry>&,bool,std::string&,
        const std::vector<int>& = {},int = 1,bool = false);
    bool oracleConfirmSlice(int pf_b,const pfVar_ns::subprobSolutionVars& pf_part,
        std::string& pf_token,unsigned long long& pf_child,double& pf_ms,
        int pf_depth,long,double pf_tol,bool pf_dense) {
        pf_DecompApp& pf_a = *pf_children.at(pf_b);
        pf_child = pf_a.m_RmpServiceId; pf_ms = 0;
        std::vector<std::pair<std::string,double>> pf_point;
        for (const auto& pf_v : pf_part.varValues)
            pf_point.emplace_back(pf_v.fullName,static_cast<double>(pf_v.value.realValue));
        std::string pf_how;
        const auto pf_v = pf_a.candidateConfirmCheck(pf_point,pf_tol,pf_a.pf_ledger,
            !pf_a.pf_children.empty(),pf_how,{},pf_depth,pf_dense);
        pf_token = pf_v.confirmed ? "confirmed" : "declined";
        return true;
    }
};
'''
pf_cpp += pf_rule + '\n' + pf_strict + pf_confirm + r'''
int main() {
    DecompConstraintSet pf_aModel, pf_bModel;
    pf_aModel.colLB = {0}; pf_aModel.colUB = {2}; pf_aModel.integerVars = {0};
    pf_aModel.pf_matrix.setDimensions(0,1);
    pf_bModel.colLB = {0,0}; pf_bModel.colUB = {2,1}; pf_bModel.integerVars = {0,1};
    pf_bModel.pf_matrix.setDimensions(1,2);
    pf_bModel.pf_matrix.pf_rows[0].insert(0,1);
    pf_bModel.pf_matrix.pf_rows[0].insert(1,-2);
    pf_bModel.rowLB = {0}; pf_bModel.rowUB = {0}; pf_bModel.pf_rowNames = {"lift"};
    pf_DecompApp pf_a, pf_b;
    pf_a.m_modelCore.pf_model = &pf_aModel; pf_b.m_modelCore.pf_model = &pf_bModel;
    pf_a.m_RmpServiceId = 10; pf_b.m_RmpServiceId = 20;
    pf_a.m_fn_2_col = {{"x",0}}; pf_b.m_fn_2_col = {{"x",0},{"b",1}};
    pf_a.m_RedCostX_idx[0] = {{0,"x"}}; pf_a.pf_children[0] = &pf_b;
    pf_a.pf_ledger = {{{{0,0}},{{0,0}},false}, {{{0,2}},{{0,2}},false}};
    pf_b.pf_ledger = {{{{0,0},{1,0}},{{0,0}},false}, {{{0,2},{1,1}},{{0,2}},false}};
    const auto pf_check = [&](double pf_x, bool pf_expected, unsigned long pf_expectedAsked, const char* pf_label) {
        std::string pf_how;
        const auto pf_v = pf_a.candidateConfirmCheck({{"x",pf_x}},1e-9,pf_a.pf_ledger,true,pf_how);
        std::cout << pf_label << " x=" << pf_x << " confirmed=" << pf_v.confirmed
                  << " asked=" << pf_v.childrenAsked << " expected=" << pf_expected << '\n';
        return pf_v.confirmed == pf_expected && pf_v.childrenAsked == pf_expectedAsked;
    };
    bool pf_ok = pf_check(0,true,0,"integer_endpoint0");
    pf_ok = pf_check(2,true,0,"integer_endpoint2") && pf_ok;
    pf_ok = pf_check(1,false,1,"hidden_integer_no_lift") && pf_ok;
    pf_bModel.integerVars = {0};
    pf_ok = pf_check(1,true,1,"continuous_lift_neighbor") && pf_ok;
    return pf_ok ? 0 : 1;
}
'''
with tempfile.TemporaryDirectory(prefix='pf_integer_lift_') as pf_dir:
    pf_path = pathlib.Path(pf_dir)
    # the headers the strict check reads a row with: its outward enclosure and the side a value is beyond
    pf_headers = '#include <limits>\n#include "%s"\n#include "%s"\n#include "%s"\n' % (
        pf_root.resolve() / 'pf_RowActivity.h', pf_root.resolve() / 'pf_PointRules.h', pf_root.resolve() / 'pf_RowCheck.h')
    (pf_path / 'pf_test.cpp').write_text(pf_headers + pf_cpp)
    subprocess.run(['g++','-std=c++17','-O0','-Wall','-Wextra',str(pf_path / 'pf_test.cpp'),'-o',str(pf_path / 'pf_test')],check=True)
    pf_run = subprocess.run([str(pf_path / 'pf_test')])
    sys.exit(pf_run.returncode)
