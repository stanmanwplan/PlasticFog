# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# Numbers, strings and truth values. Each line prints what the comment says.

set S := { 3, 1, 2 };
set A := { "a", "b", "c" };

do print 2^10, " ", 2**3;                          # 1024 8
do print 7 mod 3, " ", 7 / 2;                      # 1 3.5
do print abs(-3), " ", sgn(-2);                    # 3 -1
do print floor(-1.5), " ", ceil(1.2);              # -2 2
do print round(2.4), " ", round(2.5);              # 2 3
do print 5!;                                       # 120
do print sqrt(16), " ", exp(0), " ", ln(1), " ", log(100);   # 4 1 0 2
do print min(S), " ", max(S), " ", card(S);        # 1 3 3
do print min(4, 2, 9), " ", max(4, 2, 9);          # 2 9
do print min <s> in S: (s * s);                    # 1
do print sum <s> in S: s, " ", prod <s> in S: s;   # 6 6
do print ord(A, 2, 1);                             # b
do print if card(S) > 2 then "big" else "small" end;         # big

do print "m_" + "box";                             # m_box
do print length("m_box"), " ", substr("m_box", 2, 3);        # 5 box

do print 3 < 4 and not (3 == 4);                   # true
do print 3 >= 4 or 3 != 4;                         # true
do print (3 < 4) xor (4 < 5);                      # false
