# Mode: legacy_zimpl

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

Input is Zimpl the user already has, often written for a flat single-solver
run, sometimes carrying PlasticFog-era annotations. The model text is
largely correct already. The work is deciding what the decomposition is and
writing the document around it.

## What you keep

Keep the model text. It compiles today. Reformatting it, renaming its
symbols, or reordering its declarations creates a diff the user cannot review
against the model they know. If a change is genuinely required (a symbol the
coupling must name does not exist), make that one change and list it in
`assumptions[]`.

## The constraint-block directives

The legacy OverallProblem listener recognizes two directive lines and
recognizes them only as EXACT lines:

    #@begin_constraints
    #@end_constraints

The validator rejects, by design:

* a begin directive on the first line of the model;
* leading or trailing text on either marker line, including whitespace;
* an unpaired marker;
* reversed markers (end before begin);
* nested marker regions.

If the source carries malformed markers, fix the markers and record it.

**If the source carries NO markers, you must ADD them.** Their absence is legal in
the flat single-solver model the user hands you, because nothing is prefaced
anywhere. It is a defect the
moment the model is decomposed -- section 5 of the core has the mechanism, and the
symptom is

    Name "run" already in use

Put the markers around the rows that are the master's alone, and record the
addition in `warnings[]`.

## Ownership is the decision this mode turns on

A flat Zimpl model has no boundary, so it has no owner. Splitting it means
deciding, for every symbol that will cross the new boundary, which side
DECIDES it and which side RESPONDS to it. That decision is
`ownerNodeId`, and it is the most common defect in a legacy conversion.

The rules, restated because this is where they get broken:

* `ownerNodeId` must name the **parent or the child of the boundary the
  declaration sits in**. Naming a sibling, a grandparent, or the root because
  "the root owns everything" is `coupling.owner_outside_boundary`.
* In `price_directed` / `dantzig_wolfe`, the master holds the linking
  constraint and prices it; the master is the owner.
* In `resource_directed` / `benders`, the master allocates the resource and
  the child takes the allocation as fixed; the master is the owner.
* Owner is not "who has more of the symbol in their model". A child whose
  model mentions a linking symbol fifty times still does not own it if the
  master decides it.

If the source model genuinely does not settle who decides a symbol -- both
sides constrain it and neither is obviously the allocator -- that is a
clarification under `decomposition ownership`, and it is blocking. A guessed
owner produces a document that validates and coordinates the wrong way round.

## Coupling mode

**The mode follows the PARADIGM, not your preference.**

* **A PRICE boundary uses `authoring_convention`.** The interface is the
  `<var>$<child>$<option>` full-name contract the model text already encodes, and
  nothing in the runtime consumes coupling declarations on a price boundary -- the
  coupling stamps are emitted on resource boundaries only. A `side_declaration`
  list there is visible in the document and ignored by the runtime, which is worse
  than no list: it reads as a contract and is not one.
* **A RESOURCE boundary uses `side_declaration`**, and must: there is nothing in
  the model text for a discovery convention to find. One `kind: variable` entry
  per crossing symbol, plus the `epigraph` entry.

That does not make ownership invisible on a price boundary. It makes it a property
of the ROW NAMES, which is the next section.

## Promotion chains

A symbol that crosses more than one level uses a promotion chain: one stable
promotion `id`, and the ordered roles `origin`, zero or more `pass_through`,
and `terminus`. Chains must be contiguous, unbranched, correctly ordered, and
semantically consistent. A two-level split needs no chain; do not add one.

## Data files

Legacy Zimpl usually reads `.data` files by relative path. Those become
`resources.data` entries with `source.file`. Paths must remain relative,
must not contain `..`, and must not have empty components; they resolve
against the document's source root. A path that escapes the source root is
rejected, and rewriting it to escape by another route is not a fix.

## Splitting the model text

When one flat model becomes a master model and a child model, the master half must
be a complete, compilable Zimpl program: its own sets, its own parameters, its own
variables. A price child's half is compiled after the master's declarations, so it
keeps only what is the child's own -- its rows, and anything only it declares --
and repeats none of the master's declarations, which would then be declared twice.
(A resource-directed child is compiled alone, and is complete like the master.)
Read the master half back as if it were the only file you had, and the child half
as if the master's declarations stood above it -- and then run
`pf spec validate --deep`, which compiles both and is the only thing that
actually knows.

**Four changes a conversion almost always has to make. Record each one.**

1. **The linking row moves and is RENAMED.** The row that spans more than one
   block becomes `rmp_<nnn>` and goes inside the constraint markers. The user's
   name for it cannot survive: a row's full name must begin `rmp` or carry the
   owning service id.
2. **The per-block row moves and is RENAMED.** It becomes `sub<nnn>_<mmm>` in the
   child template, indexed over the block index set, which is what puts the
   service id in its compiled name.
3. **The block index set is READ FROM `subprobs.data`** rather than declared as a
   literal. It has to be: the `per_service_id` collection is what the listener
   narrows to one id at each child, and the objective's scoping guard depends on
   that narrowing. A literal set is identical at every level and the guard is
   vacuous.
4. **A parameter indexed over the block index set must be re-indexed over
   something that does NOT narrow.** `param c[ROUTES * PLANS]` breaks at a child,
   where `ROUTES` holds one id and the table still carries values for the others.
   Spell out the pair set as a literal and index the tables over that.

Two guards are additions rather than changes, and they alter neither the feasible
region nor the objective: `with <s> in <the narrowed ids>` on the objective, and
`with card({...}) > 0` on the per-block row. Say so in `warnings[]` rather than
letting a reviewer find them in the diff.
