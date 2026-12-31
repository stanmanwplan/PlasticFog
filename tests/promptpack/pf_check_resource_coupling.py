#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_check_resource_coupling.py -- a resource boundary's coupling is met only by a variable: a declaration that names a constraint or a resource
# instead is refused by name (coupling.epigraph_only_boundary, exit 4) by the dry run and by the deep check, and the
# flat Benders example as written is accepted.
#   pf_check_resource_coupling.py <pf_App> <source root>   (run by run_conformance.sh)

import copy as pf_copy
import json as pf_json
import pathlib as pf_pathlib
import subprocess as pf_subprocess
import sys as pf_sys
import tempfile as pf_tempfile

pf_app = str(pf_pathlib.Path(pf_sys.argv[1]).resolve())
pf_root = pf_pathlib.Path(pf_sys.argv[2]).resolve()
pf_source = pf_root / "promptpack/examples/natural_language/flat_benders/document.json"
pf_base = pf_json.loads(pf_source.read_text(encoding="utf-8"))
pf_pointer = "/topology/boundaries/lease_to_north/coupling/declarations"
pf_code = "coupling.epigraph_only_boundary"

with pf_tempfile.TemporaryDirectory(prefix="pf_coupling_") as pf_directory:
    def pf_check(pf_document, pf_label, pf_expected):
        pf_path = pf_pathlib.Path(pf_directory) / (pf_label + ".json")
        pf_path.write_text(pf_json.dumps(pf_document), encoding="utf-8")
        for pf_deep in (False, True) if pf_expected else (False,):
            pf_command = [pf_app, "--problem", str(pf_path), "--source-root",
                          str(pf_source.parent), "--dry-run"]
            if pf_deep:
                pf_command.append("--deep")
            pf_result = pf_subprocess.run(pf_command, text=True, capture_output=True, timeout=60)
            pf_output = pf_result.stdout + pf_result.stderr
            pf_found = "error [" + pf_code + "] " + pf_pointer + ":" in pf_output
            pf_expected_exit = 4 if pf_expected else 0
            if pf_result.returncode != pf_expected_exit or pf_found != pf_expected:
                print("FAIL resource_coupling", pf_label, "deep=" + str(pf_deep),
                      "exit=" + str(pf_result.returncode), "diagnostic=" + str(int(pf_found)))
                print(pf_output)
                raise SystemExit(1)

    pf_check(pf_base, "variable_neighbor", False)
    for pf_kind in ("constraint", "resource"):
        pf_candidate = pf_copy.deepcopy(pf_base)
        pf_declarations = pf_candidate["topology"]["boundaries"]["lease_to_north"]["coupling"]["declarations"]
        for pf_declaration in pf_declarations:
            if pf_declaration["couplingKey"] != "epigraph":
                pf_declaration["kind"] = pf_kind
        pf_check(pf_candidate, pf_kind + "_only", True)
    pf_candidate = pf_copy.deepcopy(pf_base)
    pf_coupling = pf_candidate["topology"]["boundaries"]["lease_to_north"]["coupling"]
    pf_coupling["declarations"] = [pf_entry for pf_entry in pf_coupling["declarations"]
                                   if pf_entry["couplingKey"] == "epigraph"]
    pf_check(pf_candidate, "epigraph_only", True)
print("PASS resource_coupling: valid=1 refused=3")
