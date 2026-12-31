#!/usr/bin/env python3
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
"""d2_gate.py -- is this string written inside a Debug_Output region?

For each needle, git grep -F the PRODUCT sources (tests/ excluded) and compute
the enclosing #if stack at every hit, then report GATED (and by which arm) or
NO (and, if the hit is inside some other conditional, which one).

It answers which strings the harness depends on are written only under
`#if Debug_Output == 1`. Run it on any list of strings a consumer parses, and a
GATED verdict means that consumer breaks at Debug_Output 0 while the run itself
does everything right.

Header guards and #pragma lines are dropped from the stack -- they are not
conditional compilation in the sense being asked about -- and the report is
capped at 14 hits per needle, with the remainder counted.

usage: d2_gate.py <needles-file>

One needle per line; blank lines and lines beginning with '#' are ignored.
"""
import subprocess, sys, re, os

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
    sys.stderr.write('usage: d2_gate.py <needles-file>\n')
    sys.exit(2)

needles=[l.rstrip('\n') for l in open(sys.argv[1]) if l.strip() and not l.startswith('#')]
cache={}
def stack_at(path, lineno):
    if path not in cache:
        cache[path]=open(os.path.join(REPO,path),'rb').read().decode('latin-1').split('\n')
    lines=cache[path]; st=[]
    for i,l in enumerate(lines[:lineno-1],1):
        s=l.strip()
        if re.match(r'#\s*if',s): st.append((i,s))
        elif re.match(r'#\s*(else|elif)',s):
            if st: st[-1]=(st[-1][0], st[-1][1]+' /ELSE@%d'%i)
        elif re.match(r'#\s*endif',s):
            if st: st.pop()
    return st
for n in needles:
    print('=== '+n)
    r=subprocess.run(['git','-C',REPO,'grep','-n','-F','-e',n,'--','*.cpp','*.h','*.hpp','*.c',':!tests/'],capture_output=True)
    out=r.stdout.decode('latin-1').strip().split('\n') if r.stdout.strip() else []
    if not out: print('   NOT FOUND in product sources'); continue
    for h in out[:14]:
        p,ln,txt=h.split(':',2)
        st=[s for s in stack_at(p,int(ln)) if not re.search(r'#\s*ifndef\s+\w+_H|pragma',s[1])]
        dbg=[s for s in st if 'Debug_Output' in s[1]]
        verdict='GATED '+'; '.join('%s@%d'%(s[1],s[0]) for s in dbg) if dbg else ('NO' + (' (other: '+'; '.join('%s@%d'%(s[1],s[0]) for s in st)+')' if st else ''))
        print('   %s:%s | %s | %s'%(p,ln,txt.strip()[:110],verdict))
    if len(out)>14: print('   ... +%d more hits'%(len(out)-14))
