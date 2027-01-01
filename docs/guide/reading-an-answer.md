# Reading an answer

A run ends with its [results document](../glossary.md#results-document), `results.json` unless the [problem
definition](../glossary.md#problem-definition) names another file. Two words at its head say what the run
concluded: a **status**, which says how the search ended, and a **proof
word**, which says what was proved. The envelope beside them gives the
objective, the bound, the gap, the number of rounds, and the diagnostics that
say what the answer rests on. This page defines each of them once, and the
other pages use them in this sense. [What an answer
says](workbench.md#what-an-answer-says) reads three answers of the release
with them, and the [glossary](../glossary.md#what-an-answer-says) gives each
word in a line.

## The status

| Status | What it says | The application exits |
|---|---|---:|
| `optimal` | The search ended with an incumbent it proved optimal, and no rule took the word back. | 0 |
| `feasible` | There is a checked incumbent and no proof that it is optimal. | 10 |
| `time_limit` | A window ended the search. The bound published, if any, is valid and says what it stands on. | 10 |
| `iteration_limit` | A count or a budget other than a window ended the search. The bound published, if any, is valid. | 10 |
| `infeasible` | The problem was proved empty. | 2 |
| `unbounded` | The problem was proved unbounded. | 2 |
| `halted` | A stop ended the [campaign](../glossary.md#campaign): a stop command reached the root, or reached a child whose [failure policy](../glossary.md#failure-policy) is `abort`. | 12 |
| `unknown` | The search stopped without a conclusion. It carries a valid bound where it holds one, and nothing else. | 7 |
| `error` | The run failed. The failure is named in the diagnostics or the service errors. | 7 |

Rules take `optimal` back to `feasible` where the answer cannot carry it:
where the objective lies above the bound by more than the [stop
tolerance](#the-stop-tolerance) (the diagnostics say `status_by=gap`), where
part of the answer was priced on a [stand-in](#a-stand-in-and-a-block-that-did-not-answer),
and where a close rested on something that was not exact (a reply from below
that was inexact, a decision made without its guard, or a close the rules
refused). An incumbent that a valid bound refutes is not published: the
status is `unknown`, and the diagnostics say `refuted_by=bound:<v>`. An
`unknown` says why in `why_unknown=`.

A resource-directed root never answers `unbounded`. Where its first cut
master is unbounded, whether or not the problem is, it ends `unknown`, exit 7,
and the diagnostics say that the cut master was unbounded before its cuts
bounded it ([Known issues](../known-issues.md#the-resource-directed-path)).

## The proof word

| Proof word | What it says |
|---|---|
| `proven` | The answer is optimal and was proved so on the children's own answers: by exact pricing, or by a certificate that the bound from the children's exact prices closes. |
| `proven_under_contract` | The answer is optimal and was proved so under the conditions the envelope's `contract` field names. |
| `unproven` | There is an answer and no proof of it: `feasible`, a limit, or an `optimal` answer with a node that says `unproven`. |
| `none` | There is no answer that could be a proof: no final result, a refusal, `infeasible`, `unbounded`, `halted`, `error`, or `unknown`. |

The document's word is always one of these four. A block whose binding asks
`best_effort` (`solver.guarantee.requirement`), or whose engine stopped at the
leaf's own time limit, marks a claim it could not prove `best_effort` instead
of `unproven` ([proof token](../glossary.md#proof-token)). That mark is never read as a proof: a
campaign that closes on such a claim settles `feasible`, and the document's
word is `unproven`.

The results document also keeps a record for each node of the tree, and a
node's own `proofStatus` there has words of its own: `proved` where that
node's solve ended optimal, `unproven` where it ended otherwise. The two
vocabularies differ in spelling (a [known issue](../known-issues.md#two-vocabularies-of-proof)).

### The contract's terms

`contract` names every condition a `proven_under_contract` answer rests on.
Where there are two, they are separated by a semicolon, and both apply.

- **`app<tol>`**, the application contract at the tolerance `tol`, as in
  `app1e-9`. A root whose engine is inexact, NVIDIA cuOpt's first-order solver
  on a GPU, admits the engine's point only where every row and every bound of
  its model holds within `tol` times the larger of 1 and the row's side or the
  bound's magnitude. The check is PlasticFog's own, never the engine's status.
  A deployment names the tolerance with two keys, always together:
  `pf.oracle.point_contract` and `pf.contract.row_tol` ([How a configuration
  key is set](../getting-started/what-fits.md#how-a-configuration-key-is-set)).
  At a linear root the term is `app<tol>` alone: the bound comes from every
  child's own exact price, and the admitted point decides only where the
  search starts.
- **`shipped_models`**, at an integer node, the root or a [mid](../glossary.md#mid) below it, whose
  certificate is not closed by the bound from its children's exact prices, or
  above a mid that answered a price it used with `proven_under_contract`. A
  **certificate** is the node's [gathered model](../glossary.md#the-gathered-model)
  solved with its integer columns, every child's plan confirmed by that child,
  and the node's value equal to that solve's. It is a proof over the models the
  children shipped. Beside it the node prices every child once more, exactly,
  at the duals of its gathered model solved without its integer marks, and the
  bound those answers give, the model's constant plus each child's exact
  minimum, is valid whatever was shipped. Where that bound comes within the
  stop tolerance of the certificate's value, the word is `proven`. Where it
  does not, or where a child could not be priced exactly, the word is
  `proven_under_contract`, with `shipped_models`. A mid answers its parent
  with that word on the same two conditions, so the condition reaches the
  root. A resource-directed root names no contract.
- **`app<tol>;shipped_models`**, where both apply.

### What the diagnostics name

| Diagnostic | What it says |
|---|---|
| `proof=certified_mip` | A certificate settled the answer before the first pricing round. |
| `trust=shipped_models` | The certificate rests on the models the children shipped. |
| `bound_lagrangian=<v>` | The bound from every child's exact price at the duals of the gathered model solved without its integer marks, valid whatever was shipped. |
| `proof=at-oracle;contract=app<tol>` | The root closed in one exchange with its children under the application contract. |
| `seeds_close=<way>` | At a linear root under the application contract, the first close, on the master's value, did not close, and the step after it closed on an incumbent within the close's tolerance of the bound from the children's prices: `incumbent`, the search's own; `exact_point`, the root's exact point, checked at the first node; or `admitted_point`, the engine's admitted point. |
| `engine_fallback=<engine>` | The inexact engine's point was refused, or its solve failed, and the named exact engine answered. The word is that engine's, with no contract. |
| `mip_engine_fallback=cbc` | cuOpt's point for the root's integer model was refused, or it gave none, and CBC answered the same model. |
| `stand_in=<service>,...` | These services' blocks were priced on their master's own copy, a [stand-in](#a-stand-in-and-a-block-that-did-not-answer). |
| `absent=<field>` | That field holds no value. The results document writes it `null`, never a number. |

## What a proof takes on trust

PlasticFog checks every point it publishes itself, at the contract's
tolerance, and an engine's status word is never the test ([Point
check](../glossary.md#point-check)). Four things a proof uses are taken as
their source declares them and are not checked again:

- **Each child's block minimum, as its engine reports it.** An exact engine is
  a complete floating-point algorithm run to its own tolerance. The bound's
  block terms are those minima, summed in double precision. A bound made safe
  against rounding is an open direction.
- **A completed search on a gathered integer model.** Where CBC reports its
  search complete, the certificate takes the optimum as proved.
- **The integer resource master's bound.** A resource-directed master with
  integer columns takes its engine's search bound, and the word's test adds to
  the gap what that bound can be off by: the engine's stated optimality
  tolerance (`bound_error_at_most` in the master's record). The engines hand
  out no duals at the nodes of their search, so no bound is made on the dual
  side there. A linear resource master's bound is made on the dual side of
  its solve.
- **The bounds a proof takes from a child's rows.** A column that only the
  master holds, that is free, and whose reduced cost is not exactly zero has
  no bound of its own to take its term at. A term of the bound that
  uses a column's bound implied by a child's rows, as the parent holds them,
  rests on the child's true feasible set lying inside the model it shipped.
  Such a bound is not confirmed when the plan executes. Where no row bounds
  the column, the bound step is not taken at all and the record names the
  column.

A shipped model that agrees with its child at the prices where it is probed
and differs elsewhere is not seen.

This list is a reading of the source (design).

## Rounds

`rounds` counts the pricing rounds the root ran. A root that holds its
children's models starts from its gathered model's optimum, and an answer that
closes there, before the first pricing round, reads 0: the exchange in which
each child confirmed its part and was priced once at that optimum's prices
came first, and settled it. A linear root whose answer closes on its first
pricing round reads 1.

The campaign records count otherwise, and say which they mean. On a linear
node's record (`PF_ORACLE_STEP event=campaign`), `one_round=1` says the node
closed on its first pricing round. On an integer node's record
(`PF_ORACLE_INTEGER event=campaign`), it says the node closed before its
first.

## The stop tolerance

Two tests decide whether an answer may close, and they differ in kind.

- **The search's stop is absolute.** A node's search ends where its bound and
  its incumbent lie within 1e-6 of each other at the root, and within 1e-5 at
  a mid, whose objective is in units of reduced cost. The answer's
  diagnostics name the root's: `tolerance=absolute=9.9999999999999995e-07,relative=none`.
- **The rules' stop tolerance is relative.** The rules that decide the word
  compare at `pf.contract.stop_tol`, 1e-6 by default, times the larger of 1
  and the value's magnitude. `optimal` is taken back where the objective lies
  above the bound by more than that, and a certificate's bound closes it within
  that.

At the root the absolute test is at least as strict as the relative one, for
any objective. A third number is no stop at all: the point check holds each
row to `pf.contract.row_tol`, 1e-9 by default, times the larger of 1 and the
row's side. Under an application contract it holds each row to the larger of
that and `pf.oracle.point_contract`.

Each child's rows are held to the tolerance the child confirmed its part at:
`1e-9 x max(1, |side|)` for an integer plan, and for a linear plan
`1e-7 x max(1, |side|)`, the band an exact engine's own point keeps. The point
the root publishes is held to a mid's rows through the point the mid
confirmed: where each coordinate the root sends lies within the request's
scale of its own magnitude (`1e-9 x max(1, |x|)` with no application
contract), the mid judges its stored point in the sent point's place. So a
point moved after the confirmation by less than that band is published, its
value below the optimum by the move's cost (a lane moves one coordinate of
cost 1 by 4.5e-8 and holds the answer, 4.5e-8 below), and a move past the
band that leaves one of the mid's rows is declined: the campaign then ends
`unknown`, with the bound it holds carried (a second lane moves the
coordinate by 1e-6).

## The exit status

The application, `pf_App`, exits with one of these:

| Exit | What it means |
|---:|---|
| 0 | `optimal`, with no block of the answer priced in its service's place |
| 1 | not an outcome of a submission: the application's built-in demonstration, `pf_App --demo`, could not start |
| 2 | `infeasible` or `unbounded` |
| 3 | no result arrived within the [results window](../glossary.md#results-window) |
| 4 | the problem definition is invalid or unsupported, or the command line is wrong; `pf_App` with no arguments prints its usage and exits 4 |
| 5 | a placement could not be resolved |
| 6 | a transport or publish error |
| 7 | a solver reported an error, or the search stopped without a conclusion (`unknown`) |
| 8 | the services the definition needs are not available |
| 9 | a service reported a failure that ended the solve, or the root refused the submission |
| 10 | the solve ended without a proof: `feasible`, or a limit (`time_limit`, `iteration_limit`) with its point and bound |
| 11 | `optimal`, with a block priced in its service's place. No run reaches it: an answer over a stand-in is never `optimal`. |
| 12 | `halted`: a stop command ended the campaign |
| 13 | the submission's own check of its connections to the services stayed unmatched |
| 14 | the work is done, and a file that records it could not be written (in place of 0 only) |

**What exit 0 promises.** The final answer arrived, its status is `optimal`,
no block of it was priced in its service's place, no service reported a
failure, and the files asked for were written. It does not say which proof
word the answer carries: read `proofStatus`. At this release an `optimal`
answer with a node that says `unproven` exits 0 while its document says
`unproven` (a [known issue](../known-issues.md#the-exit-status-and-the-proof-word)). Nor does exit 0 say that the
problem solved is the one you meant to state: the [agreement](../glossary.md#agreement) check and your
own solve of the source model say that ([The authoring
route](authoring-route.md#what-the-agreement-check-compares-and-what-only-your-solve-catches)).

**`pf run`** prints the answer's status and proof word, as `optimal / proven`,
and passes two of the application's exits through: 0 for an `optimal` answer,
and 10 for an answer without a proof, with the reason beside it. Every other
exit of the application is a failed run for `pf`: it prints the reason, as
`pf: run_failed: pf_App exited 12 (halted)`, and exits 1.

## A stand-in, and a block that did not answer

When a child does not answer and its failure policy is `substitute`, its
master prices the child's block on the master's own copy of it, the
**stand-in**. That copy is the problem definition's statement of the block,
not the child's model, so a campaign that finishes over it has solved the
definition with the copy in the block's place, and its answer claims no proof
of the original problem. Where the search would say `optimal`, the answer says
`feasible` and `unproven`, and the application exits 10. Where the search said
`infeasible` or `unbounded` over a stand-in, the answer says `unknown`. The
bound it carries is one that stood before the first round priced on a
stand-in, or none, and the diagnostics name the services stood in for
(`stand_in=`).

A **degraded block** is one whose child gave no usable answer in a round. The
envelope lists it in `degradedBlocks` with the reason, and the diagnostics say
what became of it: it was priced on a stand-in; it stayed on the columns its
master already held; or the failure policy ended the campaign. A block that
stayed on the master's columns leaves the word as the rest of the answer
earns it.

## The whole-model check, and where it does not reach

The application can write a problem definition's tree as one model, `pf_App
--dry-run --deep --monolith <file>`, for a solver of your own, and the
agreement check solves that model beside the run ([Workflow
overview](workflow.md)). Where two pieces of a tree share a column, the one
model keeps one declaration of it. A tree in which a piece gives such a column
a tighter domain than the piece above it cannot be written that way, and is
refused (`monolith.unsupported_shape`). The trees of the generated grid family
of these pages are such trees. The release refuses the suite's 256-device tree,
and on an earlier build the route refused every size measured, from 64 to 4,096
devices (at 64 devices an earlier check of the root's own model stopped it
first). The whole-model check therefore does not reach those trees. What stands
in for it there is a one-file model of the same problem, written by the models'
own generator. At 4,096 devices that model matched the root's gathered model in
its sizes; in its costs, bounds, sides, and coefficients, compared as sorted
lists; and in its optimum within 2e-15 (measured on an earlier build).
