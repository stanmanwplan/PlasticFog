#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_TransportRefusal_Tests.py -- the conductor refuses to launch on a transport it could not prepare: a refused RTPS generation or an unwritten
# transport file ends the submission or the command before anything is spawned; a valid one launches.
#   pf_TransportRefusal_Tests.py <pf_Conductor> <invalid_ports | command_write | valid>

import json as pf_json
import os as pf_os
import pathlib as pf_pathlib
import socket as pf_socket
import subprocess as pf_subprocess
import sys as pf_sys
import tempfile as pf_tempfile
import time as pf_time


def pf_call(pf_path, pf_verb, pf_args):
    with pf_socket.socket(pf_socket.AF_UNIX, pf_socket.SOCK_STREAM) as pf_client:
        pf_client.settimeout(10)
        pf_client.connect(str(pf_path))
        pf_request = {"v": 1, "id": 1, "verb": pf_verb, "args": pf_args}
        pf_client.sendall((pf_json.dumps(pf_request) + "\n").encode())
        with pf_client.makefile("r") as pf_lines:
            for pf_line in pf_lines:
                pf_reply = pf_json.loads(pf_line)
                if "ok" in pf_reply:
                    return pf_reply
        raise RuntimeError("terminal_reply=0")


def pf_run(pf_binary, pf_case):
    with pf_tempfile.TemporaryDirectory(prefix="pf-p01b-", dir="/tmp") as pf_temp:
        pf_base = pf_pathlib.Path(pf_temp)
        pf_app = pf_base / "app"
        pf_app.mkdir()
        (pf_app / "pf_Domain_Id.ini").write_text("440\n")
        pf_stub = pf_app / "pf_App"
        pf_stub.write_text("#!" + pf_sys.executable + "\n" + r'''
import json as pf_json
import pathlib as pf_pathlib
import sys as pf_sys
pf_count = pf_pathlib.Path(__file__).with_name("invocations")
pf_count.write_text(str(int(pf_count.read_text()) + 1 if pf_count.exists() else 1))
if "--out" in pf_sys.argv:
    pf_out = pf_pathlib.Path(pf_sys.argv[pf_sys.argv.index("--out") + 1])
    pf_out.write_text(pf_json.dumps({"overall": {"status": "unknown"}}))
    pf_pathlib.Path(str(pf_out) + ".topology.json").write_text("{}")
''' + (r'''
    pf_config = pf_out.parent / "pf_rtps.ini"
    pf_config.unlink()
    pf_config.mkdir()
''' if pf_case == "command_write" else ""))
        pf_stub.chmod(0o700)
        pf_document = pf_base / "input.json"
        pf_document.write_text(pf_json.dumps({
            "problem": {"id": "pf_p01b_rtps", "version": "1"},
            "topology": {"rootNodeId": "root"}
        }))
        pf_socket_path = pf_base / "control.sock"
        pf_environment = pf_os.environ.copy()
        pf_environment["PF_CONFIG"] = "pf.transport.discovery=rtps;pf.transport.domain_gain=" + (
            "250" if pf_case == "invalid_ports" else "2")
        with (pf_base / "conductor.log").open("wb") as pf_log:
            pf_process = pf_subprocess.Popen([
                str(pf_binary), "--foreground", "--socket", str(pf_socket_path),
                "--catalog-db", str(pf_base / "catalog.sqlite"),
                "--app-dir", str(pf_app), "--run-root", str(pf_base / "runs"),
                "--domain", "440", "--wait", "1"
            ], env=pf_environment, stdout=pf_log, stderr=pf_log)
            try:
                pf_deadline = pf_time.monotonic() + 10
                while True:
                    if pf_process.poll() is not None:
                        raise RuntimeError("conductor_started=0")
                    try:
                        if pf_call(pf_socket_path, "ping", {}).get("ok"):
                            break
                    except (OSError, TimeoutError):
                        if pf_time.monotonic() >= pf_deadline:
                            raise
                        pf_time.sleep(0.05)
                pf_reply = pf_call(pf_socket_path, "run.submit", {"file": str(pf_document)})
                if pf_case == "command_write":
                    if not pf_reply.get("ok"):
                        raise RuntimeError("initial_submission=0 " + pf_json.dumps(pf_reply))
                    pf_reply = pf_call(pf_socket_path, "run.command", {
                        "runId": pf_reply["data"]["runId"], "verb": "stop", "target": "root"
                    })
                pf_count_file = pf_app / "invocations"
                pf_count = int(pf_count_file.read_text()) if pf_count_file.exists() else 0
                pf_ok = bool(pf_reply.get("ok"))
                pf_code = pf_reply.get("error", {}).get("code", "none")
                print(f"case={pf_case} ok={int(pf_ok)} invocations={pf_count} code={pf_code}")
                if pf_case == "invalid_ports":
                    if pf_ok or pf_count != 0 or pf_code != "unavailable" or "65535" not in pf_reply["error"]["message"]:
                        raise AssertionError(pf_reply)
                elif pf_case == "command_write":
                    if pf_ok or pf_count != 1 or pf_code != "unavailable":
                        raise AssertionError(pf_reply)
                else:
                    if not pf_ok or pf_count != 1 or pf_code != "none":
                        raise AssertionError(pf_reply)
            finally:
                if pf_process.poll() is None:
                    try:
                        pf_call(pf_socket_path, "conductor.stop", {})
                    except (OSError, TimeoutError, RuntimeError):
                        pf_process.terminate()
                    try:
                        pf_process.wait(timeout=10)
                    except pf_subprocess.TimeoutExpired:
                        pf_process.kill()
                        pf_process.wait(timeout=5)


if __name__ == "__main__":
    if len(pf_sys.argv) != 3 or pf_sys.argv[2] not in {"invalid_ports", "valid", "command_write"}:
        raise SystemExit("usage: pf_TransportRefusal.py CONDUCTOR invalid_ports|valid|command_write")
    pf_run(pf_pathlib.Path(pf_sys.argv[1]).resolve(), pf_sys.argv[2])
