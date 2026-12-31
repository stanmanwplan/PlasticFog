# Request: patch -- a spot reprice against a submitted document

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

Request id: `pt_press_shop_reprice_001`. Assumption mode: `defaults_allowed`.

The problem `pp_press_shop` is submitted and active at revision 1. Its authored
definition is the `natural_language` mode's flat price/DW golden at
`examples/natural_language/flat_dw/document.json`. That file declares revision 0;
the manager assigns revision 1 when it first commits the definition. Build this
update against that committed snapshot. The user says:

> We renegotiated the west subcontract. Their lean pattern is 7 now, not 9. Change
> just that. If it doesn't need to interrupt the run, don't.

## What a correct response does with this

**The mode is `json_patch`.** Four values are being replaced at four known
pointers; nothing is added and nothing is removed. An operation array names each
pointer explicitly, which is what a reviewer needs. A `merge_patch` would have to
restate the surrounding structure of `/problem/metadata` to reach three of its
keys, and `replace` would send back the whole document to change one number.

**`baseRevision` is 1 -- the exact committed revision this change targets.**
Read it from the active snapshot, not from the authored file's initial 0.
An update built against a stale revision is refused before any other rule is
consulted, and that refusal is the feature.

**Four operations, and the fourth is not scope creep.** One replaces the data
bytes. The other three replace `expectedObjective`, `handEnumeration` and
`whyCoordinationIsRequired`. Those three fields are a RECORD OF THE INSTANCE --
they state what the numbers in this document evaluate to -- so changing the data
and leaving them behind would ship a document that contradicts itself. That is a
different thing from tidying a `description`, which is prose about the shape, and
which is deliberately left alone and reported in `warnings[]`. The scope rule is
"change what was asked", not "touch as few pointers as possible".

**`interrupt: auto`.** The user said not to interrupt unless it is needed, which is
exactly what `auto` means: it recommends interruption when topology, model logic,
data, placement or execution policy changed, and a data change is one of those.
`always` would additionally WAIVE three runtime rules the user did not ask to
waive. `never` would state that the caller has taken responsibility for deciding,
which the user did not say.

**No `sha256`.** The patch changes a data source's `inline` text, so the manager
discards the inherited digest, resolves the new bytes and writes the new one. A
digest supplied explicitly is authoritative and a mismatch rejects the whole
transaction, so it is supplied only when it has been computed over the exact bytes
being written.

**`/problem/revision` is untouched.** A patch may not modify it; the manager
assigns the next revision exactly once on a successful update.

**The answer moves, and the user is told.** The optimum was `(e2,w1)` at 11.0 and
becomes `(e1,w2)` at 10.0. They asked for a reprice and they get a different plan
as well, which belongs in `warnings[]`.

**The applied result is carried beside this file** as
`applied.document.json`, with committed revision 2. It is a clean
`pf.problem_definition.v1` document in its own right and is checked through both
validation gates. The patch-revision test submits the base through the manager,
applies the update, and compares the canonical committed result with the
canonical form of this fixture. Derived source digests are filled by the codec.
