# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# Reading sets and parameters from data files. Each line prints what the
# comment says.

# Fields 1, 5 and 2 of each line, as a string and two numbers; the first line
# is skipped and two lines are used.
set city_info := { read "city_data.txt" as "<1s,5n,2n>" skip 1 use 2 };
do print city_info;                    # <"San Diego",7,12>, <"Chicago",5,4>

# One string to a line.
set P := { read "nodes.txt" as "<1s>" };

# A parameter: the tuple, then the value. Lines that begin with # are comments.
param cost[P] := read "cost.txt" as "<1s> 2n" comment "#";
do print cost["Chicago"];              # 1200

# Fields may be separated by a colon; the value may be a string.
set Q := { read "data2.txt" as "<3s,1n,2n>" };
param cost2[Q] := read "data2.txt" as "<3s,1n,2n> 4s";
do print cost2["bc",2,3];              # con2

# Only the lines that match a regular expression.
set M := { read "my_data.dat" as "<1s>" match "^[a-c]" };
do print M;                            # a, b, c

# A read followed by members written in the model.
set A := { read "test.txt" as "<2n>", <5>, <6> };
do print A;                            # 8, 7, 5, 6
set VALUES := { <1,2>, <3,4>, <5,6>, <7,8> };
param my_values[VALUES] := read "values.txt" as "<1n,2n> 3n", <1,2> 17, <3,4> 29;
do print my_values[5,6], " ", my_values[1,2];      # 55 17

# One value: the third field of the fifth line.
param n := read "my_data.dat" as "3n" skip 4 use 1;
do print n;                            # 50

# Every value of a file into a set.
set X := { read "stream.txt" as "<n+>" };
do print card(X);                      # 14
