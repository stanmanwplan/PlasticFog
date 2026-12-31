#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_RowActivityEnclosure_Tests.py -- the original-model row checks see a violation through floating-point
# cancellation and keep a row whose terms cancel within its tolerance: the dense point check, the engine answer's
# recount and the engine trace's recount judge each row as every point check does (pf_RowCheck.h) -- the outward
# enclosure of its activity (pf_RowActivity.h) decides where it can, and a side it leaves uncertain is settled by the
# row's exact activity (pf_ExactSum.h), each call naming the rows so settled (PF_ROW_CHECK event=settled_exactly). The
# blurred balance row 2^54 x0 - x1 - 2^54 x2 >= 0 at (1, 5e-10, 1) has the exact activity -5e-10, inside 1e-9, while its
# enclosure reaches -2; the cancellation witness 2^54 x0 + x1 - 2^54 x2 = 0 at (1, 1, 1) has the exact activity 1.
#   pf_RowActivityEnclosure_Tests.py <source root> [c++]
import pathlib
import subprocess
import sys
import tempfile


def pf_body(pf_file, pf_start):
    pf_text = pf_file.read_text()
    pf_at = pf_text.index(pf_start)
    pf_open = pf_text.index('{', pf_at)
    pf_depth = 1
    pf_end = pf_open + 1
    while pf_depth:
        pf_depth += (pf_text[pf_end] == '{') - (pf_text[pf_end] == '}')
        pf_end += 1
    return pf_text[pf_at:pf_end]


pf_root = pathlib.Path(sys.argv[1])
pf_compiler = sys.argv[2] if len(sys.argv) > 2 else 'c++'
pf_source = r'''
#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>
#include <vector>
#if defined(__SSE__)
#include <xmmintrin.h>
#endif
struct CoinShallowPackedVector {
    std::vector<int> pf_indices;
    std::vector<double> pf_values;
    int getNumElements() const { return static_cast<int>(pf_values.size()); }
    const double* getElements() const { return pf_values.data(); }
    const int* getIndices() const { return pf_indices.data(); }
};
struct pf_TestMatrix {
    std::vector<std::vector<double>> pf_rows;
    void times(const double* pf_x, double* pf_y) const {
        for (std::size_t pf_r=0; pf_r<pf_rows.size(); ++pf_r) {
            pf_y[pf_r]=0;
            for (std::size_t pf_j=0; pf_j<pf_rows[pf_r].size(); ++pf_j)
                pf_y[pf_r] += pf_rows[pf_r][pf_j]*pf_x[pf_j];
        }
    }
    void transposeTimes(const double*, double*) const {}
    CoinShallowPackedVector getVector(int pf_row) const {
        CoinShallowPackedVector pf_out;
        pf_out.pf_values=pf_rows.at(pf_row);
        for (std::size_t pf_j=0; pf_j<pf_out.pf_values.size(); ++pf_j)
            pf_out.pf_indices.push_back(static_cast<int>(pf_j));
        return pf_out;
    }
};
using CoinPackedMatrix=pf_TestMatrix;
struct OsiSolverInterface {
    pf_TestMatrix pf_matrix;
    std::vector<double> pf_lower, pf_upper, pf_colLower, pf_colUpper, pf_cost;
    int getNumRows() const { return static_cast<int>(pf_lower.size()); }
    int getNumCols() const { return static_cast<int>(pf_colLower.size()); }
    const pf_TestMatrix* getMatrixByRow() const { return &pf_matrix; }
    const double* getRowLower() const { return pf_lower.data(); }
    const double* getRowUpper() const { return pf_upper.data(); }
    const double* getColLower() const { return pf_colLower.data(); }
    const double* getColUpper() const { return pf_colUpper.data(); }
    const double* getObjCoefficients() const { return pf_cost.data(); }
    double getInfinity() const { return std::numeric_limits<double>::max(); }
    bool isInteger(int) const { return false; }
};
struct pf_EngineSolve {
    std::vector<double> x,y,rc;
    double primalViolMax=0, boundViolMax=0, appTol=0;
    long primalViolRows=-1, boundViolRows=-1;
    long primalViolRowsApp=-1, boundViolRowsApp=-1;
    double rcPlusDiff=0, rcMinusDiff=0;
    int signFromRc=0;
};
double pf_EnginePointAccept() { return 1e-9; }
double pf_PointDistanceOutside(double pf_a,double pf_l,double pf_u) {
    if (!std::isfinite(pf_a)) return std::numeric_limits<double>::infinity();
    return std::max(0.0,std::max(pf_l-pf_a,pf_a-pf_u));
}
'''

for pf_name in ('pf_RowActivity.h', 'pf_ExactSum.h', 'pf_RowCheck.h'):
    pf_header=pf_root/pf_name
    if pf_header.exists():
        pf_source += '\n'+'\n'.join(pf_line for pf_line in pf_header.read_text().splitlines()
                                     if not pf_line.startswith('#include "'))+'\n'
pf_source += pf_body(pf_root/'pf_DensePointCheck.h','struct pf_PointVerdict')+';\n'
pf_source += pf_body(pf_root/'pf_DensePointCheck.h','template <typename OsiModel>')+'\n'
pf_source += pf_body(pf_root/'pf_OracleEngine.cpp','void checkAnswer(')+'\n'
# the engine trace's recount: its row helpers, its tally and the master point's residual, as the source has them
pf_trace = (pf_root/'pf_EngineContract.cpp').read_text()
pf_traceStart = pf_trace.index('namespace\n{\n') + len('namespace\n{\n')
pf_traceEnd = pf_trace.index('{', pf_trace.index('MasterResidual coreResidual('))
pf_depth = 1
pf_traceEnd += 1
while pf_depth:
    pf_depth += (pf_trace[pf_traceEnd] == '{') - (pf_trace[pf_traceEnd] == '}')
    pf_traceEnd += 1
pf_source += 'double pf_PointViolatedSideScale(double,double,double);\n' if 'pf_PointViolatedSideScale' not in pf_source else ''
pf_source += pf_trace[pf_traceStart:pf_traceEnd] + '\n'
pf_source += r'''
int main() {
    int pf_failures=0;
    const auto pf_check=[&](const char* pf_name,const std::vector<double>& pf_coefficients,
                            const std::vector<double>& pf_x,double pf_lb,double pf_ub,
                            bool pf_expectedPoint,long pf_expectedCount,
                            const char* pf_expectedReason=nullptr) {
        OsiSolverInterface pf_model;
        pf_model.pf_matrix.pf_rows={pf_coefficients};
        pf_model.pf_lower={pf_lb}; pf_model.pf_upper={pf_ub};
        pf_model.pf_colLower.assign(pf_x.size(),-std::numeric_limits<double>::max());
        pf_model.pf_colUpper.assign(pf_x.size(),std::numeric_limits<double>::max());
        pf_model.pf_cost.assign(pf_x.size(),0.0);
        const auto pf_point=pf_VerifyDensePoint(pf_model,pf_x.data());
        pf_EngineSolve pf_answer; pf_answer.x=pf_x; pf_answer.y={0.0};
        checkAnswer(&pf_model,pf_answer);
        std::cout<<pf_name<<" ok="<<pf_point.ok<<" rows="<<pf_answer.primalViolRows
                 <<" reason="<<(pf_point.reason.empty()?"none":pf_point.reason)<<'\n';
        if(pf_point.ok!=pf_expectedPoint || pf_answer.primalViolRows!=pf_expectedCount
            || pf_answer.primalViolRowsApp!=pf_expectedCount) ++pf_failures;
        if (pf_expectedPoint && !pf_point.reason.empty()) ++pf_failures;
        if (pf_expectedReason && pf_point.reason!=pf_expectedReason) ++pf_failures;
    };
    pf_check("cancellation_a",{0x1p54,1.0,-0x1p54},{1,1,1},0,0,false,1,"row_above");
    pf_check("cancellation_b",{0x1p54,-0x1p54,1.0},{1,1,1},0,0,false,1,"row_above");
    pf_check("cancellation_reflected",{-0x1p54,-1.0,0x1p54},{1,1,1},0,0,false,1,"row_below");
    pf_check("cancellation_rescaled",{0x1p64,1024.0,-0x1p64},{1,1,1},0,0,false,1,"row_above");
    // one side each: a row with no lower side, then one with no upper side, so each side's own check is what refuses
    pf_check("upper_side_only",{0x1p54,1.0,-0x1p54},{1,1,1},-std::numeric_limits<double>::max(),0,false,1,
        "row_above");
    pf_check("lower_side_only",{-0x1p54,-1.0,0x1p54},{1,1,1},0,std::numeric_limits<double>::max(),false,1,
        "row_below");
    for (double pf_value : {std::numeric_limits<double>::quiet_NaN(),
            std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity()})
        pf_check("nonfinite_coordinate",{1},{pf_value},0,0,false,1,"non_finite_coordinate");
    pf_check("overflow_activity",{2},{std::numeric_limits<double>::max()},0,0,false,1,
        "non_finite_activity");
    pf_check("nonfinite_coefficient",{std::numeric_limits<double>::quiet_NaN()},{1},0,0,false,1,
        "non_finite_activity");
    pf_check("ordinary_equality",{1,1,1},{1,1,1},3,3,true,0);
    pf_check("exact_zero",{1},{0},0,0,true,0);
    pf_check("subnormal_activity",{0.5},{std::numeric_limits<double>::min()},0,0,true,0);
    pf_check("rounded_upper_limit",{1},{1.0+1e-9},0,1,true,1);
    pf_check("rounded_lower_limit",{1},{-1.0-1e-9},-1,0,true,1);
    pf_check("inside_shifted_lower",{1},{1.0-1e-9},1,1e9,true,0);
    pf_check("exact_cancellation",{0x1p54,-0x1p54},{1,1},0,0,true,0);
    pf_check("many_tiny_terms",std::vector<double>(8192,0x1p-42),
        std::vector<double>(8192,1.0),0,0,true,1);
    for(double pf_sign : {-1.0,1.0}) {
        const double pf_lb=pf_sign<0?0.0:-1e9;
        const double pf_ub=pf_sign<0?1e9:0.0;
        const double pf_pointEdge=pf_sign*1e-6;
        pf_check("point_inside",{1},{std::nextafter(pf_pointEdge,0.0)},pf_lb,pf_ub,true,1);
        pf_check("point_at",{1},{pf_pointEdge},pf_lb,pf_ub,true,1);
        pf_check("point_outside",{1},{std::nextafter(pf_pointEdge,
            pf_sign*std::numeric_limits<double>::infinity())},pf_lb,pf_ub,false,1);
        const double pf_recountEdge=pf_sign*1e-9;
        pf_check("recount_inside",{1},{std::nextafter(pf_recountEdge,0.0)},pf_lb,pf_ub,true,0);
        pf_check("recount_at",{1},{pf_recountEdge},pf_lb,pf_ub,true,0);
        pf_check("recount_outside",{1},{std::nextafter(pf_recountEdge,
            pf_sign*std::numeric_limits<double>::infinity())},pf_lb,pf_ub,true,1);
    }
    // THE BLURRED BALANCE ROW: kept at the dense check and the engine answer's recount, each recording the row it
    // settled exactly; on an enclosure alone it is refused (uncertain_activity) and counted beyond 1e-9.
    {
        std::ostringstream pf_records;
        std::streambuf* const pf_before = std::cout.rdbuf(pf_records.rdbuf());
        OsiSolverInterface pf_model;
        pf_model.pf_matrix.pf_rows={{0x1p54,-1.0,-0x1p54}};
        pf_model.pf_lower={0.0}; pf_model.pf_upper={std::numeric_limits<double>::max()};
        pf_model.pf_colLower.assign(3,-std::numeric_limits<double>::max());
        pf_model.pf_colUpper.assign(3,std::numeric_limits<double>::max());
        pf_model.pf_cost.assign(3,0.0);
        const std::vector<double> pf_x{1.0,5e-10,1.0};
        const auto pf_point=pf_VerifyDensePoint(pf_model,pf_x.data());
        pf_EngineSolve pf_answer; pf_answer.x=pf_x; pf_answer.y={0.0};
        checkAnswer(&pf_model,pf_answer);
        std::cout.rdbuf(pf_before);
        const std::string pf_text=pf_records.str();
        std::cout<<"blurred_balance_row ok="<<pf_point.ok<<" reason="<<(pf_point.reason.empty()?"none":pf_point.reason)
                 <<" rows="<<pf_answer.primalViolRows<<" rows_app="<<pf_answer.primalViolRowsApp
                 <<" worst="<<pf_answer.primalViolMax<<'\n'<<pf_text;
        if(!pf_point.ok || pf_answer.primalViolRows!=0 || pf_answer.primalViolRowsApp!=0) ++pf_failures;
        if(!(pf_answer.primalViolMax>4.9e-10 && pf_answer.primalViolMax<5.1e-10)) ++pf_failures;
        if(pf_text.find("PF_ROW_CHECK event=settled_exactly check=dense_point rows=1 refused=0")==std::string::npos) ++pf_failures;
        if(pf_text.find("PF_ROW_CHECK event=settled_exactly check=engine_answer rows=1 refused=0")==std::string::npos) ++pf_failures;
    }
    // THE ENGINE TRACE'S RECOUNT: the blurred row kept at its exact distance 5e-10, the cancellation witness refused at
    // its exact distance 1 (a plain sum gives 0 for both)
    {
        const auto pf_trace=[&](const char* pf_name,const std::vector<double>& pf_row,const std::vector<double>& pf_x,
                                double pf_lb,double pf_ub,long pf_wantStrict,double pf_wantWorst) {
            std::ostringstream pf_records;
            std::streambuf* const pf_before = std::cout.rdbuf(pf_records.rdbuf());
            pf_TestMatrix pf_matrix; pf_matrix.pf_rows={pf_row};
            const double pf_lower[1]={pf_lb}, pf_upper[1]={pf_ub};
            const MasterResidual pf_residual=coreResidual(pf_matrix,1,pf_lower,pf_upper,pf_x,
                std::vector<char>(pf_x.size(),0),std::vector<std::string>{"r0"});
            std::cout.rdbuf(pf_before);
            std::cout<<pf_name<<" strict="<<pf_residual.tally.strict<<" worst="<<pf_residual.tally.worst<<'\n'
                     <<pf_records.str();
            if(pf_residual.tally.strict!=pf_wantStrict
               || !(std::fabs(pf_residual.tally.worst-pf_wantWorst)<=1e-12*std::max(1.0,pf_wantWorst))) ++pf_failures;
            if(pf_records.str().find("PF_ROW_CHECK event=settled_exactly check=engine_trace rows=1")==std::string::npos)
                ++pf_failures;
        };
        pf_trace("trace_blurred_balance_row",{0x1p54,-1.0,-0x1p54},{1.0,5e-10,1.0},0.0,1e30,0,5e-10);
        pf_trace("trace_cancellation",{0x1p54,1.0,-0x1p54},{1.0,1.0,1.0},0.0,0.0,1,1.0);
    }
#if defined(PF_ROW_ACTIVITY_H) && defined(__SSE__)
    const unsigned int pf_controlBefore = _mm_getcsr();
    _mm_setcsr(pf_controlBefore | 0x8040U);
    const pf_RowActivityInterval pf_flushInterval;
    _mm_setcsr(pf_controlBefore);
    std::cout << "flush_environment finite=" << pf_flushInterval.pf_finite << '\n';
    if (pf_flushInterval.pf_finite) ++pf_failures;
#endif
    return pf_failures?1:0;
}
'''
with tempfile.TemporaryDirectory() as pf_temp:
    pf_dir=pathlib.Path(pf_temp)
    # the recount's side rule, where the product's point rules carry one, taken from that header
    pf_rules = (pf_root / 'pf_PointRules.h').read_text()
    if 'inline double pf_PointViolatedSideScale(' in pf_rules:
        pf_at = pf_rules.index('inline double pf_PointViolatedSideScale(')
        pf_rule = pf_rules[pf_at:pf_rules.index('\n}\n', pf_at) + 3]
        pf_marker = 'double pf_PointDistanceOutside('
        pf_source = pf_source.replace(pf_marker, '#include <algorithm>\n' + pf_rule + '\n' + pf_marker, 1)
    (pf_dir/'probe.cpp').write_text(pf_source)
    subprocess.run([pf_compiler,'-std=c++17','-O0',str(pf_dir/'probe.cpp'),'-o',str(pf_dir/'probe')],check=True)
    sys.exit(subprocess.run([str(pf_dir/'probe')]).returncode)