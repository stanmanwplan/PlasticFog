#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************

import importlib.util as pf_importlib
import json as pf_json
import pathlib as pf_pathlib
import sys as pf_sys
import tempfile as pf_tempfile

pf_root = (pf_pathlib.Path(pf_sys.argv[1]) if len(pf_sys.argv) > 1
           else pf_pathlib.Path(__file__).resolve().parents[2])
pf_spec = pf_importlib.spec_from_file_location(
    "pf_score", pf_root / "tests/tools/perf/m33/score33.py")
pf_score = pf_importlib.module_from_spec(pf_spec)
pf_spec.loader.exec_module(pf_score)
pf_failed = 0
with pf_tempfile.TemporaryDirectory(prefix="pf_contract_bound_") as pf_tmp:
    pf_dir = pf_pathlib.Path(pf_tmp)
    pf_score.M = str(pf_dir)
    (pf_dir / "runs.tsv").write_text(
        "instance\tfamily\tparams_hash\tcolumns\tpolicy\trate\tengine\tplacement\tlabel\texit\n")
    for pf_contract in ("app0.01", "shipped_models"):
        for pf_bound in (0, 30):
            pf_label = "pf_" + pf_contract + "_" + str(pf_bound)
            with (pf_dir / "runs.tsv").open("a") as pf_file:
                pf_file.write("wide\tf\th\t1\tp\t-\tcbc\tlocal\t" + pf_label + "\t0\n")
            pf_evidence = pf_dir / "evidence" / pf_label
            pf_evidence.mkdir(parents=True)
            (pf_evidence / "results.json").write_text(pf_json.dumps({
                "proofStatus": "proven_under_contract",
                "overall": {"status": "optimal", "contract": pf_contract,
                            "objectiveValue": 0, "bestBound": pf_bound}}))
            pf_actual, pf_detail = pf_score.outcome(
                pf_label, {"wide": {"opt": None, "inc": 100, "bnd": 0}})
            pf_expected = ("INVALID-BOUND (above its own incumbent)" if pf_bound == 30
                           else "CORRECT-APP (twin open)")
            print(pf_label, "expected=" + pf_expected, "actual=" + pf_actual, sep="\t")
            pf_failed += pf_actual != pf_expected
raise SystemExit(1 if pf_failed else 0)