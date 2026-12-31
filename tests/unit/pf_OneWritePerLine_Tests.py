#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_OneWritePerLine_Tests.py -- a line a service writes to its standard output or error is formed whole and written
# with one insertion: a statement `std::cout << a << b;` is one write per insertion, so another thread's record can fall
# between its pieces, and a record a lane reads from the start of a line can then begin mid-line. Every statement of the
# service sources that writes to std::cout or std::cerr has one insertion (a line formed beforehand, as
#   std::ostringstream line; line << a << b << "\n"; std::cout << line.str();
# forms it). The single-threaded command-line tools and the tests are left out: no other thread writes beside them.
# The cases below show the rule's reader on what it must and must not count.
#   pf_OneWritePerLine_Tests.py <source root>

import pathlib
import re
import subprocess
import sys

SINGLE_THREADED = {'pf_Cli.cpp', 'pf_CatalogTool.cpp', 'pf_DeepCheck.cpp'}
# the stream by its qualified name or, after a using-directive, by its bare name; std::clog writes to the error stream too
START = re.compile(r'(?<![\w:.>])(?:std::)?(cout|cerr|clog)\s*<<')


def statement_end(src, i):
    depth = 0
    j = i
    while j < len(src):
        c = src[j]
        if c in '"\'':
            q = c
            j += 1
            while j < len(src) and src[j] != q:
                if src[j] == '\\':
                    j += 1
                j += 1
        elif src.startswith('//', j):
            j = src.find('\n', j)
            if j < 0:
                return -1
            continue
        elif c in '([{':
            depth += 1
        elif c in ')]}':
            depth -= 1
            if depth < 0:
                return -1
        elif c == ';' and depth == 0:
            return j
        j += 1
    return -1


def insertions(text):
    n = 0
    depth = 0
    j = 0
    while j < len(text):
        c = text[j]
        if c in '"\'':
            q = c
            j += 1
            while j < len(text) and text[j] != q:
                if text[j] == '\\':
                    j += 1
                j += 1
        elif c in '([{':
            depth += 1
        elif c in ')]}':
            depth -= 1
        elif text.startswith('<<', j) and depth == 0:
            n += 1
            j += 1
        j += 1
    return n


def without_block_comments(src):
    """The source with each comment blanked to spaces, its line breaks kept, so a line keeps its number: a /* ... */
    comment and a // comment, each read where the compiler reads it -- not inside a string or character literal, a raw
    string included -- so the /* inside a // comment (a source's //*** banner) opens no block."""
    out = list(src)
    j, n = 0, len(src)

    def blank(a, b):
        for k in range(a, b):
            if out[k] != '\n':
                out[k] = ' '

    while j < n:
        c = src[j]
        if src.startswith('//', j):
            e = src.find('\n', j)
            e = n if e < 0 else e
            blank(j, e)
            j = e
        elif src.startswith('/*', j):
            e = src.find('*/', j + 2)
            e = n if e < 0 else e + 2
            blank(j, e)
            j = e
        elif c == '"' and j > 0 and src[j - 1] == 'R' and (j < 2 or not (src[j - 2].isalnum() or src[j - 2] == '_')
                                                          or src[j - 2] in 'uUL8'):
            d = src.find('(', j + 1)
            delim = src[j + 1:d] if d >= 0 else ''
            e = src.find(')' + delim + '"', d + 1) if d >= 0 else -1
            j = n if e < 0 else e + len(delim) + 2
        elif c == '"' or (c == "'" and not (j > 0 and (src[j - 1].isalnum() or src[j - 1] == '_'))):
            j += 1
            while j < n and src[j] != c and src[j] != '\n':
                if src[j] == '\\':
                    j += 1
                j += 1
            j += 1
        else:
            j += 1
    return ''.join(out)


def pieces(src):
    """Every statement writing to std::cout or std::cerr with more than one insertion, outside comments."""
    found = []
    src = without_block_comments(src)
    for m in START.finditer(src):
        line_start = src.rfind('\n', 0, m.start()) + 1
        if src[line_start:m.start()].lstrip().startswith('//'):
            continue
        end = statement_end(src, m.end())
        if end < 0:
            continue
        statement = src[m.start():end]
        if insertions(statement) > 1:
            found.append((src.count('\n', 0, m.start()) + 1, ' '.join(statement.split())[:120]))
    return found


def main():
    root = pathlib.Path(sys.argv[1])
    failures = 0

    # the scan itself: one insertion is one write; two are two; a comment is no write; the stream's own name only
    for text, want in (('std::cout << line.str();', 0), ('std::cout << "PF_X a=" << a << "\\n";', 1),
                       ('// std::cout << a << b;', 0), ('std::cerr << (line + "\\n");', 0),
                       ('mystd::cout << a << b;', 0), ('std::cout << f(a << b);', 0),
                       ('/* cout << a << b; */', 0), ('/*\n * cerr << a << b;\n */ cerr << a;', 0),
                       ('cout << "PF_X a=" << a << "\\n";', 1), ('cerr << a << endl;', 1), ('std::clog << a << b;', 1),
                       ('thing.cout << a << b;', 0), ('thing->cerr << a << b;', 0), ('cout << line.str();', 0),
                       ('//*** banner\ncout << a << b;', 1), ('f("/*"); cerr << a << b; g("*/");', 1),
                       ('s = R"(/* a "quoted" word)"; cout << a << b;', 1), ("c = '\"'; cout << a << b;", 1)):
        got = len(pieces(text))
        ok = got == want
        failures += 0 if ok else 1
        print(('ok    ' if ok else 'FAIL  ') + 'the scan counts %d in %r' % (want, text))

    files = subprocess.run(['git', '-C', str(root), 'ls-files', '*.cpp', '*.h'], capture_output=True, text=True).stdout.split()
    left_out = ('tests/', 'vendor_patches/')
    services = [f for f in files if not f.startswith(left_out) and pathlib.Path(f).name not in SINGLE_THREADED
                and not f.endswith('_Tests.cpp')]
    total = 0
    for name in services:
        found = pieces((root / name).read_text(errors='replace'))
        for line, statement in found[:5]:
            print('      %s:%d: %s' % (name, line, statement))
        total += len(found)
    print('statements writing a line in pieces in %d service sources: %d' % (len(services), total))
    if total != 0:
        failures += 1
    if not services:
        # nothing is listed (the root is not a git checkout, or git is not there): nothing is held
        print('FAIL  no service source was listed under %s' % root)
        failures += 1
    print('passed' if failures == 0 else 'FAILED')
    return 0 if failures == 0 else 1


if __name__ == '__main__':
    sys.exit(main())
