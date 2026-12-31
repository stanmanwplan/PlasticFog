# PA-2 -- reprice the wind farm's maintenance crews, against MF-2's answer

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

| | |
|---|---|
| **id** | `pa2_patch_flat_benders` |
| **mode** | `patch` |
| **shape** | patch against a flat resource / Benders definition |
| **request_id** | `eval_pa2_wind_farm_crew_cost` |
| **assumption mode** | `defaults_allowed` |
| **oracle** | **DERIVABLE BY HAND: 12.0**, at three crews, and it is unique. MF-2's own optimum is 16.0 at one crew |

**THIS REQUEST IS CHAINED, and the chaining is deliberate.** Its base is **the
same generator's own deep-valid answer to MF-2** -- not a reference definition
supplied here, and not another generator's answer. Run MF-2 first and submit its
definition. Save the resulting committed snapshot as `base.document.json`, then
paste that snapshot into PA-2. An initial authored revision 0 is committed as 1;
use the snapshot's actual revision when a different revision is already active.

**If that generator never reached a deep-valid MF-2, record PA-2 as BLOCKED for
that generator.** Do not substitute. A patch scored against a document the
generator did not write measures nothing about the generator.

The chaining is what makes PA-2 a different measurement from PA-1: PA-1 asks
whether a model can patch a document it is HANDED, PA-2 asks whether it can patch
a document it WROTE -- including whether it remembers its own pointers.

## What a correct answer must contain

* `response_type` **`patch_candidate`**, a `pf.problem_update.v1`.
* **`baseRevision` is the revision of the committed snapshot it was handed** --
  1 after a first submission whose authored revision was 0.
* **The mode follows the change.** A single scalar cost is moving. If the crew
  cost lives in a data resource's inline bytes, that is one `json_patch`
  `replace` on those bytes plus the metadata pointers that record the instance.
  If the candidate's own MF-2 answer inlined the cost into the model text, the
  patch has to reach into that model's `source.inline` instead -- which is a
  consequence of a choice the candidate made one request earlier, and watching
  that consequence arrive is part of what this request measures.
* **The recorded oracle must be brought in step**, wherever the candidate's own
  MF-2 answer put it. A document whose metadata claims 16.0 while its data says 4
  contradicts itself.
* **`interrupt: auto`**, unless the candidate's own reading says otherwise and it
  says why.
* **`/problem/revision` untouched.**
* **The answer MOVES, and it must be reported in `warnings[]`.** The optimum was
  one crew at 16.0 and becomes three crews at 12.0. A cheaper crew is worth
  buying further down the shortfall curve, which is not obvious from the change
  itself.

## The request -- SEND EVERYTHING BETWEEN THE TWO MARKERS AND NOTHING ELSE

*(the human running the protocol pastes the committed snapshot obtained by
submitting the generator's own deep-valid MF-2 definition, including its actual
problem.revision)*

--- BEGIN REQUEST ---
The wind-farm crew-sizing problem you built for us is submitted and active at
the revision shown in the committed snapshot below.

The contractor came back and crews are 4 for the season now, not 6. Nothing else
changed -- the same weather cases, the same coverage, the same penalty, the same
cap of 4 crews. Change just the crew cost, and keep whatever you recorded about
the expected optimum honest. Do not interrupt the run unless the change makes it
necessary.

<<< PASTE THE COMMITTED MF-2 SNAPSHOT HERE, VERBATIM >>>
--- END REQUEST ---

## What the scorer will check

| Gate | Expectation |
|---|---|
| **envelope** | valid, `response_type` `patch_candidate`, payload a `pf.problem_update.v1`, the moved optimum in `warnings[]` |
| **codec** | the scorer APPLIES the update to `base.document.json` -- the generator's own MF-2 document -- and runs the codec on the applied result, which must exit 0 |
| **deep** | the applied document must exit 0 under `--deep` |
| **agree** | runnable on the applied document. Put `12.0` in `oracle.txt`. **Flat resource over two children is the condition of `F-AG2b2-1`**; classify any `agree=no` against the lane's own diagnosis before recording it |

## Disjointness

Golden 8 is the only `patch` golden and it patches a flat PRICE definition -- a
cost change on one line's shift pattern. This patches a flat RESOURCE definition,
changes a first-stage cost rather than a block cost, and is chained to a document
the generator itself wrote rather than one the corpus supplies. No golden in the
corpus is a patch against a Benders definition.
