# The fourteen held-out requests

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

Fourteen problems, written the way a user of each mode would write them, held out
from the corpus so that a model answering one has not been shown the answer.
They are the QUESTIONS of the authoring evaluation; the protocol is
[`docs/authoring/evaluation_protocol.md`](../../../../docs/authoring/evaluation_protocol.md)
and the scorer is `tools/authoring_eval/score.sh`.

**NOTHING HERE IS A LANE.** No `ctest` target reads these files, no target is
added for them, and none is needed: the evaluation is run by a HUMAN outside this
repository, because this repository never calls a model. The only test that
touches this directory is the conformance suite's model-call grep, which sweeps
the whole of `tests/promptpack/` and must stay green.

---

## The grid

Five modes; three shapes for the four authoring modes, two for `patch`.

| | `flat_dw` | `flat_benders` | `nested_price` |
|---|---|---|---|
| `natural_language` | **NL-1** bakery, 3 ovens, flour | **NL-2** warehouse shelving, 2 sites | **NL-3** university rooms, 2 departments |
| `mathematical_form` | **MF-1** print shop, 2 presses | **MF-2** wind farm crews, 2 scenarios | **MF-3** container yard, 2 zones |
| `foreign_aml` | **AML-1** textile mill, hinted | **AML-2** ferry charters, hinted | **AML-3** hospital wards, two-level hint |
| `legacy_zimpl` | **LZ-1** glass kilns, gas | **LZ-2** mine trucks, 2 haul cases | **LZ-3** data centre, 2 halls |
| `patch` | **PA-1** bakery flour budget | **PA-2** wind farm crew cost | -- |

The `mixed` shape is deliberately absent. It is one of the four the build
executes, and `promptpack/examples/natural_language/mixed/` is its worked
triple -- but a held-out mixed request would ask a model to produce the shape with
the most conditions attached (a price root, a mid, resource leaves, and a
PURE-FEASIBILITY inner recourse) with no worked example of the request form, and
what it would measure is mostly the recourse-cost rule. That is a follow-up, not
a fifteenth question.

---

## Every request carries a HAND ORACLE

`MANIFEST.tsv` is the table. All fourteen are derivable by hand: every instance
is sized so that a complete enumeration is small -- two or three blocks with two
options each, or a scalar first stage over at most five values -- and **every
optimum is unique**, which is checked rather than assumed. A tied argmin would
make an oracle a weaker check than it looks.

**The oracles were reproduced independently before any request is written.** An
exhaustive enumeration of every instance agreed with every hand derivation, and
PA-1's two oracles -- 11.0 for the supplied reference definition and 14.0 after
the change -- were additionally reproduced from the ASSEMBLED MONOLITH by CBC
2.10.13 and HiGHS 1.15.1 through `tests/tools/monolith_oracle.sh`.

**An oracle is what catches the failure the gates cannot.** `--deep` proves
compile-and-stage; `--agree` proves the decomposition solved the problem the
candidate WROTE. Neither says the candidate wrote the problem the request MEANT.
That is what the number is for.

---

## What is in each file

1. **A header table** -- id, mode, shape, `request_id`, assumption mode, and the
   oracle with its argmin.
2. **"What a correct answer must contain"** -- the shape, the rules that bite,
   and the codes this request most often fails on. **This is the answer key. It
   is never sent to a model.**
3. **"The request"**, between `--- BEGIN REQUEST ---` and `--- END REQUEST ---`.
   **This is the ONLY part that is sent**, after the pack's exact bytes.
4. **"What the scorer will check"** -- the expectation at each gate.
5. **"Disjointness"** -- how this request differs from its nearest golden.

---

## Disjointness from the corpus

The ten goldens' stories are: a press shop over two assembly lines; two furnaces
under a power cap; a head office funding a site's two production lines; a depot
lease then haulage; an AMPL commissioning model; a plant, a line and two robot
cells; a flat Zimpl dispatch model; a reprice of the press shop's west line; four
plating tanks under a rinse-water permit; and the press shop again on a
discovered constellation.

**No request here shares a story or a data set with any of them.** Each file
states its own nearest neighbour and how it differs, and two adjacencies are
recorded explicitly rather than left for a reader to notice:

* **MF-1 is a PRINT shop; goldens 1 and 10 are a PRESS shop.** The word is
  adjacent and the structures are inverted: there the press is the shared
  resource and the lines are the blocks, here the presses ARE the blocks and
  paper is the shared resource. Different mode, different numbers, different
  objective. No substitution is made.
* **AML-2 is `foreign_aml` flat Benders and so is golden 5.** The mode carries
  one worked example and a held-out request for that mode has to be the same kind
  of artifact. They share the shape and nothing else: golden 5 commissions units
  into blocks against a slot cap with a spot-purchase recourse and answers 18.0;
  AML-2 charters vessels against tide-dependent capacity with a buy-in recourse,
  answers 9.0, and has no master row at all.

---

## Two things to read before running these

**Four of the fourteen sit beside a KNOWN LIMIT of this build, and the request
files say which:** the FOUR nested-price requests sit beside
`known_limit_mid_infeasible_mode`. The FIVE flat resource requests over MORE
THAN ONE CHILD -- NL-2, MF-2, AML-2, LZ-2, and PA-2, which patches a Benders
definition -- do not: every child sends its cut and the master's aggregate
decides, so the case where each child's own recourse is within the epigraph
while their SUM exceeds it closes (`known_limit_benders_aggregate_stall` runs to
its oracle, 17.0). **An `agree=no` is read by the lane's own diagnosis** --
`run_document.sh --expect ... --agree` prints it: the run's limit when the
monolith reproduces the oracle and the run does not, the candidate's document
when the monolith does not.

**Three requests carry a `maximize` objective** -- NL-1 (contribution), NL-3
(seats) and AML-1 (contribution). The other eleven minimize. **No fixture, lane
or golden in this tree runs a `maximize` at a price master.** A candidate that
transposes to a minimization and records the transposition has answered well; a
candidate that writes `maximize` has written something this repository has never
run, and `--agree` is the only thing that can speak to it. That is a real result
either way and it belongs in the memo.

---

## See also

* [`docs/authoring/evaluation_protocol.md`](../../../../docs/authoring/evaluation_protocol.md)
  -- how the models are run, the fresh-context rule, the three-repair budget, and
  the layout the scorer expects.
* `tools/authoring_eval/score.sh` and its README -- the scoring.
* [`docs/design/corpus.md`](../../../../docs/design/corpus.md) -- the ten goldens
  these are held out from.
* [`docs/authoring/authoring_guide.md`](../../../../docs/authoring/authoring_guide.md)
  -- what a correct answer is, written for a human.
