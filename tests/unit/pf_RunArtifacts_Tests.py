#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_RunArtifacts_Tests.py -- a run's artifacts are its own: the conductor claims a fresh run directory exclusively (an exhausted or failed claim is
# refused by name, never reused), and a submitted file's name cannot overwrite the definition whose hash the run
# recorded. Through the conductor's own protocol, one mode per test.

import contextlib as pf_contextlib
import hashlib as pf_hashlib
import json as pf_json
import os as pf_os
from pathlib import Path as pf_Path
import socket as pf_socket
import subprocess as pf_subprocess
import sys as pf_sys
import tempfile as pf_tempfile
import time as pf_time


def pf_request(pf_socket_path, pf_verb, pf_args):
    with pf_socket.socket(pf_socket.AF_UNIX, pf_socket.SOCK_STREAM) as pf_connection:
        pf_connection.settimeout(12)
        pf_connection.connect(str(pf_socket_path))
        pf_connection.sendall((pf_json.dumps({
            "v": 1, "id": pf_verb, "verb": pf_verb, "args": pf_args
        }) + "\n").encode())
        with pf_connection.makefile("rb") as pf_input:
            for pf_line in pf_input:
                pf_reply = pf_json.loads(pf_line)
                if "ok" in pf_reply:
                    return pf_reply
    raise AssertionError("missing_terminal_reply")


def pf_wait_for_socket(pf_process, pf_socket_path):
    pf_deadline = pf_time.monotonic() + 8
    while pf_time.monotonic() < pf_deadline:
        assert pf_process.poll() is None, "conductor_exited_before_listen"
        if pf_socket_path.exists():
            try:
                if pf_request(pf_socket_path, "ping", {}).get("ok") is True:
                    return
            except OSError:
                pass
        pf_time.sleep(0.02)
    raise AssertionError("control_socket_not_created")


@pf_contextlib.contextmanager
def pf_evidence_directory():
    pf_path = pf_tempfile.mkdtemp(prefix="pfpaths-", dir="/tmp")
    try:
        yield pf_path
    finally:
        print("evidence=" + pf_path, file=pf_sys.stderr)


def pf_stop(pf_process, pf_socket_path):
    if pf_process.poll() is None:
        try:
            pf_request(pf_socket_path, "conductor.stop", {})
            pf_process.wait(timeout=8)
        except (OSError, AssertionError, pf_subprocess.TimeoutExpired):
            pf_process.terminate()
            try:
                pf_process.wait(timeout=8)
            except pf_subprocess.TimeoutExpired:
                pf_process.kill()
                pf_process.wait(timeout=8)


def pf_main():
    pf_binary = pf_Path(pf_sys.argv[1]).resolve()
    pf_mode = pf_sys.argv[2]
    assert pf_mode in ("claim", "input_names")
    with pf_evidence_directory() as pf_temporary:
        pf_root = pf_Path(pf_temporary)
        pf_app = pf_root / "app"
        pf_app.mkdir()
        pf_run_root = pf_root / "runs"
        pf_run_root.mkdir()
        pf_inputs = pf_root / "inputs"
        pf_inputs.mkdir()
        pf_marker = pf_root / "launches"
        pf_probe = pf_app / "pf_App"
        pf_probe.write_text(
            "#!" + pf_sys.executable + "\n"
            "import hashlib as pf_hashlib,json as pf_json,pathlib as pf_pathlib,sys as pf_sys\n"
            "pf_arguments=pf_sys.argv[1:]\n"
            "pf_document=pf_pathlib.Path(pf_arguments[pf_arguments.index('--problem')+1])\n"
            "pf_output=pf_pathlib.Path(pf_arguments[pf_arguments.index('--out')+1])\n"
            "print('pf_child_started',flush=True)\n"
            "with open(" + repr(str(pf_marker)) + ",'a') as pf_marker: pf_marker.write('1\\n')\n"
            "pf_body=pf_document.read_bytes()\n"
            "try: pf_parsed=pf_json.loads(pf_body)\n"
            "except Exception: pf_sys.exit(4)\n"
            "if pf_parsed.get('pf_probe')!='read_input': pf_sys.exit(0)\n"
            "pf_result={'correlationId':'current','overall':{'status':'optimal','objectiveValue':17},"
            "'pf_input_sha256':pf_hashlib.sha256(pf_body).hexdigest(),'pf_input_path':str(pf_document)}\n"
            "pf_output.write_text(pf_json.dumps(pf_result))\n"
        )
        pf_probe.chmod(0o700)
        (pf_app / "pf_Domain_Id.ini").write_text("9\n")
        pf_socket_path = pf_root / "control.sock"
        pf_environment = dict(pf_os.environ)
        pf_environment["PF_CONFIG"] = "pf.transport.discovery=rtps"
        with (pf_root / "conductor.log").open("wb") as pf_log:
            pf_process = pf_subprocess.Popen([
                str(pf_binary), "--foreground", "--socket", str(pf_socket_path),
                "--catalog-db", str(pf_root / "catalog.sqlite"),
                "--app-dir", str(pf_app), "--run-root", str(pf_run_root),
                "--domain", "9", "--wait", "1", "--child-grace", "1"
            ], stdout=pf_log, stderr=pf_log, env=pf_environment)
            try:
                pf_wait_for_socket(pf_process, pf_socket_path)
                if pf_mode == "claim":
                    pf_document = pf_inputs / "input.json"
                    pf_document.write_text(pf_json.dumps({"problem": {"id": "current"}}))
                    pf_base = "inline-r0-" + str(pf_process.pid) + ".1"
                    for pf_number in range(1, 1000):
                        pf_name = pf_base if pf_number == 1 else pf_base + "~" + str(pf_number)
                        (pf_run_root / pf_name).mkdir()
                    pf_last = pf_run_root / (pf_base + "~999")
                    pf_stale = pf_last / "results.json"
                    pf_stale.write_text(pf_json.dumps({
                        "correlationId": "earlier", "overall": {"status": "optimal", "objectiveValue": 731}
                    }))
                    pf_before = pf_stale.read_bytes()
                    pf_old_document = pf_last / "input.json"
                    pf_old_document.write_text("earlier_definition\n")
                    pf_reply = pf_request(pf_socket_path, "run.submit", {"file": str(pf_document)})
                    assert pf_reply.get("ok") is False, "unclaimed_run_accepted: " + pf_json.dumps(pf_reply)
                    assert pf_reply["error"]["code"] == "internal", pf_reply
                    assert "claim a fresh run directory" in pf_reply["error"]["message"], pf_reply
                    assert not pf_marker.exists(), "child_spawned_without_directory_claim"
                    assert pf_stale.read_bytes() == pf_before, "earlier_results_changed"
                    assert pf_old_document.read_text() == "earlier_definition\n", "earlier_definition_changed"
                    pf_neighbor = pf_request(pf_socket_path, "run.submit", {"file": str(pf_document)})
                    assert pf_neighbor.get("ok") is True, pf_neighbor
                    assert pf_neighbor["data"]["status"] == "no_envelope", pf_neighbor
                    assert "objective" not in pf_neighbor["data"], pf_neighbor
                    assert pf_neighbor["data"]["correlationId"] == "", pf_neighbor
                    assert pf_neighbor["data"]["runId"] == "inline-r0-" + str(pf_process.pid) + ".2", pf_neighbor
                    assert pf_marker.read_text().splitlines() == ["1"]
                    print("claim_refused=1 spawned_before_refusal=0 stale_changed=0 neighbor_started=1")
                else:
                    pf_body = pf_json.dumps({"problem": {"id": "current"}, "pf_probe": "read_input"}).encode()
                    pf_digest = pf_hashlib.sha256(pf_body).hexdigest()
                    for pf_name in ("pf_rtps.ini", "app.log", "results.json", "ordinary.problem.json") * 2:
                        pf_document = pf_inputs / pf_name
                        pf_document.write_bytes(pf_body)
                        pf_reply = pf_request(pf_socket_path, "run.submit", {"file": str(pf_document)})
                        assert pf_reply.get("ok") is True, pf_name + ": " + pf_json.dumps(pf_reply)
                        pf_data = pf_reply["data"]
                        pf_result_path = pf_Path(pf_data["resultsPath"])
                        pf_result = pf_json.loads(pf_result_path.read_text())
                        pf_run_document = pf_Path(pf_result["pf_input_path"])
                        assert pf_run_document != pf_result_path, "definition_is_results"
                        assert pf_run_document.read_bytes() == pf_body, pf_name + ": copied_definition_changed"
                        assert pf_document.read_bytes() == pf_body, pf_name + ": author_definition_changed"
                        assert pf_data["resolvedDocSha256"] == pf_digest, pf_data
                        assert pf_result["pf_input_sha256"] == pf_digest, pf_result
                        assert pf_result["overall"]["objectiveValue"] == 17, pf_result
                    print("basenames=4 runs=8 preserved_definitions=8 observed_hash_matches=8 objective=17")
            finally:
                pf_stop(pf_process, pf_socket_path)


if __name__ == "__main__":
    pf_main()
