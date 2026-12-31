# pfe004h -- the resource-directed ENGINE lane

Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.

The `pf004b` robot cell, **model for model**, with the `resourceMaster` and
both recourse children rebound to `solver.engine: highs`.

```
app --> ovr --> cell (RMP service 1038, resourceMaster, HIGHS)
                  |                        |
                  v                        v
        robot_a (Sub 10058, HIGHS)  robot_b (Sub 10048, HIGHS)
```

---

## THE ORACLE IS SHARED WITH pf004b, AND THAT IS THE POINT: 40.0

The value is **read from the standing lane's assert script**, not re-derived:

```
$ grep '^ORACLE=' tests/e2e/assert_resource.sh
ORACLE="40.0"
```

`Pf_e004h_mono.zpl`, `Pf_e004h_mono.mps` and `Pf_e004h_mono.tbl` are
byte-identical copies of pf004b's, and they carry pf004b's own oracle record:
solved with the vendored SYMPHONY binary (`Solution Cost 40.0000000000`) and
cross-checked with the vendored cbc (`Objective value 40.00000000`), with the
hand enumeration in `Pf_004b.problem.json`'s metadata and in
`docs/design/benders_binding.md`.

**An engine change must not move the answer.** Reaching 40.0 under HiGHS when
Clp and Cbc reach 40.0 on the identical models is the entire claim of this
lane. Sharing the oracle rather than authoring a second one is what makes the
comparison exact: if this lane had its own oracle, an engine that is wrong in
the same direction as its oracle would pass.

---

## What changed from pf004b -- exactly three solver blocks

| binding | pf004b | pfe004h |
|---|---|---|
| `cell.resourceMaster` | `cbc` | **`highs`** |
| `robot_a.resourceSubproblem` | `clp` | **`highs`** |
| `robot_b.resourceSubproblem` | `clp` | **`highs`** |

Every model, coupling declaration, boundary option and execution setting is
unchanged. The pf004b originals are never edited and never moved -- this
fixture holds copies.

---

## What this lane actually exercises that pf004b cannot

**The container stays Clp.** The Benders master is still held in an
`OsiClpSolverInterface`, because `OsiCbcSolverInterface` does not see rows
added after its first solve and a Benders master grows by rows every round
(`docs/design/benders_binding.md` section 5 -- measured, not inferred).
Selecting highs at the `resourceMaster` means highs performs the **integral**
solve by READING that Clp container, with a fresh HiGHS instance per round.
That is the generalized fresh-instance rule: cbc had to build a fresh tree
because it holds no model, and every engine obeys it as a rule
rather than as a consequence of one wrapper's shape.

**The F2 consumption branch, end to end.** Under Clp a resource child reads its
duals and its Farkas ray off the model with the Osi helpers. Under HiGHS the
model is never solved -- HiGHS solves a copy -- so those values arrive through
the transport on `pf_EngineSolveResult` instead. Both cut families are asserted
here for that reason:

* the first round's all-zero allocation makes each robot's recourse
  **infeasible**, so each answers with a **feasibility cut** built from the
  TRANSPORTED Farkas ray;
* once the slots are forced both are feasible and answer with **optimality
  cuts** built from the TRANSPORTED row duals.

A run that reached 40.0 with either family missing would not be this fixture
converging.

**Continuous recourse is preserved.** `pf_Engine_Highs::solveLp` builds a
continuous `HighsLp`, so no integer column is introduced and every cut still
rests on LP duality. `problem.integer_resource_recourse` names `cbc`,
`symphony` and `dip` as the integer-capable selections it refuses at this role;
`highs` is not one of them, and the subproblem service's compiled-model check
still refuses any integer column whatever the document said.

---

## Files

| file | what it is |
|---|---|
| `Pf_e004h.zpl` | copy of `pf004b/Pf_004b.zpl`; installed as `Pf.zpl` |
| `Robot_A.zpl`, `Robot_B.zpl` | copies of pf004b's recourse models |
| `Pf_e004h_mono.zpl` / `.mps` / `.tbl` | copies of pf004b's oracle |
| `Pf_e004h.problem.json` | the definition, with the three rebound solver blocks |

Run it with:

```
tests/e2e/run_engines.sh --lane pfe004h --domain 260 --inforepo-port 12360
```
