#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_MonolithCaseRunner.py -- compiles one monolith case (a C++ test of pf_MonolithAssembler) with the assembler and the
# staging sources it calls, beside a stand-in for the problem input, and runs it; its exit is the case's.
#   pf_MonolithCaseRunner.py <source root> <case .cpp>
import argparse
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import tempfile


pf_parser = argparse.ArgumentParser()
pf_parser.add_argument("source_root", type=Path)
pf_parser.add_argument("test_source", type=Path)
pf_args = pf_parser.parse_args()
with tempfile.TemporaryDirectory(prefix="pf_monolith_identity_") as pf_directory:
    pf_path = Path(pf_directory)
    for pf_name in ("pf_MonolithAssembler.cpp", "pf_MonolithAssembler.h",
                    "pf_ProblemInput.h", "pf_StagingPlan.h",
                    "pf_ZimplStaging.cpp", "pf_ZimplStaging.h"):
        shutil.copyfile(pf_args.source_root / pf_name, pf_path / pf_name)
    (pf_path / "pf_Error.h").write_text("#pragma once\nstruct pf_Status {};\n")
    (pf_path / "pf_Json.h").write_text(r'''#pragma once
#include <string>
struct pf_JsonValue { static pf_JsonValue object() { return {}; } };
struct pf_JsonParseOptions {};
namespace pf_Json {
inline std::string escapePointerToken(const std::string& pf_text) {
    std::string pf_result;
    for (const char pf_char : pf_text) {
        if (pf_char == '~') pf_result += "~0";
        else if (pf_char == '/') pf_result += "~1";
        else pf_result += pf_char;
    }
    return pf_result;
}
}
''')
    (pf_path / "pf_support.cpp").write_text(r'''#include "pf_ProblemInput.h"
const char* pf_ProblemInput::toString(pf_DecompositionBinding pf_value) noexcept {
    switch (pf_value) {
    case pf_DecompositionBinding::DantzigWolfe: return "dantzig_wolfe";
    case pf_DecompositionBinding::Lagrangian: return "lagrangian";
    case pf_DecompositionBinding::Benders: return "benders";
    case pf_DecompositionBinding::PrimalSubgradient: return "primal_subgradient";
    }
    return "unknown";
}
''')
    shutil.copyfile(pf_args.test_source, pf_path / "pf_test.cpp")
    pf_compiler = shlex.split(os.environ.get("CXX", "c++"))
    subprocess.run(pf_compiler + ["-std=c++17", "-O0", "-Wall", "-Wextra",
        "-I", str(pf_path), str(pf_path / "pf_MonolithAssembler.cpp"),
        str(pf_path / "pf_ZimplStaging.cpp"), str(pf_path / "pf_support.cpp"),
        str(pf_path / "pf_test.cpp"), "-o", str(pf_path / "pf_test")], check=True)
    pf_result = subprocess.run([str(pf_path / "pf_test")], check=False)
    raise SystemExit(pf_result.returncode)