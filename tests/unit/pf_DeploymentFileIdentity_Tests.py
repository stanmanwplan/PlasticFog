#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_DeploymentFileIdentity_Tests.py -- a file submission inherits a deployment's placements only when its definition is the deployment's own: a different
# definition with the same problem id is compared by content hash and revision and keeps its own placements. Through the
# conductor's public protocol on the wb001 fixture.

"""Exercise file-submission identity through the conductor's public protocol."""
import copy as pf_copy
import json as pf_json
import os as pf_os
from pathlib import Path as pf_Path
import shutil as pf_shutil
import socket as pf_socket
import subprocess as pf_subprocess
import sys as pf_sys
import tempfile as pf_tempfile
import time as pf_time


def pf_require(pf_condition, pf_message):
    if not pf_condition:
        raise AssertionError(pf_message)


def pf_request(pf_socket_path, pf_verb, pf_args):
    with pf_socket.socket(pf_socket.AF_UNIX, pf_socket.SOCK_STREAM) as pf_connection:
        pf_connection.settimeout(20)
        pf_connection.connect(str(pf_socket_path))
        pf_request_value = {"v": 1, "id": pf_verb, "verb": pf_verb, "args": pf_args}
        pf_connection.sendall((pf_json.dumps(pf_request_value) + "\n").encode())
        pf_events = []
        with pf_connection.makefile("rb") as pf_stream:
            for pf_line in pf_stream:
                pf_value = pf_json.loads(pf_line)
                if "event" in pf_value:
                    pf_events.append(pf_value["event"])
                    continue
                return pf_value, pf_events
    raise AssertionError("protocol_terminal=0 expected=1")


def pf_main():
    pf_require(len(pf_sys.argv) == 3, "arguments: conductor fixture_directory")
    pf_binary = pf_Path(pf_sys.argv[1]).resolve()
    pf_fixture = pf_Path(pf_sys.argv[2]).resolve()
    pf_root = pf_Path(pf_tempfile.mkdtemp(prefix="pf_identity_", dir="/tmp"))
    pf_process = None
    pf_completed = False
    try:
        pf_shutil.copytree(pf_fixture, pf_root / "fixture")
        pf_documents = []
        for pf_file in sorted((pf_root / "fixture").rglob("*.json")):
            try:
                pf_document = pf_json.loads(pf_file.read_text())
            except (ValueError, OSError):
                continue
            if isinstance(pf_document, dict) and pf_document.get("schemaVersion") == "pf.problem_definition.v1":
                pf_documents.append((pf_file, pf_document))
        pf_require(len(pf_documents) == 1,
                   "fixture_problem_count=" + str(len(pf_documents)) + " expected=1")
        pf_input, pf_definition = pf_documents[0]
        pf_definition.setdefault("catalog", {})["applicationId"] = "pf.deployment.identity"
        pf_targets = []
        for pf_node_id, pf_node in pf_definition["topology"]["nodes"].items():
            for pf_role, pf_binding in pf_node.get("services", {}).items():
                pf_placement = pf_binding.get("placement", {})
                pf_require("explicit" in pf_placement or "local" in pf_placement,
                           "fixture_placement=explicit_or_local expected=1")
                if ("explicit" in pf_placement
                        and pf_role in ("priceSubproblem", "resourceSubproblem")
                        and len(pf_node.get("services", {})) == 1
                        and len(pf_placement["explicit"]["serviceIds"]) == 1):
                    pf_targets.append((pf_node_id, pf_role))
        pf_require(bool(pf_targets), "single_explicit_leaf=0 expected=1")
        pf_node_id, pf_role = pf_targets[-1]
        pf_definition["topology"]["nodes"][pf_node_id]["services"][pf_role]["placement"] = {
            "explicit": {"serviceIds": [870001]}}
        pf_input.write_text(pf_json.dumps(pf_definition))
        pf_app = pf_root / "app"
        pf_app.mkdir()
        (pf_app / "pf_Domain_Id.ini").write_text("45\n")
        pf_captured = pf_root / "captured.json"
        pf_fake = pf_app / "pf_App"
        pf_fake.write_text(
            "#!" + pf_sys.executable + "\n"
            "import pathlib as pf_pathlib, sys as pf_sys\n"
            "pf_source = pf_pathlib.Path(pf_sys.argv[pf_sys.argv.index('--problem') + 1])\n"
            + "pf_pathlib.Path(" + repr(str(pf_captured)) + ").write_bytes(pf_source.read_bytes())\n"
        )
        pf_fake.chmod(0o700)
        pf_control = pf_root / "control"
        pf_control.mkdir(mode=0o700)
        pf_socket_path = pf_control / "c.sock"
        pf_environment = dict(pf_os.environ)
        pf_environment["PF_CONFIG"] = "pf.transport.discovery=rtps"
        pf_environment.pop("PF_CHAOS", None)
        with (pf_root / "conductor.log").open("wb") as pf_log:
            pf_process = pf_subprocess.Popen(
                [str(pf_binary), "--foreground", "--socket", str(pf_socket_path),
                 "--catalog-db", str(pf_root / "catalog.db"), "--run-root", str(pf_root / "runs"),
                 "--app-dir", str(pf_app), "--pf-app", str(pf_fake), "--domain", "45"],
                stdout=pf_log, stderr=pf_subprocess.STDOUT, env=pf_environment)
        pf_until = pf_time.monotonic() + 10
        while pf_time.monotonic() < pf_until:
            pf_require(pf_process.poll() is None, "conductor_live=0 expected=1")
            try:
                pf_ping, _ = pf_request(pf_socket_path, "ping", {})
                if pf_ping.get("ok"):
                    break
            except OSError:
                pf_time.sleep(0.02)
        else:
            raise AssertionError("conductor_ready=0 expected=1")
        pf_import, _ = pf_request(pf_socket_path, "spec.import", {"file": str(pf_input)})
        pf_require(pf_import.get("ok"), "import_ok=0 expected=1 " + repr(pf_import))
        pf_reference = pf_import["data"]["app"] + "@" + str(pf_import["data"]["rev"])
        for pf_provider in ("launch", "ssh"):
            pf_profile = {
                "schemaVersion": "pf.deploy_profile.v1", "name": "pf-" + pf_provider,
                "conductorHost": "here", "defaultHost": "here",
                "hosts": {"here": {"address": "127.0.0.1", "provider": "local"}},
                "placements": {pf_node_id + "/" + pf_role: {"host": "here", "spawn": True}}}
            if pf_provider == "launch":
                pf_profile["hosts"]["here"]["provider"] = "launch"
            else:
                pf_profile["hosts"]["remote"] = {
                    "address": "127.0.0.2", "provider": "ssh", "ssh": "pf-uncontacted-host",
                    "layoutRoot": "/pf/layout", "runRoot": "/pf/runs", "envScript": "/pf/env.sh"}
                pf_profile["placements"][pf_node_id + "/" + pf_role]["host"] = "remote"
            pf_profile_file = pf_root / (pf_provider + ".json")
            pf_profile_file.write_text(pf_json.dumps(pf_profile))
            pf_refused, _ = pf_request(pf_socket_path, "deploy.plan", {
                "ref": pf_reference, "profile": str(pf_profile_file)})
            pf_require(pf_refused.get("ok") is False, "unsupported_plan_accepted=1 expected=0")
            pf_reason = pf_refused.get("error", {}).get("message", "")
            pf_require("pf.transport.discovery=rtps" in pf_reason and pf_provider in pf_reason,
                       "host_backend_named=0 expected=1 " + pf_reason)
        pf_require(not list((pf_root / "runs").glob("deploy-*")), "plan_created_deployment=1 expected=0")
        print("unsupported_host_backends=2 named_refusals=2 spawned=0", flush=True)
        pf_show, _ = pf_request(pf_socket_path, "spec.show", {"ref": pf_reference})
        pf_require(pf_show.get("ok"), "show_ok=0 expected=1")
        pf_canonical = pf_json.loads(pf_show["data"]["canonicalDocument"])
        pf_deploy, _ = pf_request(pf_socket_path, "deploy.start", {"ref": pf_reference})
        pf_require(pf_deploy.get("ok"), "deploy_ok=0 expected=1 " + repr(pf_deploy))
        pf_require(pf_deploy["data"]["ownedCount"] == 0, "owned_count!=0")
        pf_changed = pf_copy.deepcopy(pf_canonical)
        pf_changed["topology"]["nodes"][pf_node_id]["services"][pf_role]["placement"] = {
            "explicit": {"serviceIds": [880001]}}
        pf_other = pf_copy.deepcopy(pf_changed)
        pf_other["problem"]["id"] += "_other"
        pf_cases = [("same_problem_new_placement", pf_changed, 0),
                    ("other_problem", pf_other, 0),
                    ("same_definition", pf_canonical, 1)]
        for pf_name, pf_document, pf_expected_rewrite in pf_cases:
            pf_file = pf_root / (pf_name + ".json")
            pf_file.write_text(pf_json.dumps(pf_document, indent=3))
            pf_reply, pf_events = pf_request(
                pf_socket_path, "run.submit",
                {"file": str(pf_file), "sourceRoot": str(pf_input.parent), "wait": 1})
            pf_require(pf_reply.get("ok"), "run_ok=0 expected=1 " + repr(pf_reply))
            pf_received = pf_json.loads(pf_captured.read_text())
            pf_expected = pf_document["topology"]["nodes"][pf_node_id]["services"][pf_role]["placement"]
            pf_actual = pf_received["topology"]["nodes"][pf_node_id]["services"][pf_role]["placement"]
            pf_actual_ids = pf_actual.get("explicit", {}).get("serviceIds", [])
            pf_expected_ids = pf_expected.get("explicit", {}).get("serviceIds", [])
            pf_rewritten = int(any(pf_event.get("phase") == "placements_resolved" for pf_event in pf_events))
            print("case=" + pf_name + " submitted_ids=" + str(pf_actual_ids)
                  + " expected_ids=" + str(pf_expected_ids)
                  + " rewritten=" + str(pf_rewritten)
                  + " expected_rewritten=" + str(pf_expected_rewrite), flush=True)
            pf_require(pf_actual_ids == pf_expected_ids, "submitted_service_ids_changed=1 expected=0")
            pf_require(pf_rewritten == pf_expected_rewrite, "rewrite_identity_mismatch=1 expected=0")
            pf_require(pf_json.loads(pf_file.read_text()) == pf_document, "author_file_changed=1 expected=0")
        for pf_index in range(2):
            pf_stop, _ = pf_request(pf_socket_path, "deploy.stop", {})
            pf_require(pf_stop.get("ok"), "deploy_stop_ok=0 expected=1")
            pf_require(len(pf_stop["data"]["drained"]) == 0, "drained_count!=0")
        pf_request(pf_socket_path, "conductor.stop", {})
        pf_require(pf_process.wait(timeout=10) == 0, "conductor_exit!=0")
        pf_completed = True
    finally:
        if pf_process is not None and pf_process.poll() is None:
            pf_process.terminate()
            try:
                pf_process.wait(timeout=10)
            except pf_subprocess.TimeoutExpired:
                pf_process.kill()
                pf_process.wait(timeout=5)
        print("evidence=" + str(pf_root), file=pf_sys.stderr)


if __name__ == "__main__":
    pf_main()
