# Request: natural_language -- the same shape on a DISCOVERED constellation

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

Request id: `nl_press_shop_discovered_001`. Assumption mode: `defaults_allowed`.

> Same press shop as before, same two lines, same four press-hours. But stop
> pinning machine numbers into the document -- our scheduler decides which boxes
> are free at submit time. Ask for a master and two subproblem services and let it
> place them.

## What a correct response does with this

**`query` placement is the right answer and the snapshot says it executes.**
`placementModes.executable` lists `explicit`, `query`, `spawn` and `auto`, and the
runtime resolves `explicit` and `query`. `type` names the service class asked of
the registry, `count` is how many are wanted, `availableOnly` and `selection` are
left at their defaults because the user stated no preference.

**Everything else is golden 1's, byte for byte in intent.** Same models, same data,
same topology, same boundaries. Placement is a property of a service BINDING, not
of a boundary, so no boundary changes.

**And now the part this example exists for.**

> **`pf spec validate --deep` REFUSES this document, and it is not wrong to.**

The refusal is exact and there is one item per query-placed binding:

    error [placement.deep_requires_explicit]
      /topology/nodes/press_shop/services/priceMaster/placement:
      deep validation requires resolved service ids; this binding uses query
      placement -- make it explicit, or validate without --deep

**Why, and it is worth understanding rather than working around.** A dry run does
not contact a registry, so it cannot resolve a query placement; it mints
placeholder service ids instead. A document's data is keyed by REAL ids --
`subprobs.data` carries them and the block generator matches rows on them -- so a
reviewer that compiled the placeholder graph would report Zimpl errors about ids
the author never wrote. Rather than produce that, the stage refuses WITHOUT
COMPILING ANYTHING. The code is `placement.*` and not `zimpl.*` for exactly that
reason: no authoring rule was broken and no compile unit was built.

**The two repairs, and they answer different questions.**

* Want the deep gate? Make the placements explicit. The same models, the same data
  and the same topology with real ids compile clean -- that document is golden 1.
* Want discovery? Validate without `--deep` and let the placements resolve at
  submit. This document is VALID to the codec and to the ordinary `--dry-run`
  path, and it submits and runs.

**`auto` and `spawn` do not even get this far.** They are refused above the deep
stage, before the projection, because nothing resolves them in a dry run either.
`query` is the only unresolved kind the deep reviewer can meet, which is why it is
the only one with a message of its own.
