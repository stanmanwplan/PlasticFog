#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
"""THE FUSED MIP'S FILE, from PF_ORACLE_DUMP's LP dump plus the integrality marks (tools only).

pf_DecompApp.cpp:14422 writes the root's fused LP as MPS with a JSON sidecar (col_names by index); `si` is the LP, so
the file carries no marks. The marks are the node's own integer columns and the gathered models' (`fusedInt`): in
this family the root's own MLAM copies, the mids' CMLAM copies and the leaves' LAM columns, read here from the names.

    dump2mip33.py <root_1038_fused.mps> <root_1038_fused.json> <out.mps>
Prints: rows cols ints nnz, and how many columns of each integer name family it marked.
"""
import collections, json, re, sys

src, sidecar, out = sys.argv[1:4]
meta = json.load(open(sidecar))
names = meta["col_names"]
INT = re.compile(r'^"?(C*MLAM|LAM)[$@]')
marks = [bool(INT.match(n)) for n in names]
fam = collections.Counter(INT.match(n).group(1) for n, m in zip(names, marks) if m)

# Columns in the MPS are in index order under OSI's writer, named by the writer (C0000000 ...) or by the model.
section, col_order = None, []
lines = open(src).read().split("\n")
seen = set()
for ln in lines:
    if ln and not ln[0].isspace():
        section = ln.split()[0]
        continue
    if section == "COLUMNS" and ln.strip():
        c = ln.split()[0]
        if c not in seen:
            seen.add(c); col_order.append(c)
if len(col_order) != len(names):
    sys.exit("the MPS has %d columns and the sidecar names %d" % (len(col_order), len(names)))
intcol = {c for c, m in zip(col_order, marks) if m}
res, section, state, k = [], None, False, 0
for ln in lines:
    if ln and not ln[0].isspace():
        if section == "COLUMNS" and state:
            res.append("    MARKER                 'MARKER'                 'INTEND'"); state = False
        section = ln.split()[0]
        res.append(ln)
        continue
    if section == "COLUMNS" and ln.strip():
        c = ln.split()[0]
        want = c in intcol
        if want != state:
            res.append("    MARK%04d  'MARKER'                 '%s'" % (k, "INTORG" if want else "INTEND")); k += 1; state = want
    res.append(ln)
open(out, "w").write("\n".join(res))
print("rows=%s cols=%s ints=%d nnz=%s parent_cols=%s core_rows=%s families=%s" % (
    meta["rows"], meta["cols"], sum(marks), meta["nnz"], meta["parent_cols"], meta["core_rows"], dict(fam)))
