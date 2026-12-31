set CHOICES := { 1 .. 2 };
param price[CHOICES] := <1> 3, <2> 5;
var pick[CHOICES] real >= 0 <= 1;

minimize total: sum <c> in CHOICES : price[c] * pick[c];

# THE ONE DEFECT: this region is opened and never closed. Z9 -- the codec's
# zimpl.marker_pairing -- refuses the document for it, which is exactly why this
# case is the CONTROL: --deep is never entered, so no zimpl.compile_failed line
# can appear. The order of authority is the codec first, always.
#@begin_constraints
subto rmp_001_budget: sum <c> in CHOICES : pick[c] <= 1;

include "Child.zpl";
