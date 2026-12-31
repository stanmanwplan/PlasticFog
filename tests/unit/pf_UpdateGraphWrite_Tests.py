#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_UpdateGraphWrite_Tests.py -- an update's restamped graph is written whole or not at all: a failed write of it ends the update with its exit
# code, never with a partial graph read back as written; the write fault comes from a preloaded probe library.
#   pf_UpdateGraphWrite_Tests.py <pf_App> <the probe library>

import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile


def pf_Run(pf_App, pf_Probe, pf_Fail):
    with tempfile.TemporaryDirectory(prefix="pf_update_graph_") as pf_Tmp:
        pf_Root = Path(pf_Tmp)
        pf_Model = "var x >= 0;\nminimize cost: x;\nsubto rmp_limit: x >= 1;\n"
        pf_Problem = {
            "schemaVersion": "pf.problem_definition.v1",
            "problem": {"id": "pf_graph_update_probe", "revision": 1},
            "resources": {"models": {
                "root_model": {"source": {"inline": pf_Model}},
                "leaf_model": {"source": {"inline": "subto child_201: x <= 2;\n"}}
            }},
            "topology": {
                "rootNodeId": "root",
                "nodes": {
                    "root": {"role": "master", "level": 0, "services": {
                        "priceMaster": {"modelRef": "root_model",
                                        "placement": {"explicit": {"serviceIds": [101]}}}
                    }},
                    "leaf": {"role": "subproblem", "level": 1, "services": {
                        "priceSubproblem": {"modelRef": "leaf_model",
                                            "placement": {"explicit": {"serviceIds": [201]}},
                                            "solver": {"kind": "cpu", "engine": "clp"}}
                    }}
                },
                "boundaries": {"root_leaf": {
                    "parentNodeId": "root", "childNodeId": "leaf",
                    "paradigm": "price_directed", "binding": "dantzig_wolfe",
                    "coupling": {"mode": "authoring_convention"}
                }}
            }
        }
        pf_Snapshot = {
            "schemaVersion": "pf.runtime_topology.v1",
            "problemId": "pf_graph_update_probe", "revision": 1,
            "overallProblemServiceId": 30,
            "nodes": {
                "root": {"role": "master", "placementServiceIds": [101], "runState": "idle"},
                "leaf": {"role": "subproblem", "placementServiceIds": [201], "runState": "idle"}
            },
            "problem": pf_Problem
        }
        pf_Update = {
            "schemaVersion": "pf.problem_update.v1",
            "update": {"id": "change_root", "problemId": "pf_graph_update_probe",
                       "baseRevision": 1, "mode": "json_patch"},
            "payload": [{"op": "replace", "path": "/resources/models/root_model/source/inline",
                         "value": pf_Model.replace("minimize cost: x;", "minimize cost: 2*x;")}]
        }
        for pf_Name, pf_Value in (("snapshot.json", pf_Snapshot), ("update.json", pf_Update)):
            (pf_Root / pf_Name).write_text(json.dumps(pf_Value), encoding="utf-8")
        (pf_Root / "pf_App_Service_Id.ini").write_text("99\n", encoding="ascii")
        pf_Environment = os.environ.copy()
        pf_Environment["LD_PRELOAD"] = str(pf_Probe)
        pf_Environment["PF_GRAPH_IO_PROBE_FAIL"] = "1" if pf_Fail else "0"
        pf_Process = subprocess.run(
            [str(pf_App), "--update", "update.json", "--against", "snapshot.json", "--dry-run"],
            cwd=pf_Root, env=pf_Environment, capture_output=True, text=True, timeout=30)
        pf_Trace = pf_Process.stdout + pf_Process.stderr
        pf_Paths = re.findall(r"PF_GRAPH_IO_PROBE map=[12] path=(\S+)", pf_Trace)
        if len(pf_Paths) != 2:
            raise AssertionError("map_writes=" + str(len(pf_Paths)) + " expected=2\n" + pf_Trace)
        pf_Wanted = 4 if pf_Fail else 0
        print("mode=" + ("failed_write" if pf_Fail else "clean")
              + " exit=" + str(pf_Process.returncode) + " expected=" + str(pf_Wanted))
        if pf_Process.returncode != pf_Wanted:
            raise AssertionError(pf_Trace)
        if pf_Fail:
            if "PF_GRAPH_IO_PROBE armed=1" not in pf_Trace:
                raise AssertionError("armed=0 expected=1\n" + pf_Trace)
            if "graph.serialization_failed" not in pf_Trace or "PF_REPUBLISH_DRY" in pf_Trace:
                raise AssertionError("serialization_refusal=0 expected=1\n" + pf_Trace)
        else:
            if "PF_REPUBLISH_DRY" not in pf_Trace:
                raise AssertionError("republish_plan=0 expected=1\n" + pf_Trace)
            pf_Private = r"pf_graph_update_probe_graph\.[0-9]+\.[0-9]+\.gmap"
            if not all(re.fullmatch(pf_Private, Path(pf_Path).name) for pf_Path in pf_Paths):
                raise AssertionError("private_paths=0 expected=1\n" + pf_Trace)
            if len(set(pf_Paths)) != 2:
                raise AssertionError("distinct_paths=1 expected=2\n" + pf_Trace)
            pf_Graph = (pf_Root / "pf_graph_update_probe_graph.gmap").read_text(encoding="utf-8")
            if "minimize cost: 2*x;" not in pf_Graph or ",a pf.update.children,2 201" not in pf_Graph:
                raise AssertionError("updated_source_and_children=0 expected=1\n" + pf_Graph)


if __name__ == "__main__":
    pf_App = Path(sys.argv[1]).resolve()
    pf_Probe = Path(sys.argv[2]).resolve()
    pf_Run(pf_App, pf_Probe, True)
    pf_Run(pf_App, pf_Probe, False)
