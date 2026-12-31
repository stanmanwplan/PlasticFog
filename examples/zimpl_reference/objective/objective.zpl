# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# One objective, with a constant term. Zimpl carries the constant as a column
# it adds itself, fixed at 1.

set segments := { <1,2>, <2,3>, <1,3> };
param seg_length[segments] := <1,2> 4, <2,3> 5, <1,3> 7;
var SEG_SELECTED[segments] binary;

minimize route_length:
  sum <i,j> in segments: seg_length[i,j] * SEG_SELECTED[i,j] + 10;

subto rmp_001: sum <i,j> in segments: SEG_SELECTED[i,j] >= 1;
