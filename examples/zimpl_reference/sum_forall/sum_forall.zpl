# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# sum and forall, and what a name that is already defined does in an index.

set K := { 1 .. 3 };
param k := 5;
var z[K * { 1 .. 3 }] real >= 0 <= 1;

# k is a parameter with the value 5, so <i,k> matches only the pairs whose
# second part is 5: the sum is 1 + 2 + ... + 10.
do print sum <i,k> in { 1 .. 10 } * { 1 .. 50 } do i;          # 55

# The same sum with a colon for do and a bar for with.
do print sum <i> in { 1 .. 10 } | i mod 2 == 0 : i;            # 30

minimize total: sum <a,b> in K * { 1 .. 3 }: z[a,b];

# One row for each a in K; inside, a is fixed and b runs.
subto sub000_001: forall <a> in K do sum <a,b> in K * { 1 .. 3 } do z[a,b] >= 1;
