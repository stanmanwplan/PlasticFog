# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# THE P02 ORIGINAL (../original.mps), WRITTEN AS A PRICE DOCUMENT. The root
# owns root_p (here rp), z, held, unused and the three linking rows; the north
# leaf (service 20048) owns north_x and north_p, the south leaf (20038)
# south_x and south_p, each as its entry of x and p. The objective carries the
# original's constant 7. Two of the original's shapes have no Zimpl form --
# the empty row EMPTY_OK and the free row FREE_ROW -- and are declared in
# ../document/map.json as the reconstruction they need.
set subprob_ids := {read "subprobs.data" as "<1s>"};
# every leaf's numbers, over both leaves: a leaf's own compile reads only its own id into subprob_ids
set leaves := {"20048", "20038"};
param xcost[leaves] := <"20048"> 2, <"20038"> 3;
param demand_weight[leaves] := <"20048"> 1, <"20038"> 2;
param balance[leaves] := <"20048"> -1, <"20038"> 1;
param plo[leaves] := <"20048"> 0, <"20038"> 1;
param phi[leaves] := <"20048"> 3, <"20038"> 1;
var rp real >= 0 <= 4;
var x[subprob_ids] integer >= 0 <= 3;
var p[<s> in subprob_ids] real >= plo[s] <= phi[s];
var z real >= -infinity <= infinity;
var held real >= 2 <= 2;
var unused real >= -infinity <= infinity;
minimize cost: rp + (sum <s> in subprob_ids: xcost[s] * x[s]) + 7;
#@begin_constraints
subto rmp_demand: sum <s> in subprob_ids: demand_weight[s] * x[s] >= 5;
subto rmp_z_balance: z + sum <s> in subprob_ids: balance[s] * x[s] == 0;
subto rmp_total_load: sum <s> in subprob_ids: x[s] <= 4;
#@end_constraints
include "Blocks.zpl";
