# Proof reference at `5754a8f`

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

| | |
|---|---|
| commit | `5754a8f` -- The proof capture records no envelope for a run that started no application |
| commit date | 2026-12-02 |
| captured | 2026-12-02 |
| `Debug_Output` | 0 (the worktree value); no capture at 1 is taken for this directory |
| lanes | 24 -- the 22 of `engine_lanes.txt`, then `pf001` and `pf002` |
| files | 292 -- 22 x 13 + 2 x 3 |
| every `lane_rc.txt` | 0 |
| every `output_pf_count.txt` | 0 |
| `d7_envelope.txt` | five fields in the 20 lanes that start an application; empty in `pfe-cuopt-refusal` and `pfe-cuopt-stub`, which only validate their documents |

The product tree at capture time is `5754a8f` exactly, its `build-tests` built at it, and so are the capture tools. They
ran from copies that differ from them in two lines each: the tree's root named, and `--domain 440 --inforepo-port
12540` passed to `run_engines.sh` and `run_scenario.sh` (their defaults are domains this lab keeps for other work).
The sha256 of each tool, first 16 hex, at `5754a8f`:

| tool | sha256 (16) |
|---|---|
| `capture_all.sh` | `46e93c9ff3e458a9` |
| `capture_lane.sh` | `663b6f134aaddc24` |
| `capture_scenario.sh` | `ce6c2a04bcc67204` |
| `compare.py` | `6161b996f9844995` |

The capture is `capture_all.sh` without `--retain`. Copied in from it: everything but `lane.log`, `workdir.txt`,
`pgrep_*.txt` and `d7_envelope.err`, which the rule in `../README.md` keeps out.

## Why it is re-baselined

`c7eea66/` had fallen behind both the capture and the tree: a capture at `5754a8f` differs from it in 63 of its 292
files, and every one of those moves is a commit after `305ccae`, the last commit at which a capture still equals it
in all 292. The capture writes the envelope's proof word, objective and bound beside the `(code, scope)` pairs and
the status (`a697dce`), where `c7eea66/` holds the first two. The subtree oracle on by default (`82ec95e`) moved
what the lanes decide: a campaign closes on the oracle's seed, and a campaign whose leaves answer unproven ends
`feasible`. The lanes that check the pricing campaign's own trajectory run with the oracle placed nowhere from
`6929b94`, where their expectations were re-derived; the asserters gained checks (`3a86a15`, `a697dce`, `ef8aedf`);
the document runner launches in parallel (`2f5933a`), and each leaf confirms its seed slice (`079a45c`); the list
at the end names all 11 commits. A comparison against `c7eea66/` read 63 differing pairs on every capture, so it
detected nothing; this directory replaces it whole, under the rule in `../README.md`.

Each move below was located by capturing the proof set at the commits around it, each from its own tools, runners,
asserters and build on the same wire: a capture at `c7eea66` itself today equals `c7eea66/` in all but the twelve
files its in-place re-records changed after it, and a capture at `305ccae` equals it in all 292, so a capture at an
older commit is that commit's. Every commit of F-3 and F-3b was captured, where files moved and moved back; elsewhere
each move was taken to the commit whose capture first differs from its parent's. A line this directory holds and
`c7eea66/` does not, or the reverse, is given to the commit from which it stays as it is here; an envelope whose
status took its final value at a commit before the line took its final form has that commit as a row of its own.
None of these moves falls before the F-1 merge, in the 129 experiment commits under it, in F-2, F-3c or F-5, or
between `7be3bcf` and `079a45c`, and a capture at `079a45c` equals this directory in all 292.

## The chain

| # | reference | candidate | result |
|---|---|---|---|
| 1 | `tests/fixtures/proof_reference/c7eea66` (REF-3, retired here) | this directory's capture (`5754a8f`) | `pairs=292 differing=63`, no capture error: the files below |
| 2 | this directory | a second capture at `5754a8f` | `pairs=292 differing=0`, exit 0, no capture error |

## The moved files, by lane

Each file with the commit or commits that moved it, in order, and what moved.

| lane | file | commit | what moved |
|---|---|---|---|
| `lr-remote-abort` | `registered_lines.txt` | `2f5933a` | the four registration lines leave the lane's log: the document runner the lane runs on launches its services in parallel by default, and that launcher prints no per-service line |
|  | `d7_envelope.txt` | `a697dce` | the capture writes the proof word, the objective and the bound beside the pairs and the status: `[["solver.invalid_result", "subproblem:10058"]] error none null null` |
| `lr-remote-substitute` | `verdict_lines.txt` | `82ec95e` | the 16-check pass line leaves: with the subtree oracle on by default the lane fails its expectations until 6929b94 |
|  |  | `6929b94` | 17 checks: the expectations re-derived for the stand-in's word (exit 10, `feasible`, the absent bound) |
|  | `registered_lines.txt` | `2f5933a` | the four registration lines leave the lane's log, as on lr-remote-abort |
|  | `d7_envelope.txt` | `82ec95e` | `optimal` leaves: the campaign over the stand-in ends `feasible` (8cdc7de then ends it `error`) |
|  |  | `6757c22` | the status `feasible` from here on, where the commits since 8cdc7de ended the lane `error` (exit 7): the stand-in told from the block, the end's word on every path |
|  |  | `a697dce` | the capture writes the proof word, the objective and the bound beside the pairs and the status: `[] feasible unproven 8.0 null` |
|  | `d7_verdicts.txt` | `82ec95e` | the old lines leave: `app exit: 11`, `envelope status: optimal`, `roundsSkipped: 2`, the 16-check total |
|  |  | `6929b94` | `app exit: 10`, `envelope status: feasible`, `roundsSkipped: 1` and a 17-check total: the expectations re-derived for the stand-in's word, which holds from 6757c22 |
|  |  | `a697dce` | the absent bound's line names its reason: no bound stood before the first stand-in round |
| `pf001` | `verdict_lines.txt` | `82ec95e` | the legacy path's counts leave (`generate-vars count: 7`, `7 of 7` rounds overlapped): the lane finds no solution block at this commit |
|  |  | `8cdc7de` | `generate-vars count: 5` and `5 of 5` rounds overlapped: the legacy path solves in five rounds where it took seven |
|  |  | `ef8aedf` | a bound line: `BestLB 4.75000` against 4.75 |
| `pf002` | `verdict_lines.txt` | `82ec95e` | the legacy path's counts leave (`generate-vars count: 8`, `8 of 8` rounds overlapped), as on pf001 |
|  |  | `8cdc7de` | `generate-vars count: 6` and `6 of 6` rounds overlapped: six rounds where it took eight, as on pf001 |
|  |  | `ef8aedf` | a bound line: `BestLB 5.33000` against 5.33 |
| `pfe-certify` | `d7_envelope.txt` | `a697dce` | the capture writes the proof word, the objective and the bound beside the pairs and the status: `[] optimal proven 6.0 6.0` |
|  | `d7_verdicts.txt` | `8cdc7de` | one solve where there were three: one referred from highs to the certifier symphony, one by symphony on sub1, one round recorded proven on sub2 |
| `pfe-fallback` | `d7_envelope.txt` | `a697dce` | the capture writes the proof word, the objective and the bound beside the pairs and the status: `[] optimal proven 40.0 40.0` |
| `pfe-mixed` | `d7_envelope.txt` | `a697dce` | the capture writes the proof word, the objective and the bound beside the pairs and the status: `[] optimal proven 6.0 6.0` |
|  | `d7_verdicts.txt` | `8cdc7de` | one solve per child where there were three (symphony on child_a, highs on child_b) |
| `pfe001` | `d7_envelope.txt` | `a697dce` | the capture writes the proof word, the objective and the bound beside the pairs and the status: `[] optimal proven 6.0 6.0` |
|  | `d7_verdicts.txt` | `8cdc7de` | one price-subproblem solve per child where there were three, and two answers each where there were three |
| `pfe004h` | `d7_envelope.txt` | `a697dce` | the capture writes the proof word, the objective and the bound beside the pairs and the status: `[] optimal proven 40.0 40.0` |
| `pfe006-debt` | `verdict_lines.txt` | `82ec95e` | the 34-check pass line leaves: with the oracle on by default the lane fails its expectations until 6929b94 |
|  |  | `6929b94` | 35 checks: the lane runs with the oracle placed nowhere (`pf.oracle.placement=none`), its pricing campaign's own trajectory, and its expectations re-derived |
|  | `d7_ledger.txt` | `6929b94` | a round 8 (terminal_skip and certified_at_terminal for both children): the lane runs with the oracle placed nowhere (`pf.oracle.placement=none`), its pricing campaign's own trajectory, and its expectations re-derived; its eighth round is the round its unproven close costs (the lane run at 82ec95e with the oracle placed nowhere holds the same ledger) |
|  | `d7_envelope.txt` | `82ec95e` | `optimal` leaves: a campaign whose leaves answer unproven ends `feasible` from here on |
|  |  | `a697dce` | the capture writes the proof word, the objective and the bound beside the pairs and the status: `[] feasible unproven -61.0 null` |
|  | `d7_verdicts.txt` | `82ec95e` | the old lines leave: `app exit: 0`, `envelope status: optimal`, `pricing rounds: 7`, the 34-check total |
|  |  | `6929b94` | `app exit: 10` (feasible: its proof withheld), `envelope status: feasible`, the absent bound, `pricing rounds: 8`, `rider exchanges: 4` and a 35-check total: the lane runs with the oracle placed nowhere (`pf.oracle.placement=none`), its pricing campaign's own trajectory, and its expectations re-derived |
| `pfe006-escalate` | `verdict_lines.txt` | `82ec95e` | the 20-check pass line leaves: the lane fails its expectations until 6929b94 |
|  |  | `6929b94` | 21 checks: the lane runs with the oracle placed nowhere (`pf.oracle.placement=none`), its pricing campaign's own trajectory, and its expectations re-derived |
|  | `d7_ledger.txt` | `6929b94` | certified_inline for both children at round 7: the lane runs with the oracle placed nowhere (`pf.oracle.placement=none`), its pricing campaign's own trajectory, and its expectations re-derived |
|  | `d7_envelope.txt` | `82ec95e` | `optimal` leaves: the lane ends `error` under the oracle until e81291d |
|  |  | `e81291d` | the status `feasible` from here on: the defects the lanes showed beside the pause, the hold and the substitute |
|  |  | `a697dce` | the capture writes the proof word, the objective and the bound beside the pairs and the status: `[] feasible unproven -61.0 null` |
|  | `d7_verdicts.txt` | `82ec95e` | the old lines leave: `app exit: 0`, `envelope status: optimal`, `pricing rounds: 6`, `rider exchanges: 7`, the 20-check total |
|  |  | `6929b94` | `app exit: 10` (feasible: its proof withheld), `envelope status: feasible`, the absent bound, `pricing rounds: 7`, `rider exchanges: 9` and a 21-check total: the lane runs with the oracle placed nowhere (`pf.oracle.placement=none`), its pricing campaign's own trajectory, and its expectations re-derived |
|  | `d7_invalid_result.txt` | `82ec95e` | 12 leaves |
|  |  | `6929b94` | 10 `solver.invalid_result` records on the service streams: the lane runs with the oracle placed nowhere (`pf.oracle.placement=none`), its pricing campaign's own trajectory, and its expectations re-derived |
| `pfe006-farm` | `d7_envelope.txt` | `a697dce` | the capture writes the proof word, the objective and the bound beside the pairs and the status: `[] optimal proven -61.0 -61.0` |
| `pfe006-inline-unsettled` | `d7_envelope.txt` | `a697dce` | the capture writes the proof word, the objective and the bound beside the pairs and the status: `[["solver.terminal_claim_unsettled", "subproblem:10048"]] error none null null` |
|  | `d7_invalid_result.txt` | `82ec95e` | 13 leaves |
|  |  | `6929b94` | 9 `solver.invalid_result` records on the service streams: the lane runs with the oracle placed nowhere (`pf.oracle.placement=none`), its pricing campaign's own trajectory, and its expectations re-derived |
| `pfe006-k1` | `d7_envelope.txt` | `a697dce` | the capture writes the proof word, the objective and the bound beside the pairs and the status: `[] optimal proven -61.0 -61.0` |
| `pfe006-mixed-policy` | `verdict_lines.txt` | `82ec95e` | the 15-check pass line leaves: the lane fails its expectations until 6929b94 |
|  |  | `6929b94` | 16 checks: the expectations re-derived (the lane keeps the oracle; its claim and its settlement at round 1) |
|  | `d7_stamp.txt` | `82ec95e` | the terminal settle at round 1, one claim, no residual debt, where it was at round 7 with three owing: the campaign closes on the subtree oracle's seed at its first round |
|  | `d7_ledger.txt` | `82ec95e` | child A's terminal_skip and certified_at_terminal at round 1, where its claims ran from round 4 to 7: the campaign closes on the oracle's seed at its first round |
|  | `d7_envelope.txt` | `82ec95e` | `optimal` leaves: a campaign whose leaves answer unproven ends `feasible` from here on |
|  |  | `a697dce` | the capture writes the proof word, the objective and the bound beside the pairs and the status: `[] feasible unproven -61.0 null` |
|  | `d7_verdicts.txt` | `82ec95e` | the claim, the rider, the settlement and the stamp checked at round 1 (R derived as 1), where they were at 7 |
|  |  | `6929b94` | `app exit: 10`, `T4a envelope status: feasible`, the absent bound and a 16-check total: the expectations re-derived |
| `pfe006-rider-departed` | `verdict_lines.txt` | `a697dce` | the 17-check pass line leaves (18 checks: a departure changes the response) |
|  |  | `ef8aedf` | 19 checks: a departure was seen |
|  | `d7_ledger.txt` | `82ec95e` | the rider policy read back at round 1, where the claims ran from round 4 to 7: the campaign reaches its terminal round at its first on the oracle's seed |
|  |  | `7ee29fd` | both children's terminal_skip at round 1: the block order is the rule, and the root's compression off by default |
|  | `d7_rider_timeout.txt` | `82ec95e` | the round-7 rider timeouts leave: the rider goes out at round 1 |
|  |  | `079a45c` | the round-1 rider timeouts at exchanges 7 and 8: each leaf confirms its seed slice at readiness, one exchange each, so the exchanges are numbered two higher than at 7ee29fd |
|  | `d7_envelope.txt` | `a697dce` | the capture writes the proof word, the objective and the bound beside the pairs and the status: `[["solver.rider_timeout_exhausted", "subproblem:10048"], ["solver.rider_timeout_exhausted", "subproblem:10058"]] error none null null` |
|  | `d7_verdicts.txt` | `a697dce` | a check that a departure changes the response (no departed record is retried); the 17-check total leaves |
|  |  | `ef8aedf` | a check that a departure was seen (2 records say peer_state=departed), and a 19-check total |
| `pfe006-rider-fail` | `d7_ledger.txt` | `82ec95e` | the claims, the rider policy read back and the settlement at round 1, where they ran from round 4 to 7: the campaign reaches its terminal round at its first on the oracle's seed |
|  | `d7_rider_timeout.txt` | `82ec95e` | the round-7 rider timeouts leave: the rider goes out at round 1 |
|  |  | `079a45c` | the round-1 rider timeouts at exchanges 8 to 10: each leaf confirms its seed slice at readiness, so the exchanges are numbered two higher |
|  | `d7_envelope.txt` | `a697dce` | the capture writes the proof word, the objective and the bound beside the pairs and the status: `[["solver.rider_timeout_exhausted", "subproblem:10058"]] error none null null` |
|  | `d7_verdicts.txt` | `82ec95e` | the re-issue iterations `17 18` leave |
|  |  | `079a45c` | re-issue iterations `9 10`, as its rider timeouts |
| `pfe006-rider-recover` | `verdict_lines.txt` | `82ec95e` | the 30-check pass line leaves: the lane fails its expectations until 6929b94 |
|  |  | `6929b94` | 31 checks: the lane runs with the oracle placed nowhere (`pf.oracle.placement=none`), its pricing campaign's own trajectory, and its expectations re-derived |
|  | `d7_ledger.txt` | `82ec95e` | child A's round-7 claim, settlement and rider policy lines leave |
|  |  | `6929b94` | the round-7 claims and settlements in block order, and a round 8 with its claims, riders and settlements: the lane runs with the oracle placed nowhere (`pf.oracle.placement=none`), its pricing campaign's own trajectory, and its expectations re-derived |
|  | `d7_rider_timeout.txt` | `82ec95e` | the round-7 rider timeouts on block 0 leave |
|  |  | `6929b94` | the round-7 rider timeouts on block 1 at exchanges 18 and 19: the lane runs with the oracle placed nowhere (`pf.oracle.placement=none`), its pricing campaign's own trajectory, and its expectations re-derived |
|  | `d7_envelope.txt` | `82ec95e` | `optimal` leaves: a campaign whose leaves answer unproven ends `feasible` from here on |
|  |  | `a697dce` | the capture writes the proof word, the objective and the bound beside the pairs and the status: `[] feasible unproven -61.0 null` |
|  | `d7_verdicts.txt` | `82ec95e` | the old lines leave: re-issue iterations `17 18`, `app exit: 0`, `envelope status: optimal`, `pricing rounds: 7`, the 30-check total |
|  |  | `6929b94` | re-issue iterations `19 20`, `app exit: 10` (feasible: its proof withheld), `envelope status: feasible`, the absent bound, `pricing rounds: 8` and a 31-check total: the lane runs with the oracle placed nowhere (`pf.oracle.placement=none`), its pricing campaign's own trajectory, and its expectations re-derived |
| `pfe006-rider-unsettled` | `d7_ledger.txt` | `82ec95e` | both children's claims and child B's settlement at round 1, where they ran from round 4 to 7: the campaign reaches its terminal round at its first on the oracle's seed |
|  | `d7_envelope.txt` | `a697dce` | the capture writes the proof word, the objective and the bound beside the pairs and the status: `[["solver.terminal_claim_unsettled", "subproblem:10058"]] error none null null` |
|  | `d7_verdicts.txt` | `82ec95e` | the rider, its timeout, the control child and the unsettled claim checked at round 1 (R derived as 1), where they were at 7 |
|  |  | `3a86a15` | T2 reads the document's own proofStatus, `none`, where it read the envelope's empty one |
| `pfe006-rider-unsettled-false` | `d7_envelope.txt` | `a697dce` | the capture writes the proof word, the objective and the bound beside the pairs and the status: `[["solver.terminal_claim_unsettled", "subproblem:10048"]] error none null null` |
|  | `d7_verdicts.txt` | `82ec95e` | the stale lie's count of 1 leaves |
|  |  | `6929b94` | the stale lie fired twice: the lane runs with the oracle placed nowhere (`pf.oracle.placement=none`), its pricing campaign's own trajectory, and its expectations re-derived |
|  |  | `3a86a15` | T3b reads the document's own proofStatus, `'none'`, where it read the envelope's empty one |
|  | `d7_invalid_result.txt` | `82ec95e` | 2 leaves |
|  |  | `6929b94` | 3 `solver.invalid_result` records on the service streams: the lane runs with the oracle placed nowhere (`pf.oracle.placement=none`), its pricing campaign's own trajectory, and its expectations re-derived |
| `pfe006-sampled` | `verdict_lines.txt` | `82ec95e` | the 38-check pass line leaves: the lane fails its expectations until 6929b94 |
|  |  | `6929b94` | 39 checks: the lane runs with the oracle placed nowhere (`pf.oracle.placement=none`), its pricing campaign's own trajectory, and its expectations re-derived |
|  | `d7_ledger.txt` | `6929b94` | a round 8 (sampled_skip with its draws, and certified_at_terminal, for both children): the lane runs with the oracle placed nowhere (`pf.oracle.placement=none`), its pricing campaign's own trajectory, and its expectations re-derived; the lane run at 82ec95e with the oracle placed nowhere holds the same ledger |
|  | `d7_envelope.txt` | `82ec95e` | `optimal` leaves: a campaign whose leaves answer unproven ends `feasible` from here on |
|  |  | `a697dce` | the capture writes the proof word, the objective and the bound beside the pairs and the status: `[] feasible unproven -61.0 null` |
|  | `d7_verdicts.txt` | `82ec95e` | the old lines leave: `app exit: 0`, `envelope status: optimal`, `pricing rounds: 7`, `rider exchanges: 3`, the 38-check total |
|  |  | `6929b94` | `app exit: 10` (feasible: its proof withheld), `envelope status: feasible`, the absent bound, `pricing rounds: 8`, `rider exchanges: 5` and a 39-check total: the lane runs with the oracle placed nowhere (`pf.oracle.placement=none`), its pricing campaign's own trajectory, and its expectations re-derived |
| `pfe006-stale-caught` | `verdict_lines.txt` | `82ec95e` | the 16-check pass line leaves: the lane fails its expectations until 6929b94 (17 checks there) |
|  |  | `3a86a15` | 18 checks: 6929b94's seventeen and the document's proofStatus |
|  | `d7_ledger.txt` | `6929b94` | certified_inline for both children at round 8: the lane runs with the oracle placed nowhere (`pf.oracle.placement=none`), its pricing campaign's own trajectory, and its expectations re-derived; the lane run at 82ec95e with the oracle placed nowhere holds the same ledger |
|  | `d7_envelope.txt` | `82ec95e` | `optimal` leaves: a campaign whose leaves answer unproven ends `feasible` from here on |
|  |  | `a697dce` | the capture writes the proof word, the objective and the bound beside the pairs and the status: `[] feasible unproven -61.0 null` |
|  | `d7_verdicts.txt` | `82ec95e` | the old lines leave: the stale lie's count of 3, `envelope status: optimal`, `app exit: 0`, the 16-check total |
|  |  | `6929b94` | the stale lie fired 8 times, `envelope status: feasible`, the absent bound and `app exit: 10` (its proof withheld): the lane runs with the oracle placed nowhere (`pf.oracle.placement=none`), its pricing campaign's own trajectory, and its expectations re-derived |
|  |  | `3a86a15` | a check that the document's proofStatus is `unproven`, and an 18-check total |
|  | `d7_invalid_result.txt` | `82ec95e` | 3 leaves |
|  |  | `6929b94` | 8 `solver.invalid_result` records on the service streams: the lane runs with the oracle placed nowhere (`pf.oracle.placement=none`), its pricing campaign's own trajectory, and its expectations re-derived; the lane run at 82ec95e with the oracle placed nowhere holds the same count |

The commits, with the number of moves each made:

- `82ec95e` (39) -- F-3 P1 (O): the subtree oracle is the product's way of proving, on by default
- `6929b94` (24) -- F-3b P5: the lanes' expectations re-derived, each with its reason
- `a697dce` (23) -- F-3d G0b: the gate's own integrity -- a lane, a measuring tool or a unit test checks what it says it checks
- `8cdc7de` (5) -- F-3 P2 (I): the integer oracle's keys; the root's budget derived from the window; the root-compression key
- `ef8aedf` (4) -- The harness, the lanes and the hygiene: the two-host lane's two maps, one reply-deadline record per deadline, a passing lane keeps nothing, and every 
- `3a86a15` (4) -- F-3d G5: the answer on its way to the application -- the payload cap keeps what a number stands on, an envelope is read only whole, and the client's f
- `079a45c` (3) -- A leaf confirms the plan it is given, linear or integer
- `2f5933a` (2) -- F-1 P1 (transport): the transport switches of M-27 to M-40 become the product -- priority 0 and the one-shot wait hard-wired, the discovery form and t
- `6757c22` (1) -- F-3b P1 (R1, R4): the stand-in told from the block; the end's word on every path
- `e81291d` (1) -- F-3b P2b: the defects the lanes showed beside the pause, the hold and the substitute
- `7ee29fd` (1) -- F-3b P4 (D): the block order is the rule; pf.oracle.root_compress defaults to off

## Rules

This directory is never edited by hand. A full re-baseline captures a new `<sha>` directory: the ledger records why,
that directory's README chains back to this one, and this one is removed in the same commit -- the tree holds one
reference at a time. A compared file that an explained edit moved may instead be re-recorded here in place with the
capture's bytes, its file and its reason noted with the date in a section of this README; nothing else in this
directory moves.

Compare against it with:

```sh
tests/tools/proof/capture_all.sh <after-dir>
python3 tests/tools/proof/compare.py tests/fixtures/proof_reference/5754a8f <after-dir>
```
