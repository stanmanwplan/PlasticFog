set S := {'p]', 'q'};
set I := {1 .. 3};
param d[I] := read "d.data" as "<1n> 2n" comment "#";
var x[S * I] real >= 0 <= 10;
var y real >= 0;
minimize cost: sum <s,i> in S * I: x[s,i] + 2 * y;
subto need: forall <i> in I do x['p]', i] + y >= d[i];
