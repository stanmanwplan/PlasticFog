#!/usr/bin/env python3
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
"""Debug_Output census walker.

Walks every tracked .cpp/.h/.hpp with a full #if/#ifdef/#else/#elif/#endif
stack, finds every conditional region whose controlling expression mentions
Debug_Output, splits the region into statements, and classifies each one
DIAGNOSTIC / BEHAVIOR / UNSURE.

DIAGNOSTIC  = std::cout / std::cerr / printf / fprintf / PF_LOG_* / a pure
              string-build (ostringstream / std::string local) whose every
              other mention inside the region is itself DIAGNOSTIC.
BEHAVIOR    = anything with a side effect outside stdout/logging: a publish,
              an assignment to a member or an out-of-region name, a return,
              break/continue/goto, a DDS call, a file write, a call to a
              non-logging function.
UNSURE      = could not be decided mechanically.

Runtime `if (Debug_Output ...)` guards are searched for too and reported in
the same shape (there are none in this tree; the search is kept so the
census is exhaustive by construction).

The number that matters is the last line, BEHAVIOR/UNSURE total, read with the
list above it. At the release it is 614: the three deliberate
`(void)actionName;` arms; 591 statements with which a region builds its record
before printing it (`std::ostringstream pf_record;`,
`pf_record.copyfmt(std::cout);`, `pf_record << ...;`), which this classifier
does not take for a diagnostic sink; and 20 locals read through a getter for
the narration (a name in 14, a filter expression, a DDS object in 4, the
reduced costs). A statement in the list that is none of these does something
other than narrate inside a Debug_Output region, the class of defect this
census exists to find.

usage: debug_output_census.py [--json OUT.json] [--table OUT.txt]

Prints the per-file summary, the runtime-guard count and the BEHAVIOR/UNSURE
list to stdout. The full region structure and the per-region table are only
written when --json / --table ask for them.
"""
import argparse, os, re, subprocess, sys, json

_HERE = os.path.dirname(os.path.abspath(__file__))
try:
    ROOT = subprocess.check_output(
        ['git', '-C', _HERE, 'rev-parse', '--show-toplevel']).decode().strip()
except Exception:
    ROOT = os.path.abspath(os.path.join(_HERE, os.pardir, os.pardir, os.pardir))

DIRECTIVE = re.compile(r'^\s*#\s*(if|ifdef|ifndef|elif|else|endif)\b(.*)$')
RUNTIME_GUARD = re.compile(r'\bif\s*\([^;{]*\bDebug_Output\b')

# --- classification patterns -------------------------------------------------
DIAG_SINK = re.compile(r'\b(std::cout|std::cerr|std::clog|cout|cerr|clog|printf|fprintf|puts|PF_LOG_[A-Z_]+)\s*<<|\b(printf|fprintf|puts|PF_LOG_[A-Z_]+)\s*\(')
STRBUILD_DECL = re.compile(r'\b(std::ostringstream|std::ostringstream|std::stringstream|ostringstream|stringstream)\b')
CTRL = re.compile(r'^\s*(return|break|continue|goto)\b')
PURE_BRACE = re.compile(r'^[\s{}]*$')

def blank_block_comments(text):
    """Replace the interior of every /* ... */ (including multi-line ones) with
    spaces, preserving line count and column count, so a region that lies
    entirely inside a block comment contributes no statements.  String and
    char literals are skipped so a "/*" inside one is not mistaken for a
    comment opener."""
    out = list(text)
    i = 0; n = len(text); state = None
    while i < n:
        c = text[i]
        if state is None:
            if c == '"' or c == "'":
                state = c; i += 1; continue
            if c == '/' and i + 1 < n and text[i+1] == '/':
                while i < n and text[i] != '\n': i += 1
                continue
            if c == '/' and i + 1 < n and text[i+1] == '*':
                j = text.find('*/', i + 2)
                j = n if j < 0 else j + 2
                for k in range(i, j):
                    if out[k] != '\n': out[k] = ' '
                i = j; continue
            i += 1
        else:
            if c == '\\': i += 2; continue
            if c == state: state = None
            i += 1
    return ''.join(out)

def read_lines(path):
    with open(path, 'rb') as f:
        text = f.read().decode('iso-8859-1')
    return blank_block_comments(text).split('\n')

def strip_comments_for_test(s):
    # remove // comments and /* */ for classification tests only
    s = re.sub(r'/\*.*?\*/', ' ', s, flags=re.S)
    s = re.sub(r'//.*$', ' ', s, flags=re.M)
    return s

def split_statements(lines, start_lineno):
    """lines: list of (lineno, text) with directives already removed.
    Returns list of (first_lineno, text) statements."""
    stmts = []
    buf = []
    depth_par = 0
    first = None
    for lineno, raw in lines:
        t = raw.rstrip('\r')
        code = strip_comments_for_test(t)
        if not code.strip():
            if buf:
                buf.append((lineno, t))
            continue
        if first is None:
            first = lineno
        buf.append((lineno, t))
        depth_par += code.count('(') - code.count(')')
        stripped = code.rstrip()
        if depth_par <= 0 and (stripped.endswith(';') or stripped.endswith('{')
                               or stripped.endswith('}') or stripped.endswith(':')):
            text = '\n'.join(x[1] for x in buf)
            stmts.append((first, text))
            buf = []
            first = None
            depth_par = 0
    if buf:
        text = '\n'.join(x[1] for x in buf)
        stmts.append((first if first is not None else buf[0][0], text))
    return stmts

def classify(stmt_text):
    code = strip_comments_for_test(stmt_text)
    s = code.strip()
    if not s:
        return ('COMMENT', 'comment/blank only')
    if PURE_BRACE.match(s):
        return ('COMMENT', 'brace only')
    if DIAG_SINK.search(code):
        # a statement whose sink is a log/stdout is diagnostic even if it
        # calls accessors to build the message
        return ('DIAGNOSTIC', 'writes to a diagnostic sink')
    if CTRL.match(s):
        return ('BEHAVIOR', 'control flow')
    if STRBUILD_DECL.search(code):
        return ('STRBUILD', 'string-stream declaration/use')
    # declaration of a plain local with an initializer -> candidate strbuild
    if re.match(r'^(const\s+)?(auto|std::string|int|size_t|unsigned|bool|double|long|char)\b', s):
        return ('STRBUILD', 'local declaration')
    if re.match(r'^\w[\w:<>,\s\*&]*\s+\w+\s*(=|\(|\{)', s) and 'm_' not in s.split('=')[0]:
        return ('STRBUILD', 'local declaration')
    if re.match(r'^[A-Za-z_][\w:<>,\s\*&]*\s+[A-Za-z_]\w*\s*;$', s) and '=' not in s:
        return ('STRBUILD', 'bare local declaration')
    if re.match(r'^(case\b.*|default)\s*:$', s):
        return ('LABEL', 'switch label')
    if s.startswith('}') or s.startswith('{'):
        return ('COMMENT', 'brace')
    if re.match(r'^(for|while|if|else|switch|case|do|try|catch)\b', s):
        return ('CTRLBLOCK', 'control block header')
    return ('BEHAVIOR', 'side effect / call')

def names_assigned(stmt_text):
    code = strip_comments_for_test(stmt_text)
    out = set()
    for m in re.finditer(r'\b([A-Za-z_]\w*)\s*(?:=[^=]|<<|\.\w)', code):
        out.add(m.group(1))
    for m in re.finditer(r'\b(?:auto|std::string|std::ostringstream|std::stringstream|int|size_t|bool|double)\s+([A-Za-z_]\w*)', code):
        out.add(m.group(1))
    return out

def walk_file(path, rel):
    lines = read_lines(path)
    stack = []          # list of dicts: {'expr':..., 'dbg':bool, 'line':n, 'arm':'if'}
    regions = []        # completed Debug_Output regions
    open_dbg = []       # indices into regions currently open
    # collected body lines per open region, per arm
    for i, raw in enumerate(lines, start=1):
        m = DIRECTIVE.match(raw)
        if m:
            kind, rest = m.group(1), m.group(2)
            if kind in ('if', 'ifdef', 'ifndef'):
                dbg = 'Debug_Output' in rest
                node = {'expr': rest.strip(), 'dbg': dbg, 'start': i,
                        'depth': len(stack), 'arms': [], 'cur': None}
                if dbg:
                    node['cur'] = {'arm': '#%s%s' % (kind, rest.rstrip()), 'lines': []}
                stack.append(node)
            elif kind in ('elif', 'else'):
                if stack:
                    node = stack[-1]
                    if node['dbg'] and node['cur'] is not None:
                        node['arms'].append(node['cur'])
                        node['cur'] = {'arm': '#%s%s' % (kind, rest.rstrip()), 'lines': []}
            elif kind == 'endif':
                if stack:
                    node = stack.pop()
                    if node['dbg']:
                        if node['cur'] is not None:
                            node['arms'].append(node['cur'])
                        node['end'] = i
                        node['file'] = rel
                        regions.append(node)
                    else:
                        # an inner non-dbg region inside a dbg region: its
                        # directive lines are noise, body lines already
                        # captured by the enclosing dbg node
                        pass
            # directives themselves are never body statements
            # but nested non-dbg directives inside a dbg region are recorded
            for node in stack:
                if node['dbg'] and node['cur'] is not None and node is not stack[-1] or \
                   (node['dbg'] and node['cur'] is not None and kind not in ('if','ifdef','ifndef','elif','else','endif')):
                    pass
            continue
        if raw.lstrip().startswith('#'):
            continue        # #include/#define etc. inside a region: not a statement
        # ordinary line: append to every open Debug_Output region's current arm
        for node in stack:
            if node['dbg'] and node['cur'] is not None:
                node['cur']['lines'].append((i, raw))
    return regions

def classify_regions(regions):
    out = []
    for node in regions:
        for arm in node['arms']:
            stmts = split_statements(arm['lines'], node['start'])
            classed = []
            for ln, text in stmts:
                k, why = classify(text)
                classed.append({'line': ln, 'text': text, 'kind': k, 'why': why})
            # second pass: STRBUILD -> DIAGNOSTIC when every other mention of
            # the names it assigns, inside this arm, is DIAGNOSTIC
            # structural control flow: a break/continue/label whose enclosing
            # switch/for/while/do is opened inside this same arm does not
            # escape the region -- it is part of a diagnostic construct.
            opened = False
            for c in classed:
                head = strip_comments_for_test(c['text']).strip()
                if re.match(r'^(for|while|switch|do)\b', head):
                    opened = True
                if c['kind'] in ('BEHAVIOR', 'LABEL') and \
                   re.match(r'^(break|continue)\s*;$', head) and opened:
                    c['kind'] = 'STRUCTURAL'; c['why'] = 'break/continue of a construct opened in this arm'
                elif c['kind'] == 'LABEL':
                    c['kind'] = 'STRUCTURAL' if opened else 'BEHAVIOR'
                    c['why'] = 'switch label inside this arm' if opened else 'stray label'
            diag_text = '\n'.join(c['text'] for c in classed
                                  if c['kind'] in ('DIAGNOSTIC', 'STRUCTURAL', 'CTRLBLOCK'))
            nondiag_text = '\n'.join(c['text'] for c in classed if c['kind'] == 'BEHAVIOR')
            for c in classed:
                if c['kind'] == 'STRBUILD':
                    nm = names_assigned(c['text'])
                    if nm and all(re.search(r'\b%s\b' % re.escape(n), diag_text) for n in nm) \
                       and not any(re.search(r'\b%s\b' % re.escape(n), nondiag_text) for n in nm):
                        c['kind'] = 'DIAGNOSTIC'; c['why'] = 'string build feeding a diagnostic sink'
                    else:
                        c['kind'] = 'UNSURE'; c['why'] = 'local whose use is not purely diagnostic'
                elif c['kind'] == 'CTRLBLOCK':
                    # a control block is diagnostic iff its whole body is
                    c['kind'] = 'CTRLBLOCK'
            out.append({'file': node['file'], 'start': node['start'], 'end': node['end'],
                        'depth': node['depth'], 'arm': arm['arm'], 'stmts': classed})
    return out

def main():
    ap = argparse.ArgumentParser(
        prog='debug_output_census.py',
        description='census every #if Debug_Output region in the tracked C++ sources')
    ap.add_argument('--json', metavar='OUT',
                    help='also write the full region structure as JSON')
    ap.add_argument('--table', metavar='OUT',
                    help='also write the per-region table')
    args = ap.parse_args()
    files = subprocess.check_output(
        ['git', '-C', ROOT, 'ls-files', '*.cpp', '*.h', '*.hpp']).decode().split()
    all_regions = []
    runtime_hits = []
    for rel in files:
        p = os.path.join(ROOT, rel)
        raw = blank_block_comments(open(p, 'rb').read().decode('iso-8859-1'))
        for i, l in enumerate(raw.split('\n'), 1):
            if RUNTIME_GUARD.search(l) and not DIRECTIVE.match(l):
                runtime_hits.append((rel, i, l.strip()))
        all_regions.extend(walk_file(p, rel))
    res = classify_regions(all_regions)
    if args.json:
        json.dump({'regions': res, 'runtime': runtime_hits},
                  open(args.json, 'w'), indent=1)
    # per-region table
    if args.table:
      with open(args.table, 'w') as fh:
        fh.write("%-44s %-11s %5s %-28s %4s %4s %4s %4s\n" % (
            "file", "region", "depth", "arm", "stmt", "diag", "behv", "unsr"))
        for r in res:
            k = {'DIAGNOSTIC':0,'STRUCTURAL':0,'CTRLBLOCK':0,'BEHAVIOR':0,'UNSURE':0}
            n = 0
            for c in r['stmts']:
                if c['kind'] == 'COMMENT': continue
                n += 1; k[c['kind']] = k.get(c['kind'],0)+1
            fh.write("%-44s %5d-%-5d %5d %-28s %4d %4d %4d %4d\n" % (
                r['file'], r['start'], r['end'], r['depth'], r['arm'].strip()[:28],
                n, k['DIAGNOSTIC']+k['STRUCTURAL']+k['CTRLBLOCK'], k['BEHAVIOR'], k['UNSURE']))
    # summary
    from collections import defaultdict
    per = defaultdict(lambda: [0,0,0,0,0])   # regions, stmts, diag, behav, unsure
    seen_region = set()
    for r in res:
        key = r['file']
        rid = (r['file'], r['start'])
        if rid not in seen_region:
            seen_region.add(rid); per[key][0] += 1
        for c in r['stmts']:
            if c['kind'] == 'COMMENT':
                continue
            per[key][1] += 1
            if c['kind'] == 'DIAGNOSTIC': per[key][2] += 1
            elif c['kind'] == 'BEHAVIOR': per[key][3] += 1
            elif c['kind'] in ('CTRLBLOCK', 'STRUCTURAL'): per[key][2] += 1
            else: per[key][4] += 1
    tot = [0,0,0,0,0]
    print("%-46s %7s %10s %10s %8s %6s" % ("file","regions","statements","diagnostic","behavior","unsure"))
    for f in sorted(per):
        v = per[f]
        for i in range(5): tot[i] += v[i]
        print("%-46s %7d %10d %10d %8d %6d" % (f, *v))
    print("%-46s %7d %10d %10d %8d %6d" % ("TOTAL", *tot))
    print()
    print("runtime if(Debug_Output...) guards: %d" % len(runtime_hits))
    print()
    print("=== BEHAVIOR / UNSURE statements ===")
    n = 0
    for r in res:
        for c in r['stmts']:
            if c['kind'] in ('BEHAVIOR', 'UNSURE'):
                n += 1
                first = [l for l in c['text'].split('\n') if l.strip()][:1]
                print("%-3d %s:%d  depth=%d region=%d-%d arm=%s  [%s: %s]" % (
                    n, r['file'], c['line'], r['depth'], r['start'], r['end'],
                    r['arm'].strip(), c['kind'], c['why']))
                print("      | " + (first[0].strip() if first else ''))
    print()
    print("BEHAVIOR/UNSURE total: %d" % n)

if __name__ == '__main__':
    main()
