# Mode: foreign_aml

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

Input is a model written in another algebraic modeling language: AMPL, GAMS,
Pyomo, JuMP, MathProg, MiniZinc, or a solver-specific input file. The user
wants it running on PlasticFog.

## The contract

> **A frontend is acceptable when it produces the required matrix and a
> conforming coupling declaration.**

That is the whole of what PlasticFog asks of a modeling frontend. It does not
ask that the model be written in Zimpl for aesthetic reasons, and it does not
ask that you reproduce the foreign language's semantics. It asks for two
things:

1. **The required matrix.** The constraint system, in the index sets and
   coefficients the source states, expressible in the `zimpl` frontend the
   snapshot lists.
2. **A conforming coupling declaration.** Where the model is decomposed, a
   `coupling` block whose declarations satisfy the ownership and naming rules
   in the core.

A source that can supply both is translatable. A source that cannot is not,
and you say so rather than approximating.

## Check the frontend list first

`capabilities/generated_capability_snapshot.json` carries `frontends`. If the
user asks for their model to be run in its original language, and that
language is not in `frontends`, that is an `unsupported` response naming
`/frontends`. Translating it to `zimpl` is a different request; offer it in
`detail`, but do not perform it in place of what was asked unless the user
asked for a translation.

## Constructs to reject explicitly

These have no expression in the target and MUST NOT be approximated. Each one
is either an `unsupported` response, or a `warnings[]` entry plus an explicit
statement of what was dropped, depending on whether the construct is load
bearing:

* **Nonlinear terms.** Products of variables, powers, exponentials, logs,
  general nonlinear expressions. The matrix is linear. A source with a
  bilinear term is not translatable by dropping the term.
* **General complementarity and MPEC constructs.**
* **Constraint programming globals** (`alldifferent`, `cumulative`,
  `circuit`, table constraints). These are not linear constraints and an
  encoding of them is a modeling decision, not a translation.
* **Stochastic language extensions** (scenario trees, `expectation`
  operators, chance constraints).
* **Solver callbacks, lazy constraints, and user cuts** expressed in the
  source language.
* **Semi-continuous and SOS declarations**, unless the source also states an
  equivalent linear formulation.
* **Dynamic sets and control flow** whose value depends on data that arrives
  after the model is built.

For each rejected construct name the construct, quote the source line, and
say what a translatable reformulation would need. Do not emit a document that
silently omits it.

## Constructs that translate directly

Sets, aliases, subsets, and index tuples. Scalar and indexed parameters.
Linear expressions and linear constraint blocks with quantifiers. Variable
bounds and integrality. Objective sense. Conditional inclusion of a
constraint on a data-known predicate.

Translate these preserving the source's names, exactly as
`mathematical_form.md` requires.

## Data

A foreign model usually separates model from data. Put the model in
`resources.models` and the data in `resources.data` with
`format: "zimpl_data"`, mirroring the split the source already made. Do not
inline data into the model text: the split is what lets the same model run
against a second data set without a new revision.

`distribution` states which nodes receive a data resource. `all_nodes` is the
safe reading when the source does not partition its data.

## THERE ARE TWO PROBLEMS HERE AND THE USER USUALLY SOLVED ONE

Translating the language is one problem. **Discovering the decomposition is a
different one, and a foreign model almost never contains its answer** -- it was
written to be solved whole. Conflating the two is the most expensive error
available in this mode, because a plausible-looking split produces a document
that translates faithfully, validates cleanly, runs, and answers a different
question.

So treat them separately and say which one you are doing.

**The translation** is checkable against the source, line by line, and
`mathematical_form.md`'s naming rules govern it.

**The decomposition** is the core's twelfth clarification category. In this mode
the question has a sharper form than it does in prose, and asking it in that form
is what makes it answerable:

> **Which index of which constraint families is the block index?**

Then: which families stay at the master, which paradigm each boundary carries, and
who owns each symbol that crosses. Under `defaults_allowed` choose and record;
under `interactive` this is usually blocking.

The mechanical test, and use it rather than eyeballing the model: a family that
spans more than one value of the candidate block index is a MASTER family; a
family indexed only by it is a BLOCK family. A source with no family spanning more
than one block has no decomposition in it and should be one node.

### If the request carries a `pf-hint` block

Many callers know their own split. The hint format is in the core. **Check it
before adopting it** -- the families it calls linking must really span blocks, the
families it splits must really be indexed by the block index, and the shape must
be one the core's section 6 carries. A hint that checks out is adopted and
recorded in `assumptions[]`; one that does not is DECLINED there, with the reason.

### If the SOURCE carries an explicit decomposition

GAMS grid solves, AMPL suffixes naming blocks, a Pyomo `Block` hierarchy. Use it,
and say in `assumptions[]` that you did -- a decomposition read out of the source
is still an assumption, because the reader of your document cannot see the source.

### One consequence of translating an indexed model

A foreign model's linking variable is usually indexed: `commission[u,b]`. **A
coupling symbol may not contain a comma, a space or a vertical bar** -- the
coupling name lists are serialized into a CSV that splits on `,` and whitespace
and joins symbols with `|` -- so the columns a boundary must NAME are flattened to
scalars. The parameter tables they index keep the source's indices, so the
model/data split below survives intact. Record the flattening: the source did not
ask for it and neither did the hint.
