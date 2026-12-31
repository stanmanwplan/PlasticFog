# The Benders cut algebra, and the 2x2 it is checked against

Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.

This memo is the MATH GATE for the resource-directed binding (N5 Task 2). It
fixes one convention, derives both cut families under it, and works a 2x2
instance by hand so that `tests/unit/pf_BendersCuts_Tests.cpp` asserts numbers
that were computed on paper before any code existed.

The N2b lesson applies here exactly as it did to columns: a cut that is merely
WRONG still looks like a cut, and a master will happily install it and converge
to a confident wrong answer. So the arithmetic is pinned first, in a
DDS-free translation unit, against hand computation -- not inferred later from
a lane that happens to be green.

---

## 1. The one convention

Everything below assumes the subproblem's rows are in **`>=` form**. A `<=`
row is negated, once, when the linking system is built; an `=` row is NOT
split and NOT negated -- it stays one row whose multiplier is FREE in sign,
which is exactly what an equality's dual and an equality's Farkas multiplier
are (bend2 corrected this sentence: it used to say `=` rows were split, and
the code never did). An `N` row constrains nothing and enters with a zero row.
This is a convention and not a truth: both cut families are written in
opposite directions in different textbooks, and an implicit convention is
precisely the kind of sign error this memo exists to prevent.

For a fixed allocation `y-hat` the RECOURSE problem is

```
    z(y) = c0 + min  d'x
                s.t. A x  >=  b - B y      (rows in >= form; '=' rows as '=')
                     x    >=  0
```

* `x` -- the subproblem's own (recourse) variables, cost `d`
* `y` -- the LINKING variables, fixed by the master's allocation
* `A` -- the subproblem's coefficients on `x`
* `B` -- the subproblem's coefficients on the linking variables
* `b` -- the row right-hand sides
* `c0` -- the objective's CONSTANT (bend2, XX-018): every non-linking column
  that appears in no row, at the bound where its cost is least. Zimpl writes
  `minimize 10 + 3 x1 + ...` as the column `@@ObjOffset` fixed at 1 with cost
  10 in no row, so `c0 = 10`. The engine's objective carries it; no row dual
  can (`pf_LinkingSystem::objectiveConstant`, built by `pf_BuildLinkingSystem`).

Its dual is

```
    max  c0 + u'(b - B y)
    s.t. A'u <= d
         u_i >= 0 on inequality rows, u_i free on '=' rows
```

**A recourse column held by another bound, and an allocated column with a cost
of its own.** The model above writes every recourse column as `x >= 0` with no
ceiling and charges `y` nothing. A model may hold a recourse column by any
bounds `l <= x <= u` -- a cap written as a bound, a floor other than zero, the
epigraph variable's own floor at a mid -- and may give the allocated column a
cost `c_y` of its own. The value function then carries two more terms, and a
multiplier bounds it for EVERY `y` only with both:

```
    duals u:  z(y) >= c0 + u'(b - B y) + c_y'y + sum_j rho_j(u)
              rho_j(u) = min over [l_j, u_j] of (d_j - u'a_j) x_j
    a ray r:  a recourse exists only where  r'(b - B y) <= M(r)
              M(r)     = sum_j max over [l_j, u_j] of (r'a_j) x_j
```

`rho_j` is the column's reduced cost at the bound that minimizes it, `M`'s term
the column's coefficient under the ray at the bound that maximizes it. Both
are zero for a column "at least zero, no ceiling" at a valid multiplier, so
for the model above the cuts are the rows' alone. The linking system carries
what the terms need (`pf_LinkingSystem::recourseColumns`, `linkingCosts`,
built by `pf_BuildLinkingSystem`), both builders add them, and a multiplier
that would need a bound a column does not have is refused (duals) or
certifies nothing in that orientation (a ray). The rule is PROOF, not a
tolerance. The SIGN of each weight `r'a_j` and each reduced cost
`d_j - u'a_j` is the sign of its exact value: the exact sum of its
floating-point products, formed by error-free transformations (an fma
two-product and Knuth's two-sum, grown into a nonoverlapping expansion whose
largest component carries the sign of the whole; Shewchuk 1997). An exact
cancellation such as 1 - 1 is zero, and a residue of any size counts. Where a
product's rounding error could underflow (below 2^-969) or a sum overflows,
the enclosure below decides instead. Every weight, reduced cost, cut
coefficient and right-hand side, the support sum and the activity at the
allocation is also formed by compensated summation (Ogita, Rump and Oishi's
Dot2: each product's and each addition's rounding error kept exactly and summed
beside the value) with a rigorous bound on its error,
`E = gamma(2k) * sum_i |t_i|` over its k terms, `gamma(m) = m u / (1 - m u)`,
`u = 2^-53`. A finite required bound contributes `max(w l, w u) + E max(|l|, |u|)`
to a ray's support and `min(d l, d u) - E max(|l|, |u|)` to the duals' term --
bounds that hold for every value the enclosure admits, so a small weight meets
a large bound in full. Where the required bound is INFINITE a sign counts only
when it is proven: exactly, or, where the exact sum cannot be formed, by the
enclosure (`w + E <= 0` under an infinite upper bound, `w - E >= 0` under an
infinite lower one, no nonzero term at all on a free column). A sign proven
wrong and a sign left unresolved are alike: no band of any width makes a
nonzero weight zero, because a genuine coefficient as small
as 2^-60 on an unbounded column makes the support infinite and a cut that
ignored it invalid (x - z >= 0, -x + z >= 0, 2^-60 x + y >= 1 is served at
y = 0 by x = z = 2^60). A ray whose sign is not proven goes to the
construction (1.4); duals whose reduced cost is not proven are repaired by rows
(1.1) or refused, the column named. The same arithmetic orients a solver's ray
(`certificationValue`). A ray that certifies in neither orientation is
replaced by a constructed certificate where one exists (1.4), and travels with
`certificate=false` where none does.

### 1.1 Optimality cut (the allocation is feasible)

With `u*` an optimal dual solution, strong duality gives
`z(y-hat) = c0 + u*'(b - B y-hat)`, and weak duality gives, for EVERY `y`,
`z(y) >= c0 + u*'(b - B y)`. The master's epigraph variable `pf_theta` must
therefore satisfy

```
    theta  >=  u*'b + c0  -  (u*'B) y
```

which, moved into the row form this build installs, and with the two terms
above, is

```
    1 * theta  +  (u*'B - c_y) . y   >=   u*'b + c0 + sum_j rho_j(u*)       sense ">="
```

* coefficients: `{ pf_theta: +1 }` union `{ y_j: (u*'B)_j - c_y,j }`
* rhs: `u*'b + c0 + sum_j rho_j(u*)` (each of the constant, the columns' term
  and an allocated column's cost is added only when it is nonzero, so every
  cut of a model without them is bit-identical to the rows' cut)
* `recourseCost` reported alongside: the ENGINE's objective, `z(y-hat)`, which
  equals `rhs - (u*'B - c_y) . y-hat`. The cut must reproduce that cost at its
  generating allocation. This local identity is necessary but does not prove
  validity at other allocations: row signs and every bound-support term must
  also be valid. It is a runtime guard at the child and
  at a mid's certificate (`pf_CheckOptimalityCutIdentity`, a failure is a named
  `internal.invariant_violation` and the cut is not sent), and since bend2 it
  is RELATIVE (XX-041): `|implied - recourse| <= 1e-6 * max(1, |recourse|)`,
  ten times the engines' own 1e-7 tolerances, because the engines solve to a
  relative tolerance and a recourse of order 1e7 may miss an absolute 1e-6
  while being right. At a recourse of magnitude one or less it is the absolute
  test it replaced. Neither scale nor a constant can fail a cut that is right
  (XX-018: a leaf constant used to fail it, and the child went silent).

**The duals are proven feasible before they bound anything.** `rho_j(u*)` is
finite only where `d_j - u*'a_j >= 0` against an infinite upper bound (`<= 0`
against an infinite lower one, `= 0` on a free column), and an engine's
optimal duals meet that only to its own tolerance. A basic column's reduced
cost is zero in exact arithmetic, and the exact sum proves it zero wherever the
duals reproduce the column's cost exactly -- on the d3 rungs' mid, every one of
its 134 basic columns over 100 certificates. Where the duals leave a genuine
residue on the wrong side, they are REPAIRED BY ROWS (`pf_MakeOptimalityCut`):
the multiplier of a row whose entry on that column moves the reduced cost the
right way when the multiplier is raised (raising `u_i` by `t` changes `d_j` by
`-a_ij t`) -- a row whose only recourse column it is first, then the largest
such entry -- is raised by twice the shortfall, doubled until the sign is
proven; where no row allows it, a POSITIVE multiplier of a row whose entry has
the other sign is lowered toward zero, never past it (an epigraph column at a
mid carries +1 on every row it is in). Every column is then proven again,
since a shared row moves its other columns' reduced costs too. A raised
multiplier, and one lowered but still nonnegative, keeps the duals feasible,
so the cut stays valid at every allocation and can only weaken; the repaired
cut goes through the same identity check. The payload says so
(`duals_repaired=<n> raised=<n> lowered=<n> rows=<i,...> largest=<amount>`),
and the master counts it (below). Where neither move exists -- or a free
column's reduced cost is not zero -- the optimality cut is refused and the
refusal names the column and its reduced cost.

### 1.2 Feasibility cut (the allocation admits no recourse)

When the recourse is infeasible, Farkas gives a ray `r` -- nonnegative on the
inequality rows, free on `=` rows -- with `r'(b - B y-hat) > M(r)`: the rows'
side of the ray exceeds the most the recourse columns can give within their
bounds (for columns "at least zero, no ceiling" that is `A'r <= 0` and
`M(r) = 0`). Any `y` admitting a recourse must satisfy `r'(b - B y) <= M(r)`,
i.e.

```
    (r'B) . y   >=   r'b - M(r)                     sense ">="
```

A cap held as a BOUND is counted here: with `x <= 3` and the row `x + y >= 5`,
the ray's cut is `y >= 2`, not `y >= 5`. The cut of `-r` is built from `-r`
(its `M` is its own, not the negation of `r`'s), and a ray whose `M` needs a
bound a column does not have certifies nothing in that orientation.

* coefficients: `{ y_j: (r'B)_j }` -- the ray dotted with the linking columns
* rhs: `r'b - M(r)` (`r'b` alone where the columns' term is zero)
* no `pf_theta` term, and no recourse cost: there is no recourse to cost
* the VIOLATION at the allocation that produced it is `rhs - (r'B) . y-hat`,
  which is positive by construction and is what travels as `qualityMetric`

**A certificate is oriented by what it certifies (bend2, C-1, XX-011).** The
defining property of the ray is that its cut is VIOLATED at `y-hat`. Over the
rows alone the cut of `-r` is the cut of `r` negated, so at most one orientation
is violated. The cut layer decides by that property and by nothing else, for
every engine: `pf_MakeOrientedFeasibilityCut` builds the cut from the ray as
delivered, measures it at `y-hat`, and where that one is not violated builds
the cut of `-r` from `-r` itself (the columns' term of `-r` is its own) and
takes it when it is violated beyond the install threshold (1.4). `pf_FarkasRayFromSolver` orients
an Osi ray by the same property read off the solver -- `r'b` less the fixed
columns' contribution `sum_j (r'A)_j x_j` must be positive, and at a child the
fixed columns ARE the allocation -- for callers that hold no allocation. No
engine's sign convention decides: the sign vote over the `G`/`L` rows that stood
in `pf_FarkasRayFromSolver` and `orientRayWholeSign`'s magnitude vote over every
row in the HiGHS adapter are RETIRED. The vote could not see a certificate that
lives on `=` rows: xxr2's `|r_E| >= 10 r_G` flipped every valid HiGHS ray and
its cut `y >= 9` was never violated at 10; Clp's raw ray is the negated
certificate on every case measured, so a certificate supported only on `=` rows
kept the wrong sign (bh2 xxr2-clp-eq). Both spun to the iteration cap.

The **row-sign consistency** of a valid ray -- nonnegative on every `G` and
(negated) `L` row, free on `=` rows -- was a diagnostic in bend2; since bend2b
it DECIDES (1.4): a ray with a materially wrong-signed multiplier is not a
certificate, and noise is clamped. A ray with NEITHER orientation violated is
not a certificate either. Where such a ray, or one with inconsistent row
signs, is delivered, a certificate is constructed from the child's own rows
(1.4); where none exists, the delivered ray's cut is left as it came, marked,
and the master's no-progress terminal names it (s5).

A ray is defined only up to POSITIVE scaling, and the cut is scale-invariant
under it. The implementation normalizes the ray by its largest absolute
component before forming the cut, so that a solver returning `(2,2,2)` and one
returning `(1,1,1)` produce the same row and the unit test can assert exact
numbers.

### 1.3 The two families share one core

Both are `coefficients = multiplier . B`, `rhs = multiplier . b`, sense `">="`.
The ONLY differences are that the optimality cut additionally carries the
`pf_theta` column at `+1` and the objective's constant in its rhs.
`pf_BendersCuts.cpp` implements them as one core with a theta flag, so the two
cannot drift apart in sign.

### 1.4 When a feasibility cut is installed (bend2, C-2, B45 / XX-R7)

A feasibility cut is installed iff its violation at `y-hat` exceeds

```
    threshold = 1e-9 * max(|rhs|, sum_j |(r'B)_j y-hat_j|)
```

-- near machine precision (about 4.5e6 ulp), scaled by the cut's OWN magnitude
at `y-hat` (`pf_TestFeasibilityCut`) -- PLUS the rigorous error bound of the
violation's own computation: its activity's (compensated summation), the
subtraction's rounding, and, where the cut was formed here, the bounds on its
right-hand side's and coefficients' rounding (the latter times `|y-hat_j|`).
A violation within that error proves nothing about the exact cut. Three `=`
rows at 1e16 scale, `1e16 x = 3e16`, `x = 3`, `-1e16 x = -3e16` with `x` in
`[0, 3]`, are served at `x = 3`; summed left to right under `(1, 1, 1)` they
read `0 >= 4`, which the threshold alone would install. Compensated, the weight
is 1 and the right-hand side 3, each with an error bound near 13, and nothing
certifies. Every name the cut uses must have a finite value in the allocation;
a missing or non-finite one is `allocation_incomplete`, never a zero. The test
is scale-invariant: rescaling a
row of the child's model rescales that row's multiplier inversely and leaves
the certificate's cut unchanged up to a positive factor, and violation and
threshold scale together under that factor (and under the ray's
normalization). It is NOT the loop's stopping tolerance, which it read before
bend2: a certificate mixing row scales 1 and 1e-7, normalized by its largest
multiplier, is `1e-7 y >= 7e-7`, violated by 7e-7 at 0 -- below 1e-6 -- so it
was dropped every round (bh2 rayscale-ben: `iteration_limit` against 10). It
is installed now, at round 1. The optimality aggregate's install test (s5's
shortfall) is unchanged, and `execution.convergenceTolerance` reaches neither
(s5, the key).

**A certificate has consistent row signs or it is not one (bend2b, E-2, bend2
Q3).** Being violated at `y-hat` is necessary, not sufficient. After the
orientation, every multiplier on a `G` or (negated) `L` row must be
nonnegative; each wrong-signed one is judged against `1e-9` of the ray's
largest entry (`kSignTolerance`, bend2's measure):

* **Noise** (at or inside it) is CLAMPED to zero and the cut is re-made from
  the clamped ray and re-measured. It never ends a round. `PF_CUT_ORIENTED`
  ends `clamped=<n>`.
* **Unjudged**: where normalizing the ray by its largest entry loses a
  multiplier to underflow, the vector is not the ray delivered and neither
  orientation is judged: `PF_CUT_ORIENTED` carries `refused=multiplier_underflow`
  and the cut is not installed.
* **Material** (beyond it) means the ray is NOT a Farkas certificate: the
  implication `r'(b - B y) <= 0` for every serveable `y` needs `r >= 0` on the
  inequality rows, so its cut can cut off allocations the child could serve.
  The ray does not certify (`certifies=0`); `PF_CUT_ORIENTED` appends
  `reason=inconsistent_rows rows=<i,...>` (0-based rows of the child's model)
  before `clamped=`; the cut is still built and sent for the record, its
  payload marked `"certificate": false` (absent means true) with one
  diagnostic naming the rows; and the master NEVER installs a cut so marked
  (`PF_CUT ... installed=0 ... reason=invalid_certificate`). The round then
  ends by s5's no-progress terminal.

The orientation first judged is the one whose cut is violated at `y-hat` before
any sign is judged. A multiplier material in that orientation can be noise in
the other: rows `y >= 1` and `4e9 y >= 4e9` with the ray `(1, -5e-10)` at
`y-hat = 0` give `-y >= -1` as delivered, not violated, and `y >= 1` negated,
violated -- but the negated ray's `-1` on the first row is material, while the
delivered ray's `-5e-10` is noise and its clamped ray `(1, 0)` certifies
`y >= 1`. So where the first orientation certifies nothing once its signs are
judged and its noise clamped, the other is judged after its own clamp by the
same rules and taken where it certifies; otherwise the record is the first's.

On xxr2 the ray `(-1, 30)` is violated at `g = 10` as delivered (`g >= 11`)
with a negative multiplier on the `G` row: bend2 installed it and the master
became `infeasible` on a model whose optimum is `g = 9`. Every engine ray
measured in the tree is consistent (bend2's and bend2b's controls:
`negated=0 certifies=1 row_signs=consistent clamped=0`), so no lane moved. A
mid's `certify()` applies the same rule to the ray it orients at its parent's
allocation. Before bend2, `pf_FarkasRayFromSolver` refused a ray of both signs
outright (no tolerance) and the child stayed silent; the protection is
restored at the cut layer, with the tolerance.

**What a certificate needs, and why one fails.** The row senses are REQUIRED,
one per row and each `G`, `L`, `E` or `N`: without them a row's cone is unknown
and a wrong-signed multiplier cannot be told from a valid one (the row `y >= 0`
under the multiplier -1 would cut off `y = 1`). An `N` row's multiplier is set
to zero before the ray is normalized, so a huge multiplier on a free row
cannot drive the useful ones to zero; a nonzero multiplier the normalization
still loses to underflow refuses the delivered ray (`multiplier_underflow`), as
does an intermediate that overflows (`non_finite`). Each orientation's failure
is named for what it is: `insufficient_separation` (the support is proven
finite and the violation does not exceed the threshold plus its error),
`infinite_support` (a column's sign against an infinite bound proven wrong or
left unresolved, the column and its weight named) or `allocation_incomplete`;
a wrong-signed row multiplier is `inconsistent_rows`, above. The payload's
diagnostic gives both orientations' failures (`certificate=false
reason=no_certificate: neither orientation certifies the allocation -- as
delivered ...; negated ...`), and `PF_CUT_ORIENTED` carries their first words
(`not_certified=<word>,<word>`) and `negated_row=` -- the violation of the
emitted row written the other way round, which is not the cut of the negated
ray.

**A certificate is constructed when it is not received.** An engine's ray can
fail these tests while the child IS infeasible at `y-hat`: Clp's ray for a
mid can carry a multiplier on an `=` row tying two columns that have no
ceiling as columns (their caps are rows), which gives one of them a real
weight on an infinite bound in either orientation. Where the delivered ray
certifies in neither orientation, the leaf and the mid alike
(`pf_MakeCertifiedFeasibilityCut`) build the child's FARKAS PROGRAM from the
linking system and the row senses (`pf_BuildFarkasProgram`, solver-free) and
solve it on a fresh instance of the child's engine:

```
    maximize  sum_i m_i (b_i - B_i . y-hat)  -  sum_j s_j  -  1e-9 S
    s.t.      m_i in [0, 1] on G and (negated) L rows, in [-1, 1] on = rows
              w_j = sum_i m_i a_ij,  T_j = sum_i |m_i a_ij|     (each recourse column)
              s_j free;  s_j >= w_j u_j where u_j is finite;  s_j >= w_j l_j where l_j is finite
              w_j <= -1e-9 T_j where u_j is infinite;  w_j >= 1e-9 T_j where l_j is infinite
              w_j = 0 and s_j = 0 where neither bound is finite
              S >= sum_k |(B'm)_k y-hat_k|,   S >= |b'm - sum_j s_j|
```

The supports are FREE IN SIGN: `x >= 1` under the row `-x >= 0` has the
multiplier 1, the support -1 and the cut `0 >= 1`. The MARGIN keeps an
unbounded column's weight off zero by `1e-9` of the sum of its terms'
magnitudes, the quantity the enclosure's bound is a multiple of, so a weight
the program keeps on its side is one the verification proves on its side; a
free column's weight is fixed at zero, and the verification refuses it unless
no nonzero term forms it. The OBJECTIVE is the install test's margin: `S` is a
bound on the cut's magnitude at the allocation, so a positive optimum is a
candidate whose violation exceeds the threshold. Rows `1e12 y1 >= 1e12 + 1`
and `y2 >= 1` at `(1, 0)` show why: the largest gap is the sum of both rows,
violated by 2 against a threshold near 1000, while `y2 >= 1` alone is violated
by 1 against 1e-9 -- the margin form takes it. A row holding a parent column
enters through its side at the allocation as any row does, and the cut is
formed from the multipliers and the ORIGINAL `b`, never from `b - B y-hat`
(`x` in `[0, 3]`, `x + y >= 5` gives `y >= 2` at `y-hat = 0` and at
`y-hat = -1` alike). The optimum is often reached at many points (a multiplier
on a row whose side is zero moves nothing), so a second solve on the same
instance takes, within `1e-9` of the optimum, the point with the least total
multiplier magnitude, and a value within the engine's own primal tolerance of a
bound is set to that bound. When the optimum is positive, the multipliers pass
through `pf_MakeOrientedFeasibilityCut` exactly as a delivered ray does -- set
to their bounds first, then as the engine left them, since setting a value to
its bound can undo a margin -- and the cut is taken only when that verification
certifies (`PF_CUT_ORIENTED ... constructed=1`; the payload's
`certificate_constructed` diagnostic). Otherwise the payload is
`certificate=false` with one diagnostic naming every failure, the delivered
ray's and the construction's (`constructed=0`). The stamp then applies at
every role: a cut that certifies nothing is never installed. The engine's
primal tolerance on the program is set two orders below the margin (1e-11
against 1e-9): at Clp's default 1e-7 a point missing the margin row by 2e-9 is
feasible to the engine, and it returns exactly the canceling multipliers the
margin exists to exclude. The multipliers are returned normalized by their
largest entry, as a ray is.

**The campaign record counts what the children proved by construction or
repair.** Every cut a leaf sends names the engine that made its round's
solve (the diagnostic `source_engine=<name>`: the binding's engine, or the
fallback engine that re-solved what a ray-incapable engine proved
infeasible), and the master ends that child's `PF_CUT` line with
`source_engine=<name>`. Each received answer whose payload says `certificate_constructed:`
or `duals_repaired=` marks its `PF_CUT` line `constructed=1` or `repaired=1`,
and at the campaign's end the master writes `PF_CUT_PROOFS: resource master
service <id> role=<root|mid> rounds=<n> feasibility_answers=<n>
constructed=<n> optimality_answers=<n> repaired=<n>`. With exact signs both
run only on genuine residue.

**THE STORED ROW.** A cut is formed in floating point, so the row stored is
`(a~, b~)` where the exact cut is `(a, b)`, each coefficient and the
right-hand side rounded once; the install test counts that rounding at the
allocation that produced the cut, and the stored row holds wherever the exact
one does only if `b~ <= b + inf over the domain of (a~ - a)'y`. The child makes
it so over the linking columns' DECLARED bounds -- the bounds its own model
gives the coupling columns, which every allocation it accepts lies within (the
leaf reads them before any allocation is applied, a mid reads the ones it saved
when it applied one) -- for a feasibility cut and an optimality cut alike:

* a coefficient whose stored value is its exact value (the exact sum of its
  products, less the stored value, is zero) moves nothing;
* on a column bounded on one side only, a coefficient stored on the side whose
  infimum is infinite (below its exact value where the column has no ceiling,
  above it where it has no floor) is moved to the nearest double on the other
  side, so that its rounding is taken at the finite bound;
* a coefficient stored above its exact value then moves the row where its
  column's lower bound is negative, by its error bound times that bound's
  magnitude, and one stored below where the upper bound is positive, by its
  error bound times that bound;
* on a column with no finite bound an inexact coefficient leaves no finite
  lowering: the cut is refused, the column named (`unbounded_rounding (linking
  column '<name>': ...)`), as a feasibility orientation's failure or an
  optimality cut's refusal;
* a right-hand side stored above its exact value moves by its error bound.

The right-hand side comes down by the sum of these, rounded outward, and a
feasibility cut so lowered is re-tested at `y-hat`; a cut that needs none is
stored bit for bit. A lowered or moved row is named: `PF_CUT_ORIENTED` ends
`stored_lowered=<amount> moved=<n>`, and the payload carries
`stored_row_lowered=<amount> rounded=<n> moved=<n>`. A linking system given
without declared bounds (B and b alone, as the unit cases build them) stores
its cuts as formed.

The objective's constant -- each recourse column that stands in no row,
costed at the bound where its cost is least -- is one of the right-hand side's
terms. It is formed as an enclosed sum with its error bound
(`objectiveConstantError`, 0 where the exact sum says the double is exact),
and an optimality cut's right-hand side comes down by that bound
(`constant_lowered=<amount>` on the payload), so the constant is never taken
as exact when it was rounded.

The row a master installs for a round's optimality cuts -- their sum (s5) --
is a stored row too: the cuts' coefficients and right-hand sides are summed
exactly and the sum is stored by the same rule over the installing master's
declared bounds of the columns it names (`pf_SumOptimalityCuts`). One cut, or
cuts whose sums the doubles hold exactly, give the plain sum bit for bit; a
lowered or moved sum is named on the aggregate's `PF_CUT` record
(`stored_lowered=<amount> rounded=<n> moved=<n>`), and an inexact coefficient
on a column the master declares with no finite bound refuses the sum, the
column named.

---

## 2. The 2x2 instance, worked by hand

One robot. Two recourse variables, two linking variables, three rows.

```
    min   3 x1 + 5 x2

    row1 (demand A):    x1            +  2 y1          >=  4
    row2 (demand B):          x2      +          1 y2  >=  3
    row3 (capacity):   -x1 -  x2                       >= -5      [x1+x2 <= 5]

    x1, x2 >= 0
```

So, in the notation of section 1:

```
         [ 1   0 ]           [ 2   0 ]          [  4 ]           [ 3 ]
    A =  [ 0   1 ]      B =  [ 0   1 ]     b =  [  3 ]      d =  [ 5 ]
         [-1  -1 ]           [ 0   0 ]          [ -5 ]
```

The capacity row is what makes feasibility depend on the allocation, and its
NEGATIVE rhs is deliberate: it contributes `-5` to `r'b`, so an implementation
that dropped the capacity row would compute `r'b = 7` instead of `2` and would
cut off a feasible allocation. The test asserts `2`.

### 2.1 Case F -- the FEASIBLE allocation, y-hat = (1, 1)

```
    row1:  x1 >= 4 - 2(1) = 2
    row2:  x2 >= 3 - 1(1) = 2
    row3:  x1 + x2 <= 5
```

Minimizing `3x1 + 5x2` drives both to their lower bounds: `x1 = 2`, `x2 = 2`,
and `x1 + x2 = 4 <= 5`, so the capacity row is SLACK.

```
    recourseCost  =  3(2) + 5(2)  =  6 + 10  =  16
```

Duals. The capacity row is slack, so `u3 = 0`. The dual constraints are
`A'u <= d`:

```
    column x1:   u1 - u3 <= 3      ->   u1 <= 3
    column x2:   u2 - u3 <= 5      ->   u2 <= 5
```

and the dual objective `max u'(b - B y-hat)` with
`b - B y-hat = (4-2, 3-1, -5-0) = (2, 2, -5)` is maximized by pushing `u1`,
`u2` to their bounds:

```
    u* = (3, 5, 0)

    check:  u*'(b - B y-hat) = 2(3) + 2(5) - 5(0) = 6 + 10 = 16   = primal
```

Strong duality holds, so `u*` is optimal. The optimality cut:

```
    (u*'B)_y1 = 3(2) + 5(0) + 0(0) =  6
    (u*'B)_y2 = 3(0) + 5(1) + 0(0) =  5
    u*'b      = 3(4) + 5(3) + 0(-5) = 12 + 15 + 0 = 27
```

```
    OPTIMALITY CUT:   theta + 6 y1 + 5 y2  >=  27
    recourseCost:     16
```

Identity check from section 1.1: at `y-hat = (1,1)` the cut reads
`theta >= 27 - 6 - 5 = 16`, which is exactly the recourse cost.

**Why this discriminates.** `6 != 5`, so swapping the two linking columns
fails. `27 != 16`, so reporting the rhs as the recourse cost fails. Negating
either the coefficients or the rhs fails the exact assertions. Omitting the
`+1` on `pf_theta` fails.

### 2.2 Case I -- the INFEASIBLE allocation, y-hat = (0, 0)

```
    row1:  x1 >= 4
    row2:  x2 >= 3
    row3:  x1 + x2 <= 5
```

`x1 + x2 >= 7 > 5`. **Infeasible.**

A Farkas ray must satisfy `r >= 0`, `A'r <= 0`:

```
    column x1:   r1 - r3 <= 0
    column x2:   r2 - r3 <= 0
```

`r = (1, 1, 1)` satisfies both with equality, and certifies infeasibility:

```
    r'(b - B y-hat) = 1(4) + 1(3) + 1(-5) = 2  >  0
```

The feasibility cut:

```
    (r'B)_y1 = 1(2) + 1(0) + 1(0) = 2
    (r'B)_y2 = 1(0) + 1(1) + 1(0) = 1
    r'b      = 1(4) + 1(3) + 1(-5) = 4 + 3 - 5 = 2
```

```
    FEASIBILITY CUT:   2 y1 + 1 y2  >=  2
    violation at (0,0): 2 - 0 = 2
```

**Why this discriminates -- the two-sided check.** The cut must do BOTH of the
following, and a sign error breaks both at once:

| allocation | cut evaluated | required | with the correct cut | with the coefficients negated |
|---|---|---|---|---|
| `(0,0)` -- infeasible | `0` vs `2` | must be CUT OFF | `0 >= 2` false -> cut off | `0 >= -2` true -> **admitted** |
| `(1,1)` -- feasible | `3` vs `2` | must be ADMITTED | `3 >= 2` true -> admitted | `-3 >= -2` false -> **cut off** |

A build with the sign wrong therefore excludes the optimum and keeps the
infeasible point -- exactly backwards -- and the test says so on both rows
rather than on one.

---

## 3. What the unit target asserts

`tests/unit/pf_BendersCuts_Tests.cpp`, tolerance `1e-9`:

1. **Case I, pure**: the feasibility cut built from `r = (1,1,1)` and the
   linking system above has coefficients `(2, 1)` and rhs `2`.
2. **Case I, two-sided**: that cut is VIOLATED at `(0,0)` and SATISFIED at
   `(1,1)`.
3. **Case F, pure**: the optimality cut built from `u* = (3,5,0)` has
   coefficients `(theta: 1, y1: 6, y2: 5)` and rhs `27`.
4. **Case F, identity**: the cut evaluated at `(1,1)` reproduces
   `recourseCost = 16`.
5. **Ray scale invariance**: `r = (2,2,2)` and `r = (1,1,1)` produce the same
   row.
6. **End to end through the solver**: the same 2x2 is built in
   `OsiClpSolverInterface`, the linking variables are fixed by
   `pf_FixVariablesByAllocation`, and
   * at `(0,0)` the solve is infeasible, a ray is extracted, and the cut it
     yields is the SAME `(2, 1) >= 2` computed by hand;
   * at `(1,1)` the solve is optimal at `16`, and the duals it yields give the
     SAME `theta + 6 y1 + 5 y2 >= 27`.
   This is what proves the ORIENTATION of the solver's rays and duals against
   this build's convention, which is the part no amount of pure-function
   testing can establish.
7. **Bound restoration**: after fixing and restoring, the model's column bounds
   are byte-for-byte what they were, so a second round is not solved against
   the first round's allocation.
8. **bend2.** The child's floor is Z52's arithmetic on the same leaves
   `pf_DeepCheck_Tests` pins (neg-ben leaf A none at `xa1`, neg-ben-bounded -45,
   xxr1 0, a constant column 10) and travels as a number, `null` or not at all;
   the optimality cut carries a constant (`10 + 3 x1 + 5 x2` at `(1,1)`: rhs
   37, identity 26) and the identity is relative (1e7 with a 1e-7 residue
   passes, 1e-3 fails); xxr2's hand certificate `(1,-10)` and its negation both
   give `g <= 9` violated at 10, a non-certificate is rejected with both
   violations reported, a mixed ray is recorded and not refused, and Clp's ray
   on xxr2's leaf (`G,E` and `E,E`) comes back oriented; rayscale's cut is
   installed and a row rescaled by 1e6 gets the same decision.

---

## 4. What this memo does NOT settle

* **Integer recourse.** Every derivation above uses LP duality. A subproblem
  with integer recourse variables has no such dual, and the cuts would be
  invalid rather than weak. v1 REFUSES it at validation rather than producing
  wrong answers quietly; see `docs/design/benders_binding.md`.
* **A stored cut's rounding over the parent's domain.** Settled in s1.4 (THE
  STORED ROW): each child's stored row and the sum its master installs are made
  valid over the declared bounds -- the linking columns' at the child, the
  master's own at the master -- the objective's constant is taken with its
  error bound, and a cut or a sum no finite lowering can make valid is refused,
  the column named (`unbounded_rounding`).
* **Multi-cut vs single-cut aggregation.** Superseded (bend1): each child
  sends one cut per round, and the master SUMS the round's optimality cuts into
  one row before installing it -- a correctness rule, not a tuning choice, while
  the master carries one epigraph for the total. See s5.

---

## 5. The loop's rules (bend1: XX-002, XX-003, XX-046, AO-005's LP arm; bend2: XX-011, B45, XX-002's runtime half; bend2b: bend2 Q1-Q4)

`pf_BendersMaster::run` installs what s1-s2 derive; these are the rules that
decide WHEN, and each was a defect before bend1.

**The aggregate (single-cut).** The master carries ONE epigraph, `pf_theta`,
for the TOTAL recourse of its children. A round's optimality cuts are summed

    theta + sum_k (u_k'B_k).y  >=  sum_k u_k'b_k

and the sum is installed as ONE row iff it is violated at (y-hat, theta-hat) by
more than the convergence tolerance. One row per child would let theta bound
the largest child's cost instead of the sum. Feasibility cuts are not
aggregated (no theta term; stronger installed separately).

**The child never skips (B-3, XX-003).** Every child sends its optimality cut
every round it solves to optimality. The child used to skip a cut when ITS OWN
recourse was `<=` the master's theta -- the TOTAL -- so two children could each
sit below theta while their sum was above it; the master then had nothing to
aggregate and stalled `feasible` above the optimum (bh2 xxr1_skip_stall: 13.5
against 12.8, exit 0). A child cannot know the total; the aggregate decides. For
one child the aggregate's "not violated" is the old skip's own, so a single-
child trajectory is unchanged; the allocation still carries `thetaUpperBound`
and it decides nothing.

**One quantity for install, convergence and stall (B-4, XX-046).** The shortfall
`recourseTotal - theta`, UNSCALED, against the one tolerance:

* install the aggregate iff shortfall > tolerance;
* converged iff the round installed nothing, every child answered feasibly, and
  shortfall <= tolerance;
* a round that installed nothing with shortfall > tolerance is a stall
  (`feasible`) -- reachable only when no aggregate was formed, which no child of
  this build causes; it is the loop's defensive terminal.

Unscaled because the cuts bound theta by the unweighted recourse; at c_theta = 1
(every root in the tree) scaled and unscaled are the same number, and scaling
would switch a c_theta = 0 mid's optimality cuts off. The published gap is
c_theta times the shortfall at the incumbent's round, so a converged gap is
within c_theta x tolerance. The old convergence test read the GAP, so at
c_theta = 2 a shortfall inside the tolerance (not installed) with a gap outside
it was a stall: `feasible` where the answer was proved.

**A negative gap is an invariant violation (B-1, XX-002).** UB below LB by more
than the tolerance ends the campaign `error` with ONE named cause,
`benders.negative_gap` (UB, LB, theta, theta's authored floor). The signed test
read it as converged (bh2 neg-ben: `optimal -1.0` against -5). A correct loop
gets there one way: a floor on theta above the children's total recourse, which
the reviewer refuses at `--deep` (Z52, `reviewer_conformance.md` s4.7). The gap
stays signed in the outcome.

**Only a proof is a bound (B-6, AO-005's LP arm).** A master solve whose engine
status is not Optimal is never `MasterVerdict::Optimal`: PrimalInfeasible and
DualInfeasible keep their verdicts, and Unknown / NotSolved are the MIP arm's
Error (the engine and its termination named). The LP arm used to take the
objective of an abandoned or limited Clp solve as a lower bound. Since bend2b
(E-1) the Error of either arm carries the master's own code,
`benders.master_unproven` (the envelope paragraph below).

**A feasibility cut is installed by the certificate's own test (bend2, C-2).**
s1.4: its violation against 1e-9 of its magnitude at `y-hat`, never the
stopping tolerance. The `PF_CUT` line carries `threshold=` at its end.

**No silent spin (bend2, C-4; generalized by bend2b, E-3, bend2 Q4).** A round
in which NOTHING was installed -- neither a feasibility cut nor the aggregate
-- while at least one child did not answer feasibly leaves the master where it
was; the next round would be the same round. It ends the campaign `error` with
ONE named cause, `benders.no_progress`, naming the first such child, the round,
what was measured, and at its end `reason=`:

* `no_certificate` -- the child answered infeasible and no feasibility cut was
  installed: its certificate's violation as delivered and negated against the
  threshold, or that it sent no certificate (bend2's case, wording kept);
* `rejected_cut` -- its cut failed `pf_ValidateCut` (the validator's message);
  before bend2b such a round was neither infeasible nor installed and repeated
  to the cap;
* `invalid_certificate` -- its cut was marked not-a-certificate (1.4), the
  rows named.

A round that installs anything is progress, and the iteration cap keeps its
meaning for those; a round in which every child answered feasibly is left to
convergence and the stall. Because the aggregate is formed only when every
child answered feasibly, a round with a refused or infeasible child can make
progress only by a feasibility cut. bh2 xxr2_highs_eq_ray and rayscale-ben ran
identical rounds to their caps of 5 and 8 before bend2; both now converge, and
the terminal is what a ray that certifies nothing reaches.

**The authored floor is proved at round one (bend2, C-6, XX-002's runtime
half).** Every child stamps its cut payload with its provable recourse floor
-- its objective constant plus `min(c*lb, c*ub)` per objective column, read off
its model before the round's allocation is fixed (`pf_ModelObjectiveFloor`,
Z52's arithmetic, `pf_ObjectiveFloor.h`, the deep gate's rule too: each term at
the bound its cost's sign takes it to, the lower for a positive cost and the
upper for a negative, the products summed exactly and the sum rounded down, so a
floor never stands above the box's true minimum wherever that sum can be formed
in doubles, as it can short of costs near 1e278; `-infinity` travels as
`"recourseFloor": null` with the
column that made it so; a payload without the field is UNKNOWN). A resource mid
reports its own compiled model's floor from `certify()`. At the first round in
which every child answered, the master compares theta's floor AS AUTHORED
(bend1's `authoredThetaFloor()`) with the sum (summed exactly, rounded down): a
floor above the sum
(`+ 1e-9 * max(1, |sum|)`, Z52's slack), or a sum of `-infinity` under a finite
floor, ends the campaign `error` with ONE cause, `benders.theta_floor_unproven`,
naming both and each child's floor. A free theta proves trivially (the first
master is then unbounded, SP-F1: the loop ends `Unbounded` with the theta
sentence, and the ENVELOPE says `unknown` -- an unbounded cut master is an
unbounded relaxation and proves nothing about the problem,
`pf_ResourceEndStatus`); an unknown floor ends nothing; a master whose
epigraph costs nothing (a mid under a price parent) is skipped, as Z52 skips
it. A floor the guard accepts above the sum, inside the slack, may raise the
master's bound by that excess at the epigraph's weight: the excess, rounded up,
is carried into the bound's `bound_error_at_most` (benders_binding.md, section
5), so the word follows it. The record `PF_BENDERS_FLOOR round=<n>
authored=<f|none> reported=<sum|none|unknown> proved=1|0|unknown
excess=<accepted above the sum, 0 where none> children=...` says what was
compared. This is the runtime twin of Z52, which runs only at `pf_App
--dry-run --deep`: an unreviewed submission of xxr5 (whose floor binds with a
ZERO gap, invisible to the negative-gap guard) was `optimal 0.0` against -5 and
is now `error`, exit 9; neg-ben ends here at round 1 before the negative-gap
guard would at round 2.

**A loop terminal reaches the envelope (bend2, C-5, bend1 Q1).** The outcome
carries its one named cause (`causeCode`, `causeDetail`; empty when none):
`benders.negative_gap`, `benders.no_progress`, `benders.theta_floor_unproven`,
and the master's own failure, `benders.master_unproven` (bend2b, E-1, bend2 Q1,
Q2): a master solve without a proof -- `MasterVerdict::Error` -- on BOTH arms,
the LP arm's non-Optimal status and the MIP arm's SP-F1 outcome alike, with
`engine=<name>; termination=<status>` in the detail. bend2 gave the LP arm a
child's code, `solver.invalid_result`, and left the MIP arm diagnostic-only
(exit 7); a child's failure and the master's are now never confusable. `publishResourceResults()` records it as
ONE `serviceErrors` entry (category `solver`, the code and detail, the
envelope's scope -- `overall` at a root) through `pf_BendersCauseServiceError`,
so the application exits 9 (`exit_ServiceFailure`) where it exited 7. The
diagnostic string beside it is unchanged.

**The tolerance key (bend2, C-7, D-B).** `execution.convergenceTolerance` is
validated and hashed and NOT applied: the RMP manager reads
`pf.execution.convergence_tolerance`, but the builder stamps only
`max_iterations` and `time_limit_seconds` on the root master, so the loop stops
at its default 1e-6. The master records it once per service (`PF_BENDERS_OPTION
code=execution.option_not_applied key=execution.convergenceTolerance
stopping_tolerance_applied=1e-06`); wiring it is BND-D's. The install test
never reads it.
