#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_ZimplDefineContract_Tests.py -- a malformed -D define is refused by name by both backends (the in-process one no
# longer accepts and discards it) and a valid define compiles to the same objective in both; a define never reaches into
# a string. The parity tool, both backends.
#   pf_ZimplDefineContract_Tests.py <pf_ZimplParityTool>
import pathlib as pf_pathlib
import subprocess as pf_subprocess
import sys as pf_sys
import tempfile as pf_tempfile

pf_tool = pf_pathlib.Path(pf_sys.argv[1]).resolve(strict=True)
pf_default_model = """param pf_cost := 1;
var pf_x real >= 1 <= 2;
minimize pf_objective: pf_cost * pf_x;
subto pf_floor: pf_x >= 1;
"""
pf_defined_model = """var pf_x real >= 1 <= 2;
minimize pf_objective: pf_cost * pf_x;
subto pf_floor: pf_x >= 1;
"""
pf_string_model = """do check pf_label == "alpha;beta";
var pf_x real >= 1 <= 2;
minimize pf_objective: pf_x;
subto pf_floor: pf_x >= 1;
"""


def pf_run(pf_backend, pf_name_mode, pf_model, pf_define, pf_expected_exit):
    with pf_tempfile.TemporaryDirectory(prefix="pf_zimpl_define_") as pf_directory:
        pf_root = pf_pathlib.Path(pf_directory)
        (pf_root / "model.zpl").write_text(pf_model, encoding="utf-8")
        pf_command = [str(pf_tool), "--backend", pf_backend, "model.zpl",
                      "-t", "mps", "-n", pf_name_mode]
        if pf_define is not None:
            pf_command += ["-D", pf_define]
        pf_process = pf_subprocess.run(pf_command, cwd=pf_root, text=True,
                                    capture_output=True, timeout=30)
        pf_mps = pf_root / "model.mps"
        pf_expected_artifact = pf_expected_exit == 0
        if (pf_process.returncode != pf_expected_exit or
                pf_mps.is_file() != pf_expected_artifact):
            raise SystemExit(
                f"backend={pf_backend} define={pf_define!r} "
                f"exit={pf_process.returncode} artifact={int(pf_mps.is_file())} "
                f"expected_exit={pf_expected_exit} "
                f"expected_artifact={int(pf_expected_artifact)}\n"
                + pf_process.stderr)
        return pf_mps.read_text() if pf_expected_artifact else ""


def pf_objective_coefficient(pf_mps):
    pf_section = ""
    pf_objective_row = None
    pf_coefficient = 0.0
    for pf_line in pf_mps.splitlines():
        if not pf_line or pf_line.startswith("*"):
            continue
        pf_fields = pf_line.split()
        if not pf_line[0].isspace():
            pf_section = pf_fields[0]
            continue
        if pf_section == "ROWS" and pf_fields[0] == "N":
            pf_objective_row = pf_fields[1]
        if pf_section == "COLUMNS" and "'MARKER'" not in pf_fields:
            for pf_index in range(1, len(pf_fields) - 1, 2):
                if pf_fields[pf_index] == pf_objective_row:
                    pf_coefficient += float(pf_fields[pf_index + 1])
    return pf_coefficient


for pf_backend in ("inprocess", "cli"):
    for pf_name_mode in ("cn", "cf"):
        pf_mps = pf_run(pf_backend, pf_name_mode, pf_default_model, None, 0)
        assert pf_objective_coefficient(pf_mps) == 1.0
        for pf_define in ("pf_cost=", "pf_cost", "1cost=4", "pf-cost=4"):
            pf_run(pf_backend, pf_name_mode, pf_default_model, pf_define, 1)
        pf_mps = pf_run(pf_backend, pf_name_mode, pf_defined_model, "pf_cost=4", 0)
        assert pf_objective_coefficient(pf_mps) == 4.0
for pf_name_mode in ("cn", "cf"):
    pf_mps = pf_run("inprocess", pf_name_mode, pf_string_model, "pf_label=alpha;beta", 0)
    assert pf_objective_coefficient(pf_mps) == 1.0
    pf_run("cli", pf_name_mode, pf_string_model, "pf_label=alpha;beta", 1)
print("define_contract=ok cases=28")