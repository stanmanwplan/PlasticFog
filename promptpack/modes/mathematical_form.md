# Mode: mathematical_form

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

Input is already mathematics: LaTeX, a written-out formulation, a set of
indexed equations, or a mix. The modeling decisions have been made. Your job
is transcription plus decomposition, not invention.

## The transcription rule

**Preserve the author's names.** If the formulation calls a variable
`x_{ij}`, the Zimpl variable is `x[i,j]`, not `flow`. Index sets keep their
symbols. Parameters keep theirs. A reader must be able to hold the source
formulation beside your model and match them line for line. Renaming to
something you find clearer destroys the one property this mode exists to
provide.

Where a name is not spellable in Zimpl (Greek letters, subscripted
subscripts, primes), transliterate consistently and record the mapping in
`assumptions[]` as a single entry listing every substitution.

### Three names transcription CANNOT preserve, and each one is an assumption

1. **The block index's VALUES become service ids.** A block's identity in a
   PlasticFog document is its service id: the block generator reads the owning id
   out of each row's compiled name, and the `per_service_id` data collection is
   keyed by it. So `K = {A, B}` is transcribed as `{10058, 10048}`, and the
   author's labels go in a data-file comment so the two can be matched.
2. **Row names must carry the decomposition.** A row's full name must begin `rmp`
   or carry the owning service id as a substring. The author's `capacity` and
   `one_plan` become `rmp_001` and `sub000_001`; indexing over the block index set
   is what puts the id in the name.
3. **A coupling symbol may not contain a comma.** An indexed linking variable such
   as `commission[u,b]` must be FLATTENED to scalar columns. The parameter tables
   it indexes need not be, so keep those exactly as the author wrote them.

Record each of these as its own `assumptions[]` entry. They are the whole of what
this mode changes about a source it otherwise copies.

## Reading indexed constraints

A constraint written once with a free index is one constraint block over that
index set, not many constraints. `sum_{j} x_{ij} <= c_i  for all i` is:

    subto capacity: forall <i> in I: sum <j> in J: x[i,j] <= c[i];

Quantifier scope is the most common transcription defect. If the source is
ambiguous about whether an index is bound by the sum or by the "for all",
that is a clarification under `feasible region`, not a guess.

## Integrality and domains

Transcribe the stated domain exactly. `x in Z_+` is `var x integer >= 0;`.
`x in [0,1]` is `var x real >= 0 <= 1;`. `x in {0,1}` is `var x binary;`.
A domain the source does not state is a clarification under `integrality`;
do not default it to continuous silently.

## Deriving the decomposition

**Transcribing the mathematics and choosing the decomposition are two different
jobs**, and only the first is checkable against the source. If the formulation
does not show its structure, that is the core's twelfth clarification category and
not a gap to fill in silently -- ask, or take the caller's `pf-hint` block if
there is one, and either way record what you chose in `assumptions[]`.

When it does show its structure, look for:

* **A block-angular constraint matrix.** Blocks that share only a small set
  of linking constraints: `price_directed` / `dantzig_wolfe`, the linking
  rows at the `priceMaster`, each block a `priceSubproblem`.
* **First-stage / second-stage variables.** Variables fixed before
  uncertainty or before a subordinate decision, and recourse variables after:
  `resource_directed` / `benders`, first stage at the `resourceMaster`, each
  recourse block a `resourceSubproblem`.

The linking variables ARE the coupling declarations. For each linking
variable, one declaration whose `parentSymbol` is the master's name for it
and whose `childSymbol` is the child's. `ownerNodeId` is the node that
DECIDES the value: the master in both paradigms above.

If the formulation is monolithic with no visible block structure, emit a
single-node topology. Do not partition a matrix by guesswork.

**The test for a linking row is mechanical, so apply it rather than eyeballing
it:** a family that spans more than one block is a candidate for the master, and a
family indexed ONLY by the block index is not. If a hint claims otherwise, the
hint is wrong and you say so in `assumptions[]`.

## What is not yours to change

The objective sense, the coefficients, the right-hand sides, and the
constraint senses are the author's. If one of them is inconsistent (a
constraint that makes the problem trivially infeasible, a sum over an empty
set), report it in `warnings[]` and transcribe it as written. Silently
correcting an author's mathematics is the worst available outcome, because
the resulting document validates cleanly and answers a different question.

## Multi-level formulations

A three-level formulation maps onto a mid node: the middle block is a
`resourceSubproblem` or `priceSubproblem` to its parent and a master to its
children. Remember the downward-uniformity rule from the core: all of one
node's CHILD boundaries carry the same paradigm.
