#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_DeepGateSumsChildFloorsExactly_Tests.py -- the deep gate sums a resource master's children's floors as the master
# does, exactly and at or below: tests/fixtures/bh2/cancelling-floors has three leaves whose floors over their column
# bounds are 1e16, -1 and -1e16, read in that order, and a root whose pf_theta >= 0 stands above their sum, -1. The deep
# gate refuses the root's floor (zimpl.theta_floor_unproven) and names -1 as the floor to write; a sum rounded at each
# step reads 0 and admits it. The dry run runs in a scratch directory, where it writes its graph files.
#   pf_DeepGateSumsChildFloorsExactly_Tests.py <pf_App> <tree>

import os
import shutil
import subprocess
import sys
import tempfile

app, tree = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
fixture = os.path.join(tree, "tests", "fixtures", "bh2", "cancelling-floors")
work = tempfile.mkdtemp(prefix="pf_cancelling_floors_")
try:
    for name in os.listdir(fixture):
        shutil.copy(os.path.join(fixture, name), work)
    p = subprocess.run([app, "--problem", os.path.join(work, "definition.problem.json"), "--source-root", work,
                        "--dry-run", "--deep"], cwd=work, capture_output=True, text=True, timeout=300)
finally:
    shutil.rmtree(work, ignore_errors=True)
out = p.stdout + p.stderr
print("exit %d" % p.returncode)
for line in out.splitlines():
    if "theta_floor" in line:
        print("  " + line[:400])
fail = 0
for ok, what in [(p.returncode != 0, "the deep gate refuses the document (a non-zero exit)"),
                 ("zimpl.theta_floor_unproven" in out, "it refuses the root's floor: zimpl.theta_floor_unproven"),
                 ("the floor the children's objectives and column bounds prove is -1." in out,
                  "the floor the children prove is -1, their exact sum"),
                 ("the lower bound -1 " in out, "and the floor to write is -1")]:
    print(("ok    " if ok else "FAIL  ") + what)
    fail += 0 if ok else 1
sys.exit(1 if fail else 0)
