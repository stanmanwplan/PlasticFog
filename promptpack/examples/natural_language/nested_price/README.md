# STATUS: KNOWN LIMIT -- this story does not finish on this build

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

This golden was run end to end through `tests/e2e/run_document.sh` and the
result adjudicated. **The document is correct and the runtime does not finish
it.**

| | |
|---|---|
| Hand oracle in `problem.metadata` | **6.0** |
| Independent objective, solved monolithically | **6.0** -- CBC 2.10.13 and HiGHS 1.15.1, both Optimal |
| Verdict | the two AGREE |
| What the runtime does | the mid runs 59 inner pricing rounds at one outer iteration, a DDS write to an inner leaf then fails, and the campaign times out with no objective |
| Classification | **KNOWN LIMIT of the shape** -- a mid whose inner problem can be INFEASIBLE IN SOME MODE has no way to report that upward. Not a golden defect |

**THE SHAPE IS NOT WITHDRAWN.** `nested price` remains a listed, executable row of the
pack's shape menu, and documents of this shape run to their oracles --
`pf003m` reaches its own oracle through this same lane in 3s. What this golden meets is a KNOWN LIMIT of that shape,
named and pinned rather than generalised into a ban.

**The intended root model remains the same.** Its minimum is 6.0 at mode c.
The deliberate native cost in the site's model is on the feasible p2 plan;
inner pricing replaces that cost with the parent's reduced costs. The runtime
observations above are historical measurements and must be rerun on the current
build before being described as its current behavior.

**Where the limit is pinned:** `tests/fixtures/known_limit_mid_infeasible_mode/`, whose README quotes the
runtime's own words, names the mechanism and states the verdict expected until it
is fixed. It is a fixture and not a matrix lane.

**What this golden still teaches.** It is deep-valid, it is codec-valid, its
models follow every authoring convention this pack states, and its arithmetic is
independently confirmed. What it does not do is finish. Read it for the shape and
the conventions; do not expect a number from it on this build.

See `promptpack/core/core_protocol.md` section 6, `docs/design/corpus.md`'s
s9 and `docs/design/ag_campaign_schema.md` section 11.
