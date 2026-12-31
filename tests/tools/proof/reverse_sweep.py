#!/usr/bin/env python3
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
"""reverse_sweep.py -- does any consumer read a string only a debug region writes?

THE QUESTION, asked backward. d2_gate.py starts from a string the harness is
known to parse and asks whether it is gated. This asks the other direction:
take every string literal written inside a Debug_Output region (from the
census JSON) and every string literal in the consumers (the e2e scripts, the
tools, the conductor and the CLI), and find the overlaps. An overlap is a
consumer reading narration -- the failure where a Debug_Output 0 build did
everything right and the harness saw nothing.

THREE PASSES, each one a way the dependency can hide:
  A  a gated literal appears verbatim in a consumer file;
  B  a consumer literal is a SUBSTRING of a gated literal -- the consumer
     matches a prefix or a fragment;
  C  a consumer literal is a REGEX; its non-metacharacter fragments of eight
     characters or more are substrings of a gated literal. Pass C is not
     decoration: A and B alone miss a literal that its consumer spells with
     escapes.

Literals shorter than eight characters are ignored in every pass; below that
the false-positive rate makes the output unreadable.

usage: reverse_sweep.py <census.json>

The census JSON comes from:
    debug_output_census.py --json <census.json>
"""
import json, re, subprocess, os, sys

_HERE = os.path.dirname(os.path.abspath(__file__))
try:
    REPO = subprocess.check_output(
        ['git', '-C', _HERE, 'rev-parse', '--show-toplevel']).decode().strip()
except Exception:
    REPO = os.path.abspath(os.path.join(_HERE, os.pardir, os.pardir, os.pardir))

_args = sys.argv[1:]
if _args and _args[0] in ('-h', '--help'):
    sys.stdout.write(__doc__)
    sys.exit(0)
if len(_args) != 1:
    sys.stderr.write('usage: reverse_sweep.py <census.json>\n')
    sys.stderr.write('  make one with: debug_output_census.py --json <census.json>\n')
    sys.exit(2)

cen=json.load(open(_args[0]))
LIT=re.compile(r'"((?:[^"\\]|\\.)*)"')
gated={}   # literal -> [file:line]
for r in cen['regions']:
    for s in r['stmts']:
        for m in LIT.finditer(s['text']):
            t=m.group(1).replace('\\n','').replace('\\t','')
            if len(t.strip())>=8:
                gated.setdefault(t,[]).append('%s:%d'%(r['file'],s['line']))
files=subprocess.run(['git','-C',REPO,'ls-files','tests/e2e/*.sh','tests/e2e/*.py','tests/tools','pf_Conductor*.cpp','pf_Conductor*.h','pf_Cli.cpp'],capture_output=True,text=True).stdout.split()
files=[f for f in files if os.path.isfile(os.path.join(REPO,f))]
src={f:open(os.path.join(REPO,f),'rb').read().decode('latin-1') for f in files}
print('gated literals: %d ; consumer files: %d'%(len(gated),len(files)))
# PASS A
print('\n##### PASS A: gated literal found verbatim in a consumer file')
for g in sorted(gated):
    gs=g.strip()
    hits=[]
    for f,t in src.items():
        for i,l in enumerate(t.split('\n'),1):
            if gs in l: hits.append('%s:%d'%(f,i))
    if hits: print('A| %r writers=%s\n     consumers=%s'%(gs,gated[g][:4],hits[:12]))
# consumer literals
QL=re.compile(r'"((?:[^"\\]|\\.)*)"|\'([^\']*)\'')
cons={}
for f,t in src.items():
    for i,l in enumerate(t.split('\n'),1):
        if l.lstrip().startswith('#'): continue
        for m in QL.finditer(l):
            s=m.group(1) if m.group(1) is not None else m.group(2)
            if s and len(s)>=8: cons.setdefault(s,[]).append('%s:%d'%(f,i))
print('\n##### PASS B: consumer literal is a substring of a gated literal (consumer literals: %d)'%len(cons))
for c in sorted(cons):
    w=[(g,gated[g]) for g in gated if c in g]
    if w: print('B| %r consumers=%s\n     gated writers=%s'%(c,cons[c][:10],[x for g,ws in w for x in ws][:6]))
print('\n##### PASS C: regex-aware fragments of consumer literals (>=8 chars) as substrings of gated literals')
META=re.compile(r'\\\(|\\\)|\(\\d\+\)|\(\\S\+\)|\\d\+|\\S\+|\[[^\]]*\][*+]?|\.\*|\.\+|\(\?:|[()|^$*+?]')
seenC=set()
for c in sorted(cons):
    frags=[x.replace('\\.','.').replace('\\','') for x in META.split(c)]
    for fr in frags:
        fr2=fr.strip()
        if len(fr2)<8 or fr2==c.strip(): continue
        w=[x for g in gated if fr2 in g for x in gated[g]]
        if w and (fr2) not in seenC:
            seenC.add(fr2)
            print('C| frag %r of %r consumers=%s\n     gated writers=%s'%(fr2,c[:70],cons[c][:6],w[:6]))
