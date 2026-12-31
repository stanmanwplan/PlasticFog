# Engine cuOpt: the dlopen adapter and the probe

Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.

E-track pass 3. E0 built the seam, E1 built and proved HiGHS, E2 landed
per-binding dispatch and retired `engine highs`. This pass adds the first
engine whose availability is a property of the **machine** rather than of the
build, and converts two standing refusals from unconditional to **conditional**.

**Read section 2 before reading anything else as a claim about correctness.**
Almost everything here is proven against a stub that does no mathematics. What
that stub can and cannot establish is the single most important thing in this
memo.

**Since cuopt1 (19.B32), what review accepts and what was measured.** cuopt is
legal at a price subproblem and a resource subproblem (section 6), and the
probe (section 4) decides whether a binding can execute in the session; refused
otherwise at a master. At a PRICE child review also refuses a binding that
could never close (`solver.price_engine_cannot_prove`): cuopt cannot report a
proof status, so the block needs `best_effort`, an `onUncertified` fallback to
an engine that proves, or a certification policy whose certifier proves -- the
terminal-only policy of `tests/fixtures/pfe006/Pf_e006_debt_cuopt.problem.json`
is the example. The model must be continuous: cuopt solves LPs only, and an
integral price model is accepted at review and substituted at run time (B114).
What the real library did on one machine is section 7.4; four lanes run in the
suite where cuOpt loads and report Skipped where it does not (section 7).

**AMENDED AT cuopt2 (19.B39): the integral case is refused at review.** The
deep review's `solver.engine_mip_capability_required` (`pf_DeepCheck.cpp`, the
price-leaf rule) covers every engine whose name supports no MIP -- `clp` and
`cuopt` -- since its `if (engine == "cuopt") continue;` exemption was removed,
so `pf_App --dry-run --deep` refuses an integral price model bound to cuopt,
exit 4 (B114 closed). Plain `--dry-run` and a live submission do not run the
deep review; there the wrapper still refuses the MIP and the root substitutes
the block (exit 11). The two stub lanes stage `tests/fixtures/pfe001/relaxed/`,
the committed LP relaxation of pfe001's models, and
`tests/fixtures/bh2/cuopt-price-nopolicy` (now carrying the terminal-only
policy) is the rule's committed refusal vehicle, with the deep_adversarial case
`rule_engine_mip_capability_cuopt` beside it. Six lanes run in the suite where
cuOpt loads, measured on two machines (section 7 and 7.4's amendments).

Companion memos: [`engine_seam.md`](engine_seam.md) (the interface),
[`engine_runtime.md`](engine_runtime.md) (dispatch, the container rule, the F2
branch), [`engine_highs.md`](engine_highs.md) (the pin and the math gate).

---

## 1. THE SHAPE, AND WHY IT IS DIFFERENT

**There is no build-time dependency on cuOpt anywhere in this tree.** No
`find_package`, no `CUOPT_INSTALL_DIR`, no include directory, no linked
library, no vendored source. A machine with no cuOpt and no GPU configures,
compiles, links and passes the entire default matrix unchanged.

The whole API surface is reached at run time through `dlopen`/`dlsym`. The
consequences run through every design decision below:

| | highs (E1/E2) | cuopt (E3) |
|---|---|---|
| Linked at build time | yes | **no** |
| `create("cuopt")` succeeds | -- | **always**, on every machine |
| `isExecutable` | a constant | **a live measurement** |
| Solves the caller's Osi model | no | no |
| Dual rays | yes, measured | **no -- the C API exposes none** |
| MIP | yes | **no -- v1 refuses** |

### 1.1 The four files

| File | What it is |
|---|---|
| `pf_cuopt_c_decls.h` | The hand-derived `extern "C"` declaration subset. No NVIDIA header text. |
| `pf_CuOptProbe.h` | The probe. **Header-only**, `<dlfcn.h>` and nothing else. |
| `pf_Engine_CuOpt.h/.cpp` | The backend: builds cuOpt's CSR arrays from the caller's Osi model, solves a copy. |
| `tests/tools/cuopt_stub/` | Three C shared objects that make the loader testable without a GPU. |

### 1.2 Why the probe is header-only, and why that is not laziness

This is the load-bearing structural decision of the pass, and both alternatives
were considered and rejected before it was made.

E2 left a standing property worth keeping: the E-side answer
(`pf_SolverEngineRegistry::isExecutable`) and the codec-side answer
(`pf_ProblemInput::solverEngineIsExecutable`) must be **equal**, and
`pf_EngineHighs_Parity_Tests` asserts it so they cannot drift. For highs both
sides could satisfy that from a constant. For cuopt the answer depends on the
machine, so "equal" is only achievable if there is **literally one function**.

That function has to be reachable from `pf_problem_input`, which links
`Threads` and nothing else -- and critically, **`pf_App` links
`pf_problem_input` and *not* the engine layer**, while `pf_App` is where submit
actually refuses.

* **Linking the engine layer into the codec** would drag COIN-OR and HiGHS into
  `pf_ProblemInputTests`, `pf_catalog` and `pf_conductor_api` to answer a
  `dlopen` question.
* **Dependency-injecting the probe from the engine layer** would leave `pf_App`
  with no one to inject it. It would answer "unavailable" forever while the
  lanes reported success -- a silent, permanent wrong answer.

A header of `inline` functions is what is left, and it is exactly right: one
inline definition shared program-wide by the linker, every consumer compiling
the same code, and the codec's only new dependency is `${CMAKE_DL_LIBS}` (a
stub on glibc 2.34+, where `dlopen` lives in libc).

---

## 2. WHAT IS PROVEN AND WHAT IS NOT

**Stated first and plainly, because a reader is entitled to know which claims
this pass earned.**

### 2.1 Proven, on a machine with no GPU

* The probe reaches **all four** of its outcomes, and reaches them **in order**
  -- the symbol check runs before the device check, pinned by a fixture that
  exports `cudaGetDeviceCount` *and* omits a required symbol.
* The status mapping table is total and maps what it claims.
* The capability snapshot is truthful, including the warm-start bits, which
  are **false**: a solve through the seam starts cold whatever the
  installation exports (the root's own solve hands PDLP a point: s9).
* Both refusal branches and both acceptance branches of the conditional
  conversion fire.
* The role table refuses cuopt at both master roles **with a working library
  loaded** -- DELTAS (4)'s ordering as an executable claim.
* The caller's Osi model is left unsolved by a cuopt solve.

### 2.2 NOT proven, and only the gated lane can prove it

* **That `pf_cuopt_c_decls.h` matches NVIDIA's shipping `cuopt_c.h`.** These
  declarations are hand-derived from documentation. No cuOpt library was
  installed on the machine this pass was written on. The stub was written from
  the *same* subset, so the two agreeing is **internal consistency and nothing
  more**.
* **That the adapter computes correct answers.** The stub returns hand-stated
  constants. It does no mathematics and its README says so first and at length.
* **That cuOpt's dual sign convention matches this build's.** E1 *measured*
  HiGHS's orientation on the 2x2 of
  [`benders_cut_algebra.md`](benders_cut_algebra.md) before the adapter was
  written. **No equivalent measurement exists for cuopt.** The `'L'`-row
  negation in `pf_Engine_CuOpt::solveLp` is a hypothesis carried in code, and
  it says so at the site.

**AMENDED AT cuopt2 (19.B39): the orientation is measured.** A probe-gated case
of `tests/unit/pf_EngineCuOpt_Loader_Tests.cpp` (`testDualOrientationOnADevice`)
hands the memo's 2x2 at y-hat (1, 1), built on `OsiClpSolverInterface` as
`pf_BendersCuts_Tests` builds it, to `pf_Engine_CuOpt::solveLp`: duals
(3, 5, 0), the memo's u*, on an RTX 5090 (host A) and on an RTX 5070 Laptop GPU
(host B). The memo's rows are all `>=` and its capacity row is slack, so a
companion with a binding `<=` row (min -3 x1 - 5 x2, x1 + x2 <= 5, x1 <= 4,
x2 <= 3) is solved beside it: the normalized dual is 3.0000001 where Clp's
native row price is -3, on both devices. cuOpt's native convention is Clp's and
the `'L'`-row negation stands; the site's comment now says so. The case lives
in the loader target rather than `pf_EngineHighs_MathGate_Tests` because only
the loader target compiles the cuOpt wrapper; where the probe refuses it prints
one SKIPPED line and asserts nothing.

The failure mode a wrong NAME produces is **`symbol_mismatch:<name>`** --
a named, non-fatal refusal that says which symbol to correct. The adapter is
arranged so that a misspelt name in the hand-derived subset degrades to a
refusal rather than to a crash or a wrong answer. A wrong SIGNATURE under a
right name is not something symbol resolution can see: the declarations are
held to the C API by reading it. The three destroy functions
(`cuOptDestroyProblem`, `cuOptDestroySolverSettings`, `cuOptDestroySolution`)
return nothing there, and are declared so (`pf_cuopt_c_decls.h`;
`pf_CuOptDestroyDeclarationsReturnNothing` pins it, and the stubs define them
the same way).

**Every getter's return code is read.** After a solve that succeeded, a getter
that returns an error has observed nothing, and what it was given to fill is
not an optimum's data: a termination, an objective or a point that could not
be read makes the solve a failure named by the getter and its code; duals or
reduced costs that could not be read are NOT OBSERVED (flag false, vector
empty). On the raw solve an OPTIMAL whose termination or objective could not
be read is not reported optimal.

---

## 3. THE DECLARATION SUBSET, AND HOW TO VERIFY IT

`pf_cuopt_c_decls.h` carries **declaration signatures only** -- no NVIDIA prose,
no comments, no doc blocks. cuOpt is Apache-2.0; nothing is copied, nothing is
linked, nothing is redistributed.

It is split into two clearly-labeled groups, and the split is not decoration:

* **GROUP A -- the documented cuOpt C API.** Every name spelled exactly as the
  documentation spells it: version, problem create/read/destroy, settings,
  solve, and extraction of termination status, objective, primal, duals and
  reduced costs. Plus the two **optional** PDLP warm-start setters.
* **GROUP B -- NOT cuOpt.** `cudaGetDeviceCount`, the CUDA Runtime API's own
  spelling. The documented cuOpt C API exposes **no** device query, so "is
  there actually a GPU here" cannot be answered from Group A. It is resolved on
  the already-open cuOpt handle (a real `libcuopt` links the CUDA runtime),
  then in the global namespace -- never by `dlopen`-ing a CUDA library of our
  own, which would be a second dependency in all but name.

**AMENDED AT M1 (campaign close), MEASURED ON THE SUPERVISED SMOKE STATION OF
2026-08-13/14** (evidence `~/pf_run_reports/cuopt_smoke_20260813.txt`, sections
D3 and D4). The Group B resolution above assumes that "a real `libcuopt` links
the CUDA runtime" means the runtime's symbols are reachable once the cuOpt
handle is open. **On some wheels it does not.** `libcuopt-cu13` 26.8.0 links
cudart **statically, with the symbol hidden**:

* `readelf -d libcuopt.so` lists **no** `libcudart` among its `NEEDED`
  entries -- it names cublas, cusparse, cudss, cublasLt, curand, cusolver, tbb,
  nccl, rmm, nvJitLink and the usual system libraries, and nothing else;
* and `nm -D --defined-only libcuopt.so | grep -c cudaGetDeviceCount` returns
  **0**. The station recorded this as
  `cudaGetDeviceCount NOT exported (static+hidden cudart confirmed)`.

So both halves of the two-step resolution -- the open cuOpt handle first, then
`RTLD_DEFAULT` -- fail on such a wheel, for the same reason: the symbol is not
in the handle and it is not in the global namespace either, because nothing in
the process has loaded a dynamic cudart. The probe answers **`no_gpu`**, which
is a truthful answer to the question it can ask and a misleading one about the
machine: the device is present and healthy. The station measured exactly that
pair -- `FAIL the probe reports 'no_gpu', expected 'ok'` on a run with a working
RTX 5090 -- and then, with cudart made ambient by

```bash
export LD_PRELOAD=<venv>/site-packages/nvidia/cu13/lib/libcudart.so.13
```

measured `PASS the probe reports 'ok' against the real cuOpt install`, `cuopt
executable: True`, and both gated lanes fully green. **The remedy is ambient
cudart, and it is an ENVIRONMENT statement rather than a code change.** It is
recorded in `~/dev/tools/env_foundational_framework.sh` beside `PF_CUOPT_LIB`,
with the static-cudart reason stated at the line, and section 7.1's install
recipe carries it.

**THE NO-OWN-`dlopen` PRINCIPLE STANDS, and this measurement does not weaken
it.** The reason it exists is unchanged: `dlopen`-ing a CUDA library of our own
would make the CUDA runtime a dependency of this build in all but name, would
require this build to choose a soname and a version, and would put us in the
business of shipping a loader for someone else's runtime. Nothing above needs
that. What the measurement establishes is narrower and worth stating exactly:
**a `no_gpu` outcome can mean "cudart is not loadable in-process", not only
"there is no device"** -- which is what section 7.1's WSL2 note already says in
its own words, now with a second, non-WSL cause of the same outcome.

**LEDGERED FOR A SUPERVISED REVISIT -- the step-4b question.** There is a third
option between "resolve on the open handle" and "dlopen a CUDA library of our
own": a step 4b that, **only when `PF_CUOPT_LIB` is explicitly set**, attempts a
companion load of the cudart shipped beside that library in the same install
tree -- a path derived from the operator's own explicit statement of where cuOpt
is, never a soname search, and never attempted when `PF_CUOPT_LIB` is unset. It
would turn the misleading `no_gpu` above into an `ok` with no operator action.
It is NOT built, and it is not built deliberately: it is a change to the probe's
state machine (section 4), it needs its own stub coverage for the case where the
companion is absent or is the wrong ABI, and the decision of whether an explicit
`PF_CUOPT_LIB` licenses a second `dlopen` is exactly the kind of scope question
this document says should be decided in the open rather than in a patch. Carried
to the roadmap; see also `docs/design/we_campaign_close.md`.

### 3.1 THE VERIFICATION PROCEDURE

On a machine with cuOpt installed:

```bash
# 1. Find the installed header.
find / -name cuopt_c.h 2>/dev/null

# 2. Diff the subset against it, name by name and signature by signature.
#    Every name in GROUP A must appear with a matching signature.
grep -oE 'cuOpt[A-Za-z]+' pf_cuopt_c_decls.h | sort -u > /tmp/ours.txt
grep -oE 'cuOpt[A-Za-z]+' <installed>/cuopt_c.h | sort -u > /tmp/theirs.txt
diff /tmp/ours.txt /tmp/theirs.txt

# 3. Confirm the real export table agrees, which is what the probe actually uses.
nm -D --defined-only <path>/libcuopt.so | grep cuOpt

# 4. Correct any difference IN pf_cuopt_c_decls.h, then run the gated lane.
PF_E2E_CUOPT=1 tests/e2e/run_engines.sh --lane cuopt-smoke
```

Step 3 matters more than step 2: the probe resolves against the **export
table**, and a header that declares a symbol the library does not export
produces `symbol_mismatch` regardless of what the documentation says.

---

## 4. THE PROBE STATE MACHINE

Four outcomes, and the strings are **stable and part of the contract** -- they
travel into a refusal message that lanes assert on:

| Outcome | Meaning |
|---|---|
| `lib_missing` | No library found, or the caller forced it |
| `symbol_mismatch:<name>` | The library loaded; a REQUIRED symbol is absent |
| `no_gpu` | Everything resolved; no CUDA device is visible |
| `ok` | cuopt may execute here |

```
  1. PF_CUOPT_FORCE_UNAVAILABLE=1   ->  lib_missing            (the test override)
  2. PF_CUOPT_LIB set               ->  dlopen that EXACT path, NO search
     otherwise                      ->  dlopen each soname candidate in order
     nothing opened                 ->  lib_missing
  3. dlsym every REQUIRED symbol
     any missing                    ->  symbol_mismatch:<first missing>
  4. cudaGetDeviceCount (handle, then RTLD_DEFAULT)
     unreachable, or count <= 0     ->  no_gpu
  5. otherwise                      ->  ok
```

**Step 2 does not fall back.** An explicit `PF_CUOPT_LIB` that fails to open is
an error the caller wants to see; silently loading a different library than the
one asked for is how a test ends up proving something about the wrong file.

**`symbol_mismatch` carries the name** because that is the outcome a wrong
guess in the hand-derived subset produces, and a reader fixing it needs to know
*which* name. A bare `symbol_mismatch` would turn a two-minute edit into a
bisect.

**`PF_CUOPT_FORCE_UNAVAILABLE` is one-directional by design.** It can only ever
make cuopt *less* available. There is deliberately no variable that can force
`ok` -- that would be a way to make a document executable on a machine that
cannot execute it, which is the exact lie the refusal inventory exists to stop.

**The probe memoizes, keyed on both variables.** A real `dlopen` initializes
CUDA, which is expensive, and the codec calls the probe once per bound service.
Keying the cache on the inputs gives one `dlopen` per distinct configuration
and never a stale answer -- which is also what lets the unit tests move the
environment between cases within one process.

---

## 5. CAPABILITIES, AND THE THREE THAT ARE FALSE

| Capability | Value | Why |
|---|---|---|
| `lp` | true | The adapter's subject |
| `duals` | true | `cuOptGetDualSolution` |
| `reducedCosts` | true | `cuOptGetReducedCosts` |
| `gpu` | **true** | The first engine in the registry for which it is. The field has existed since E0 and was false everywhere precisely so the `kind: gpu` refusal had something to point at. |
| `dualRays` | **FALSE** | The documented C API exposes **no** infeasibility certificate -- no `getDualRay`, no Farkas getter, no unboundedness direction. Treated as unavailable until an adapter test proves otherwise. |
| `mip` | **FALSE** | The seam's `solveMip()` refuses by name: a seam solve hands its caller the engine's status, and cuOpt's claim of optimality for an integer model is not taken. cuOpt's integer answer is taken at a coordinator's root alone (`solveMipRaw`, `pf.oracle.engine_gpu_mip`; `docs/configuration/oracle_and_engines.md`), where the product judges its point; `pf_CuOptMip_Tests` proves that path on the stub and on the device. |
| `deterministic` | **FALSE** | PDLP is a first-order method whose iterate depends on floating-point reduction order on the device. |
| `warmStartPrimal` / `warmStartDual` | **FALSE** | A solve through the seam (`solveLp`) starts cold and uses neither PDLP setter: it has no point to give, since cuOpt solves a copy and never writes its point into the caller's model, and it runs the library's default method where the setters serve PDLP alone. A warm start asked of it is not used, and the first request of a process is noted (`PF_ENGINE engine=cuopt warm_start=not_used`). The probe records whether the optional setters resolved; the root's own solve (`solveLpRaw`) is the one that calls them (s9). |
| `solvesCallerModel` | **false** | cuOpt solves a copy. The second engine for which this is true -- see below. |

### 5.1 `dualRays = false` has a real consequence, and E4 must enforce it

A resource child on cuopt **cannot produce a feasibility cut**. The F2 branch
([`engine_runtime.md`](engine_runtime.md) s3) already handles this correctly:
`hasRay` is false, `solvesCallerModel()` is false, so the third arm fires and
the child reports that **nothing was observed** rather than reading an unsolved
Osi model. That third arm exists because of exactly this case.

What is **not** built is a refusal that says so at *validation* time. Today a
cuopt binding at a `resourceSubproblem` is legal and would fail at run time
with an honest "no certificate obtained". Making that a submit-time refusal
derived from `caps().dualRays` is E4's, and it is the most valuable thing to
build next on this adapter.

**AMENDED AT cuopt2 (19.B39): the refusal exists.** The paragraph above is not
true of the tree. A `resourceSubproblem` bound to an engine whose
`caps().dualRays` is false must carry a guarantee whose `onUncertified`
fallback names a ray-capable engine, or validation refuses it, exit 4,
`solver.guarantee_ray_capability_required` (`pf_ProblemInput.cpp`, the
ray-capability rule); a fallback that is itself ray-incapable is
`solver.guarantee_fallback_ray_incapable`. With the fallback, the child
re-solves an infeasible recourse round on the fallback engine and tags the cut
`solver.ray_fallback` (`pf_SubprobService_Solver_Manager.cpp`). Lane
`pfe-fallback` proves it on the stub, lane `pfe004h-cuopt` on the real library
(section 7.4's amendment).

### 5.2 `solvesCallerModel = false`, for the second time

E2 found two defects of exactly this shape, one of which returned **44.0
against an oracle of 40.0** with every engine stamp correct. cuopt inherits the
fix rather than re-earning it -- but it is the reason the discriminator is a
seam method and not a highs special case, and any future engine that solves a
copy must say so.

---

## 6. ROLE LEGALITY, AND THE ORDERING

### 6.1 THE PAIRING RULE (the E2 ruling, standing)

> An engine's executability change carries its role-legality entry in the
> **same pass**.

E2 learned this the expensive way: an engine that is executable **and**
role-unconstrained is accepted at a price master, carries no note, and is then
silently rerouted through DIP. cuopt's executability became conditional this
pass, so its role entries land this pass.

### 6.2 The table, before and after

| Role | Before E3 | After E3 | Why |
|---|---|---|---|
| `priceSubproblem` | unconstrained | **LEGAL** | LP solve; the lane's document binds here |
| `resourceSubproblem` | unconstrained | **LEGAL** | LP recourse solve |
| `resourceMaster` | unconstrained | **REFUSED** | `caps().mip` is false -- that master performs an integral solve |
| `priceMaster` | unconstrained | **REFUSED** | dip is pinned there; no dispatch site exists |

**`Custom` is now the sole remaining unconstrained name.** Its own
executability refusal still guards it: it names no adapter, so there is nothing
to probe for and nothing to dispatch to.

Refusal travels through the **standing `solver.engine_role_incompatible`
code**. No new code string, no new message -- exactly as E2 did for highs.

### 6.3 THE ORDERING: role first, then probe

```
   an ILLEGAL role   -> refused with solver.engine_role_incompatible,
                        WHATEVER the probe reports
   a LEGAL role      -> gated on the probe; refused with a message
                        CONTAINING the probe outcome string
```

`solverEngineAllowedForRole()` **does not consult the probe at all**, and that
is the mechanical form of the rule. Legality is not availability, and
collapsing them would mean a GPU box and a CI box gave different *validation*
verdicts on a document that is wrong on both.

Both orderings are asserted -- in `pf_EngineCuOpt_Loader_Tests`, in
`pf_ProblemInput_Tests` (the four role answers taken again under a forced
probe and required to be identical), and end to end in
`--lane pfe-cuopt-refusal` branch 2, which runs an illegal-role document **with
a working library** and requires the refusal anyway. Branch 2 is the one that
would catch a reversal.

---

## 7. THE GATED SMOKE LANE (the host B procedure)

**`--lane all` NEVER includes this lane.** It needs a GPU, a driver and a cuOpt
install, none of which the default matrix's machines have. A lane that failed
everywhere it could not run would be disabled within a week and would then
prove nothing while appearing to.

Without `PF_E2E_CUOPT=1` it prints `SKIPPED (gated)` and exits 0.

**IN THE SUITE SINCE cuopt1 (19.B32).** The four real-cuOpt lanes --
`cuopt-smoke`, `cuopt-roles-smoke`, `pfe006-debt-cuopt`, `pfe006-farm-cuopt` --
are registered as `pf_e2e_<lane>`, label `cuopt`, through
`tests/e2e/run_cuopt_lane.sh <lane>`: it asks this build's `pf_App` (a dry run
of `Pf_e006_debt_cuopt` from a scratch directory) whether a cuopt binding can
execute in the session; if it can, the lane runs with `PF_E2E_CUOPT=1` (the
only variable the script sets: no library path, no preload); if the probe
refuses, it prints `SKIP (<lane>): cuOpt cannot run here (cuopt probe:
<outcome>)` and exits 77, which ctest reports as Skipped -- never as passed.
`ctest -LE cuopt` leaves them out. The library and the CUDA runtime are the
session's (7.1's `PF_CUOPT_LIB` and `LD_PRELOAD`): a session without them
reports the four Skipped, and ctest still prints "100% tests passed" over a
skipped set, so the Skipped lines are what to read.

**AMENDED AT cuopt2 (19.B39): six lanes.** `pfe006-sampled-cuopt` (the sampled
certification policy on cuopt's own claims: `Pf_e006_sampled_cuopt.problem.json`,
`tests/e2e/assert_pfe006_sampled_cuopt.sh`) and `pfe004h-cuopt`
(`Pf_e005c_fallback.problem.json` on the real library:
`tests/e2e/assert_pfe004h_cuopt.sh`) join the four, through the same
`run_cuopt_lane.sh` and the same CMake loop (label `cuopt`, `SKIP_RETURN_CODE`
77, `RESOURCE_LOCK dds_lane_260`). The suite is 241 tests; a session without
cuOpt reports the six Skipped.

### 7.1 Install

**CORRECTED AT M1 (campaign close) AGAINST THE SUPERVISED SMOKE STATION OF
2026-08-13/14.** The recipe below is the one that was actually executed on
host A; evidence `~/pf_run_reports/cuopt_smoke_20260813.txt`, sections S2, S2b
and S3. What this document said before was:

```bash
# The wheel is the least invasive route.
python3 -m pip install --upgrade nvidia-cuopt-cu12
python3 -c "import cuopt, pathlib, sys; print(pathlib.Path(cuopt.__file__).parent)"
find "$(python3 -c 'import cuopt,pathlib;print(pathlib.Path(cuopt.__file__).parent)')" \
     -name 'libcuopt*.so*'
```

and it does not work. `nvidia-cuopt-cu12` is not on PyPI at all -- the station's
first attempt returned, verbatim:

```
ERROR: Could not find a version that satisfies the requirement nvidia-cuopt-cu12 (from versions: none)
ERROR: No matching distribution found for nvidia-cuopt-cu12
```

The wheel is published on NVIDIA's own index, not on plain PyPI, and it is named
`libcuopt-cu13`. It also installs no importable `cuopt` Python module, so the
`import cuopt` locator above fails with `ModuleNotFoundError` even after a
successful install: the wheel ships the shared object under a `libcuopt`
package directory. THE MEASURED RECIPE:

```bash
# A venv, so the ~1.9 GB of CUDA dependencies stay off the system Python.
python3 -m venv ~/dev/venvs/cuopt
~/dev/venvs/cuopt/bin/pip install --extra-index-url=https://pypi.nvidia.com libcuopt-cu13

# The library is under the libcuopt PACKAGE, not under an importable module.
# Point PF_CUOPT_LIB at this EXACT path -- the probe dlopens it verbatim and
# does no soname search when the variable is set (section 4, step 2).
export PF_CUOPT_LIB=~/dev/venvs/cuopt/lib/python3.12/site-packages/libcuopt/lib64/libcuopt.so

# See section 3's GROUP B amendment: this wheel needs cudart made ambient.
export LD_PRELOAD=~/dev/venvs/cuopt/lib/python3.12/site-packages/nvidia/cu13/lib/libcudart.so.13
```

Measured on the station: `libcuopt-cu13` **26.8.0**, pulling `librmm-cu13`,
`nvidia-cudss-cu13`, `nvidia-nccl-cu13`, `nvidia-nvjitlink`, `rapids-logger` and
the `cuda-toolkit` 13.3.1 extras (cublas, cudart, curand, cusolver, cusparse,
nvtx) -- 449.6 MB for the cuOpt wheel alone. Section 3.1's step 2 then reported
`NONE` (no name we declare is missing from the installed header) and step 3
reported 60 exported `cuOpt` names with `NONE` missing from the export table, so
the hand-derived declaration subset was verified against a real install for the
first time.

**WSL2 note.** A WSL2 guest reaches the host GPU through `/usr/lib/wsl/lib`,
and `nvidia-smi` working there is necessary but **not** sufficient -- it proves
the driver shim, not that the CUDA runtime is loadable in-process. The probe's
`no_gpu` outcome is what distinguishes the two, and it is the outcome to expect
if the shim is present and the runtime is not.

### 7.2 Run

```bash
# 1. Confirm the device is visible AT ALL.
nvidia-smi

# 2. Point the probe at the real library and confirm it reports ok.
export PF_CUOPT_LIB=/path/to/libcuopt.so
tests/e2e/run_engines.sh --lane pfe-cuopt-stub   # must still pass

# 3. THE GATED LANE.
PF_E2E_CUOPT=1 PF_CUOPT_LIB=/path/to/libcuopt.so \
  tests/e2e/run_engines.sh --lane cuopt-smoke --domain 260 --inforepo-port 12360
```

### 7.3 What it asserts

1. **The declaration subset is right.** A real `libcuopt` loads, every required
   symbol resolves against the real export table, the probe reports `ok`. A
   wrong name surfaces as `symbol_mismatch:<name>` and the assert script names
   it as a *declaration defect*, not a machine problem.
2. **The arithmetic is right.** pfe001's matrix under `engine:cuopt` reaches
   the same objective as highs to **1e-4**, status Optimal -- and *also* matches
   pfe001's own hand oracle of 6.0. Parity alone would be satisfied by two
   engines wrong in the same direction; the hand oracle closes that gap.
3. **cuopt actually ran.** Engine stamps off the PF_LOG stderr stream (R5:
   never stdout). Since cuopt1 the document (`Pf_ecuopt_legal`) carries the
   terminal-only certification policy, so symphony runs as the CERTIFIER of
   the closing claims: the control is at least one `candidate_engine=cuopt;
   certifying_engine=symphony` record, and no symphony solve record at the
   children beyond the certifications recorded (it was "zero symphony solves"
   while the document carried no policy).
4. The model is LP-RELAXED in copies (cuopt's `caps().mip` is false: an
   integral price model is accepted at review and refused by the wrapper at
   run time, the block substituted -- B114).

### 7.4 WHAT HAS BEEN MEASURED, AND WHERE

E3 wrote this lane on a machine with no cuOpt (it printed `SKIPPED (gated)`).
It was first run by the supervised smoke station of 2026-08-13/14 (7.1), and
the twins by SF4 on 2026-08-15. cuopt1 (2026-10-05) measured all four on ONE
machine -- host A (WSL2, RTX 5090, driver 610.88), `libcuopt-cu13` from the
venv of 7.1 with the preloaded `libcudart.so.13` -- with the leaves' solve
records read from their streams: every cuopt price solve an LP, answered
`optimal` (`engine=cuopt; role=cuopt_lp` and `role=price_subproblem_lp`).
Without a certification path (the two documents as they stood before cuopt1)
the campaign ends `solver.terminal_claim_unsettled`, `cause=unproven;
claim_kind=no_policy`, exit 9, and since cuopt1 review refuses that binding
(`solver.price_engine_cannot_prove`); with the terminal-only policy the closing
claims are certified by symphony at the terminal round and the campaign ends
`optimal` (6.0 on the relaxed pfe001, -61 on pfe006), exit 0. What is NOT
measured: speed (row 21), a sanitized run with the real library (the
sanitizer recipes drop `LD_PRELOAD`, so the probe refuses there), and any other
machine.

**AMENDED AT cuopt2 (19.B39): what was measured.** On host A (RTX 5090, driver
610.88) and on host B (RTX 5070 Laptop GPU, driver 617.42), both WSL2 with
the venv's `libcuopt-cu13` and the preloaded `libcudart.so.13`:

* **The soak.** Each twin ran 20 times per host by `ctest -V`; the cuopt solve
  count per child, the rounds, the claims and the objective were equal on every
  run -- the debt twin 8 and 8 solves, 7 rounds, claims 5, 2 certified at the
  terminal, residual 3, -61; the farm twin 17 and 20 solves, 6 rounds, -61 --
  on both hosts. Wall time per run: 6.36 to 8.73 s (debt) and 6.04 to 6.73 s
  (farm) on host A, 6.14 to 6.40 s and 6.01 to 6.22 s on host B.
* **The sampled twin.** 7 rounds; the same five draws at the same child and
  round as the CPU lane `pfe006-sampled` (child A at rounds 4, 5, 6 and 7, child
  B at round 7); settlement claims 5, inline 2, skipped 3, at terminal 1,
  residual `10058@4,10058@6` -- on both hosts.
* **The resource role.** 40.0; each robot three cuopt recourse solves, two
  optimal (cut from cuOpt's multipliers) and one infeasible (re-solved by clp,
  `solver.ray_fallback`); the master installed 2 feasibility and 1 optimality
  cuts over 3 rounds -- the same counts as a highs twin of the document, which
  also reached 40.0 -- on both hosts.
* **The time limit.** `Pf_e006_debt_cuopt` with `engineTimeLimitSeconds` 60 on
  both children ran optimal -61 on host A, every cuopt solve `status=optimal`
  and every solve record carrying `limit_seconds=60; limit_source=binding`
  (section 11).
* **The dual orientation.** Section 2.2's amendment, on both devices.
* **The sanitized attempt.** Section 11.

Still NOT measured: speed (row 21), a stop at a cuOpt time limit on a real
device (row 21's instances), and a sanitized lane run (section 11).

---

## 8. THE STUBS

Three plain C shared objects under `tests/tools/cuopt_stub/`. **They do no
mathematics** -- the README there says so first and at length.

| Library | Probe outcome | What it pins |
|---|---|---|
| `libcuopt_stub.so` | `ok` | The loader, the status table, the acceptance branches |
| `libcuopt_stub_poor.so` | `symbol_mismatch:cuOptSetParameter` | That the symbol loop runs, **in order**, and runs **before** the device check |
| `libcuopt_stub_nogpu.so` | `no_gpu` | The fourth outcome -- every symbol resolves, zero devices |

Two details are deliberate and worth keeping:

* The poor stub stops at the **sixth** required symbol, not the last. A stub
  missing only the final one would pass whether the probe walked the list or
  spot-checked its end.
* The poor stub **provides** `cudaGetDeviceCount` reporting a device. A probe
  that asked the GPU question first would answer `ok`; that it answers
  `symbol_mismatch` is the evidence for the ordering.

`libcuopt_stub_nogpu.so` was added *after* the first run of the loader tests,
which claimed to reach "all four outcomes" and reached three. `no_gpu` is the
outcome operators will see most often on a mixed fleet, and leaving the most
common branch untested was the wrong trade.

**Safety.** Neither stub is ever installed on a default library search path.
They are reached only through an explicit `PF_CUOPT_LIB`, so a stub reporting
`deviceCount = 1` cannot make a real deployment believe it has a device.

---

## 9. WHAT E3 DID NOT BUILD

* **No MIP through the seam.** `caps().mip` is false, `solveMip()` refuses by
  name, and the refusal is pinned as entry **E2** in
  `tests/unit/pf_RefusalInventory_Engines_Tests.cpp`. That entry is
  **deliberately not conditional** and must never become so: installing cuOpt
  and plugging in a GPU makes entries 7 and 8 flip to acceptance; it does not
  and must not give the seam a MIP. The adapter's integer solve
  (`solveMipRaw`) is taken at a coordinator's root alone, under
  `pf.oracle.engine_gpu_mip`, where the product judges the point it returns.
* **No document option binds the integer solve to a role.** If one is ever
  built, entry E2 is **flipped, never deleted**.
* **No warm start through the seam.** The PDLP setters are *resolved* and
  recorded by the probe; a seam solve has no point to hand them, and `caps()`
  says so (both bits false). The ROOT's raw solve does use them: where a
  revision changed only the data of the root's fused LP, `solveLpRaw` is given
  the point of the root's last answer (`RawStart`: the primal by column and
  the duals by row, in the orientation the raw solve returns them) and hands
  it to PDLP through `cuOptSetInitialPrimalSolution` and
  `cuOptSetInitialDualSolution`, between the settings' creation and the solve
  (`RawResult::start`: `given`, `setters_missing`, `size_mismatch`,
  `refused_primal`, `refused_dual`; `oracle_and_engines.md`, section 4). The
  fresh-instance rule stands: the point is held by the root, not by the
  adapter, and is handed to each new settings object, which the solve
  destroys before it returns. The installed header documents the setters for
  PDLP and host memory, and does not say whether the library copies the
  arrays at the setter or reads them at the solve; the root's arrays outlive
  the call either way.
* **No ranged or free rows.** Osi `'R'`/`'N'` rows are **refused, not
  approximated**: cuOpt's create-from-arrays surface carries one sense and one
  RHS per row, and silently dropping the other end of a range would change the
  feasible set and report an optimum against a model the caller did not write.
* **No routing adapter.** cuOpt's routing solver is a different problem class
  with a different interface and no seam site.
* **No remote/gRPC mode.** cuOpt ships a self-hosted server; this adapter is
  in-process only.
* **No OSI-under-DIP.** cuopt is refused at `priceMaster` and there is no
  dispatch site there for any engine.

---

## 10. ROADMAP

1. **E4 -- the recourse consequence of `dualRays = false`.** A submit-time
   refusal derived from the capability, so a cuopt binding at a resource child
   is refused at validation instead of failing honestly at run time. s5.1.
2. **Measure the dual orientation.** The one piece of E1's discipline this pass
   could not apply. Until the gated lane runs on a real device, the `'L'`-row
   negation is a hypothesis. A cuopt entry in
   `pf_EngineHighs_MathGate_Tests`' 2x2 is the right shape.
3. **A role for the integer solve.** The integer path exists, proven by an
   adapter test (`pf_CuOptMip_Tests`), and is taken at a coordinator's root
   alone, where the product judges its point. Binding it to a document role
   would hand a seam caller the engine's status, which is not taken.
4. **Capability-driven refusal generally** ([`engine_seam.md`](engine_seam.md)
   s8.5). cuopt is the case that makes it pay: three of its refusals --
   resourceMaster, MIP, and the coming recourse one -- are all derivable from
   `caps()` rather than restated by name.
5. **Per-node provenance.** cuopt is a good second producer after HiGHS: it has
   a real termination vocabulary, and the mapping table is already total.

**AMENDED AT cuopt2 (19.B39).** Row 1 is done: the refusal exists (s5.1's
amendment), and lane `pfe004h-cuopt` runs the fallback on the real library.
Row 2 is done: s2.2's amendment; the case is in the loader target rather than
the HiGHS math gate, which does not compile the cuOpt wrapper.

---

## 11. AMENDED AT cuopt2 (19.B39): THE TIME LIMIT, THE TOLERANCES AND THE SANITIZED ATTEMPT

**The time limit.** `pf_Engine_CuOpt::solveLp` hands a positive
`timeLimitSeconds` -- the leaf's `pf.limits.engineTimeLimitSeconds`, which the
price and the resource leaf set on the engine before the solve it limits -- to
the library as `cuOptSetParameter(settings, "time_limit", "<seconds>")`,
between `cuOptCreateSolverSettings` and `cuOptSolve`. The name is
`CUOPT_TIME_LIMIT` of the installed
`cuopt/mathematical_optimization/constants.h`, which `cuopt_c.h` includes; the
seconds are printed by a default `std::ostringstream`, so 60 is `"60"`. A
non-success return is a named solver failure (`cuOptSetParameter("time_limit",
"<s>") failed with code <rc>.`). With 0 nothing is set and the solve runs under
the library's defaults, which the installed header does not state. A
`TIME_LIMIT` termination (5) maps to Unknown and sets
`pf_EngineSolveResult::timeLimit`; no value is read off it. The stop is proven
on the stub (`PF_STUB_FORCE_TIME_LIMIT=1`, with the parameter read back through
`PF_CUOPT_STUB_PARAM_FILE`; `pf_EngineCuOpt_Loader`), not on a device: the
schema's floor is 1 second and pfe006 solves in milliseconds, so a live stop
waits for row 21's instances.

**The tolerances.** None is set: the wrapper hands over the time limit only, so
every tolerance (`absolute_dual_tolerance`, `relative_dual_tolerance`,
`absolute_primal_tolerance`, `relative_primal_tolerance`,
`absolute_gap_tolerance`, `relative_gap_tolerance` and the rest) is the
library's default, which the installed header names but does not value. The
orientation case asserts to 1e-4; the devices returned 3.0000001 for a
multiplier of 3. The installed constants also name termination statuses 9 to
11 (`CONCURRENT_LIMIT`, `WORK_LIMIT`, `UNBOUNDED_OR_INFEASIBLE`) that
`pf_cuopt_c_decls.h` does not; they fall to the table's default, Unknown.

**The sanitized attempt.** The ASan recipe of record drops `LD_PRELOAD`
(`env -u LD_PRELOAD`), so its probe answers `no_gpu`. The variant that restates
the session's preload on the recipe's line -- `env LD_PRELOAD=<the venv's
libcudart.so.13>` with `asan_run.sh`'s `ASAN_OPTIONS`, `UBSAN_OPTIONS` and
`LSAN_OPTIONS`, `build-asan/pf_App ... --dry-run` -- still answers `no_gpu`,
exit 4. The preload survives (`LD_DEBUG=libs` shows `libcudart.so.13`
initialized after `libasan.so.8`); the device is invisible to a process whose
shadow gap ASan protects: the same line with `protect_shadow_gap=0` added to
`ASAN_OPTIONS` answers `ok`. No lane was run under that further variant, so B4
(no signature on the farming path) is not re-read on the real library; the
probe runs' own reports map to the standing vendor row V02 (leaks under
`libcuda.so.1`). ThreadSanitizer was not attempted: its recipe's `setarch -R`
and a CUDA runtime do not mix.

**AMENDED AT prng1 (row 20): the further variant runs two lanes, and B4 is
re-read.** With `:protect_shadow_gap=0` appended to `asan_run.sh`'s
`ASAN_OPTIONS`, its `UBSAN_OPTIONS` and `LSAN_OPTIONS` restated, the session's
preload restated (`env LD_PRELOAD=<the venv's libcudart.so.13>`) and
`PF_BUILD_DIR=<the worktree's build-asan>`, the probe answers `ok` and
`run_cuopt_lane.sh <lane> --keep` runs on the device on host A (RTX 5090):
`cuopt-smoke` PASS, and `pfe006-farm-cuopt` PASS with 21 checks, eight farm
stamps and 24 farmed exchanges -- the farming path, chosen for B4. Their 46
reports map to standing rows only: K04 (8) and K05 (24), the UBSan rows the
fast suite itself shows under ASan, and V02 (14), leaks under `libcuda.so.1`;
no `U??` row and no `ERROR: AddressSanitizer` report. The probe's own 2 map to
V02. B4 (no signature on the farming path), re-read on the real library: its
close is confirmed. ThreadSanitizer stays unattempted, for the reason above.
