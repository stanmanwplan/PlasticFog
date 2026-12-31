# `tools/authoring_eval/` -- scoring a cross-model authoring evaluation

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

One script. It reads a directory of candidate response envelopes that a human
collected by running the prompt pack against one or more models, runs the two
gates over each one, and prints a table and a code histogram.

**IT CONTACTS NO MODEL AND NO NETWORK, and nothing else in this repository does
either.** `tests/promptpack/run_conformance.sh` greps both `promptpack/` and
`tests/promptpack/` for the shapes a model call takes and fails if it finds one.
Cross-model evaluation is a HUMAN activity performed outside this tree; this
script is the part of it that is mechanical.

    tools/authoring_eval/score.sh <candidates_dir> [--agree]
                                  [--pf-app PATH] [--out FILE] [--max-rounds N]

| Flag | What it does |
|---|---|
| `--agree` | after scoring, run `tests/e2e/run_document.sh --agree` on the FIRST deep-valid attempt of each request. **It starts a private constellation**, so it is opt-in and never runs by default |
| `--pf-app PATH` | which `pf_App` to judge with. Defaults to the first of `build-tests/`, `build/`, `app/` |
| `--out FILE` | where `summary.md` goes. Defaults to `<candidates_dir>/summary.md` |
| `--max-rounds N` | the round budget the protocol allowed, used only to label the FAIL column. Default 4 -- one first attempt and three repairs |

## The layout it expects

    <candidates_dir>/<generator>/<mode>/<request>/attempt1.json
                                                  attempt1.report.txt   (optional)
                                                  attempt2.json
                                                  ...
                                                  base.document.json    (patch requests)
                                                  oracle.txt            (optional)

* **`<generator>`** is whatever the human calls the model and its settings. It is
  a directory name and the script never interprets it.
* **`<mode>`** is the prompt-pack mode the pack was built for.
* **`<request>`** is the held-out request id from
  `tests/promptpack/eval/requests/`.
* **`attemptN.json`** is the RAW response envelope, saved verbatim. `N` is the
  round: 1 is the first answer, 2 through 4 are answers to a fed-back report.
* **`attemptN.report.txt`** is the validator report that was fed back to produce
  attempt `N+1`. It is recorded so the run is reconstructible; **this script does
  not read it**, and says so in the summary rather than pretending to.
* **`base.document.json`** is the definition a `patch_candidate` is built
  against. When it is present the payload is APPLIED to it and the APPLIED
  document is what the gates judge -- which is exactly what the corpus's own
  patch golden carries as `applied.document.json`.
* **`oracle.txt`** holds one number, the request's hand oracle. When present it
  becomes `--expect` on the `--agree` run, so the lane prints the runtime-limit
  diagnosis by itself.

## What it scores, per attempt

| Verdict | From |
|---|---|
| **envelope** | a structural check against `promptpack/schemas/response_envelope.schema.json`: the required keys, no additional ones, the `response_type` enum, the payload shape that follows from it, and the `schemaVersion` const |
| **codec** | `pf_App --problem <doc> --source-root <staged> --dry-run` |
| **deep** | the same with `--deep`. Its codes go into the histogram, and a `zimpl.compile_failed` carries its `cause=` token into the bar label |
| **agree** | (`--agree` only) `tests/e2e/run_document.sh --agree` |

Per generator x mode it then reports: N requests, envelope-valid, first-pass
codec-valid, first-pass deep-valid, the mean round number of the first deep-valid
attempt, the FAIL-at-N count, the per-code histogram, and the `agree=yes` count.

## Why the cause token is part of the code

Three of the corpus's eleven adversarials share `zimpl.compile_failed` and two of
those three share the pointer as well. Only the cause token says which of the
reviewer's four classifier branches fired. A histogram keyed on the code alone
would collapse a syntax error, an unresolved include and an unresolved data file
into one bar and lose the only thing that distinguishes them. That is
`EXPECTED.tsv`'s own discipline, applied here.

## What the numbers do NOT say

* **`deep-valid` is compile-and-stage, not solve.**
* **`agree=yes` says the decomposition solved the problem the candidate WROTE.**
  It does not say the candidate wrote the problem the request MEANT. Only the
  hand oracle in the request file says that, and only where one is derivable.
* **A `FAIL at 4` is a fact about this pack, this build and these requests**, not
  a ranking of models.

## As tested

The script was exercised on four fake candidates before any real evaluation was
run, and the four were chosen so that the expected answer was already recorded
somewhere else in the tree:

| Candidate | Source | Expected | Got |
|---|---|---|---|
| `g1_flat_dw` | golden 1's own `envelope.json` | deep-valid | `env=OK codec=valid deep=valid` |
| `g4_flat_benders` | golden 4's own `envelope.json` | deep-valid | `env=OK codec=valid deep=valid` |
| `a06_owner_outside_boundary` | the adversarial, wrapped in an envelope | refused by the CODEC with `coupling.owner_outside_boundary` (`EXPECTED.tsv`) | `codec=refused ... coupling.owner_outside_boundary` |
| `a07_leaf_syntax` | the adversarial, wrapped in an envelope | refused by the DEEP gate with `zimpl.compile_failed` `cause=syntax` (`EXPECTED.tsv`) | `codec=valid deep=refused zimpl.compile_failed(syntax)` |

The patch path was exercised on the corpus's own patch golden -- golden 8's
envelope over golden 1's document as `base.document.json` -- and the applied
document was codec- and deep-valid. `--agree` was exercised on golden 1 with
`oracle.txt` = `11.0` and returned `agree=yes (rc=0)`.

## See also

* [`docs/authoring/evaluation_protocol.md`](../../docs/authoring/evaluation_protocol.md)
  -- how the candidates are produced, which is the half this script does not do.
* `tests/promptpack/eval/requests/` -- the fourteen held-out requests.
* [`docs/authoring/authoring_guide.md`](../../docs/authoring/authoring_guide.md)
  -- what the two gates prove and do not prove.
