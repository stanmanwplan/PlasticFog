#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_PackPathsStayInThePack_Tests.py -- a prompt pack's manifest names files inside the pack only. Scratch packs whose
# manifest names a snapshot path or a component outside the pack (../ and absolute) are refused by `pf promptpack build`
# and by build_pack.sh; the file outside the pack is neither overwritten nor read into the pack; a manifest that names
# files inside the pack builds; a pack written to a full device is reported as a failure.
#   pf_PackPathsStayInThePack_Tests.py <pf> <tree>

import os
import pathlib
import shutil
import subprocess
import sys
import tempfile

pf, tree = sys.argv[1], sys.argv[2]
fail = 0


def check(ok, what):
    global fail
    print(("ok    " if ok else "FAIL  ") + what)
    fail += 0 if ok else 1


with tempfile.TemporaryDirectory(prefix="pf_pack_paths_") as d:
    base = pathlib.Path(d)
    outside = base / "outside"
    outside.mkdir()
    (outside / "secret.txt").write_text("SECRET-OUTSIDE-THE-PACK\n")
    (outside / "target.txt").write_text("untouched\n")
    env = dict(os.environ, HOME=str(base / "home"))
    own = ["--socket", str(base / "c.sock"), "--catalog-db", str(base / "catalog.sqlite"), "--run-root", str(base / "runs")]
    (base / "home").mkdir()
    cases = {
        "inside": ("snapshotInjectionPoint: capabilities/snapshot.json\n", "a.txt"),
        "snapshot_up": ("snapshotInjectionPoint: ../outside/target.txt\n", "a.txt"),
        "component_up": ("", "../outside/secret.txt"),
        "component_absolute": ("", str(outside / "secret.txt")),
    }
    for name, (snapshot, component) in cases.items():
        pack = base / name / "promptpack"
        pack.mkdir(parents=True)
        (pack / "a.txt").write_text("a component inside the pack\n")
        (pack / "manifest.yaml").write_text("packVersion: 1\n" + snapshot + "modes:\n  full:\n    - " + component + "\n")
        p = subprocess.run([pf] + own + ["promptpack", "build", "--mode", "full", "--pack-root", str(pack),
                            "--out", str(base / (name + ".pack.txt"))],
                           capture_output=True, text=True, timeout=120, env=env)
        built = (base / (name + ".pack.txt"))
        text = built.read_text() if built.exists() else ""
        print("%s: pf exit %d: %s" % (name, p.returncode, (p.stdout + p.stderr).strip().splitlines()[-1:] or ""))
        if name == "inside":
            check(p.returncode == 0 and "a component inside the pack" in text, "pf: a manifest that names files inside the pack builds")
        else:
            check(p.returncode != 0, "pf: a manifest naming %s is refused" % name.replace("_", " "))
            check("SECRET-OUTSIDE-THE-PACK" not in text, "pf: nothing outside the pack is read into it (%s)" % name)
        s = subprocess.run(["bash", tree + "/tests/promptpack/build_pack.sh", "--mode", "full", "--pack-root", str(pack),
                            "--out", str(base / (name + ".sh.txt"))],
                           capture_output=True, text=True, timeout=120)
        if name.startswith("component"):
            check(s.returncode != 0, "build_pack.sh: a component outside the pack is refused (%s)" % name)
    if os.path.exists("/dev/full"):
        p = subprocess.run([pf] + own + ["promptpack", "build", "--mode", "full", "--pack-root", str(base / "inside" / "promptpack"),
                            "--out", "/dev/full"], capture_output=True, text=True, timeout=120, env=env)
        print("full device: pf exit %d" % p.returncode)
        check(p.returncode != 0, "pf: a pack that cannot be written (/dev/full) is a failure, not a success")
    subprocess.run([pf] + own + ["conductor", "stop"], capture_output=True, text=True, timeout=60, env=env)
    check((outside / "target.txt").read_text() == "untouched\n", "the file outside the pack is not overwritten")
print("PASS" if not fail else "FAIL (%d)" % fail)
sys.exit(1 if fail else 0)
