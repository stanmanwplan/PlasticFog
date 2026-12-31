#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# apply_map.py -- the names map (tools/rename/rename_map.tsv) applied to the tree, checked against it, or used to read an
# older record.
#
#   apply_map.py --root <tree> --apply [--dry-run]   rename the map's files (git mv) and replace every old name with its
#                                                     new one in every tracked text file; prints one line per name and
#                                                     the count of its replacements
#   apply_map.py --root <tree> --check                every old name of the map, and the retired prefixes, searched in
#                                                     every tracked text file: one line per hit, exit 1 on any
#   apply_map.py --translate <file>                   an older record or log read through the map: its text with every
#                                                     old name replaced by the new one, on stdout
#
# THE MAP: one line per name, tab-separated -- kind, old, new, meaning. A kind is `file` (a tracked path at the tree's
# root or below), `guard` (an include guard), `identifier`, `switch` (an environment name), `record` (a record's
# leading name) or `script` (a tool's path). One old name has one new name everywhere it is spelled: a switch and the
# record it writes, spelled alike, are renamed alike. A line whose new name is `-` is an old name that no longer has a
# spelling anywhere (it is checked, never replaced). A `retired` line names a switch retired into a rule: where the tree
# still mentions it -- `NAME` or `NAME=<value>` -- the mention becomes the rule's phrase (its new field).
#
# WHERE AN OLD NAME STAYS: the retired-names table of pf_Config.h (between its `RETIRED NAMES BEGIN` and `RETIRED NAMES
# END` lines), which names what a process still finds in its environment, and the map itself.
#
# A NAME IS MATCHED WHOLE: not preceded or followed by a letter, a digit or `_`. Longer old names are replaced first, so
# a file's name (`x.h`) is replaced before an identifier spelled like its stem (`x`).

import argparse
import os
import re
import subprocess
import sys
from pathlib import Path

MAP = Path("tools/rename/rename_map.tsv")
KINDS = {"file", "guard", "identifier", "switch", "record", "script", "retired"}
RETIRED_BEGIN = "RETIRED NAMES BEGIN"
SOURCE_SUFFIXES = (".cpp", ".h", ".hpp", ".inl", ".c", ".py", ".sh", ".cmake", ".txt", ".md", ".json", ".tsv", ".env", ".lfl")
SKIPPED_SOURCES = []
RETIRED_END = "RETIRED NAMES END"
# the prefixes no name may carry outside the retired table and the map, whatever the map says (each spelled here in two
# parts, so that this file is not a hit of its own check)
RETIRED_PREFIXES = (re.compile(r"(?:(?<![A-Za-z0-9_])|(?<=\\[tnrv]))PF_" + r"EXP_"),
                    re.compile(r"(?:(?<![A-Za-z0-9_])|(?<=\\[tnrv]))pf_" + r"Exp(?=[A-Z0-9_])"))


def read_map(path):
    rows = []
    seen = {}
    for number, line in enumerate(Path(path).read_text().splitlines(), 1):
        if not line.strip() or line.startswith("#") or line.startswith("kind\t"):
            continue
        fields = line.split("\t")
        if len(fields) != 4:
            sys.exit("%s:%d: four fields expected, %d found" % (path, number, len(fields)))
        kind, old, new, meaning = fields
        if kind not in KINDS:
            sys.exit("%s:%d: unknown kind %r" % (path, number, kind))
        if old in seen:
            sys.exit("%s:%d: %s is mapped twice (line %d)" % (path, number, old, seen[old]))
        if not meaning.strip():
            sys.exit("%s:%d: %s has no meaning" % (path, number, old))
        seen[old] = number
        rows.append((kind, old, new, meaning))
    olds = {r[1] for r in rows}
    for kind, old, new, _ in rows:
        if new != "-" and new in olds:
            sys.exit("map: the new name %s of %s is itself an old name" % (new, old))
    return rows


# a name begins where no letter, digit or `_` stands before it -- or where an escape does (`\t`, `\n`, `\r`, `\v` in a
# string literal: its letter is no part of the name)
BEFORE = r"(?:(?<![A-Za-z0-9_])|(?<=\\[tnrv]))"


def pattern(old, kind=None):
    if kind == "retired":
        return re.compile(BEFORE + re.escape(old) + r"(?:=[^\s,;:)\]\"'`]*)?(?![A-Za-z0-9_])")
    return re.compile(BEFORE + re.escape(old) + r"(?![A-Za-z0-9_])")


def tracked_text_files(root):
    out = subprocess.run(["git", "-C", str(root), "ls-files", "-z"], check=True, capture_output=True).stdout
    for name in out.decode().split("\0"):
        if not name:
            continue
        p = root / name
        if not p.is_file() or p.is_symlink():
            continue
        data = p.read_bytes()
        if b"\0" in data[:8192]:
            if name.endswith(SOURCE_SUFFIXES):
                SKIPPED_SOURCES.append(name)   # a source with a NUL byte is named, never passed over silently
            continue  # binary
        try:
            yield name, data.decode("utf-8")
        except UnicodeDecodeError:
            continue


def protected_spans(name, text):
    """The spans of a file no replacement or check reaches: the map itself, pf_Config.h's retired table."""
    if name == str(MAP):
        return [(0, len(text))]
    if os.path.basename(name) == "pf_Config.h":
        b = text.find(RETIRED_BEGIN)
        e = text.find(RETIRED_END)
        if b >= 0 and e > b:
            return [(b, e)]
    return []


def outside(spans, start, end):
    return all(end <= b or start >= e for b, e in spans)


def apply(root, rows, dry_run):
    # files first: git mv, so that history follows the file
    for kind, old, new, _ in rows:
        if kind in ("file", "script") and new != "-":
            if (root / old).exists():
                print("%s %s -> %s" % ("would move" if dry_run else "move", old, new))
                if not dry_run:
                    (root / new).parent.mkdir(parents=True, exist_ok=True)
                    subprocess.run(["git", "-C", str(root), "mv", old, new], check=True)
    # then every name, longest first; a file is replaced by its path and by its basename
    tokens = {}
    kinds = {}
    for kind, old, new, _ in rows:
        if new == "-":
            continue
        tokens[old] = new
        kinds[old] = kind
        if kind in ("file", "script") and "/" in old:
            tokens.setdefault(os.path.basename(old), os.path.basename(new))
    order = sorted(tokens, key=lambda t: (-len(t), t))
    compiled = [(t, pattern(t, kinds.get(t)), tokens[t]) for t in order]
    counts = {t: 0 for t in order}
    for name, text in tracked_text_files(root):
        spans = protected_spans(name, text)
        new_text = text
        changed = False
        for token, rx, replacement in compiled:
            if token not in new_text:
                continue
            pieces = []
            last = 0
            for m in rx.finditer(new_text):
                if not outside(spans, m.start(), m.end()):
                    continue
                pieces.append(new_text[last:m.start()])
                pieces.append(replacement)
                last = m.end()
                counts[token] += 1
            if pieces:
                pieces.append(new_text[last:])
                new_text = "".join(pieces)
                changed = True
                spans = protected_spans(name, new_text)
        if changed and not dry_run:
            (root / name).write_text(new_text, encoding="utf-8")
    for token in order:
        print("%-60s %6d  -> %s" % (token, counts[token], tokens[token]))
    print("apply_map: %d names, %d replacements%s" % (len(order), sum(counts.values()), " (dry run)" if dry_run else ""))


def check(root, rows):
    names = [(old, pattern(old)) for _, old, _, _ in rows]
    hits = 0
    for name, text in tracked_text_files(root):
        spans = protected_spans(name, text)
        lines = None
        for label, rx in [(o, p) for o, p in names] + [("retired prefix", p) for p in RETIRED_PREFIXES]:
            if label != "retired prefix" and label not in text:
                continue   # a name the file does not hold, not searched for
            for m in rx.finditer(text):
                if not outside(spans, m.start(), m.end()):
                    continue
                if lines is None:
                    lines = text.splitlines()
                line_no = text.count("\n", 0, m.start()) + 1
                print("%s:%d: %s :: %s" % (name, line_no, label, lines[line_no - 1].strip()[:160]))
                hits += 1
    for name in SKIPPED_SOURCES:
        print("%s: a source file holding a NUL byte, not read as text" % name)
    print("apply_map --check: %d old name(s) found; %d source file(s) not readable as text" % (hits, len(SKIPPED_SOURCES)))
    return 1 if hits or SKIPPED_SOURCES else 0


def translate(path, rows):
    text = Path(path).read_text(errors="replace")
    for kind, old, new, _ in sorted(rows, key=lambda r: (-len(r[1]), r[1])):
        if new != "-":
            text = pattern(old).sub(new, text)
    sys.stdout.write(text)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--root", type=Path, default=Path("."))
    ap.add_argument("--map", type=Path)
    g = ap.add_mutually_exclusive_group(required=True)
    g.add_argument("--apply", action="store_true")
    g.add_argument("--check", action="store_true")
    g.add_argument("--translate", metavar="FILE")
    ap.add_argument("--dry-run", action="store_true")
    a = ap.parse_args()
    root = a.root.resolve()
    rows = read_map(a.map or (root / MAP))
    if a.apply:
        apply(root, rows, a.dry_run)
        return 0
    if a.check:
        return check(root, rows)
    translate(a.translate, rows)
    return 0


if __name__ == "__main__":
    sys.exit(main())
