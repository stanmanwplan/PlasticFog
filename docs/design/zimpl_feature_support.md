# Which Zimpl features this build actually runs (pass AG2b2)

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

Eighteen Zimpl language features, each written into a MINIMAL flat price/DW
document twice -- once in the master and once in a leaf -- and each run through
`pf_App --dry-run --deep` and then end to end through `tests/e2e/run_document.sh`
against a hand-derived objective. Thirty-five documents, thirty-five deep
verdicts, thirty-five lane runs.

Companion to [`zimpl_authoring_conventions.md`](zimpl_authoring_conventions.md)
(the conventions these documents obey), [`reviewer_conformance.md`](reviewer_conformance.md)
(the reviewer that judged them) and [`corpus.md`](corpus.md) (the goldens).

---

## 1. The rule this table is written under

**"Supported" means it RAN TO ITS ORACLE.** A row says `supported` only when a
real constellation solved that document end to end and printed the number this
memo derived by hand beforehand. Nothing else earns the word -- not a clean
compile, not `--deep` rc=0, not an argument from the grammar.

**"Refused" NAMES THE MECHANISM.** Every non-supported cell quotes the component
that said no and what it said: Zimpl, the block generator, the reviewer, the
solver, or the transport. A reader can check each one.

**NOTHING IS LISTED AS UNSUPPORTED BY HEARSAY.** Where a feature's spelling took
more than one attempt to get right, the attempt that failed is recorded as a
SPELLING error against `zimpl 3.8` and NOT as a capability claim -- see section 4.

---

## 2. The instrument

Every document is the same eight-line problem with one feature added:

* a root `priceMaster` on `dip` and ONE leaf `priceSubproblem` on `highs`;
* two options for that leaf costing 2.0 and 5.0;
* a block row that forces exactly one option and a coupling row that permits at
  most one;
* **hand-derived objective 2.0** -- the cheaper option -- for every document
  except the objective offset, which is 9.0 on purpose.

The feature is inert by construction, so a cell that does not reach 2.0 failed
FOR THE FEATURE and for nothing else.

**POSITION IS A CONVENTION QUESTION, NOT A PLACEMENT QUESTION**, and this is the
one design decision in the harness. Z13: everything OUTSIDE a master's constraint
markers travels to every child, so a feature row written outside them would
appear at BOTH positions and the matrix could not tell them apart. A
master-position row therefore goes INSIDE the markers under an `rmp_*` name --
which is what makes it the master's alone, and what keeps
`zimpl.constraint_region_scope` quiet -- and a leaf-position row goes in the
child template under a `sub*` name.

The documents are `tests/fixtures/zimpl_features/<feature>_<position>/`.

---

## 3. THE MATRIX

`deep` is `pf_App --dry-run --deep`. `lane` is `run_document.sh --expect`.

| Feature | Master | Leaf | Reason, where it is not "supported" |
|---|---|---|---|
| `vif` | **supported** 2.0 | **supported** 2.0 | -- |
| `vabs` | **supported** 2.0 | **supported** 2.0 | -- |
| `sos1` | **REFUSED at solve** | **REFUSED at solve** | see 3.1 |
| `sos2` | **REFUSED at solve** | **REFUSED at solve** | see 3.1 |
| `soft` (`separate`) | **supported** 2.0 | **supported** 2.0 | see 4 on what "soft" means in zimpl 3.8 |
| `implicit` | **supported** 2.0 | **supported** 2.0 | -- |
| `startval` | **supported** 2.0 | **supported** 2.0 | -- |
| `priority` | **supported** 2.0 | **supported** 2.0 | -- |
| `do check` | **supported** 2.0 | **supported** 2.0 | -- |
| `do print` | **supported** 2.0 | **supported** 2.0 | -- |
| objective offset | **supported** 9.0 | *n/a* | a child template carries no objective statement: the master's is prefaced and the campaign replaces it with reduced costs |
| ranged constraint | **REFUSED at solve** | **supported** 2.0 | see 3.2 -- and this is the matrix's sharpest result |
| `defset` / `defnumb` | **supported** 2.0 | **supported** 2.0 | -- |
| `powerset` / `subsets` | **supported** 2.0 | **supported** 2.0 | -- |
| `argmin` | **supported** 2.0 | **supported** 2.0 | -- |
| `param ... default` | **supported** 2.0 | **supported** 2.0 | -- |
| string functions | **supported** 2.0 | **supported** 2.0 | -- |
| `read` + `skip`/`use`/`comment` | **supported** 2.0 | **supported** 2.0 | -- |

**Thirty of thirty-five cells reached their oracle. Every one of the thirty-five
passed `--deep` with rc=0 and no diagnostic**, which is itself worth stating: the
reviewer accepts all eighteen features, so `--deep` is not where any of this is
caught.

### 3.1 SOS -- refused by the SOLVE, at BOTH positions, and the position is a fiction

```
engine=highs; role=price_subproblem_lp; ms=0.020952; status=not_solved
error [solver.failed] "The SYMPHONY engine refused the subproblem solve."
error [solver.failed] "The local subproblem solve failed; the subproblem solver
                       manager has returned to idle."
```

then the campaign times out with no objective.

**AN `sos` DECLARATION CANNOT BE CONFINED TO A MASTER**, and that is measured, not
argued. It is a declaration and not a `subto` row, so it cannot live inside the
constraint markers, so Z13 sends it to every child. `--dump-staging` on the
master-position document shows the `sos` statement in the staged child source
`10058_subprob/sources/10058.zpl`. So both rows of this matrix are the same
experiment, and the leaf is where both fail.

### 3.2 A RANGED CONSTRAINT IS REFUSED IN THE MASTER AND RUNS IN A LEAF

The one clean position asymmetry in the matrix, and the runtime names the reason
itself:

```
error [solver.external_exception]
  "COIN-OR raised an exception while solving the RMP."
  solver=COIN-OR; exception=Range constraints are not yet supported.
                            Please break up your range constraints into ...
error [solver.failed] "The RMP solve failed; the solver manager has returned to idle."
```

`1 <= EXTRA <= 3` inside the master's markers ends the campaign with `app exit:
'7'`, envelope status `error`, objective 0.0 and zero participation. The
identical row in the child template runs to 2.0. **Write ranged rows in leaves,
or break them into two inequalities in a master.**

### 3.3 What a naive leaf row does, and it is the most reusable finding here

The first draft of these documents wrote each leaf-position feature as a SCALAR
`subto sub000_002_feature: ...`. All fifteen leaf documents that had one came
back identically:

```
error [zimpl.block_unassigned] /resources/models/fm_master/source:
  rmp 1038 Pf.zpl: the block generator refused this master's compiled artifacts:
  A non-RMP constraint row does not contain a recognized subproblem service ID.
```

A scalar row's emitted full name carries no id for Z22's substring scan to find.
The same row written

```
subto sub000_002_feature: forall <s> in subprob_ids with card({<s,c> in choices}) > 0 do
  <the feature>;
```

comes out as `sub000_002_feature$10058` and routes. **A row a child owns must be
GENERATED over that level's per-child id set.**

That measurement changed the product: `zimpl.block_unassigned` now NAMES the rows
whose emitted name carries none of the master's ids, and says what to do about
it. The generator's own sentence names no row; the reviewer holds the `.tbl` and
can compute exactly which names lack an id.

---

## 4. The spellings, because four of eighteen took more than one attempt

Recorded so that no cell of section 3 can be mistaken for a capability claim when
it was really a syntax error. Each was resolved against `zimpl 3.8`'s own grammar
(`vendor/zimpl/src/zimpl/mmlparse2.y`) and its own `.zpl` corpus, then verified by
compiling standalone BEFORE any document was authored.

| Feature | What failed | The spelling that works |
|---|---|---|
| `vif`, `sos`, `param default` | `RUN[<"10058","a">]` -- a tuple literal as an index | `RUN["10058","a"]` |
| `vabs` | over a `real` var: `*** Error 183: vabs term not all integer` | it requires an INTEGER term |
| `sos` | `sos c: SOS1 x : 1, y : 2;` | `sos c: type1 priority 1 : x + 2 * y;` |
| `powerset` / `subsets` | `set X := powerset(S);` | `set X[] := powerset(S);` -- both build an indexed set FAMILY, so `card()` must take a member |

**`soft` HAS NO WEIGHTED FORM IN zimpl 3.8, and that is a fact about the language
rather than about this build.** The grammar's constraint-attribute list is
`scale`, `separate`, `checkonly`, `indicator`, `qubo` and `penalty1`..`penalty8`;
there is no `weight`. The matrix therefore exercises `separate`, the nearest
thing to a soft row -- the constraint is separated rather than added up front --
and records that a reader looking for weighted soft constraints will not find
them.

---

## 5. What this memo does NOT claim

* **It does not claim these features are useless anywhere else.** Every verdict is
  about ONE minimal document shape -- a flat price/DW root over one leaf -- run on
  THIS build. A feature refused at a `priceMaster` here may behave differently at
  a resource master, which no cell of this matrix tests.
* **It does not claim the SOS refusal is Zimpl's.** Zimpl compiles all four SOS
  documents; the refusal is at the SOLVE.
* **It does not test `read ... match`.** The `read` cell exercises `skip`, `use`
  and `comment` together. `match` is a fourth option of the same clause and is
  not separately measured, and is therefore not claimed.
* **Passing combinations added ONE row to `tests/e2e/coverage.tsv`, not
  thirty-five.** All thirty-five documents share one combination -- depth 2,
  `price_directed:dantzig_wolfe`, `dip@priceMaster@0,highs@priceSubproblem@1`,
  explicit -- and that row was already proven. The table is a table of
  COMBINATIONS, not of documents.
