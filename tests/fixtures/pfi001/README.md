# pfi001 -- the ALL-INLINE price fixture

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

**Every model in this fixture is INLINE. There is no `.zpl` file in this
directory, and that absence is the point.** `Pfi_001.problem.json` carries both
Zimpl sources in `resources.models`, the way a document emitted by a model
generator carries them, and the lane `tests/e2e/run_inline.sh` runs it end to
end against the hand-derived oracle below.

The graph builder gives an all-inline document two defaults. Without them an
all-inline master would reach the compiler with an EMPTY `entryFileName` and
the compiler facade would reject the request before Zimpl ran; with them the
runtime executes such a document. The two defaults are what this fixture
exercises:

| The model | Its source-code file name |
|---|---|
| an inline **master** | `Pf.zpl` |
| an inline **child** | `<modelId>.zpl` -- here, `pfi001_child.zpl` |

`Pf.zpl` because the RMP service hardcodes that basename for its `Pf.tbl` /
`Pf.mps` outputs, and because it is the name every file-sourced fixture already
installs its root model under. `<modelId>.zpl` because that name is what the
MASTER receives the child's template under, which makes it the name the
master's `include` line has to match -- so **an inline document includes its
children by MODEL ID**. See [`docs/design/inline_models.md`](../../../docs/design/inline_models.md).

## The shape

```
    app --> ovr --> root (RMP service 1038, priceMaster, dip)
                      |                    |
                      v                    v
              A (Sub 10058, highs)  B (Sub 10048, highs)
```

Flat, price-directed, two leaf subproblems, one coupling row. The service ids
are the ones the standing constellation provides (`rmp` = 1038, `sub1` = 10058,
`sub2` = 10048), so the placements are EXPLICIT and resolve against the register
service exactly as `pfe001`'s do.

## THE ORACLE -- 8.0, derived by hand

There is no flattened monolith `.zpl` for this fixture **by design**: a monolith
file would be a model file, and this fixture exists to have none. The instance is
four combinations wide, so the enumeration below is not a sample -- it is the
complete solution of the problem, and it is the oracle
`tests/e2e/assert_inline.sh` compares against.

**The instance.** Each child picks EXACTLY ONE of its two options
(`sub000_001` in the child template). The root pays `root_cost` and the option
consumes `resource_use` of a single shared resource of capacity `cap = 3`
(`rmp_001`, the one coupling row).

| child | option | root_cost | resource_use |
|---|---|---|---|
| 10058 (A) | `a1` | 2.0 | 3 |
| 10058 (A) | `a2` | 5.0 | 1 |
| 10048 (B) | `b1` | 3.0 | 2 |
| 10048 (B) | `b2` | 8.0 | 0 |

`cap = 3`, from `rmp.data`.

**The enumeration.** Two children with two options each is four combinations,
and every one is listed:

| A | B | cost = cost(A) + cost(B) | use = use(A) + use(B) | use <= 3 ? | feasible cost |
|---|---|---|---|---|---|
| `a1` | `b1` | 2 + 3 = **5** | 3 + 2 = **5** | **NO** (5 > 3) | -- INFEASIBLE |
| `a1` | `b2` | 2 + 8 = **10** | 3 + 0 = **3** | yes | 10 |
| `a2` | `b1` | 5 + 3 = **8** | 1 + 2 = **3** | yes | **8** |
| `a2` | `b2` | 5 + 8 = **13** | 1 + 0 = **1** | yes | 13 |

**The minimum over the feasible rows is 8.0, at (`a2`, `b1`), and it is
UNIQUE**: 8 < 10 < 13, with no tie. The optimal solution is
`PICK$10058$a2 = 1` and `PICK$10048$b1 = 1`, every other `PICK` zero.

```
ORACLE = 8.0
```

## Why the coupling BINDS, which is what makes this a decomposition test

Each child's own cheapest option consumes more of the shared resource than the
pair can afford. A alone would take `a1` (cost 2) and B alone would take `b1`
(cost 3), for a total use of 3 + 2 = 5 against a capacity of 3: **independent
parallel solves produce an INFEASIBLE pair.**

The uncoordinated sum of the per-child minima is 2 + 3 = **5**, which is
strictly BETTER than the true optimum of **8.0** and is unreachable. That gap is
what makes this a decomposition test rather than an arithmetic one: **a run that
failed to coordinate could not land on 8.0 by accident**, and a run that priced
nothing distributed could not either.

Note also that the optimum is not either child's own second-best pairing taken
greedily -- A gives up 3 (from `a1` to `a2`) so that B can keep `b1` and save 5,
which is a trade only a coordinated price can find.

## Why the objective alone proves nothing

DIP prices an unanswered block locally with its internal CBC fallback, and that
fallback would reproduce 8.0 exactly. A correct objective is therefore NOT by
itself evidence that anything is distributed. `assert_inline.sh` asserts
participation as EQUALITY -- both children published, and published the same
number of times -- exactly as `assert_pfe001.sh` does, and it asserts the
inline-specific facts separately.

## Files

| File | What it is |
|---|---|
| `Pfi_001.problem.json` | the document. **Both models are inline**; the three data resources are `file` sources beside it |
| `subprobs.data` | the two child service ids, `per_service_id` |
| `rmp.data` | `cap = 3` |
| `choices.data` | the four (child, option, cost, use) rows tabled above |

**There is deliberately no `*.zpl` here.** A `.zpl` file appearing in this
directory would mean the fixture had stopped being all-inline.

## The lane

```
tests/e2e/run_inline.sh --domain 260 --inforepo-port 12360
```

It stages the six constellation directories, copies the three `.data` files and
the document into `app/`, **installs no model file at all**, and submits with
`--source-root` pointing at the staged `app/`. It is matrix lane `I1` in
`tests/tools/lanes.txt`.
