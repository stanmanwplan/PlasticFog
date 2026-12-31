#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_DeepGateAdmitsAMasterColumn_Tests.py -- the deep gate reads a child's columns as its master does: the radio station
# with a crew column bounded 1 to 3 that appears in the station's row only (the master's own column, declared by the
# studio's model in none of its rows) passes the deep gate, with the advisory that the column is the master's, and no
# refusal of the studio's model at the origin. The advisory's sentence is the one the child's model bears out: the
# studio's compiled model declares the column too, in none of its rows, and its value there is not the answer's; it
# never says the child does not see the column.
#   pf_DeepGateAdmitsAMasterColumn_Tests.py <pf_App> <tree>

import subprocess
import sys

app, tree = sys.argv[1], sys.argv[2]
p = subprocess.run([app, "--problem", tree + "/tests/fixtures/radio_crew/radio_crew.problem.json",
                    "--source-root", tree + "/tests/fixtures/radio_crew", "--dry-run", "--deep"],
                   capture_output=True, text=True, timeout=300)
out = p.stdout + p.stderr
print("exit %d" % p.returncode)
for line in out.splitlines():
    if "stub_origin_infeasible" in line or "column_unblocked" in line:
        print("  " + line[:300])
fail = 0
for ok, what in [(p.returncode == 0, "the deep gate passes the model (exit 0)"),
                 ("stub_origin_infeasible" not in out, "no studio's model is refused at the origin"),
                 ("column_unblocked" in out, "the advisory names the crew column as the master's own"),
                 ("compiled model declares it too, in none of its rows" in out,
                  "the advisory says the child's compiled model declares the column, in none of its rows"),
                 ("the value the child gives it is not the one the answer takes" in out,
                  "the advisory says the child's value of it is not the answer's"),
                 ("never sees it" not in out, "the advisory does not say the child never sees the column")]:
    print(("ok    " if ok else "FAIL  ") + what)
    fail += 0 if ok else 1
sys.exit(1 if fail else 0)
