#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_SentPointConfirmation_Tests.py -- a stored column stands for a retained part only on finite coordinate equality, and
# the child checks the coordinates as sent before its rows: the confirmation functions, compiled from the product's source.
#   pf_SentPointConfirmation_Tests.py <source root>
"""Execute the production coordinate comparison and ledger completion slices."""
import pathlib
import re
import subprocess
import sys
import tempfile

pf_root = pathlib.Path(sys.argv[1]).resolve()
pf_contract = (pf_root / "pf_Contract.h").read_text()
pf_app = (pf_root / "pf_DecompApp.cpp").read_text()


def pf_body(pf_text, pf_marker):
    pf_start = pf_text.index(pf_marker)
    pf_open = pf_text.index("{", pf_start)
    pf_depth = 1
    pf_end = pf_open + 1
    while pf_depth:
        pf_depth += (pf_text[pf_end] == "{") - (pf_text[pf_end] == "}")
        pf_end += 1
    return pf_text[pf_start:pf_end]


pf_compare = pf_body(pf_contract, "inline bool pf_ContractColumnStandsForPart(")
pf_function = pf_body(pf_app, "pf_ConfirmVerdict pf_DecompApp::candidateConfirmCheck(")
pf_choose_start = pf_function.index("    const double tol = tolScale * std::max(1.0, xmax);")
pf_choose_end = pf_function.index("    else\n    {", pf_function.index("    if (single != nullptr)"))
pf_choose = pf_function[pf_choose_start:pf_choose_end]
pf_check_start = pf_function.index("    // the completed point against this mid's own rows")
pf_check_end = pf_function.index("    h.worstResidual = residual;", pf_check_start)
pf_check = pf_function[pf_check_start:pf_check_end]


# Local names are relabeled consistently; expressions and control flow are unchanged.
pf_names = {'full': 'pf_full', 'reply': 'pf_reply', 'confirmed': 'pf_confirmed', 'why': 'pf_why', 'colLB': 'pf_colLB', 'colUB': 'pf_colUB', 'part': 'pf_part', 'densePart': 'pf_densePart', 'nCols': 'pf_columnCount', 'tolScale': 'pf_toleranceScale', 'xmax': 'pf_maximumCoordinate', 'core': 'pf_core', 'ledger': 'pf_ledger', 'h': 'pf_verdict', 'how': 'pf_how', 'single': 'pf_single', 'strictPoint': 'pf_strictPoint', 'column': 'pf_column', 'scale': 'pf_scale', 'largest': 'pf_largest', 'i': 'pf_index', 'tol': 'pf_tolerance', 'valueOf': 'pf_valueOf', 'sparse': 'pf_sparse', 'col': 'pf_col', 'e': 'pf_term', 'eligible': 'pf_eligible', 'e_it': 'pf_entryIterator', 'entry': 'pf_ledgerEntry', 'cols': 'pf_columns', 'equal': 'pf_equal', 'possible': 'pf_possible', 'c': 'pf_columnIndex', 'p': 'pf_candidateValue', 'q': 'pf_ledgerValue', 'lb': 'pf_lower', 'ub': 'pf_upper', 'xbar': 'pf_completed', 'residual': 'pf_residual', 'tolUsed': 'pf_toleranceUsed', 'where': 'pf_where'}
pf_cpp_token = re.compile('"(?:\\\\.|[^"\\\\])*"|\\\'(?:\\\\.|[^\\\'\\\\])*\\\'|//[^\\n]*|/\\*[\\s\\S]*?\\*/|\\b[A-Za-z_]\\w*\\b')
def pf_relabel(pf_text):
    return pf_cpp_token.sub(lambda pf_match: pf_names.get(pf_match.group(0), pf_match.group(0)), pf_text)
pf_compare = pf_relabel(pf_compare)
pf_choose = pf_relabel(pf_choose)
pf_check = pf_relabel(pf_check)

pf_program = r'''
#include <algorithm>
#include <cmath>
#include <deque>
#include <iomanip>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>
struct pf_LedgerEntry {
    std::vector<std::pair<int, double>> pf_full, pf_reply;
};
struct pf_ConfirmVerdict { bool pf_confirmed = false; std::string pf_why; };
struct pf_Model { std::vector<double> pf_colLB{0,0,0}, pf_colUB{2,2000000,10}; };
''' + pf_compare + r'''
pf_ConfirmVerdict pf_confirm(const std::map<int,double>& pf_part, bool pf_densePart, double& pf_checked) {
    const int pf_columnCount = 3;
    const double pf_toleranceScale = 1e-9;
    double pf_maximumCoordinate = 0;
    for (const auto& pf_entry : pf_part) pf_maximumCoordinate = std::max(pf_maximumCoordinate, std::fabs(pf_entry.second));
    const pf_Model pf_model;
    const pf_Model* pf_core = &pf_model;
    std::deque<pf_LedgerEntry> pf_ledger;
    pf_LedgerEntry pf_entry;
    pf_entry.pf_full = {{0,1},{1,1000000},{2,7}};
    pf_entry.pf_reply = {{0,1},{1,1000000}};
    pf_ledger.push_back(pf_entry);
    pf_ConfirmVerdict pf_verdict;
    std::string pf_how;
''' + pf_choose + r'''
    if (pf_single == nullptr) return pf_verdict;
    const auto pf_strictPoint = [&pf_checked](const double* pf_x, int,
        double& pf_residual, double& pf_tol, std::string&) {
        pf_checked = 1000000 * pf_x[0] - pf_x[1];
        pf_residual = std::fabs(pf_checked);
        pf_tol = 1e-9;
        return pf_residual <= pf_tol && pf_x[2] == 7;
    };
''' + pf_check + r'''
    return pf_verdict;
}
int main() {
    const std::vector<double> pf_part{1-5e-7,1000000}, pf_column{1,1000000};
    const bool pf_same = pf_ContractColumnStandsForPart(pf_part, pf_column, 1e-9);
    double pf_checked = 0, pf_neighbor_checked = 0;
    const bool pf_confirmed = pf_confirm({{0,pf_part[0]},{1,pf_part[1]}}, true, pf_checked).pf_confirmed;
    const bool pf_neighbor = pf_confirm({{0,1},{1,1000000}}, true, pf_neighbor_checked).pf_confirmed;
    std::cout << std::setprecision(17)
      << "parent_substitutes=" << pf_same
      << " child_confirmed=" << pf_confirmed
      << " sent_residual=" << (1000000*pf_part[0]-pf_part[1])
      << " checked_residual=" << pf_checked
      << " objective=" << pf_part[1]
      << " neighbor_confirmed=" << pf_neighbor << '\n';
    return (!pf_same && !pf_confirmed && pf_neighbor) ? 0 : 1;
}
'''
with tempfile.TemporaryDirectory(prefix="pf_witness_identity_") as pf_tmp:
    pf_source = pathlib.Path(pf_tmp) / "pf_probe.cpp"
    pf_binary = pathlib.Path(pf_tmp) / "pf_probe"
    # the headers the strict check reads a row with: its outward enclosure and the side a value is beyond
    pf_headers = '#include <limits>\n#include "%s"\n#include "%s"\n' % (pf_root / 'pf_RowActivity.h', pf_root / 'pf_PointRules.h')
    pf_source.write_text(pf_headers + pf_program)
    subprocess.run(["c++", "-std=c++17", "-O0", str(pf_source), "-o", str(pf_binary)], check=True)
    sys.exit(subprocess.run([str(pf_binary)]).returncode)