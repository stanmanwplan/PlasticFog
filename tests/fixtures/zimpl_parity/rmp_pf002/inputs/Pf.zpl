#============================================
#  
#                DESCRIPTION
#  
#============================================

# Pf_002.zpl - segment 8-7 contention (rmp_006). Expected 5.33,
#              path lengths 1.48 / 1.18 / 1.49. Unreachable by independent
#              parallel solves; this is the coordination regression test.

# Whle you can't know the dynamic segments in the RMP, 
# you can know the static segments. So, must associate
# the add segments in the suprobs with their static segment.
# Then in the RMP, it is possible to make complicating
# constraints where different vehicles can't go on the
# same static path.

# Later add timing, so that they can't go on the same path
# at the same time, but they can go on the same path at 
# different times.

#============================================
#  
#          INDEX AND SET DIMENSIONS
#  
#============================================

#============================================
#  
#                SERVICE ID's
# 
#============================================

# Read the subproblem service ID's (e.g. "1001", "1002"...) into a set.
set subprob_ids := {read "subprobs.data" as "<1s>"};

#============================================
#  
#                 STATE DATA
#  
#============================================

# Used when finding the minimum path length
param bigM := read "rmp.data" as "1n" use 1 comment "#";

# The number of shortest paths to find
param qty_selected_paths := read "rmp.data" as "1n" skip 1 use 1 comment "#";

# The set of intersection IDs associated with each subproblem service ID. E.g., for each
# vehicle, there is a set of intersections that it may traverse, such as <"1001", "1"> and
# <"1001", "2">.
set intersects := 
  { read "intersections.data" as "<1s,2s>" comment "#" };

# The set of road segements associated with each subproblem service ID. Each road segment
# is defined by two intersection IDs and the associated subproblem service ID. These define
# the road segments that each vehicle may traverse, such as <"1001", "1", "2">.
set road_segments :=
  { read "road_segments.data" as "<1s, 2s, 3s>" comment "#" };

# For all road segments defined in road_segments, this specifies the lengths of those road segments.
# For example: <"1001", "1", "2"> 0.25   There are no units associated with the length values.
param road_segments_lengths [road_segments] :=
  read "road_segments.data" as "<1s, 2s, 3s> 4n" comment "#";

  
param my_sub := read "subprobs.data" as "1s" use 1;

#============================================
#  
#             DECISION VARIABLES
#  
#============================================

# The length of the path for each subprob vehicle
var PATH_LENGTHS[subprob_ids] real;

# Whether or not a path is selected for each subprob vehicle
var PATH_SELECTOR[subprob_ids] binary;

# For creating bounds in the subprobs for global variables
var GLOBAL_LB[subprob_ids] real;
var GLOBAL_UB[subprob_ids] real;

# Dynamic data: Changes each time the solution is run. The vehicle
# is generally located between two intersections, so we remove the segment
# that spans the entire length between the two intersections, and add
# the segments between the vehicle's location and each of the two intersections.
# (This data must be provided by the application prior to running the solve.)

set add_segs := 
  {read "add_rem_segments.data" as "<2s,3s,4s>" match ("@-add") comment "#"};
set rem_segs := 
  {read "add_rem_segments.data" as "<2s,3s,4s>" match ("@-rem") comment "#"};

param add_segs_lengths [<i,j,k> in add_segs] :=
  read "add_rem_segments.data" as "<2s, 3s, 4s> 5n" match ("@-add") comment "#";
param map_segs         [<i,j,k> in add_segs] :=
  read "add_rem_segments.data" as "<2s, 3s, 4s> 6s" match ("@-add") comment "#";

# The set of dynamically constructed segments
set dynamic_segments := road_segments - rem_segs + add_segs;

# The set of selected path segments from among all segments for each subprob vehicle:
var PATH_SEGMENTS[dynamic_segments] binary;

defset dminus_segs(sub,v) := {<sub,i,v> in dynamic_segments};
defset dplus_segs(sub,v)  := {<sub,v,j> in dynamic_segments};

# A comparison variable, used in RMP:
var GB_LEAST real;
#var A binary;
#var B binary;
#var C binary;
#var D binary;
#var E binary;

#============================================
#  
#                 OBJECTIVE
#  
#============================================


minimize vehicle_routes: GB_LEAST + sum<sub> in subprob_ids do PATH_LENGTHS[sub]; # - ((1 - PATH_SELECTOR[sub]) * bigM);

#============================================
#  
#                 CONSTRAINTS
#  
#============================================
#@begin_constraints
subto rmp_001: forall <sub> in subprob_ids do GB_LEAST >= PATH_LENGTHS[sub] - ((1 - PATH_SELECTOR[sub]) * bigM);
subto rmp_002: sum<i>       in subprob_ids do PATH_SELECTOR[i] == qty_selected_paths;
#subto rmp_0030: A == PATH_SEGMENTS["10058","8","7"];
#subto rmp_0031: B == PATH_SEGMENTS["10048","8","7"];
#subto rmp_0032: C == PATH_SEGMENTS["10038","8","7"];
#subto rmp_0033: D == PATH_SEGMENTS["10038","8","75"];
#subto rmp_0034: E == PATH_SEGMENTS["10038","75","7"];
#subto rmp_0035: D >= 1;

#subto rmp_0035: PATH_SEGMENTS["10038","8","75"] >= 1 ;
#subto rmp_003: forall <sub> in subprob_ids do PATH_LENGTHS[sub] - ((1 - PATH_SELECTOR[sub]) * bigM) < D;
subto rmp_004: GB_LEAST >= 0;
subto rmp_005: GB_LEAST <= 100000;
subto rmp_006: sum <sub> in subprob_ids:
  (PATH_SEGMENTS[sub,"8","7"] + PATH_SEGMENTS[sub,"7","8"]) <= 1;
#@end_constraints

#============================================
#  
#                   BOUNDS
#  
#============================================

#============================================
#  
#                 SUBPROBLEMS
#  
#============================================ 
include "Sub_01.zpl";



















