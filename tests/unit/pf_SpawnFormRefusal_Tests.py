#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_SpawnFormRefusal_Tests.py -- the submission path refuses a spawn placement by saying what it is and what it needs:
# pf_App's dry run on the radio station's spawn form (every service placed by spawn) exits non-zero, names the spawn
# placement and the deployment that starts its services, and names no placement query.
#   pf_SpawnFormRefusal_Tests.py <pf_App> <tree>

import subprocess
import sys

app, tree = sys.argv[1], sys.argv[2]
p = subprocess.run([app, "--problem", tree + "/examples/radio_station/radio_spawn.problem.json",
                    "--source-root", tree + "/examples/radio_station", "--dry-run"],
                   capture_output=True, text=True, timeout=120)
out = p.stdout + p.stderr
lines = [l for l in out.splitlines() if "spawn" in l or "placement" in l]
print("exit %d" % p.returncode)
for l in lines[:6]:
    print("  " + l[:300])
fail = 0
for ok, what in [(p.returncode != 0, "the spawn form is refused by the submission path"),
                 ("has a spawn placement" in out, "the refusal names the spawn placement"),
                 ("pf deploy start" in out, "the refusal names the deployment that starts the services"),
                 ("placement query type" not in out, "the refusal names no placement query")]:
    print(("ok    " if ok else "FAIL  ") + what)
    fail += 0 if ok else 1
sys.exit(1 if fail else 0)
