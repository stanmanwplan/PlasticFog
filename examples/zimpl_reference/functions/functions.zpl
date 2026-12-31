# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# Functions: an expression with a name and arguments.

set K := { 1 .. 10 };

defnumb dist(a, b) := sqrt(a * a + b * b);
defstrg huehott(a) := if a < 0 then "hue" else "hott" end;
defbool wirklich(a, b) := a < b and a >= 10 or b < 5;
defset bigger(i) := { <j> in K with j > i };

do print dist(3, 4);                               # 5
do print huehott(-1), " ", huehott(1);             # hue hott
do print wirklich(10, 11);                         # true
do print wirklich(1, 7);                           # false
do print bigger(8);                                # 9, 10
