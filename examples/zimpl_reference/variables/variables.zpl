# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# The kinds of variable, their bounds, and the two hints an integer variable
# may carry.

set A := { 1 .. 3 };
set C := { <1,2>, <2,5> };
param p[A] := <1> 10, <2> 20, <3> 30;

var x1;                                 # real, from 0 to infinity
var x2 binary;                          # 0 or 1
var x3 integer >= -infinity;            # a free integer
var y[A] real >= 2 <= 18;               # one variable for each member of A
var z[<a,b> in C] integer >= a * 10 <= if b <= 3 then p[b] else infinity end;
var w implicit binary;                  # binary, and the solver need not branch on it
var T[<k> in A] integer >= 1 <= 3 * k priority 50 startval 2 * k;

minimize total: x1 + x2 + x3 + w + sum <a> in A: (y[a] + T[a]) + sum <a,b> in C: z[a,b];

subto rmp_001: x1 + x3 >= 1;
