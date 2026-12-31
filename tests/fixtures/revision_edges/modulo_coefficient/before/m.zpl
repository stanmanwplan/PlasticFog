set I := {1 .. 3};
param a := read "a.data" as "1n" use 1 comment "#";
param d[I] := read "d.data" as "<1n> 2n" comment "#";
var x[I] real >= 0 <= 10;
var y real >= 0;
minimize cost: sum <i> in I: x[i] + 2 * y;
subto need: forall <i> in I do a modulo +5 * x[i] + y >= d[i];
