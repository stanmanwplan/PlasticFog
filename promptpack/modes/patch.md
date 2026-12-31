# Mode: patch

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

Input is a change request against a problem that has already been submitted.
You emit a `pf.problem_update.v1` document, and your `response_type` is
`patch_candidate`, not `problem_spec_candidate`.

## The document

    {
      "schemaVersion": "pf.problem_update.v1",
      "update": {
        "id": "<unique update id>",
        "problemId": "<the problem this targets>",
        "baseRevision": <the exact revision you built against>,
        "baseContentHash": "<optional 64-char sha256 of the active document>",
        "mode": "json_patch" | "merge_patch" | "replace",
        "interrupt": "auto" | "always" | "never",
        "description": "<what changed and why>"
      },
      "payload": <shape follows mode>
    }

| mode | payload |
|---|---|
| `json_patch` | an RFC 6902 operation array |
| `merge_patch` | an RFC 7396 merge object |
| `replace` | a complete `pf.problem_definition.v1` payload |

## Choosing the mode

Prefer the mode that expresses the smallest true change.

* **`json_patch`** when you are changing specific values at known pointers,
  removing an element, or moving one. It is the only mode that can express a
  removal precisely: a `merge_patch` removes by writing `null`, which is a
  different statement about intent and a different thing to review.
* **`merge_patch`** when you are setting a handful of scalar fields and every
  change is an overwrite. It reads better than the equivalent operation array
  and it is what a reviewer will find easier to check.
* **`replace`** only when the change is structural enough that a diff would
  be harder to read than the whole document: a new subtree, a re-parented
  node, a different decomposition. `replace` is legitimate; a `replace` used
  to avoid working out a pointer is not.

## Revision discipline

`baseRevision` is the EXACT committed revision you built the change against.
Read it from the active snapshot. An authored revision of 0 becomes revision 1
when the manager first submits the definition; copying that unsubmitted 0 into
an update does not target the active definition. This is a compare-and-swap
guard: a stale update is refused before any other rule is consulted. Never
write the revision you hope is current.

`baseContentHash` is optional and strictly stronger. Include it when the
caller gave you the active document's canonical hash.

**You do not own `/problem/revision`.** A patch may not modify it, a
`replace` payload may omit it, and the manager assigns the next revision
exactly once on a successful update. Any operation whose path is
`/problem/revision` is a defect.

## The interrupt directive

`interrupt` says what should happen to a solve that is already running.

* **`auto`** recommends interruption when topology, model logic, data,
  placement, or execution policy changed. This is the right default and the
  one to use unless the user said otherwise.
* **`always`** always recommends interruption. It also WAIVES three runtime
  rules that would otherwise refuse the update against a running solve: a
  paradigm or binding change (`update.running_paradigm_change`), a placement
  change (`update.running_placement_change`), and a solver engine or kind
  change (`update.running_solver_change`). The waiver is recorded as a
  warning. Use it when the user has said to disturb the solve.
* **`never`** never recommends interruption. It does not make an unsafe
  change safe; it states that the caller will decide. Only use it when the
  user asked for it explicitly, and put the consequence in `warnings[]`.

**`update.running_node_removal` is not waivable by anything.** Removing a
node that has running descendants leaves those descendants with no parent to
report to, and `interrupt: always` does not change that.

## Digests on source edits

A patch that changes a model or data source's `inline` text or `file`
reference MAY omit `sha256`: the manager discards the inherited digest,
resolves the new bytes, and writes the new one. If you supply `sha256`
explicitly it is authoritative and a mismatch rejects the whole transaction,
so supply it only when you have computed it over the exact bytes you are
writing.

An unrelated patch leaves all pins intact. That is deliberate: bytes that
changed on disk under an unchanged file reference produce
`source.hash_mismatch` rather than being silently absorbed. Removing a file
source's digest explicitly is the supported way to request a deliberate
refresh.

## Re-validate the RESULT, through both gates

An update is not checkable on its own -- `pf spec validate` takes a definition,
not a `pf.problem_update.v1`. What you check is the document the update PRODUCES:
apply the payload to the base and run the result through the codec gate and then
through `--deep`.

That second gate is not optional bookkeeping for a patch, because the pointers a
patch most often touches are the ones the compiler cares about:

* a `replace` on a model's `inline` text can break a compile the base passed;
* renaming a MODEL changes the name every `include` of it must use, so a patch that
  renames a child and not the master's include line produces
  `zimpl.compile_failed cause=include_unresolved`;
* removing a data resource, or removing it from a child's `dataRefs`, produces
  `cause=data_unresolved` at the MASTER -- because a master's compile is fed from
  its children's `dataRefs`, so the refusal appears somewhere the patch did not
  touch;
* moving a row out of a constraint region puts it into every child.

None of those is visible at the codec gate. Apply, then run both.

## Scope

Change what was asked and nothing else. An update that also tidies a
description, renames a node, or reformats a model is three changes wearing
one update id, and the reviewer cannot approve the part they wanted without
the parts they did not. If you noticed something else worth changing, say so
in `warnings[]` and leave it out of the payload.

**One distinction the scope rule turns on, because "touch as few pointers as
possible" is not what it says.** Some fields are PROSE ABOUT the document -- a
`description`, a note -- and those are left alone even when a change makes them
stale, with the staleness reported in `warnings[]`. Other fields are a RECORD OF
the document: an `expectedObjective`, a hand enumeration, a recorded oracle. Those
state what the numbers in the document evaluate to, so changing the numbers and
leaving the record behind ships a document that contradicts itself. Revise them in
the SAME update, and say in `assumptions[]` that you did and why.

## Interpreting the request

"The meaning of an update" is a clarification category in the core, and this
mode is where it fires. A user who says "make the capacity bigger" has not
said by how much, and the difference between raising a bound and adding a
resource is a different document. When the change is ambiguous in a way that
changes which pointer you touch, ask.
