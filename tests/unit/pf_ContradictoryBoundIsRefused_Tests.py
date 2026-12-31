#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_ContradictoryBoundIsRefused_Tests.py -- a valid bound above a checked incumbent is a contradiction, not a closed
# gap.
#
# pf_AlpsDecompModel::pfRaiseTrueLBToValid is compiled from the product's header text with stand-ins for what it reads
# (the contract's value rule and its stop tolerance 1e-6, the bound's printer, CoinError), and run from a bound held so
# far:
#   bound 11 over incumbent 10 (held 9)            -> refused as the solve's error; 9 stands
#   bound -9 over incumbent -10 (held -11)         -> refused; -11 stands
#   bound 10 + 5e-6 over incumbent 10 (held 9)     -> within the stop tolerance (1e-5 at 10): the bound is 10
#   the neighbors, from no bound held: (0, 0) -> 0; (-10, -10) -> -10; -10 with no incumbent -> -10
#   pf_ContradictoryBoundIsRefused_Tests.py <source root> [c++ compiler]
import pathlib
import subprocess
import sys
import tempfile

SIGNATURE = "    void pfRaiseTrueLBToValid(const double validBound, const double incumbent)\n    {"

STANDINS = r'''
#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>
#define ALPS_OBJ_MAX_LESS 1.0e75
struct CoinError
{
    std::string message;
    CoinError(const std::string& text, const char*, const char*) : message(text) {}
};
inline bool pf_ContractValueInHand(double value) { return std::isfinite(value) && std::fabs(value) < 1.0e+30; }
inline double pf_ContractStopTol() { return 1.0e-6; }
inline std::string pf_GapTraceFull(double value) { return std::to_string(value); }
struct pf_Model
{
    double m_pfTrueLB = 1.0e76;
'''

MAIN = r'''
};

int main()
{
    struct Case { const char* name; double held; double bound; double incumbent; bool refused; double after; };
    const Case cases[] = {
        {"bound_over_incumbent", 9.0, 11.0, 10.0, true, 9.0},
        {"negative_bound_over_incumbent", -11.0, -9.0, -10.0, true, -11.0},
        {"within_stop_tolerance", 9.0, 10.0 + 5.0e-6, 10.0, false, 10.0},
        {"zero_optimum", 1.0e76, 0.0, 0.0, false, 0.0},
        {"negative_optimum", 1.0e76, -10.0, -10.0, false, -10.0},
        {"bound_only", 1.0e76, -10.0, 1.0e76, false, -10.0},
    };
    int failures = 0;
    for (const Case& c : cases)
    {
        pf_Model model;
        model.m_pfTrueLB = c.held;
        bool refused = false;
        try { model.pfRaiseTrueLBToValid(c.bound, c.incumbent); }
        catch (const CoinError&) { refused = true; }
        const bool ok = refused == c.refused && model.m_pfTrueLB == c.after;
        std::cout << (ok ? "ok    " : "FAIL  ") << c.name << ": refused=" << refused << " bound_after=" << model.m_pfTrueLB
                  << " (want " << c.refused << ", " << c.after << ")\n";
        if (!ok) ++failures;
    }
    return failures == 0 ? 0 : 1;
}
'''


def member(text):
    begin = text.index(SIGNATURE)
    i = text.index("{", begin)
    depth = 0
    while True:
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return text[begin:i + 1]
        i += 1


def main():
    root = pathlib.Path(sys.argv[1])
    cxx = sys.argv[2] if len(sys.argv) > 2 else "c++"
    source = STANDINS + member((root / "pf_AlpsDecompModel.h").read_text()) + MAIN
    with tempfile.TemporaryDirectory(prefix="pf_contradictory_bound_") as tmp:
        unit = pathlib.Path(tmp) / "case.cpp"
        binary = pathlib.Path(tmp) / "case"
        unit.write_text(source)
        subprocess.run([cxx, "-std=c++17", str(unit), "-o", str(binary)], check=True)
        return subprocess.run([str(binary)], check=False).returncode


if __name__ == "__main__":
    raise SystemExit(main())
