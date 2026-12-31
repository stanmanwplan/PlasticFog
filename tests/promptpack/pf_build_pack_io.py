#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_build_pack_io.py -- a component the pack assembler cannot read in full is refused, never packed in part.
#   pf_build_pack_io.py <source root>

import os as pf_os
import pathlib as pf_pathlib
import subprocess as pf_subprocess
import sys as pf_sys
import tempfile as pf_tempfile


pf_root = pf_pathlib.Path(pf_sys.argv[1]).resolve()
pf_script = pf_root / "tests/promptpack/build_pack.sh"
with pf_tempfile.TemporaryDirectory(prefix="pf_pack_io_") as pf_dir:
    pf_work = pf_pathlib.Path(pf_dir)
    pf_pack = pf_work / "pack"
    pf_pack.mkdir()
    (pf_pack / "manifest.yaml").write_text(
        'packVersion: "1.0.0"\nmodes:\n'
        '  natural_language:\n    - "core.md"\n')
    (pf_pack / "core.md").write_text("AUTHORING_RULE\n")
    pf_args = ["bash", str(pf_script), "--mode", "natural_language",
               "--pack-root", str(pf_pack)]
    pf_expected = (
        "=== PlasticFog prompt pack ===\n"
        "packVersion: 1.0.0\nmode: natural_language\ncomponents: 1\n\n"
        "--- BEGIN component: core.md ---\nAUTHORING_RULE\n"
        "--- END component: core.md ---\n\n")
    pf_valid = pf_subprocess.run(pf_args, capture_output=True, text=True)
    if pf_valid.returncode != 0 or pf_valid.stdout != pf_expected:
        raise SystemExit("valid_stdout_equal=0 expected=1")
    pf_out = pf_work / "bundle.txt"
    pf_valid_file = pf_subprocess.run(
        pf_args + ["--out", str(pf_out)], capture_output=True, text=True)
    if pf_valid_file.returncode != 0 or pf_out.read_text() != pf_expected:
        raise SystemExit("valid_file_equal=0 expected=1")
    pf_out.write_text("PRIOR_BUNDLE\n")
    pf_bin = pf_work / "bin"
    pf_bin.mkdir()
    pf_cat = pf_bin / "cat"
    pf_cat.write_text(
        '#!/usr/bin/env bash\n'
        'case "${1:-}" in\n'
        '  */core.md) printf "PARTIAL_COMPONENT"; exit 37 ;;\n'
        'esac\n'
        'exec /bin/cat "$@"\n')
    pf_cat.chmod(0o755)
    pf_env = dict(pf_os.environ)
    pf_env["PATH"] = str(pf_bin) + pf_os.pathsep + pf_env.get("PATH", "")
    pf_read = pf_subprocess.run(
        pf_args + ["--out", str(pf_out)], env=pf_env,
        capture_output=True, text=True)
    print("partial_read_rc=%d prior_preserved=%d" %
          (pf_read.returncode, pf_out.read_text() == "PRIOR_BUNDLE\n"))
    if pf_read.returncode == 0 or pf_out.read_text() != "PRIOR_BUNDLE\n":
        raise SystemExit("partial_read_refused=0 expected=1")
    with open("/dev/full", "w") as pf_full:
        pf_write = pf_subprocess.run(
            pf_args, stdout=pf_full, stderr=pf_subprocess.PIPE, text=True)
    print("stdout_full_rc=%d" % pf_write.returncode)
    if pf_write.returncode == 0:
        raise SystemExit("stdout_error_refused=0 expected=1")
print("valid_stdout_equal=1 valid_file_equal=1")