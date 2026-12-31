# The engine seam

Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.

`pf_SolverEngineBackend`, its three wrappers, and the named registry that
resolves one from a string. This memo records what was inventoried, what the
interface therefore looks like, what is deliberately NOT behind it, and what a
later pass can hang off it.

**This pass changed no behavior.** That is the whole claim, and section 7 is
the evidence for it. Everything else here is design.

---

## 1. The inventory, which came first

The interface was not designed and then fitted to the code. Every solver
invocation in the five runtime files the pass was pointed at was enumerated
first, with `/usr/bin/grep -n` over the patterns `Clp`, `Cbc`, `Osi`, `sym_`,
`SYMPHONY`, and the interface was then cut to fit exactly what was found.

**Seven solve invocations exist. Four are behind the seam; three are not.**

| # | Site | Call | Behind the seam? |
|---|---|---|---|
| 1 | `pf_BendersMaster.cpp:339` | `CbcModel model(*clp); model.branchAndBound()` | **yes** -- `cbc` |
| 2 | `pf_BendersMaster.cpp:358` | `m_Solver->resolve()` (warm) | **yes** -- `clp` |
| 3 | `pf_BendersMaster.cpp:362` | `m_Solver->initialSolve()` (cold) | **yes** -- `clp` |
| 4 | `pf_SubprobService_Solver_Manager.cpp:305` | `m_OsiSymph.branchAndBound()` | **yes** -- `symphony` |
| 5 | `pf_SubprobService_Solver_Manager.cpp:2534` | `m_ResourceSolver_ptr->resolve()` | **yes** -- `clp` |
| 6 | `pf_SubprobService_Solver_Manager.cpp:2538` | `m_ResourceSolver_ptr->initialSolve()` | **yes** -- `clp` |
| 7 | `pf_RmpService_Solver_Manager.cpp:1296` | `alpsModel.solve()` | **no** -- DIP, section 3 |

Sites 2/3 and 5/6 are one wrapped call each (`solveLp(warmStart)`), so the four
seam sites are: the Benders LP master, the Benders integral master, the price
child, and the resource child.

Two of the five files carry **no solver call site at all**, and that is a
finding rather than an absence:

* `pf_ResourceDrive.cpp` -- maps strings to structs; it deliberately knows
  nothing about the solvers, as its own header says.
* `pf_MidPricing.cpp` -- one solve, `innerModel.solve()` at :381, and it is
  `AlpsDecompModel`. DIP again.

The supporting (non-solve) calls that came with the four sites are the loads
(`loadProblem` x2, `parseCommandLine`/`loadProblem` x1), the interface
constructions (`new OsiClpSolverInterface()` x2), and the status predicates
each site branches on. They are in the interface for the same reason: a call
site performs them.

### 1.1 Also inventoried, also not converted: `solveDirect()`

`pf_RmpService_Solver_Manager.cpp:902-1157` really does construct
`OsiSymSolverInterface` / `OsiCbcSolverInterface` and call `branchAndBound()`,
so a pattern search finds it and an honest inventory has to name it. It is not
wrapped, for four reasons that stack:

1. it is vendored DIP code (`DecompApp`, `DecompSolverResult`,
   `UtilException`), duplicated from `pf_DecompApp.cpp:2243`;
2. it selects its engine from DIP's own `DecompIPSolver` parameter, **not**
   from the binding's `solver.engine` -- so it is DIP's internal engine
   choice, which section 3 excludes;
3. its CPLEX and Gurobi branches are `#ifdef`-ed out of this build entirely,
   and a three-name registry cannot express them;
4. it is unreachable on every harness lane -- it is gated on
   `m_param.Concurrent`, which no lane sets. **Wrapping it would produce a
   second divergent copy of vendored logic that no test could prove.**

Recorded as INVENTORIED AND DELIBERATELY NOT CONVERTED. `pf_RmpService_Solver_
Manager.cpp` therefore has no code change in this pass.

---

## 2. The interface, and the usage each method covers

```cpp
class pf_SolverEngineBackend
{
    virtual const char*  name() const = 0;
    virtual pf_EngineCaps caps() const = 0;

    virtual OsiSolverInterface* createOsi(bool nameDiscipline);
    virtual pf_Status loadFromMps (OsiSolverInterface&, const CoinMpsIO&);
    virtual pf_Status loadFromArgv(OsiSolverInterface&, int argc, char** argv);
    virtual pf_Status solveLp (OsiSolverInterface&, bool warm, pf_EngineSolveResult&);
    virtual pf_Status solveMip(OsiSolverInterface&,             pf_EngineSolveResult&);
};
```

| Method | Covers | Implemented by |
|---|---|---|
| `createOsi(bool)` | `pf_BendersMaster.cpp:85-95`, `pf_SubprobService_...:2226-2227` | clp (cbc returns NULL by design) |
| `loadFromMps` | `pf_BendersMaster.cpp:125-129`, `pf_SubprobService_...:2245-2249` | clp |
| `loadFromArgv` | `pf_SubprobService_...:155-156` | symphony |
| `solveLp` | `pf_BendersMaster.cpp:356-363`, `pf_SubprobService_...:2532-2540` | clp |
| `solveMip` | `pf_BendersMaster.cpp:336-349`, `pf_SubprobService_...:305` | cbc, symphony |

The five verbs have REFUSING defaults rather than being pure virtual, so each
wrapper overrides only what its site does and a miswired call fails loudly at
the seam instead of quietly returning a zero objective.

**No speculative surface.** There is no `setTimeLimit`, no `addRow`, no
`getIterationCount` -- not because engines cannot do those things, but because
no inventoried site asks for them. A method here is a claim that some lane
exercises it.

### 2.1 Why duals and rays are NOT returned from `solveLp`

The brief's sketch had `solveLp` returning `dual[]` and `ray[]`. The inventory
says otherwise: duals and Farkas rays are read by `pf_RowDualsFromSolver` and
`pf_FarkasRayFromSolver` in `pf_BendersCuts`, which take an
`OsiSolverInterface&` and are outside this pass's ownership. The caller already
holds that model. Returning copies would have added a surface no site consumes
while the sites went on calling the helpers anyway.

`caps().duals` and `caps().dualRays` describe the capability truthfully, and
`pf_SolverEngine_Tests` compares the row duals of the naked and wrapped paths
element by element -- so the capability is asserted even though the values do
not travel through the result struct.

### 2.2 Why the class is not called `pf_SolverEngine`

The name is taken. `pf_ProblemInput.h` declares `enum class pf_SolverEngine`
(Symphony, Dip, Clp, Cbc, Highs, CuOpt, Custom), it is Track 1's file, and it
is read-only to this pass. The collision is worth keeping: the enum is a VALUE
naming which engine a document asked for; `pf_SolverEngineBackend` is the
runtime object that solves. The FILES keep the `pf_SolverEngine.*` names the
brief pinned.

---

## 3. Why DIP is not an engine

`AlpsDecompModel::solve()` is a **coordinator**. It runs a branch-and-price
search that repeatedly calls back into `pf_DecompApp` for columns, and it
selects its own IP solver internally through `DecompIPSolver`. It does not
answer "solve this matrix"; it answers "run this decomposition".

Registering it beside `clp`/`cbc`/`symphony` would put a thing that CALLS
engines into the list of engines. A caller resolving `"dip"` would receive,
through the same handle type, an object whose `solveMip()` meant something
categorically different -- and the one useful property of a registry, that the
handle's meaning does not depend on which name produced it, would be gone.

This mirrors ruling D9 in `benders_binding.md`, which keeps the Benders master
outside DIP for the same category reason: a cut is not a column, and a
coordinator is not an engine.

`pf_SolverEngine_Tests` asserts `create("dip") == NULL` and that `describeAll()`
does not name it, so the exclusion is enforced rather than merely intended.

---

## 4. The fresh-instance rule, and where it now lives

`docs/design/benders_binding.md` section 5 records the measurement:
`OsiCbcSolverInterface` caches a `CbcModel` built at its first solve, rows added
afterwards never reach that cache, and with the two round-1 feasibility cuts
installed it reported a manifestly feasible master INFEASIBLE. The master is
therefore held in `OsiClpSolverInterface` and a FRESH `CbcModel` is built over
it every round.

**That rule is now in a signature rather than in a comment.** `pf_Engine_Cbc`
has no model member; `solveMip()` takes the model as a parameter and constructs
a `CbcModel` local. There is nowhere to cache a tree, so the rule cannot be
broken by a later edit that did not read the comment. `createOsi()` returns
NULL on cbc for the same reason -- handing back an owned `OsiCbcSolverInterface`
is precisely the arrangement that was measured to be wrong.

### 4.1 Three lifetimes, preserved by not touching them

The engines own no models, and that is what makes the seam safe. The three call
sites have three different and individually correct lifetimes:

| Site | Lifetime | Why it must not change |
|---|---|---|
| Benders master (clp) | one interface per campaign | `installCut` adds a ROW between solves; the basis surviving that is the warm start |
| resource child (clp) | one interface across rounds | columns are re-fixed by EQUAL BOUNDS so the column set never changes -- `benders_binding.md` s5 calls this REQUIRED |
| price child (symphony) | one interface, `m_OsiSymph` | loaded from argv once per campaign (the environment reset at setup since eng1), objective re-stamped and granularity restored each round (engine_runtime.md s2.2) |
| Benders integral master (cbc) | **none** | section 4 |

An engine that owned its model would have had to reproduce all four. An engine
that owns nothing preserves them by leaving them exactly where they are. This
also happens to be what the ownership rules allowed: the members live in headers
this pass may not edit.

---

## 5. The seam-marker convention

Every converted site is fenced:

```cpp
// --- pf_engine seam begin ---
...
// --- pf_engine seam end ---
```

Ten fenced regions exist: four in `pf_BendersMaster.cpp`, six in
`pf_SubprobService_Solver_Manager.cpp`. `git grep 'pf_engine seam'` is the
complete list of places the seam touches running code, which is the property
the markers exist to give -- a reviewer asking "what did this pass change in the
hot files" gets a mechanical answer rather than a diff to read.

The fences are NOT a license to grow. A later pass adding an engine should add a
wrapper, not a fenced region.

## 5.1 The per-solve stamp

One structured line per solve, from `pf_LogEngineSolve()`:

```
engine=<name>; role=<site>; ms=<elapsed>; status=<status>
```

with `role` one of `resource_master_lp`, `resource_master_mip`,
`resource_subproblem_lp`, `price_subproblem_mip`.

**PF_LOG only, never stdout.** Every harness lane parses service stdout and
several assert on exact content; a `printf` here would have been a behavior
change dressed up as observability. The structured stream is the one place a
stamp can be added without moving a byte the lanes read. Its code string,
`solver.engine_solve`, is spelled locally in `pf_SolverEngine.cpp` rather than
added to `pf_ErrorCodes`, because that header is outside this pass's ownership
and because every code already in that list names a failure.

---

## 6. One thing the seam measured

`pf_BendersMaster::setup()` carries a comment saying Osi defaults to name
discipline 0 and that discipline 1 must therefore be set for `getColName()` to
return the file's own names. Writing the capability test meant checking it:

**this vendored `OsiClpSolverInterface` comes up at discipline 1 already.** The
master's explicit `setIntParam(OsiNameDiscipline, 1)` was a no-op, and the
resource child -- which never set it -- was running at discipline 1 all along.

The flag is still carried through `createOsi(bool)` rather than dropped. It is
what the site asked for, the difference between the two clp sites is real in
intent even where it is not real in effect, and an engine whose default differed
would then get what the master meant. `pf_SolverEngine_Tests` asserts the
measured behavior (both come back 1) rather than the comment, which is the
point of having the target.

---

## 7. What proves "no behavior change"

| Evidence | What it rules out |
|---|---|
| The inherited matrix -- 16 lanes -- byte-identical on assertion output before and after | any change to what a lane observes, at any node, on any paradigm |
| `ctest` 24 -> 25, the 24 inherited all still passing | any change to the units, including `pf_BendersMaster` reaching 40 and `pf_BendersCuts`' hand-computed 2x2 |
| `pf_SolverEngine_Tests` naked-vs-wrapped LP parity to 1e-9 (status, objective, primal, row duals) | a wrapper that reordered a setting, dropped a tolerance, or disturbed the basis |
| `tests/tools/enc_gate.sh` | the two managers' ISO-8859 `0xA9` and Windows-1252 `0x92` bytes surviving the splices |

The LP parity check pins its instance to a hand-computed optimum (x = (1,3),
objective 18) as well as to the naked path, so two identically broken paths
still fail it.

---

## 8. Roadmap hooks

The seam exists to be extended. What a later pass would do, and what this one
deliberately did not:

1. **`highs`** -- a fourth wrapper and a fourth registry name. Nothing else
   changes: `describeAll()` picks it up from `names()`, and the capability
   snapshot Track 1 consumes grows a member. It stays REFUSED at validation
   until it is built (`pf_RefusalInventory_Tests` is untouched by this pass and
   still pins that refusal), which is the correct order -- the registry entry
   and the document's permission to name it are separate decisions.
2. **`cuopt`** -- the same, plus the first engine whose `caps().gpu` would be
   true. The field exists and is false on all three today precisely so that
   refusal has something to point at.
3. **Warm-start reuse across engines.** `caps().warmStartPrimal` /
   `warmStartDual` are reported truthfully but nothing consumes them yet. The
   natural first consumer is a resource child that wants to say "this engine
   cannot warm start, so do not fix by equal bounds for that reason" -- the
   inverse of the argument in `benders_binding.md` section 5.
4. **`mipStarts`** -- false everywhere, because no site supplies one. A
   multi-cut Benders master (still NOT BUILT, `benders_binding.md` s10) would be
   the first thing that wanted one.
5. **A capability-driven refusal.** Today the validator refuses engines by name.
   With `describeAll()` available it could refuse them by capability -- "integer
   recourse needs `duals`, and cbc reports `duals: false`" is the same rule
   `benders_binding.md` section 7.2 states in prose. That would make the
   integer-recourse refusal derivable rather than restated, and it is the most
   valuable thing to build on this seam next.

### 8.1 Not done, and why

* `pf_RmpService_Solver_Manager.cpp` is unchanged -- section 1.1.
* The DIP path is unchanged -- section 3.
* No engine's numerical settings were touched. There were none to move: the
  wrapped sites set log levels and a name discipline, and nothing else.
