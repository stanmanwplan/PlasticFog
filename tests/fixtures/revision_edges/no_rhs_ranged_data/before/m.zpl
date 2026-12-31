set I := {1 .. 3};
param lo[I] := read "lo.data" as "<1n> 2n" comment "#";
param hi[I] := read "hi.data" as "<1n> 2n" comment "#";
var x[I] real >= 0 <= 10;
var y real >= 0;
minimize cost: sum <i> in I: x[i] + 2 * y;
subto rng: forall <i> in I do lo[i] <= x[i] - y <= hi[i];
