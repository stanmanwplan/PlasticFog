#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_LaunchPathOwnership_Tests.py -- a second launcher given the same --into is refused while the first one's run is live: the run's directory, FIFO,
# record and endpoint stay as they were; a run whose launcher exited or failed may be claimed again.

import contextlib as pf_contextlib
import json as pf_json
import os as pf_os
from pathlib import Path as pf_Path
import shutil as pf_shutil
import signal as pf_signal
import subprocess as pf_subprocess
import sys as pf_sys
import tempfile as pf_tempfile
import time as pf_time


@pf_contextlib.contextmanager
def pf_evidence_directory():
    pf_directory = pf_tempfile.mkdtemp(prefix="pflown-", dir="/tmp")
    try:
        yield pf_Path(pf_directory)
    finally:
        print("evidence=" + pf_directory, file=pf_sys.stderr)


def pf_read_record(pf_into):
    try:
        return pf_json.loads(pf_Path(str(pf_into) + ".pfl.pid").read_text())
    except (FileNotFoundError, pf_json.JSONDecodeError):
        return {}


def pf_save_record(pf_root, pf_label, pf_record):
    (pf_root / (pf_label + ".record.json")).write_text(pf_json.dumps(pf_record, indent=2) + "\n")


def pf_wait_started(pf_process, pf_into):
    pf_deadline = pf_time.monotonic() + 8
    while pf_time.monotonic() < pf_deadline:
        pf_record = pf_read_record(pf_into)
        if pf_record.get("wrapperPid") == pf_process.pid and "exitCode" not in pf_record:
            return pf_record
        assert pf_process.poll() is None, "launcher_ended_before_record"
        pf_time.sleep(0.02)
    raise AssertionError("launcher_record_not_created")


def pf_end(pf_process):
    if pf_process.poll() is None:
        try:
            pf_process.stdin.write(b"term\nterm\n")
            pf_process.stdin.flush()
            pf_process.wait(timeout=10)
        except (OSError, pf_subprocess.TimeoutExpired):
            try:
                pf_process.stdin.write(b"kill\n")
                pf_process.stdin.flush()
                pf_process.wait(timeout=5)
            except (OSError, pf_subprocess.TimeoutExpired):
                pf_process.kill()
                pf_process.wait(timeout=5)


def pf_end_recorded_service(pf_record):
    pf_pid = pf_record.get("pid", 0)
    if pf_pid <= 0:
        return
    try:
        pf_pidfd = pf_os.pidfd_open(pf_pid)
    except ProcessLookupError:
        return
    try:
        pf_proc = pf_Path("/proc/" + str(pf_pid))
        try:
            pf_stat = (pf_proc / "stat").read_text()
            pf_ticks = pf_stat[pf_stat.rfind(")") + 1:].split()[19]
            pf_command = (pf_proc / "cmdline").read_bytes().split(b"\0", 1)[0].decode()
        except FileNotFoundError:
            return
        if pf_ticks == pf_record.get("startTicks") and pf_command == pf_record.get("cmdline"):
            try:
                pf_signal.pidfd_send_signal(pf_pidfd, pf_signal.SIGKILL)
            except ProcessLookupError:
                pass
    finally:
        pf_os.close(pf_pidfd)


def pf_main():
    pf_launcher = pf_Path(pf_sys.argv[1]).resolve()
    pf_sleep = pf_shutil.which("sleep")
    pf_false = pf_shutil.which("false")
    assert pf_sleep and pf_false
    with pf_evidence_directory() as pf_root:
        pf_stage = pf_root / "stage"
        pf_stage.mkdir()
        pf_shutil.copy2(pf_sleep, pf_stage / "pf_child")
        pf_into = pf_root / "service"
        pf_processes = []
        pf_children = []
        pf_logs = []
        pf_sentinel = pf_subprocess.Popen([pf_sleep, "600"])

        def pf_spawn(pf_label, pf_deploy="deploy-a", pf_path=pf_into, pf_source=pf_stage):
            pf_log = (pf_root / (pf_label + ".channel.log")).open("wb")
            pf_logs.append(pf_log)
            pf_process = pf_subprocess.Popen([
                str(pf_launcher), "--spawn", "--instance", "sub1", "--deploy", pf_deploy,
                "--stage-from", str(pf_source), "--into", str(pf_path), "--domain", "9",
                "--on-loss", "keep", "--grace", "1", "--role", "priceSubproblem", "--", "pf_child", "600"
            ], stdin=pf_subprocess.PIPE, stdout=pf_log, stderr=pf_log)
            pf_processes.append(pf_process)
            return pf_process

        try:
            pf_first = pf_spawn("first")
            pf_first_record = pf_wait_started(pf_first, pf_into)
            pf_children.append(pf_first_record)
            pf_save_record(pf_root, "first_started", pf_first_record)
            pf_record_path = pf_Path(str(pf_into) + ".pfl.pid")
            pf_socket_path = pf_Path(str(pf_into) + ".pfl.sock")
            pf_deadline = pf_time.monotonic() + 3
            while not pf_socket_path.exists() and pf_time.monotonic() < pf_deadline:
                pf_time.sleep(0.02)
            assert pf_socket_path.exists(), "first_endpoint_missing"
            pf_before = pf_record_path.read_bytes()
            pf_socket_inode = pf_socket_path.stat().st_ino
            pf_fifo_inode = (pf_into / "stdin.fifo").stat().st_ino
            pf_second = pf_spawn("second", "deploy-b")
            try:
                pf_second.wait(timeout=3)
            except pf_subprocess.TimeoutExpired:
                pf_collision_record = pf_read_record(pf_into)
                if pf_collision_record.get("wrapperPid") == pf_second.pid:
                    pf_children.append(pf_collision_record)
                raise AssertionError("second_launcher_started_in_owned_directory")
            assert pf_second.returncode == 2, pf_second.returncode
            pf_duplicate = pf_spawn("duplicate_same_deploy")
            assert pf_duplicate.wait(timeout=3) == 2
            assert pf_record_path.read_bytes() == pf_before, "first_record_replaced"
            assert pf_socket_path.stat().st_ino == pf_socket_inode, "first_endpoint_replaced"
            assert (pf_into / "stdin.fifo").stat().st_ino == pf_fifo_inode, "first_fifo_replaced"
            assert pf_first.poll() is None
            assert pf_sentinel.poll() is None, "sentinel_signalled"

            pf_end(pf_first)
            assert pf_first.returncode == 0
            assert pf_read_record(pf_into)["exitCode"] == 143
            pf_save_record(pf_root, "first_exited", pf_read_record(pf_into))
            assert not pf_Path("/proc/" + str(pf_first_record["pid"])).exists(), "first_child_not_reaped"

            pf_shutil.copy2(pf_false, pf_stage / "pf_child")
            pf_failed = pf_spawn("failed_service")
            assert pf_failed.wait(timeout=10) == 0
            assert pf_read_record(pf_into)["exitCode"] == 1
            pf_save_record(pf_root, "failed_exited", pf_read_record(pf_into))

            pf_shutil.copy2(pf_sleep, pf_stage / "pf_child")
            pf_restart = pf_spawn("restart")
            pf_restart_record = pf_wait_started(pf_restart, pf_into)
            pf_children.append(pf_restart_record)
            pf_save_record(pf_root, "restart_started", pf_restart_record)
            assert pf_restart_record["pid"] != pf_first_record["pid"] or \
                pf_restart_record["startTicks"] != pf_first_record["startTicks"]
            pf_end(pf_restart)
            assert pf_restart.returncode == 0
            assert pf_read_record(pf_into)["exitCode"] == 143
            pf_save_record(pf_root, "restart_exited", pf_read_record(pf_into))
            assert not pf_Path("/proc/" + str(pf_restart_record["pid"])).exists(), "restart_child_not_reaped"

            pf_occupied = pf_root / "occupied"
            pf_ordinary_file = pf_Path(str(pf_occupied) + ".pfl.sock")
            pf_ordinary_file.write_text("operator_file\n")
            pf_refused = pf_spawn("occupied_endpoint", "deploy-c", pf_occupied)
            assert pf_refused.wait(timeout=3) == 2
            assert pf_ordinary_file.read_text() == "operator_file\n", "ordinary_file_removed"
            assert not pf_occupied.exists(), "refused_endpoint_was_staged"

            pf_unrecorded = pf_root / "unrecorded"
            pf_unrecorded.mkdir()
            (pf_unrecorded / "sentinel.txt").write_text("unrelated_contents\n")
            pf_old_log = pf_Path(str(pf_unrecorded) + ".pfl.log")
            pf_old_log.write_text("unrelated_log\n")
            pf_unowned_attempt = pf_spawn("unrecorded_attempt", "deploy-d", pf_unrecorded)
            assert pf_unowned_attempt.wait(timeout=3) == 2
            assert (pf_unrecorded / "sentinel.txt").read_text() == "unrelated_contents\n"
            assert pf_old_log.read_text() == "unrelated_log\n"
            assert not pf_Path(str(pf_unrecorded) + ".pfl.pid").exists()

            pf_malformed = pf_root / "malformed_claim"
            pf_malformed_lock = pf_Path(str(pf_malformed) + ".pfl.lock")
            pf_malformed_lock.write_text("pf.launch.owner.v1\npartial")
            pf_malformed_attempt = pf_spawn("malformed_claim", "deploy-f", pf_malformed)
            assert pf_malformed_attempt.wait(timeout=3) == 2
            assert pf_malformed_lock.read_text() == "pf.launch.owner.v1\npartial"
            assert not pf_malformed.exists()

            pf_bad_stage = pf_root / "initially_incomplete_stage"
            pf_bad_stage.mkdir()
            pf_retry_path = pf_root / "stage_retry"
            pf_bad_attempt = pf_spawn("incomplete_stage", "deploy-e", pf_retry_path, pf_bad_stage)
            assert pf_bad_attempt.wait(timeout=3) == 2
            assert pf_retry_path.is_dir(), "failed_stage_not_retained"
            assert not pf_Path(str(pf_retry_path) + ".pfl.pid").exists()
            pf_shutil.copy2(pf_sleep, pf_bad_stage / "pf_child")
            pf_retried = pf_spawn("completed_stage", "deploy-e", pf_retry_path, pf_bad_stage)
            pf_retry_record = pf_wait_started(pf_retried, pf_retry_path)
            pf_children.append(pf_retry_record)
            pf_save_record(pf_root, "retry_started", pf_retry_record)
            pf_end(pf_retried)
            assert pf_read_record(pf_retry_path)["exitCode"] == 143
            pf_save_record(pf_root, "retry_exited", pf_read_record(pf_retry_path))
            assert pf_sentinel.poll() is None, "sentinel_signalled"
            print("competing_spawn=2 preserved_record=1 preserved_socket=1 preserved_fifo=1 "
                  "failed_service=1 restart=143 cleanup_calls=2 sentinel_alive=1 "
                  "unrecorded_directory_preserved=1 failed_stage_retry=143")
        finally:
            pf_last_record = pf_read_record(pf_into)
            if pf_last_record.get("wrapperPid") in {pf_process.pid for pf_process in pf_processes}:
                pf_children.append(pf_last_record)
            for pf_process in reversed(pf_processes):
                pf_end(pf_process)
                if pf_process.stdin:
                    pf_process.stdin.close()
            for pf_record in pf_children:
                pf_end_recorded_service(pf_record)
            for pf_log in pf_logs:
                pf_log.close()
            if pf_sentinel.poll() is None:
                pf_sentinel.terminate()
            pf_sentinel.wait(timeout=5)


if __name__ == "__main__":
    pf_main()
