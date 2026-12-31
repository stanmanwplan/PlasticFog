# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# The forms of a constraint.

set I := { 1 .. 5 };
var x[I] real >= 0 <= 10;
var y[I] real >= 0 <= 10;
var z[I] integer >= -5 <= 5;

minimize total: sum <i> in I: (x[i] + y[i]);

# One row.
subto rmp_001: sum <i> in I: x[i] >= 7;

# One row for each member of a set.
subto sub000_001: forall <i> in I do x[i] - y[i] <= 3;

# A ranged row: both senses must be the same, and neither may be ==.
subto sub000_002: 2 <= x[1] + y[1] <= 9;

# if within a term: the else part is required, and both parts hold variables.
subto sub000_003: sum <i> in I: if (i mod 2 == 0) then 3 * x[i] else -2 * y[i] end <= 30;

# if within a constraint: two variants of the row. The else part is optional.
subto sub000_004: forall <i> in I do
  if (i mod 2 == 0) then 3 * x[i] >= 4 else -2 * y[i] <= 3 end;

# Rows grouped with and: the group is generated together.
subto sub000_005: forall <i> in I:
  if (i > 3)
    then x[1] + x[2] >= i and x[2] + x[3] >= i
    else y[1] + y[2] <= i + 10
  end;

# The absolute value of a term of bounded integer variables.
subto sub000_006: vabs(sum <i> in I: z[i]) <= 15;
