#============================================
#  
#                DESCRIPTION
#  
#============================================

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

#============================================
#  
#             DECISION VARIABLES
#  
#============================================

# The length of the path for each subprob vehicle
var PATH_LENGTHS[subprob_ids] real;

# Whether or not a path is selected for each subprob vehicle
var PATH_SELECTOR[subprob_ids] binary;

# A comparison variable, used in RMP:
var C real;

#============================================
#  
#                 OBJECTIVE
#  
#============================================

# Don't necessarily do all of the following in strict sequential order.
# Jump around and work on all pieces at once. Do the low hanging fruit 
# everywhere so that the entire project can be understood and completed
# more quickly.

# 1. The RMP requires that individual subs can't overlap on some segments.
#    Just ignore s and t segments. Linking constraints apply to other segments.
#    So, use road_segments in the RMP to create the linking constraints.
#    Then at the subprobs, use the same indexes into dynamic_segments to set the
#    selected segments globally in PATH_SELECTOR.

# 2. Look in DecompAlgo to determine how the arguments to DecompoApp::solveRelaxed() 
#    are used. Do a hard replicate of that in pf_DecompApp::solveRelaxed();

# 3. Get SYMPHONY running on sys76. Solve the subprobs there, and obtain the same 
#    results. This requires understanding how the red costs work, etc. Find a method 
#    for determining the actual subprob C vals, given the larger set of C vals in
#    the more generic Zimpl formulation of a subprob.

#    Identify Subprob C Vals
#      a. Pf.tbl determines each var for each service ID. Include this info in the prices message. Same order as RedCosts?
#      b. Sub.tbl has the same vars for it's service ID.
#      c. Sub.mps objectiv corresponds to actual array, and references the same vars. Locate position in the array.

# 4. Get the subprob services to run on Pi's. 

# 5. Get LiDAR on vehicle to produce values. Get the WiFi connections to work, and the
#    constrained mobility approach to work.

# 6. Create a decent MILP to demo cars approaching an intersection.

# 7. Get a simplified UE4 app to move vehicles straight through an interaction, 
#    in both directions.

# 8. Polish demo and finish doc.



minimize vehicle_routes: C + PATH_LENGTHS["1002"];
  #+ PATH_LENGTHS["1001"] 
  #+ PATH_LENGTHS["1002"] 
  #+ PATH_LENGTHS["1003"] 
  #+ PATH_LENGTHS["1004"] 
  #+ PATH_LENGTHS["1005"] 
  #;

#============================================
#  
#                 CONSTRAINTS
#  
#============================================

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



















#============================================
#  
#                DESCRIPTION
#  
#============================================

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

#============================================
#  
#                 STATE DATA
#  
#============================================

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

#============================================
#  
#             DECISION VARIABLES
#  
#============================================

#============================================
#  
#                 CONSTRAINTS
#  
#============================================

subto sub000_001: forall <sub> in subprob_ids do PATH_LENGTHS[sub] >= 0;

subto sub000_002: forall <sub> in subprob_ids  do PATH_LENGTHS[sub] ==
  (sum<sub,i1,i2> in (road_segments - rem_segs): (road_segments_lengths[sub,i1,i2] * PATH_SEGMENTS[sub,i1,i2])) + 
  (sum<sub,i1,i2> in  add_segs:                  (add_segs_lengths     [sub,i1,i2] * PATH_SEGMENTS[sub,i1,i2]));

subto sub000_003:
  forall <sub> in subprob_ids  do
    forall <sub,v> in intersects - {<sub,"s">,<sub,"t">}  do
      sum<sub,i,v> in dminus_segs(sub,v): PATH_SEGMENTS[sub,i,v] == 
      sum<sub,v,i> in dplus_segs (sub,v): PATH_SEGMENTS[sub,v,i];

subto sub000_004:
  forall <sub> in subprob_ids  do
    sum<sub,v1,v2> in dplus_segs(sub,"s"): PATH_SEGMENTS[sub,v1,v2] == 1;

subto sub000_005:
  forall <sub> in subprob_ids  do
    sum<sub,v1,v2> in dminus_segs(sub,"t"): PATH_SEGMENTS[sub,v1,v2] == 1;

subto sub000_006:
  forall <sub> in subprob_ids  do
    forall <sub,v1,v2> in dynamic_segments do 
      PATH_SEGMENTS[sub,v1,v2] + PATH_SEGMENTS[sub,v2,v1] <= 1;
    

#============================================
#  
#                   BOUNDS
#  
#============================================


