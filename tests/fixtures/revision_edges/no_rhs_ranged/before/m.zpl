set I := {1 .. 3};
param d[I] := read "d.data" as "<1n> 2n" comment "#";
var x[I] real >= 0 <= 10;
var y real >= 0;
minimize cost: sum <i> in I: x[i] + y;
subto rng: forall <i> in I do 0 <= x[i] - y <= d[i];
