# The EXPOSED variants of the independent integer-contract reference set

`expose_spec.py` is the exposure transformation, applied to a
`pf-nested-integer-v1` spec: for every mid, every integer variable of its
subtree that its parent does not already see gets a copy in the mid's own
model, linked by an equality row in the mid's master to the child variable it
copies, and the copy joins the mid's interface -- so the parent declares it
INTEGER with the original's bounds. "The parent does not already see it" is
decided mechanically: a child variable is ALREADY SEEN iff some row of the mid
is an exact one-to-one relay of it onto one of the mid's own interface
variables (two terms, coefficients `a` and `-a`, sense `=`, rhs 0).

Each `<id>/spec.json` here is the authored exposed spec and `<id>/oracle.json`
is the reference oracle's own exact answer for it, computed by
`reference/nested_oracle.py`. **Every one of the four values equals the
unexposed original's, `z_IP` included** -- which is the check that the
transformation is exact rather than a different problem.

`<id>/predictions.json` holds the `predictions` block of the fixture's
`expected.json`. That block is carried, not worked out: `intcontract.py` copies
it from the `predictions.json` beside the specification, and no runner, gate or
check reads it. It holds forecasts made before any run, and a forecast for a
default run is not what the release does in 8 of the 10. What the ladder
compares (kind, depth, status, objective, word of proof, contract),
`intcontract.py` works out from `spec.json` and `oracle.json`.

Regenerate a variant:

    python3 expose_spec.py <reference>/instances/ic07_hidden_projection/spec.json \
        --id ic07x --out ic07x/spec.json
    python3 <reference>/nested_oracle.py ic07x/spec.json --output ic07x/oracle.json
    python3 ../intcontract.py --instances . --out ../../../fixtures/bhs \
        --schema ../../../../pf_problem_input.schema.json --require-jsonschema

`ic12x` needs no copy at all and says so: every integer variable below every
mid of `ic12_integral_control_d4` is already relayed exactly to an interface
variable, so the exposed variant is the original under a new id. It is kept as
the control that re-emission and re-oracling change nothing.

## `ic07n` -- the NEGATIVE variant

`ic07n` is `ic07_hidden_projection` with the GENERAL integer `L.x` copied
instead of the binary `L.b`, which OVERRIDES the exact-relay rule for this one
fixture (`M.x` already relays `L.x`, so the rule would never copy it). It exists
to test the theory of the gap from the other side: a copy whose own realizable
set has a GAP (`{0, 2}`) does not close the hole, and the exact oracle says so
before any run -- `z_IP = 0` with `z_DW_int = -1` on the half-and-half lift
`lambda = (1/2, 1/2)`, `M.x = M.x_copy = 1`, `L.b = 1/2`.

Regenerate it:

    python3 expose_spec.py <reference>/instances/ic07_hidden_projection/spec.json \
        --id ic07n --out ic07n/spec.json --force-copy L.x --skip-copy L.b
    python3 <reference>/nested_oracle.py ic07n/spec.json --output ic07n/oracle.json
    python3 ../intcontract.py --instances . --out ../../../fixtures/bhs \
        --schema ../../../../pf_problem_input.schema.json --require-jsonschema

`--force-copy` and `--skip-copy` are empty by default, so every inherited
variant regenerates byte-identically.

## `--classify` -- the static check, in prototype

    python3 expose_spec.py <spec.json> --classify --oracle-dir <the directory of nested_oracle.py> [--out <verdicts.json>]

One verdict per mid, from the DOCUMENT ALONE: NOT NEEDED (every integer
decision below the mid is already visible by the exact-relay rule AND the joint
realizable set of its integer interface coordinates is hull-closed), EXPOSED
(the rewrite ran and the same holds), or REFUSE (a hidden integer decision, or
an integer point of the hull the subtree cannot realize, named). Hull closure
is decided exactly and without a solver, by a Phase-I simplex over
`fractions.Fraction`; the realizable set comes from the reference oracle's own
exhaustive enumerator.
