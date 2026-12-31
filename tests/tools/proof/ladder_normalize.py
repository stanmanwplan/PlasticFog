#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************

"""ladder_normalize.py -- drop wall_s from a ladder record file.

The ladder (tests/tools/bhs/run_ladder.sh) writes one JSON object per
configuration to tests/fixtures/bhs/RESULTS.jsonl. Every field in it is an
outcome -- the ladder's word, the envelope status, the run's objective beside
its hand and whole-model values, the results document's word of proof and its
contract, the refusal codes, the leak verdict, the notes -- except `wall_s`,
which is how long that configuration happened to take. Two identical runs
differ in `wall_s` and in nothing else, so this script drops it, sorts the
keys, and writes one line for each record line it reads. It checks no count of
rows; ladder_check.sh compares the counts and the lines.

Reads one .jsonl path, writes the normalized lines to stdout. Blank lines are
skipped. The input is not modified; ladder_check.sh is what runs the ladder and
restores the tracked record afterward.

usage: ladder_normalize.py <RESULTS.jsonl>
"""
import json
import sys


def main():
    args = sys.argv[1:]
    if args and args[0] in ('-h', '--help'):
        sys.stdout.write(__doc__)
        return 0
    if len(args) != 1:
        sys.stderr.write('usage: ladder_normalize.py <RESULTS.jsonl>\n')
        return 2
    for line in open(args[0]):
        line = line.strip()
        if not line:
            continue
        d = json.loads(line)
        d.pop('wall_s', None)
        print(json.dumps(d, sort_keys=True))
    return 0


if __name__ == '__main__':
    sys.exit(main())
