#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************

"""reference_fields.py -- a stored proof reference carries the envelope fields the lane capture writes.

THE PROBLEM THIS EXISTS FOR. capture_lane.sh reduces a lane's result envelope to one line, d7_envelope.txt: the
(code, scope) pairs, the status, the document's proof word, the objective and the bound. A stored reference holds that
line as the capture writes it at the commit the reference is taken at. Where the capture's extraction gains a field
and the reference keeps the line it had, every lane with an envelope differs from the reference in that file, the
292-pair comparison cannot read identical, and a change that moves what the system decides hides among differences
that every capture shows. This check is red from the moment the two part.

WHAT IT CHECKS. It reads the capture's own extraction out of capture_lane.sh (the `python3 -c` program that writes
d7_envelope.txt; no copy of it lives here), runs it on a document that carries every field, and counts the fields of
the line it prints: the leading JSON list of pairs, then each word after it. Then it reads every lane's d7_envelope.txt
in the reference and requires each to be one line with that many fields. An empty file is a run that started no
application (a lane that only validates its documents), for which the capture records no envelope: it carries no
fields, and it is named, not failed.

No binaries and no constellation, so it takes the fast tool tests' labels and runs as ctest
pf_ProofReferenceCarriesWhatTheCaptureWrites, beside pf_ProofLanesParity.

usage: reference_fields.py [<reference-dir> ...]

Each <reference-dir> is one stored reference (a directory of lane directories); with none, every directory under
tests/fixtures/proof_reference/. Exit 0: every envelope file carries the capture's fields; 1: one does not, a reference
holds no envelope file, or the capture's extraction cannot be read or run; 2: an argument that is not a directory.
"""
import json
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
REPO_ROOT = os.path.abspath(os.path.join(HERE, '..', '..', '..'))
CAPTURE = os.path.join(HERE, 'capture_lane.sh')
REFERENCES = os.path.join(REPO_ROOT, 'tests', 'fixtures', 'proof_reference')

# The capture's extraction: the one `python3 -c "<program>"` that reads the run's results document and writes
# d7_envelope.txt. The program holds no double quote, so the quoted text is the whole program.
EXTRACTION = re.compile(r'python3 -c "([^"]+)" "\$W/app/results\.json" > "\$OUT/d7_envelope\.txt"')

# A document that carries every field the envelope can hold: a service error, the status, the proof word, the
# objective and the bound.
FULL_DOCUMENT = {
    'proofStatus': 'proven',
    'overall': {
        'status': 'optimal',
        'serviceErrors': [{'code': 'solver.invalid_result', 'scope': 'subproblem:10058'}],
        'objectiveValue': 40.0,
        'bestBound': 40.0,
    },
}


def fields(line):
    """The fields of one envelope line: the leading JSON list of (code, scope) pairs, then each word after it; None
    where the line does not open with a JSON list."""
    try:
        pairs, end = json.JSONDecoder().raw_decode(line)
    except ValueError:
        return None
    if not isinstance(pairs, list):
        return None
    return [pairs] + line[end:].split()


def capture_fields():
    """The number of fields the capture's own extraction writes for a document that carries them all, or an error."""
    try:
        text = open(CAPTURE, encoding='utf-8').read()
    except OSError as e:
        return None, 'cannot read %s: %s' % (CAPTURE, e)
    found = EXTRACTION.findall(text)
    if len(found) != 1:
        return None, ('%s holds %d envelope extraction(s) of the form python3 -c "..." "$W/app/results.json" > '
                      '"$OUT/d7_envelope.txt"; this check reads exactly one' % (CAPTURE, len(found)))
    with tempfile.TemporaryDirectory() as tmp:
        doc = os.path.join(tmp, 'results.json')
        with open(doc, 'w', encoding='utf-8') as f:
            json.dump(FULL_DOCUMENT, f)
        run = subprocess.run([sys.executable, '-c', found[0], doc], capture_output=True, text=True)
    if run.returncode != 0:
        return None, 'the capture\'s extraction exits %d on a full document: %s' % (run.returncode, run.stderr.strip())
    lines = run.stdout.splitlines()
    got = fields(lines[0]) if len(lines) == 1 else None
    if got is None:
        return None, 'the capture\'s extraction prints %r, not one envelope line' % run.stdout
    return len(got), lines[0]


def main(argv):
    if argv and argv[0] in ('-h', '--help'):
        print(__doc__.split('usage: ', 1)[1].strip())
        return 0
    if argv:
        refs = argv
    else:
        refs = sorted(os.path.join(REFERENCES, d) for d in os.listdir(REFERENCES)
                      if os.path.isdir(os.path.join(REFERENCES, d)))
    for r in refs:
        if not os.path.isdir(r):
            sys.stderr.write('reference_fields.py: not a directory: %s\n' % r)
            return 2
    want, line = capture_fields()
    if want is None:
        print('FAIL  %s' % line)
        return 1
    print('      the capture writes %d field(s): %s' % (want, line))
    failed = 0
    for r in refs:
        name = os.path.relpath(r, REPO_ROOT)
        files = sorted(os.path.join(r, d, 'd7_envelope.txt') for d in os.listdir(r)
                       if os.path.isfile(os.path.join(r, d, 'd7_envelope.txt')))
        if not files:
            print('FAIL  %s: no lane holds a d7_envelope.txt' % name)
            failed += 1
            continue
        short, empty, carried = [], [], 0
        for p in files:
            lane = os.path.basename(os.path.dirname(p))
            body = open(p, encoding='utf-8').read()
            if body == '':
                empty.append(lane)
                continue
            lines = body.splitlines()
            got = fields(lines[0]) if len(lines) == 1 and body.endswith('\n') else None
            if got is None or len(got) != want:
                short.append((lane, 'not one envelope line' if got is None else '%d field(s)' % len(got), body))
            else:
                carried += 1
        for lane, what, body in short:
            print('FAIL  %s/%s/d7_envelope.txt: %s, the capture writes %d: %r' % (name, lane, what, want, body[:200]))
        failed += len(short)
        print('%s  %s: %d of %d envelope file(s) carry the capture\'s %d field(s)%s' % (
            'PASS' if not short else 'FAIL', name, carried, len(files) - len(empty), want,
            '; %d lane(s) started no application and carry none (%s)' % (len(empty), ', '.join(empty)) if empty else ''))
    if failed:
        print('proof reference fields: %d envelope file(s) do not carry what the capture writes' % failed)
        return 1
    print('proof reference fields: all checks passed')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
