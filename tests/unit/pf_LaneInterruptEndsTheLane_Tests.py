#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_LaneInterruptEndsTheLane_Tests.py -- an interrupt or a termination ends a lane runner: no runner under tests/e2e
# traps INT or TERM with a handler that only tears down and returns into the script (whose later steps would then
# start what the teardown stopped); each such trap exits after its teardown.
#   pf_LaneInterruptEndsTheLane_Tests.py <tree>

import glob
import re
import sys

tree = sys.argv[1]
bad = []
seen = 0
for path in sorted(glob.glob(tree + "/tests/e2e/*.sh") + glob.glob(tree + "/tests/e2e/*/*.sh")):
    for n, line in enumerate(open(path, encoding="utf-8", errors="replace"), 1):
        m = re.match(r"\s*trap\s+('([^']*)'|\"([^\"]*)\"|(\S+))\s+(.*)$", line)
        if not m:
            continue
        handler = m.group(2) or m.group(3) or m.group(4) or ""
        signals = m.group(5).split("#")[0].split()
        if not ({"INT", "TERM", "SIGINT", "SIGTERM"} & set(signals)) or handler == "-":
            continue
        seen += 1
        if "exit" not in handler:
            bad.append("%s:%d: %s" % (path[len(tree) + 1:], n, line.strip()))
print("traps of INT or TERM read: %d" % seen)
for b in bad:
    print("FAIL  returns into the script: " + b)
print("PASS" if not bad else "FAIL (%d)" % len(bad))
sys.exit(1 if bad else 0)
