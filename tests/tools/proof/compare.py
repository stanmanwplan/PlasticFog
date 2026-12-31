#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************

"""compare.py -- the 292-pair byte comparison between two captured lane sets.

WHAT IT PROVES. Two runs of the same 24 lanes, taken by capture_all.sh, decided
exactly the same things. For each lane directory present in the reference set,
thirteen files are compared byte for byte (three, for the pf001/pf002
scenarios, which have no retained workdir). A pair that differs is printed with
both sides truncated at 600 bytes, so a difference is diagnosable from the
output alone without going back to the capture.

THE REGISTRATION LINES ARE A FILE. The capture writes each run's
`registered (N total)` lines into registered_lines.txt, so they are an
ordinary compared file and lane.log is not read by anything: the tool never
opens a run's whole lane.log. Those lines are the registration ack, a product
record, and the one thing a Debug_Output 0 build can get wrong.
output_pf_count.txt is compared beside them: the debug-output census is a
constant 0, so it is an invariant rather than a measurement.


A LEGACY REFERENCE is one taken without the two files: it has neither
of them, and there is nothing to compare them against. The tool compares the
files both sides have, reports `pairs=224 (legacy reference: ...)`, and says so
rather than silently proving less than the header claims.

THE EXIT CODE IS THE VERDICT. A tool that prints its
results and exits 0 for all of them would let a caller that
trusts `$?` -- a lane script, a ctest entry, a report's `echo "exit=$?"` --
read a defective sweep as a proof. It exits:

  0  every compared pair identical, both sides the same lanes, modern shape
  1  a differing pair, OR a lane directory absent on either side, OR a lane
     whose CANDIDATE side has fewer compared files than the reference (a
     truncated capture), OR a legacy reference without --allow-legacy
  2  an argument that is not a directory

A SHORT LANE AND A MISSING LANE ARE NAMED on their own lines, because the
count line alone cannot tell a capture that disagreed from a capture that is
never taken. --allow-legacy tolerates the legacy SHAPE and nothing else: a
legacy reference with a differing pair still exits 1.

THE NORMALIZATIONS, and why they are off by default. `--normalize-legacy`
replaces two tokens of the pricing-overlap verdict line on both sides before
comparing: the block pair (`blocks 0 and 1`) and the measured overlap
(`sharing 2277 us`). A verdict line that narrates the race it measured differs
between two correct runs; a line that carries only what the assertion decided
does not, and its raw bytes are compared.

So the default is raw. `--normalize-legacy` is for comparing against a capture
whose verdict line still narrates the race. Using it against a modern capture
pair is not wrong, only weaker: it would hide a real regression in exactly
those two tokens.

usage: compare.py [--normalize-legacy] [--allow-legacy] <reference-dir> <candidate-dir>
"""
import argparse
import os
import re
import sys

NORM = re.compile(rb'sharing [0-9]+ us')
NORM2 = re.compile(rb'blocks [0-9]+ and [0-9]+')

LANE_FILES = ['lane_rc.txt', 'verdict_lines.txt', 'registered_lines.txt',
              'd7_stamp.txt', 'd7_ledger.txt',
              'd7_rider_timeout.txt', 'd7_code_count.txt', 'd7_envelope.txt',
              'd7_verdicts.txt', 'd7_empty_notice.txt', 'd7_p2_failure.txt',
              'd7_invalid_result.txt', 'output_pf_count.txt']

# The registration-lines and Output_Pf files. A reference that has neither is a legacy capture.
LEGACY_MISSING_FILES = ('registered_lines.txt', 'output_pf_count.txt')


def main():
    ap = argparse.ArgumentParser(
        prog='compare.py',
        description='compare two captured lane sets file by file: 292 pairs '
                    '(22 engine lanes x 13 files, 2 scenarios x 3). A '
                    'legacy reference, one taken without the two files '
                    'registered_lines.txt and output_pf_count.txt, is '
                    'compared on the 224 pairs both sides have and the count '
                    'line says so. Exit 0 means every pair was identical and '
                    'both sides carried the same lanes; exit 1 means a '
                    'differing pair, a lane directory absent on either side, '
                    'a lane whose candidate side has fewer compared files '
                    'than the reference, or a legacy reference without '
                    '--allow-legacy; exit 2 means an argument was not a '
                    'directory.')
    ap.add_argument('--normalize-legacy', action='store_true',
                    help="apply the two normalizations of the "
                         "pricing-overlap verdict line, its block pair and its "
                         "measured overlap, before comparing (off by default; "
                         "see the module docstring)")
    ap.add_argument('--allow-legacy', action='store_true',
                    help='tolerate a legacy reference, one taken without the '
                         'two files (exit 0 on '
                         'the reduced pair set instead of 1); it tolerates the '
                         'legacy SHAPE only, never a differing pair')
    ap.add_argument('--pairs', type=int, default=292,
                    help='the number of extraction pairs the proof compares '
                         '(292: 22 engine lanes x 13 files + 2 scenarios x 3); '
                         'any other count is a failed proof')
    ap.add_argument('reference', help='the reference capture directory')
    ap.add_argument('candidate', help='the capture directory under test')
    args = ap.parse_args()

    BEFORE = args.reference
    AFTER = args.candidate

    if args.normalize_legacy:
        def norm(b):
            return NORM2.sub(b'blocks N and M', NORM.sub(b'sharing N us', b))
    else:
        def norm(b):
            return b

    for d in (BEFORE, AFTER):
        if not os.path.isdir(d):
            sys.stderr.write('compare.py: not a directory: %s\n' % d)
            return 2

    def lane_dirs(root):
        return set(d for d in os.listdir(root)
                   if os.path.isdir(os.path.join(root, d)))

    before_lanes = lane_dirs(BEFORE)
    after_lanes = lane_dirs(AFTER)

    # a capture that recorded an error of its own (no workdir, an envelope it could not read) proves nothing,
    # whatever its other files say
    capture_errors = sorted("%s/%s" % (os.path.basename(root), lane)
                            for root in (BEFORE, AFTER) for lane in lane_dirs(root)
                            if os.path.exists(os.path.join(root, lane, 'ERROR.txt')))
    pairs = 0
    differing = []
    missing_lanes = []
    extra_lanes = sorted(after_lanes - before_lanes)
    short_lanes = []
    modern_reference = False
    for lane in sorted(before_lanes):
        bdir = os.path.join(BEFORE, lane)
        adir = os.path.join(AFTER, lane)
        if not os.path.isdir(adir):
            missing_lanes.append(lane)
            differing.append((lane, '<MISSING AFTER DIR>', b'', b''))
            continue
        here = 0
        absent = 0
        for f in LANE_FILES:
            bp = os.path.join(bdir, f)
            ap_ = os.path.join(adir, f)
            if not os.path.exists(bp):
                # a file the candidate captured and the reference did not is not left out of the proof
                if os.path.exists(os.path.join(adir, f)):
                    pairs += 1
                    differing.append((lane, f, b'<MISSING>', norm(open(os.path.join(adir, f), 'rb').read())))
                continue
            if f in LEGACY_MISSING_FILES:
                modern_reference = True
            pairs += 1
            here += 1
            bb = norm(open(bp, 'rb').read())
            if os.path.exists(ap_):
                aa = norm(open(ap_, 'rb').read())
            else:
                aa = b'<MISSING>'
                absent += 1
            if bb != aa:
                differing.append((lane, f, bb, aa))
        if absent:
            short_lanes.append((lane, here - absent, here))

    legacy = '' if modern_reference else \
        ' (legacy reference: registered_lines/output_pf_count absent)'
    print("pairs=%d%s differing=%d" % (pairs, legacy, len(differing)))
    for lane, compared, expected in short_lanes:
        print("SHORT LANE: %s -- the candidate carries %d of the reference's "
              "%d compared files" % (lane, compared, expected))
    for lane in missing_lanes:
        print("MISSING LANE: %s -- no such directory on the candidate side"
              % lane)
    for lane in extra_lanes:
        print("EXTRA LANE: %s -- present on the candidate side and not in the "
              "reference" % lane)
    for lane, f, bb, aa in differing:
        print("DIFFERS: %s/%s" % (lane, f))
        print("  BEFORE: %r" % bb[:600])
        print("  AFTER : %r" % aa[:600])

    # The legacy SHAPE is the only thing --allow-legacy forgives; a differing
    # pair inside a legacy comparison still fails.
    if not modern_reference and not args.allow_legacy:
        print("compare.py: legacy reference and no --allow-legacy; the two "
              "files registered_lines.txt and output_pf_count.txt were not "
              "compared")
        return 1
    for name in capture_errors:
        print("CAPTURE ERROR: %s -- ERROR.txt" % name)
    if differing or missing_lanes or extra_lanes or short_lanes or capture_errors:
        return 1
    # the proof is the whole set: a capture that compares fewer (or more) pairs than the proof's own count proves
    # nothing about the lanes it left out
    if pairs != args.pairs:
        print("compare.py: %d pair(s) compared, the proof is %d" % (pairs, args.pairs))
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
