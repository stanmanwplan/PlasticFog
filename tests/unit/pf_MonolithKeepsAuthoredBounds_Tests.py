#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_MonolithKeepsAuthoredBounds_Tests.py -- the monolith's domain reader returns the authored expression: blanks inside
# strings kept, keyword substrings inside names and strings not taken for keywords, brackets in strings not counted,
# a conditional kept whole, a priority clause ending the bound; comparison normalizes outside strings only. The
# reader's functions compiled from pf_MonolithAssembler.cpp.
#   pf_MonolithKeepsAuthoredBounds_Tests.py <source root> <c++>
import pathlib
import subprocess
import sys
import tempfile

pf_source = pathlib.Path(sys.argv[1])
pf_compiler = sys.argv[2]

def pf_slice(pf_file, pf_start, pf_stop):
    pf_text = (pf_source / pf_file).read_text()
    if pf_text.count(pf_start) != 1:
        raise RuntimeError("source start is not unique: " + pf_start)
    pf_begin = pf_text.index(pf_start)
    pf_end = pf_text.index(pf_stop, pf_begin + len(pf_start))
    return pf_text[pf_begin:pf_end]

def pf_run(pf_cpp):
    with tempfile.TemporaryDirectory(prefix="pf_master_") as pf_tmp:
        pf_dir = pathlib.Path(pf_tmp)
        pf_unit = pf_dir / "pf_case.cpp"
        pf_binary = pf_dir / "pf_case"
        pf_unit.write_text(pf_cpp)
        subprocess.run([pf_compiler, "-std=c++17", "-Wall", "-Wextra", "-pedantic",
                        "-I", str(pf_source), str(pf_unit), "-o", str(pf_binary)], check=True)
        pf_result = subprocess.run([str(pf_binary)], text=True, capture_output=True)
        print(pf_result.stdout, end="")
        print(pf_result.stderr, end="", file=sys.stderr)
        raise SystemExit(pf_result.returncode)

pf_cpp = r"""
#include <cstdlib>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>
"""
pf_cpp += pf_slice("pf_MonolithAssembler.cpp", "bool isIdentStart(char c)",
                   "//  The document view the assembly needs, derived once.")
pf_cpp += r"""
int main()
{
    const auto pf_domain = [](const std::string& pf_statement) {
        return domainOfDeclaration(pf_statement, parseStatement(pf_statement));
    };
    const VarDomain pf_spaced = pf_domain(R"(var pf_theta real <= cap["a b"] )");
    const VarDomain pf_joined = pf_domain(R"(var pf_theta real <= cap["ab"] )");
    const VarDomain pf_named = pf_domain("var pf_theta real <= priority_cap");
    const VarDomain pf_string = pf_domain(R"(var pf_theta real <= cap["startval"] )");
    const VarDomain pf_indexed = pf_domain(R"(var x[<s> in {"["}] real <= 2 )");
    const VarDomain pf_plain = pf_domain("var pf_theta real >= 0 <= 38.5 priority 4");
    const VarDomain pf_space = pf_domain(R"(var pf_theta real <= cap [ "a b" ] )");
    const VarDomain pf_conditional = pf_domain("var pf_theta real <= if p >= 1 then 2 else 3 end priority 4");
    // two blanks inside a string are kept as written, in the bound's text and by the comparison, which strips blanks
    // outside strings only ("a  b" and "a b" are two strings); a bracket inside a string ends no bound
    const VarDomain pf_blanks = pf_domain(R"(var pf_theta real <= cap["a  b"] )");
    const VarDomain pf_bracket = pf_domain(R"(var pf_theta real >= cap["a[b"] <= 5 )");
    std::cout << "ceiling=" << pf_spaced.upper << '\n'
              << "distinct_refused=" << domainAllowsLess(pf_spaced, pf_joined) << '\n'
              << "named_ceiling=" << pf_named.upper << '\n'
              << "string_keyword=" << pf_string.upper << '\n'
              << "indexed_upper=" << pf_indexed.upper << '\n'
              << "numeric_ceiling=" << pf_plain.upper << '\n'
              << "same_domain=" << !domainAllowsLess(pf_spaced, pf_space) << '\n'
              << "conditional=" << pf_conditional.upper << '\n'
              << "blanks_ceiling=" << pf_blanks.upper << '\n'
              << "blanks_distinct=" << domainAllowsLess(pf_blanks, pf_spaced) << '\n'
              << "bracket_floor=" << pf_bracket.lower << " bracket_ceiling=" << pf_bracket.upper << '\n';
    return !(pf_spaced.upper == R"(cap["a b"])"
        && domainAllowsLess(pf_spaced, pf_joined)
        && pf_named.upper == "priority_cap"
        && pf_string.upper == R"(cap["startval"])"
        && pf_indexed.upper == "2" && pf_plain.upper == "38.5"
        && !domainAllowsLess(pf_spaced, pf_space)
        && pf_conditional.upper == "if p >= 1 then 2 else 3 end"
        && pf_blanks.upper == R"(cap["a  b"])" && domainAllowsLess(pf_blanks, pf_spaced)
        && pf_bracket.lower == R"(cap["a[b"])" && pf_bracket.upper == "5");
}
"""
pf_run(pf_cpp)