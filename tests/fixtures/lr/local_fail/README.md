# `lr/local_fail` -- what happens when a LOCAL block fails

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

## What it is

A PAIR of documents that differ in exactly one field, over one instance whose
block `10058` has no feasible point:

| document | `child_a` (block/service 10058) | `child_b` |
|---|---|---|
| `local_infeasible.problem.json` | `placement.local` -- priced IN the master's process | explicit `10048` |
| `remote_infeasible.problem.json` | `placement.explicit` -- a subproblem service | explicit `10048` |

Everything else -- the models, the three data files, the boundaries, the
execution block, `child_b` -- is identical between them. That is the whole
design: the pair is a controlled test whose single variable is LOCALITY,
so any difference in what the framework does about the failure is attributable
to locality and to nothing else.

These are `lr/local_leaf`'s documents with ONE line of the child model changed.

## The one-line infeasibility

A child's staged unit is the parent's stub with `subprobs.data` **narrowed to
that child's own id** -- which is the only honest asymmetry between what the
master compiles and what a child compiles. So `card(subprob_ids)` is the lever:

```
subto sub000_001: forall <s> in subprob_ids with card({<s,c> in choices}) > 0 do
  sum <s,c> in choices: PICK[s,c] ==
    if card(subprob_ids) == 1 and s == "10058" then 3 else 1 end;
```

* at the **master**, `card = 2`, so the row is `== 1` -- byte for byte the row
  `lr/local_leaf` compiles today;
* at **child 10058**, `card = 1`, so the row is `== 3`, which two binaries
  cannot satisfy: **infeasible**;
* at **child 10048**, `s` is not `10058`, so the row is `== 1` -- untouched.

Three consequences the test needs. DIP's local copy of block 10058 is the
MASTER's copy, so **Substitute still has a surrogate to price from** and the
substitute arm is a real arm rather than a second failure. Block 10048 answers
normally, so the run fails for one reason in one place. And the infeasibility
belongs to the CHILD's model alone -- which is exactly the fault a local block
and a remote block have to report identically.

## How to run them

The two REMOTE arms are engine lanes, registered in ctest as
`pf_e2e_lr-remote-abort` and `pf_e2e_lr-remote-substitute`, listed in
`tests/tools/proof/engine_lanes.txt`, and captured by the proof tools with the
other engine lanes:

```
tests/e2e/run_engines.sh --lane lr-remote-abort        # exit 9, error, one serviceErrors entry naming 10058
tests/e2e/run_engines.sh --lane lr-remote-substitute   # exit 0, optimal 8.0, pricing mixed, one substituted block
```

Each lane calls `tests/e2e/run_document.sh` on `remote_infeasible.problem.json`
with `--source-root tests/fixtures/lr/local_fail --keep --timeout 180` and the
engine lanes' domain and port -- the document is all-inline, which
`run_engines.sh`'s own constellation helper cannot stage -- under the same
environment as the hand invocation below, and asserts the envelope with
`tests/e2e/assert_lr_remote_abort.sh` / `assert_lr_remote_substitute.sh`.
Neither arm fails the lane: the app's exit is data, and a lane is green when
the envelope is the one its arm must produce.

The two LOCAL arms are not lanes and are not in `tests/tools/lanes.txt`. They
are driven by hand, and the POLICY is delivered the way every other policy run
in this tree delivers it -- through the environment, which `run_document.sh`
inherits into every service it launches:

```
# the ABORT arm
PF_SUBPROB_POLICY_10058=abort PF_SUBPROB_REPLY_TIMEOUT_SECONDS=15 \
  tests/e2e/run_document.sh --problem tests/fixtures/lr/local_fail/local_infeasible.problem.json \
      --source-root tests/fixtures/lr/local_fail --keep --timeout 180

# the SUBSTITUTE arm (the default policy: set nothing)
PF_SUBPROB_REPLY_TIMEOUT_SECONDS=15 \
  tests/e2e/run_document.sh --problem tests/fixtures/lr/local_fail/local_infeasible.problem.json \
      --source-root tests/fixtures/lr/local_fail --keep --timeout 180
```

and the same two lines with `remote_infeasible.problem.json` run the remote
arms by hand.

`run_document.sh` will report `FAIL` on every arm, and that is correct: its
assertions expect `Optimal`, `pricing = distributed` and every leaf answering,
which is what a document that does not fail looks like. **What is being read
here is the ENVELOPE**, in `<workdir>/app/results.json`, not the runner's
verdict. The two lanes keep that verdict in their workdir's `document.log` and
judge the envelope instead.

`PF_SUBPROB_REPLY_TIMEOUT_SECONDS` is set for BOTH arms so the pair stays
symmetric. It decides nothing in either: the local arm has no wait to
bound, and the remote leaf REPORTS its failure well inside the deadline. It is
kept so that a regression back to silence costs 15 seconds rather than the
default 600.

## What the pair measured

The four hand runs at `0655c36` -- local abort, remote abort, local substitute,
remote substitute -- and the two remote lanes' own runs, which agree with the
remote hand runs on every field the lanes assert.

**Under `abort`** -- the same policy decision, reached from the same one
resolver, on the same block:

| | local | remote |
|---|---|---|
| envelope `status` | `error` | `error` |
| app exit | 9 (service failure) | 9 (service failure) |
| `serviceErrors` | one entry | one entry |
| `serviceErrors[0].code` | `solver.invalid_result` | `solver.invalid_result` |
| `serviceErrors[0].scope` | `subproblem:10058` | `subproblem:10058` |
| `serviceErrors[0].originServiceId` | `10058` | `10058` |
| policy in the detail | `policy=abort; source=env:PF_SUBPROB_POLICY_10058` | same |
| `degradedBlocks[0].reason` | `local_infeasible` | `reported_failure` |
| time to the decision (`waited_ms` in the detail) | 1 ms | 2 ms |

**Under `substitute`** (the default) -- the same resolution, the same mechanism,
the same skip, and the campaign converges either way:

| | local | remote |
|---|---|---|
| envelope `status` | `optimal` | `optimal` |
| app exit | 0 | 0 |
| `objectiveValue` | `7.999999999999999` | `8.0` |
| `provenance.pricing` | `mixed` | `mixed` |
| `substitutedBlocks[0].subproblemServiceId` | `10058` | `10058` |
| `substitutedBlocks[0].mechanism` | `dip_cbc_fallback` | `dip_cbc_fallback` |
| `substitutedBlocks[0].policy` | `substitute` | `substitute` |
| `substitutedBlocks[0].firstRound` | `1` | `1` |
| `substitutedBlocks[0].roundsSkipped` | `2` | `2` |
| `substitutedBlocks[0].cause` | `reported_failure` | `reported_failure` |
| `degradedBlocks[0].reason` | `local_infeasible` | `reported_failure` |
| time to the decision (round 1's `no_solution` record) | 1 ms | 2 ms |

### The failure reaches the master, and the one field that differs

Without the leaf's failure report (measured before it existed), the remote arm reached its decision by
SILENCE: the leaf proved its model infeasible and emitted `solver.failed` on its
own stream, nothing on the pricing path turned that into an outcome the round
could see, and the master waited out its whole 15-second reply deadline and
recorded `transport.timeout` / `reply_timeout` (17 s to the decision). Here
the leaf's failure REACHES the master: the remote arm records
`cause=reported_failure` and `solver.invalid_result` exactly as the local arm
does, in milliseconds, and the remote detail carries the child's own words
(`child reported solver.invalid_result; the local subproblem solve failed`)
where the local one carries the engine's (`local_solve_failed:highs:primal_infeasible`).

The field that differs is `degradedBlocks[0].reason`: `local_infeasible`
for the block priced in the master's process, which knows the engine's own
termination, and `reported_failure` for the remote block, which knows only that
the peer answered with an unusable answer. It is DATA about what the master
could see, and it never branches the control flow -- which is why
every policy field above agrees.

### The round-skip records

Under `substitute`, rounds 2 and 3 record `cause=reply_timeout` for BOTH arms
with `waited_ms=-1`. That is the round-skip bookkeeping -- a block already
resolved by Substitute is not published to again -- and it is the same record
every substituted block in this tree gets, local or remote. Nothing waited: the
`-1` is `pf_NoSolutionOutcome`'s own spelling of "not measured", and it is what
distinguishes this record from a real deadline.

### Block NUMBERS are not block IDENTITIES

The two documents number the same child differently: `10058` is block 0 in the
local document and block 1 in the remote one, deterministically (both were run
twice). Every record above keys on `subproblemServiceId`, which is `10058` in
all four runs, and no policy decision reads the block number. The numbering
comes from the block plan and the association maps, which the failure path does not
touch.
