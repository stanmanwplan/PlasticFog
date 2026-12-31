#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_RegistryDirectoryOwnership_Tests.py -- a second Register started in a live Register's working directory is refused before it touches the first one's
# database (a nonblocking exclusive lock on a persistent sibling, refused by name); a restart after the first one
# exits is let through.

import argparse as pf_argparse
import json as pf_json
import os as pf_os
from pathlib import Path as pf_Path
import signal as pf_signal
import sqlite3 as pf_sqlite3
import subprocess as pf_subprocess
import sys as pf_sys
import tempfile as pf_tempfile
import time as pf_time


def pf_identity(pf_pid):
    pf_root = pf_Path('/proc') / str(pf_pid)
    pf_stat = (pf_root / 'stat').read_text()
    pf_tail = pf_stat[pf_stat.rfind(')') + 2:].split()
    return [pf_pid, pf_tail[19], (pf_root / 'cmdline').read_bytes().split(b'\0')[0].decode()]


def pf_wait(pf_check, pf_seconds, pf_label):
    pf_end = pf_time.monotonic() + pf_seconds
    while pf_time.monotonic() < pf_end:
        if pf_check():
            return
        pf_time.sleep(0.02)
    raise AssertionError(pf_label)


def pf_main():
    pf_parser = pf_argparse.ArgumentParser()
    pf_parser.add_argument('--binary', required=True)
    pf_parser.add_argument('--artifacts', required=True)
    pf_args = pf_parser.parse_args()
    pf_binary = str(pf_Path(pf_args.binary).resolve())
    pf_artifacts = pf_Path(pf_args.artifacts).resolve()
    pf_artifacts.mkdir(parents=True, exist_ok=True)
    pf_root = pf_Path(pf_tempfile.mkdtemp(prefix='registry-ownership-', dir=pf_artifacts))
    pf_runtime = pf_root / 'reg'
    pf_runtime.mkdir()
    (pf_runtime / 'pf_Register_Service_Id.ini').write_text('71000\n')
    (pf_runtime / 'pf_Domain_Id.ini').write_text('151\n')
    (pf_runtime / 'pf_rtps.ini').write_text(
        '[common]\n'
        'DCPSDefaultDiscovery=pf_registry_discovery\n'
        'DCPSGlobalTransportConfig=pf_registry_transport\n'
        '\n[rtps_discovery/pf_registry_discovery]\n'
        'SpdpLocalAddress=127.0.0.1\n'
        'SedpLocalAddress=127.0.0.1\n'
        'SedpMulticast=0\n'
        '\n[config/pf_registry_transport]\n'
        'transports=pf_registry_tcp\n'
        '\n[transport/pf_registry_tcp]\n'
        'transport_type=tcp\n'
        'local_address=127.0.0.1:0\n')
    pf_environment = pf_os.environ.copy()
    pf_environment['PF_CONFIG'] = 'pf.transport.discovery=rtps'
    pf_environment.pop('PF_CHAOS', None)
    pf_children = []
    pf_evidence = {'artifactDirectory': str(pf_root), 'roles': []}
    pf_db = pf_runtime / 'pf_ServicesRepo.db'

    def pf_start(pf_role, pf_argv, pf_cwd):
        pf_log = (pf_root / (pf_role + '.log')).open('wb')
        pf_process = pf_subprocess.Popen(pf_argv, cwd=pf_cwd, env=pf_environment,
                                      stdin=pf_subprocess.DEVNULL, stdout=pf_log,
                                      stderr=pf_subprocess.STDOUT)
        # The identity is recorded once the child names its program: a read in the instant of its exec can find an
        # empty command line, which a later read would never match.
        pf_named = pf_identity(pf_process.pid)
        pf_end = pf_time.monotonic() + 5
        while pf_named[2] == '' and pf_process.poll() is None and pf_time.monotonic() < pf_end:
            pf_time.sleep(0.01)
            try:
                pf_named = pf_identity(pf_process.pid)
            except OSError:
                break
        pf_record = {'role': pf_role, 'argv': pf_argv, 'identity': pf_named}
        pf_children.append((pf_process, pf_record, pf_log))
        pf_evidence['roles'].append(pf_record)
        return pf_process

    def pf_active_owned(pf_process, pf_record):
        if pf_process.poll() is not None:
            return False
        try:
            pf_current = pf_identity(pf_process.pid)
        except OSError:
            if pf_process.poll() is not None:
                return False
            raise
        if pf_current != pf_record['identity']:
            if pf_process.poll() is not None:
                return False
            raise AssertionError('owned_identity_changed')
        return True

    def pf_stop(pf_process):
        pf_record = next(pf_entry[1] for pf_entry in pf_children if pf_entry[0] is pf_process)
        if pf_active_owned(pf_process, pf_record):
            pf_process.send_signal(pf_signal.SIGTERM)
            try:
                pf_process.wait(timeout=5)
            except pf_subprocess.TimeoutExpired:
                if pf_active_owned(pf_process, pf_record):
                    pf_process.kill()
                pf_process.wait(timeout=5)
        pf_record['exit'] = pf_process.returncode

    # A Register's database is read only after the Register has said it is ready (its re-announcement request follows
    # its repository's creation): a read during the creation holds the lock the Register's schema statements need.
    def pf_said_ready(pf_role):
        return 'registry.reannounce_requested' in (pf_root / (pf_role + '.log')).read_text(errors='replace')

    def pf_schema_exists(pf_database=pf_db):
        if not pf_database.is_file():
            return False
        try:
            with pf_sqlite3.connect(pf_database.as_uri() + '?mode=ro', uri=True) as pf_connection:
                return pf_connection.execute(
                    "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='PF_SERVICES_V2'"
                ).fetchone()[0] == 1
        except pf_sqlite3.Error:
            return False

    def pf_sentinel_rows():
        with pf_sqlite3.connect(pf_db.as_uri() + '?mode=ro', uri=True) as pf_connection:
            return pf_connection.execute(
                "SELECT count(*) FROM PF_SERVICES_V2 WHERE ID=71001 AND HOST='pf_first_owner'"
            ).fetchone()[0]

    def pf_fixture_rows_or_missing():
        try:
            return pf_sentinel_rows()
        except pf_sqlite3.Error:
            return None

    pf_result = 1
    try:
        pf_sentinel = pf_start('sentinel', [pf_sys.executable, '-c', 'import time as pf_time; pf_time.sleep(300)'], pf_root)
        pf_argv = [pf_binary, '-DCPSConfigFile', 'pf_rtps.ini']
        pf_first = pf_start('first', pf_argv, pf_runtime)
        pf_wait(lambda: pf_first.poll() is not None or pf_said_ready('first'), 20, 'first_repository_schema_missing')
        pf_wait(pf_schema_exists, 20, 'first_repository_schema_missing')
        if pf_first.poll() is not None:
            raise AssertionError('first_exited_before_registration_fixture')
        with pf_sqlite3.connect(pf_db) as pf_connection:
            pf_connection.execute(
                "INSERT INTO PF_SERVICES_V2 (ID,TYPE,HOST,ENDPOINT) VALUES (71001,'S','pf_first_owner','tcp://127.0.0.1:7101')")
        pf_evidence['firstRowsBefore'] = pf_sentinel_rows()
        pf_evidence['firstDatabaseInode'] = pf_db.stat().st_ino
        pf_second = pf_start('second', pf_argv, pf_runtime)
        pf_wait(lambda: pf_second.poll() is not None or pf_fixture_rows_or_missing() == 0,
                20, 'second_neither_refused_nor_observed')
        pf_rows = pf_fixture_rows_or_missing()
        pf_exit = pf_second.poll()
        pf_evidence['firstRowsAfter'] = pf_rows
        pf_evidence['secondExit'] = pf_exit
        pf_evidence['sentinelAlive'] = int(pf_sentinel.poll() is None)
        print('second_exit=' + str(pf_exit) + ' first_rows=' + str(pf_rows)
              + ' sentinel_alive=' + str(pf_evidence['sentinelAlive']), flush=True)
        if pf_exit != 1 or pf_rows != 1 or pf_first.poll() is not None or pf_sentinel.poll() is not None:
            raise AssertionError('second_owner_was_not_refused_without_mutation')
        if 'reason=repository_busy' not in (pf_root / 'second.log').read_text(errors='replace'):
            raise AssertionError('named_repository_busy_diagnostic_missing')
        if pf_db.stat().st_ino != pf_evidence['firstDatabaseInode']:
            raise AssertionError('first_database_replaced')
        pf_stop(pf_second)
        pf_stop(pf_second)
        if pf_sentinel.poll() is not None or pf_sentinel_rows() != 1:
            raise AssertionError('repeated_cleanup_changed_another_owner')
        pf_other_runtime = pf_root / 'other_reg'
        pf_other_runtime.mkdir()
        (pf_other_runtime / 'pf_Register_Service_Id.ini').write_text('71002\n')
        (pf_other_runtime / 'pf_Domain_Id.ini').write_text('152\n')
        (pf_other_runtime / 'pf_rtps.ini').write_bytes((pf_runtime / 'pf_rtps.ini').read_bytes())
        pf_other = pf_start('separate_directory', pf_argv, pf_other_runtime)
        pf_other_db = pf_other_runtime / 'pf_ServicesRepo.db'
        pf_wait(lambda: pf_other.poll() is not None or pf_said_ready('separate_directory'), 20,
                'separate_repository_missing')
        pf_wait(lambda: pf_schema_exists(pf_other_db), 20, 'separate_repository_missing')
        if pf_other.poll() is not None or pf_first.poll() is not None or pf_sentinel_rows() != 1:
            raise AssertionError('separate_directory_changed_first_owner')
        with pf_sqlite3.connect(pf_other_db.as_uri() + '?mode=ro', uri=True) as pf_connection:
            pf_other_rows = pf_connection.execute('SELECT count(*) FROM PF_SERVICES_V2').fetchone()[0]
        if pf_other_rows != 0:
            raise AssertionError('separate_directory_inherited_rows')
        pf_evidence['separateRows'] = pf_other_rows
        print('separate_alive=1 separate_rows=0 first_rows=1', flush=True)
        pf_stop(pf_other)
        pf_stop(pf_first)
        pf_stop(pf_first)
        pf_third = pf_start('restart', pf_argv, pf_runtime)
        pf_wait(lambda: pf_third.poll() is not None or pf_said_ready('restart'), 20,
                'released_repository_not_recreated')
        pf_wait(lambda: pf_fixture_rows_or_missing() == 0, 20,
                'released_repository_not_recreated')
        if pf_third.poll() is not None or pf_sentinel.poll() is not None:
            raise AssertionError('restart_or_sentinel_not_alive')
        pf_evidence['restartRows'] = pf_sentinel_rows()
        print('restart_rows=0 sentinel_alive=1 result=PASS', flush=True)
        pf_result = 0
    except Exception as pf_error:
        pf_evidence['error'] = str(pf_error)
        print('result=FAIL detail=' + str(pf_error), file=pf_sys.stderr, flush=True)
        pf_result = 1
    finally:
        for pf_process, pf_record, pf_log in reversed(pf_children):
            try:
                pf_stop(pf_process)
            except Exception as pf_error:
                pf_record['cleanupError'] = str(pf_error)
                pf_result = 1
            pf_log.close()
        (pf_root / 'evidence.json').write_text(pf_json.dumps(pf_evidence, indent=2) + '\n')
        print('evidence=' + str(pf_root / 'evidence.json'), flush=True)
    return pf_result


if __name__ == '__main__':
    pf_sys.exit(pf_main())
