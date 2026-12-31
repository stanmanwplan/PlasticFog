#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_NearestMixCompletion_Tests.py -- the mid judges a stored point or mix that stands for the sent coordinates in their
# place and the sent coordinates otherwise; a mixture whose first hull mix sits at the band's edge is taken again with
# the mix nearest the sent coordinates; a part outside the hull stays declined: the completion and judgment of
# candidateConfirmCheck, compiled from the product's source with stand-ins for the least-deviation mix and the rows.
#   pf_NearestMixCompletion_Tests.py <source root>
"""Execute the production nearest-mix completion block."""
import pathlib
import subprocess
import sys
import tempfile

pf_root = pathlib.Path(sys.argv[1]).resolve()
pf_app = (pf_root / "pf_DecompApp.cpp").read_text()
pf_contract = (pf_root / "pf_Contract.h").read_text()
pf_start_marker = "    // The sender's coordinates stay as sent;"
pf_end_marker = "    h.namesGiven = static_cast<unsigned long>(point.size());"
if pf_app.count(pf_start_marker) != 1:
    raise SystemExit("expected one completion block in pf_DecompApp.cpp")
pf_start = pf_app.index(pf_start_marker)
pf_block = pf_app[pf_start:pf_app.index(pf_end_marker, pf_start)]
pf_rule_start = pf_contract.index("inline bool pf_ContractColumnStandsForPart(")
pf_rule_open = pf_contract.index("{", pf_rule_start)
pf_depth, pf_rule_end = 1, pf_rule_open + 1
while pf_depth:
    pf_depth += {"{": 1, "}": -1}.get(pf_contract[pf_rule_end], 0)
    pf_rule_end += 1
pf_rule = pf_contract[pf_rule_start:pf_rule_end]

pf_program = r'''
#include <cmath>
#include <cstddef>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

struct pf_LedgerEntry
{
    std::vector<std::pair<int, double> > full;
    std::vector<std::pair<int, double> > reply;
    bool seed = false;
};
struct pf_ConfirmVerdict
{
    bool confirmed = false;
    double worstResidual = 0.0;
    std::string worstRow;
    std::string why;
};
''' + pf_rule + r'''

// the least max-deviation mix: the one each case names (none: its solve failed)
static std::vector<double> pf_given;
inline double pf_OracleEngineSecondsNamed() { return 0.0; }
static bool pfLedgerMinDeviation(const std::map<int, double>&, const std::vector<const pf_LedgerEntry*>&,
                                    double& t, int& worstCol, double& worstDev, int& positive,
                                    std::vector<double>* muOut, bool, bool* limitEnded = nullptr)
{
    if (limitEnded != nullptr) *limitEnded = false;
    t = 0.0;
    worstCol = -1;
    worstDev = 0.0;
    positive = 0;
    if (pf_given.empty()) return false;
    if (muOut != nullptr) *muOut = pf_given;
    return true;
}

// the mid's one row: 1e6 * (sent coordinate 0 - private coordinate 1) = 0, at 1e-9
struct pf_Mid
{
    bool strictPoint(const double* x, int, double& residual, double& tolerance, std::string& where)
    {
        residual = std::fabs(1.0e6 * x[0] - 1.0e6 * x[1]);
        tolerance = 1.0e-9;
        where = (residual <= tolerance) ? "-" : "core:couple";
        return residual <= tolerance;
    }
    // xbar arrives as the first mix's completion (its coordinates, sent ones included)
    pf_ConfirmVerdict judge(const std::map<int, double>& part, const std::vector<const pf_LedgerEntry*>& eligible,
                               std::vector<double>& xbar, std::string& how)
    {
        const int nCols = 2;
        const double tolScale = 1.0e-9;
        const pf_LedgerEntry* single = nullptr;
        const bool densePart = true;
        pf_ConfirmVerdict h;
''' + pf_block + r'''
        return h;
    }
};

int main()
{
    pf_LedgerEntry pf_a{{{0, 1.0}, {1, 1.0}}, {{0, 1.0}}};
    pf_LedgerEntry pf_b{{{0, 3.0}, {1, 3.0}}, {{0, 3.0}}};
    const std::vector<const pf_LedgerEntry*> pf_eligible{&pf_a, &pf_b};
    pf_Mid pf_mid;
    bool pf_ok = true;

    // the midpoint of the two stored points, sent as 2; the first mix sits 5e-7 off the middle (coordinates 2 + 1e-6),
    // outside the sent coordinate's band: judged as sent it misses the row by 1; the nearest mix stands for it
    {
        std::vector<double> pf_xbar{2.0 + 1.0e-6, 2.0 + 1.0e-6};
        std::string pf_how = "hull;k=2";
        pf_given = {0.5, 0.5};
        const pf_ConfirmVerdict pf_h = pf_mid.judge({{0, 2.0}}, pf_eligible, pf_xbar, pf_how);
        std::cout << "inside confirmed=" << pf_h.confirmed << " how=" << pf_how << " point=" << pf_xbar[0] << "," << pf_xbar[1] << "\n";
        pf_ok = pf_ok && pf_h.confirmed && pf_how == "hull;k=2;nearest" && pf_xbar[0] == 2.0 && pf_xbar[1] == 2.0;
    }
    // the same part sent with a recomposition's noise (2 + 2^-51, inside its band): the first mix stands for it and is
    // judged in its place; judged as sent it would miss the row by 4.4e-10 * 1e6
    {
        std::vector<double> pf_xbar{2.0, 2.0};
        std::string pf_how = "hull;k=2";
        pf_given.clear();
        const pf_ConfirmVerdict pf_h = pf_mid.judge({{0, 2.0 + std::ldexp(1.0, -51)}}, pf_eligible, pf_xbar, pf_how);
        std::cout << "noise confirmed=" << pf_h.confirmed << " how=" << pf_how << "\n";
        pf_ok = pf_ok && pf_h.confirmed && pf_how == "hull;k=2";
    }
    // a part outside the hull (5 against stored 1 and 3): no mix stands for it, and judged as sent it misses the row
    {
        std::vector<double> pf_xbar{3.0, 3.0};
        std::string pf_how = "hull;k=1";
        pf_given = {0.0, 1.0};
        const pf_ConfirmVerdict pf_h = pf_mid.judge({{0, 5.0}}, pf_eligible, pf_xbar, pf_how);
        std::cout << "outside confirmed=" << pf_h.confirmed << " row=" << pf_h.worstRow << " how=" << pf_how << "\n";
        pf_ok = pf_ok && !pf_h.confirmed && pf_h.worstRow == "core:couple" && pf_how == "hull;k=1";
    }
    // no nearest mix formed: the first verdict stands
    {
        std::vector<double> pf_xbar{2.0 + 1.0e-6, 2.0 + 1.0e-6};
        std::string pf_how = "hull;k=2";
        pf_given.clear();
        const pf_ConfirmVerdict pf_h = pf_mid.judge({{0, 2.0}}, pf_eligible, pf_xbar, pf_how);
        std::cout << "unsolved confirmed=" << pf_h.confirmed << " how=" << pf_how << "\n";
        pf_ok = pf_ok && !pf_h.confirmed && pf_how == "hull;k=2";
    }
    return pf_ok ? 0 : 1;
}
'''

with tempfile.TemporaryDirectory(prefix="pf_nearest_mix_") as pf_tmp:
    pf_source = pathlib.Path(pf_tmp) / "pf_nearest_mix.cpp"
    pf_binary = pathlib.Path(pf_tmp) / "pf_nearest_mix"
    # the headers the strict check reads a row with: its outward enclosure and the side a value is beyond
    pf_headers = '#include <limits>\n#include "%s"\n#include "%s"\n' % (pf_root / 'pf_RowActivity.h', pf_root / 'pf_PointRules.h')
    pf_source.write_text(pf_headers + pf_program)
    subprocess.run(["c++", "-std=c++17", "-O0", str(pf_source), "-o", str(pf_binary)], check=True)
    sys.exit(subprocess.run([str(pf_binary)]).returncode)
