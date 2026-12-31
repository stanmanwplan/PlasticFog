#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_MidSentPrice_Tests.py -- a mid's proven reply describes the point it transmits.
#
# The honest certificate of pf_RmpService_Solver_Manager::actionMidPackageSubprobSolutionForRmp and the sent price it
# reads are compiled from the product's source with stand-ins: a reply whose transmitted point drops an interface
# coordinate, so its price at the request's prices is not the valid bound, is not certified proven; a contradictory or
# absent bound certifies nothing; an exactly priced rescaled point, the origin, the existing slack, quoted names,
# duplicate assignments and unpriced coordinates are certified as before.
#   pf_MidSentPrice_Tests.py --root <source root> [--compiler <c++>]
import argparse
import pathlib
import subprocess
import tempfile

pf_parser = argparse.ArgumentParser()
pf_parser.add_argument("--root", required=True)
pf_parser.add_argument("--compiler", default="c++")
pf_args = pf_parser.parse_args()
pf_root = pathlib.Path(pf_args.root)
pf_text = (pf_root / "pf_RmpService_Solver_Manager.cpp").read_text()
pf_function = "void pf_RmpService_Solver_Manager::actionMidPackageSubprobSolutionForRmp()"
pf_begin = pf_text.index(pf_function)
pf_begin = pf_text.index("\t\t\tif (honest.valid)\n\t\t\t{\n", pf_begin)
pf_begin = pf_text.index("{\n", pf_begin) + 2
pf_end = pf_text.index("\t\t\t\tif (midToken == PF_CLAIM_TOKEN_PROVEN && !certified)", pf_begin)
pf_body = pf_text[pf_begin:pf_end]
pf_support = r'''
#include "pf_ClaimStamp.h"
#include <cmath>
#include <iostream>
#include <limits>
#include <string>
#include <vector>
struct pf_Honest
{
    double hidden = 0.0;
    double trueLB = 0.0;
    long unguarded = 0;
    bool budgetHit = false;
    bool standIn = false;
};
struct pf_Var { std::string fullName; double pf_value; };
struct pf_List { std::vector<pf_Var> varValues; };
struct pf_Request { pf_List reducedCosts; };
double pf_VarValueToDouble(const pf_Var& pf_value) { return pf_value.pf_value; }
bool pfIsZero(double pf_value) { return std::fabs(pf_value) < 1.0e-8; }
double pf_HonestTolerance() { return 1.0e-5; }
bool pf_Certifies(const pf_Honest& honest,
    [[maybe_unused]] const pf_List& m_MidColumn,
    [[maybe_unused]] const pf_Request& m_MidRequest)
{
'''
pf_cases = r'''
    return certified;
}
int main()
{
    int pf_failures = 0;
    const auto pf_check = [&](const char* pf_name, double pf_amount,
        std::vector<pf_Var> pf_prices, double pf_bound, bool pf_expected)
    {
        pf_Honest pf_honest;
        pf_honest.trueLB = pf_bound;
        const pf_List pf_column{{{"y", pf_amount}}};
        const pf_Request pf_request{{pf_prices}};
        const bool pf_actual = pf_Certifies(pf_honest, pf_column, pf_request);
        std::cout << pf_name << " token=" << (pf_actual ? "proven" : "inner_truncated")
                  << " bound=" << pf_bound << " certified=" << pf_actual
                  << " expected=" << pf_expected << '\n';
        if (pf_actual != pf_expected) ++pf_failures;
    };
    pf_check("dropped_interface", 0.0, {{"y", -2.0e8}}, -1.0, false);
    pf_check("parent_drops_interface", 5.0e-9, {{"y", -2.0e8}}, -1.0, false);
    pf_check("scaled_exact_neighbor", 1.0, {{"y", -1.0}}, -1.0, true);
    pf_check("legitimate_origin", 0.0, {{"y", 2.0e8}}, 0.0, true);
    pf_check("existing_slack_neighbor", 0.0, {{"y", -1.0}}, -5.0e-6, true);
    pf_check("quoted_name", 1.0, {{"\"y\"", -1.0}}, -1.0, true);
    pf_check("duplicate_last_assignment", 1.0, {{"y", -2.0}, {"y", -1.0}}, -1.0, true);
    pf_check("unpriced_coordinate", 1.0, {}, 0.0, true);
    pf_check("contradictory_bound", 1.0, {{"y", -2.0}}, -1.0, false);
    pf_check("absent_bound", 0.0, {}, -std::numeric_limits<double>::infinity(), false);
    return pf_failures == 0 ? 0 : 1;
}
'''
with tempfile.TemporaryDirectory(prefix="pf_mid_price_") as pf_directory:
    pf_path = pathlib.Path(pf_directory)
    pf_source = pf_path / "pf_mid_price.cpp"
    pf_binary = pf_path / "pf_mid_price"
    pf_source.write_text(pf_support + pf_body + pf_cases)
    subprocess.run([pf_args.compiler, "-std=c++17", "-O0", "-Wall", "-Wextra", "-Werror",
                    "-I", str(pf_root), str(pf_source), "-o", str(pf_binary)], check=True)
    pf_run = subprocess.run([str(pf_binary)], check=False)
    raise SystemExit(pf_run.returncode)