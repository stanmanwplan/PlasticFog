#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_BendersSupportAtEveryMagnitude_Tests.py -- the support terms at every magnitude: weights just below, at and just
# above 1e-12 on free columns refuse and on boxes of half-width 1/|w| contribute -1 (duals) or 1 (a ray); exact zeros
# contribute 0 on free columns, and so does a free column's reduced cost that cancels exactly; 16384 terms of 2^-44 on
# boxes of 2^30 sum to -1 and 1; rescaled and permuted rows give the same; a term, a product or a sum that overflows
# refuses. Where the source encloses its sums, a ray's support is an upper bound and the duals' term a lower bound,
# each within 1e-9 of the exact value. pf_BendersCuts.cpp's functions, compiled.
#   pf_BendersSupportAtEveryMagnitude_Tests.py <source root> [<c++>]
import pathlib
import re
import subprocess
import sys
import tempfile


def pf_extract(pf_source, pf_prefix):
    pf_start = pf_source.index(pf_prefix)
    pf_open = pf_source.index('{', pf_start)
    pf_depth = 1
    pf_end = pf_open + 1
    while pf_depth:
        pf_depth += (pf_source[pf_end] == '{') - (pf_source[pf_end] == '}')
        pf_end += 1
    if pf_prefix.startswith(('struct ', 'class ', 'enum class ')):
        pf_end += 1
    return pf_source[pf_start:pf_end] + '\n'


pf_root = pathlib.Path(sys.argv[1])
pf_compiler = sys.argv[2] if len(sys.argv) > 2 else 'c++'
pf_header = (pf_root / 'pf_BendersCuts.h').read_text()
pf_source = (pf_root / 'pf_BendersCuts.cpp').read_text()
pf_preamble = '''#include <algorithm>
#include <sstream>
#include <cmath>
#include <cstddef>
#include <iomanip>
#include <iostream>
#include <limits>
#include <string>
#include <vector>
'''
pf_constants = '\n'.join(re.findall(
    r'^const double k\w+ = [^;]+;', pf_source, re.MULTILINE))
pf_code = pf_preamble + pf_constants + '\n'
pf_enclosed = 'SupportBound supportUnderRay(' in pf_source
if pf_enclosed:
    pf_code += pf_extract(pf_source, 'double gammaOf(')
    pf_code += pf_extract(pf_source, 'class EnclosedSum')
    if 'class ExactSum\n{' in pf_source:
        pf_code += pf_extract(pf_source, 'class ExactSum')
    else:
        pf_code += '#include "%s"\nusing ExactSum = pf_ExactSum;\n' % (pf_root.resolve() / 'pf_ExactSum.h')
    pf_code += pf_extract(pf_source, 'struct Enclosure')
    for pf_prefix in ('Enclosure enclosureOf(const EnclosedSum& sum)\n',
                      'Enclosure enclosureOf(const EnclosedSum& sum, const ExactSum& exact)',
                      'double upperOf(', 'double lowerOf('):
        if pf_prefix in pf_source:
            pf_code += pf_extract(pf_source, pf_prefix)
pf_code += pf_extract(pf_header, 'struct pf_RecourseColumn')
pf_code += pf_extract(pf_header, 'struct pf_LinkingSystem')
if pf_enclosed:
    for pf_prefix in ('Enclosure weightOf(', 'Enclosure reducedCostOf(', 'enum class SignNeed', 'enum class SignProof',
                      'SignProof proveSign(', 'SignNeed needUnderRay(', 'double cutLowerOf(', 'double cutUpperOf(',
                      'SignNeed needUnderDuals(',
                      'struct SupportBound', 'SupportBound supportUnderRay(', 'bool termUnderDuals('):
        pf_code += pf_extract(pf_source, pf_prefix)
    # the enclosed functions under the names and shape the cases call
    pf_code += '''
bool recourseTermUnderRay(const pf_LinkingSystem& pf_s, const std::vector<double>& pf_r, double& pf_term)
{ const SupportBound pf_b = supportUnderRay(pf_s, pf_r); pf_term = pf_b.upper; return pf_b.finite; }
bool recourseTermUnderDuals(const pf_LinkingSystem& pf_s, const std::vector<double>& pf_d, double& pf_term)
{ std::size_t pf_column = 0U; return termUnderDuals(pf_s, pf_d, pf_term, pf_column); }
const bool pf_Enclosed = true;
'''
else:
    pf_code += pf_extract(pf_source, 'bool recourseTermUnderDuals(')
    pf_code += pf_extract(pf_source, 'bool recourseTermUnderRay(')
    pf_code += 'const bool pf_Enclosed = false;\n'
pf_code += r'''
static int pf_failures = 0;
static int pf_cases = 0;

// A ray's support must be at least the exact value and a dual term at most it (a bound on the side that weakens the
// cut), within 1e-9; a source that does not enclose its sums must hit the exact value within 1e-14.
static void pf_expect(const std::string& pf_name, bool pf_actual_ok,
                      double pf_actual_term, bool pf_expected_ok,
                      double pf_expected_term)
{
    ++pf_cases;
    const bool pf_ray = pf_name.compare(0, 4, "ray_") == 0 || pf_name.find("_ray") != std::string::npos;
    const double pf_excess = pf_ray ? pf_actual_term - pf_expected_term : pf_expected_term - pf_actual_term;
    const bool pf_close = pf_Enclosed ? (pf_excess >= 0.0 && pf_excess <= 1.0e-9)
                                      : std::fabs(pf_actual_term - pf_expected_term) <= 1.0e-14;
    const bool pf_equal = pf_actual_ok == pf_expected_ok
        && (!pf_expected_ok || (std::isfinite(pf_actual_term) && pf_close));
    if (!pf_equal)
    {
        ++pf_failures;
        std::cout << "case=" << pf_name << " actual_ok=" << pf_actual_ok
                  << " actual_term=" << pf_actual_term << " expected_ok=" << pf_expected_ok
                  << " expected_term=" << pf_expected_term << '\n';
    }
}

int main()
{
    std::cout << std::setprecision(17) << std::boolalpha;
    const double pf_infinity = std::numeric_limits<double>::infinity();
    const double pf_threshold = 1.0e-12;
    const std::vector<double> pf_magnitudes = {
        std::nextafter(pf_threshold, 0.0), pf_threshold,
        std::nextafter(pf_threshold, pf_infinity)};
    pf_LinkingSystem pf_system;
    pf_system.linkingNames = {"y"};
    pf_system.rowRhs = {1.0};
    pf_system.rows = {{1.0}};
    pf_RecourseColumn pf_column;
    pf_column.rowIndex = {0U};
    double pf_term = 0.0;
    for (std::size_t pf_index = 0U; pf_index < pf_magnitudes.size(); ++pf_index)
    {
        const double pf_magnitude = pf_magnitudes[pf_index];
        for (double pf_sign : {-1.0, 1.0})
        {
            const std::string pf_suffix = std::to_string(pf_index)
                + (pf_sign < 0.0 ? "_negative" : "_positive");
            pf_column.rowValue = {0.0};
            pf_column.cost = pf_sign * pf_magnitude;
            pf_column.lower = -pf_infinity;
            pf_column.upper = pf_infinity;
            pf_system.recourseColumns = {pf_column};
            bool pf_ok = recourseTermUnderDuals(pf_system, {0.0}, pf_term);
            pf_expect("dual_free_" + pf_suffix, pf_ok, pf_term, false, 0.0);
            pf_column.lower = -1.0 / pf_magnitude;
            pf_column.upper = 1.0 / pf_magnitude;
            pf_system.recourseColumns = {pf_column};
            pf_ok = recourseTermUnderDuals(pf_system, {0.0}, pf_term);
            pf_expect("dual_box_" + pf_suffix, pf_ok, pf_term, true, -1.0);
            pf_column.rowValue = {pf_sign * pf_magnitude};
            pf_column.cost = 0.0;
            pf_column.lower = -pf_infinity;
            pf_column.upper = pf_infinity;
            pf_system.recourseColumns = {pf_column};
            pf_ok = recourseTermUnderRay(pf_system, {1.0}, pf_term);
            pf_expect("ray_free_" + pf_suffix, pf_ok, pf_term, false, 0.0);
            pf_column.lower = -1.0 / pf_magnitude;
            pf_column.upper = 1.0 / pf_magnitude;
            pf_system.recourseColumns = {pf_column};
            pf_ok = recourseTermUnderRay(pf_system, {1.0}, pf_term);
            pf_expect("ray_box_" + pf_suffix, pf_ok, pf_term, true, 1.0);
        }
    }

    pf_column.cost = 0.0;
    pf_column.rowValue = {0.0};
    pf_column.lower = -pf_infinity;
    pf_column.upper = pf_infinity;
    pf_system.recourseColumns = {pf_column};
    bool pf_ok = recourseTermUnderDuals(pf_system, {1.0}, pf_term);
    pf_expect("exact_zero_free_dual", pf_ok, pf_term, true, 0.0);
    pf_ok = recourseTermUnderRay(pf_system, {1.0}, pf_term);
    pf_expect("exact_zero_free_ray", pf_ok, pf_term, true, 0.0);
    pf_column.cost = std::ldexp(1.0, -44);
    pf_column.rowValue = {1.0};
    pf_system.recourseColumns = {pf_column};
    // 2^-44 - 2^-44 * 1 cancels exactly: the free column's reduced cost is zero
    pf_ok = recourseTermUnderDuals(pf_system, {pf_column.cost}, pf_term);
    pf_expect("small_cost_exact_stationarity", pf_ok, pf_term, true, 0.0);

    const double pf_small = std::ldexp(1.0, -44);
    pf_column.cost = pf_small;
    pf_column.rowValue = {0.0};
    pf_column.lower = -std::ldexp(1.0, 30);
    pf_column.upper = std::ldexp(1.0, 30);
    pf_system.recourseColumns.assign(16384U, pf_column);
    pf_ok = recourseTermUnderDuals(pf_system, {0.0}, pf_term);
    pf_expect("many_tiny_dual_terms", pf_ok, pf_term, true, -1.0);
    pf_column.cost = 0.0;
    pf_column.rowValue = {pf_small};
    pf_system.recourseColumns.assign(16384U, pf_column);
    pf_ok = recourseTermUnderRay(pf_system, {1.0}, pf_term);
    pf_expect("many_tiny_ray_terms", pf_ok, pf_term, true, 1.0);

    pf_system.rowRhs = {1.0, 1.0, 1.0};
    pf_system.rows = {{1.0}, {1.0}, {1.0}};
    pf_column.rowIndex = {0U, 1U, 2U};
    pf_column.rowValue = {pf_small, 2.0 * pf_small, pf_small};
    pf_column.cost = 0.0;
    pf_column.lower = 0.0;
    pf_column.upper = 1.0 / (4.0 * pf_small);
    pf_system.recourseColumns = {pf_column};
    pf_ok = recourseTermUnderRay(pf_system, {1.0, 1.0, 1.0}, pf_term);
    pf_expect("three_row_ray", pf_ok, pf_term, true, 1.0);
    pf_ok = recourseTermUnderDuals(pf_system, {1.0, 1.0, 1.0}, pf_term);
    pf_expect("three_row_dual", pf_ok, pf_term, true, -1.0);
    pf_system.rowRhs = {1024.0, 1.0 / 16.0, 4.0};
    pf_system.rows = {{1024.0}, {1.0 / 16.0}, {4.0}};
    pf_column.rowIndex = {2U, 0U, 1U};
    pf_column.rowValue = {4.0 * pf_small, 1024.0 * pf_small, pf_small / 8.0};
    pf_system.recourseColumns = {pf_column};
    pf_ok = recourseTermUnderRay(pf_system, {1.0 / 1024.0, 16.0, 0.25}, pf_term);
    pf_expect("rescaled_permuted_ray", pf_ok, pf_term, true, 1.0);
    pf_ok = recourseTermUnderDuals(pf_system, {1.0 / 1024.0, 16.0, 0.25}, pf_term);
    pf_expect("rescaled_permuted_dual", pf_ok, pf_term, true, -1.0);

    pf_system.rowRhs = {1.0};
    pf_system.rows = {{1.0}};
    pf_column.rowIndex = {0U};
    pf_column.rowValue = {0.0};
    pf_column.cost = std::numeric_limits<double>::max();
    pf_column.lower = 2.0;
    pf_column.upper = 2.0;
    pf_system.recourseColumns = {pf_column};
    pf_ok = recourseTermUnderDuals(pf_system, {0.0}, pf_term);
    pf_expect("dual_support_overflow", pf_ok, pf_term, false, 0.0);
    pf_column.cost = 0.0;
    pf_column.rowValue = {std::numeric_limits<double>::max()};
    pf_system.recourseColumns = {pf_column};
    pf_ok = recourseTermUnderRay(pf_system, {1.0}, pf_term);
    pf_expect("ray_support_overflow", pf_ok, pf_term, false, 0.0);
    pf_ok = recourseTermUnderRay(pf_system, {2.0}, pf_term);
    pf_expect("ray_dot_overflow", pf_ok, pf_term, false, 0.0);
    pf_ok = recourseTermUnderDuals(pf_system, {2.0}, pf_term);
    pf_expect("dual_dot_overflow", pf_ok, pf_term, false, 0.0);
    std::cout << "cases=" << pf_cases << " failures=" << pf_failures << '\n';
    return pf_failures == 0 ? 0 : 1;
}
'''
with tempfile.TemporaryDirectory(prefix='pf_benders_numeric_') as pf_temp:
    pf_directory = pathlib.Path(pf_temp)
    pf_translation = pf_directory / 'pf_benders_numeric.cpp'
    pf_binary = pf_directory / 'pf_benders_numeric'
    pf_translation.write_text(pf_code)
    subprocess.run([pf_compiler, '-std=c++17', '-O0', '-Wall', '-Wextra',
                    str(pf_translation), '-o', str(pf_binary)], check=True)
    pf_result = subprocess.run([str(pf_binary)], check=False)
    sys.exit(pf_result.returncode)