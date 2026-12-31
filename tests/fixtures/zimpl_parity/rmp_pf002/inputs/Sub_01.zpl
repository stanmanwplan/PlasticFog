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
  forall <sub> in subprob_ids do
    forall <sub,v> in intersects - {<sub,"s">,<sub,"t">} do
      sum<sub,i,v> in dminus_segs(sub,v): PATH_SEGMENTS[sub,i,v] == 
      sum<sub,v,i> in dplus_segs (sub,v): PATH_SEGMENTS[sub,v,i];

subto sub000_004:
  forall <sub> in subprob_ids do
    sum<sub,v1,v2> in dplus_segs(sub,"s"): PATH_SEGMENTS[sub,v1,v2] == 1;

subto sub000_005:
  forall <sub> in subprob_ids do
    sum<sub,v1,v2> in dminus_segs(sub,"t"): PATH_SEGMENTS[sub,v1,v2] == 1;

subto sub000_006:
  forall <sub> in subprob_ids do
    forall <sub,v1,v2> in dynamic_segments do 
      PATH_SEGMENTS[sub,v1,v2] + PATH_SEGMENTS[sub,v2,v1] <= 1;  

#subto sub000_007: sum<sub> in subprob_ids do PATH_LENGTHS[sub]  >= D;

#============================================
#  
#                   BOUNDS
#  
#============================================


