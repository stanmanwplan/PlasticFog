# pfe006 -- THE FARM FIXTURE

Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.

The smallest price-directed instance on which SPECULATIVE FARMING can be shown
to pay and on which PROOF DEBT has anything to be in debt about, hand-solved
and dry-run-validated.

Lanes `pfe006-k1`, `pfe006-farm`, `pfe006-debt`, `pfe006-sampled` and
`pfe006-escalate` run it (section 9.1), beside the terminal-invariant lanes of
section 12.3 and the gated cuOpt twins of section 10.2. The numbers those lanes
assert are computed on paper below, from the code.

```
  app --> ovr --> root (RMP service 1038, priceMaster, dip)
                    |                        |
                    v                        v
          A (Sub 10058, highs)      B (Sub 10048, highs)
```

It is `pfe001`'s structure, file for file, with three deliberate changes:
every variable is CONTINUOUS, the option sets are bigger and SHAPED, and the
objective coefficients SUM TO EXACTLY ZERO. Each change is required by
something below.

---

## 1. THE PINNED DESIGN VALUES

Pinned here and quoted by `tests/unit/pf_SpeculationPrng_Tests.cpp`, so
the fixture's predictions and the code cannot drift apart.

| | | |
|---|---|---|
| child A module id | `10058` | the EARLY child -- exhausts first |
| child B module id | `10048` | the LATE child -- keeps the run going |
| RMP service id | `1038` | `priceMaster`, engine `dip` |
| shared capacity `cap` | `0.25` | `rmp.data` |
| `perturbation.epsilon` | `0.2` | in the schema's legal range (0, 1), and in the farm's working range (0.05, 0.5) |
| `perturbation.seed` | `20260815` | explicit, nonzero |
| `policy.seed` | `20260916` on the two sampled documents, `20260816` on every other | explicit, nonzero |
| `speculation.columns` K | `4` | one true exchange plus three perturbed |
| `certification.policy.sampleRate` p | `0.5` | |
| baseline round count **R1** at K = 1 | **7** | section 4 -- **6 until `050c785`** (section 11) |
| optimal objective **z\*** | **-61** | sections 3 and 4, two independent derivations |
| round index convention | 1-based over DIP PRICING ROUNDS | rounds 1 and 2 are DIP's phase-I rounds; rounds 3..7 are phase II (1 and 2..6 until `050c785`) |
| coefficient index convention | the child's own column order | which is `choices.data`'s order: `a1..a4`, `b1..b6` |

### 1.1 The instance

`choices.data`, with the derived quantities the rest of this file uses. A
child's block is `sum PICK == 1` with `0 <= PICK <= 1` continuous, so its
feasible set is a UNIT SIMPLEX and its extreme points are exactly the unit
vectors -- ONE PER OPTION. A child's pricing answer is therefore always "my
single cheapest option under the prices I is sent".

| child | option | cost | usage | on the lower hull? |
|---|---|---|---|---|
| A (10058) | `a1` | -90 | 0.5 | yes -- A's minimum cost |
| A (10058) | `a2` | -54 | 0.25 | yes |
| A (10058) | `a3` | 1 | 0 | yes -- A's minimum usage |
| A (10058) | `a4` | 685 | 0.75 | **NO -- BALLAST, see 2.2** |
| B (10048) | `b1` | -152 | 0.75 | yes -- B's minimum cost |
| B (10048) | `b2` | -150 | 0.625 | yes |
| B (10048) | `b3` | -123 | 0.5 | yes |
| B (10048) | `b4` | -93 | 0.375 | yes |
| B (10048) | `b5` | -31 | 0.125 | yes |
| B (10048) | `b6` | 7 | 0 | yes -- B's minimum usage |

Write `t` for the NEGATED dual of the coupling row (`t = -pi >= 0`, because the
row is `<=` in a minimisation). The FOLDED reduced cost the master sends a child
for option `i` is then

```
        f_i(t)  =  cost_i  +  t * usage_i
```

which is exactly `redCostX = c - u.A''` with one core row. The child returns
`argmin_i f_i(t)`. As `t` grows from 0, that argmin walks the LOWER CONVEX HULL
of the child's `(usage, cost)` points from minimum cost toward minimum usage,
and it changes at the BREAKPOINTS:

| hull edge | breakpoint `t` | arithmetic |
|---|---|---|
| A: `a1 -> a2` | **144** | `(-54 - -90) / (0.5 - 0.25) = 36 / 0.25` |
| A: `a2 -> a3` | **220** | `(1 - -54) / (0.25 - 0) = 55 / 0.25` |
| A: `a1 -> a3` (restricted) | **182** | `(1 - -90) / 0.5 = 91 / 0.5` |
| B: `b1 -> b2` | **16** | `(-150 - -152) / (0.75 - 0.625) = 2 / 0.125` |
| B: `b2 -> b3` | **216** | `(-123 - -150) / (0.625 - 0.5) = 27 / 0.125` |
| B: `b3 -> b4` | **240** | `(-93 - -123) / (0.5 - 0.375) = 30 / 0.125` |
| B: `b4 -> b5` | **248** | `(-31 - -93) / (0.375 - 0.125) = 62 / 0.25` |
| B: `b5 -> b6` | **304** | `(7 - -31) / 0.125 = 38 / 0.125` |
| B: `b1 -> b6` (restricted) | **212** | `(7 - -152) / 0.75 = 159 / 0.75` |

The breakpoints of each child increase along its hull (A: 144 < 220;
B: 16 < 216 < 240 < 248 < 304), which is what makes each list a genuine convex
hull rather than a list of points.

---

## 2. TWO CONSTRAINTS THE NUMBERS HAD TO SATISFY, AND WHY

### 2.1 THE COSTS SUM TO EXACTLY ZERO -- so DIP's initialization is derivable

> *Since `050c785` (`InitVarsLimit=0`, the Phase-I start):*
> **this subsection describes a start the product no longer uses.** `050c785`
> sets `InitVarsLimit=0` (`pf_RmpService_Solver_Manager.cpp`, `DecompAuto()`,
> the column-provenance rule), so `generateInitVars()` manufactures NO column
> and the master opens holding only its artificials. The argument below is
> correct and is kept as the record of why the coefficients sum to zero; what
> it no longer does is determine the initial columns. `a1` and `b1` still enter
> first, but for a different and WEAKER reason -- see section 4, round 1.

`DecompAlgo::generateInitVars()` (`DecompAlgo.cpp:3399`) builds the initial
columns by solving each block against a PERTURBED original cost vector:

```
    aveC = UtilAve(objCoeff, nCoreCols);          // the arithmetic MEAN
    ...
    srand(attempts);
    for (c = 0; c < nCoreCols; c++) {
        double r = 0.0;
        if (attempts != 0) { r = UtilURand(-aveC, aveC); }
        costeps[c] = objCoeff[c] + r;
    }
```

`UtilURand(a, b)` is `a + rand01 * (b - a)` over C's `rand()`. Attempt 0 is
unperturbed by construction; attempts 1 and upward are NOT, and their values
depend on the C library's generator -- which is reproducible on one machine and
not hand-derivable anywhere.

`m_param.InitVarsLimit` is 5 (`DecompParam.h:606`) and `limit2` is `2*limit`, so
with two blocks the loop runs attempts 0, 1 and 2 (2, then 4, then 6 columns)
and stops. Attempts 1 and 2 would therefore ordinarily decide two thirds of the
initial columns by `rand()`.

**Setting the coefficient sum to zero removes that dependence entirely.** The
ten coefficients

```
    A: -90 + -54 + 1 + 685  =  542
    B: -152 + -150 + -123 + -93 + -31 + 7  =  -542
                                     total  =  0
```

sum to exactly 0 in IEEE 754 (every value is an integer, so every partial sum is
exact), so `aveC` is exactly `+0.0`, and

```
    UtilURand(-0.0, +0.0) = -0.0 + rand01 * (0.0 - -0.0) = -0.0 + 0.0 = +0.0
```

for every `rand01` in [0, 1]. So `costeps[c] == objCoeff[c]` on EVERY attempt,
all three attempts solve the same unperturbed problem, and the initial column of
each block is its minimum-cost option -- `a1` for A and `b1` for B, each
uniquely, with margins of 36 and 2.

The three attempts append SIX columns rather than two, because
`createMasterProblem()` does not de-duplicate (`DecompAlgo.cpp:919`,
"TODO: check for duplicates in initVars"). Three identical copies of one column
impose three identical DUAL constraints, so the master's dual feasible region --
and therefore every dual quoted in section 4 -- is exactly what one copy of each
would give.

### 2.2 `a4` IS BALLAST, and it is never priced

The sum-to-zero condition cannot be met by shifting each child's costs alone.
Section 4 needs child A's folded minimum to be negative at the first phase-II
round (round 3; round 2 until `050c785`) and non-negative afterwards, which forces `a3 = 1` and `a1 = -90`; the same
requirement on B forces `b6 = 7` and `b1 = -152`. With those pinned, three A
coefficients and six B coefficients sum to `-143 + -542 + 685`, and only a
positive tenth coefficient can close it. `a4` is that coefficient.

**`a4` is never any child's argmin, for any dual, and the proof is two lines.**
`a4` costs 685 against `a1`'s -90 and uses 0.75 against `a1`'s 0.5, so for every
`t >= 0`

```
    f_a4(t) - f_a1(t)  =  (685 - -90) + (0.75 - 0.5) t  =  775 + 0.25 t  >  0
```

strictly. It is strictly dominated by `a1` in BOTH the phase-II folded cost and
the phase-I usage vector (0.75 against 0), and it is neither A's minimum cost
nor A's minimum usage, so it is not an initial column either. Every trace below
confirms it: `a4`'s folded cost is 844, 873.4, 863.5, 869 and 871 at the five
phase-II rounds, never within 800 of the winner.

### 2.3 EVERY USAGE IS STRICTLY LESS THAN 1 -- so phase I is one clean round

DIP's phase-I master minimises the sum of ARTIFICIALS, each of cost exactly 1.0
(`DecompAlgo.cpp`, `masterMatrixAddArtCol`: `colLB = 0`, `colUB = inf`,
`objCoeff = 1.0`). Reducing a block's convexity weight by `d` costs `d` on a
convexity artificial and saves `usage * d` on the coupling artificial, so it is
worth doing exactly when `usage > 1`. With every usage below 1 the phase-I
optimum is the trivial one and its duals are the two lines of round 1 below.

### 2.4 THE INITIAL MASTER IS NECESSARILY INFEASIBLE

`0.5 + 0.75 = 1.25 > 0.25 = cap`, so the two initial columns violate the
coupling row and DIP begins in `PHASE_PRICE1` -- which `DecompAlgoPC::phaseInit`
does at the root node unconditionally anyway (`DecompAlgoPC.cpp:113-116`).

This is not an accident of these numbers; it is FORCED, and the argument is
worth writing down because it is the reason every honest Dantzig-Wolfe trace in
this system has a phase-I prologue. The initial columns are each block's
minimiser of the ORIGINAL objective. If they jointly satisfied every coupling
row, that point would minimise the original objective over the whole feasible
set, the restricted master would already be optimal, and column generation would
converge in ONE round with nothing to show. An instance worth tracing must start
infeasible in the coupling rows.

---

## 3. ORACLE ONE, DERIVATION ONE: the full undecomposed LP, solved by hand

The problem is

```
    min   sum_{s,c} cost[s,c] * x[s,c]
    s.t.  sum_c x[A,c] = 1,  sum_c x[B,c] = 1        (the two blocks)
          sum_{s,c} usage[s,c] * x[s,c] <= 0.25      (the coupling row)
          0 <= x <= 1
```

Its Lagrangian dual on the coupling row, with `t = -pi >= 0`, is

```
    max_{t >= 0}  L(t),      L(t) = m_A(t) + m_B(t) - cap * t
```

where `m_s(t) = min_i f_i(t)` over child `s`'s options -- the same minimum the
child computes when it prices. `L` is concave and piecewise linear, and its
slope on any segment is

```
    L'(t) = usage(A's argmin at t) + usage(B's argmin at t) - cap
```

Reading the argmins off the breakpoint table of section 1.1:

| `t` range | A's argmin | B's argmin | `L'(t)` |
|---|---|---|---|
| `0 .. 16` | `a1` (0.5) | `b1` (0.75) | `0.5 + 0.75 - 0.25 = +1.0` |
| `16 .. 144` | `a1` (0.5) | `b2` (0.625) | `+0.875` |
| `144 .. 216` | `a2` (0.25) | `b2` (0.625) | `+0.625` |
| `216 .. 220` | `a2` (0.25) | `b3` (0.5) | `+0.5` |
| `220 .. 240` | `a3` (0) | `b3` (0.5) | `+0.25` |
| `240 .. 248` | `a3` (0) | `b4` (0.375) | `+0.125` |
| `248 .. 304` | `a3` (0) | `b5` (0.125) | `-0.125` |
| `304 .. inf` | `a3` (0) | `b6` (0) | `-0.25` |

The slope is positive up to 248 and negative after it, so

> **`t* = 248`, and it is UNIQUE** -- the slope changes sign at a single
> breakpoint rather than passing through a flat segment.

```
    m_A(248) = min(-90 + 124, -54 + 62, 1, 685 + 186) = min(34, 8, 1, 871) = 1
    m_B(248) = min(-152 + 186, -150 + 155, -123 + 124,
                   -93 + 93,  -31 + 31,  7)
             = min(34, 5, 1, 0, 0, 7) = 0                (a TIE: b4 and b5)

    z* = L(248) = 1 + 0 - 0.25 * 248 = 1 - 62 = -61
```

**The primal that attains it.** The tie between `b4` and `b5` at `t*` is where
the convex combination lives. A takes `a3` (usage 0). B takes
`lambda*b4 + (1-lambda)*b5` with

```
    0.375*lambda + 0.125*(1 - lambda) = 0.25   ->   0.25*lambda = 0.125
                                               ->   lambda = 0.5
```

so B's cost is `0.5*(-93) + 0.5*(-31) = -46.5 - 15.5 = -62`, A's is `1`, and the
total is **-61** with the coupling row TIGHT at 0.25. Strong duality holds, so
the hand primal and the hand dual agree and both are optimal.

### 3.1 The independent solves -- measured, not asserted

`Pf_e006_mono.zpl` is the hand-flattened monolith, compiled with the vendored
Zimpl and solved with three vendored binaries:

```
$ zimpl -t mps -o Pf_e006_mono Pf_e006_mono.zpl
Name: Pf_e006_mono.zpl   Variables: 10   Constraints: 3   Non Zeros: 18

$ $COIN_OR_INSTALL_DIR/bin/clp Pf_e006_mono.mps -solve -solution /dev/stdout
Optimal - objective value             -61
      2 PICK$1@2               1                       0      <- PICK$10058$a3
      7 PICK$1@7             0.5                       0      <- PICK$10048$b4
      8 PICK$1@8             0.5                       0      <- PICK$10048$b5

$ $COIN_OR_INSTALL_DIR/bin/cbc Pf_e006_mono.mps solve
Optimal objective -61 - 3 iterations time 0.002

$ $COIN_OR_INSTALL_DIR/bin/symphony -F Pf_e006_mono.mps
Solution Cost: -61.0000000000
PICK$1@2  1.0000000000   PICK$1@7  0.5000000000   PICK$1@8  0.5000000000
```

Three independent solvers, the same -61, and the same vertex the hand
computation picks out. `Pf_e006_mono.tbl` maps Zimpl's abbreviated column names
back, and it is committed so the mapping above can be checked rather than
trusted.

**A fourth agreement, and it is the sharpest one.** `clp` also prints the
optimal REDUCED COSTS: `33, 7, 0, 870` for A and `34, 5, 1, 0, 0, 7` for B.
Section 4's terminal round computes the folded costs `34, 8, 1, 871` and
`34, 5, 1, 0, 0, 7` at `t = 248` and the convexity duals `alpha_A = 1`,
`alpha_B = 0`. Subtracting gives `33, 7, 0, 870` and `34, 5, 1, 0, 0, 7` --
every one of the ten numbers, from a completely separate computation.

---

## 4. ORACLE ONE, DERIVATION TWO, AND ORACLE TWO: the K = 1 trace

Seven pricing rounds. Rounds 1 and 2 are DIP's phase I; rounds 3 through 7 are
phase II.

> *Under `InitVarsLimit=0`, the Phase-I start:* with DIP's init columns
> the trace would have six pricing rounds -- round 1 phase I, rounds 2 through
> 6 phase II -- beginning from the init columns `a1` (x3) and `b1` (x3) of
> section 2.1. Under the Phase-I start there are none, so the master's first round is priced with
> NO columns, and that round 1 becomes rounds 1 and 2. Its rounds 2..6
> are rounds 3..7 with every dual, every folded cost and every admission
> decision UNCHANGED -- the master holds `{a1, a3}` and `{b1, b6}` at the first
> phase-II round exactly as before (one copy of `a1`/`b1` instead of three,
> which section 2.1 already showed gives the same duals). **`z* = -61` is
> unchanged.** Confirmed round by round by lane `pfe006-debt` (published vector
> sizes 0/0, 3/5, 4/6...; replies `a1 b1`, `a3 b6`, `a2 b2`, `a3 b5`, `a3 b3`,
> `a3 b4`, `a3 b4`; claims at A 4-7 and B 7).

**The arithmetic replicated here is `pf_DecompApp::buildVarForBlock` and
`DecompAlgo`'s acceptance test, read at this HEAD:**

* `pf_DecompApp.cpp:1130-1132` -- `varRedCost += redCostX[inds[k]] * elems[k]`
  and `varOrigCost += m_objective[inds[k]] * elems[k]`, then
  `new DecompVar(inds, elems, varRedCost, varOrigCost, DecompVar_Point)`;
* `DecompAlgo.cpp:6417-6423` -- for a `DecompVar_Point` of this block,
  `setReducedCost(getReducedCost() - alpha)`, `alpha` being the convexity dual
  `u[nBaseCoreRows + b]`;
* `DecompAlgo.cpp:5259` -- **`if (varRedCost < -m_param.RedCostEpsilon)`**, with
  `RedCostEpsilon = 0.0001` (`DecompParam.h:691`).

So a column of block `s` is admitted iff `f_i(t) - alpha_s < -0.0001`, and since
every gap below is at least 0.333 the tolerance never decides anything here.

`redCostX` is `c - u.A''` in phase II and **`-u.A''` in phase I**
(`DecompAlgo.cpp:4538-4546`: "if in Phase I, c = 0"). `alpha` is stripped out of
the vector before it is published and is NOT sent to the child
(`pf_DecompApp.cpp:800` publishes `redCostX[...]` and nothing else).

The restricted master's dual is the same maximisation as section 3 taken over
the columns the master HOLDS:

```
    t_r = argmax_{t >= 0} [ M_A(t) + M_B(t) - cap * t ]
    alpha_s = M_s(t_r) = min over block s's columns IN THE RMP of f_i(t_r)
```

and the uniqueness of each `t_r` is checked below, round by round, because a
non-unique dual would make the trace a claim about which vertex the simplex
happened to return.

### ROUND 1 -- PHASE I, NO COLUMNS (since `050c785`)

The master holds only artificials: `+1`/`-1` on each convexity row and `sOL`
(coefficient -1) on the coupling row, each of cost 1. With no `lambda` the
convexity rows are met by their `+1` artificials at value 1, the coupling row
reads `0 <= 0.25` and is slack by 0.25, and the phase-I objective is **2**. The
basis (two artificials at 1, the coupling slack at 0.25) is nondegenerate, so
the dual is unique:

```
    coupling row slack basic                      ->  y0 = 0
    convexity artificial basic (cost 1, coeff 1)  ->  alpha_A = alpha_B = 1
```

`redCostX = -y0 * usage = 0` for EVERY option, so the published vector is EMPTY
(only non-zero entries are published; `rmp.out` prints
`newReducedCosts.varValues.size() = 0` for both blocks) and each child solves an
ALL-ZERO objective (`pf_SubprobService_Solver_Manager.cpp:388-396`). Every point
prices at **0**, and `0 - 1 = -1 < -0.0001`, so **whatever point comes back is
ADMITTED.**

> **THE ONE INPUT THIS TRACE DOES NOT DERIVE.** Which point comes back is the
> ENGINE'S choice among ten equally-priced vertices. HiGHS returns each child's
> FIRST model column -- **`a1`** and **`b1`** -- which is MEASURED (lanes
> `pfe006-debt`, `pfe006-farm`), not derived, and everything below is
> conditional on it. It matters: enumerating all 24 possible pairs gives `R1`
> anywhere from 4 to 8. Section 2.1 existed to
> keep exactly this kind of dependence out of the fixture; `050c785` traded the
> `rand()` dependence it removed for this one.

The child-side stamp reads `no_improving_column = 1` here too (objective 0),
and is vacuous for the reason given under round 2.

### ROUND 2 -- PHASE I (ROUND 1 with DIP's init columns)

Master columns: `a1` and `b1`, one copy each, from round 1. (With DIP's init columns:
`a1` (x3) and `b1` (x3), from section 2.1 -- the duals are the same.)

Phase-I objective: minimise the artificials. With `x` and `y` the two convexity
weights, the cost is `(1-x) + (1-y) + max(0, 0.5x + 0.75y - 0.25)`. At
`x = y = 1` it is `1.25 - 0.25 = 1.0`; reducing `x` costs `1` and saves `0.5`,
reducing `y` costs `1` and saves `0.75` (section 2.3), so **`x = y = 1` is the
unique optimum** and the basis `{lambda_a1, lambda_b1, sOL}` is nondegenerate
(all three at value 1), which makes the dual unique.

```
    sOL basic (cost 1, coefficient -1 on the coupling row):  1 + y0 = 0  ->  y0 = -1
    lambda_a1 basic (cost 0 in phase I):  0 - (y0*0.5 + alpha_A) = 0  ->  alpha_A = 0.5
    lambda_b1 basic:                      alpha_B = 0.75
```

`redCostX = -y0 * usage = usage`:

| | `a1` | `a2` | `a3` | `a4` | | `b1` | `b2` | `b3` | `b4` | `b5` | `b6` |
|---|---|---|---|---|---|---|---|---|---|---|---|
| published | 0.5 | 0.25 | **0** | 0.75 | | 0.75 | 0.625 | 0.5 | 0.375 | 0.125 | **0** |

* **A** returns `a3`, pricing objective **0**. `0 - 0.5 = -0.5 < -0.0001` --
  **ADMITTED**.
* **B** returns `b6`, pricing objective **0**. `0 - 0.75 = -0.75` --
  **ADMITTED**.

The phase-I master holds `{a1, a3}` and `{b1, b6}`; `lambda_a3 = 1`,
`lambda_b6 = 1` uses 0 of the capacity, so the phase-I objective is 0, which is
`<= PhaseIObjTol` (0.0005) and `masterPhaseItoII()` runs. **Phase I is exactly
TWO pricing rounds** (one until `050c785`).

> **A MEASURED PROPERTY OF PHASE I, reported rather than designed around.** The
> child-side stamp `no_improving_column` is
> `m_LastPriceObjective >= -1e-9`
> (`pf_SubprobService_Solver_Manager.cpp:2282-2284`). In phase I the published
> vector is a vector of USAGES, which are non-negative, so a child holding any
> zero-usage option prices at exactly 0 and the stamp reads 1 -- for BOTH
> children, in a round in which DIP admits both their columns. The stamp is
> vacuous in phase I by construction, for every fixture, and the emptiness
> claims this fixture is about are the phase-II ones.

### ROUND 3 -- phase II, `t = 212` (ROUND 2 until `050c785`)

RMP: A `{a1, a3}`, B `{b1, b6}`.
`M_A(t) = min(-90 + 0.5t, 1)` (kink 182); `M_B(t) = min(-152 + 0.75t, 7)`
(kink 212).

| `t` range | slope `= u_A + u_B - 0.25` |
|---|---|
| `< 182` | `0.5 + 0.75 - 0.25 = +1.0` |
| `182 .. 212` | `0 + 0.75 - 0.25 = +0.5` |
| `> 212` | `0 + 0 - 0.25 = -0.25` |

**`t_3 = 212`, unique.** `alpha_A = min(16, 1) = 1`;
`alpha_B = min(7, 7) = 7` (a tie, which is what makes 212 the kink).
Restricted dual value `= 1 + 7 - 53 = -45`.

| folded `f_i(212)` | `a1` | `a2` | `a3` | `a4` | | `b1` | `b2` | `b3` | `b4` | `b5` | `b6` |
|---|---|---|---|---|---|---|---|---|---|---|---|
| | 16 | **-1** | 1 | 844 | | 7 | **-17.5** | -17 | -13.5 | -4.5 | 7 |

* **A** returns `a2`, objective **-1**. `-1 - 1 = -2` -- **ADMITTED**.
  A's RMP is `{a1, a2, a3}`, which is A's ENTIRE HULL: **A is exhausted from
  here on.**
* **B** returns `b2`, objective **-17.5**. `-17.5 - 7 = -24.5` -- **ADMITTED**.

### ROUND 4 -- phase II, `t = 251.2` (ROUND 3 until `050c785`)

RMP: A complete, B `{b1, b2, b6}`. B's restricted kinks: `b1->b2` at 16,
`b2->b6` at `(7 + 150)/0.625 = 251.2`.

| `t` range | slope |
|---|---|
| `144 .. 220` | `0.25 + 0.625 - 0.25 = +0.625` |
| `220 .. 251.2` | `0 + 0.625 - 0.25 = +0.375` |
| `> 251.2` | `-0.25` |

**`t_4 = 1256/5 = 251.2`, unique.** `alpha_A = min(35.6, 8.8, 1, 873.4) = 1`;
`alpha_B = min(36.4, 7, 7) = 7` (tie `b2`/`b6`). Value `= 1 + 7 - 62.8 = -54.8`.

| folded `f_i(251.2)` | `a1` | `a2` | `a3` | | `b1` | `b2` | `b3` | `b4` | `b5` | `b6` |
|---|---|---|---|---|---|---|---|---|---|---|
| | 35.6 | 8.8 | **1** | | 36.4 | 7 | 2.6 | 1.2 | **0.4** | 7 |

* **A** returns `a3`, objective **1** `= alpha_A`. `1 - 1 = 0`, not
  `< -0.0001` -- **NO COLUMN. A's first EMPTINESS CLAIM, and it is INTERIOR.**
* **B** returns `b5`, objective **0.4**. `0.4 - 7 = -6.6` -- **ADMITTED**.

### ROUND 5 -- phase II, `t = 238` (ROUND 4 until `050c785`)

RMP: B `{b1, b2, b5, b6}`. Kinks: `b1->b2` 16, `b2->b5`
`(-31 + 150)/0.5 = 238`, `b5->b6` 304.

| `t` range | slope |
|---|---|
| `144 .. 220` | `+0.625` |
| `220 .. 238` | `0 + 0.625 - 0.25 = +0.375` |
| `238 .. 304` | `0 + 0.125 - 0.25 = -0.125` |

**`t_5 = 238`, unique.** `alpha_A = min(29, 5.5, 1) = 1`;
`alpha_B = min(26.5, -1.25, -1.25, 7) = -1.25` (tie `b2`/`b5`).
Value `= 1 - 1.25 - 59.5 = -59.75`.

| folded `f_i(238)` | `a1` | `a2` | `a3` | | `b1` | `b2` | `b3` | `b4` | `b5` | `b6` |
|---|---|---|---|---|---|---|---|---|---|---|
| | 29 | 5.5 | **1** | | 26.5 | -1.25 | **-4** | -3.75 | -1.25 | 7 |

* **A** returns `a3`, objective **1** `= alpha_A` -- **NO COLUMN. EMPTINESS
  CLAIM, INTERIOR.**
* **B** returns `b3`, objective **-4**. `-4 - (-1.25) = -2.75` --
  **ADMITTED**.

### ROUND 6 -- phase II, `t = 245.333...` (ROUND 5 until `050c785`)

RMP: B `{b1, b2, b3, b5, b6}`. Kinks: `b2->b3` 216, `b3->b5`
`(-31 + 123)/0.375 = 736/3 = 245.333...`, `b5->b6` 304.

| `t` range | slope |
|---|---|
| `216 .. 220` | `0.25 + 0.5 - 0.25 = +0.5` |
| `220 .. 245.33` | `0 + 0.5 - 0.25 = +0.25` |
| `245.33 .. 304` | `0 + 0.125 - 0.25 = -0.125` |

**`t_6 = 736/3`, unique.** `alpha_A = min(32.667, 7.333, 1) = 1`;
`alpha_B = min(32, 3.333, -0.333, -0.333, 7) = -1/3` (tie `b3`/`b5`).
Value `= 1 - 1/3 - 184/3 = -182/3 = -60.667`.

| folded `f_i(736/3)` | `a1` | `a2` | `a3` | | `b1` | `b2` | `b3` | `b4` | `b5` | `b6` |
|---|---|---|---|---|---|---|---|---|---|---|
| | 32.667 | 7.333 | **1** | | 32 | 3.333 | -0.333 | **-1** | -0.333 | 7 |

* **A** returns `a3`, objective **1** `= alpha_A` -- **NO COLUMN. EMPTINESS
  CLAIM, INTERIOR.** (A's third.)
* **B** returns `b4`, objective **-1**. `-1 - (-1/3) = -2/3` -- **ADMITTED**.

### ROUND 7 -- phase II, `t = 248` -- TERMINAL (ROUND 6 until `050c785`)

RMP: B holds all six. Kinks: `b3->b4` 240, `b4->b5` 248, `b5->b6` 304.

| `t` range | slope |
|---|---|
| `240 .. 248` | `0 + 0.375 - 0.25 = +0.125` |
| `248 .. 304` | `0 + 0.125 - 0.25 = -0.125` |

**`t_7 = 248 = t*`, unique.** `alpha_A = 1`; `alpha_B = 0` (tie `b4`/`b5`).
Value `= 1 + 0 - 62 = ` **`-61`**.

| folded `f_i(248)` | `a1` | `a2` | `a3` | `a4` | | `b1` | `b2` | `b3` | `b4` | `b5` | `b6` |
|---|---|---|---|---|---|---|---|---|---|---|---|
| | 34 | 8 | **1** | 871 | | 34 | 5 | 1 | **0** | **0** | 7 |

* **A** returns `a3`, objective 1 `= alpha_A` -- **NO COLUMN. EMPTINESS CLAIM,
  TERMINAL.**
* **B**'s minimum is 0, attained at `b4` AND `b5`, both already in the RMP.
  `0 - 0 = 0` -- **NO COLUMN. EMPTINESS CLAIM, TERMINAL.**

**CONVERGED. Seven pricing rounds (six until `050c785`). The restricted master's value is -61, which is
`z*` of section 3, reached by a different route.**

### 4.1 THE ROUND TABLE

| round | phase | `t` | `alpha_A` | A's min | A | `alpha_B` | B's min | B | RMP value |
|---|---|---|---|---|---|---|---|---|---|
| 1 | I | (`y0 = 0`) | 1 | 0 | **`a1` in** (engine's choice) | 1 | 0 | **`b1` in** (engine's choice) | 2.0 (phase-I obj) |
| 2 | I | (`y0 = -1`) | 0.5 | 0 | **`a3` in** | 0.75 | 0 | **`b6` in** | 1.0 (phase-I obj) |
| 3 | II | 212 | 1 | -1 | **`a2` in** | 7 | -17.5 | **`b2` in** | -45 |
| 4 | II | 1256/5 | 1 | 1 | EMPTY | 7 | 0.4 | **`b5` in** | -274/5 |
| 5 | II | 238 | 1 | 1 | EMPTY | -1.25 | -4 | **`b3` in** | -239/4 |
| 6 | II | 736/3 | 1 | 1 | EMPTY | -1/3 | -1 | **`b4` in** | -182/3 |
| 7 | II | 248 | 1 | 1 | EMPTY | 0 | 0 | EMPTY | **-61** |

*Since `050c785` (`InitVarsLimit=0`, the Phase-I start):* row 1 is new and rows
2..7 are the old rows 1..6 with nothing but the round index changed.

The restricted values `-45, -54.8, -59.75, -60.667, -61` decrease monotonically
to `z*` from above, which is what a restricted master's dual must do and is an
arithmetic check on the whole table.

### 4.2 THE EXHAUSTION TABLE -- every emptiness claim, marked

| child | round | claim | kind | why |
|---|---|---|---|---|
| A | 4 | EMPTY | **INTERIOR** | B still produces (`b5`); the run does not end |
| A | 5 | EMPTY | **INTERIOR** | B still produces (`b3`) |
| A | 6 | EMPTY | **INTERIOR** | B still produces (`b4`) |
| A | 7 | EMPTY | TERMINAL | both children empty; the run converges |
| B | 7 | EMPTY | TERMINAL | the same round |

(Every round above is one later than with DIP's init columns. There is
still NO claim in phase I: at rounds 1 and 2 the pricing objective 0 is
strictly below `alpha` -- 1 and 1, then 0.5 and 0.75 -- so both columns are
admitted. The adjudication has no phase test; a phase-I claim WOULD be ledgered
if one occurred.)

**Child A's improving columns are exhausted at the end of round 3, three rounds
before the run converges at round 7, and it therefore makes exactly THREE
INTERIOR emptiness claims.** That is
what a `terminal_only` or `sampled` certification policy needs in order to
differ from `always` at all: with one child every empty claim is terminal and
both policies degenerate.

**Oracle two: `R1 = 7`.** The baseline round count at K = 1. (`R1 = 6` until
`050c785`; conditional on the round-1
engine choice stated under round 1. Oracle one, `z* = -61`, is unchanged.)

### 4.3 The child-side stamp, measured against the trace

The stamp `no_improving_column` compares the pricing objective against ZERO; the
master's admission test compares it against `alpha`. They agree only when
`alpha` is 0. The fixture's cost anchors were chosen so that **child A's stamp
agrees with the trace at every phase-II round**, which is what makes A the child
the certification pattern of section 6 is defined on:

| round | A's objective | stamp | truth | B's objective | stamp | truth |
|---|---|---|---|---|---|---|
| 3 | -1 | improving | improving | -17.5 | improving | improving |
| 4 | 1 | EMPTY | EMPTY | 0.4 | EMPTY | improving -- **disagrees** |
| 5 | 1 | EMPTY | EMPTY | -4 | improving | improving |
| 6 | 1 | EMPTY | EMPTY | -1 | improving | improving |
| 7 | 1 | EMPTY | EMPTY | 0 | EMPTY | EMPTY |

(Rounds renumbered +1 for `050c785`; the objectives are lane
`pfe006-debt`'s measured `objective=` stamps for child A: 0, 0, -1, 1, 1, 1, 1.)

The single disagreement is B at round 4, and it is UNAVOIDABLE rather than a
design slip: round 4's dual `251.2` is the one round whose `t` overshoots `t*`,
`m_B` is non-decreasing in `t`, and so `m_B(251.2) > m_B(248)`. No choice of
cost anchor can make B's stamp read "improving" at a round where its folded
minimum exceeds its value at the optimum while also reading "empty" at the
optimum. It is recorded here rather than hidden, and it is a fact about the
CURRENT runtime's stamp, not about the fixture.

---

## 5. (c) THE PERTURBATION ARGUMENT -- K = 4 provably shortens this run

`epsilon = 0.2`, `perturbation.seed = 20260815`, `K = 4`. The multipliers are
`pf_PerturbationVector(20260815, subproblemId, roundIndex, k, u, n)` from
`pf_SpeculationPrng.h`, and every value below is that function's ACTUAL output,
asserted in `tests/unit/pf_SpeculationPrng_Tests.cpp`. The perturbed vector is

```
        c'_i = c_i * (1 + epsilon * u_i)
```

**Why round 3 and not rounds 1 or 2.** Rounds 1 and 2 are DIP's phase-I rounds
(section 4). Round 1 publishes the zero vector and round 2 the USAGE vector,
whose minimum entry is exactly 0 at each child's zero-usage option.
`0 * (1 + eps*u) = 0` for every draw, so no multiplicative perturbation can move
a phase-I argmin -- the argument is IMPOSSIBLE there, by proof rather than by
preference, and round 3 is the first round at which a farm has anything to
perturb. Both phase-I rounds farm all the same, because the gate at `alpha`
admits a phase-I cost of 0 against `alpha` 1, then 0.5 and 0.75, and every one
of those farms is inert: `proposed 4, distinct 1, admitted 1`.

### Child B (10048), round 3. The TRUE vector's argmin is `b2` at -17.5.

| | `b1` | `b2` | `b3` | `b4` | `b5` | `b6` | argmin |
|---|---|---|---|---|---|---|---|
| **TRUE** `f(212)` | 7 | **-17.5** | -17 | -13.5 | -4.5 | 7 | **`b2`** |

**k = 2** -- `u = (0.68474582143757545, 0.26726144032100385, 0.39233856529239164, -0.13260516311421844, -0.4023622778221736, -0.44460169915566938)`

| | `b1` | `b2` | `b3` | `b4` | `b5` | `b6` | argmin |
|---|---|---|---|---|---|---|---|
| perturbed | 7.9586441500126064 | **-18.435415041123512** | -18.333951121994133 | -13.14196605959161 | -4.1378739499600439 | 6.3775576211820626 | `b2` -- unchanged |

**k = 3** -- `u = (0.029985240370940192, -0.061050227527031486, -0.91985439991045759, -0.97725475272033324, 0.15080327500484869, 0.48839607398497997)`

| | `b1` | `b2` | `b3` | `b4` | `b5` | `b6` | argmin |
|---|---|---|---|---|---|---|---|
| perturbed | 7.041979336519316 | **-17.28632420365539** | -13.872495040304445 | -10.8614121676551 | -4.6357229475043633 | 7.6837545035789727 | `b2` -- unchanged |

**k = 4** -- `u = (-0.72302106924680642, -0.59619609402779483, 0.65533141874966061, -0.60707932709588963, -0.18439326626498254, -0.72796107585031011)`

| | `b1` | `b2` | `b3` | `b4` | `b5` | `b6` | argmin |
|---|---|---|---|---|---|---|---|
| perturbed | 5.9877705030544712 | -15.413313670902717 | **-19.228126823748845** | -11.860885816841098 | -4.3340460603615156 | 5.9808544938095656 | **`b3` -- DIFFERENT** |

**One of the three perturbed exchanges makes `b3` optimal where the true vector
makes `b2` optimal.** The mechanism is visible in the numbers: the true gap
between `b2` and `b3` is 0.5 on a magnitude of 17. At k = 4, `u[1]` shrinks
`b2` and `u[2]` grows `b3`, and `b3` wins by 3.81; at k = 2 both grow and `b2`
keeps the lead by 0.101; at k = 3 `b3` shrinks and `b2` wins by 3.41.

**The master-side re-verification admits `b3` on its merits, not on the
perturbation's word.** `pf_VerifyColumn` recomputes `b3`'s reduced cost against
the TRUE round-3 vector: `-17`, against `threshold = alpha_B = 7` and
`tolerance = 0.0001`. `-17 < 6.9999` -- **ADMIT**, and it is a genuinely
improving column, not a `rejected_nonimproving`. (Both rows are in
`pf_ColumnVerifier_Tests`.) B's farm stamp for round 3 is therefore
`K = 4, K_effective = 4, proposed = 4, distinct = 2, admitted = 2`.

### Child A (10058), round 3: the farm gains nothing, and that is honest

A's true vector is `(16, -1, 1, 844)`, and `a2` is its ONLY negative entry.
Multiplication by `(1 + 0.2u) > 0` preserves sign, so no perturbation can make a
positive entry beat a negative one. The three perturbed exchanges return `a2`,
`a2`, `a2` at `-1.1014674973312621`, `-0.90968468909923195` and `-1.0552665881986996`. A's farm
stamp for round 3 is therefore
`K = 4, K_effective = 4, proposed = 4, distinct = 1, admitted = 1`, which is
three wasted solves and exactly the "farming off and farming on with everything
duplicated produce the same run" property `speculative_farming.md` s3 requires.

### The K = 4 trace, and the round it saves

With `b3` admitted at round 3 alongside `b2`, the restricted master at round 4
holds `{b1, b2, b3, b6}` and the trace becomes:

| round | `t` | A | B | farm stamps |
|---|---|---|---|---|
| 1 | phase I, no columns | `a1` in | `b1` in | A, B (inert) |
| 2 | phase I | `a3` in | `b6` in | A, B (inert) |
| 3 | 212 | `a2` in | **`b2` AND `b3` in** | A (inert), **B distinct 2** |
| 4 | 260 | EMPTY | `b5` in (1.5 against `alpha` 7) | B (inert: gap >= 3.18) |
| 5 | 736/3 | EMPTY | `b4` in (-1 against `alpha` -1/3) | B (inert: gap >= 0.54) |
| 6 | 248 | EMPTY | EMPTY | none |

`t_4 = 260` is the `b3 -> b6` kink of B's restricted set `{b1, b2, b3, b6}`
(`(7 + 123)/0.5`), unique because the slope is `+0.25` below it and `-0.25`
above, and the restricted value is `1 + 7 - 65 = -57`. `t_5 = 736/3` is the
`b3 -> b5` kink of section 4's round 6 (`+0.25` below, `-0.125` above), and
`t_6 = 248 = t*` (`+0.125` below, `-0.125` above), where both children claim
empty and the value is **-61**. The farms of rounds 4 and 5 are inert because
B's gap is wider than a 20% per-coefficient perturbation can cross: `b5`'s 1.5
against `b4`'s 4.5 at `t = 260`, and `b4`'s -1 against the -1/3 of `b3` and `b5`
at `t = 736/3`. **Eight stamps (1A 1B 2A 2B 3A 3B 4B 5B), 24 perturbed
exchanges, six PRODUCTIVE rounds.**

> **K = 4 converges in SIX productive rounds where K = 1 takes SEVEN, on the same
> instance, to the same -61.** `b3` enters at round 3 instead of round 5.

A run may publish one pricing round more than the six: DIP's `LB >= UB` stop
test (`DecompAlgo.cpp:1858`) is an exact floating-point comparison, so a run can
re-price once at unchanged duals (section 11 says how the farm lane pins that).

The saving is one round out of seven for three extra solves per farmed block per
round -- which is the honest shape of the trade `speculative_farming.md` s1
describes: farming buys COLUMNS PER ROUND, and it is worth it exactly when the
pricing call is the bottleneck and the master is not.

---

## 6. (g) THE CERTIFICATION PATTERN -- what a sampled policy does here

`policy.seed = 20260916` (the two sampled documents), `mode = sampled`,
`sampleRate p = 0.5`. The runtime certifies inline **iff
`pf_CertificationDraw(seed, subproblemId, roundIndex) < p`**, and the draws are
`pf_SpeculationPrng.h`'s actual outputs, asserted in `pf_SpeculationPrng_Tests`.

Over child A's THREE INTERIOR emptiness claims (section 4.2):

| round | claim | `pf_CertificationDraw(20260916, 10058, r)` | `< 0.5` ? | decision |
|---|---|---|---|---|
| 4 | interior | `0.87150164279795583` | no | **SKIPPED -- proof debt +1** |
| 5 | interior | `0.042528866282615985` | yes | **CERTIFIED inline** |
| 6 | interior | `0.56627762073313936` | no | **SKIPPED -- proof debt +1** |

> *Since `050c785`:* the interior claims are at rounds 4, 5 and 6, not 3, 4
> and 5 (section 11), and the draw is keyed on the round, so a schedule that
> moves re-keys the draws rather than relabelling them: the table above is the
> draw at each of today's tuples.

**The pattern is SKIP, CERTIFY, SKIP.** It contains at least one skip and at
least one inline certification, which is what the pattern needs, and the same
seed gives child A a terminal SKIP and child B a terminal CERTIFY, which is
what the override below needs. That combination is why the sampled documents
carry 20260916: at 20260816 the stream certifies A's terminal claim inline, so
the override would never be exercised, and of the ten seeds 20260816..20260825
none gives the combination; of 20260916..20260925, 20260916 is the one that
does.

**The terminal round is not sampled.** At round 7 both children claim empty and
the candidate-terminal interception fires. A's draw there is
`0.60551957115715138`, which would say SKIP -- and the TERMINAL INVARIANT
overrides it, because no run may converge on an unproven, uncertified claim and
there is no combination of policy values that switches that off
(`speculative_farming.md` s5.3). B's draw at round 7 is
`0.43680814135176171 < 0.5`, so B certifies inline and only A's claim reaches the
interception. **The fact that A's terminal draw says SKIP is the point**: a
lane that asserts A's terminal claim is certified is asserting the override
rather than the draw.

### 6.1 The settlement these numbers predict

| field | value | from |
|---|---|---|
| `claims` | **5** | A at rounds 4, 5, 6, 7; B at round 7 |
| `certified_inline` | **2** | A r5, B r7 |
| `skipped` | **3** | A r4, A r6, A r7 |
| `certified_at_terminal` | **1** | A r7, by the interception |
| `audit_failures` | **0** | no claim here is false |
| `escalated` | **0** | escalation needs an `audit_fail` |

Riders: three -- two inline (A r5, B r7) and one terminal (A r7). Lane
`pfe006-sampled` asserts every draw and every count above.

The TWO skips that are NOT settled at the terminal round are A's rounds 4 and 6,
named in the settlement as `residual=10058@4,10058@6`. How the proof-debt ledger
discharges a past round's debt is not this fixture's to state; this fixture
supplies the rounds, the draws and the decisions.

### 6.2 THE ENGINE CONSTRAINT THE CERTIFICATION LANES MUST HONOUR

**None of section 6 happens with the base document as it stands, and the reason
is worth stating loudly.** The certification path is entered only for a claim
that is BOTH terminal-capable and UNPROVEN
(`pf_SubprobService_Solver_Manager.cpp:2301`: `noImprovingColumn && !m_LastPriceProven && guarantee.present && ...`).
Both children here bind `highs`, which reports `caps().proofStatuses` TRUE, so
every claim above is PROVEN by its own engine and no debt is ever incurred.

The certification lanes must therefore either bind an engine that cannot prove its own
claims -- `cuopt` is the one this build has -- or set the test hook
`PF_PRICING_FORCE_UNPROVEN` on child A. The draws, the rounds and the pattern
are unchanged by that choice, because no seed in this design depends on the
engine.

---

## 7. THE VARIANT DOCUMENTS

Only ACCEPTED-form documents are stored in this directory. The base document
carries no `solver.speculation` and no `guarantee.certification`, and it
dry-runs green. Each variant below adds one or both of those blocks. A runtime
without the machinery to execute them refused all four at submit; each is
accepted, stored (sections 9.3 and 10.1) and run by its lane.

Each variant is the base document with `problem.id` changed and the block below
added to **both** `child_a` and `child_b`'s `priceSubproblem.solver`.

### 7.1 `pfe006_farm` -- lane `pfe006-farm`

```json
"speculation": {
  "columns": 4,
  "perturbation": {
    "epsilon": 0.2,
    "seed": 20260815
  }
}
```

Refused at submit, before the runtime executed speculative farming, with
`error [solver.speculation_not_executed]` at
`/topology/nodes/child_a/services/priceSubproblem/solver/speculation` (and the
same for `child_b`; `pf_App` exit code **4**).

### 7.2 `pfe006_debt` -- lane `pfe006-debt`

```json
"guarantee": {
  "requirement": "exact_required",
  "certification": {
    "policy": {
      "mode": "terminal_only",
      "seed": 20260816
    }
  }
}
```

Refused at submit, before the runtime executed deferred certification, with
`error [solver.certification_mode_not_executed]` at
`/topology/nodes/child_a/services/priceSubproblem/solver/guarantee/certification/policy/mode`.

### 7.3 `pfe006_sampled` -- lane `pfe006-sampled`

```json
"guarantee": {
  "requirement": "exact_required",
  "certification": {
    "policy": {
      "mode": "sampled",
      "sampleRate": 0.5,
      "seed": 20260916
    }
  }
}
```

Refused at submit, before the runtime executed sampled certification, with
`error [solver.certification_mode_not_executed]` at the same pointer.

### 7.4 `pfe006_escalate` -- lane `pfe006-escalate`

The sampled block of 7.3 with `seed` 20260816 AND the speculation block of 7.1,
on both children --
the shape an `audit_fail` has to be manufactured on, because escalation is a
property of a run that is both farming and sampling. It drew **four** errors at
submit: both codes, on both children.

---

## 8. FILES

| file | what it is |
|---|---|
| `Pf_e006.zpl` | the root master; installed as `Pf.zpl` by the harness |
| `Sub_01.zpl` | the per-child block rows, included by the root |
| `Pf_e006_mono.zpl` | **the oracle** -- hand-flattened, never distributed |
| `Pf_e006_mono.mps` / `.tbl` | the compiled oracle, kept so section 3.1 is reproducible |
| `Pf_e006.problem.json` | **the base document** -- no speculation, no certification |
| `choices.data`, `rmp.data`, `subprobs.data` | the instance data |
| `README.md` | this file |

**The LP-relaxation check, recorded.** Both models compile under the vendored
Zimpl 3.8.0 at `$ZIMPL_LIB_INSTALL_DIR/bin/zimpl` with an **EMPTY** integer
section: the `MARKER 'INTORG'` and `MARKER 'INTEND'` lines are ADJACENT, with
zero columns between them, so `getNumIntegers()` is 0 and the price dispatch
takes the `solveLp()` arm.

```
$ zimpl -t mps -o Pf_e006 Pf_e006.zpl
Name: Pf_e006.zpl   Variables: 10   Constraints: 3   Non Zeros: 18
$ grep -n MARKER Pf_e006.mps
18:    MARK0000  'MARKER'                 'INTORG'
19:    MARK0001  'MARKER'                 'INTEND'
```

`Pf_e006.mps` / `.tbl` are NOT committed: the root model's compiled form is
produced by the RMP service at run time, and pfe001 commits only its monolith's.

**The base document's dry run**, exit code 0, `compatibleWithCurrentRuntime = true`, measured on the tag
([labels on other pages](https://stanmanwplan.github.io/PlasticFog/measurements/#labels-on-other-pages)), with `...` where lines are left out:

```
$ pf_App --problem <stage>/Pf_e006.problem.json --source-root <stage> --dry-run
...
Problem definition committed: revision 1, content hash f445bc2f12ca89ce149c4759632673e22468724b41479f75bf0515f01e53a45b (full replacement)
Loaded problem 'pfe006_farm_base' version 1.0.0 (3 node(s), 2 boundary/boundaries).
...
compatibleWithCurrentRuntime = true
...
```

---

## 9. AS BUILT -- the K = 1 and farm lanes

### 9.1 The lanes

`tests/e2e/run_engines.sh` runs the fixture. Two of its lanes, neither in
`--lane all`:

```
tests/e2e/run_engines.sh --lane pfe006-k1   --domain 260 --inforepo-port 12360
tests/e2e/run_engines.sh --lane pfe006-farm --domain 260 --inforepo-port 12360
```

`pfe006-debt`, `pfe006-sampled` and `pfe006-escalate` run the certification
variants (section 7).

### 9.2 BOTH ORACLES CONFIRMED BY A RUNNING SYSTEM

Section 4 derives them on paper, from the code.
Lane `pfe006-k1` measured both, on a real six-process constellation:

| oracle | derived (section 4) | measured (lane `pfe006-k1`) |
|---|---|---|
| `z*` | **-61** | `envelope objective: -61.0` |
| `R1` | **6** | `pricing rounds observed: 6` |

(*This measurement is of the start with DIP's init columns. Under the Phase-I start `R1` is 7, derived
in section 4 and measured by lanes `pfe006-k1` and `pfe006-debt`; see section
11.*)

The round count is read off `pf_DecompApp::pricingDiag`'s existing
`phase=publish; round=<n>` records on the RMP's structured stderr stream -- the
number of DISTINCT round values -- so it needed no new output and no debug
switch. Both children published exactly 6 replies each and both took the
`solveLp()` arm 6 times, which is section 8's LP-relaxation claim measured rather
than compiled.

And the farm lane measured the (c) argument: **5 rounds where K = 1 takes 6, to
the same -61.** Section 5's central claim, confirmed.

### 9.3 The stored farm document

`Pf_e006_farm.problem.json` is section 7.1's variant -- this file's base
document with `problem.id` changed from `pfe006_farm_base` to `pfe006_farm` and
section 7.1's `speculation` block added to both children's
`priceSubproblem.solver` -- with one more change: its `problem.description`
opens *"This is the FARM form: it carries a solver.speculation block (columns
4, epsilon 0.2, seed 20260815) on BOTH children and NO guarantee.certification
policy"* where the base document's reads *"This is the BASE form: it carries NO
solver.speculation block and NO guarantee.certification policy"*. The file
therefore differs from section 7.1's variant in exactly this one description
string and in nothing else, which is stated here so the difference is a record
rather than a drift. Nothing reads `problem.description` (section 10.1).

### 9.4 WHAT THE RUN DID **NOT** REPRODUCE -- the farm schedule, and why

Section 5 predicted which rounds farm on the assumption that the master-side
admission gate would test a candidate against the block's convexity dual
`alpha`. **It tests against 0 instead**, because `alpha`
is neither a parameter of DIP's batch pricing hook nor reachable from it
(`docs/design/speculative_farming.md` section 9 carries the whole result, with
the vendor declaration verbatim).

A gate at 0 admits a k = 1 column iff its TRUE folded cost is strictly negative.
Reading the costs straight off section 5's own K = 4 table:

| round | `t` | block | k = 1 folded cost | farms at gate 0? | would farm at gate alpha? |
|---|---|---|---|---|---|
| 1 | phase I | A / B | 0 / 0 | **no** / **no** | yes / yes (both inert) |
| 2 | 212 | A / B | -1 / -17.5 | **YES** / **YES** | yes / yes |
| 3 | 260 | A / B | 1 / 1.5 | no / **no** | no / yes (inert) |
| 4 | 736/3 | A / B | 1 / -1 | no / **YES** | no / yes |
| 5 | 248 | A / B | 1 / 0 | no / no | no / no |

**Three farm stamps, and the one that decides the run is among them.** The
measured stamps, verbatim from the RMP's stderr:

```
subproblem_id=10058; engine=highs; round=2; K=4; K_effective=4; proposed=4;
  distinct=1; admitted=1; rejected_nonimproving=0; rejected_cost=0;
  rejected_malformed=0; threshold=0; tolerance=0.0001
subproblem_id=10048; engine=highs; round=2; K=4; K_effective=4; proposed=4;
  distinct=2; admitted=2; rejected_nonimproving=0; rejected_cost=0;
  rejected_malformed=0; threshold=0; tolerance=0.0001
subproblem_id=10048; engine=highs; round=4; K=4; K_effective=4; proposed=4;
  distinct=1; admitted=1; rejected_nonimproving=0; rejected_cost=0;
  rejected_malformed=0; threshold=0; tolerance=0.0001
```

**Section 5's round-2 predictions are EXACT, on both children.** Child A:
`proposed 4, distinct 1, admitted 1` -- the farm that gains nothing, because A's
true vector has one negative entry and a positive multiplier cannot make a
positive entry beat it. Child B: `proposed 4, distinct 2, admitted 2` -- the
farm that pays, with `b3` admitted beside `b2` on its own recomputed merits.
Every hand-computed number in section 5's central argument is reproduced by the
running system.

The two farms the conservative gate declines -- round 1's and round 3's -- are
precisely the ones section 5 and section 4 already showed to be inert: a
multiplicative perturbation leaves zero alone, so a phase-I farm cannot move an argmin;
and at round 3 the gap from `b5` (1.5) to `b4` (4.5) is far wider than a 20%
per-coefficient perturbation can cross. **The objective and the round count are
untouched by the difference**, which is why both oracles hold exactly.

### 9.5 What the perturbation's index order turned out to be

Does `u[i]` count PUBLISHED entries or MODEL columns? **It counts MODEL COLUMNS** --
the block's compiled `.tbl` order, which is `choices.data`'s order, exactly as
this file's section 1 "coefficient index convention" row already stated. The
perturbation is applied to every model column and the existing nonzero-publish
rule is applied afterwards, to the PERTURBED values. Perturbation precedes the
filter, always.

---

## 10. AS BUILT -- the certification documents and the cuOpt twins

### 10.1 The three certification documents

`Pf_e006_debt.problem.json`, `Pf_e006_sampled.problem.json` and
`Pf_e006_escalate.problem.json` are their section 7 variants with one change
each: the `problem.description` states what its own file actually carries (the
debt and escalate descriptions also name the ratchet entry that refused them
and the lane that executes them):

| document | the description opens | refused by | executed by |
|---|---|---|---|
| `Pf_e006_debt.problem.json` | *"This is the DEBT form: it carries a guarantee.certification policy (mode terminal_only, seed 20260816) on BOTH children and NO solver.speculation block."* | **S2** | `pfe006-debt` |
| `Pf_e006_sampled.problem.json` | *"This is the SAMPLED form: it carries a guarantee.certification policy (mode sampled, sampleRate 0.5, seed 20260916) on BOTH children and NO solver.speculation block."* | **S3** | `pfe006-sampled` |
| `Pf_e006_escalate.problem.json` | *"This is the ESCALATE form: it carries a guarantee.certification policy (mode sampled, sampleRate 0.5, seed 20260816) AND a solver.speculation block (columns 4, epsilon 0.2, seed 20260815) on BOTH children."* | **S3** | `pfe006-escalate` |

**THE CONSEQUENCE, STATED PLAINLY.** The three stored documents are **not
byte-for-byte their section 7 originals.** Each differs from its section 7
variant in exactly ONE description string and in nothing else -- not a value,
not a key, not a block -- the same difference section 9.3 records for the farm
document.

**AND IT IS RUNTIME-INVISIBLE, MEASURED RATHER THAN ASSERTED.** Nothing reads
`problem.description`: the three lanes give the same normalized-output shas
with the base description and with their own -- `pfe006-debt`
`fc70f943f7695e74` (32 normalized lines), `pfe006-sampled` `64f8a98ac2d5f408`
(36), `pfe006-escalate` `9934d2b24de14c77` (16).

`tests/fixtures/pfe006/Pf_e006.problem.json`, the BASE document, keeps the
BASE description.

### 10.2 TWO NEW STORED DOCUMENTS -- the cuOpt twins

`Pf_e006_farm_cuopt.problem.json` and `Pf_e006_debt_cuopt.problem.json` are
added beside the five documents already here. Each is derived from its CORRECTED
parent by **EXACTLY THREE CHANGES and nothing else**, and the derivation counted
every substitution before it made it rather than promising the result:

| # | Change | farm twin | debt twin |
|---|---|---|---|
| 1 | `problem.id` | `pfe006_farm` -> `pfe006_farm_cuopt` | `pfe006_debt` -> `pfe006_debt_cuopt` |
| 2 | BOTH children's `solver.engine` | `highs` -> `cuopt` | `highs` -> `cuopt` |
| 3 | the description's FIRST sentence | replaced, naming the derivation | replaced, naming the derivation |

**The price master still binds `dip` in both**, because dip is the only engine
legal at a price master. Every pinned design value of section 1 -- `epsilon`
0.2, `perturbation.seed` 20260815, `policy.seed` 20260816, `columns` K = 4, the
child module ids -- is byte-identical to the parent's, and so is every metadata
string past the first sentence.

Section 7's rule -- "Only ACCEPTED-form documents are stored in this directory"
-- is satisfied: both are accepted and both execute. They are reached ONLY by
the two GATED lanes, which need a real cuOpt install and a GPU:

```
env PF_E2E_CUOPT=1 \
    PF_CUOPT_LIB=<...>/libcuopt/lib64/libcuopt.so \
    LD_PRELOAD=<...>/nvidia/cu13/lib/libcudart.so.13 \
    tests/e2e/run_engines.sh --lane pfe006-farm-cuopt --domain 260 --inforepo-port 12360

env PF_E2E_CUOPT=1 \
    PF_CUOPT_LIB=<...>/libcuopt/lib64/libcuopt.so \
    LD_PRELOAD=<...>/nvidia/cu13/lib/libcudart.so.13 \
    tests/e2e/run_engines.sh --lane pfe006-debt-cuopt --domain 260 --inforepo-port 12360
```

Neither joins `--lane all`; without the gate both print `SKIPPED (gated)` and
exit 0. The full environment, and why the `LD_PRELOAD` is not decoration, is in
`tests/e2e/run_engines.sh`'s header and in `docs/design/engine_cuopt.md` s3 and
s7.

### 10.3 SECTION 6.2's ENGINE CONSTRAINT, MEASURED FROM THE OTHER SIDE

Section 6.2 states the constraint the certification lanes honour: both children bind `highs`,
which reports `caps().proofStatuses` TRUE, so without a test hook every
emptiness claim on this fixture is proven by its own engine and no policy has
anything to decide. That is why the three certification lanes carry
`PF_PRICING_FORCE_UNPROVEN=1`.

**`cuopt` reports `caps().proofStatuses` FALSE**, so lane `pfe006-debt-cuopt`
runs with **no hook at all** and its claims are unproven on their own merits.
Measured on an RTX 5090 with libcuopt-cu13 26.8, RECORDED and
asserted by nobody:

* **5 ledgered claims**, at the same five block-rounds section 4.2's exhaustion
  table names -- child A at rounds 3, 4, 5, 6 and child B at round 6.
* **0 `proven_empty` events** -- no reply carried the `proven` token.
* the settlement `claims=5; certified_inline=0; skipped=5;
  certified_at_terminal=2; audit_failures=0; escalated=0; residual_debt=3;
  residual=10058@3,10058@4,10058@5` -- **byte-for-byte lane `pfe006-debt`'s**.
* (*the rounds in this list are a GPU record of the start before `050c785`;
  section 11.*)
* **6 pricing rounds**, which is section 4's `R1`; and on the farm twin **5**
  rounds with the three farm stamps of section 9.4 reproduced value for value.

So the hook the certification lanes use is a faithful simulation of a property this fixture's
own engine does not have, and the first engine that has it for real agrees with
the hand-derived tables exactly. Section 6.1's predicted settlement stands on
both engines.

### 10.4 `Pf_e006_sampled_cuopt.problem.json` -- the sampled cuOpt twin

`Pf_e006_sampled_cuopt.problem.json` is `Pf_e006_sampled.problem.json` derived
as section 10.2's twins are: `problem.id` (`pfe006_sampled` ->
`pfe006_sampled_cuopt`), BOTH children's `solver.engine` (`highs` -> `cuopt`)
and the description's first sentence, and nothing else -- the policy (mode
`sampled`, `sampleRate` 0.5, `seed` 20260916) and every other value are the
parent's. The policy's default certifier, symphony, proves, so the deep review
accepts the binding. The gated lane `pfe006-sampled-cuopt` runs it with no test
hook (`tests/e2e/run_cuopt_lane.sh`, label `cuopt`); its asserter checks every
draw the run consumes against `pf_CertificationDraw`'s seed-20260916 stream at
that draw's child and round, and records which claims consumed them, because
which claims arise is the engine's.

---

## 11. AS BUILT -- the Phase-I start (`050c785`)

**The cause is one commit.** `050c785` set DIP's `InitVarsLimit=0` so
that every column of a remote block is proposed by the child that owns it. DIP
therefore starts from its artificial columns, in phase I, with no `a1`/`b1`
init columns, and spends one extra pricing round. `z* = -61` is the same and
so is every settlement identity. `R1` is 7 where the init columns give 6.

**What is a translation and what is not.** The Phase-I column is the start's: its
`sampled` and farm rows carry the streams of `pf_SpeculationPrng.h` with the
absorb that keeps the mixed word (2026-10-28; sections 5 and 6).

| quantity | with init columns | Phase-I start | kind |
|---|---|---|---|
| `z*` | -61 | -61 | unchanged |
| `R1` (K = 1) | 6 | **7** | +1 |
| A's claims / B's claim | 3,4,5,6 / 6 | 4,5,6,7 / 7 | +1 |
| `terminal_only` settlement | 5 / 0 / 5 / 2, residual `@3,@4,@5` | same counts, residual `@4,@5,@6` | +1 |
| `sampled` settlement | inline 3, skipped 2, residual `10058@4`, riders 4 | inline **2**, skipped **3**, residual **`10058@4,10058@6`**, riders **3** | RE-DERIVED (different PRNG tuples; policy.seed 20260916 with the absorb correction) |
| farm stamps | 6: 1A 1B 2A 2B 3B 4B; pays at B r2, distinct 2 | **8**: 1A 1B 2A 2B 3A 3B 4B 5B; pays at **B r3, distinct 2** | RE-DERIVED (different PRNG tuples, extra phase-I round, the absorb correction) |
| farmed exchanges | 18 | **24** | follows |
| farm rounds | 5 | hand **6** | pinned as 6 productive rounds with at most one repeat (the paragraph below) |

**Two things a reader of this file should know.**
First, the round-1 reply is the engine's choice under an all-zero
objective (section 4, round 1): the trace is conditional on HiGHS returning the
first model column, and a different engine or a different HiGHS could change
`R1` without any change to this system. Second, DIP's stop test compares `LB`
and `UB` exactly; whether a run pays one extra re-pricing round at unchanged
duals depends on floating-point noise along the pivoting path, which is why the
farm lane measured 6 rounds against a hand count of 5 at `050c785` while the
K = 1 lanes measure exactly their hand count.

**The round-one tie-break is ACCEPTED as a recorded measured input.** The
round-one all-zero request resolves by the engine's tie-break: HiGHS returns the
first model column (`a1`, `b1`), the pins of this file are therefore pinned to
that measured tie-break as well as to the streams of `pf_SpeculationPrng.h`, and
the tie-break is a recorded measured input of the design;
a HiGHS upgrade re-derives this file; the deep review and the
product are unchanged. The escalate document meets the same kind of input once
more: its policy certifies child A's round-1 claim inline (draw
`0.36262359898843977` at `policy.seed` 20260816), so the point A's round-1
column enters as is the certifier's (symphony's) choice among equally priced
points. Every choice the hand trace can follow gives the same farm schedule and
the same terminal round, 6; only the recorded count of `audit_failures` depends on
it (3 for `a1` or `a4`, 2 for `a3`), and `a2` would make the round-3 dual flat.

**How the farm lane pins the round count.** The farm-rounds row
above is pinned the way the derivation can support and no further. At `050c785`
the run published SIX pricing rounds against the hand count of five, and rounds
5 and 6 published the IDENTICAL price vector -- `34, 8, 1, 871` to A, and to B a vector
whose `b4` and `b5` entries are `-2.84e-14` and `-1.07e-14` -- and receive the
identical replies, so the sixth round is DIP re-pricing at unchanged duals and
not one more step of Dantzig-Wolfe. The mechanism is INFERRED from the
source and the cut-phase call count and is NOT instrumented: the tolerance-free
node early stop at `DecompAlgo.cpp:1858` fails on rounding noise, `phaseUpdate`
moves `PRICE2 -> CUT` (`:4186-4210`), the cut call finds nothing, and
`:4412-4430` returns to `PRICE2` because `varsThisRound > 0`. So
`assert_pfe006_farm.sh` pins the hand count of PRODUCTIVE rounds,
`ORACLE_PRODUCTIVE_ROUNDS` (6 for section 5's trace) -- a round counting
as productive when its published price vector differs from the previous
round's, read from `rmp.out`'s `pf_ReducedCosts::publish()` block and keyed to
its round by the `(subproblem_service_id, iterCount)` pair the `rmp.err`
pricing diagnostic carries -- and tolerates at most ONE repeat round. An
observed count is never pinned: a second repeat, or a productive round beyond
the hand count, is a FAULT. The escalate lane can show the same event.

---

## 12. AS BUILT -- the terminal-invariant lanes

One stored document and five lanes, all of them about the same thing -- the
terminal invariant, and what happens when it is not enforced.

### 12.1 THE HOOK GRAMMAR

`PF_PRICING_FORCE_FALSE_EMPTY` takes

    <id>[:from=<n>][:stale]

| piece | meaning |
|---|---|
| `<id>` | the subproblem service id, parsed first and alone. A bare id means exactly what it always meant, so every inherited invocation -- `pfe006-escalate`'s `10058` -- is unchanged. |
| `:from=<n>` | the lie starts at this child's **n-th** non-rider, non-override exchange, 1-based. Absent means `n = 1`, which is every exchange. |
| `:stale` | the answer is **replaced by the FIRST point this child returned in the run** instead of cleared, so the master receives a NON-IMPROVING POINT rather than an empty vector. |

**Why `:stale` had to exist.** An empty-vector lie cannot move the answer.
`buildVarForBlock()` declines an empty reply, the block stays out of
`blocksAnswered`, and DIP re-prices it with its own CBC -- the batch-pricing
hook's own contract. So every lie this fixture family had ever told is free. The
dangerous lie is a point the master already holds: the block IS in
`blocksAnswered`, DIP receives the batch status `Optimal`, and believes it.

**And a manufactured empty does not raise the child's failure notice.** A
published `solver.invalid_result` is routed to the master's reply
slot and retires it, so the empty reply that follows is rejected as stale and the
claim is never adjudicated. That is how `pfe006-escalate` would silently lose its three
certification checks to that routing, not to the Phase-I start. The
hook's own WARNING still says out loud what it did, and a REAL empty result raises
the notice exactly as before. The stale arm carries `; lie=stale` in its warning so
a lane can tell the two apart.

### 12.2 THE NEW STORED DOCUMENT -- `Pf_e006_mixed.problem.json`

`Pf_e006_debt.problem.json` with child B's `solver.guarantee` object DELETED, and
`id` / `description` changed. Nothing else differs; the oracle, the hand solution
and the whole K = 1 trace are the debt document's, because deleting a guarantee
changes what is PROVED about the answer and never the answer.

Child A (`10058`) carries `terminal_only` + seed 20260816. Child B (`10048`)
carries no guarantee at all. That asymmetry is the whole document: a
candidate-terminal predicate that judged child B by MEMBERSHIP in `blocksAnswered`
saw its best NON-IMPROVING point at the terminal round, declared the round
non-terminal, and never intercepted child A's terminal claim. The run reported
`optimal / -61.0 / proved` and had asked nobody to prove the claim it ledgered.

### 12.3 THE FIVE LANES

| lane | document | hooks | what it measures |
|---|---|---|---|
| **(a)** `pfe006-rider-unsettled` | `Pf_e006_debt` | `UNPROVEN=10058,10048`, `RIDER_STALL=10058`, `PF_SUBPROB_REPLY_TIMEOUT_SECONDS=20` | a terminal claim nobody answered, on a document with NO `riderTimeout` block. BEFORE: `optimal / proved / exit 0 / serviceErrors []`. AFTER: `error / exit 9 / claim=10058@R; cause=timeout`, and child B settles at the same R |
| **(b)** `pfe006-rider-unsettled-false` | `Pf_e006_debt` | + `FALSE_EMPTY=10048:from=5:stale`, `RIDER_STALL=10048` | the same silence over a lie that withheld a column. BEFORE: `optimal -59.75 proved gap 0.0` against a true optimum of `-61.0`. AFTER: the wrong answer is never presented as an optimum |
| **(c)** `pfe006-stale-caught` | `Pf_e006_debt` | the same lie, **NO stall** | the honest half of the pair: the certifier answers, `audit_failures >= 1`, `escalated 1`; both children's answers stay unproven after the re-ask, so the proof is withheld: `feasible`, objective `-61.0`, `unproven`, exit 10. The FIRST lane in which a lie that COULD have moved the answer is caught |
| **(d)** `pfe006-mixed-policy` | `Pf_e006_mixed` | `UNPROVEN=10058` | 12.2's asymmetry. The hook names child A only, because child B's HONEST non-improving point is the thing the predicate has to judge |
| **(e)** `pfe006-inline-unsettled` | `Pf_e006_escalate` | escalate's own `FALSE_EMPTY=10058` + `RIDER_STALL=10048`, reply timeout 20 | the stamp that COUNTED a claim nobody answered: `certified_inline=5` with one of the five timed out at the same millisecond |

**`from=5` is not a free choice.** All three were measured: `from=2` puts the lie
inside Phase I and the run reports `infeasible` on a feasible problem; `from=3` is
FREE, because child A's later columns are not needed for the optimum; `from=5` is
the one that costs the answer. The lane pins 5 for that reason and the reason is
recorded in the assert's own header.

**Why 20 seconds and not the 600 default.** With no `riderTimeout` block the wait
IS the deployment ceiling (`pfRiderWait()`'s first return), and three of these
lanes have to spend one. 20 is the smallest value that still lets the CONTROL child
answer inside the same wait on this fixture -- and the control is half of every one
of these lanes. `pfe006-stale-caught` does not set it: nothing is withheld there,
so nothing waits.

**Section 6.2's engine constraint still governs all five.** Both children bind
`highs`, `highs` answers `caps().proofStatuses` TRUE, and without
`PF_PRICING_FORCE_UNPROVEN` every emptiness claim would be proven by its own
engine, nothing would be ledgered, and no rider would ever exist for a timeout to
happen to. Lane (d) names one child rather than two because only one child has a
policy on that document.

### 12.4 R IS DERIVED IN ALL FIVE

Every one of these asserts READS the terminal round off the run -- from the
`phase=rider_publish` line of the named child, or from its last `terminal_skip` --
and none of them pins it. The round schedule is the subject of sections 4 and 11, and a
lane that pinned it would fail for those reasons instead of its own.

## 13. AS BUILT -- the cuOpt farm twin's certification policy

Section 10.2 says the farm twin differs from its parent by EXACTLY THREE
CHANGES. There is a FOURTH: both
children of `Pf_e006_farm_cuopt.problem.json` carry the debt twin's own
certification policy, `"guarantee": {"requirement": "exact_required",
"certification": {"policy": {"mode": "terminal_only", "seed": 20260816}}}`,
directly after `options` and before `speculation`, and its description says
so. Why: cuopt cannot report a proof status, so a cuopt price child with no
certifier that proves could never close its claims -- measured at 0027282 with
the real library, the farm twin ended `solver.terminal_claim_unsettled`
(`cause=unproven; claim_kind=no_policy`), exit 9 -- and review refuses
such a binding (`solver.price_engine_cannot_prove`). With the policy the lane
ends `feasible` -61, exit 10: cuopt's emptiness claims carry no proof and stay
unproven after the re-ask, so the proof is withheld. The debt twin is unchanged.
