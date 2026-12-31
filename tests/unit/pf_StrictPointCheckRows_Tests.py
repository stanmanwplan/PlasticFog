#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_StrictPointCheckRows_Tests.py -- the strict point check of a candidate (pf_DecompApp::strictPoint) sums a row in
# the outward enclosure and measures a violation against the side the activity is beyond.
#
# The function is compiled from the product's source text with the stand-ins of the tree's own test of it
# (tests/unit/pf_ExactSelectionIsChecked_Tests.py: its preamble is read from that file), and the product's two headers
# the check reads a row with (pf_RowActivity.h, pf_PointRules.h).
#
#   cancellation   the row 2^54 x0 + x1 - 2^54 x2 = 0 at (1, 1, 1): the activity is 1, a plain double sum gives 0; the
#                  enclosure holds 1, so the point is refused
#   ranged_row     the row 1 <= x0 <= 1e9 at x0 = 0.5: half a unit below its lower side; measured against that side the
#                  tolerance is 1e-9 and the point is refused (against the farther side it would be 1, and accepted)
#   controls       x0 + x1 = 1 at (0.5, 0.5) is accepted and at (0.5, 0.4) refused
#   integers       an integer column at 2^52 + 1 is integral (round(x) is x; floor(x + 0.5) is x + 1), and at
#                  2^51 + 0.5 it is half a unit off and refused
#   balance        a balance row whose large terms cancel, 2^54 x0 - x1 - 2^54 x2 >= 0: its enclosure cannot tell, and
#                  its exact activity decides -- at (1, 5e-10, 1), 5e-10 below the side, within 1e-9: accepted, the
#                  check's record counting the row settled exactly; at (1, 2e-9, 1), beyond: refused
#
#   pf_StrictPointCheckRows_Tests.py --root <source root> [--compiler c++]
# Exit 0: both witnesses are refused, the controls hold and the integers are judged by their distance. Exit 1: otherwise.
import argparse
import pathlib
import subprocess
import tempfile

parser = argparse.ArgumentParser()
parser.add_argument("--root", required=True)
parser.add_argument("--compiler", default="c++")
args = parser.parse_args()
root = pathlib.Path(args.root)
source = (root / "pf_DecompApp.cpp").read_text()
tree_test = (root / "tests/unit/pf_ExactSelectionIsChecked_Tests.py").read_text()
begin = tree_test.index("pf_preamble = r'''") + len("pf_preamble = r'''")
preamble = tree_test[begin:tree_test.index("'''", begin)]


def function(name):
    start = source.index("bool pf_DecompApp::" + name + "(")
    return source[start:source.index("\n}\n", start) + 3]


main = r'''
static bool strictOn(const std::vector<CoinPackedVector>& rows, const std::vector<double>& rowLB,
                     const std::vector<double>& rowUB, const std::vector<double>& colUB, const std::vector<double>& x,
                     double& residual, double& tolerance, std::string& where)
{
    CoinPackedMatrix matrix;
    matrix.pf_rows = rows;
    DecompConstraintSet core;
    core.M = &matrix;
    core.colLB.assign(x.size(), 0.0);
    core.colUB = colUB;
    core.rowLB = rowLB;
    core.rowUB = rowUB;
    for (std::size_t r = 0; r < rows.size(); ++r) core.pf_rowNames.push_back("row" + std::to_string(r));
    core.integerMark.assign(x.size(), 'C');
    core.nBaseRowsOrig = static_cast<int>(rows.size());
    DecompAlgo algo;
    pf_DecompApp app;
    app.pf_algo = &algo;
    app.m_modelCore.pf_model = &core;
    return app.strictPoint(x.data(), static_cast<int>(x.size()), residual, tolerance, where);
}

int main()
{
    std::cout << std::setprecision(17);
    int accepted = 0;
    double residual = 0.0, tolerance = 0.0;
    std::string where;
    const double big = 18014398509481984.0;   // 2^54

    bool ok = strictOn({{{0, 1, 2}, {big, 1.0, -big}}}, {0.0}, {0.0}, {2.0, 2.0, 2.0}, {1.0, 1.0, 1.0}, residual, tolerance, where);
    std::cout << "cancellation accepted=" << ok << " (the activity is 1, the row is = 0) residual_seen=" << residual << " where=" << where << "\n";
    accepted += ok ? 1 : 0;

    ok = strictOn({{{0}, {1.0}}}, {1.0}, {1.0e9}, {2.0e9}, {0.5}, residual, tolerance, where);
    std::cout << "ranged_row accepted=" << ok << " (x0 = 0.5 under the row 1 <= x0 <= 1e9) residual_seen=" << residual
              << " tolerance_used=" << tolerance << " where=" << where << "\n";
    accepted += ok ? 1 : 0;

    const bool inside = strictOn({{{0, 1}, {1.0, 1.0}}}, {1.0}, {1.0}, {1.0, 1.0}, {0.5, 0.5}, residual, tolerance, where);
    const bool outside = strictOn({{{0, 1}, {1.0, 1.0}}}, {1.0}, {1.0}, {1.0, 1.0}, {0.5, 0.4}, residual, tolerance, where);
    std::cout << "controls inside_accepted=" << inside << " outside_accepted=" << outside << "\n";

    // an integer column past 2^52: the double holds every integer there but not x + 0.5, so the distance to the nearest
    // integer is taken from round(x); 2^52 + 1 is integral, 2^51 + 0.5 (a double, half a unit off) is not
    const auto integerOn = [&](double value) -> bool
    {
        CoinPackedMatrix matrix;
        DecompConstraintSet core;
        core.M = &matrix;
        core.colLB.assign(1U, 0.0);
        core.colUB.assign(1U, 9007199254740992.0);   // 2^53
        core.integerVars.push_back(0);
        core.integerMark.assign(1U, 'I');
        DecompAlgo algo;
        pf_DecompApp app;
        app.pf_algo = &algo;
        app.m_modelCore.pf_model = &core;
        const double point[1] = { value };
        return app.strictPoint(point, 1, residual, tolerance, where);
    };
    const bool largeInteger = integerOn(4503599627370497.0);      // 2^52 + 1
    std::cout << "integer_past_2_52 accepted=" << largeInteger << " residual_seen=" << residual << " where=" << where << "\n";
    const bool halfOff = integerOn(2251799813685248.5);           // 2^51 + 0.5
    std::cout << "half_off accepted=" << halfOff << " residual_seen=" << residual << " where=" << where << "\n";

    // a balance row whose large terms cancel: the enclosure cannot tell, the exact activity decides
    std::ostringstream record;
    std::streambuf* const saved = std::cout.rdbuf(record.rdbuf());
    const bool balanceWithin = strictOn({{{0, 1, 2}, {big, -1.0, -big}}}, {0.0}, {1.0e30}, {2.0, 2.0, 2.0}, {1.0, 5.0e-10, 1.0},
                                        residual, tolerance, where);
    std::cout.rdbuf(saved);
    std::cout << "balance_within accepted=" << balanceWithin << " residual_seen=" << residual << " record=" << record.str();
    const bool recorded = record.str().find("PF_ROW_CHECK event=settled_exactly check=strict_point") != std::string::npos
                          && record.str().find(" rows=1 refused=0 worst_row=core:row0 ") != std::string::npos;
    const bool balanceBeyond = strictOn({{{0, 1, 2}, {big, -1.0, -big}}}, {0.0}, {1.0e30}, {2.0, 2.0, 2.0}, {1.0, 2.0e-9, 1.0},
                                        residual, tolerance, where);
    std::cout << "balance_beyond accepted=" << balanceBeyond << " residual_seen=" << residual << " where=" << where << "\n";

    const bool green = accepted == 0 && inside && !outside && largeInteger && !halfOff && balanceWithin && recorded
                       && !balanceBeyond;
    std::cout << "verdict=" << (green ? "GREEN" : "RED the strict point check judges a row or an integer wrongly") << "\n";
    return green ? 0 : 1;
}
'''

with tempfile.TemporaryDirectory(prefix="pf_strict_rows_") as tmp:
    cpp = pathlib.Path(tmp) / "t.cpp"
    headers = '#include <limits>\n#include "%s"\n#include "%s"\n#include "%s"\n' % (
        root.resolve() / "pf_RowActivity.h", root.resolve() / "pf_PointRules.h", root.resolve() / "pf_RowCheck.h")
    cpp.write_text(headers + preamble + "\n" + function("strictPoint") + "\n" + main)
    exe = pathlib.Path(tmp) / "t"
    built = subprocess.run([args.compiler, "-std=c++17", "-O0", "-o", str(exe), str(cpp)], capture_output=True, text=True)
    if built.returncode != 0:
        print(built.stderr[:3000])
        raise SystemExit(2)
    ran = subprocess.run([str(exe)], capture_output=True, text=True)
    print(ran.stdout, end="")
    raise SystemExit(ran.returncode)
