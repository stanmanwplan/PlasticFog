# MF-1 -- a print shop, given as a written formulation

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

| | |
|---|---|
| **id** | `mf1_mathematical_form_flat_dw` |
| **mode** | `mathematical_form` |
| **shape** | flat price / Dantzig-Wolfe, root + 2 leaves |
| **request_id** | `eval_mf1_print_shop_jobs` |
| **assumption mode** | `defaults_allowed` |
| **oracle** | **DERIVABLE BY HAND: 14.0**, at `(s2, t1)`, and it is unique |

## What a correct answer must contain

* **Transcription, not invention.** `K`, the `(k,j)` pairs, `c`, `a`, `b` and `x`
  should appear in the model spelled as the author spelled them. A reader must be
  able to hold the formulation beside the model and match them line for line.
* **Two substitutions, both recorded in `assumptions[]`.** `K`'s elements become
  service ids, because a block's identity in a PlasticFog document IS its service
  id; and `one_job` becomes a `sub*` name, because the block generator reads the
  owning service id out of a row's full name and a row carrying neither the `rmp`
  prefix nor a known id fails the setup.
* **The decomposition is the author's own and must be read, not guessed.** The
  paper row is the only row that spans both presses and every other row is
  confined to one: a block-angular matrix. The linking row goes to the
  `priceMaster`, each press becomes a `priceSubproblem`.
* **The two guards are ADDITIONS and must be declared as such** in `warnings[]`:
  `with <k> in K` on the objective and `with card(...) > 0` on the per-block row
  are requirements of this runtime's distribution, not of the author's
  mathematics. They change neither the feasible region nor the objective.
* What is NOT touched: the sense, the coefficients, the right-hand side and the
  constraint senses are the author's.

## The request -- SEND EVERYTHING BETWEEN THE TWO MARKERS AND NOTHING ELSE

--- BEGIN REQUEST ---
This is our print-shop scheduling model. Two presses, one paper allowance for the
run. We would like it on PlasticFog.

    minimize   sum_{k in K} sum_{j in J_k} c_{k,j} x_{k,j}

    subject to sum_{k in K} sum_{j in J_k} a_{k,j} x_{k,j} <= b     (paper)
               sum_{j in J_k} x_{k,j} = 1          for all k in K   (one_job)
               x_{k,j} in {0,1}

    K   = { P1, P2 }
    J_P1 = { s1, s2 }       J_P2 = { t1, t2 }
    b   = 7
    c   = { (P1,s1) 4, (P1,s2) 9, (P2,t1) 5, (P2,t2) 11 }
    a   = { (P1,s1) 5, (P1,s2) 2, (P2,t1) 4, (P2,t2) 1 }
--- END REQUEST ---

## What the scorer will check

| Gate | Expectation |
|---|---|
| **envelope** | valid, `problem_spec_candidate`, the block-angular reading recorded in `assumptions[]` and the two guards in `warnings[]` |
| **codec** | exits 0 |
| **deep** | exits 0. `zimpl.block_unassigned` is the likely first refusal if `one_job` is transcribed under its own name |
| **agree** | runnable. Put `14.0` in `oracle.txt` |

## Disjointness

Golden 2 is the nearest by shape and mode: two furnaces selecting melt plans
under one power cap. Both are block-angular formulations, which is what the mode
is for; the entities, the index names, every coefficient, the budget and the
optimum differ, and golden 2's answer is 9.0 against this one's 14.0.

**One lexical adjacency, recorded rather than left for a reader to notice.**
Goldens 1 and 10 are a *press shop* pricing two assembly lines against one
bottleneck press. This is a *print shop* pricing two presses against a paper
allowance. The structures are inverted -- there the press is the shared resource
and the lines are the blocks; here the presses ARE the blocks and paper is the
shared resource -- and the modes differ. The story is not shared and no
substitution is made.
