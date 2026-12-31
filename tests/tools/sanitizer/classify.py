#!/usr/bin/env python3
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# classify.py -- one pass over every stream and log; every sanitizer report
# becomes (kind, where), where "where" is the top frame in this tree.
#
# The signature parser. Its tree root is $PF_REPO_ROOT if set, else the
# checkout this file is in, never a machine path.
#
# What a report is:
#   ASan    ERROR: AddressSanitizer: ... up to SUMMARY: AddressSanitizer
#   LSan    each "Direct/Indirect leak of N byte(s)" block of an
#           ERROR: LeakSanitizer: report
#   UBSan   one "<file>:<line>:<col>: runtime error: ..." line and its stack
#   TSan    WARNING: ThreadSanitizer: ... up to SUMMARY: ThreadSanitizer
# ctest's "NN: " line prefixes are stripped first, so a -V log parses the same
# as the stream it quotes.
#
# "Top frame in this tree" skips build-asan/, build-tsan/ and the staged copies
# under tests/e2e/.runs/. For TSan it is taken from the racing (access) stacks
# only, never from a thread-creation stack; for a leak, from the allocation
# stack. A report with no in-tree frame falls back to generated code, then to
# the first non-sanitizer vendor frame.
#
# Usage (normally through classify.sh):
#   classify.py <file-or-dir>...    prints TSV: kind, class, function, frame,
#                                   count, files -- one line per (kind, where)

import collections
import os
import re
import subprocess
import sys


def _tree_root():
    root = os.environ.get('PF_REPO_ROOT')
    if not root:
        here = os.path.dirname(os.path.abspath(__file__))
        try:
            root = subprocess.check_output(
                ['git', '-C', here, 'rev-parse', '--show-toplevel'],
                stderr=subprocess.DEVNULL, text=True).strip()
        except (OSError, subprocess.CalledProcessError):
            root = os.path.abspath(os.path.join(here, '..', '..', '..'))
    return root.rstrip('/') + '/'


TREE = _tree_root()
PFX = re.compile(r'^\d+: ')
FRAME = re.compile(r'^\s*#(\d+) 0x[0-9a-f]+ in (.*?) (/\S+|\.\./\S+|\(\S+)')
FRAME_T = re.compile(r'^\s*#(\d+) (.*?) (/\S+|\.\./\S+|\(\S+|<null>)')
STREAM_SUFFIXES = ('.err', '.log', '.out', '.txt')


def intree(path):
    return (path.startswith(TREE) and '/build-asan/' not in path
            and '/build-tsan/' not in path and '/tests/e2e/.runs/' not in path)


def gen(path):
    return '/opendds_generated/' in path


def frames(lines):
    out = []
    for l in lines:
        m = FRAME.match(l) or FRAME_T.match(l)
        if m:
            out.append((m.group(2).strip(), m.group(3)))
    return out


def top(fr):
    for fn, p in fr:
        if intree(p):
            return ('tree', fn, p.replace(TREE, ''))
    for fn, p in fr:
        if gen(p):
            return ('generated', fn, re.sub(r'.*/opendds_generated/', 'opendds_generated/', p))
    for fn, p in fr:
        if 'libsanitizer' not in p and 'libasan' not in p and 'libtsan' not in p:
            return ('vendor', fn, p)
    return ('vendor', fr[0][0], fr[0][1]) if fr else ('vendor', '?', '?')


def short(fn):
    fn = re.sub(r'\(.*', '', fn)
    return fn[-90:]


def parse(path):
    try:
        raw = open(path, errors='replace').read().splitlines()
    except Exception:
        return []
    L = [PFX.sub('', x) for x in raw]
    reps = []
    i = 0
    n = len(L)
    while i < n:
        l = L[i]
        if 'WARNING: ThreadSanitizer:' in l:
            kind = 'TSan ' + re.sub(r'\s*\(pid=.*', '', l.split('WARNING: ThreadSanitizer: ')[1])
            j = i + 1
            blk = []
            while j < n and not L[j].startswith('SUMMARY: ThreadSanitizer'):
                blk.append(L[j])
                j += 1
            acc, loc, cre = [], [], []
            mode = 'acc'
            for b in blk:
                s = b.strip()
                if re.match(r'Thread T\d+ .*created by', s) or s.startswith('Thread T') and 'created' in s:
                    mode = 'cre'
                elif s.startswith('Location is'):
                    mode = 'loc'
                elif re.match(r'(Write|Read|Previous|Atomic|Mutex|Cycle)', s):
                    mode = 'acc'
                (acc if mode == 'acc' else loc if mode == 'loc' else cre).append(b)
            t = top(frames(acc))
            if t[0] == 'vendor':
                lt = top(frames(loc))
                if lt[0] != 'vendor':
                    t = ('tree-location-only', lt[1], lt[2])
            reps.append(dict(kind=kind, where=t, file=path, line=i + 1,
                             text='\n'.join([l] + blk + [L[j] if j < n else ''])))
            i = j + 1
            continue
        if 'ERROR: AddressSanitizer:' in l:
            kind = 'ASan ' + l.split('ERROR: AddressSanitizer: ')[1].split(' on ')[0].split(' (')[0].strip()
            j = i + 1
            blk = []
            while j < n and not L[j].startswith('SUMMARY: AddressSanitizer'):
                blk.append(L[j])
                j += 1
            first = []
            for b in blk:
                if b.strip() == '' and first:
                    break
                first.append(b)
            t = top(frames(first))
            if t[0] == 'vendor':
                t2 = top(frames(blk))
                if t2[0] != 'vendor':
                    t = ('tree-alloc/free-only', t2[1], t2[2])
            reps.append(dict(kind=kind, where=t, file=path, line=i + 1,
                             text='\n'.join([l] + blk + [L[j] if j < n else ''])))
            i = j + 1
            continue
        if 'ERROR: LeakSanitizer:' in l:
            j = i + 1
            while j < n and not L[j].startswith('SUMMARY: AddressSanitizer'):
                m = re.match(r'(Direct|Indirect) leak of (\d+) byte', L[j])
                if m:
                    k = j + 1
                    blk = []
                    while k < n and L[k].strip() != '':
                        blk.append(L[k])
                        k += 1
                    t = top(frames(blk))
                    reps.append(dict(kind='LSan %s leak' % m.group(1).lower(), where=t, file=path,
                                     line=j + 1, bytes=int(m.group(2)), text='\n'.join([L[j]] + blk)))
                    j = k
                j += 1
            i = j + 1
            continue
        m = re.match(r'^(\S+?):(\d+):(\d+): runtime error: (.*)', l)
        if m:
            p = m.group(1)
            msg = re.sub(r'0x[0-9a-f]+', 'ADDR', m.group(4))
            msg = re.sub(r'-?\d+', 'N', msg)[:110]
            j = i + 1
            blk = []
            while j < n and re.match(r'^\s*#\d', L[j]):
                blk.append(L[j])
                j += 1
            if intree(p):
                t = ('tree', '', p.replace(TREE, '') + ':' + m.group(2))
            elif gen(p):
                t = ('generated', '', re.sub(r'.*/opendds_generated/', 'opendds_generated/', p) + ':' + m.group(2))
            else:
                t2 = top(frames(blk))
                t = ('vendor' if t2[0] == 'vendor' else 'tree-caller', t2[1], p + ':' + m.group(2) + ' <- ' + t2[2])
            reps.append(dict(kind='UBSan ' + msg, where=t, file=path, line=i + 1, text='\n'.join([l] + blk)))
            i = j
            continue
        i += 1
    return reps


def walk(roots):
    for r in roots:
        if os.path.isfile(r):
            yield r
            continue
        for d, _, fs in os.walk(r):
            for f in sorted(fs):
                if f.endswith(STREAM_SUFFIXES):
                    yield os.path.join(d, f)


def collect(roots):
    allr = []
    for f in walk(roots):
        allr += parse(f)
    return allr


if __name__ == '__main__':
    g = collections.OrderedDict()
    for r in collect(sys.argv[1:]):
        w = r['where']
        key = (r['kind'], w[0], short(w[1]), w[2])
        g.setdefault(key, collections.Counter())[r['file']] += 1
    for key, c in sorted(g.items(), key=lambda kv: -sum(kv[1].values())):
        print('\t'.join([key[0], key[1], key[2], key[3], str(sum(c.values())), str(len(c))]))
