# STATUS: KNOWN LIMIT -- this story does not finish on this build

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

This golden was run end to end through `tests/e2e/run_document.sh` and the
result adjudicated. **The document is correct and the runtime does not finish
it.**

| | |
|---|---|
| Hand oracle in `problem.metadata` | **7.0** |
| Independent objective, solved monolithically | **7.0** -- CBC 2.10.13 and HiGHS 1.15.1, both Optimal |
| Verdict | the two AGREE |
| What the runtime does | the mid's master half refuses its own inner resource campaign's solve at iteration 3 and the campaign times out with no objective |
| Classification | **KNOWN LIMIT of the shape** -- the same condition on the resource path: a mid whose INNER RESOURCE CAMPAIGN THE MASTER HALF REFUSES. Not a golden defect |

**THE SHAPE IS NOT WITHDRAWN.** `mixed` remains a listed, executable row of the
pack's shape menu, and documents of this shape run to their oracles --
`pf005x`, whose inner recourse is feasible for every mode, reaches its own oracle through this same lane. What this golden meets is a KNOWN LIMIT of that shape,
named and pinned rather than generalised into a ban.

**The document is UNEDITED, except for ONE engine placement: `leaf_l` moved from `clp` to `symphony` because `clp` at a `priceSubproblem` was MEASURED not to answer at all (an unproven placement). That repair is proven -- the leaf answers twice where it answered zero times -- and it is what exposed the limit below.** The corpus rule is explicit that a runtime
limit is ledgered and pinned, never patched around in the corpus, so no number
here was moved to make a run go green.
Today `leaf_l` binds `symphony`, and a `leaf_l` bound to `clp` is refused by
the deep review as `solver.engine_mip_capability_required`, since its block is
integral and `clp` has no MIP solve, and in a campaign run without that review
has its block priced by substitution.

**Where the limit is pinned:** `tests/fixtures/known_limit_mid_inner_resource_infeasible/`, whose README quotes the
runtime's own words, names the mechanism and states the verdict expected until it
is fixed. It is a fixture and not a matrix lane.

**What this golden still teaches.** It is deep-valid, it is codec-valid, its
models follow every authoring convention this pack states, and its arithmetic is
independently confirmed. What it does not do is finish. Read it for the shape and
the conventions; do not expect a number from it on this build.

See `promptpack/core/core_protocol.md` section 6, `docs/design/corpus.md`'s
s9 and `docs/design/ag_campaign_schema.md` section 11.
