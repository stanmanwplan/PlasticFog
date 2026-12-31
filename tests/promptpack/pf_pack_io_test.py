#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_pack_io_test.py -- the pack assembler fails loudly on incomplete input or output: an unreadable component, or a
# failed write of the pack, its tail, its digest or its report, ends the assembly with status 1 and publishes no pack
# (the digest is taken before the pack is written, so a digest that cannot be taken leaves the output empty; a report
# that cannot be completed removes the pack file it names, and the report to stderr precedes a pack on stdout, so a
# report that cannot be written there leaves stdout empty); a clean assembly is unchanged.
#   pf_pack_io_test.py <tests/promptpack/build_pack.sh>

import os as pf_os
import pathlib as pf_pathlib
import resource as pf_resource
import signal as pf_signal
import subprocess as pf_subprocess
import sys as pf_sys
import tempfile as pf_tempfile

pf_assembler = pf_pathlib.Path(pf_sys.argv[1]).resolve()
with pf_tempfile.TemporaryDirectory(prefix="pf_pack_io_") as pf_directory:
    pf_root = pf_pathlib.Path(pf_directory)
    pf_pack = pf_root / "pack"
    pf_pack.mkdir()
    (pf_pack / "manifest.yaml").write_text(
        'packVersion: "1.0.0"\nmodes:\n  natural_language:\n'
        '    - "required.md"\n', encoding="utf-8")
    pf_content = "The complete authoring rule.\n"
    (pf_pack / "required.md").write_text(pf_content, encoding="utf-8")
    pf_command = ["bash", str(pf_assembler), "--mode", "natural_language",
                  "--pack-root", str(pf_pack)]
    pf_bins = pf_root / "bin"
    pf_bins.mkdir()
    pf_cat = pf_bins / "cat"
    pf_cat.write_text(
        '#!/bin/sh\n'
        'case "${1:-}" in\n'
        '  */required.md) printf incomplete; exit 73 ;;\n'
        'esac\n'
        'exec /bin/cat "$@"\n', encoding="utf-8")
    pf_cat.chmod(0o755)
    pf_environment = dict(pf_os.environ)
    pf_environment["PATH"] = str(pf_bins) + pf_os.pathsep + pf_environment["PATH"]
    pf_failed_output = pf_root / "incomplete.txt"
    pf_read = pf_subprocess.run(
        pf_command + ["--out", str(pf_failed_output)],
        env=pf_environment, stdout=pf_subprocess.PIPE, stderr=pf_subprocess.PIPE)
    with open("/dev/full", "wb") as pf_full:
        pf_write = pf_subprocess.run(
            pf_command + ["--out", "-"], stdout=pf_full,
            stderr=pf_subprocess.PIPE)
    pf_good_output = pf_root / "complete.txt"
    pf_neighbor = pf_subprocess.run(
        pf_command + ["--out", str(pf_good_output)],
        stdout=pf_subprocess.PIPE, stderr=pf_subprocess.PIPE)
    pf_cat.unlink()
    pf_tail_tool = pf_bins / "tail"
    pf_tail_tool.write_text("#!/bin/sh\nexit 74\n", encoding="utf-8")
    pf_tail_tool.chmod(0o755)
    pf_tail = pf_subprocess.run(
        pf_command + ["--out", "-"], env=pf_environment,
        stdout=pf_subprocess.PIPE, stderr=pf_subprocess.PIPE)
    pf_tail_tool.unlink()
    # the digest cannot be taken: the pack it would describe reaches no output
    pf_hash_tool = pf_bins / "sha256sum"
    pf_hash_tool.write_text("#!/bin/sh\nexit 75\n", encoding="utf-8")
    pf_hash_tool.chmod(0o755)
    pf_hash = pf_subprocess.run(
        pf_command + ["--out", "-"], env=pf_environment,
        stdout=pf_subprocess.PIPE, stderr=pf_subprocess.PIPE)
    pf_hash_tool.unlink()
    with open("/dev/full", "wb") as pf_full:
        pf_report = pf_subprocess.run(
            pf_command + ["--out", str(pf_root / "reported.txt")],
            stdout=pf_full, stderr=pf_subprocess.PIPE)
    # the report to stderr cannot be written: the pack it would have preceded reaches no output
    with open("/dev/full", "wb") as pf_full:
        pf_stderr_report = pf_subprocess.run(
            pf_command + ["--out", "-"], stdout=pf_subprocess.PIPE,
            stderr=pf_full)
    pf_prefix = ("=== PlasticFog prompt pack ===\npackVersion: 1.0.0\n"
                 "mode: natural_language\ncomponents: 1\n\n"
                 "--- BEGIN component: required.md ---\n")
    (pf_pack / "required.md").write_text(
        "x" * (1023 - len(pf_prefix) - 1) + "\n", encoding="utf-8")
    def pf_limit_file_size():
        pf_signal.signal(pf_signal.SIGXFSZ, pf_signal.SIG_IGN)
        pf_resource.setrlimit(pf_resource.RLIMIT_FSIZE, (1024, 1024))
    pf_marker = pf_subprocess.run(
        pf_command + ["--out", "-"], stdout=pf_subprocess.PIPE,
        stderr=pf_subprocess.PIPE, preexec_fn=pf_limit_file_size)
    print("source=%d stdout=%d tail=%d digest=%d digest_output=%d report=%d report_file=%d "
          "stderr_report=%d stderr_report_output=%d marker=%d neighbor=%d" %
          (pf_read.returncode, pf_write.returncode, pf_tail.returncode,
           pf_hash.returncode, len(pf_hash.stdout), pf_report.returncode,
           (pf_root / "reported.txt").exists(), pf_stderr_report.returncode,
           len(pf_stderr_report.stdout), pf_marker.returncode,
           pf_neighbor.returncode))
    if (pf_read.returncode != 1 or pf_failed_output.exists() or
            pf_write.returncode != 1 or pf_tail.returncode != 1 or
            pf_hash.returncode != 1 or pf_hash.stdout or
            pf_report.returncode != 1 or (pf_root / "reported.txt").exists() or
            pf_stderr_report.returncode != 1 or pf_stderr_report.stdout or
            pf_marker.returncode != 1 or pf_marker.stdout or
            pf_neighbor.returncode != 0 or
            pf_content not in pf_good_output.read_text(encoding="utf-8")):
        raise SystemExit(1)