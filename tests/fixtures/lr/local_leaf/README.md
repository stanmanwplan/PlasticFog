# `lr/local_leaf` -- the LR local-placement fixtures

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

## What it is

The smallest document that designates a block **LOCAL**. A Dantzig-Wolfe root
over two leaves:

```
    app --> ovr --> root (priceMaster, service 1038, dip)
                      |                    |
                      v                    v
              child_a  LOCAL        child_b  REMOTE
              blockId 10058         serviceIds [10048]
              engine highs          engine highs
```

`child_a`'s binding writes

```json
"placement": { "local": { "blockId": 10058 } }
```

where `child_b`'s writes `"placement": { "explicit": { "serviceIds": [10048] } }`.
**That is the entire difference between this document and `pfi001`.** The Zimpl
models, the three data files, the boundaries and the oracle are `pfi001`'s byte
for byte, which is the point: *the models do not change when a child becomes
local; the document does.*

## The three documents, and the same-answer quartet

A local block SOLVES in the master's own process, on the DIP
thread. The correctness question that raises is not "does it run" but "does it
give the SAME ANSWER", and one document cannot answer that. So this directory
carries three, over ONE instance and ONE set of data files:

| document | `child_a` | `child_b` | what it is |
|---|---|---|---|
| `all_remote.problem.json` | explicit `10058` | explicit `10048` | the CONTROL -- the pfi001 arrangement |
| `definition.problem.json` | **local** `10058` | explicit `10048` | MIXED, the case that can go wrong quietly |
| `all_local.problem.json` | **local** `10058` | **local** `10048` | no subproblem service is deployed at all |

Run each with `tests/e2e/run_document.sh --source-root .` and `--agree`; the
fourth arm is the MONOLITH the agreement protocol assembles and solves with a
CLI solver, which is provenance-blind by construction. All four must be `8.0`,
and they are.

Measured:

```
all-remote  8.0        all-local  8.0        mixed  8.0        monolith  8.00000000
```

Per block, round for round, the column is the same object either way. Block
`10058` answers `a1`, `a2`, `a1` over three rounds whether it is priced by the
remote subproblem service (`sub1.out`) or in the master's process
(`PF_LOCAL_COLUMN` on `rmp.out`); block `10048` answers `b1`, `b2`, `b1` the
same way.

## The compiled artifacts, and what they are for

`10058.{zpl,tbl,mps}` and `10048.{zpl,tbl,mps}` are the STAGED CHILD UNITS --
byte for byte what `pf_App --dump-staging` writes as `<id>_subprob/`, compiled
with the tree's own Zimpl. They are checked in for the same reason
`tests/fixtures/pf003m` checks in `M_rmp.{tbl,mps}`: they let
`tests/unit/pf_LocalPricing_Tests.cpp` prove the in-process pricing arithmetic
against a hand enumeration with no constellation running.

They also carry a MEASURED fact worth keeping: the two column-index rules in
this tree do not always agree. A staged child unit keeps the child's ORIGINAL
variable ordinals in the `.tbl` while the MPS holds only that child's columns,
so for `10058` (the first child) both rules say `a1 -> 0`, and for `10048` they
part company -- `.tbl` says `b1 -> 2`, the MPS COLUMNS section says `b1 -> 0`.
The MPS order is the one the loaded container indexes by, so it is the one
`pf_LocalBlock_Setup()` uses, and the unit test pins both halves.

## The oracle

`8.0`, `pfi001`'s, unchanged and not re-derived -- the instance IS `pfi001`'s.
The hand enumeration over all four combinations against a capacity of 3 is in
`tests/fixtures/pfi001/README.md`. It is quoted rather than repeated so the two
cannot drift.

## What the unit test asserts against it

`tests/unit/pf_LocalPlacement_Tests.cpp`:

- the document **parses** and the local binding round-trips through canonical
  JSON as `{"local":{"blockId":10058}}`;
- `child_a`'s `pf_Subprob_Module` carries `pf.solve_location=local`;
- `child_b`'s carries **no** such attribute (the control -- a mark that
  appeared on every module would pass a one-sided test);
- a local binding that names no engine defaults to `highs`, not to the
  `priceSubproblem` role default of `symphony`;
- block id `10058` and service id `10048` are one namespace: reusing either
  number on another node is `topology.service_id_duplicate`.

## Why the second child is remote

A MIXED document is the case that can go wrong quietly. An all-local document
would prove the mark and nothing about coexistence. With one child of each kind,
the master's compile, its `subprobs.data` and its block plan must come out
identical to all-remote `pfi001`'s -- the byte-identity pin the local placement
stands on.

## `provenance.localBlocks`, and which document witnesses it

The results envelope carries an ADDITIVE `provenance.localBlocks` list, and
this directory's three documents are what make it checkable, because they are
one instance run three ways:

```
$ ... --problem definition.problem.json      (MIXED)
"provenance": {
  "localBlocks": [ { "blockId": 1, "subproblemServiceId": 10058,
                     "engine": "highs", "rounds": 3 } ],
  "pricing": "distributed",
  "substitutedBlocks": []
}

$ ... --problem all_remote.problem.json      (the CONTROL)
"provenance": { "pricing": "distributed", "substitutedBlocks": [] }
```

Two facts, and both are the point.

**`pricing` stays `distributed` on the mixed run.** A local block is priced by
the model that OWNS it -- which is exactly what `distributed` has always
claimed -- so locality does not make a run "mixed". The provenance question locality
actually raises, *which blocks were solved in this process*, is answered by the
new list instead of by overloading a field that already means something else.

**The all-remote envelope carries no `localBlocks` key at all**, and its bytes
are those of an envelope without the list: compared field for field after
normalizing the four run-varying values (`correlationId`, `overallProblemId`,
`wallSeconds`, and the RMP module id inside the first diagnostic), they are
identical. That is the additive rule this envelope follows, and it
is why the schema version stays `pf.results_envelope.v1`.

The FAILURE half -- what happens when a local block cannot be priced
at all -- is measured next door, in `tests/fixtures/lr/local_fail`, by a pair of
documents that differ only in whether the failing block is local or remote.
