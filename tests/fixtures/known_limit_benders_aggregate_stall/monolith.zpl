# Golden 4 (natural_language/flat_benders) assembled MONOLITHICALLY.
#
# Assembly rule: the master's Zimpl, plus each resource child's constraints and
# objective merged in, with pf_theta DROPPED and each child's linking columns
# renamed to the master's spellings through that boundary's side_declaration:
#
#   lease_to_north:  north_base <-> cap_base,  north_extra <-> cap_extra
#   lease_to_south:  south_base <-> cap_base,  south_extra <-> cap_extra
#
# The two children share the child-side spelling cap_base/cap_extra, so the
# rename is per boundary and the monolith carries four distinct columns.

var north_base binary;
var north_extra binary;
var south_base binary;
var south_extra binary;

var haul_north real >= 0;
var haul_south real >= 0;

minimize total:
  2 * north_base + 3 * north_extra + 2 * south_base + 3 * south_extra
  + 4 * haul_north
  + 5 * haul_south;

# the master's own coupling row (pf_theta >= 0 is dropped with pf_theta)
subto rmp_001: north_extra + south_extra <= 1;

# north_haulage, cap_base -> north_base, cap_extra -> north_extra
subto n_day:   haul_north + 3 * north_base  >= 3;
subto n_peak:  haul_north + 3 * north_extra >= 3;
subto n_fleet: haul_north <= 5;

# south_haulage, cap_base -> south_base, cap_extra -> south_extra
subto s_day:   haul_south + 2 * south_base  >= 2;
subto s_peak:  haul_south + 3 * south_extra >= 3;
subto s_fleet: haul_south <= 4;
