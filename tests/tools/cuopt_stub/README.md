# `cuopt_stub` -- a loader fixture, not a solver

Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.

## What this is for, in one sentence

**These libraries do no mathematics.** They exist so that the cuOpt adapter's
`dlopen` order, its `dlsym` resolution, its status-mapping table and **both**
of its refusal branches can be exercised on a machine with no GPU and no cuOpt
installed -- which is every machine in the default test matrix.

## What they are NOT

They are **not** evidence that the adapter computes anything correctly, and no
test built on them may be described as proving that it does.

* The "solutions" below are hand-stated constants keyed to three recognized
  matrix shapes. Nothing solves.
* The symbol names match `pf_cuopt_c_decls.h` **because both were written from
  the same hand-derived declaration subset**. The two agreeing proves internal
  consistency and says *nothing* about whether either matches NVIDIA's shipping
  `cuopt_c.h`.
* Only the gated real-GPU lane (`run_engines.sh --lane cuopt-smoke` with
  `PF_E2E_CUOPT=1`) can test the adapter against a real library, and only a
  machine with a real cuOpt install can run it.

## The five libraries

| Library | Purpose | Probe outcome it produces |
|---|---|---|
| `libcuopt_stub.so` | The complete decl subset with canned behaviour | `ok` |
| `libcuopt_stub_poor.so` | Deliberately missing `cuOptSetParameter` onward | `symbol_mismatch:cuOptSetParameter` |
| `libcuopt_stub_nogpu.so` | Every symbol resolves; zero devices reported | `no_gpu` |
| `libcuopt_stub_lp.so` | `cuopt_stub.c` built without the integer interface (`cuOptIsMIP`): it solves LPs, and the integer solve is refused on it by name | `ok`, with `integerInterface` false |
| `libcuopt_stub_throws.so` | `cuopt_stub.c` compiled as C++ (`cuopt_stub_throws.cpp`), every entry point the same: its solve lets a C++ exception out of the C interface where `PF_STUB_THROW` names it -- `solve`: a `std::runtime_error`, "the stub's solve threw"; `solve_other`: an `int`; `solve_once`: that `std::runtime_error` from the next solve, which sets the variable to `solve_once_thrown`, every later solve answering -- as a library written in C++ may let a failure of its own out | `ok` |

Between them the first three reach **all four** probe outcomes -- the fourth,
`lib_missing`, needs no library at all.

`libcuopt_stub_nogpu.so` completes the loader tests' outcomes,
which claimed to reach all four outcomes and reached three. `no_gpu` is the
outcome operators see most often on a mixed fleet, so leaving the most common
branch untested would be the wrong trade. It returns SUCCESS with a count of zero,
which is the detail that matters: a probe checking only the return code and not
the count would answer `ok` there.

The symbol-poor variant stops in the **middle** of
`pf_CuOptProbe::requiredSymbols()` rather than at its end. A stub missing only
the last required symbol would pass whether the probe walked the whole list or
merely checked the last one; stopping at the sixth proves the loop runs and
pins which name comes back. It also *provides* `cudaGetDeviceCount` reporting a
device, so a probe that checked the GPU before the symbols would answer `ok`
and fail the test -- the **ordering** is what that fixture pins.

## The canned behaviour of `libcuopt_stub.so`

`cudaGetDeviceCount` reports **1**, unconditionally. That is what lets the
probe reach `ok` on a GPU-less machine, which is the point: the *acceptance*
branch of both refusals has to be testable in CI.

Three matrix shapes are recognized:

| Shape | Recognized by | `cuOptSolve` returns |
|---|---|---|
| **A -- optimal** | all of its data: minimize `2x + 2y` subject to `x + y >= 3`, `0 <= x, y <= 10` | `OPTIMAL`; objective `6.0`, primal `(2.25, 0.75)` (a point of that problem at its optimum), dual `(1.5)`, reduced costs `(0.5, 0.5)` |
| **B -- infeasible** | 2 variables, 2 constraints | `INFEASIBLE`, and **no ray of any kind** |
| **C -- integer** | all of its data and its variable types: minimize `2x + 3y` subject to `x + y >= 4.5`, `0 <= x <= 3`, `0 <= y <= 10`, `x` and `y` INTEGER (`'I'`, `'I'`); the same matrix with a continuous column is not C | `OPTIMAL`; objective `12.0`, primal `(3.0, 2.0)` (the integer optimum; the relaxation's is `(3, 1.5)`); the dual and reduced-cost getters fail for it, as an integer answer carries none; `cuOptIsMIP` answers 1 |
| anything else | -- | a defined error status |

Shape A's constants were chosen to be **distinctive** -- no zero, no one,
nothing a `memset` or an uninitialized buffer would produce by accident -- so a
test asserting them cannot pass on garbage.

Shape B exists for one reason: the documented cuOpt C API exposes **no**
infeasibility-certificate getter, which is why `caps().dualRays` is `false`.
Shape B is what lets a test prove the adapter reports infeasibility *without*
inventing a Farkas ray. There is deliberately no ray, certificate or
unboundedness-direction function anywhere in the stub -- that absence reproduces
the real API's shape.

Shape C is the integer solve's fixture (`pf_CuOptMip_Tests`): recognized only
with its integer types, it lets a test prove the adapter hands the variable
types over, and its answer is a point the product's own check admits while the
relaxation's point is one it refuses.

The "anything else" case is deliberately **not** a fourth canned answer. A stub
that answered every question would let a test pass while the adapter sent it a
matrix nobody intended.

## The recording surface of `libcuopt_stub.so`

Five environment variables, all read at call time. With none set, the stub
behaves exactly as above.

| Variable | Effect |
|---|---|
| `PF_CUOPT_STUB_PARAM_FILE=<path>` | `cuOptSetParameter` appends one line `<name>=<value>` to `<path>` per call, so a test can read which parameters the adapter handed over and with what value (the file is opened for append on each call; a file that cannot be opened makes the call return an error). The two starting-point setters append one line each, `initial_primal_solution=<size>:<first value>,<last value>` and `initial_dual_solution=...`, so a test can read that a point is handed over, of what size, and which (the values are not used: the stub's answers stay the hand-stated ones) |
| `PF_STUB_FORCE_TIME_LIMIT=1` | `cuOptGetTerminationStatus` answers `TIME_LIMIT` (5) for every recognized matrix, so a test can pin what the adapter does with a time-limited solve; the value getters answer as before, and the adapter must not read them |
| `PF_STUB_FAIL_GETTER=<termination\|objective\|primal\|dual\|reduced\|is_mip>` | that one getter returns an error and writes nothing, after a solve that succeeded (`is_mip`: `cuOptIsMIP`, asked before the solve), so a test can pin what the adapter does with a value it is not given |
| `PF_STUB_REFUSE_PARAM=<name>` | `cuOptSetParameter` refuses that one parameter and accepts every other, so a test can pin what the adapter does when a named parameter (the time limit) is refused; `initial_primal_solution` or `initial_dual_solution` makes that starting-point setter refuse its array |
| `PF_STUB_SOLVE_FILE=<path>` | every entry into `cuOptSolve` appends one line to `<path>`, so a test can tell a solve that is made from one that is not |

## The fourth stub

`cuopt_stub_infeasible.c` -> `libcuopt_stub_infeasible.so`.

**Every solve returns INFEASIBLE, for every matrix, with no certificate of any
kind.** Every value getter -- objective, primal, duals, reduced costs -- refuses.

It exists because the `pfe-fallback` lane needs a cuopt that says INFEASIBLE about the
model a real recourse child actually holds, and `cuopt_stub.c` cannot: that stub
classifies by SHAPE and recognizes exactly three matrices, none of which is a
robot cell. `pfe004h`'s recourse model would fall to `PF_STUB_SHAPE_UNKNOWN`,
`cuOptSolve` would return an error, and the campaign would abort on a solver
failure long before reaching the branch under test.

**Why answering INFEASIBLE about a feasible model is safe here**, stated because
it looks alarming:

* Its answer is never used as a number. INFEASIBLE-without-a-ray is precisely
  the condition that hands the whole round to the guarantee's ray-capable
  fallback engine, and from that point the fallback is the engine of record.
* So every number `--lane pfe-fallback` checks -- the objective against pf004b's
  independent oracle of 40.0, the cut counts, the gap -- is **clp's**. If the
  fallback ever failed to fire, the lane would not produce a slightly wrong
  answer: it would produce no cut, the master would see a silent child, and the
  campaign would abort. The failure mode is loud.
* Like the other three, it is reached only through an explicit `PF_CUOPT_LIB`.

A fourth library making a different claim, rather than a widened classifier in
an existing one -- the same trade as the no-GPU stub, which is written
instead of softening a claim about probe outcomes.

## Safety property

Neither library is ever installed on a default library search path. They are
reached **only** through an explicit `PF_CUOPT_LIB=<path>`, so a stub reporting
`deviceCount = 1` cannot make a real deployment believe it has a device.

`PF_CUOPT_FORCE_UNAVAILABLE=1` is the other half of that discipline: it is
one-directional and can only ever make cuopt *less* available. There is no
environment variable that can force `ok`.

## Building

Built under `-DPF_BUILD_TEST_TOOLS=ON`, inside the `we/e` block of the
top-level `CMakeLists.txt`:

```
cmake -S . -B build-tests -DPF_BUILD_TEST_TOOLS=ON -DPF_BUILD_UNIT_TESTS=ON
cmake --build build-tests -j5
```

They are plain C shared objects with no dependency on anything in this tree --
deliberately, because the act under test is a `dlopen` of a **foreign**
library. A stub that linked our own headers would be testing something subtly
different from what the product does. `libcuopt_stub_throws.so` is the one C++
object, because C cannot throw: it includes `cuopt_stub.c` whole and links
nothing from this tree either.
