#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_StagingRefusesAnAliasedTemplate_Tests.py -- a master whose compile unit includes a child-template file name that
# stands for different bytes in two children is refused at graph build with zimpl.staging_name_conflict (exit 4);
# identical bytes are accepted; private same-named resource children the master does not include stay accepted.
# pf_App --dry-run on documents written here.
#   pf_StagingRefusesAnAliasedTemplate_Tests.py --app <pf_App>
import argparse
import json
import pathlib
import subprocess
import tempfile


def pf_write(pf_path, pf_text):
    pf_path.parent.mkdir(parents=True, exist_ok=True)
    pf_path.write_text(pf_text, encoding="utf-8")


def pf_problem(pf_directory, pf_second_floor, pf_swapped, pf_shift):
    pf_master = (
        '# parent\n'
        'set subprob_ids := { read "subprobs.data" as "<1n>" };\n'
        'var x[subprob_ids] >= 0 <= 10;\n'
        f'minimize total_cost: (sum <s> in subprob_ids: x[s]) + {pf_shift};\n'
        'include "Shared.zpl";\n'
    )
    pf_template = 'subto sub_capacity: forall <s> in subprob_ids do x[s] >= %d;\n'
    pf_write(pf_directory / "Pf.zpl", pf_master)
    pf_write(pf_directory / "a/Shared.zpl", pf_template % 1)
    pf_write(pf_directory / "b/Shared.zpl", pf_template % pf_second_floor)
    pf_write(pf_directory / "subprobs.data", "101\n102\n")
    pf_write(pf_directory / "Original.zpl", (
        '# independently authored original\n'
        'var x101 >= 0 <= 10;\n'
        'var x102 >= 0 <= 10;\n'
        f'minimize original_cost: x101 + x102 + {pf_shift};\n'
        'subto original_A: x101 >= 1;\n'
        f'subto original_B: x102 >= {pf_second_floor};\n'
    ))
    pf_document = {
        "schemaVersion": "pf.problem_definition.v1",
        "problem": {"id": "p02_template_alias", "version": "1"},
        "resources": {
            "models": {
                "parent": {"source": {"file": "Pf.zpl"}},
                "model_a": {"source": {"file": "a/Shared.zpl"}},
                "model_b": {"source": {"file": "b/Shared.zpl"}},
            },
            "data": {"ids": {"source": {"file": "subprobs.data"},
                               "distribution": "per_service_id"}},
        },
        "topology": {
            "rootNodeId": "root",
            "nodes": {"root": {"role": "master", "level": 0, "services": {
                "priceMaster": {"modelRef": "parent", "placement": {
                    "explicit": {"serviceIds": [100]}}}}}},
            "boundaries": {},
        },
    }
    for pf_slot, (pf_model, pf_service) in enumerate((("model_a", 101), ("model_b", 102))):
        pf_name = ("beta", "alpha")[pf_slot] if pf_swapped else ("alpha", "beta")[pf_slot]
        pf_document["topology"]["nodes"][pf_name] = {
            "role": "subproblem", "level": 1, "services": {
                "priceSubproblem": {"modelRef": pf_model, "dataRefs": ["ids"],
                                    "placement": {"explicit": {"serviceIds": [pf_service]}}}}}
        pf_document["topology"]["boundaries"]["to_" + pf_name] = {
            "parentNodeId": "root", "childNodeId": pf_name,
            "paradigm": "price_directed", "binding": "dantzig_wolfe",
            "coupling": {"mode": "authoring_convention"}}
    pf_write(pf_directory / "problem.json", json.dumps(pf_document, indent=2))
    return pf_document


def pf_resource_neighbor(pf_directory):
    pf_document = pf_problem(pf_directory, 2, False, 0)
    pf_write(pf_directory / "Pf.zpl", (
        '# resource parent\n'
        'var y >= 0 <= 1;\nvar theta_a >= 0;\nvar theta_b >= 0;\n'
        'minimize total_cost: y + theta_a + theta_b;\n'
        'subto rmp_nonnegative: y >= 0;\n'
    ))
    for pf_label, pf_floor in (("a", 1), ("b", 2)):
        pf_write(pf_directory / pf_label / "Shared.zpl", (
            '# separate recourse\nvar y >= 0 <= 1;\nvar q >= 0;\n'
            'minimize recourse_cost: q;\n'
            f'subto recourse_demand: q + y >= {pf_floor};\n'
        ))
    pf_document["resources"].pop("data")
    pf_root = pf_document["topology"]["nodes"]["root"]["services"]
    pf_binding = pf_root.pop("priceMaster")
    pf_binding["solver"] = {"engine": "clp"}
    pf_root["resourceMaster"] = pf_binding
    for pf_name, pf_suffix in (("alpha", "a"), ("beta", "b")):
        pf_services = pf_document["topology"]["nodes"][pf_name]["services"]
        pf_binding = pf_services.pop("priceSubproblem")
        pf_binding.pop("dataRefs")
        pf_binding["solver"] = {"engine": "clp"}
        pf_services["resourceSubproblem"] = pf_binding
        pf_boundary = pf_document["topology"]["boundaries"]["to_" + pf_name]
        pf_boundary["paradigm"] = "resource_directed"
        pf_boundary["binding"] = "benders"
        pf_boundary["coupling"] = {"mode": "side_declaration", "declarations": [
            {"couplingKey": "allocation", "kind": "variable", "parentSymbol": "y", "childSymbol": "y"},
            {"couplingKey": "epigraph", "kind": "variable", "parentSymbol": "theta_" + pf_suffix,
             "childSymbol": "theta_" + pf_suffix},
        ]}
    pf_write(pf_directory / "problem.json", json.dumps(pf_document, indent=2))
    return pf_document


def pf_run(pf_app, pf_directory, pf_expected, pf_code):
    pf_result = subprocess.run(
        [str(pf_app), "--problem", str(pf_directory / "problem.json"),
         "--source-root", str(pf_directory), "--dry-run"],
        cwd=pf_directory, text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=60)
    pf_text = pf_result.stdout + pf_result.stderr
    if pf_result.returncode != pf_expected or (pf_code and pf_code not in pf_text):
        raise RuntimeError(
            f"{pf_directory.name}: expected exit={pf_expected} code={pf_code or 'none'}, "
            f"actual exit={pf_result.returncode}\n{pf_text}")
    if not pf_code and "zimpl.staging_name_conflict" in pf_text:
        raise RuntimeError(f"{pf_directory.name}: valid neighbor refused\n{pf_text}")


def pf_main():
    pf_parser = argparse.ArgumentParser()
    pf_parser.add_argument("--app", required=True, type=pathlib.Path)
    pf_args = pf_parser.parse_args()
    pf_app = pf_args.app.resolve(strict=True)
    with tempfile.TemporaryDirectory(prefix="pf_p02_template_") as pf_scratch:
        pf_root = pathlib.Path(pf_scratch)
        for pf_swapped in (False, True):
            for pf_shift in (0, 7):
                pf_directory = pf_root / f"conflict_{int(pf_swapped)}_{pf_shift}"
                pf_problem(pf_directory, 2, pf_swapped, pf_shift)
                pf_run(pf_app, pf_directory, 4, "zimpl.staging_name_conflict")
                pf_neighbor = pf_root / f"identical_{int(pf_swapped)}_{pf_shift}"
                pf_problem(pf_neighbor, 1, pf_swapped, pf_shift)
                pf_run(pf_app, pf_neighbor, 0, "")
        pf_separate = pf_root / "separate_resource_models"
        pf_resource_neighbor(pf_separate)
        pf_run(pf_app, pf_separate, 0, "")
    print("PASS template_alias refusals=4 identical_neighbors=4 separate_resource_neighbor=1")


if __name__ == "__main__":
    pf_main()
