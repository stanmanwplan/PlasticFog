#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_DeadlinePagesSayLocalReserve_Tests.py -- the deadline header and the pages describe each master's waits for its
# children as budgets on its own local campaign clock, with one local reserve per level, and promise no absolute order of
# a parent's and a child's deadlines: an arrival delay, unequal holds or a shorter parent limit can make the parent
# expire first (the characterization pf_DeadlineOriginsAreLocal measures it). Each text is read with its comment markers
# and line breaks removed, so a sentence wrapped across lines reads as one.
#   pf_DeadlinePagesSayLocalReserve_Tests.py <source root>

import pathlib as pf_pathlib
import re as pf_re
import sys as pf_sys

# (file, sentence the text must no longer hold): each promised a child's wait ends before its parent's
pf_Withdrawn = [
    ("pf_ReplyDeadline.h", "A MASTER'S WAIT FOR A CHILD NEVER OUTLIVES THE APPLICATION'S WAIT FOR THE CAMPAIGN"),
    ("pf_ReplyDeadline.h", "ends at least one margin before the wait for it at depth d-1"),
    ("pf_ReplyDeadline.h", "so a mid's waits end one margin before its parent's wait for it"),
    ("pf_ReplyDeadline.h", "so the parent never gives up before the child's own budget is spent"),
    ("docs/design/rider_timeouts.md", "one margin before the wait for it at depth d-1"),
    ("docs/design/mid_node_runtime.md", "one root margin earlier"),
    ("docs/configuration/oracle_and_engines.md", "Every wait for a child ends one margin of max(W/10, 5) seconds before the wait for it one level up"),
]
# (file, sentence the text must hold): the local reserve and what it does not establish
pf_Stated = [
    ("pf_ReplyDeadline.h", "these are local reserves, not an absolute ordering of parent and child deadlines"),
    ("pf_ReplyDeadline.h", "No raw-clock epoch is transferred or compared between hosts"),
    ("docs/design/rider_timeouts.md", "One extra margin at each level is a local reserve. It does not guarantee that a child finishes before its parent"),
    ("docs/design/mid_node_runtime.md", "a delayed mid can expire after its parent"),
    ("docs/configuration/oracle_and_engines.md", "these reserves do not guarantee an absolute parent/child deadline order"),
    ("pf_RmpService_Solver_Manager.cpp", "does not establish an absolute ordering of their deadlines"),
]


def pf_text(pf_root, pf_name):
    pf_raw = (pf_root / pf_name).read_text(encoding="utf-8")
    pf_raw = pf_re.sub(r"(?m)^\s*(?:/\*\*|\*/|\*|//+)\s?", " ", pf_raw)
    return " ".join(pf_raw.split())


def pf_main():
    pf_root = pf_pathlib.Path(pf_sys.argv[1])
    pf_texts = {}
    pf_failures = 0
    for pf_name, pf_sentence in pf_Withdrawn:
        pf_body = pf_texts.setdefault(pf_name, pf_text(pf_root, pf_name))
        pf_held = pf_sentence in pf_body
        print("withdrawn=%d %s :: %s" % (int(not pf_held), pf_name, pf_sentence[:70]))
        pf_failures += int(pf_held)
    for pf_name, pf_sentence in pf_Stated:
        pf_body = pf_texts.setdefault(pf_name, pf_text(pf_root, pf_name))
        pf_held = pf_sentence in pf_body
        print("stated=%d %s :: %s" % (int(pf_held), pf_name, pf_sentence[:70]))
        pf_failures += int(not pf_held)
    print("failures=%d" % pf_failures)
    return 0 if pf_failures == 0 else 1


if __name__ == "__main__":
    try:
        pf_sys.exit(pf_main())
    except (OSError, IndexError) as pf_error:
        print(str(pf_error), file=pf_sys.stderr)
        pf_sys.exit(1)
