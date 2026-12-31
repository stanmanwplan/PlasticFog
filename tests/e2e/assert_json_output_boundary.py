#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# assert_json_output_boundary.py -- drives pf_JsonOutputBoundary_Tests: each output path case in its own process, the files it leaves compared byte for
# byte with what the case may write.

import argparse
from pathlib import Path
import subprocess
import tempfile


def pf_main():
    pf_Parser = argparse.ArgumentParser()
    pf_Parser.add_argument('--test-executable', required=True)
    pf_Args = pf_Parser.parse_args()
    pf_Executable = str(Path(pf_Args.test_executable).resolve())
    pf_Failures = 0
    for pf_Case in ('fifo', 'existing', 'absent', 'nul', 'dangling'):
        with tempfile.TemporaryDirectory(prefix='pf_p19_output_boundary_') as pf_Root:
            try:
                pf_Done = subprocess.run(
                    [pf_Executable, pf_Case, pf_Root], capture_output=True,
                    text=True, timeout=1.0, cwd=pf_Root)
            except subprocess.TimeoutExpired:
                print(f'case={pf_Case} forced_stop_ms=1000', flush=True)
                pf_Failures += 1
                continue
            print(pf_Done.stdout.strip(), flush=True)
            if pf_Done.returncode != 0:
                pf_Failures += 1
    print(f'failures={pf_Failures}', flush=True)
    return 0 if pf_Failures == 0 else 1


if __name__ == '__main__':
    raise SystemExit(pf_main())
