#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_LaunchFrame_Negative.py -- a launcher frame is bounded: an incomplete header or body, an oversize frame or a bad type is refused within the
# frame's deadline, never held open; a valid frame, whole or split, is taken.
#   pf_LaunchFrame_Negative.py --launcher <pf_Launch> --case <incomplete_header | incomplete_body | oversize | bad_type |
#                              valid | split_valid>

import argparse
import os
from pathlib import Path
import socket
import struct
import subprocess
import tempfile
import threading
import time


def pf_main():
    pf_parser = argparse.ArgumentParser()
    pf_parser.add_argument('--launcher', required=True)
    pf_parser.add_argument('--case', required=True,
                           choices=['incomplete_header', 'incomplete_body',
                                    'oversize', 'bad_type', 'valid', 'split_valid'])
    pf_args = pf_parser.parse_args()
    pf_env = {pf_key: pf_value for pf_key, pf_value in os.environ.items()
              if not pf_key.startswith('PF_')}
    pf_valid = b'alive pid=1 ticks=1 cmdline=fixture'
    pf_cases = {
        'incomplete_header': b'E\x00',
        'incomplete_body': b'E' + struct.pack('>I', 1),
        'oversize': b'E' + struct.pack('>I', 16777217),
        'bad_type': b'Z' + struct.pack('>I', len(pf_valid)) + pf_valid,
        'valid': b'E' + struct.pack('>I', len(pf_valid)) + pf_valid,
        'split_valid': b'E' + struct.pack('>I', len(pf_valid)) + pf_valid,
    }
    with tempfile.TemporaryDirectory(prefix='pf_p19_frame_') as pf_temp:
        pf_run = Path(pf_temp) / 'run'
        pf_release = threading.Event()
        pf_errors = []
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as pf_server:
            pf_server.bind(str(pf_run) + '.pfl.sock')
            pf_server.listen(1)
            pf_server.settimeout(5)

            def pf_peer():
                try:
                    pf_connection, _ = pf_server.accept()
                    with pf_connection:
                        pf_connection.settimeout(3)
                        pf_request = b''
                        while b'status\n' not in pf_request:
                            pf_chunk = pf_connection.recv(4096)
                            if not pf_chunk:
                                raise AssertionError('probe closed before its request')
                            pf_request += pf_chunk
                            assert len(pf_request) <= 4096
                        pf_frame = pf_cases[pf_args.case]
                        if pf_args.case == 'split_valid':
                            pf_connection.sendall(pf_frame[:2])
                            time.sleep(0.05)
                            pf_connection.sendall(pf_frame[2:])
                        else:
                            pf_connection.sendall(pf_frame)
                        pf_release.wait(5)
                except Exception as pf_exception:
                    pf_errors.append(str(pf_exception))

            pf_thread = threading.Thread(target=pf_peer, daemon=True)
            pf_thread.start()
            pf_started = time.monotonic()
            pf_child = subprocess.Popen(
                [str(Path(pf_args.launcher).resolve()), '--probe', str(pf_run)],
                stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                text=True, cwd=pf_temp, env=pf_env)
            try:
                pf_stdout, pf_stderr = pf_child.communicate(timeout=3.5)
            except subprocess.TimeoutExpired:
                pf_child.kill()
                pf_child.communicate(timeout=2)
                print(f'{pf_args.case}: bounded=0 forced_stop=1', flush=True)
                return 1
            finally:
                pf_release.set()
                pf_thread.join(timeout=5)
            assert not pf_errors, pf_errors
            assert not pf_thread.is_alive()
            pf_good = pf_args.case in ('valid', 'split_valid')
            pf_expected_code = 0 if pf_good else 2
            pf_expected_output = pf_valid.decode() if pf_good else 'closed'
            assert pf_child.returncode == pf_expected_code, (pf_stdout, pf_stderr)
            assert pf_stdout.strip() == pf_expected_output, (pf_stdout, pf_stderr)
            assert time.monotonic() - pf_started < 3.5
            print(f'{pf_args.case}: bounded=1 exit={pf_child.returncode} '
                  f'output={pf_stdout.strip()}', flush=True)
    return 0


if __name__ == '__main__':
    raise SystemExit(pf_main())
