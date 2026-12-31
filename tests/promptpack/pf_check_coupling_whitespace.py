#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_check_coupling_whitespace.py -- a coupling symbol that holds a blank -- a form feed, a vertical tab, a space, a tab, a carriage return or a
# line feed -- is refused by name (coupling.symbol_unserializable, exit 4) on either side of a declaration, and one
# that holds an underscore, a dollar or a hyphen is not; the flat Benders example, one byte at a time.
#   pf_check_coupling_whitespace.py <pf_App> <source root>   (run by run_conformance.sh)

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
pf_code = "coupling.symbol_unserializable"
pf_checks = 0

with pf_tempfile.TemporaryDirectory(prefix="pf_symbols_") as pf_directory:
    for pf_side in ("parentSymbol", "childSymbol"):
        for pf_character in ("\f", "\v", " ", "\t", "\r", "\n", "_", "$", "-"):
            pf_candidate = pf_copy.deepcopy(pf_base)
            pf_declaration = pf_candidate["topology"]["boundaries"]["lease_to_north"]["coupling"]["declarations"][0]
            pf_declaration[pf_side] = "north" + pf_character + "base"
            pf_path = pf_pathlib.Path(pf_directory) / (pf_side + "_" + str(ord(pf_character)) + ".json")
            pf_path.write_text(pf_json.dumps(pf_candidate), encoding="utf-8")
            pf_result = pf_subprocess.run(
                [pf_app, "--problem", str(pf_path), "--source-root", str(pf_source.parent), "--dry-run"],
                text=True, capture_output=True, timeout=60)
            pf_output = pf_result.stdout + pf_result.stderr
            pf_pointer = "/topology/boundaries/lease_to_north/coupling/declarations/0/" + pf_side
            pf_found = "error [" + pf_code + "] " + pf_pointer + ":" in pf_output
            pf_expected = pf_character in "\f\v \t\r\n"
            if pf_found != pf_expected or (pf_expected and pf_result.returncode != 4):
                print("FAIL coupling_whitespace", pf_side, "byte=" + str(ord(pf_character)),
                      "exit=" + str(pf_result.returncode), "diagnostic=" + str(int(pf_found)))
                print(pf_output)
                raise SystemExit(1)
            pf_checks += 1
print("PASS coupling_whitespace: checks=" + str(pf_checks))
