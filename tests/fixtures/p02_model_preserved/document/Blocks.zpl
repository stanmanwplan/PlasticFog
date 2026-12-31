# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# The leaves' block rows, one per leaf and indexed by its service id so that
# the block plan reads the id out of the row's name: north's NORTH_EQ and
# NORTH_RANGE, south's SOUTH_FLOOR.
subto sub000_north_eq: forall <s> in subprob_ids with s == "20048" do x[s] - p[s] == 1;
subto sub000_north_range: forall <s> in subprob_ids with s == "20048" do 1 <= p[s] <= 2;
subto sub000_south_floor: forall <s> in subprob_ids with s == "20038" do x[s] - p[s] >= 0;
