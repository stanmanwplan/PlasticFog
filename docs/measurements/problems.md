# The measured problems

The timed runs on the [results page](../measurements.md) solve problems of two
families, a distribution grid over one day as a linear program and the
selection of plans, and two trees of the configuration ladder. This page gives
the grid family's logic, its model, its source, its data, and the size of each
model, and then the problems of [the plan-selection
family](#the-plan-selection-family). [A nested problem, created and
run](../guide/nested-example.md) runs the grid's problem of 256 devices from
its files to its proved answer.

## The grid family

A grid plans one day of 96 quarter-hour slots for the devices on it. Each
device is one of three kinds: a vehicle charger, a flexible load, or a home
with a battery. The devices hang from transformers, the transformers from
feeders, the feeders from substations, and the substations from the system.
The system buys energy for each slot at that slot's price, and pays a charge
on its highest load of the day. Every node above the devices has a capacity
in each slot on the load of the devices below it, beside a base load it
cannot move. The model decides when each charger charges, when each flexible
load runs, and when each battery charges and discharges, so that every node
keeps its capacity and the system's cost is least (design).

- A **vehicle charger** is plugged in from its arrival to its departure. It
  must take a set energy in that window, and in no slot more than its rate
  allows.
- A **flexible load** runs a set schedule, a washing machine's cycle or a
  heater's run, and may start at one of up to 16 times in its window. The
  model takes a weighted mix of its start times, the convex hull of its
  schedules, so that the problem stays a linear program.
- A **battery home** has a household consumption less its solar production,
  which it cannot move, and a battery. The battery charges and discharges
  within its power, loses energy each way, and keeps its stored energy between
  a least and a most; its stored energy at the end of the day is its stored
  energy at the start.

The devices meet only in the nodes above them: a transformer's capacity binds
the devices below it, a feeder's the transformers below it, and the system's
purchase and peak bind them all. The tree of services follows that: each
[master](../glossary.md#master) holds the rows of the nodes it covers, and
each [leaf](../glossary.md#leaf) the rows of its own devices.

## The model

The model of the problem of 256 devices, as its three models write it: the
leaf template, the model of one coordinator ([mid](../glossary.md#mid)), and
the root's model with the file it includes ([The source](#the-source)). Every
energy is in kilowatt-hours (kWh) per slot (design).

**Sets.**

| symbol | what it is | in the source |
|---|---|---|
| \( T = \{0, \dots, 95\} \) | the slots; slot 0 follows slot 95 | `TT` |
| \( E \), \( F \), \( B \) | the vehicle chargers, the flexible loads, the battery homes | `DEVE`, `DEVF`, `DEVB` |
| \( W_d \subseteq T \) | the slots of charger \( d \)'s window | `EVSL` |
| \( K_d \) | the start times of flexible load \( d \), at most 16 | `FLK` |
| \( D_m \) | the devices below master \( m \) | `KA` |
| \( C \) | the root's children, the coordinators | `STUB` |
| \( N \) | the substations and feeders, which hold no service of their own | `RNN` |
| \( C_n \) | the coordinators below node \( n \) of \( N \) | `RNF` |

**Parameters.**

| symbol | what it is | in the source |
|---|---|---|
| \( \bar{x}_d \) | the most energy charger \( d \) takes in one slot: its rate times a quarter hour | `emax` |
| \( e_d \) | the energy charger \( d \) must take in its window | `ed` |
| \( f_{d,k,t} \) | the energy flexible load \( d \) uses in slot \( t \) if it starts at \( k \) | `fl` |
| \( h_{d,t} \) | battery home \( d \)'s consumption less its solar production in slot \( t \) | `bth` |
| \( \bar{p}_d \) | the most its battery charges or discharges in one slot | `pdt` |
| \( \underline{s}_d \), \( \bar{s}_d \) | its least and its most stored energy | `smin`, `smax` |
| \( \eta_c \), \( \eta_d \) | the charging efficiency, 0.95, and the inverse of the discharging efficiency, 1.05263, both read as data | `etac`, `etad` |
| \( \kappa_{m,t} \) | node \( m \)'s capacity in slot \( t \): its rating less its base load | `cap`, `rncap`, `scap` |
| \( b_t \) | the system's base load in slot \( t \) | `base` |
| \( \pi_t \) | the price of energy in slot \( t \), in euros per kWh | `price` |
| \( \pi^{\mathrm{pk}} \) | the price of the day's peak: 0.25 euros per kilowatt, divided by the slot's quarter hour, so 1 on a peak in kWh per slot | `peakp` |

**Variables.**

| symbol | what it is | bounds | in the source |
|---|---|---|---|
| \( x_{t,d} \) | charger \( d \)'s energy in slot \( t \), on its window's slots only | \( 0 \le x_{t,d} \le \bar{x}_d \) | `EVX` |
| \( \lambda_{k,d} \) | the weight of start time \( k \) of flexible load \( d \) | \( 0 \le \lambda_{k,d} \le 1 \) | `FLL` |
| \( c_{t,d} \), \( g_{t,d} \) | battery \( d \)'s charge and discharge in slot \( t \) | \( 0 \le c_{t,d}, g_{t,d} \le \bar{p}_d \) | `BTC`, `BTD` |
| \( s_{t,d} \) | its stored energy at the end of slot \( t \) | \( \underline{s}_d \le s_{t,d} \le \bar{s}_d \) | `BTS` |
| \( n_{t,d} \) | battery home \( d \)'s net load in slot \( t \) | free | `BTN` |
| \( a_{t,m} \) | master \( m \)'s load in slot \( t \), the load of the devices below it | free | `AGG` |
| \( y_t \) | the system's purchase in slot \( t \) | free | `BUY` |
| \( P \) | the system's peak load | \( P \ge 0 \) | `PEAK` |

**Constraints.** Each row family by its name in the source, the model that
holds it, and the set it runs over. The coordinator's rows are written for one
coordinator \( m \); \( t - 1 \) at slot 0 is slot 95.

| row | model | constraint | for each |
|---|---|---|---|
| `sub_eve` | leaf template | \( \sum_{t \in W_d} x_{t,d} = e_d \) | charger \( d \) |
| `sub_flc` | leaf template | \( \sum_{k \in K_d} \lambda_{k,d} = 1 \) | flexible load \( d \) |
| `sub_soc` | leaf template | \( s_{t,d} - s_{t-1,d} - \eta_c \, c_{t,d} + \eta_d \, g_{t,d} = 0 \) | battery home \( d \), slot \( t \) |
| `sub_net` | leaf template | \( n_{t,d} - c_{t,d} + g_{t,d} = h_{d,t} \) | battery home \( d \), slot \( t \) |
| `rmp_bal` | coordinator | \( a_{t,m} - \sum_{d \in D_m \cap E} x_{t,d} - \sum_{d \in D_m \cap F} \sum_{k \in K_d} f_{d,k,t} \, \lambda_{k,d} - \sum_{d \in D_m \cap B} n_{t,d} = 0 \), a charger's term only where \( t \in W_d \) | slot \( t \) |
| `rmp_cap` | coordinator | \( a_{t,m} \le \kappa_{m,t} \) | slot \( t \) |
| `rmp_bal` | root | \( y_t - \sum_{c \in C} a_{t,c} = 0 \) | slot \( t \) |
| `rmp_cap` | root | \( y_t \le \kappa_{\mathrm{sys},t} \) | slot \( t \) |
| `rmp_ncap` | root | \( \sum_{c \in C_n} a_{t,c} \le \kappa_{n,t} \) | node \( n \) of \( N \), slot \( t \) |
| `rmp_pkr` | root | \( P - y_t \ge b_t \) | slot \( t \) |
| `sub_stub` | root, in `Sub_01.zpl` | \( a_{t,c} \le \kappa_{c,t} \) | coordinator \( c \), slot \( t \) |

The last row is what the root holds of each coordinator before it gathers:
the coordinator's load columns and its own capacity over them. The
[gathered model](../glossary.md#the-gathered-model) puts the coordinator's
whole model in its place. In the larger trees a leaf holds whole transformers,
and with them their capacity rows, `sub_ncap`, of the form of `rmp_ncap` over
the devices of each transformer.

**Objective.** The root minimizes the cost of energy and of the peak,

\[ \min \; \sum_{t \in T} \pi_t \, y_t \; + \; \pi^{\mathrm{pk}} P , \]

the row `cost`. A coordinator's objective, `obj`, is zero, and so is a leaf's,
which compiles the coordinator's declarations with it: when a parent prices a
child, the child's objective is made from the parent's prices.

## The source

The four files of the problem of 256 devices that hold the model above, from
`tests/fixtures/lfl/f5_n256_t96_s20262201_wide_root_k4_lean/`, each from the
line after the notice at its head.

The leaf template: the rows of the four leaves of coordinator 1048. Every row
carries its leaf's [service id](../glossary.md#service-id) as its first index,
`<c> in kids`; a leaf compiles the file after its coordinator's declarations,
with `kids` narrowed to its own id.

`tests/fixtures/lfl/f5_n256_t96_s20262201_wide_root_k4_lean/L_1048.zpl`:

```
#
# f5_n256_t96_s20262201_wide_root_k4_lean -- mid 1048's per-child block rows: each child's whole subtree.
# Generated by tests/tools/perf/gen_perf.py; regenerate rather than edit.
#
# One group per child, routed by the child's service id (the first index of
# every row name under -n cf): the child's whole subtree. The `with <c> in kids`
# guard is the distribution requirement: kids is a per_service_id collection,
# whole at the master and narrowed to the one child at a subproblem.
#   sub_bal   a master's load column equals the loads of its nesting children
#   sub_mcap  a master's capacity per slot
#   sub_ncap  a non-master node's capacity per slot over its frontier
#   sub_eve   an EV takes its energy inside its window
#   sub_flc   a flexible load is a convex combination of its start times
#   sub_soc   a battery's cyclic state of charge (eta and 1/eta as data)
#   sub_net   a battery home's net load

subto sub_eve: forall <c,d> in DEVEC with <c> in kids do
  (sum <t> in TT with <t,d> in EVSL: EVX[t,d]) == ed[d];
subto sub_flc: forall <c,d> in DEVFC with <c> in kids do
  (sum <k,dd> in FLK with dd == d: FLL[k,dd]) == 1;
subto sub_soc: forall <c,d,t> in DEVBC*TT with <c> in kids do
  BTS[t,d] - BTS[(t + 95) mod 96, d] - etac * BTC[t,d] + etad * BTD[t,d] == 0;
subto sub_net: forall <c,d,t> in DEVBC*TT with <c> in kids do
  BTN[t,d] - BTC[t,d] + BTD[t,d] == bth[d,t];
```

One coordinator's model: the declarations of every column kind of the family,
kinds its subtree lacks included, its own two rows between
`#@begin_constraints` and `#@end_constraints`, and the leaf template it
includes. Its objective is zero.

`tests/fixtures/lfl/f5_n256_t96_s20262201_wide_root_k4_lean/M_1048.zpl`:

```
#
# f5_n256_t96_s20262201_wide_root_k4_lean -- the price master of mid 1048 (a transformer, nesting level 1).
# Generated by tests/tools/perf/gen_perf.py; regenerate rather than edit.
#
# f5 (… distribution-grid family): one periodic day of 96 slots. This
# master's OWN rows (rmp_*, block 0) are its balance row (its load column equals
# the sum of its children's loads), its own capacity row and the capacity rows of
# the non-master physical nodes it owns; the per-child rows in L_1048.zpl are each
# child's WHOLE SUBTREE, routed to the child by its service id (first index).
# The load of a frontier member is its AGG column (a master), its window slot
# column (an EV), its start options' profile values times FLL (a flexible load)
# or its net-load column (a battery). Written for THIS master's subtree: a
# construct over a set Zimpl cannot size (an empty read) is left out.
# The inner cost is 0 (…: the parent's reduced costs replace it).

set TT := {0 .. 95};
set kids := {read "m_kids.data" as "<1n>" comment "#"};
set KA := {read "m_kall.data" as "<1n>" comment "#"};
set me := {read "m_self.data" as "<1n>"};
set ALLM := me;
set DEVE := {read "m_dev_ev.data" as "<1n>" comment "#"};
set DEVEC := {read "m_devc_ev.data" as "<1n,2n>" comment "#"};
set DEVF := {read "m_dev_flex.data" as "<1n>" comment "#"};
set DEVFC := {read "m_devc_flex.data" as "<1n,2n>" comment "#"};
set DEVB := {read "m_dev_batt.data" as "<1n>" comment "#"};
set DEVBC := {read "m_devc_batt.data" as "<1n,2n>" comment "#"};
set EVSL := {read "m_evsl.data" as "<1n,2n>" comment "#"};
param emax[DEVE] := read "m_evpar.data" as "<1n> 2n" comment "#";
param ed[DEVE] := read "m_evpar.data" as "<1n> 3n" comment "#";
set FLK := {read "m_flk.data" as "<1n,2n>" comment "#"};
set FLT := {read "m_flt.data" as "<1n,2n,3n>" comment "#"};
param fl[FLT] := read "m_flt.data" as "<1n,2n,3n> 4n" comment "#";
param bth[DEVB*TT] := read "m_bth.data" as "<1n,2n> 3n" comment "#";
param pdt[DEVB] := read "m_btpar.data" as "<1n> 2n" comment "#";
param smin[DEVB] := read "m_btpar.data" as "<1n> 3n" comment "#";
param smax[DEVB] := read "m_btpar.data" as "<1n> 4n" comment "#";
param etac := read "m_eta.data" as "1n" use 1 comment "#";
param etad := read "m_eta.data" as "2n" use 1 comment "#";
param cap[TT] := read "m_cap.data" as "<1n> 2n" comment "#";
param zero := read "m_zero.data" as "1n" use 1 comment "#";

# THE COLUMNS. All nine base names, declared in every master model (the
# interface-closure rule compares declared base names); a kind absent from
# this subtree is declared over an empty set. BUY, AGG and BTN are FREE.
var BUY[TT] real >= -infinity <= infinity;
var PEAK real >= 0;
var AGG[TT * ALLM] real >= -infinity <= infinity;
var EVX[<t,d> in EVSL] real >= 0 <= emax[d];
var FLL[<k,d> in FLK] real >= 0 <= 1;
var BTC[<t,d> in TT*DEVB] real >= 0 <= pdt[d];
var BTD[<t,d> in TT*DEVB] real >= 0 <= pdt[d];
var BTS[<t,d> in TT*DEVB] real >= smin[d] <= smax[d];
var BTN[<t,d> in TT*DEVB] real >= -infinity <= infinity;

minimize obj:
  sum <m> in me: (sum <t> in TT: zero * AGG[t,m]);

#@begin_constraints
subto rmp_bal: forall <m,t> in me*TT do
  AGG[t,m] - ((sum <f> in KA with <f> in DEVE and <t,f> in EVSL: EVX[t,f]) + (sum <f> in KA with <f> in DEVF: (sum <ff,k,tt> in FLT with ff == f and tt == t: fl[ff,k,tt] * FLL[k,ff])) + (sum <f> in KA with <f> in DEVB: BTN[t,f])) == 0;
subto rmp_cap: forall <m,t> in me*TT do
  AGG[t,m] <= cap[t];
#@end_constraints

include "L_1048.zpl";
```

The root's model: the system's balance and capacity, the capacities of the
substations and feeders, and the peak. Its objective is the only one in the
tree that is not zero.

`tests/fixtures/lfl/f5_n256_t96_s20262201_wide_root_k4_lean/Pf_f5_n256_t96_s20262201_wide_root_k4_lean.zpl`:

```
#
# f5_n256_t96_s20262201_wide_root_k4_lean -- the ROOT price master of an f5 (distribution grid) instance.
# Generated by tests/tools/perf/gen_perf.py; regenerate rather than edit.
#
# f5 (… distribution-grid family): one periodic day of 96 slots. This
# master's OWN rows (rmp_*, block 0) are its balance row (its load column equals
# the sum of its children's loads), its own capacity row and the capacity rows of
# the non-master physical nodes it owns; the per-child rows in Sub_01.zpl are each
# child's WHOLE SUBTREE, routed to the child by its service id (first index).
# The load of a frontier member is its AGG column (a master), its window slot
# column (an EV), its start options' profile values times FLL (a flexible load)
# or its net-load column (a battery). Written for THIS master's subtree: a
# construct over a set Zimpl cannot size (an empty read) is left out.
# The objective is the document's: energy at the slot price plus the peak charge.

set TT := {0 .. 95};
set subprob_ids := {read "r_kids.data" as "<1n>" comment "#"};
set KA := {read "r_kall.data" as "<1n>" comment "#"};
set me := {read "r_self.data" as "<1n>"};
set STUB := {read "r_stubs.data" as "<1n>" comment "#"};
param scap[STUB*TT] := read "r_scap.data" as "<1n,2n> 3n" comment "#";
set ALLM := STUB;
set DEVE := {read "r_dev_ev.data" as "<1n>" comment "#"};
set DEVF := {read "r_dev_flex.data" as "<1n>" comment "#"};
set DEVB := {read "r_dev_batt.data" as "<1n>" comment "#"};
set RNF := {read "r_rnf.data" as "<1n,2n>" comment "#"};
set RNN := {read "r_rnn.data" as "<1n>" comment "#"};
param rncap[RNN*TT] := read "r_rncap.data" as "<1n,2n> 3n" comment "#";
param cap[TT] := read "r_cap.data" as "<1n> 2n" comment "#";
param base[TT] := read "r_base.data" as "<1n> 2n" comment "#";
param price[TT] := read "r_price.data" as "<1n> 2n" comment "#";
param peakp := read "r_peak.data" as "1n" use 1 comment "#";

# THE COLUMNS. All nine base names, declared in every master model (the
# interface-closure rule compares declared base names); a kind absent from
# this subtree is declared over an empty set. BUY, AGG and BTN are FREE.
var BUY[TT] real >= -infinity <= infinity;
var PEAK real >= 0;
var AGG[TT * ALLM] real >= -infinity <= infinity;
var EVX[TT * DEVE] real >= 0;
var FLL[TT * DEVF] real >= 0 <= 1;
var BTC[TT * DEVB] real >= 0;
var BTD[TT * DEVB] real >= 0;
var BTS[TT * DEVB] real >= 0;
var BTN[TT * DEVB] real >= -infinity <= infinity;

minimize cost:
  (sum <t> in TT: price[t] * BUY[t]) + peakp * PEAK;

#@begin_constraints
subto rmp_bal: forall <t> in TT do
  BUY[t] - ((sum <f> in KA with <f> in STUB: AGG[t,f])) == 0;
subto rmp_cap: forall <t> in TT do
  BUY[t] <= cap[t];
subto rmp_ncap: forall <n,t> in RNN*TT do
  ((sum <nn,f> in RNF with nn == n and <f> in STUB: AGG[t,f])) <= rncap[n,t];
subto rmp_pkr: forall <t> in TT do
  PEAK - BUY[t] >= base[t];
#@end_constraints

include "Sub_01.zpl";
```

`Sub_01.zpl`, which the root's model includes: one coordinator's load columns
and its capacity over them, for each of the root's 16 children.

`tests/fixtures/lfl/f5_n256_t96_s20262201_wide_root_k4_lean/Sub_01.zpl`:

```
#
# f5_n256_t96_s20262201_wide_root_k4_lean -- the root's per-child block rows: each child's whole subtree.
# Generated by tests/tools/perf/gen_perf.py; regenerate rather than edit.
#
# One group per child, routed by the child's service id (the first index of
# every row name under -n cf): the child's whole subtree. The `with <c> in subprob_ids`
# guard is the distribution requirement: subprob_ids is a per_service_id collection,
# whole at the master and narrowed to the one child at a subproblem.
#   sub_bal   a master's load column equals the loads of its nesting children
#   sub_mcap  a master's capacity per slot
#   sub_ncap  a non-master node's capacity per slot over its frontier
#   sub_eve   an EV takes its energy inside its window
#   sub_flc   a flexible load is a convex combination of its start times
#   sub_soc   a battery's cyclic state of charge (eta and 1/eta as data)
#   sub_net   a battery home's net load

subto sub_stub: forall <c,t> in STUB*TT with <c> in subprob_ids do
  AGG[t,c] <= scap[c,t];
```

Each listing is its file byte for byte from the line after the notice, but for
three comment lines, two in `M_1048.zpl` and one in the root's model, from
which a reference to an internal working document is left out. Each cut is
marked ….

## The tree of services

The generator puts a master at some levels of the grid. A node with no
service of its own keeps its capacity rows with the master or the leaf that
covers it. Every [boundary](../glossary.md#boundary) of every tree is
Dantzig-Wolfe and price-directed: a parent prices, and a child answers with a
column. The definition names COIN-OR's Decomposition for Integer Programming
framework (DIP) at every master, and HiGHS at every subproblem service, a
coordinator's as well as a leaf's: every master runs DIP, and every leaf
prices with HiGHS (design). A coordinator answers its parent as a master: it
solves its own model with the exact [engine](../glossary.md#engine) that the
model's size chooses, CLP below 50,000 rows and HiGHS at or above ([Engines
and settings](method.md#engines-and-settings)). In the timed runs that was
CLP at every coordinator at 4,096 and 8,192 devices and at every feeder of the
deeper tree, and HiGHS at each of its substations; on the trees of 64, 256,
and 1,024 devices, CLP at every coordinator (measured on the release commit).

| level of the grid | 64 devices | 64 devices | 64 devices | 256 devices | 1,024 devices | 1,024 devices, deeper | 4,096 devices | 8,192 devices | 4,096 devices, deeper |
|---|---|---|---|---|---|---|---|---|---|
| the system | the root | the root | the root | the root | the root | the root | the root | the root | the root |
| substations | the root's rows | the root's rows | 2 coordinators | the root's rows | the root's rows | 4 coordinators | the root's rows | the root's rows | 4 coordinators |
| feeders | the root's rows | 4 coordinators | 4 coordinators | the root's rows | 16 coordinators | 16 coordinators | 16 coordinators | 32 coordinators | 16 coordinators |
| transformers | 16 coordinators | 16 coordinators | 16 coordinators | 16 coordinators | the leaves' rows | the leaves' rows | the leaves' rows | the leaves' rows | the leaves' rows |
| devices | 64 leaves of 1 | 64 leaves of 1 | 64 leaves of 1 | 64 leaves of 4 | 64 leaves of 16 | 64 leaves of 16 | 64 leaves of 64 | 64 leaves of 128 | 64 leaves of 64 |
| [service levels](../glossary.md#service-level) | 3 | 4 | 5 | 3 | 3 | 4 | 3 | 3 | 4 |
| boundaries | 80 | 84 | 86 | 80 | 80 | 84 | 80 | 96 | 84 |

The grid of 64 devices has 2 substations, 4 feeders, and 16 transformers; of
256 devices, 2, 4, and 16; of 1,024 devices, 4, 16, and 64; of 4,096 devices,
4, 16, and 256; of 8,192 devices, 4, 32, and 512. Each transformer has 16
devices, and at 64 devices 4 (design).

## The data

The generator draws every number of a problem from one random generator,
seeded with the problem's seed, its count of devices, and the constant 22.
Every measured problem of the family has the seed 20262201 (design). It
draws:

- **The devices:** 35 percent vehicle chargers, 35 percent flexible loads,
  and 30 percent battery homes, in exact counts placed by the seed: 22,
  22, and 20 at 64 devices; 90, 90, and 76 at 256; 358, 358, and 308 at 1,024;
  1,434, 1,434, and 1,228 at 4,096; 2,867, 2,867, and 2,458 at 8,192.
- **The vehicle chargers:** each transformer's area is a home area, a work
  area, or mixed (with probabilities 0.5, 0.25, and 0.25), and a charger
  charges at home with probability 0.9, 0.15, or 0.55 by its area. At home it
  arrives at a normal 18.5 h with a deviation of 1.5 h, within 15 to 23 h,
  leaves the next morning at a normal 7.5 h with a deviation of 1.0 h, within
  5.5 to 10 h, and takes 10 to 40 kWh. Away from home it arrives at a normal
  8.5 h with a deviation of 0.8 h, within 7 to 11 h, stays a normal 8.5 h with
  a deviation of 1.0 h, within 6 to 10 h, and takes 6 to 20 kWh. Its rate is
  3.7, 7.4, or 11.0 kilowatts (kW), with probabilities 0.3, 0.5, and 0.2.
- **The flexible loads:** a wet appliance with probability 0.4, which runs 1
  to 3 h at 1.8 to 2.4 kW with its last part at 0.2 to 0.6 kW; otherwise a
  heating load, which runs 1.5 to 5 h at 2 to 4 kW. Its window opens at 0 to
  24 h and lasts its run and 3 to 12 h more; its up to 16 start times are
  spread evenly over the window.
- **The battery homes:** a battery of 5 to 13.5 kWh, its least stored energy
  a tenth of that, its power 0.35 to 0.5 of its storage per hour; a household
  consumption of 0.2 to 0.5 kW with a morning peak of 0.5 to 1.5 kW and an
  evening peak of 1 to 2.5 kW, each peak shifted by up to half an hour; solar
  panels of 3 to 8 kW at their peak under a cloud factor of 0.6 to 1.0.
- **The base loads:** each transformer a residential load of 4 to 10 kW at its
  peak, with a morning and an evening peak; each node has, besides, a block of
  customers of its own, in a window that depends on its level (transformers
  about 21 h, feeders 13 h, substations 2 h, the system 7.5 h), shifted by up
  to 1.5 h and 4 to 7 h long. A node's base load is its own block and its
  children's base loads.
- **The capacities:** each node above the devices has a critical window of 8
  to 10 h, placed where it overlaps its ancestors' windows least. Inside it
  the node carries its rating; outside it, 1.5 times its rating, and never
  less than 1.05 times its natural peak. A node's capacity in a slot is that
  rating less its base load in the slot.
- **The ratings:** each node's rating lies between its tightest feasible
  rating and its natural peak, at one fraction of the way for each level of
  the grid. From the transformers up, each level's fraction is bisected until
  27 to 43 percent of the level's capacity rows bind at the optimum; then
  passes tighten again only a level that has left the band of 20 to 50
  percent. Each step of that search solves the whole problem with HiGHS's dual
  simplex.
- **The prices:** 0.12 euros per kWh with a morning and an evening peak and a
  midday and a night dip, each slot moved by up to 0.01 euros, rounded to five
  decimals; the peak price 0.25 euros per kW for the day.

Every range above is drawn uniformly unless its line gives it as normal
(design).

A problem's folder is named for the row of the fixtures' manifest that makes
it: `f5_n256_t96_s20262201_wide_root_k4_lean` is the grid family, 256
devices, 96 slots, the seed 20262201, masters at the system and the
transformers (`wide_root`; `wide_coord` puts them at the system and the
feeders, `depth4_wide` at the system, the substations, and the feeders,
`depth4` at the system, the feeders, and the transformers, and `depth5` at all
four levels above the devices), 4
devices in a leaf, and `lean`: a parent's model holds a coordinator child as
its load columns and capacity alone, and a leaf child whole (design).

## Sizes

The size of each model, as rows by columns, then its nonzeros, the objective's
left out; for a master's own rows, their count, the master's own columns, and
the nonzeros of those rows, wherever they lie. Each was counted from the model
compiled alone by the product's own Zimpl, as its service stages it (design).
For every run of the results page, each figure that the run's records also
give is the same (measured on the release commit).

| the tree | one leaf (service 9968) | one coordinator's own rows (service 1048) | that coordinator's gathered model | the root's own rows | the root's gathered model |
|---|---|---|---|---|---|
| 64 devices, three service levels | 1 by 16, 16 | 192 rows, 96 own columns, 555 nonzeros | 387 by 587, 1,334 | 864 rows, 97 own columns, 4,992 nonzeros | 7,820 by 10,661, 29,848 |
| 64 devices, four service levels | 1 by 16, 16 | 192 rows, 96 own columns, 576 nonzeros | 2,122 by 3,080, 7,664 | 480 rows, 97 own columns, 1,152 nonzeros | 8,204 by 11,045, 28,312 |
| 64 devices, five service levels | 1 by 16, 16 | 192 rows, 96 own columns, 384 nonzeros | 4,436 by 6,256, 15,408 | 288 rows, 97 own columns, 576 nonzeros | 8,396 by 11,237, 28,504 |
| 256 devices | 386 by 839, 1,415 | 192 rows, 96 own columns, 2,068 nonzeros | 1,545 by 3,012, 7,000 | 864 rows, 97 own columns, 4,992 nonzeros | 18,708 by 36,478, 90,782 |
| 1,024 devices | 876 by 1,958, 4,828 | 192 rows, 96 own columns, 6,533 nonzeros | 4,078 by 8,437, 26,399 | 672 rows, 97 own columns, 3,456 nonzeros | 69,740 by 141,257, 450,884 |
| 1,024 devices, deeper | 876 by 1,958, 4,828 | 192 rows, 96 own columns, 576 nonzeros | 16,886 by 34,189, 112,191 | 288 rows, 97 own columns, 768 nonzeros | 70,124 by 141,641, 450,500 |
| 4,096 devices | 4,459 by 9,325, 22,656 | 192 rows, 96 own columns, 27,547 nonzeros | 16,500 by 34,628, 111,322 | 672 rows, 97 own columns, 3,456 nonzeros | 266,964 by 558,640, 1,770,985 |
| 8,192 devices | 7,581 by 16,203, 38,516 | 192 rows, 96 own columns, 27,166 nonzeros | 15,736 by 33,127, 107,907 | 672 rows, 97 own columns, 6,528 nonzeros | 533,638 by 1,118,689, 3,544,092 |
| 4,096 devices, deeper | 4,459 by 9,325, 22,656 | 192 rows, 96 own columns, 576 nonzeros | 70,585 by 146,504, 462,172 | 288 rows, 97 own columns, 768 nonzeros | 267,348 by 559,024, 1,770,601 |

The nonzeros of a master's own rows include their entries in the columns of
the models below it. A coordinator's own rows are its balance and its
capacity, 96 each, and its own columns are its 96 load columns: each capacity
row holds its slot's load column alone, and each balance row holds that
column and the entries of its children's columns in its slot. So 192 of the
nonzeros of its own rows lie in its own columns, and the others in the
columns of the models below it; the rest of its model is its leaves' models.
The root's own rows are the system's balance, capacity, and peak, and, in the
trees of three service levels, the capacities of the nodes above the
coordinators; its own columns are the system's purchase in each slot and the
peak. So 384 of the nonzeros of its own rows lie in its own columns, and the
others in its children's load columns, which its model holds before it
gathers. In the deeper tree a substation's own model, before it gathers, has
576 rows, 480 columns, and 960 nonzeros: its own rows and the load columns and
capacity of its 4 feeders; one of its feeders (service 1128) has 192 own rows
and the model 16,691 by 34,813 with 109,069 nonzeros (design). A gathered model
that holds a coordinator's coordinators is its own rows and columns with each
child's gathered model in place of that child's load columns and capacity. The
problems of 64 devices name no lean copies: a parent holds each child's model
whole, so each master's model compiled alone is already its gathered model
(design).

The root's gathered model is the whole problem as one linear program. At 256
and 1,024 devices the problem's twin, which the generator writes as one model,
compiles to exactly its rows, columns, and nonzeros; at 4,096 and 8,192
devices it is the model of the direct solve ([How the measurements were
made](method.md#the-direct-solve)). The deeper tree is the same problem as the
tree of three levels at 4,096 devices, with one more load column and balance
row for each substation and slot: 384 rows and 384 columns more (design).

## A revision

B, the [revision](../glossary.md#revision) on the results page, is written by
`tests/tools/perf/gen_revision.py --change demand`. It counts a tenth of all
the devices of the problem, rounded to the nearest whole number, with a half
rounded to the even one, and takes that many devices from the vehicle chargers
and battery homes, the first in the order of their ids; where there are fewer,
it stops with an error. It scales by 0.95 each chosen charger's energy for the
day and each chosen battery home's consumption in every slot, to six
significant digits. Each is the right-hand side of a row, so each node that
holds it writes the new number into its model, and nothing is compiled again
(design).

| | devices changed | chargers | battery homes | numbers changed | data files |
|---|---|---|---|---|---|
| 64 devices, three service levels | 6 | 6 | 0 | 6 | 2 |
| 64 devices, four service levels | 6 | 6 | 0 | 12 | 3 |
| 64 devices, five service levels | 6 | 6 | 0 | 18 | 4 |
| 256 devices | 26 | 12 | 14 | 1,356 | 6 |
| 1,024 devices | 102 | 57 | 45 | 4,377 | 6 |
| 1,024 devices, deeper | 102 | 57 | 45 | 4,377 | 6 |
| 4,096 devices | 410 | 211 | 199 | 19,315 | 6 |
| 4,096 devices, deeper | 410 | 211 | 199 | 19,315 | 6 |
| 8,192 devices | 819 | 447 | 372 | 36,159 | 10 |

The counts are those of the tool run on each problem's files (design). On the
trees of 64 devices the same six chargers change, and each further level of
coordinators holds the changed numbers once more. At
4,096 devices the root's record of B names 19,315 right-hand sides changed and
no bound or cost, and 13 of the 81 services wrote the change into their
models: the 3 coordinators that hold those files and 10 of their leaves. At
8,192 devices the root's record names 36,159 (measured on the release commit).

## The plan-selection family

The integer runs of the page on the graphics processing unit (GPU), [The GPU
in the solution](../gpu.md#cuopt-at-an-integer-root), and the plan-selection
trees of the [results page](../measurements.md), are a second family, of
plan selection. Each site chooses one of its plans, a binary choice, buys
items to meet its demand, each item capped by its plan's supply, and the plans
share a budget at the root (design).

| row | tree | the whole problem | the root's gathered model |
|---|---|---|---|
| w8 | a root over 8 sites | 417 by 464, 64 integer | the same |
| w16 | a root over 16 sites | 3,233 by 3,456, 256 integer | the same |
| s1, s2, s3 | a root, 4 coordinators, 16 leaves | 1,686 by 1,904, 256 integer | 1,942 by 2,160, 512 integer |
| d4 | a root, 2 coordinators, 4 coordinators, 16 leaves | 1,710 by 1,928, 256 integer | 2,222 by 2,440, 768 integer |

In the trees with coordinators each plan choice below a coordinator is copied
into the coordinator's model, one integer column and one row for each, so that
the parent sees it; at d4 it is copied at both levels (design). The rows are
generated from the fixtures' manifest each time a [lane](../glossary.md#lane)
runs them; the seeds
are 20261122 and 20261123 for w8 and w16, 20261401 to 20261403 for s1 to s3,
and 20261411 for d4 (design). The GPU page measures w16 on the release commit
and the other five on an earlier build; the results page measures s3 and d4 on
the release commit ([Integer trees: CBC, cuOpt, and
SYMPHONY](../measurements.md#integer-trees-cbc-cuopt-and-symphony)).

The linear row that the results page measures,
`f4_d3_c44_choose_n200_s20261901_ib50`, is a root over 4 coordinators, each
over 4 leaves. Each leaf is a production unit that takes a convex combination
of its 200 options, each with a cost, an output, and a use of each of 4 shared
resources; each coordinator has decisions of its own, a capacity expansion of
each shared resource and a level of local processing, with rows of its own over
its leaves (design). Each coordinator's costs for those decisions stand in a
row of its model, which passes them into a column that it reports to the root,
and not in its objective (design). (See [Known
issues](../known-issues.md#a-coordinators-objective-counts-for-nothing).) Its
whole problem is 70 rows by 3,248 columns, with 37,294 nonzeros and no integer
column, compiled alone by the product's own Zimpl, and the root's gathered
model is the same (design; the root's record of its gathered model, measured on
the release commit, gives the same). The generator makes it from the fixtures'
manifest:

```bash
python3 tests/tools/perf/gen_perf.py --from-manifest tests/fixtures/lfl/MANIFEST.tsv --row f4_d3_c44_choose_n200_s20261901_ib50 --out <dir>
```

It wrote the problem's 41 files, and each matched the digest that the manifest
gives (measured on the tag, one run).

On the results page each of these three rows sends a second submission: the
whole definition again, with the replacements of an update document applied. No
timed run sent an update document itself. For the linear row the replacements
are those of `tests/e2e/lfl/updates/x_lp_demand.update.json`, which raise the
root's demand from 321 to 330 in one data file. For s3 and d4 they are those of
`tests/e2e/lfl/updates/x_int_same.update.json`, which holds none, so that the
second submission is the initial submission again (design). That file carries
the id of s3; the timing script reads only its replacements, so it serves d4 as
it is (design).

The two trees of six service levels on the results page, `d6-dwben-cbc-clp`
and `d6-dwben-highs-highs`, are configurations of the [configuration
ladder](../quality/tests/index.md#the-configuration-ladder).

## In the source tree

The source tree holds the generator (`tests/tools/perf/gen_perf.py`, with the
modules it imports), the revision writer, the fixtures' manifest, and the
problems of 256 and 1,024 devices with masters at the system and the feeders
or the transformers, under `tests/fixtures/lfl/`. It does not hold the grid
problems of 64 devices, the deeper problems of 1,024 and 4,096 devices, or the
problems of 4,096 and 8,192 devices, nor any run's records. The
plan-selection problems are rows of the fixtures' manifest, and the trees of
six service levels are configurations of the ladder.

## Making the large problems again

The calibration files of the measured problems are a download offered with
the release, outside the source tree: the archive
`plasticfog-v0.2.0-pre-calibration.tar.gz` (sha256
`ee911b0ea17533b4e184fb1d0a321426aa8758ab160205cb17c6b040b171e75b`), on the
release's page on GitHub,
<https://github.com/stanmanwplan/PlasticFog/releases/tag/v0.2.0-pre>. It
unpacks into the folder `plasticfog-v0.2.0-pre-calibration/`, which holds:

- `calibration/`: the file that the generator writes when it calibrates a
  grid's capacities, a file for each grid that was measured; the file of 64
  devices serves the three problems of that size, and the files of 1,024 and
  4,096 devices serve both problems of their sizes;
- `SHA256SUMS`: the sha256 of those files;
- `digests/`: for each problem that the source tree does not hold, the three
  grid problems of 64 devices, the deeper problem of 1,024 devices, the
  problems of 4,096 devices, and the problem of 8,192 devices, the sha256 of
  every file that the generator writes for it, as the measured problem holds
  it;
- `README.txt`, which says what this part says.

Unpack it, name its `calibration/` folder in `PF_F5_PHYS_CACHE`, and run the
problem's command from [The commands](method.md#the-commands). The generator
then reads the capacities from the file and solves nothing. For the problem of
4,096 devices with masters at the system and the feeders:

```bash
tar -xzf plasticfog-v0.2.0-pre-calibration.tar.gz
export PF_F5_PHYS_CACHE="$PWD/plasticfog-v0.2.0-pre-calibration/calibration"
python3 tests/tools/perf/gen_perf.py --family f5 --seed 20262201 --id f5_n4096_t96_s20262201_wide_coord_k64_lean --out <dir> --tree 4,4,16,16 --slots 96 --shape WIDE_COORD --devices-per-leaf 64 --copies lean --pricing-call-ceiling 1000000 --reply-timeout-seconds 3600 --results-wait-seconds 5400
cd <dir> && sha256sum -c "$PF_F5_PHYS_CACHE/../digests/f5_n4096_t96_s20262201_wide_coord_k64_lean.sha256"
```

The first two lines run where the download is, and the third from the root of
the source tree; `<dir>` is an empty folder of yours. The last line finds the
list of digests through `PF_F5_PHYS_CACHE`, which the second line set, and
compares every file with its digest; each line it prints must end `OK`. The
problem of 256 devices and the problem of 1,024 devices at three service
levels are in the source tree, under `tests/fixtures/lfl/`, with the digests
of their files in
`tests/fixtures/lfl/MANIFEST.tsv`: compare the files that the generator writes
with the tree's. The problem above was made this way, from the download alone,
in a clean copy of the tag, with Python unable to load HiGHS so that
the generator could solve nothing. Making it took 2.49 s, and each of its 434
files matched its digest (measured on the tag, one run). The problem of 64
devices at three service levels was made the same way, with its own arguments
in the third line and its own list in the fourth: each of its 370 files
matched its digest (measured on the tag, one run).

The grid problems of [Depth, size, and the engine at the
root](../measurements.md#depth-size-and-the-engine-at-the-root) that the
source tree does not hold were made again at the tag, each into an
empty folder with its arguments from [The commands](method.md#the-commands),
and every file of each was compared by its sha256 with the measured problem's.
Each was made again byte for byte: the problems of 64 devices at three, four,
and five service levels, with 370, 470, and 514 files, and the problem of
1,024 devices at four service levels, with 480 (measured on the tag, one run).
The three of 64 devices were made with `PF_F5_PHYS_CACHE` naming an empty
folder: the generator calibrated their grid with HiGHS and kept one file,
which serves all three and is the download's file of 64 devices. The problem of 1,024 devices took its capacities from
the download's file of 1,024 devices, which serves both problems of that size,
and solved nothing.
