#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_BendersSupportKeepsEveryWeight_Tests.py -- a Benders cut's support takes every nonzero column weight at its
# bound, however small the weight: the cut builders' term functions, the orientation value and the certificate stamp,
# compiled from pf_BendersCuts.cpp with stand-ins. A ray coefficient 2^-40 on a column in [0, 2^40] supports 1 (the cut
# y >= 0, not y >= 1); a reduced cost -2^-40 there gives -1; an exact zero gives 0 and a unit weight on [0, 2] gives 2;
# a nonzero weight on a free column refuses; an orientation that does not certify stamps certificate=false. Where the
# source encloses its sums, each support is a bound on the side that weakens the cut, within 1e-12 of the exact value.
#   pf_BendersSupportKeepsEveryWeight_Tests.py <source root>
import pathlib
import re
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
    if pf_name.startswith(('struct ', 'class ', 'enum class ')):
        pf_end += 1
    return pf_source[pf_start:pf_end]


pf_root = pathlib.Path(sys.argv[1])
pf_source = (pf_root / 'pf_BendersCuts.cpp').read_text()
pf_constants = '\n'.join(re.findall(r'^const double k\w+ = [^;]+;', pf_source, re.M))
pf_code = r'''
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>
#include <vector>
struct pf_RecourseColumn {
    std::vector<std::size_t> rowIndex;
    std::vector<double> rowValue;
    double lower = 0.0;
    double upper = std::numeric_limits<double>::infinity();
    double cost = 0.0;
    std::string name;
    double impliedLower = -std::numeric_limits<double>::infinity();
    double impliedUpper = std::numeric_limits<double>::infinity();
};
struct pf_LinkingSystem { std::vector<pf_RecourseColumn> recourseColumns; };
struct pf_CutPayload { bool certificate = true; std::vector<std::string> diagnostics; };
struct pf_RayOrientation {
    bool certifies = false;
    int inconsistentRows = 0;
    std::vector<std::size_t> inconsistentRowIndices;
    int noiseZeroed = 0;
    double noiseLargest = 0.0;
    std::string refusal;
    std::string deliveredFailure;
    std::string negatedFailure;
    bool constructed = false;
    std::string notCertified;
    std::string constructionFailure;
    double storedLowering = 0.0;
    std::size_t storedRounded = 0U;
    std::size_t storedMoved = 0U;
};
struct CoinPackedMatrix {
    int pf_start = 0, pf_length = 1, pf_index = 0;
    double pf_value = std::ldexp(1.0, -40);
    int getMajorDim() const { return 1; }
    const int* getVectorStarts() const { return &pf_start; }
    const int* getVectorLengths() const { return &pf_length; }
    const int* getIndices() const { return &pf_index; }
    const double* getElements() const { return &pf_value; }
};
struct OsiSolverInterface {
    double pf_rhs = 2.0, pf_lower = 0.0, pf_upper = std::ldexp(1.0, 40);
    CoinPackedMatrix pf_matrix;
    int getNumRows() const { return 1; }
    int getNumCols() const { return 1; }
    double getInfinity() const { return 1.0e100; }
    const double* getRightHandSide() const { return &pf_rhs; }
    const double* getColLower() const { return &pf_lower; }
    const double* getColUpper() const { return &pf_upper; }
    const CoinPackedMatrix* getMatrixByCol() const { return &pf_matrix; }
};
'''
pf_code += pf_constants + '\n'
pf_enclosed = 'SupportBound supportUnderRay(' in pf_source
if pf_enclosed:
    # the enclosed sums and the sign proofs the term functions are made of, and those functions under the names and
    # shape the cases call
    for pf_name in ('double gammaOf(', 'class EnclosedSum'):
        pf_code += pf_function(pf_source, pf_name) + '\n'
    if 'class ExactSum\n{' in pf_source:
        pf_code += pf_function(pf_source, 'class ExactSum') + '\n'
    else:
        pf_code += '#include "%s"\nusing ExactSum = pf_ExactSum;\n' % (pf_root.resolve() / 'pf_ExactSum.h')
    for pf_name in ('struct Enclosure',
                    'Enclosure enclosureOf(const EnclosedSum& sum)\n',
                    'Enclosure enclosureOf(const EnclosedSum& sum, const ExactSum& exact)',
                    'double upperOf(', 'double lowerOf(', 'Enclosure weightOf(', 'Enclosure reducedCostOf(',
                    'enum class SignNeed', 'enum class SignProof', 'SignProof proveSign(', 'SignNeed needUnderRay(',
                    'double cutLowerOf(', 'double cutUpperOf(',
                    'SignNeed needUnderDuals(', 'struct SupportBound', 'SupportBound supportUnderRay(',
                    'bool termUnderDuals(', 'std::string wordOf(', 'std::string detailOf(',
                    'bool normalizeByMaxAbs(', 'double certificationValue(', 'void pf_StampCertificate('):
        pf_code += pf_function(pf_source, pf_name) + '\n'
    pf_code += r'''
bool recourseTermUnderRay(const pf_LinkingSystem& pf_s, const std::vector<double>& pf_r, double& pf_term)
{ const SupportBound pf_b = supportUnderRay(pf_s, pf_r); pf_term = pf_b.upper; return pf_b.finite; }
bool recourseTermUnderDuals(const pf_LinkingSystem& pf_s, const std::vector<double>& pf_d, double& pf_term)
{ std::size_t pf_column = 0U; return termUnderDuals(pf_s, pf_d, pf_term, pf_column); }
bool normalizeByMaxAbs(std::vector<double>& pf_v)
{ bool pf_lost = false; std::size_t pf_index = 0U; return normalizeByMaxAbs(pf_v, pf_lost, pf_index) && !pf_lost; }
const bool pf_Enclosed = true;
'''
else:
    for pf_name in ('bool normalizeByMaxAbs(', 'bool recourseTermUnderDuals(', 'bool recourseTermUnderRay(',
                    'double certificationValue(', 'void pf_StampCertificate('):
        pf_code += pf_function(pf_source, pf_name) + '\n'
    pf_code += 'const bool pf_Enclosed = false;\n'
pf_code += r'''
int main() {
    const double pf_a = std::ldexp(1.0, -40);
    const double pf_u = std::ldexp(1.0, 40);
    pf_LinkingSystem pf_system;
    pf_RecourseColumn pf_column;
    pf_column.rowIndex = {0};
    pf_column.rowValue = {pf_a};
    pf_column.upper = pf_u;
    pf_system.recourseColumns.push_back(pf_column);
    int pf_failures = 0;
    // pf_side: +1 where the value must not fall below the exact one (a ray's support), -1 where it must not rise
    // above it (a dual term, the orientation value), 0 for an exact flag.
    const auto pf_check = [&pf_failures](const char* pf_name, bool pf_ok, double pf_got, double pf_want, int pf_side = 0) {
        std::cout.precision(17);
        std::cout << pf_name << "=" << pf_got << " expected=" << pf_want << '\n';
        const double pf_excess = pf_side >= 0 ? pf_got - pf_want : pf_want - pf_got;
        const bool pf_close = (pf_Enclosed && pf_side != 0) ? (pf_excess >= 0.0 && pf_excess <= 1.0e-12) : pf_got == pf_want;
        if (!pf_ok || !pf_close) ++pf_failures;
    };
    double pf_term = 0.0;
    bool pf_bounded = recourseTermUnderRay(pf_system, {1.0}, pf_term);
    pf_check("ray_support", pf_bounded, pf_term, 1.0, 1);
    pf_check("cut_rhs", pf_bounded, 1.0 - pf_term, 0.0, -1);
    pf_LinkingSystem pf_normalizedSystem;
    pf_RecourseColumn pf_x;
    pf_x.rowIndex = {0}; pf_x.rowValue = {1.0}; pf_x.upper = pf_u;
    pf_RecourseColumn pf_z;
    pf_z.rowIndex = {0, 1}; pf_z.rowValue = {pf_u, -1.0};
    pf_z.lower = -std::numeric_limits<double>::infinity();
    pf_normalizedSystem.recourseColumns = {pf_x, pf_z};
    std::vector<double> pf_nativeRay{1.0, pf_u};
    const bool pf_normalized = normalizeByMaxAbs(pf_nativeRay);
    pf_bounded = recourseTermUnderRay(pf_normalizedSystem, pf_nativeRay, pf_term);
    pf_check("normalized_ray_support", pf_normalized && pf_bounded, pf_term, 1.0, 1);
    pf_system.recourseColumns[0].cost = -pf_a;
    pf_bounded = recourseTermUnderDuals(pf_system, {0.0}, pf_term);
    pf_check("dual_support", pf_bounded, pf_term, -1.0, -1);
    OsiSolverInterface pf_solver;
    pf_check("native_orientation_value", true, certificationValue(pf_solver, {'G'}, {1.0}), 1.0, -1);
    pf_system.recourseColumns[0].cost = 0.0;
    pf_bounded = recourseTermUnderDuals(pf_system, {0.0}, pf_term);
    pf_check("exact_zero", pf_bounded, pf_term, 0.0);
    pf_system.recourseColumns[0].rowValue = {1.0};
    pf_system.recourseColumns[0].upper = 2.0;
    pf_bounded = recourseTermUnderRay(pf_system, {1.0}, pf_term);
    pf_check("ordinary_support", pf_bounded, pf_term, 2.0, 1);
    pf_system.recourseColumns[0].rowValue = {pf_a};
    pf_system.recourseColumns[0].upper = std::numeric_limits<double>::infinity();
    pf_bounded = recourseTermUnderRay(pf_system, {1.0}, pf_term);
    pf_check("unbounded_ray", true, pf_bounded ? 1.0 : 0.0, 0.0);
    pf_system.recourseColumns[0].cost = -pf_a;
    pf_bounded = recourseTermUnderDuals(pf_system, {0.0}, pf_term);
    pf_check("unbounded_dual", true, pf_bounded ? 1.0 : 0.0, 0.0);
    pf_CutPayload pf_rejected;
    pf_RayOrientation pf_orientation;
    pf_StampCertificate(pf_rejected, pf_orientation);
    pf_check("rejected_certificate", true, pf_rejected.certificate ? 1.0 : 0.0, 0.0);
    pf_CutPayload pf_valid;
    pf_orientation.certifies = true;
    pf_StampCertificate(pf_valid, pf_orientation);
    pf_check("valid_certificate", true, pf_valid.certificate ? 1.0 : 0.0, 1.0);
    return pf_failures == 0 ? 0 : 1;
}
'''
with tempfile.TemporaryDirectory() as pf_directory:
    pf_dir = pathlib.Path(pf_directory)
    pf_cpp = pf_dir / 'pf_scaled_support.cpp'
    pf_binary = pf_dir / 'pf_scaled_support'
    pf_cpp.write_text(pf_code)
    subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', str(pf_cpp), '-o', str(pf_binary)], check=True)
    sys.exit(subprocess.run([str(pf_binary)]).returncode)