#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# assert_catalog_export_write_failure.py -- a catalog export whose write fails is reported failed with the prior file kept whole, never destroyed first.
#   assert_catalog_export_write_failure.py --pf <pf> --conductor <pf_Conductor>

import argparse
import hashlib
import os
from pathlib import Path
import resource
import signal
import sqlite3
import subprocess
import tempfile
import time


def pf_ignore_file_limit():
    signal.signal(signal.SIGXFSZ, signal.SIG_IGN)


def pf_main():
    pf_parser = argparse.ArgumentParser()
    pf_parser.add_argument('--pf', required=True)
    pf_parser.add_argument('--conductor', required=True)
    pf_args = pf_parser.parse_args()
    if os.geteuid() == 0:
        # root's writes are not refused by a read-only fixture: the case cannot be made here, and it is skipped
        print('SKIP the read-only destination fixture needs an unprivileged user (this run is root)')
        raise SystemExit(77)
    with tempfile.TemporaryDirectory(prefix='pf_catalog_io_') as pf_temp:
        pf_root = Path(pf_temp)
        pf_socket = pf_root / 'control.sock'
        pf_db = pf_root / 'catalog.sqlite'
        pf_out = pf_root / 'export'
        pf_out.mkdir()
        pf_target = pf_out / 'model.zpl'
        pf_target.write_bytes(b'OLD-COMPLETE')
        pf_env = {pf_key: pf_value for pf_key, pf_value in os.environ.items()
                  if not pf_key.startswith('PF_')}
        pf_cli = [str(Path(pf_args.pf).resolve()), '--json', '--no-autostart',
                  '--socket', str(pf_socket)]
        pf_daemon = subprocess.Popen(
            [str(Path(pf_args.conductor).resolve()), '--foreground', '--socket',
             str(pf_socket), '--catalog-db', str(pf_db), '--run-root', str(pf_root / 'runs')],
            env=pf_env, cwd=pf_root, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
            preexec_fn=pf_ignore_file_limit)
        pf_previous = None

        def pf_call(*pf_words):
            return subprocess.run(pf_cli + list(pf_words), env=pf_env, cwd=pf_root,
                                  capture_output=True, text=True, timeout=20)

        try:
            pf_ready = False
            for pf_attempt in range(100):
                assert pf_daemon.poll() is None, 'conductor exited before the fixture'
                if pf_socket.exists() and pf_call('ping').returncode == 0:
                    pf_ready = True
                    break
                time.sleep(0.05)
            assert pf_ready, 'conductor did not become ready'
            with sqlite3.connect(pf_db) as pf_conn:
                pf_conn.execute('INSERT INTO pf_application(app_id, title) VALUES(?, ?)',
                                ('p19io', 'export-io-fixture'))
                pf_canonical = b'{"schemaVersion":"pf.problem_definition.v1"}'
                pf_hash = hashlib.sha256(pf_canonical).hexdigest()
                pf_conn.execute(
                    'INSERT INTO pf_revision(app_id, rev, content_hash, source_hash, '
                    'schema_version, canonical_doc) VALUES(?, ?, ?, ?, ?, ?)',
                    ('p19io', 1, pf_hash, pf_hash,
                     'pf.problem_definition.v1', pf_canonical))
                pf_payload = b'NEW-CONTENT'
                pf_conn.execute(
                    'INSERT INTO pf_source(app_id, rev, relpath, bytes, sha256, role) '
                    'VALUES(?, ?, ?, ?, ?, ?)',
                    ('p19io', 1, 'model.zpl', pf_payload,
                     hashlib.sha256(pf_payload).hexdigest(), 'document'))
            pf_target.chmod(0o444)
            pf_readonly = pf_call('spec', 'export', 'p19io@1', '--out', str(pf_out))
            pf_readonlyPreserved = pf_target.read_bytes() == b'OLD-COMPLETE'
            pf_readonlyTemporaries = len(list(pf_out.glob('.pf-output-*')))
            print(f'readonly: exit={pf_readonly.returncode} '
                  f'preserved={int(pf_readonlyPreserved)} temporaries={pf_readonlyTemporaries}',
                  flush=True)
            assert pf_readonly.returncode == 1
            assert pf_readonlyPreserved and pf_readonlyTemporaries == 0
            pf_target.chmod(0o600)
            pf_previous = resource.prlimit(pf_daemon.pid, resource.RLIMIT_FSIZE)
            resource.prlimit(pf_daemon.pid, resource.RLIMIT_FSIZE, (1, pf_previous[1]))
            pf_failed = pf_call('spec', 'export', 'p19io@1', '--out', str(pf_out))
            pf_preserved = pf_target.read_bytes() == b'OLD-COMPLETE'
            pf_temporaries = len(list(pf_out.glob('.pf-output-*')))
            print(f'write_failure: exit={pf_failed.returncode} '
                  f'preserved={int(pf_preserved)} temporaries={pf_temporaries}', flush=True)
            assert pf_failed.returncode == 1
            assert pf_preserved and pf_temporaries == 0
            resource.prlimit(pf_daemon.pid, resource.RLIMIT_FSIZE, pf_previous)
            pf_previous = None
            pf_valid = pf_call('spec', 'export', 'p19io@1', '--out', str(pf_out))
            assert pf_valid.returncode == 0, (pf_valid.stdout, pf_valid.stderr)
            assert pf_target.read_bytes() == b'NEW-CONTENT'
            print('valid: exit=0 exact=1', flush=True)
        finally:
            if pf_daemon.poll() is None:
                if pf_previous is not None:
                    resource.prlimit(pf_daemon.pid, resource.RLIMIT_FSIZE, pf_previous)
                try:
                    if pf_socket.exists():
                        pf_call('conductor', 'stop')
                    pf_daemon.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    pf_daemon.terminate()
                    try:
                        pf_daemon.wait(timeout=5)
                    except subprocess.TimeoutExpired:
                        pf_daemon.kill()
                        pf_daemon.wait(timeout=5)
    return 0


if __name__ == '__main__':
    raise SystemExit(pf_main())
