# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# Tuples and sets.

# Sets of tuples. A set of one-part tuples may leave the brackets out.
set my_set_1 := { <1>, <2>, <3> };
set my_set_2 := { "abc", "def", "ghi" };
set my_set_3 := { <1,2,"x">, <32,11,"y">, <787,12.6,"abc"> };

set A := { "a", "b", "c" };
set B := { 1, 2, 3 };

# Operators.
set D := A cross B;
set E := { 6 to 9 } union B without { 2, 3 };
set F := { 1 to 3 } * { 10 to 11 } * { "A", "B" };
set G := proj(F, <3,1>);
set H := { 1 .. 5 } symdiff { 4 .. 8 };
set N := { 1 .. 10 by 3 };
set DIFF := B \ { 2 };
set DIFF2 := B - { 2 };
do print card(D);                                  # 9
do print DIFF;                                     # 1, 3
do print DIFF2;                                    # 1, 3
do print A inter { "a", "z" };                     # a
do print E;                                        # 6, 7, 8, 9, 1
do print G;                                        # <"A",1> ... <"B",3>
do print H;                                        # 1, 2, 3, 6, 7, 8
do print N;                                        # 1, 4, 7, 10

# Referencing a set: a template names the parts; a value in it selects.
do print sum <a,2> in D: 1;                        # 3

# A set restricted by a condition.
set V := { <a,2> in A * B with a == "a" or a == "b" };
set W := argmin(3) <i,j> in B * B: i + j;
set AMIN := argmin <i> in B: (i - 2) * (i - 2);
set AMAX := argmax <i> in B: i * i;
set AMAX2 := argmax(2) <i> in B: i;
do print V;                                        # <"a",2>, <"b",2>
do print W;                                        # <1,2>, <1,1>, <2,1>
do print AMIN;                                     # 2
do print AMAX;                                     # 3
do print AMAX2;                                    # 2, 3

# Indexed sets: a set for each member of another set.
set I := { 1 .. 3 };
set X[I] := <1> { "a", "b" }, <2> { "c", "e" }, <3> { "f" };
set Y[<i> in I] := { 3 * i };
set Q[] := powerset(I);
set J := indexset(Q);
set S[] := subsets(I, 2);
set T[] := subsets(I, 1, 2);
set K[<i> in I] := if i mod 2 == 0 then { i } else { -i } end;
set U := union <i> in I: X[i];
set IN := inter <j> in J: Q[j];
do print U;                                        # a, b, c, e, f
do print card(J), " ", card(IN);                   # 8 0
do print Y[2];                                     # 6
do print K[3];                                     # -3
