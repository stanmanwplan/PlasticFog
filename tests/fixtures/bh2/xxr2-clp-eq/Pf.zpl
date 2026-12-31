# XX-R2 -- the HiGHS wrapper fixes a Farkas ray's whole sign by MAGNITUDE (pf_Engine_Highs.cpp:69-82);
# an equality row whose multiplier dominates and is negative flips the certificate.
var y real >= 0 <= 10;
var pf_theta real >= 0;
minimize cell_cost: -1*y + pf_theta;
subto theta_floor: pf_theta >= 0;
