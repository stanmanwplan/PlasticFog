# THE LADDER -- RESULTS

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

Corpus seed **20260906**. Written after every config; a re-run replaces that config's row.


| id | depth | shape | engines | kind | outcome | dist_obj | oracle_obj | hand_obj | status | proof | wall_s |
|---|---|---|---|---|---|---|---|---|---|---|---|
| `d2-ben-cbc-clp` | 2 | `resource_directed:benders` | `cbc@resourceMaster@0,clp@resourceSubproblem@1` | solve | **SOLVE-MATCH** | 40.0 | 40.00000000 | 40.0 | optimal | proven | 7 |
| `d2-ben-cbc-highs` | 2 | `resource_directed:benders` | `cbc@resourceMaster@0,highs@resourceSubproblem@1` | solve | **SOLVE-MATCH** | 40.0 | 40.00000000 | 40.0 | optimal | proven | 7 |
| `d2-ben-clp-clp` | 2 | `resource_directed:benders` | `clp@resourceMaster@0,clp@resourceSubproblem@1` | solve | **SOLVE-MATCH** | 41.99999999999786 | 42.00000000 | 42.0 | optimal | proven | 7 |
| `d2-ben-highs-clp` | 2 | `resource_directed:benders` | `clp@resourceSubproblem@1,highs@resourceMaster@0` | solve | **SOLVE-MATCH** | 40.0 | 40.00000000 | 40.0 | optimal | proven | 7 |
| `d2-ben-highs-highs` | 2 | `resource_directed:benders` | `highs@resourceMaster@0,highs@resourceSubproblem@1` | solve | **SOLVE-MATCH** | 42.0 | 42.00000000 | 42.0 | optimal | proven | 7 |
| `d2-dw-leaf-cbc` | 2 | `price_directed:dantzig_wolfe` | `cbc@priceSubproblem@1,dip@priceMaster@0` | solve | **SOLVE-MATCH** | 4.0 | 4.00000000 | 4.0 | optimal | proven | 7 |
| `d2-dw-leaf-clp` | 2 | `price_directed:dantzig_wolfe` | `clp@priceSubproblem@1,dip@priceMaster@0` | refuse | **REFUSE-CORRECT** | - | - | - | - | - | 2 |
| `d2-dw-leaf-highs` | 2 | `price_directed:dantzig_wolfe` | `dip@priceMaster@0,highs@priceSubproblem@1` | solve | **SOLVE-MATCH** | 5.0 | 5.00000000 | 5.0 | optimal | proven | 7 |
| `d2-dw-leaf-symphony` | 2 | `price_directed:dantzig_wolfe` | `dip@priceMaster@0,symphony@priceSubproblem@1` | solve | **SOLVE-MATCH** | 4.0 | 4.00000000 | 4.0 | optimal | proven | 7 |
| `d2-dw-mixed-local` | 2 | `price_directed:dantzig_wolfe` | `dip@priceMaster@0,highs@priceSubproblem@1` | solve | **SOLVE-MATCH** | 5.0 | 5.00000000 | 5.0 | optimal | proven | 7 |
| `d2-dw-wide` | 2 | `price_directed:dantzig_wolfe` | `dip@priceMaster@0,symphony@priceSubproblem@1` | solve | **SOLVE-MATCH** | 10.0 | 10.00000000 | 10.0 | optimal | proven | 7 |
| `d2-ref-binding-mismatch` | 2 | `resource_directed:dantzig_wolfe>resource_directed:benders` | `cbc@resourceMaster@0,clp@resourceSubproblem@1` | refuse | **REFUSE-CORRECT** | - | - | - | - | - | 1 |
| `d2-ref-engrole-cbc-at-pricemaster` | 2 | `price_directed:dantzig_wolfe` | `cbc@priceMaster@0,symphony@priceSubproblem@1` | refuse | **REFUSE-CORRECT** | - | - | - | - | - | 1 |
| `d2-ref-engrole-dip-at-pricesub` | 2 | `price_directed:dantzig_wolfe` | `dip@priceMaster@0,dip@priceSubproblem@1` | refuse | **REFUSE-CORRECT** | - | - | - | - | - | 1 |
| `d2-ref-engrole-symphony-at-resmaster` | 2 | `resource_directed:benders` | `clp@resourceSubproblem@1,symphony@resourceMaster@0` | refuse | **REFUSE-CORRECT** | - | - | - | - | - | 1 |
| `d2-ref-integer-recourse-cbc` | 2 | `resource_directed:benders` | `cbc@resourceMaster@0,cbc@resourceSubproblem@1` | refuse | **REFUSE-CORRECT** | - | - | - | - | - | 1 |
| `d2-ref-lagrangian-note` | 2 | `price_directed:lagrangian` | `dip@priceMaster@0,symphony@priceSubproblem@1` | refuse | **REFUSE-CORRECT** | - | - | - | - | - | 1 |
| `d2-ref-scope-not-master` | 2 | `price_directed:dantzig_wolfe` | `dip@priceMaster@0,symphony@priceSubproblem@1` | refuse | **REFUSE-CORRECT** | - | - | - | - | - | 1 |
| `d2-ref-substitute-on-resource` | 2 | `resource_directed:benders` | `cbc@resourceMaster@0,clp@resourceSubproblem@1` | refuse | **REFUSE-CORRECT** | - | - | - | - | - | 1 |
| `d2-spawn-dw` | 2 | `price_directed:dantzig_wolfe` | `dip@priceMaster@0,symphony@priceSubproblem@1` | probe | **CEILING** | - | - | - | - | - | 1 |
| `d2-state-infeasible` | 2 | `price_directed:dantzig_wolfe` | `dip@priceMaster@0,symphony@priceSubproblem@1` | state | **STATE-CORRECT** | None | - | - | infeasible | none | 7 |
| `d2-state-iterlimit` | 2 | `price_directed:dantzig_wolfe` | `dip@priceMaster@0,symphony@priceSubproblem@1` | state | **STATE-CORRECT** | 8.0 | - | - | iteration_limit | unproven | 6 |
| `d2-state-unbounded` | 2 | `resource_directed:benders` | `clp@resourceMaster@0,clp@resourceSubproblem@1` | state | **STATE-CORRECT** | None | - | - | unknown | none | 7 |
| `ic05_root_branch_pricing_two` | 2 | `?` | `?` | solve | **SOLVE-MATCH** | -14.0 | -14.00000000 | -14.0 | optimal | proven_under_contract (shipped_models) | 7 |
| `ic06_root_branch_pricing_three` | 2 | `?` | `?` | solve | **SOLVE-MATCH** | -23.0 | -23.00000000 | -23.0 | optimal | proven_under_contract (shipped_models) | 8 |
| `ic10_identical_siblings` | 2 | `?` | `?` | solve | **SOLVE-MATCH** | -1.0 | -1.00000000 | -1.0 | optimal | proven | 7 |
| `ic11_integral_control_d2` | 2 | `?` | `?` | solve | **SOLVE-MATCH** | -3.0 | -3.00000000 | -3.0 | optimal | proven | 7 |
| `ic13_leaf_hull_gap` | 2 | `?` | `?` | solve | **SOLVE-MATCH** | -1.0 | -1.00000000 | -1.0 | optimal | proven | 6 |
| `d3-boben-cbc-clp` | 3 | `resource_directed:benders` | `cbc@resourceMaster@0,clp@resourceMaster@1,clp@resourceSubproblem@1,clp@resourceSubproblem@2` | solve | **SOLVE-MATCH** | 3.999999999999999 | - | 4.0 | optimal | proven | 8 |
| `d3-boben-clp-clp` | 3 | `resource_directed:benders` | `clp@resourceMaster@0,clp@resourceMaster@1,clp@resourceSubproblem@1,clp@resourceSubproblem@2` | solve | **SOLVE-MATCH** | 2.499999999999997 | - | 2.5 | optimal | proven | 7 |
| `d3-boben-int` | 3 | `resource_directed:benders` | `clp@resourceMaster@0,clp@resourceMaster@1,clp@resourceSubproblem@1,clp@resourceSubproblem@2` | refuse | **REFUSE-CORRECT** | - | - | - | - | - | 1 |
| `d3-dwben-cbc-clp` | 3 | `price_directed:dantzig_wolfe>resource_directed:benders` | `cbc@resourceMaster@1,clp@resourceSubproblem@2,dip@priceMaster@0,symphony@priceSubproblem@1` | solve | **SOLVE-MATCH** | 6.0 | 6.00000000 | 6.0 | optimal | proven | 8 |
| `d3-dwben-cbc-highs` | 3 | `price_directed:dantzig_wolfe>resource_directed:benders` | `cbc@resourceMaster@1,dip@priceMaster@0,highs@resourceSubproblem@2,symphony@priceSubproblem@1` | solve | **SOLVE-MATCH** | 6.0 | 6.00000000 | 6.0 | optimal | proven | 8 |
| `d3-dwben-clp-highs` | 3 | `price_directed:dantzig_wolfe>resource_directed:benders` | `clp@resourceMaster@1,dip@priceMaster@0,highs@resourceSubproblem@2,symphony@priceSubproblem@1` | solve | **SOLVE-MATCH** | 7.0 | 7.00000000 | 7.0 | optimal | proven | 8 |
| `d3-dwben-highs-highs` | 3 | `price_directed:dantzig_wolfe>resource_directed:benders` | `dip@priceMaster@0,highs@resourceMaster@1,highs@resourceSubproblem@2,symphony@priceSubproblem@1` | solve | **SOLVE-MATCH** | 6.0 | 6.00000000 | 6.0 | optimal | proven | 7 |
| `d3-dwdw-highs` | 3 | `price_directed:dantzig_wolfe` | `dip@priceMaster@0,dip@priceMaster@1,highs@priceSubproblem@1,highs@priceSubproblem@2` | solve | **SOLVE-MATCH** | 6.0 | 6.00000000 | 6.0 | optimal | proven_under_contract (shipped_models) | 8 |
| `d3-dwdw-symphony` | 3 | `price_directed:dantzig_wolfe` | `dip@priceMaster@0,dip@priceMaster@1,symphony@priceSubproblem@1,symphony@priceSubproblem@2` | solve | **SOLVE-MATCH** | 6.0 | 6.00000000 | 6.0 | optimal | proven_under_contract (shipped_models) | 7 |
| `d3-ref-benders-over-benders` | 3 | `resource_directed:benders` | `cbc@resourceMaster@0,cbc@resourceMaster@1,clp@resourceSubproblem@1,clp@resourceSubproblem@2` | refuse | **REFUSE-CORRECT** | - | - | - | - | - | 2 |
| `d3-ref-benders-over-dw` | 3 | `resource_directed:benders>price_directed:dantzig_wolfe` | `cbc@resourceMaster@0,clp@resourceSubproblem@1,dip@priceMaster@1,symphony@priceSubproblem@2` | refuse | **REFUSE-CORRECT** | - | - | - | - | - | 1 |
| `d3-ref-mixed-downward` | 3 | `price_directed:dantzig_wolfe>resource_directed:benders` | `cbc@resourceMaster@1,clp@resourceSubproblem@2,dip@priceMaster@0,dip@priceMaster@1,symphony@priceSubproblem@1,symphony@priceSubproblem@2` | refuse | **REFUSE-CORRECT** | - | - | - | - | - | 1 |
| `d3-ref-recourse-cost` | 3 | `price_directed:dantzig_wolfe>resource_directed:benders` | `cbc@resourceMaster@1,clp@resourceSubproblem@2,dip@priceMaster@0,symphony@priceSubproblem@1` | refuse | **REFUSE-CORRECT** | - | - | - | - | - | 1 |
| `d3-spawn-dwdw` | 3 | `price_directed:dantzig_wolfe` | `dip@priceMaster@0,dip@priceMaster@1,symphony@priceSubproblem@1,symphony@priceSubproblem@2` | probe | **CEILING** | - | - | - | - | - | 1 |
| `d3-state-infeasible-mid` | 3 | `price_directed:dantzig_wolfe` | `dip@priceMaster@0,dip@priceMaster@1,symphony@priceSubproblem@1,symphony@priceSubproblem@2` | state | **STATE-CORRECT** | None | - | - | infeasible | none | 8 |
| `d3-state-iterlimit` | 3 | `price_directed:dantzig_wolfe` | `dip@priceMaster@0,dip@priceMaster@1,symphony@priceSubproblem@1,symphony@priceSubproblem@2` | state | **STATE-CORRECT** | 7.0 | - | - | iteration_limit | unproven | 8 |
| `ic01_x2b_mid` | 3 | `?` | `?` | solve | **SOLVE-MATCH** | 0.0 | - | 0.0 | optimal | proven_under_contract (shipped_models) | 7 |
| `ic01x` | 3 | `?` | `?` | solve | **SOLVE-MATCH** | 0.0 | - | 0.0 | optimal | proven_under_contract (shipped_models) | 7 |
| `ic02_x3b_mid` | 3 | `?` | `?` | solve | **SOLVE-MATCH** | 0.0 | - | 0.0 | optimal | proven_under_contract (shipped_models) | 8 |
| `ic02x` | 3 | `?` | `?` | solve | **SOLVE-MATCH** | 0.0 | - | 0.0 | optimal | proven_under_contract (shipped_models) | 7 |
| `ic03_strict_three_gaps` | 3 | `?` | `?` | solve | **SOLVE-MATCH** | 0.0 | - | 0.0 | optimal | proven_under_contract (shipped_models) | 7 |
| `ic03x` | 3 | `?` | `?` | solve | **SOLVE-MATCH** | 0.0 | - | 0.0 | optimal | proven_under_contract (shipped_models) | 7 |
| `ic07_hidden_projection` | 3 | `?` | `?` | solve | **SOLVE-MATCH** | 0.0 | - | 0.0 | optimal | proven_under_contract (shipped_models) | 7 |
| `ic07n` | 3 | `?` | `?` | solve | **SOLVE-MATCH** | 0.0 | - | 0.0 | optimal | proven_under_contract (shipped_models) | 7 |
| `ic07x` | 3 | `?` | `?` | solve | **SOLVE-MATCH** | 0.0 | - | 0.0 | optimal | proven_under_contract (shipped_models) | 7 |
| `ic09_mid_knapsack` | 3 | `?` | `?` | solve | **SOLVE-MATCH** | -1.0 | - | -1.0 | optimal | proven_under_contract (shipped_models) | 8 |
| `ic09x` | 3 | `?` | `?` | solve | **SOLVE-MATCH** | -1.0 | - | -1.0 | optimal | proven_under_contract (shipped_models) | 7 |
| `ic14_reported_cost_control` | 3 | `?` | `?` | solve | **SOLVE-MATCH** | 1.0 | - | 1.0 | optimal | proven | 7 |
| `ic14x` | 3 | `?` | `?` | solve | **SOLVE-MATCH** | 1.0 | - | 1.0 | optimal | proven | 8 |
| `probe-d3-narrow-bottom` | 3 | `price_directed:dantzig_wolfe` | `dip@priceMaster@0,dip@priceMaster@1,symphony@priceSubproblem@1,symphony@priceSubproblem@2` | solve | **SOLVE-MATCH** | 5.0 | 5.00000000 | 5.0 | optimal | proven | 7 |
| `d4-dwben-cbc-clp` | 4 | `price_directed:dantzig_wolfe>resource_directed:benders` | `cbc@resourceMaster@2,clp@resourceSubproblem@3,dip@priceMaster@0,dip@priceMaster@1,symphony@priceSubproblem@1,symphony@priceSubproblem@2` | solve | **SOLVE-MATCH** | 6.0 | 6.00000000 | 6.0 | optimal | proven | 8 |
| `d4-dwben-highs-highs` | 4 | `price_directed:dantzig_wolfe>resource_directed:benders` | `dip@priceMaster@0,dip@priceMaster@1,highs@resourceMaster@2,highs@resourceSubproblem@3,symphony@priceSubproblem@1,symphony@priceSubproblem@2` | solve | **SOLVE-MATCH** | 5.0 | 5.00000000 | 5.0 | optimal | proven | 9 |
| `d4-dwdw-highs` | 4 | `price_directed:dantzig_wolfe` | `dip@priceMaster@0,dip@priceMaster@1,dip@priceMaster@2,highs@priceSubproblem@1,highs@priceSubproblem@2,highs@priceSubproblem@3` | solve | **SOLVE-MATCH** | 5.0 | 5.00000000 | 5.0 | optimal | proven_under_contract (shipped_models) | 10 |
| `d4-dwdw-mixedleaf` | 4 | `price_directed:dantzig_wolfe` | `dip@priceMaster@0,dip@priceMaster@1,dip@priceMaster@2,highs@priceSubproblem@3,symphony@priceSubproblem@1,symphony@priceSubproblem@2` | solve | **SOLVE-MATCH** | 7.0 | 7.00000000 | 7.0 | optimal | proven_under_contract (shipped_models) | 8 |
| `d4-dwdw-symphony` | 4 | `price_directed:dantzig_wolfe` | `dip@priceMaster@0,dip@priceMaster@1,dip@priceMaster@2,symphony@priceSubproblem@1,symphony@priceSubproblem@2,symphony@priceSubproblem@3` | solve | **SOLVE-MATCH** | 7.0 | 7.00000000 | 7.0 | optimal | proven_under_contract (shipped_models) | 8 |
| `d4-ref-benders-over-dw` | 4 | `resource_directed:benders>price_directed:dantzig_wolfe` | `cbc@resourceMaster@0,clp@resourceSubproblem@1,dip@priceMaster@1,dip@priceMaster@2,symphony@priceSubproblem@2,symphony@priceSubproblem@3` | refuse | **REFUSE-CORRECT** | - | - | - | - | - | 1 |
| `d4-state-iterlimit` | 4 | `price_directed:dantzig_wolfe` | `dip@priceMaster@0,dip@priceMaster@1,dip@priceMaster@2,symphony@priceSubproblem@1,symphony@priceSubproblem@2,symphony@priceSubproblem@3` | state | **STATE-CORRECT** | 5.0000000000050004 | - | - | iteration_limit | unproven | 8 |
| `ic04_strict_three_gaps_d4` | 4 | `?` | `?` | solve | **SOLVE-MATCH** | -1.0 | - | -1.0 | optimal | proven_under_contract (shipped_models) | 8 |
| `ic04x` | 4 | `?` | `?` | solve | **SOLVE-MATCH** | -1.0 | - | -1.0 | optimal | proven_under_contract (shipped_models) | 8 |
| `ic08_hidden_projection_d4` | 4 | `?` | `?` | solve | **SOLVE-MATCH** | 0.0 | - | 0.0 | optimal | proven_under_contract (shipped_models) | 8 |
| `ic08x` | 4 | `?` | `?` | solve | **SOLVE-MATCH** | 0.0 | - | 0.0 | optimal | proven_under_contract (shipped_models) | 7 |
| `ic12_integral_control_d4` | 4 | `?` | `?` | solve | **SOLVE-MATCH** | -1.0 | - | -1.0 | optimal | proven | 7 |
| `ic12x` | 4 | `?` | `?` | solve | **SOLVE-MATCH** | -1.0 | - | -1.0 | optimal | proven | 8 |
| `probe-d4-narrow-bottom` | 4 | `price_directed:dantzig_wolfe` | `dip@priceMaster@0,dip@priceMaster@1,dip@priceMaster@2,symphony@priceSubproblem@1,symphony@priceSubproblem@2,symphony@priceSubproblem@3` | solve | **SOLVE-MATCH** | 5.0 | 5.00000000 | 5.0 | optimal | proven | 8 |
| `d5-dwben-cbc-clp` | 5 | `price_directed:dantzig_wolfe>resource_directed:benders` | `cbc@resourceMaster@3,clp@resourceSubproblem@4,dip@priceMaster@0,dip@priceMaster@1,dip@priceMaster@2,symphony@priceSubproblem@1,symphony@priceSubproblem@2,symphony@priceSubproblem@3` | solve | **SOLVE-MATCH** | 6.0 | 6.00000000 | 6.0 | optimal | proven | 8 |
| `d5-dwben-highs-highs` | 5 | `price_directed:dantzig_wolfe>resource_directed:benders` | `dip@priceMaster@0,dip@priceMaster@1,dip@priceMaster@2,highs@resourceMaster@3,highs@resourceSubproblem@4,symphony@priceSubproblem@1,symphony@priceSubproblem@2,symphony@priceSubproblem@3` | solve | **SOLVE-MATCH** | 6.0 | 6.00000000 | 6.0 | optimal | proven | 8 |
| `d5-dwdw-highs` | 5 | `price_directed:dantzig_wolfe` | `dip@priceMaster@0,dip@priceMaster@1,dip@priceMaster@2,dip@priceMaster@3,highs@priceSubproblem@1,highs@priceSubproblem@2,highs@priceSubproblem@3,highs@priceSubproblem@4` | solve | **SOLVE-MATCH** | 6.0 | 6.00000000 | 6.0 | optimal | proven_under_contract (shipped_models) | 8 |
| `d5-dwdw-mixedleaf` | 5 | `price_directed:dantzig_wolfe` | `dip@priceMaster@0,dip@priceMaster@1,dip@priceMaster@2,dip@priceMaster@3,highs@priceSubproblem@4,symphony@priceSubproblem@1,symphony@priceSubproblem@2,symphony@priceSubproblem@3` | solve | **SOLVE-MATCH** | 7.0 | 7.00000000 | 7.0 | optimal | proven_under_contract (shipped_models) | 8 |
| `d5-dwdw-symphony` | 5 | `price_directed:dantzig_wolfe` | `dip@priceMaster@0,dip@priceMaster@1,dip@priceMaster@2,dip@priceMaster@3,symphony@priceSubproblem@1,symphony@priceSubproblem@2,symphony@priceSubproblem@3,symphony@priceSubproblem@4` | solve | **SOLVE-MATCH** | 6.0 | 6.00000000 | 6.0 | optimal | proven_under_contract (shipped_models) | 9 |
| `d6-dwben-cbc-clp` | 6 | `price_directed:dantzig_wolfe>resource_directed:benders` | `cbc@resourceMaster@4,clp@resourceSubproblem@5,dip@priceMaster@0,dip@priceMaster@1,dip@priceMaster@2,dip@priceMaster@3,symphony@priceSubproblem@1,symphony@priceSubproblem@2,symphony@priceSubproblem@3,symphony@priceSubproblem@4` | solve | **SOLVE-MATCH** | 7.0 | 7.00000000 | 7.0 | optimal | proven | 11 |
| `d6-dwben-highs-highs` | 6 | `price_directed:dantzig_wolfe>resource_directed:benders` | `dip@priceMaster@0,dip@priceMaster@1,dip@priceMaster@2,dip@priceMaster@3,highs@resourceMaster@4,highs@resourceSubproblem@5,symphony@priceSubproblem@1,symphony@priceSubproblem@2,symphony@priceSubproblem@3,symphony@priceSubproblem@4` | solve | **SOLVE-MATCH** | 5.0 | 5.00000000 | 5.0 | optimal | proven | 11 |
| `d6-dwdw-highs` | 6 | `price_directed:dantzig_wolfe` | `dip@priceMaster@0,dip@priceMaster@1,dip@priceMaster@2,dip@priceMaster@3,dip@priceMaster@4,highs@priceSubproblem@1,highs@priceSubproblem@2,highs@priceSubproblem@3,highs@priceSubproblem@4,highs@priceSubproblem@5` | solve | **SOLVE-MATCH** | 7.0 | 7.00000000 | 7.0 | optimal | proven_under_contract (shipped_models) | 9 |
| `d6-dwdw-mixedleaf` | 6 | `price_directed:dantzig_wolfe` | `dip@priceMaster@0,dip@priceMaster@1,dip@priceMaster@2,dip@priceMaster@3,dip@priceMaster@4,highs@priceSubproblem@5,symphony@priceSubproblem@1,symphony@priceSubproblem@2,symphony@priceSubproblem@3,symphony@priceSubproblem@4` | solve | **SOLVE-MATCH** | 7.0 | 7.00000000 | 7.0 | optimal | proven_under_contract (shipped_models) | 8 |
| `d6-dwdw-symphony` | 6 | `price_directed:dantzig_wolfe` | `dip@priceMaster@0,dip@priceMaster@1,dip@priceMaster@2,dip@priceMaster@3,dip@priceMaster@4,symphony@priceSubproblem@1,symphony@priceSubproblem@2,symphony@priceSubproblem@3,symphony@priceSubproblem@4,symphony@priceSubproblem@5` | solve | **SOLVE-MATCH** | 5.0 | 5.00000000 | 5.0 | optimal | proven_under_contract (shipped_models) | 10 |

## Per-depth summary

| depth | SOLVE-MATCH | REFUSE-CORRECT | STATE-CORRECT | WRONG-OBJECTIVE | SOLVE-UNPROVEN | ASSERTER-FAIL | WRONG-REFUSAL | UNEXPECTED-REFUSAL | UNEXPECTED-ACCEPT | WRONG-STATUS | HANG | CRASH | LEAK | CEILING | RUNNER-ERROR | wall_s |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| 2 | 15 | 9 | 3 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 1 | 0 | 136 |
| 3 | 22 | 5 | 2 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 1 | 0 | 185 |
| 4 | 12 | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 106 |
| 5 | 5 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 41 |
| 6 | 5 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 49 |

## Totals

* **SOLVE-MATCH**: 59
* **REFUSE-CORRECT**: 15
* **STATE-CORRECT**: 6
* **CEILING**: 2

* configs run: **82**
* cumulative wall clock: **517 s**

## Words of proof of the solving configurations

* **proven**: 31
* **proven_under_contract (shipped_models)**: 28

## Notes recorded per config

* `d2-dw-leaf-clp` (REFUSE-CORRECT) -- code solver.engine_mip_capability_required present
* `d2-ref-binding-mismatch` (REFUSE-CORRECT) -- code boundary.binding_mismatch present
* `d2-ref-engrole-cbc-at-pricemaster` (REFUSE-CORRECT) -- code solver.engine_role_incompatible present
* `d2-ref-engrole-dip-at-pricesub` (REFUSE-CORRECT) -- code solver.engine_role_incompatible present
* `d2-ref-engrole-symphony-at-resmaster` (REFUSE-CORRECT) -- code solver.engine_role_incompatible present
* `d2-ref-integer-recourse-cbc` (REFUSE-CORRECT) -- code problem.integer_resource_recourse present
* `d2-ref-lagrangian-note` (REFUSE-CORRECT) -- note carried and publish refused
* `d2-ref-scope-not-master` (REFUSE-CORRECT) -- code results.scope_not_master present
* `d2-ref-substitute-on-resource` (REFUSE-CORRECT) -- code boundary.substitute_invalid_for_resource present
* `d2-spawn-dw` (CEILING) -- pf_App refused the document's placements (rc=5): ERROR: node 'n0_root', role 'priceMaster' has a spawn placement: its services are started by a deployment (pf deploy start <app>@<rev>, then pf run through the conductor); pf_App alone, its dry run and pf spec validate resolve only explicit, local and query placements.;ERROR: node 'nb_leaf_a', role 'priceSubproblem' has a spawn placement: its services are started by a deployment (pf deploy start <app>@<rev>, then pf run through the conductor); pf_App alone, its dry run and pf spec validate resolve only explicit, local and query placements.;ERROR: node 'nb_leaf_b', role 'priceSubproblem' has a spawn placement: its services are started by a deployment (pf deploy start <app>@<rev>, then pf run through the conductor); pf_App alone, its dry run and pf spec validate resolve only explicit, local and query placements.;
* `d3-boben-cbc-clp` (SOLVE-MATCH) -- the RUN matches the hand oracle 4.0; the MONOLITH does not (monolith=-)
* `d3-boben-clp-clp` (SOLVE-MATCH) -- the RUN matches the hand oracle 2.5; the MONOLITH does not (monolith=-)
* `d3-boben-int` (REFUSE-CORRECT) -- code zimpl.integer_recourse_column present
* `d3-ref-benders-over-benders` (REFUSE-CORRECT) -- note carried and publish refused
* `d3-ref-benders-over-dw` (REFUSE-CORRECT) -- note carried and publish refused
* `d3-ref-mixed-downward` (REFUSE-CORRECT) -- code topology.mixed_downward_paradigms present
* `d3-ref-recourse-cost` (REFUSE-CORRECT) -- code boundary.recourse_cost_not_supported present
* `d3-spawn-dwdw` (CEILING) -- pf_App refused the document's placements (rc=5): ERROR: node 'n0_root', role 'priceMaster' has a spawn placement: its services are started by a deployment (pf deploy start <app>@<rev>, then pf run through the conductor); pf_App alone, its dry run and pf spec validate resolve only explicit, local and query placements.;ERROR: node 'n1_leaf', role 'priceSubproblem' has a spawn placement: its services are started by a deployment (pf deploy start <app>@<rev>, then pf run through the conductor); pf_App alone, its dry run and pf spec validate resolve only explicit, local and query placements.;ERROR: node 'n1_mid', role 'priceMaster' has a spawn placement: its services are started by a deployment (pf deploy start <app>@<rev>, then pf run through the conductor); pf_App alone, its dry run and pf spec validate resolve only explicit, local and query placements.;
* `ic01_x2b_mid` (SOLVE-MATCH) -- the RUN matches the hand oracle 0.0; the MONOLITH does not (monolith=-)
* `ic01x` (SOLVE-MATCH) -- the RUN matches the hand oracle 0.0; the MONOLITH does not (monolith=-)
* `ic02_x3b_mid` (SOLVE-MATCH) -- the RUN matches the hand oracle 0.0; the MONOLITH does not (monolith=-)
* `ic02x` (SOLVE-MATCH) -- the RUN matches the hand oracle 0.0; the MONOLITH does not (monolith=-)
* `ic03_strict_three_gaps` (SOLVE-MATCH) -- the RUN matches the hand oracle 0.0; the MONOLITH does not (monolith=-)
* `ic03x` (SOLVE-MATCH) -- the RUN matches the hand oracle 0.0; the MONOLITH does not (monolith=-)
* `ic07_hidden_projection` (SOLVE-MATCH) -- the RUN matches the hand oracle 0.0; the MONOLITH does not (monolith=-)
* `ic07n` (SOLVE-MATCH) -- the RUN matches the hand oracle 0.0; the MONOLITH does not (monolith=-)
* `ic07x` (SOLVE-MATCH) -- the RUN matches the hand oracle 0.0; the MONOLITH does not (monolith=-)
* `ic09_mid_knapsack` (SOLVE-MATCH) -- the RUN matches the hand oracle -1.0; the MONOLITH does not (monolith=-)
* `ic09x` (SOLVE-MATCH) -- the RUN matches the hand oracle -1.0; the MONOLITH does not (monolith=-)
* `ic14_reported_cost_control` (SOLVE-MATCH) -- the RUN matches the hand oracle 1.0; the MONOLITH does not (monolith=-)
* `ic14x` (SOLVE-MATCH) -- the RUN matches the hand oracle 1.0; the MONOLITH does not (monolith=-)
* `d4-ref-benders-over-dw` (REFUSE-CORRECT) -- note carried and publish refused
* `ic04_strict_three_gaps_d4` (SOLVE-MATCH) -- the RUN matches the hand oracle -1.0; the MONOLITH does not (monolith=-)
* `ic04x` (SOLVE-MATCH) -- the RUN matches the hand oracle -1.0; the MONOLITH does not (monolith=-)
* `ic08_hidden_projection_d4` (SOLVE-MATCH) -- the RUN matches the hand oracle 0.0; the MONOLITH does not (monolith=-)
* `ic08x` (SOLVE-MATCH) -- the RUN matches the hand oracle 0.0; the MONOLITH does not (monolith=-)
* `ic12_integral_control_d4` (SOLVE-MATCH) -- the RUN matches the hand oracle -1.0; the MONOLITH does not (monolith=-)
* `ic12x` (SOLVE-MATCH) -- the RUN matches the hand oracle -1.0; the MONOLITH does not (monolith=-)

