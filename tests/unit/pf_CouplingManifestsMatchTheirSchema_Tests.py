#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_CouplingManifestsMatchTheirSchema_Tests.py -- every coupling manifest pf_App stages validates against the shipped
# closed schema, couplingKeys included: the flat_benders example stages 3 manifests whose 9 coupling symbols carry
# couplingKeys, with 0 schema errors; an unrecognized symbol property is still one error (the schema stays closed); the
# flat_dw example, which declares no coupling, stages 3 manifests with 0 errors. pf_App --dry-run --deep --dump-staging.
#   pf_CouplingManifestsMatchTheirSchema_Tests.py <pf_App> <source root>
import copy
import json
import subprocess
import sys
import tempfile
from pathlib import Path

import jsonschema

APP, ROOT = Path(sys.argv[1]), Path(sys.argv[2])
VALIDATOR = jsonschema.Draft202012Validator(json.loads((ROOT / "pf_coupling_manifest.schema.json").read_text()))
FAILURES = 0


def check(condition, what):
    global FAILURES
    print(("ok    " if condition else "FAIL  ") + what)
    if not condition:
        FAILURES += 1


def staged_manifests(document):
    with tempfile.TemporaryDirectory(prefix="pf_manifests_") as directory:
        dump = Path(directory) / "dump"
        run = subprocess.run([str(APP), "--problem", str(document), "--dry-run", "--deep", "--no-advisories",
                              "--dump-staging", str(dump)], cwd=document.parent, capture_output=True, text=True,
                             timeout=300)
        if run.returncode != 0:
            sys.exit("%s: pf_App exit %d\n%s\n%s" % (document, run.returncode, run.stdout[-2000:], run.stderr[-2000:]))
        return {path.parent.name: json.loads(path.read_text()) for path in sorted(dump.glob("*/manifest.json"))}


def errors_of(manifests):
    return [error for manifest in manifests.values() for error in VALIDATOR.iter_errors(manifest)]


examples = ROOT / "promptpack" / "examples" / "natural_language"
benders = staged_manifests(examples / "flat_benders" / "document.json")
keyed = sum(1 for manifest in benders.values() for symbol in manifest.get("symbols", []) if "couplingKeys" in symbol)
print("flat_benders manifests=%d coupling_keyed_symbols=%d schema_errors=%d" % (len(benders), keyed, len(errors_of(benders))))
check(len(benders) == 3, "flat_benders stages 3 manifests")
check(keyed == 9, "9 of its symbols carry couplingKeys")
check(not errors_of(benders), "every manifest validates against the schema")
probe = copy.deepcopy(next(iter(benders.values())))
probe["symbols"][0]["pf_unrecognized"] = 1
check(len(list(VALIDATOR.iter_errors(probe))) == 1, "an unrecognized symbol property is still one error")
dw = staged_manifests(examples / "flat_dw" / "document.json")
print("flat_dw manifests=%d schema_errors=%d" % (len(dw), len(errors_of(dw))))
check(len(dw) == 3 and not errors_of(dw), "flat_dw, with no coupling declared, stages 3 manifests and 0 errors")
sys.exit(1 if FAILURES else 0)
