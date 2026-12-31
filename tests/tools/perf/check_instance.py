#!/usr/bin/env python3
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
"""check_instance.py -- an instance directory against its manifest row.

A manifest row's tenth column lists every file of its instance as
<path>:<sha256>. gen_perf.py --from-manifest regenerates an instance and
refuses one whose bytes miss those digests; this is the same refusal for an
instance that is KEPT as files (perf_run.sh --instance DIR: an instance this
tree's generator does not make). Every listed file must be there with its
digest; a file the row does not list is named but does not fail the check.

usage: check_instance.py <manifest> <row> <instance dir>
exit:  0 every listed file matched; 1 a miss (each named); 2 usage, or no such row
"""
import hashlib
import os
import sys


def main(argv):
    if len(argv) != 4:
        sys.stderr.write(__doc__)
        return 2
    manifest, row, directory = argv[1], argv[2], argv[3]
    listed = None
    with open(manifest, encoding="utf-8") as handle:
        for line in handle:
            if line.startswith("#"):
                continue
            columns = line.rstrip("\n").split("\t")
            if columns and columns[0] == row and len(columns) >= 10:
                listed = columns[9]
                break
    if listed is None:
        print("check_instance.py: no row %s in %s" % (row, manifest))
        return 2
    want = {}
    for token in listed.split():
        path, digest = token.rsplit(":", 1)
        want[path] = digest
    have = {}
    for parent, _, names in os.walk(directory):
        for name in names:
            full = os.path.join(parent, name)
            with open(full, "rb") as handle:
                have[os.path.relpath(full, directory)] = hashlib.sha256(handle.read()).hexdigest()
    bad = sorted(path for path in want if path in have and have[path] != want[path])
    missing = sorted(path for path in want if path not in have)
    extra = sorted(path for path in have if path not in want)
    for path in bad:
        print("DIGEST MISS (kept instance): %s:%s, the row lists %s" % (path, have[path], want[path]))
    for path in missing:
        print("MISSING (kept instance): %s" % path)
    print("instance %s at %s: %d listed, %d matched, %d differ, %d missing, %d not listed%s" % (
        row, directory, len(want), len(want) - len(bad) - len(missing), len(bad), len(missing), len(extra),
        (" (" + ", ".join(extra[:6]) + ")") if extra else ""))
    return 1 if bad or missing else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
