# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# bh2 fixture limits-engine -- the ROOT price master over ONE
# slow LP leaf (clp: 800 equality rows x 1600 columns, dense).
#
# Clp prices an LP block only (caps().mip is false), so the slow leaf for the
# clp lane is a dense LP rather than a MIP. Its coefficients come from a
# quadratic hash of the row and column numbers -- no data file, no random()
# (the root and the leaf compile this text separately and must build the same
# rows) -- in [-100, 100], every row an equality whose right-hand side is the
# row sum, so x = 1 is feasible and the bounds [0, 10] keep the LP bounded.
# Measured with the clp binary, presolve off, dual simplex: 3412 iterations,
# about 23 s on this machine.
#
# The root pays for the leaf's columns directly and its one rmp_ row never
# binds: the leaf's pricing problem IS this LP, every round.

set subprob_ids := {read "subprobs.data" as "<1s>"};

set I := {1..800};
set J := {1..1600};

param g[<i,j> in I*J] :=
  (((i * i * 7919 + j * j * 6271 + i * j * 104729 + i * 31 + j * 17) mod 10007) mod 201) - 100;
param c[<j> in J] := (((j * j * 131 + j * 7) mod 1009) mod 97) - 48;
param r[<i> in I] := sum <j> in J: g[i,j];

var X[subprob_ids * J] real >= 0 <= 10;

minimize cost:
  sum <s,j> in subprob_ids * J: c[j] * X[s,j];

#@begin_constraints
subto rmp_001: sum <s,j> in subprob_ids * J: X[s,j] <= 10 * card(J);
#@end_constraints

include "L0_lp.zpl";
