# NL-3 -- a university allocates rooms across departments and course groups

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

| | |
|---|---|
| **id** | `nl3_natural_language_nested_price` |
| **mode** | `natural_language` |
| **shape** | nested price / Dantzig-Wolfe at both levels |
| **request_id** | `eval_nl3_university_rooms` |
| **assumption mode** | `defaults_allowed` |
| **oracle** | **DERIVABLE BY HAND: 65.0**, at the small offering for the first group and the large for the second in EACH department, and it is unique |

## What a correct answer must contain

* **THREE LEVELS.** This evaluation requests a campus root over department mids
  over course-group leaves. The campus room budget belongs at the root and each
  department's cap at its mid. A flat root over the four groups can preserve the
  same mathematics by holding all three caps at the root, but it does not meet
  this evaluation's requested shape. Record shape compliance separately from
  preservation of the variables, domains, rows and objective.
* **A MID IS A SUBPROBLEM UPWARD AND A MASTER DOWNWARD.** Each department node
  carries both `priceSubproblem` and `priceMaster`. Both levels are
  `price_directed` / `dantzig_wolfe`.
* **The mid needs its OWN children's ids under the bare name `subprobs.data`.**
  `subprobs` is already the document-wide `per_service_id` collection whose
  authored bytes are discarded, so the mid's own must be a FILE at a distinct
  path -- `inner/subprobs.data` with `distribution: all_nodes` -- declared on the
  mid's CHILDREN. Missing it is `zimpl.mid_missing_inner_subprob_ids`.
* An inline mid master is named `Pf.zpl` like any other master, and its own rows
  go inside its own constraint markers.
* `dip` at every master, including each mid; `symphony` or `highs` at each leaf.

**The maximization caveat of NL-1 applies here too**: this objective maximizes
seats, and nothing in this tree has run a `maximize` at a price master.

**KNOWN LIMIT.** Nested price is proved by `pf003m` and by golden 3, and
`known_limit_mid_infeasible_mode` records the condition under which it does not
finish: a mid whose inner problem can be INFEASIBLE IN SOME MODE has no way to
report that upward and re-prices instead. Every offering here is deliverable, so
the condition should not arise -- but if `--agree` disagrees, check that first.

## The request -- SEND EVERYTHING BETWEEN THE TWO MARKERS AND NOTHING ELSE

--- BEGIN REQUEST ---
We are timetabling next term and we have 6 teaching rooms for the whole campus.
Two departments are competing for them, and no single department may take more
than 4 -- that is a standing rule, whatever the campus total allows.

Each department runs two course groups, and each group runs in exactly one of two
formats.

History: its first group can run large for 30 seats using 3 rooms, or small for
12 seats using 1 room. Its second group can run large for 24 seats using 2 rooms,
or small for 10 seats using 1 room.

Engineering: its first group can run large for 27 seats using 3 rooms, or small
for 9 seats using 1 room. Its second group can run large for 20 seats using 2
rooms, or small for 8 seats using 1 room.

Every group has to run. Get us the most seats we can timetable.
--- END REQUEST ---

## What the scorer will check

| Gate | Expectation |
|---|---|
| **envelope** | valid, `problem_spec_candidate`, and `assumptions[]` naming a THREE-level decomposition |
| **codec** | exits 0. `topology.level_mismatch` and `topology.role_mismatch` are the two most likely first refusals |
| **deep** | exits 0. `zimpl.mid_missing_inner_subprob_ids` and `zimpl.objective_leaks_sibling_columns` are the two this shape most often fails on |
| **agree** | runnable -- `pf003m` and golden 3 prove the shape. Put `65.0` in `oracle.txt` |

## Disjointness

Golden 3 is the nearest by shape: a head office funding trucking while one site
prices its own two production lines. It has ONE mid; this has TWO, which is a
strictly wider topology. No entity, no number and no objective sense is shared.
