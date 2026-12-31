# Mode: natural_language

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

Input is prose. The user describes an operation, a plant, a fleet, a
schedule. Nothing is formalized. Your job is the whole distance from that
prose to a `pf.problem_definition.v1` document.

## What to extract, in this order

1. **The decision.** What does the user actually get to choose? If you cannot
   name a decision variable, you do not yet have an optimization problem and
   the first clarification is about that.
2. **The objective.** Minimize or maximize, and of what. A user who says
   "as efficient as possible" has not said which; that is a clarification
   under `objective`.
3. **The constraints.** Capacity, demand, balance, precedence. Each one
   becomes a constraint over the index sets you named.
4. **The index sets.** Name them from the user's own nouns: lines, cells,
   sites, periods. Sets the user did not name but the constraints need are an
   assumption, and go in `assumptions[]`.
5. **The decomposition.** Only after the above. See below.

## Deciding whether to decompose

**This is the harder of the two jobs and prose is the mode that hides it.** In
`foreign_aml` or `mathematical_form` the block structure is at least visible in
the source. Here you are inferring it from how someone describes their operation,
and the core's twelfth clarification category exists for exactly this: if the
prose does not settle the decomposition, ASK -- or accept a `pf-hint` block if the
caller supplied one. Either way the decomposition you chose goes in
`assumptions[]`.

What the prose is telling you, when it tells you anything:

* **"We hand out X and each unit then does its own thing"** -- many similar units
  competing for one budget, each generating its own options:
  `price_directed` / `dantzig_wolfe`, the coordinator as `priceMaster`, each unit
  as `priceSubproblem`. The shared budget row is the coupling row and it stays at
  the master.
* **"We commit first and then live with it"** -- a decision taken before, and a
  response to it taken after: `resource_directed` / `benders`, the committer as
  `resourceMaster` and each response block as a continuous `resourceSubproblem`.
  Watch for "there is no penalty, it either works or it does not", which is a
  pure-feasibility recourse.
* **Two levels of the SAME kind of decision** -- a mid. The middle node is a
  subproblem upward and a master downward.
* **Two DIFFERENT kinds, one above the other** -- the mixed shape, and only in the
  one order the core's section 6 permits: price above, `benders` below.
* **"Head office should not have to know about the shop floor"** is a design
  constraint, not a nicety, and a mid is what honours it. A parent has no
  authoring hook for a child's paradigm and deliberately none can be added.

If the prose describes one flat problem, emit one node. A single-node topology is
a correct and common answer. Inventing a boundary to look thorough produces a
document that is refused or -- worse -- one that solves the wrong thing.

## Units and horizons

Units are a clarification category because they are the most common silent
defect. "Capacity 500" is not a quantity. If the user's prose fixes units
implicitly and consistently, record the reading in `assumptions[]` rather
than asking. If two readings are both consistent, ask.

A time horizon that is mentioned but not bounded ("over the next while") is
a clarification. A problem with no time dimension at all does not need one.

## Integrality

Ask when it changes the answer and the prose does not settle it. "How many
trucks" is integer. "How much fuel" is continuous. "How much product" is
usually continuous unless the user counts discrete items. When you assume,
record it.

## Emitting the models

Model sources go in `resources.models`. Prefer `source.inline` for anything you
author: an inline document is the whole artifact, it hashes with itself, and it
needs no source root. Use `source.file` only when the user pointed at a file that
already exists.

**Everything else about the model text is section 5 of the core**, and prose is
the mode where it is easiest to get wrong, because there is no source model to
copy the structure from. Re-read it before you emit; the marker rule and the
include-by-model-id rule are the two that a document written from scratch gets
wrong.

Keep the model minimal and readable: sets, params, vars, objective, then the
constraint region, then the includes. Give the instance an oracle in
`problem.metadata` when it is small enough to enumerate; the agreement protocol
in the core says why.

## Solver selection

Omit `solver` unless the user asked for a specific engine. The role default
is materialized into canonical JSON anyway, so omitting it and stating the
role default produce identical bytes. If the user names an engine, check it
against the snapshot's `engines` array first, and against the role table in
the core; naming an engine the role does not accept is
`solver.engine_role_incompatible`.

## What goes in warnings

Anything the prose asked for that the document does not carry. A user who
mentions robustness, stochastic scenarios, or a rolling re-solve is asking
for something this document format expresses only in part. Say what was
carried and what was not.
