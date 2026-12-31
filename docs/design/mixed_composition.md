# Mixed composition: a price-directed parent over a resource-directed child

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

This memo records ruling D12 as BUILT in the N6 pass: the one composed shape
this runtime executes, why it is scoped the way it is, what it refuses, and the
sketch for the mirror shape that remains on the roadmap.

The claim the pass set out to test is a single sentence, and everything below
is either its implementation or its evidence:

> **A node's decomposition paradigm is a LOCAL decision. Its parent neither
> knows nor cares.**

---

## 1. The shape, and the two conditions that scope it

```
    app --> ovr --> plant  (RMP 1038, PRICE master)          level 0
                      |                       |
                      v                       v
             L (Sub 10058)              M (RMP 1048)         level 1
                                          |         |          price UP,
                                          v         v          RESOURCE DOWN
                              R1 (Sub 10048)   R2 (Sub 10038) level 2
```

`M` is a mid: a price-directed subproblem to `plant`, and a resource-directed
(Benders) master to `R1` and `R2`. The fixture is `tests/fixtures/pf005x/` and
the lane is `tests/e2e/run_nested.sh --mixed-lane`.

`resourceBoundaryIsExecutable()` in `pf_ProblemGraph_Builder.cpp` is the single
place the scope is spelled, and it now admits two shapes rather than one:

| Condition | Flat (N5b) | Factory (N6) |
|---|---|---|
| paradigm `resource_directed` AND binding `benders` | yes | yes |
| the CHILD is a leaf subproblem | yes | yes |
| the parent is a master and is **nobody's child** | yes | -- |
| the parent is a **MID**, and the boundary ABOVE it is **price-directed** | -- | yes |
| the recourse is **pure feasibility** | n/a | yes |

Everything else keeps every note it had. A resource boundary ABOVE a resource
boundary -- a nested-resource tree -- runs only where it meets the predicate
docs/design/benders_binding.md states (s7.1: the child a leaf or a mid that
can certify, the parent a master or a mid whose own parent couples by Benders);
any other is refused, and `pf_RefusalInventory_Tests` entry 12 holds that
conditional refusal.

---

## 2. What executes, mechanism by mechanism

### 2.1 The branch, and where it sits

`runMidInnerCampaign()` decodes the parent's reduced costs into
`(name, value)` pairs and then branches:

```
    if (m_ResourceMode) return runMidBendersCampaign(reducedCostsByName);
```

That line is placed at the last point where both paradigms still want the same
thing. Everything above it is paradigm-free -- a price vector arrived and was
decoded -- and everything below it is Dantzig-Wolfe. Nothing above the branch,
and nothing in the reply path below either campaign, mentions which side was
taken.

### 2.2 The injection

`pf_BendersMaster::injectObjective()` replaces the master's objective with the
parent's reduced costs on name-matched linking columns and **zero on every
other column**, the epigraph included. The order matters and is a property of
the code rather than an assumption: every column is zeroed FIRST, then the
prices are placed, so a column the parent stopped pricing this round falls back
to zero instead of keeping last round's price.

This is the D8 injection ruling applied to a Benders master instead of a DIP
one. Pricing the mid's own native objective would return a column that is WRONG
rather than merely suboptimal, and `M_rmp.zpl` carries a deliberate native cost
of 10 on `m2` so that a failure to zero it changes the answer instead of hiding.

A name that matches no column is an ERROR, not a skip: it means the parent and
the mid disagree about the interface, and pricing the rest would answer a
different question than the one asked.

### 2.3 The upward interface

A price mid gets its interface set structurally, from `genBlockFile()`'s
"columns belonging to no child block". A resource master runs no block
generator -- it has no blocks -- so the set comes from DECLARED data: it is
**the symbol set the parent's stub declares for this mid**, expanded over the
mid's own compiled column names.

That set already exists at build time. The interface-closure rule (s2.3 of
`mid_node_runtime.md`, code `topology.mid_interface_unresolved`) computes it in
order to check that the mid's master half declares every name the parent will
price; the builder now stamps it on that same master half as
`pf.upward_interface_symbols`, and `pf_UpwardInterfaceNames()` expands it
against the compiled `.tbl` at run time. A symbol that compiled to no column
contributes nothing -- at depth 4 a mid's master half declares its
grandparent's symbol too, and Zimpl drops a variable that is in no row.

**Neither of the two obvious alternatives is right, and one of them was shipped
(S-011).** Keying the reply on the names that ARRIVED drops the chosen column
exactly when its price was zero -- which is when it is cheapest and most likely
to have been chosen -- and drops everything in Phase I, where nothing arrives.
Keying it on the mid's own coupling `masterName`s sends the names of this
node's contract with its CHILDREN: `g1`, `g2`. The parent has no column for
those at all. `pf_DecompApp::buildVarForBlock()` fails to map the first one and
abandons the WHOLE column -- the interface entries already accumulated
included -- so every reply the mid sent was discarded and DIP priced the block
from the parent's local stub instead. The corpus config `d3-dwben-cbc-clp`
reported a confident 5.0 against a hand and monolith optimum of 6.0 while the
mid was answering correctly every round.

Their union, which is what the code did until S-011, is not a repair of either:
it contains the downward names, so it fails the same way. Every arrival is a
member of the declared set by construction -- the parent prices only columns of
its own rows, whose symbols its stub declares -- so the arrival leg had nothing
to add, and a name outside the set is now refused rather than absorbed.

A declared interface column the incumbent does not mention is sent as **zero,
not omitted**: the master solved and that column took the value zero, and
sending it is what keeps the parent's column complete.

### 2.4 The round cap

`innerSolvePolicy` maps onto `pf_BendersConfig::iterationLimit` -- Benders
ROUNDS -- exactly as it maps onto DIP's `TotalPriceItersLimit` on the price
path. `converged` imposes nothing. Truncation is MEASURED, not inferred: a
limit was imposed AND the loop consumed it AND the outcome was
`IterationLimit`. A campaign that converged inside its budget is not truncated
even under a bounding policy.

### 2.5 A fresh master per pricing event

Each pricing event builds a new `pf_BendersMaster`, for the reason the price
path builds a fresh `pf_DecompApp`: the parent's new prices are a new problem,
and a master still carrying the previous objective's incumbent would answer the
previous question.

The cuts are discarded with it, and that is a deliberate v1 choice. A
FEASIBILITY cut is objective-independent -- it cuts off allocations whose
recourse is infeasible, which the parent's prices cannot change -- so carrying
them forward would be a sound warm start worth roughly one round per pricing
event. It is not done because a carried pool is only sound while the recourse
models are unchanged and nothing in this build tracks that. Roadmap item.

---

## 3. Pure-feasibility recourse, and why it is a rule rather than a limitation

**In v1 the epigraph carries a zero objective coefficient.** The reason is not
caution:

The mid is pricing a column at its PARENT's prices. A nonzero epigraph cost
would fold the mid's own recourse cost into that same number, at a weight no
document states, and the parent would receive a mixture reported as a price.
Nobody chose that weight, and no field exists in which to choose it.

The rule is enforced at two levels, and they are deliberately not the same
check -- the same two-level split N5b used for integer recourse:

| Where | What it sees | Diagnostic |
|---|---|---|
| `pf_ProblemGraph_Builder` | the model TEXT: does an objective statement mention the epigraph symbol? | `boundary.recourse_cost_not_supported` |
| `runMidBendersCampaign()` | the COMPILED model's objective coefficient on the epigraph column | refusal naming the roadmap item, `PF_RESOURCE_REFUSED` on stdout |

**The document-level rule is a PROXY, and the word is used exactly as N5b used
it.** `pf_ModelObjectiveMentionsEpigraph()` strips Zimpl comments, takes each
`minimize`/`maximize` statement up to its `;`, and looks for the epigraph
symbol as a whole token. That catches the case an author writes on purpose. It
does not catch a model that reaches the epigraph through a set expression or an
alias. The COMPILED-model check is the authoritative one, and it is the one
that cannot be evaded.

The optimality cuts still arrive, are still derived, and are still installed.
They bound a variable the objective does not pay for -- which is precisely what
"the recourse is a feasibility test" means, and `pf005x` proves it: robot R1's
recourse costs 1 at the chosen allocation, an optimality cut certifies it, and
the oracle is 5.0 with that 1 charged to nobody.

---

## 4. The oracle, and why 4 is the number that matters

`tests/fixtures/pf005x/Pf_005x_mono.zpl` is the hand-flattened monolith,
CLI-compiled with the vendored Zimpl (Variables: 8, Constraints: 9, Non Zeros:
16) and solved with the vendored SYMPHONY (`Solution Cost: 5.0000000000`),
cross-checked with the vendored cbc (`Optimal - objective value 5.00000000`).
Both return `PICK_m2 = 1, PICK_l1 = 1`.

The monolith drops `pf_theta` and does NOT charge the robots' objectives,
because in the distributed system the epigraph carries no cost. A monolith that
charged it would be solving a different problem and the mismatch would read as
a decomposition defect rather than as the oracle's own error.

By hand:

```
  R1: x1 + 2*g1 >= 3, x1 <= 1.  g1 = 0 needs x1 >= 3 > 1  -> INFEASIBLE
                                g1 = 1 needs x1 >= 1      -> feasible, cost 1
  R2: identical in g2.
  Link: g1 = g2 = [mode m2 chosen]      -> mode m1 is infeasible

  (m1,l1)  use 2 > 1        infeasible (capacity)
  (m1,l2)  cost 1 + 3 = 4   infeasible (robots)
  (m2,l1)  cost 4 + 1 = 5   FEASIBLE   <- minimum, unique
  (m2,l2)  cost 4 + 3 = 7   feasible
```

**4 is the near miss, and it is the whole point.** It is feasible for the
root's own rows alone, and it is exactly what a mid that ignored its robots
would report -- with every participation count green. The oracle and the near
miss differ by precisely the composition, which is what makes the objective
check evidence rather than arithmetic.

---

## 5. The composition invariant, asserted rather than assumed

`assert_mixed.sh` section 5 requires the ROOT's own streams to contain **zero**
resource vocabulary across eleven terms: `PF_CUT`, `PF_BENDERS_BOUND`,
`PF_CUT_SENT`, `PF_RESOURCE`, `feasibility_cut`, `optimality_cut`, `pf_theta`,
`RESOURCE_ALLOCATION`, `RESOURCE_RESPONSE`, `resource_directed`, `benders`.

"The parent neither knows nor cares" is a claim about what the parent can be
observed to say, so it is checked by reading what the parent actually said.

**One line is excluded, on evidence.** Every `pf_RmpService` process prints
`m_Topic_ptr->getTopic()->get_name() = RESOURCE_RESPONSE` at startup, because
the binary creates that DDS topic unconditionally -- before any module has
arrived, when the process does not yet know what problem it is being given. The
exclusion is justified by measurement rather than by assertion: the identical
line appears in the `rmp.out` of a **pf003m** run, a purely price-directed
topology in which no resource node, boundary or binding exists anywhere. A
marker that appears where no resource anything exists cannot be evidence that
this run's root learned something. The exclusion is by EXACT LINE, so a stray
`RESOURCE_RESPONSE` anywhere else still fails.

The harness makes the same statement structurally: the mixed lane reuses
`run_nested.sh`'s staging, launch order and service map unchanged. A harness
that needed its own because a node three levels down solves by cuts would have
been evidence against the invariant.

---

## 6. Failure, composed

`pf005x-degrade` kills R1 before the solve. The chain, each link asserted
separately:

1. **R1 is silent.** M's Benders round collects no response and times out.
2. **M ABORTS.** Substitute is invalid for a resource child -- there is no
   surrogate for a cut -- so M does not manufacture one.
3. **M reports at the composed path.** The status carries scope
   `subproblem:1048/subproblem:10048`. A mid prepends its own segment to a
   failure it OWNS, exactly as `relayChildStatus()` does to one it relays, so
   an owned and a relayed failure are spelled identically by the time the
   application reads them. Without the prepend both would read
   `subproblem:10048` and be attributed to the ROOT's block numbering.
4. **M does not answer its parent.** An aborted campaign publishes no column.
5. **The ROOT resolves M by the ROOT's own policy** -- `substitute`, from the
   `plant_to_line_m` boundary -- and reports `provenance.pricing = "mixed"`
   with the substituted block naming service 1048.
6. **The oracle still holds**, because `Sub_01.zpl` replicates the one fact the
   local pricing needs. Ruling P3 makes Substitute sound only for a block whose
   data is replicated; the fixture that sets Substitute is the fixture that
   earns it, and the replication row is inert in the main lane because the root
   never re-checks a column a subproblem returned.

The two decisions -- M's about R1, and the root's about M -- are INDEPENDENT,
and that independence is the property the nested fault matrix
(`--degrade C1`) exists to exercise on the price path as well.

---

## 7. The mirror shape: resource-over-price, and the cut-extraction sketch

A **resource-directed parent over a price-directed child** is refused
(`pf_RefusalInventory_Tests` entry 1). It is not refused because it is
incoherent -- it is a real and useful shape -- but because the runtime has no
path for it. The sketch, for the pass that builds it:

The parent publishes an ALLOCATION, not prices. The child is a mid whose own
children are priced. So the mid must answer an allocation with a **cut**, and
the cut has to come from somewhere:

* **Fix the allocation** into the mid's own master by equal bounds, exactly as
  a leaf recourse does today (`pf_FixVariablesByAllocation`).
* **Run the inner Dantzig-Wolfe campaign to convergence** under that fixing.
  The converged inner master is an LP over the columns generated, and its
  optimal DUALS on the rows that carry the fixed allocation are the multipliers
  a Benders cut needs.
* **Feasibility** is the hard half. An inner campaign that cannot converge
  under the fixing has not proved infeasibility -- it may simply have run out
  of columns. A Farkas ray from the inner MASTER certifies infeasibility of the
  restricted master, not of the true subproblem, so the cut would be valid for
  a relaxation and invalid for the problem. That gap is the reason this is a
  roadmap item and not an afternoon: the honest options are to prove the inner
  pricing problem infeasible directly, or to declare the shape supported only
  when the inner problem is known feasible for every allocation the parent can
  send.
* **The epigraph** would then be bounded by the inner campaign's objective,
  which is a real recourse cost -- so this shape needs the recourse-cost
  promotion decision resolved before it can be sound.

The two roadmap items are therefore coupled: resource-over-price requires
recourse-cost promotion, and neither is a v1 concern.

---

## 8. Findings this pass's composition surfaced

Both were pre-existing, both were invisible to every lane before this one, and
both were found by the runtime refusing to work rather than by a wrong answer.

**T1-F12 -- a resource mid's upward face refused its own setup.**
`resolveMidGuard("setup_successful")` reported whether a `pf_DecompApp` and a
block-file column map existed. A RESOURCE mid produces neither, and correctly
so: `setupRmp()` branches before `genBlockFile()` precisely because a Benders
master has no blocks and no column-generation application. The guard read
false, the upward face refused its own mirrored `cmd_SETUP` in `st_NONE`, and
the mid then rejected every reduced-cost vector its parent sent. The symptom
was a root that timed out with a composed mid sitting idle having announced
itself perfectly. The guard now asks what it always MEANT -- is this node
prepared to price a column? -- and each paradigm answers with its own artifacts.

**T1-F13 -- an aborted inner campaign answered anyway.** A mid whose child
failed under an ABORT policy escalated the abort correctly and then read DIP's
incumbent and published it to its parent as a priced column. The parent had no
way to know: it received a well-formed reply, reported
`provenance.pricing = "distributed"` -- truthfully, from its own side -- and
declared the result optimal. The one thing an operator most needs to be told,
that a subtree gave up, was the one thing nothing said. A mid now falls silent
after an abort and lets its parent apply the parent's own policy. The resource
path reached the same conclusion by its own route, which is why `pf005x-degrade`
was correct before this was fixed and `pf003m --degrade C1 --degrade-policy
abort` was not.

**T1-F13, second half -- a price ROOT that aborted fell silent.** The mirror of
the above, one level up. Abort resolves the RMP machine to `st_NONE` (row
RMP-18) while `DecompAuto()` is still unwinding, so the `ev_generated_decisions`
raised when the solve returns is illegal from `st_NONE` and no terminal envelope
is ever published. The application's collector opens its gate only on a final
`"overall"` envelope or a scope-`"overall"` NACK, and an abort's status is
scoped to the SUBJECT of the failure -- so the app waited out its full `--wait`
and reported a TIMEOUT for a campaign that had a complete structured cause on
the wire. A timeout says "nothing arrived"; an abort says "a subtree gave up,
and here is why". `actionApplyMissingSubproblemPolicy()` now publishes a
terminal error envelope on the price path, using the same zeroed
`DecompMainParam` + override-status shape `dipSolver()`'s `CoinError` handler
and `publishResourceResults()` already use, so the path-scoped cause travels
with the answer and the app returns exit 9.

Since SEAM-1a (B65) the abort no longer resolves the machine to `st_NONE` while
DIP unwinds: the machine waits in `st_RUNNING_SOLVER` and the terminal event,
raised as `ev_solver_failure`, takes it there through row 12, so no refusal
follows the abort (DESIGN_FAILURE_POLICY.md, P4's SEAM-1a amendment). The
envelope above is unchanged.
