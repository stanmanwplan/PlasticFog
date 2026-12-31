# (c) 2026 PlasticFog Technology Corp.
#
# The plant's per-child block rows in the nested_mixed example: the example's line_option.
# Of the shape of the generator's d3-dwben-cbc-clp level-0 block rows; maintained by hand with the example.
#
# One row per child, indexed by the child service id, so genBlockFile()
# reads that id out of the row name and assigns the row to that child's
# block. Nothing here is named rmp_*, so nothing here lands in block 0.
#
# THE `with card({...}) > 0` GUARD IS NOT DECORATION. A per-service-id
# collection carries every subproblem service id in the DOCUMENT, and an
# unguarded row over a foreign id is Zimpl's error 106 (empty LHS).

subto sub000_001: forall <s> in subprob_ids with card({<s,c> in choices}) > 0 do
  sum <s,c> in choices: P0[s,c] == 1;
