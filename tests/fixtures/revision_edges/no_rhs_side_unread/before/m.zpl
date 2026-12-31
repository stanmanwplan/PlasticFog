set I := {1 .. 3};
set J := {1 .. 4};
param d[J] := read "d.data" as "<1n> 2n" comment "#";
var x[I] real >= 0 <= 10;
var y real >= 0;
minimize cost: sum <i> in I: x[i] + y;
subto bal: forall <i> in I do x[i] - y == d[i];
