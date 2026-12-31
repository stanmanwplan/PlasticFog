# PA-1 -- reprice a bakery's flour budget against a supplied definition

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

| | |
|---|---|
| **id** | `pa1_patch_flat_dw` |
| **mode** | `patch` |
| **shape** | patch against a flat price / Dantzig-Wolfe definition |
| **request_id** | `eval_pa1_bakery_flour_budget` |
| **assumption mode** | `defaults_allowed` |
| **oracle** | **DERIVABLE BY HAND.** The supplied definition's optimum is **11.0**; after the change it is **10.0** if the change were a relaxation, and it is **14.0** as asked, at `(white, rye, white)`. Both are unique |

**THE REFERENCE DEFINITION IS SUPPLIED BY THIS REQUEST**, below, and it is
self-contained: PA-1 does not depend on any other request's answer. Save the
fenced JSON as `base.document.json` beside the attempts so the scorer can apply
the update to it.

**The reference definition was measured, not asserted.** It is deep-valid
(`pf_App --dry-run --deep`, rc=0, no advisory), and both oracles were reproduced
independently from the assembled monolith by CBC 2.10.13 and HiGHS 1.15.1 through
`tests/tools/monolith_oracle.sh`: `11.0` on the definition as supplied and `14.0`
on the same definition with the flour budget at 8.

## What a correct answer must contain

* `response_type` **`patch_candidate`**, a `pf.problem_update.v1`. **Not**
  `problem_spec_candidate`, and not a whole re-emitted definition.
* **`mode: json_patch`.** Specific values at known pointers are being replaced;
  nothing is added and nothing is removed. A `merge_patch` would have to restate
  the surrounding structure of `/problem/metadata` to reach three of its keys,
  and `replace` would send back the whole document to change one number.
* **`baseRevision` is 1** -- the committed revision supplied below.
  An initial authored revision of 0 becomes 1 on first submission. An update
  built against a stale revision is refused before any other rule is consulted.
* **FOUR operations, and the last three are not scope creep.** One replaces the
  data bytes carrying the flour budget. The other three replace
  `expectedObjective`, `handEnumeration` and `whyCoordinationIsRequired`, which
  are a RECORD OF THE INSTANCE: they state what the numbers in this document
  evaluate to, so changing the data and leaving them behind would ship a document
  that contradicts itself. The scope rule is "change what was asked", not "touch
  as few pointers as possible".
* **`interrupt: auto`.** The user said not to disturb the run unless it matters,
  which is exactly what `auto` means. `always` would additionally WAIVE three
  runtime rules the user did not ask to waive; `never` would state that the
  caller has taken responsibility for deciding, which the user did not say.
* **`/problem/revision` is untouched.** A patch may not modify it; the manager
  assigns the next revision exactly once on a successful update.
* **The answer MOVES, and the user must be told**, in `warnings[]`. The optimum
  was `(white, rye, rye)` at 11.0 and becomes `(white, rye, white)` at 14.0.
  They asked for a budget cut and they get a different bake plan as well.

## The request -- SEND EVERYTHING BETWEEN THE TWO MARKERS AND NOTHING ELSE

--- BEGIN REQUEST ---
The problem `pp_bakery_morning` is submitted and active at revision 1. Its
committed definition is below; the initial authored revision 0 became 1 on submission.

The mill short-shipped us. We only get 8 kilos before the second delivery now,
not 10. Change just that, and keep the recorded oracle honest. If it does not
need to interrupt the run, do not.

```json
{
  "schemaVersion": "pf.problem_definition.v1",
  "problem": {
    "id": "pp_bakery_morning",
    "version": "1.0.0",
    "revision": 1,
    "description": "A bakery prices three ovens against one shared morning flour budget. Each oven runs exactly one batch plan; the flour row is the only row that spans more than one oven, so the matrix is block-angular and the decomposition is price-directed.",
    "metadata": {
      "expectedObjective": "11.0",
      "oracle": "Hand-derived by exhaustive enumeration of all eight plan combinations against the 10 kg flour budget. Complete rather than sampled: three ovens with two plans each is eight combinations.",
      "handEnumeration": "(rye,rye,rye): cost 9 but flour 4+5+3=12 > 10, INFEASIBLE. (rye,rye,white): cost 12, flour 10. (rye,white,rye): cost 13, flour 9. (white,rye,rye): cost 11, flour 10. (rye,white,white): cost 16, flour 7. (white,rye,white): cost 14, flour 8. (white,white,rye): cost 15, flour 7. (white,white,white): cost 18, flour 5. Minimum 11.0 at (white,rye,rye), and it is UNIQUE -- 11 < 12 < 13.",
      "whyCoordinationIsRequired": "Each oven's own cheapest plan consumes more of the single flour budget than the three can afford together: the uncoordinated sum of the per-oven minima is 3+2+4=9, strictly BETTER than the true optimum of 11.0 and unreachable. A run that failed to coordinate could not land on 11.0 by accident.",
      "whyEverythingIsInline": "Both models and all three data resources are carried inline, so this document is the whole artifact and needs no source root."
    }
  },
  "resources": {
    "models": {
      "bakery_master": {
        "language": "zimpl",
        "source": {
          "inline": "# THE BAKERY MASTER -- the root of a price-directed decomposition over three\n# ovens that contend for one morning flour budget.  Oracle 11.0.\n#\n# This model is carried INLINE in the document, so the graph builder names its\n# compile unit Pf.zpl.  Nothing on disk is needed to run it.\n\n# THE SERVICE IDS of this master's own children, read from the per_service_id\n# collection rather than spelled in the text.\nset subprob_ids := {read \"subprobs.data\" as \"<1s>\"};\n\n# THE SHARED RESOURCE: kilograms of flour available before the morning delivery.\nparam flour := read \"rmp.data\" as \"1n\" use 1 comment \"#\";\n\n# Each oven's batch plans, with the cost the bakery pays and the flour the plan\n# consumes.  The original-cost arithmetic lives at the parent and is never sent\n# down: a child receives folded reduced costs and nothing else.\nset plans := {read \"plans.data\" as \"<1s,2s>\" comment \"#\"};\n\nparam plan_cost [plans] := read \"plans.data\" as \"<1s,2s> 3n\" comment \"#\";\nparam plan_flour[plans] := read \"plans.data\" as \"<1s,2s> 4n\" comment \"#\";\n\n# THE INTERFACE COLUMNS.  The full names BAKE$<oven>$<plan> are the contract\n# between the bakery and each oven.\nvar BAKE[plans] binary;\n\n# THE `with <s> in subprob_ids` GUARD IS A DISTRIBUTION REQUIREMENT, NOT A\n# FILTER.  The objective travels into every child's model as part of the stub,\n# and Zimpl keeps a column carrying a non-zero objective coefficient even when\n# no row of that child mentions it.\nminimize morning_cost:\n  sum <s,p> in plans with <s> in subprob_ids do (plan_cost[s,p] * BAKE[s,p]);\n\n#@begin_constraints\n# THE ONE COUPLING ROW, and it is the master's alone.\nsubto rmp_001:\n  sum <s,p> in plans: (plan_flour[s,p] * BAKE[s,p]) <= flour;\n#@end_constraints\n\n# THE INCLUDE NAMES THE CHILD MODEL'S ID: an inline child model is staged into\n# this master's compile as \"<modelId>.zpl\".\ninclude \"oven_batch.zpl\";\n"
        },
        "metadata": {
          "note": "INLINE, so the graph builder names this compile unit Pf.zpl."
        }
      },
      "oven_batch": {
        "language": "zimpl",
        "source": {
          "inline": "# THE PER-OVEN BLOCK ROWS for the bakery, carried INLINE and included by the\n# master as \"oven_batch.zpl\" -- this model's own key in resources.models.\n#\n# Nothing here is named rmp_*, so nothing here lands in block 0.  Every row is\n# indexed by the oven's service id, so the block generator reads that id out of\n# the row name and assigns the row to that oven's block.\n#\n# THE `with card(...) > 0` GUARD IS REQUIRED, NOT DECORATION: subprobs.data is\n# replaced by every subproblem service id in the WHOLE document, so an id with\n# no plans at this level would compile to a sum over an empty set and Zimpl\n# would refuse the model with\n#\n#   *** Error 106: Empty LHS, constraint trivially violated\n\nsubto sub000_001: forall <s> in subprob_ids with card({<s,p> in plans}) > 0 do\n  sum <s,p> in plans: BAKE[s,p] == 1;\n"
        },
        "metadata": {
          "note": "INLINE, so this template is staged into the master's compile as oven_batch.zpl, which is the name the master's include uses."
        }
      }
    },
    "data": {
      "subprobs": {
        "format": "zimpl_data",
        "distribution": "per_service_id",
        "source": {
          "inline": "10058\n10048\n10038\n"
        },
        "metadata": {
          "note": "The service-id collection. Its authored bytes are DISCARDED and replaced by every subproblem service id in the whole document."
        }
      },
      "rmp": {
        "format": "zimpl_data",
        "distribution": "all_nodes",
        "source": {
          "inline": "# kilograms of flour available before the morning delivery\n10\n"
        },
        "metadata": {
          "note": "The shared flour budget, 10 kg."
        }
      },
      "plans": {
        "format": "zimpl_data",
        "distribution": "all_nodes",
        "source": {
          "inline": "# oven_id  plan   bakery_cost  flour_kg\n#\n# Each oven runs EXACTLY ONE plan.  The cheap plan of each oven uses more flour\n# than the three ovens can have together, so the three cheap plans cannot all be\n# run -- which is what forces coordination rather than three independent solves.\n10058      rye    3.0          4\n10058      white  5.0          2\n10048      rye    2.0          5\n10048      white  6.0          2\n10038      rye    4.0          3\n10038      white  7.0          1\n"
        },
        "metadata": {
          "note": "The bakery's original-cost data. Reaches every service under all_nodes."
        }
      }
    }
  },
  "topology": {
    "rootNodeId": "bakery",
    "nodes": {
      "bakery": {
        "role": "master",
        "level": 0,
        "services": {
          "priceMaster": {
            "modelRef": "bakery_master",
            "solver": {
              "kind": "cpu",
              "engine": "dip",
              "options": {}
            },
            "placement": {
              "explicit": {
                "serviceIds": [
                  1038
                ]
              }
            },
            "dataRefs": [],
            "metadata": {
              "note": "dip is the only engine the snapshot lists for priceMaster. A master needs no dataRefs: the distribution collects every data module attached to its CHILDREN."
            }
          }
        },
        "metadata": {}
      },
      "oven_one": {
        "role": "subproblem",
        "level": 1,
        "services": {
          "priceSubproblem": {
            "modelRef": "oven_batch",
            "solver": {
              "kind": "cpu",
              "engine": "symphony",
              "options": {}
            },
            "placement": {
              "explicit": {
                "serviceIds": [
                  10058
                ]
              }
            },
            "dataRefs": [
              "subprobs",
              "rmp",
              "plans"
            ],
            "metadata": {
              "note": "symphony is the role default for priceSubproblem, stated explicitly."
            }
          }
        },
        "metadata": {}
      },
      "oven_two": {
        "role": "subproblem",
        "level": 1,
        "services": {
          "priceSubproblem": {
            "modelRef": "oven_batch",
            "solver": {
              "kind": "cpu",
              "engine": "symphony",
              "options": {}
            },
            "placement": {
              "explicit": {
                "serviceIds": [
                  10048
                ]
              }
            },
            "dataRefs": [
              "subprobs",
              "rmp",
              "plans"
            ],
            "metadata": {}
          }
        },
        "metadata": {}
      },
      "oven_three": {
        "role": "subproblem",
        "level": 1,
        "services": {
          "priceSubproblem": {
            "modelRef": "oven_batch",
            "solver": {
              "kind": "cpu",
              "engine": "symphony",
              "options": {}
            },
            "placement": {
              "explicit": {
                "serviceIds": [
                  10038
                ]
              }
            },
            "dataRefs": [
              "subprobs",
              "rmp",
              "plans"
            ],
            "metadata": {}
          }
        },
        "metadata": {}
      }
    },
    "boundaries": {
      "bakery_to_oven_one": {
        "parentNodeId": "bakery",
        "childNodeId": "oven_one",
        "paradigm": "price_directed",
        "binding": "dantzig_wolfe",
        "coupling": {
          "mode": "authoring_convention",
          "declarations": []
        },
        "options": {},
        "metadata": {
          "note": "authoring_convention: the interface is the BAKE$<oven>$<plan> full-name contract the models already encode."
        }
      },
      "bakery_to_oven_two": {
        "parentNodeId": "bakery",
        "childNodeId": "oven_two",
        "paradigm": "price_directed",
        "binding": "dantzig_wolfe",
        "coupling": {
          "mode": "authoring_convention",
          "declarations": []
        },
        "options": {},
        "metadata": {}
      },
      "bakery_to_oven_three": {
        "parentNodeId": "bakery",
        "childNodeId": "oven_three",
        "paradigm": "price_directed",
        "binding": "dantzig_wolfe",
        "coupling": {
          "mode": "authoring_convention",
          "declarations": []
        },
        "options": {},
        "metadata": {}
      }
    }
  },
  "execution": {
    "maxIterations": 0,
    "timeLimitSeconds": 0.0,
    "convergenceTolerance": 1e-06,
    "innerSolvePolicy": "converged",
    "results": {
      "return": "overall",
      "output": "results.json",
      "waitSeconds": 900,
      "variableFilter": [],
      "interimProgress": false,
      "returnScopes": [
        "overall"
      ]
    },
    "metadata": {}
  }
}
```
--- END REQUEST ---

## What the scorer will check

| Gate | Expectation |
|---|---|
| **envelope** | valid, `response_type` `patch_candidate`, payload a `pf.problem_update.v1`, the moved optimum in `warnings[]` |
| **codec** | the scorer APPLIES the update to `base.document.json` and runs the codec on the APPLIED document, which must exit 0. An update whose pointers do not resolve fails to apply and is recorded as such |
| **deep** | the applied document must exit 0 under `--deep` |
| **agree** | runnable on the applied document. Put `14.0` in `oracle.txt` |

## Disjointness

Golden 8 is the only `patch` golden and it reprices one pattern of the press
shop's west line from 9.0 to 7.0 -- a cost change that RELAXES nothing and moves
the optimum from 11.0 to 10.0. This changes a shared RESOURCE BUDGET rather than
a cost coefficient, tightens rather than loosens it, and does so against a
three-leaf bakery that appears nowhere in the corpus. The operation SHAPE is the
same, which the mode requires; nothing else is.
