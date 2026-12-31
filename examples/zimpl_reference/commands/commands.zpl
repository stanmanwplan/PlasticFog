# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# do print shows a value while the model is compiled; do check stops the
# compile when its condition is false.

set I := { 1 .. 10 };
set P := { 1 .. 3 };
set PI := P * { 1 .. 2 };

do print I;
do print "Cardinality of I: ", card(I);
do forall <i> in I with i > 8 do print sqrt(i);

do check card(I) == 10;
do forall <p> in P do check sum <p,i> in PI: 1 >= 1;
