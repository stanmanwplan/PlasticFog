#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# assert_catalog_export_paths.py -- a catalog export writes only inside its output directory: an existing symlink under it is refused, never followed
# out of it.
#   assert_catalog_export_paths.py --pf <pf> --conductor <pf_Conductor>

import argparse
import hashlib
import os
from pathlib import Path
import sqlite3
import subprocess
import tempfile


def pf_main():
    pf_parser = argparse.ArgumentParser()
    pf_parser.add_argument('--pf', required=True)
    pf_parser.add_argument('--conductor', required=True)
    pf_args = pf_parser.parse_args()
    with tempfile.TemporaryDirectory(prefix='pf_catalog_paths_') as pf_temp:
        pf_root = Path(pf_temp)
        pf_socket = pf_root / 'control.sock'
        pf_db = pf_root / 'catalog.sqlite'
        pf_env = {pf_key: pf_value for pf_key, pf_value in os.environ.items()
                  if not pf_key.startswith('PF_')}
        pf_base = [str(Path(pf_args.pf).resolve()), '--json', '--socket', str(pf_socket),
                   '--conductor', str(Path(pf_args.conductor).resolve()),
                   '--catalog-db', str(pf_db), '--run-root', str(pf_root / 'runs')]

        def pf_call(*pf_words):
            return subprocess.run(pf_base + list(pf_words), env=pf_env, cwd=pf_root, text=True,
                                  capture_output=True, timeout=20)

        try:
            pf_ready = pf_call('ping')
            assert pf_ready.returncode == 0, (pf_ready.returncode, pf_ready.stderr)
            with sqlite3.connect(pf_db) as pf_conn:
                pf_conn.execute('INSERT INTO pf_application(app_id, title) VALUES(?, ?)',
                                ('p19export', 'export-path-fixture'))
                pf_canonical = b'{"schemaVersion":"pf.problem_definition.v1"}'
                pf_hash = hashlib.sha256(pf_canonical).hexdigest()
                pf_conn.execute(
                    'INSERT INTO pf_revision(app_id, rev, content_hash, source_hash, '
                    'schema_version, canonical_doc) VALUES(?, ?, ?, ?, ?, ?)',
                    ('p19export', 1, pf_hash, pf_hash,
                     'pf.problem_definition.v1', pf_canonical))
                for pf_name, pf_bytes, pf_role in [
                    ('aa.txt', b'NEW-AA', 'document'),
                    ('zz/model.zpl', b'NEW-MODEL', 'resource')]:
                    pf_conn.execute(
                        'INSERT INTO pf_source(app_id, rev, relpath, bytes, sha256, role) '
                        'VALUES(?, ?, ?, ?, ?, ?)',
                        ('p19export', 1, pf_name, pf_bytes,
                         hashlib.sha256(pf_bytes).hexdigest(), pf_role))

            for pf_kind in ('symlink', 'dangling_symlink', 'wrong_type', 'hardlink'):
                pf_out = pf_root / pf_kind
                pf_out.mkdir()
                (pf_out / 'aa.txt').write_bytes(b'OLD-AA')
                pf_other = pf_root / (pf_kind + '_other')
                pf_other.mkdir()
                pf_protected = pf_other / 'model.zpl'
                pf_protected.write_bytes(b'OTHER-RUN')
                if pf_kind == 'symlink':
                    (pf_out / 'zz').symlink_to(pf_other, target_is_directory=True)
                elif pf_kind == 'dangling_symlink':
                    (pf_out / 'zz').symlink_to(pf_other / 'missing', target_is_directory=True)
                elif pf_kind == 'wrong_type':
                    (pf_out / 'zz').write_bytes(b'PRIOR-FILE')
                else:
                    (pf_out / 'zz').mkdir()
                    os.link(pf_protected, pf_out / 'zz' / 'model.zpl')
                pf_done = pf_call('spec', 'export', 'p19export@1', '--out', str(pf_out))
                pf_prior = (pf_out / 'aa.txt').read_bytes() == b'OLD-AA'
                pf_untouched = pf_protected.read_bytes() == b'OTHER-RUN'
                print(f'{pf_kind}: exit={pf_done.returncode} prior={int(pf_prior)} '
                      f'protected={int(pf_untouched)}', flush=True)
                assert pf_done.returncode == 1
                assert pf_prior and pf_untouched

            pf_good = pf_root / 'valid'
            pf_done = pf_call('spec', 'export', 'p19export@1', '--out', str(pf_good))
            assert pf_done.returncode == 0, (pf_done.stdout, pf_done.stderr)
            assert (pf_good / 'aa.txt').read_bytes() == b'NEW-AA'
            assert (pf_good / 'zz' / 'model.zpl').read_bytes() == b'NEW-MODEL'
            print('valid: exit=0 written=2 exact=1', flush=True)
        finally:
            if pf_socket.exists():
                pf_stop = pf_call('conductor', 'stop')
                assert pf_stop.returncode == 0, (pf_stop.stdout, pf_stop.stderr)
    return 0


if __name__ == '__main__':
    raise SystemExit(pf_main())
