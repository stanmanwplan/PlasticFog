#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_EngineBoundTransfer_Tests.py -- the engine bridges keep a finite large bound finite: each translates its source
# container's own infinity once and refuses a finite side beyond the engine's native infinite bound before the model
# is passed; the recounts read the same sides. The bridges (pf_Engine_Highs.cpp, pf_Engine_CuOpt.cpp, pf_OracleEngine.cpp,
# whose HiGHS LP and its range check are the ones the root's kept HiGHS object is refreshed through) and the recounts
# are compiled from the product's source with stand-ins.   pf_EngineBoundTransfer_Tests.py <root> [c++]
import pathlib
import subprocess
import sys
import tempfile

pf_root = pathlib.Path(sys.argv[1]).resolve()
pf_cxx = sys.argv[2] if len(sys.argv) > 2 else "c++"
pf_cuopt = (pf_root / "pf_Engine_CuOpt.cpp").read_text()
pf_m35 = (pf_root / "pf_OracleEngine.cpp").read_text()
pf_highs_seam = (pf_root / "pf_Engine_Highs.cpp").read_text()


def pf_function(pf_text, pf_signature):
    pf_start = pf_text.index(pf_signature)
    pf_open = pf_text.index("{", pf_start)
    pf_depth = 1
    pf_end = pf_open + 1
    while pf_depth:
        pf_depth += (pf_text[pf_end] == "{") - (pf_text[pf_end] == "}")
        pf_end += 1
    return pf_text[pf_start:pf_end]


pf_highs_bound = pf_function(pf_highs_seam, "double toHighsBound(")
pf_build_highs = pf_function(pf_highs_seam, "pf_Status buildHighsLp(")
pf_build = pf_function(pf_cuopt, "pf_Status buildCuOptArrays(")
pf_raw = pf_function(pf_cuopt, "pf_Status pf_Engine_CuOpt::solveLpRaw(")
pf_raw_begin = pf_raw.index("    if (!built.ok()) return built;")
pf_raw_begin += len("    if (!built.ok()) return built;")
pf_raw_end = pf_raw.index("    const int32_t columns", pf_raw_begin)
pf_raw_step = pf_raw[pf_raw_begin:pf_raw_end]
pf_highs = pf_function(pf_m35, "HighsLp highsLpOf(")
pf_highs_begin = pf_highs.index("    lp.col_lower_.resize")
pf_highs_end = pf_highs.index("    const CoinPackedMatrix* const M", pf_highs_begin)
pf_highs_step = pf_highs[pf_highs_begin:pf_highs_end]
pf_highs_sides = pf_function(pf_m35, "double highsLower(") + "\n" + pf_function(pf_m35, "double highsUpper(")
pf_domain = pf_function(pf_m35, "bool outsideHighsRange(") + "\n" + pf_function(pf_m35, "bool withinHighsRange(")
pf_check = pf_function(pf_m35, "void checkAnswer(")
pf_check_begin = pf_check.index("    const double* clb = si->getColLower();")
pf_check_end = pf_check.index("    out.boundViolRows = bviol;", pf_check_begin)
pf_check_end += len("    out.boundViolRows = bviol;")
pf_check_step = pf_check[pf_check_begin:pf_check_end]

pf_source = r'''
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>
#include <vector>
struct pf_Status {
    bool pf_ok;
    bool ok() const { return pf_ok; }
    static pf_Status success() { return {true}; }
    static pf_Status failure(int) { return {false}; }
};
namespace pf_ErrorCodes { enum { InvalidState, UnsupportedOperation }; }
int makeCuOptError(int, const std::string&) { return 0; }
int makeHighsError(int, const std::string&) { return 0; }
enum { PF_CUOPT_CONTINUOUS = 'C', PF_CUOPT_INTEGER = 'I' };
struct CoinPackedMatrix {
    int pf_starts[1] = {0}, pf_lengths[1] = {1}, pf_indices[1] = {0};
    double pf_values[1] = {1};
    const int* getVectorStarts() const { return pf_starts; }
    const int* getVectorLengths() const { return pf_lengths; }
    const int* getIndices() const { return pf_indices; }
    const double* getElements() const { return pf_values; }
};
struct OsiSolverInterface {
    CoinPackedMatrix pf_matrix;
    std::vector<double> pf_lower, pf_upper, pf_objective;
    double pf_rowLower[1] = {0}, pf_rowUpper[1] = {1};
    double pf_rhs[1] = {0}; char pf_sense[1] = {'G'};
    double pf_infinity = std::numeric_limits<double>::max();
    int getNumRows() const { return 1; }
    int getNumCols() const { return static_cast<int>(pf_lower.size()); }
    const CoinPackedMatrix* getMatrixByRow() const { return &pf_matrix; }
    const char* getRowSense() const { return pf_sense; }
    const double* getRightHandSide() const { return pf_rhs; }
    const double* getColLower() const { return pf_lower.data(); }
    const double* getColUpper() const { return pf_upper.data(); }
    const double* getObjCoefficients() const { return pf_objective.data(); }
    const double* getRowLower() const { return pf_rowLower; }
    const double* getRowUpper() const { return pf_rowUpper; }
    double getInfinity() const { return pf_infinity; }
    double getObjSense() const { return 1.0; }
    bool isInteger(int) const { return false; }
};
struct pf_EngineSolve {
    std::vector<double> x;
    std::string why;
    double boundViolMax = 0;
    long boundViolRows = 0;
};
double pf_PointDistanceOutside(double pf_x, double pf_lb, double pf_ub) {
    if (!std::isfinite(pf_x)) return std::numeric_limits<double>::infinity();
    return std::max(0.0, std::max(pf_lb - pf_x, pf_x - pf_ub));
}
using HighsInt = int;
enum class ObjSense { kMinimize, kMaximize };
enum class HighsVarType { kContinuous, kInteger };
enum class MatrixFormat { kRowwise, kColwise };
struct pf_HighsMatrix {
    int num_col_ = 0, num_row_ = 0;
    MatrixFormat format_ = MatrixFormat::kRowwise;
    std::vector<HighsInt> start_, index_;
    std::vector<double> value_;
};
struct HighsLp {
    int num_col_ = 0, num_row_ = 0;
    ObjSense sense_ = ObjSense::kMinimize;
    double offset_ = 0;
    std::vector<double> col_cost_, col_lower_, col_upper_, row_lower_, row_upper_;
    std::vector<HighsVarType> integrality_;
    pf_HighsMatrix a_matrix_;
};
const double kHighsInf = std::numeric_limits<double>::infinity();
enum class HighsStatus { kOk, kError };
struct Highs {
    HighsStatus getOptionValue(const char*, double& pf_value) const {
        pf_value = 1e20;
        return HighsStatus::kOk;
    }
};
''' + pf_build + '\n' + pf_highs_bound + '\n' + pf_build_highs + '\n' + pf_highs_sides + '\n' + pf_domain + r'''
void pf_CopyHighsBounds(const OsiSolverInterface* si, HighsLp& lp) {
    const int rows = si->getNumRows(), cols = si->getNumCols();
''' + pf_highs_step + r'''
}
bool pf_HighsAcceptsBounds(const OsiSolverInterface* si, pf_EngineSolve& out) {
    Highs h;
    return withinHighsRange(h, si, out);
}
void pf_CountBounds(const OsiSolverInterface* si, pf_EngineSolve& out) {
    const int cols = si->getNumCols();
    const double appTol = 1e-6;
''' + pf_check_step + r'''
}
int pf_failures = 0;
void pf_expect(const char* pf_name, double pf_actual, double pf_expected) {
    if (pf_actual == pf_expected) return;
    ++pf_failures;
    std::cout << pf_name << " actual=" << pf_actual
              << " expected=" << pf_expected << "\n";
}
void pf_ProbeCuOpt(const OsiSolverInterface& model, bool pf_raw) {
    std::vector<int32_t> rowOffsets, columnIndices;
    std::vector<double> coefficients, rightHandSide, columnLower, columnUpper, objective;
    std::vector<char> rowSense, variableTypes;
    const pf_Status built = buildCuOptArrays(model, rowOffsets, columnIndices,
        coefficients, rowSense, rightHandSide, columnLower, columnUpper, objective, variableTypes);
    pf_expect("arrays_built", built.ok(), 1);
    if (pf_raw) {
''' + pf_raw_step + r'''
    }
    const double pf_inf = std::numeric_limits<double>::infinity();
    for (std::size_t pf_j = 0; pf_j < columnLower.size(); ++pf_j) {
        const double pf_lower = model.pf_lower[pf_j];
        const double pf_upper = model.pf_upper[pf_j];
        pf_expect(pf_raw ? "raw_lower" : "seam_lower", columnLower[pf_j],
            pf_lower <= -model.pf_infinity ? -pf_inf : pf_lower);
        pf_expect(pf_raw ? "raw_upper" : "seam_upper", columnUpper[pf_j],
            pf_upper >= model.pf_infinity ? pf_inf : pf_upper);
    }
}
int main() {
    std::cout << std::setprecision(17);
    for (double pf_inf : {1e30, std::numeric_limits<double>::max()}) {
        OsiSolverInterface pf_model;
        pf_model.pf_infinity = pf_inf;
        for (double pf_bound : {std::nextafter(1e20, 0.0), 1e20,
                std::nextafter(1e20, std::numeric_limits<double>::infinity()),
                2e20, std::nextafter(pf_inf, 0.0), pf_inf}) {
            pf_model.pf_lower.push_back(-pf_bound);
            pf_model.pf_upper.push_back(pf_bound);
            pf_model.pf_objective.push_back(0.0);
        }
        pf_ProbeCuOpt(pf_model, false);
        pf_ProbeCuOpt(pf_model, true);
        pf_model.pf_rowLower[0] = -2e20;
        pf_model.pf_rowUpper[0] = 2e20;
        HighsLp pf_lp;
        pf_CopyHighsBounds(&pf_model, pf_lp);
        for (std::size_t pf_j = 0; pf_j < pf_model.pf_lower.size(); ++pf_j) {
            pf_expect("highs_lower", pf_lp.col_lower_[pf_j],
                pf_model.pf_lower[pf_j] <= -pf_inf ? -kHighsInf : pf_model.pf_lower[pf_j]);
            pf_expect("highs_upper", pf_lp.col_upper_[pf_j],
                pf_model.pf_upper[pf_j] >= pf_inf ? kHighsInf : pf_model.pf_upper[pf_j]);
        }
        pf_expect("highs_row_lower", pf_lp.row_lower_[0], -2e20);
        pf_expect("highs_row_upper", pf_lp.row_upper_[0], 2e20);
    }
    for (double pf_sign : {-1.0, 1.0}) {
        OsiSolverInterface pf_model;
        pf_model.pf_lower = {-2e20}; pf_model.pf_upper = {2e20};
        pf_model.pf_objective = {0.0};
        pf_EngineSolve pf_result;
        pf_result.x = {pf_sign * 3e20};
        pf_CountBounds(&pf_model, pf_result);
        pf_expect("bound_violation", pf_result.boundViolMax, 1e20);
        pf_expect("bound_count", pf_result.boundViolRows, 1);
        pf_result.x = {pf_sign * 2e20};
        pf_CountBounds(&pf_model, pf_result);
        pf_expect("bound_neighbor", pf_result.boundViolMax, 0);
        pf_expect("bound_neighbor_count", pf_result.boundViolRows, 0);
    }
    {
        OsiSolverInterface pf_model;
        pf_model.pf_lower = {0}; pf_model.pf_upper = {2e20};
        pf_model.pf_objective = {0};
        pf_EngineSolve pf_result;
        pf_expect("highs_finite_range", pf_HighsAcceptsBounds(&pf_model, pf_result), 0);
        pf_model.pf_upper[0] = std::nextafter(1e20, 0.0);
        pf_expect("highs_range_neighbor", pf_HighsAcceptsBounds(&pf_model, pf_result), 1);
        pf_model.pf_upper[0] = pf_model.getInfinity();
        pf_expect("highs_source_infinity", pf_HighsAcceptsBounds(&pf_model, pf_result), 1);
    }
    for (double pf_inf : {1e30, std::numeric_limits<double>::max()}) {
        for (int pf_side = 0; pf_side < 4; ++pf_side) {
            for (double pf_bound : {std::nextafter(1e20, 0.0), 1e20,
                    std::nextafter(1e20, std::numeric_limits<double>::infinity()),
                    2e20, pf_inf}) {
                OsiSolverInterface pf_model;
                pf_model.pf_infinity = pf_inf;
                pf_model.pf_lower = {0}; pf_model.pf_upper = {1};
                pf_model.pf_objective = {0};
                if (pf_side == 0) pf_model.pf_lower[0] = -pf_bound;
                if (pf_side == 1) pf_model.pf_upper[0] = pf_bound;
                if (pf_side == 2) pf_model.pf_rowLower[0] = -pf_bound;
                if (pf_side == 3) pf_model.pf_rowUpper[0] = pf_bound;
                HighsLp pf_lp;
                const bool pf_expected = pf_bound < 1e20 || pf_bound == pf_inf;
                pf_expect("highs_seam_bound_range", buildHighsLp(pf_model, false, pf_lp).ok(), pf_expected);
            }
        }
    }
    std::cout << "bound_transfer_failures=" << pf_failures << "\n";
    return pf_failures == 0 ? 0 : 1;
}
'''
with tempfile.TemporaryDirectory(prefix="pf_engine_bounds_") as pf_temp:
    pf_directory = pathlib.Path(pf_temp)
    pf_cpp = pf_directory / "pf_probe.cpp"
    pf_cpp.write_text(pf_source)
    pf_binary = pf_directory / "pf_probe"
    subprocess.run([pf_cxx, "-std=c++17", "-Wall", "-Wextra", "-pedantic",
                    str(pf_cpp), "-o", str(pf_binary)], check=True)
    raise SystemExit(subprocess.run([str(pf_binary)]).returncode)