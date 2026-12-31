# Request: natural_language -- two-stage capacity, resource/Benders

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

Request id: `nl_lease_plan_001`. Assumption mode: `defaults_allowed`.

> We lease depot capacity a year ahead and then live with it. Two depots, north
> and south. Each one can take a base block and an extension block. Base costs
> 2, extension costs 3, at either depot. There is only one extension slot left
> on this year's lease, so we can extend one depot but not both.
>
> Whatever the leased capacity cannot cover, we buy in as haulage on the day.
> Up north each block covers three units of the day's run, we can buy up to
> five units of haulage and it costs 4 a unit. Down south the base block covers
> two units and the extension covers three, we can buy up to four units and
> haulage costs us 5 a unit. Both depots have a peak run as well as a day run,
> and the extension is what covers the peak.
>
> Tell us what to lease. Next year's terms may be different, but ignore that.

## What a correct response does with this

**The shape is two-stage, and the prose is explicit about the order.** Lease
first, buy haulage after, in response to what was leased. That is
`resource_directed` / `benders`: the first-stage lease variables sit at the
`resourceMaster`, and each region's haulage model is a `resourceSubproblem`.

**The recourse is continuous, and not as a matter of taste.** Every cut a
resource subproblem produces is derived from LP duality. An integer column in a
recourse model would make the reported multipliers certify nothing about the
value function, so the cuts would be invalid rather than merely weak -- and an
invalid cut is adopted by the master as a constraint and the answer reported as
optimal. `problem.integer_resource_recourse` refuses it at validation and again
against the compiled model.

**The interface is DECLARED, not discovered.** `coupling.mode` is
`side_declaration` with one `kind: variable` entry per lease block. The master
publishes an allocation in its own names (`north_base`), the region fixes columns
in its own (`cap_base`), and both spellings must be real columns of their
respective compiled models. The two vocabularies are deliberately different so
the translation is exercised rather than accidentally correct.

**`pf_theta` is the epigraph and it is declared in the master model.** One
boundary carries the `epigraph` declaration; the other deliberately does not,
because the epigraph is the master's own variable and one binding is enough. It
is bounded below at zero and not above: a finite upper bound would cap the
recourse the master is willing to see.

**It carries a cost here.** This is a resource-directed ROOT, so the haulage is a
real cost and the optimality cuts bound it. Under a price-directed parent the
same coefficient must be zero and the recourse becomes a pure feasibility test --
that is the mixed shape, and it is a different golden.

**The missing-subproblem policy is not stated in the document, and cannot be.**
No path carries such a key from a definition to the runtime: the policy is
resolved from `PF_SUBPROB_POLICY_<serviceId>`, then
`PF_MISSING_SUBPROB_POLICY`, then the resource-child default -- see
`docs/design/DESIGN_FAILURE_POLICY.md`. Asking for `substitute` on a resource
child is still refused at the codec as
`boundary.substitute_invalid_for_resource`: there is no surrogate for a cut.

**The oracle is 17.0**, and the enumeration is in the document's metadata. Without
the single-extension row both regions would take both blocks for a total of 10 --
better than the truth and unreachable, which is what makes this worth
decomposing.
