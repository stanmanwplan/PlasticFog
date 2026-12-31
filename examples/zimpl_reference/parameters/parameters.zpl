# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# Parameters are constants: one value, or one for each member of a set.

set A := { 12 .. 30 };
set C := { <1,2,"x">, <6,5,"y">, <3,7,"z"> };

param q := 5;
param u[A] := <13> 17, <17> 29, <23> 14 default 99;
param amin := min(A);                              # 12
param umin := min <a> in A: u[a];                  # 14
param mmax := max <i> in { 1 .. 10 }: (i mod 5);   # 4
param w[C] := <1,2,"x"> 1/2, <6,5,"y"> 2/3;        # no value for <3,7,"z">
param x[<i> in { 1 .. 8 } with i mod 2 == 0] := 3 * i;

do print q, " ", u[13], " ", u[14];                # 5 17 99
do print amin, " ", umin, " ", mmax;               # 12 14 4
do print w[1,2,"x"], " ", x[4];                    # 0.5 12
