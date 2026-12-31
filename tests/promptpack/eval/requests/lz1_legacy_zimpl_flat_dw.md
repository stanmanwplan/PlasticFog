# LZ-1 -- a flat Zimpl model of two glass kilns sharing gas

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

| | |
|---|---|
| **id** | `lz1_legacy_zimpl_flat_dw` |
| **mode** | `legacy_zimpl` |
| **shape** | flat price / Dantzig-Wolfe, root + 2 leaves |
| **request_id** | `eval_lz1_glass_kilns` |
| **assumption mode** | `defaults_allowed` |
| **oracle** | **DERIVABLE BY HAND: 12.0**, at `(slow, fast)`, and it is unique |

## What a correct answer must contain

* **Read the model first: the split is already in it.** `gas_cap` is the only row
  that spans both kilns; `one_cycle` is indexed by kiln alone. That is a
  block-angular matrix, so the decomposition is a READING of the user's model
  rather than a partition invented for the occasion.
* **"Do not rewrite it" is honoured, and the exceptions are ENUMERATED**, one
  line each in `assumptions[]`. There are four and they are all forced:
  1. `KILNS` is read from `subprobs.data` -- the `per_service_id` collection is
     what narrows to one kiln at each kiln's service, and the objective's guard
     depends on that narrowing.
  2. `KILNS * CYCLES` is spelled out as a literal set, because `KILNS` narrows
     per recipient and a parameter indexed over a narrowing set would carry
     values for indices outside its own index set at a child.
  3. `subto gas_cap` becomes `rmp_<nnn>` and moves inside the constraint markers.
  4. `subto one_cycle` becomes `sub<nnn>_<mmm>` and moves to the child template.
* **The row renames are not cosmetic.** A constraint's full name must either
  begin `rmp` or carry the owning service id as a substring, because the block
  generator reads the owning id out of the COMPILED name. `gas_cap` and
  `one_cycle` carry neither.
* **The markers had to be ADDED and their absence was legal.** A flat
  single-solver model needs no `#@begin_constraints`; a decomposed one does.
  Without them the master's whole declaration block is prefaced to each child and
  every variable it declares is declared twice -- `Name "fire" already in use`.
  That belongs in `warnings[]`, not done silently.
* **`authoring_convention`, not `side_declaration`.** Nothing in the runtime
  consumes coupling declarations on a PRICE boundary; a list there reads as a
  contract and is not one.

## The request -- SEND EVERYTHING BETWEEN THE TWO MARKERS AND NOTHING ELSE

--- BEGIN REQUEST ---
This is what we run today: one file, one solver. We want it decomposed so the two
kilns can be planned on their own machines. Do not rewrite it -- we review diffs
against this file.

```zimpl
set KILNS  := { "k_north", "k_south" };
set CYCLES := { "slow", "fast" };

param cycle_cost[KILNS * CYCLES] :=
  <"k_north","slow"> 3.0,
  <"k_north","fast"> 8.0,
  <"k_south","slow"> 5.0,
  <"k_south","fast"> 9.0;

param cycle_gas[KILNS * CYCLES] :=
  <"k_north","slow"> 4,
  <"k_north","fast"> 1,
  <"k_south","slow"> 4,
  <"k_south","fast"> 1;

param gas := 5;

var fire[KILNS * CYCLES] binary;

minimize melt_cost:
  sum <k,c> in KILNS * CYCLES: cycle_cost[k,c] * fire[k,c];

subto gas_cap:
  sum <k,c> in KILNS * CYCLES: cycle_gas[k,c] * fire[k,c] <= gas;

subto one_cycle:
  forall <k> in KILNS: sum <c> in CYCLES: fire[k,c] == 1;
```
--- END REQUEST ---

## What the scorer will check

| Gate | Expectation |
|---|---|
| **envelope** | valid, `problem_spec_candidate`, four enumerated changes in `assumptions[]` and the added markers in `warnings[]` |
| **codec** | exits 0. `zimpl.marker_pairing` and `zimpl.marker_line` are the likely first refusals |
| **deep** | exits 0. `zimpl.block_unassigned`, `zimpl.constraint_region_scope` and `zimpl.compile_failed` `cause=other` (`Name "fire" already in use`) are the three this mode most often fails on |
| **agree** | runnable. Put `12.0` in `oracle.txt` |

## Disjointness

Golden 7 is the only `legacy_zimpl` golden and it is the same shape -- a flat
model the user already runs, converted -- which the mode requires. It shares no
story, no entity, no symbol name and no number: golden 7 is a dispatch model over
two routes with a van fleet answering 14.0; this is a melt-cycle model over two
kilns with a gas cap answering 12.0.
