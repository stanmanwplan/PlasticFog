# PlasticFog -- Forward Ledger

*Open work at commit `7b322f6` (2026-10-26), with the evidence that
characterizes each item. This supersedes the copy in the documentation site's
campaign inputs (committed there at `2a39a94`). Three kinds of work: what is
naturally **collaborative** (well-posed problems where a decomposition
specialist's input is the point), the **engineering backlog** (known items with
an owner-side fix), and the **queue** of planned work. Every row names the
entry or queue row of the track ledger,
[`docs/design/tf_ledger.md`](design/tf_ledger.md), that carries its evidence and
its status there; a sentence that rests on no such entry names instead the
commit at which an earlier report measured it. What the framework does today is in the companion
[Capability Statement](capability_statement.md).*

---

## A. Collaboration items

These are the ones worth raising with a decomposition/DIP specialist,
because they are well-posed, they touch the boundary of what is built, and
in each case the framework already carries the analysis and the evidence
that frames the question. They are offered as joint work, not as gaps to
apologize for. Queue row 10 packages A4, A5, B10 and the DIP tolerance
questions for the collaborator.

### A1. Distributed branch-and-price

**What it is.** PlasticFog is single-tree: it prices the root relaxation
but does not branch on a fractional relaxation while pricing blocks
remotely. The underlying decomposition engine enforces branching by setting
bounds on its *local* copy of a block's model -- bounds a remotely-priced
block never sees -- so branch enforcement over distributed subproblems is
not sound as-is and is not implemented.

**What is true today.** When a Dantzig-Wolfe relaxation is fractional and
would require branching, the framework **detects the condition and logs it**
-- it does not silently search unsoundly and does not return a wrong answer.
Every problem whose relaxation is integral never branches and solves
normally; the branch case is where the boundary sits.

**Why it is collaborative.** How branch-and-price should carry node bounds
to remotely-priced subproblems -- enforce-in-master vs. a certificate the
subproblem honors, and whether to refuse a fractional root or search -- is
exactly the kind of design question the author of a decomposition framework
is best placed to answer. The concrete artifact to bring: the fractional-root
detection point and the enforcement gap, both located in the code.

*Status: open, owner collaborator (ledger section 4, row A1).*

### A2. Benders-over-Dantzig-Wolfe (the continuous case)

**What it is.** A Benders node coordinating a *continuous*-linked child that
is itself a Dantzig-Wolfe master. This is **sound** -- the whole problem has
a well-defined optimum; the barrier is the distributed construction, not the
mathematics. It is refused today, correctly.

**What is built vs. missing.** The framework already runs the *symmetric*
operation -- a Dantzig-Wolfe parent over a Benders mid, to depth 6 -- and
already has the parent-side cut machinery and the resource transport. The
one missing piece is a **feasibility certificate from a converged pricing
subtree**: a DW child's value function certificate requires its pricing to
run to completion under a fixed parent allocation, which the iteration-capped
inner campaign does not certify. This entangles with A1 (the pricing
subtree's completion is the same convergence question).

**Why it is collaborative.** It is larger than the Benders-over-Benders
continuous case precisely because of this certificate: a well-specified
feature with a known hard part, and the hard part is a decomposition-theory
question. A sizing at `0053559` found it so; the Benders-over-Benders continuous
case it was compared with has since been built.

*Status: open, owner collaborator (ledger section 4, row A2).*

### A3. Continuous vs. integer recourse at a leaf

**What it is.** The framework refuses an **integer recourse column at a
leaf** (a Benders leaf whose recourse decisions are integer) for the same
mathematical reason the integer nesting cases are refused: an integer
recourse has no valid dual, so a cut built from it can be invalid.

**Why it is worth examining with a partner.** Many real recourse problems
(robotic assignment, sequencing, discrete scheduling) have integer
decisions, so this limit is more likely to touch an applied model than the
exotic nesting cases. The open question is whether the refusal is exactly
right, or whether an integer recourse admits a valid treatment (integer
L-shaped / Laporte-Louveaux-style cuts, a convexification, or a documented
modeling workaround) that would widen what can be modeled.

*Status: open, owner collaborator; the refusal is `zimpl.integer_recourse_column`
at review (ledger section 4, row A3).*

### A4 and A5. The bound's trust and DIP's exact comparison

**A4.** The Dantzig-Wolfe lower bound's soundness rests on trusting each
pricing reply. **A5.** DIP stops early on an exact comparison with no
tolerance; the test side of it is closed. Both are the collaborator's
(ledger entries A4 and A5, out of the track), packaged in queue row 10.

## B. Engineering backlog

Known, owner-side items, each recorded with the measurement that surfaced it.
None affects a verified solve path unless its row says so.

### B1 to B4. Closed

- **B1. Remote-infeasibility cause mislabel** -- closed at `3a333e6`: a remote
  leaf that proves infeasibility is recorded as `reported_failure`, without
  waiting out the reply deadline. It surfaced at `50767cc`.
- **B2. Debug-path string leak in the message-bus wrappers** -- closed at
  `d8c6ced`. It surfaced under ASan at `59ad7e3`.
- **B3. One assembled monolith failed its oracle under ASan** -- closed at
  `2d7d314`: an artifact of the recipe, which dropped the cuOpt preload. It
  surfaced under ASan at `59ad7e3`.
- **B4. Speculative-farming use-after-free (cuOpt lane)** -- closed at
  `2d7d314`: no signature on the farming path; it is not a distinct defect.

### B5. Deep-validate on the coherent nested-resource fixtures

`--deep` and the monolith assembler cannot process a nested-*resource*
monolith directly (a mid's upward half is not a compile unit), so
whole-problem agreement for the Benders-over-Benders family rests on the hand
computation of the two solving ladder rows rather than on the assembler. This
is a tooling limit, not a solve defect -- the distributed and hand answers
agree -- but extending the assembler to the nested-resource shape would let
`--agree` cover that family directly. *Status: open; queue row 19.C1.*

### B.2 The open entries of the track ledger

Every entry of the ledger's section 3 whose last status line does not begin
`CLOSED` (folded and deleted entries aside), one row each:

| Entry | One line | Status at 7b322f6 | Owner |
|---|---|---|---|
| A4 | DW lower-bound soundness rests on trusting each pricing reply | OUT-OF-TRACK; packaged in queue row 10 | collaborator |
| A5 | DIP stops early on an exact comparison with no tolerance | OUT-OF-TRACK; the test side is closed; queue row 10 | collaborator |
| B10 | The once-only settlement stamp, and the round DIP prices after it | DEFERRED: the latch is left alone for byte-stability; the limitation is recorded in `docs/design/speculative_farming.md` | TF (a separate pass) |
| B13 | Every pfe006 round pin depends on a HiGHS tie-break | OPEN: accept it as a recorded measured input, or have the leaf return a documented point for an empty request (queue row 20) | owner |
| B14 | The speculation PRNG does not mix its inputs | DEFERRED to queue row 20 | TF (queue row 20) |
| C0-007 | An invalid bool is copied inside OpenDDS's reader, not sent by our writer | EXCLUDED as vendor (`c950fa6`); no closing pass | vendor |
| C0-022 | The HiGHS engine unit tests race HiGHS's worker pool at teardown | NOT-REPRODUCED against a TSan-instrumented HiGHS (`a4ede0c`) | TF |
| C0-023 | OpenDDS frees a locked-mutex block on the Register's transport thread in a second campaign | EXCLUDED as vendor (`c7eea66`) | vendor |
| C0-024 | A TAO reply dispatcher frees against the status writer's create_datawriter on main | EXCLUDED as vendor; the classifier keys it as row V03 (`a4ede0c`); no closing pass | vendor |
| FI-SPECS | Eighteen written fault-injection scenario specs | TRIAGED (`a32130e`) and RUN in part (`42e080f`): five landed as the `pf_e2e_fi_*` lanes, ten moot by their sites; FI-1, FI-2, FI-3 and FI-15 wait for a thread-hold injector, FI-5, FI-8 and FI-13 for after the release | FI |
| SY-015 | Liveliness lost is detected at 15 s and only logged; the wait runs to the bound (270-600 s) | OPEN: the RED not shown and the fix not landed (`e6f43ac`) | TF |
| SY-017 | The heartbeat thread's `publish()` can wait up to 60 s for a matched reader, and `stop()` joins it | NOT-SHOWN on a lane; the mechanism landed (`e6f43ac`) | TF |
| DQ-001 | Reader-side KEEP_LAST 1 on a topic keyed by `recipient` alone can collapse two unread samples of one instance | NOT-SHOWN: every product listener takes its sample inside its callback, one inbound delivery thread per process | TF |
| XX-002 | A finite floor on `pf_theta` above a negative recourse binds silently, and the gap test is signed | the runtime half landed (`23ff77b`): the terminals exit 9 with one named cause | TF |
| XX-008 | DIP's `RedCostEpsilon` is an absolute 1e-4 the tree never files or scales | the oracle half CLOSED (`15225cc`); the product half OPEN, queue row 10 | collaborator (queue row 10) |
| XX-010 | An included child template with its own `minimize` replaces the root's objective | AMENDED (`5d9ad6b`): the rule is a source rule at staging | TF |
| XX-014 | A price mid's own non-zero objective coefficient on an inner column ends the inner campaign infeasible | OPEN (`9e612bf`); queue row 19.C7 | TF (queue row 19.C7) |
| XX-017 | An unbounded pricing block is a leaf failure, never a ray | the status half CLOSED (`ab501dd`); rays are queue row 10 | TF; collaborator (queue row 10) |
| XX-025 | The assembler drops every authored master row that mentions the epigraph symbol | its status line reads CLOSED after its first words (the stale-incumbent half at `81e0935`) | TF |
| XX-035 | DIP fathoms the root when a heuristic incumbent is within 0.01% relative of the DW bound | OPEN, proposed RED; queue row 10 | collaborator (queue row 10) |
| XX-041 | The recourse-cost identity is checked at 1e-6 absolute | NOT-SHOWN; the relative check landed (`23ff77b`) | TF |
| XX-047 | The assembler's interface exemption unifies on the authored name | OPEN, proposed RED | TF |
| SUBMID | Substitute-on-a-mid | OUT-OF-TRACK | DP, with a decision from the collaborator |
| BH-2 | The second bug hunt (campaign) | OPEN; its status line reads Phase A done (`b190c60`) -- its Phases B to D have run since (queue rows 19.B01 to 19.D6) | TF |
| PERF | The performance campaign and the GPU lanes | OUT-OF-TRACK; queue row 21 | the performance campaign |
| OUT-1 | Host B bring-up | OUT-OF-TRACK | DP |
| OUT-2 | Getting Started GS-2 and later | OUT-OF-TRACK | docs |
| OUT-3 | The AG campaign's close | OUT-OF-TRACK | owner |
| OUT-4 | The unpublished article | OUT-OF-TRACK | owner |
| B50 | `pf_Conductor_Supervisor` failed in two full ctest runs, both outputs lost | OPEN, NOT-REPRODUCED in 54 measured runs (`abd4e0f`) | owner |
| B84 | A service whose InfoRepo vanished cannot delete its participant and runs its static destructors beside it | OPEN (`4f09d38`): the conductor's drain order (services before the InfoRepo) and the service's teardown | TF |
| B85 | `pf_LocalSameAnswer`: the all-local and mixed arms priced one block with different column sets at the same objective | OPEN: a flake, measured once, not reproduced | TF |
| B88 | The graph map carries user text unescaped: a marker line, or a blank in a file name, kills the reader | OPEN (`f229a4c`); queue row 19.C6a | TF (queue row 19.C6a) |
| B111 | Lines written to a master's stdout in parts can be cut by another thread's print | OPEN (`0027282`): two named lines made whole; at `a9d118a` 87 of the RMP manager's 149 stdout statements and 58 of the leaf's 106 written in parts | TF |
| B112 | A stop that halts a root's campaign leaks at the root's exit | OPEN (`ed78d4d`); the figure is in section F | TF |
| B114 | Review accepts a cuopt price child whose model is integral; cuOpt refuses the MIP and the root substitutes the block | OPEN (`ed78d4d`), measured; queue row 19.B39 | TF (queue row 19.B39) |
| B122 | A mid's RMP reader logged one invalid-data record at a lane's teardown | OPEN (`de71798`): read, not measured | TF |
| B127 | One TSan heap-use-after-free inside ACE's mutex of the application's PF_COMMANDS writer | OPEN (queue row 19.B43): measured once, not read further | TF |
| B128 | A stopped resource child's queued stop acknowledgment can retire its live slot in a later campaign | OPEN (queue row 19.B44): read, not measured | TF |
| B129 | `capture_all.sh` said the capture takes about 25 minutes; it took about four | OPEN in the ledger (`39918e3`); the script says about 4 minutes at `7b322f6` | TF |
| B134 | A service's static teardown can hang at `deploy stop` when the InfoRepo was drained with it | OPEN (`a32130e`): measured, not fixed | proposed: the drain's order or the services' teardown |
| B135 | `pf_App` aborts in its DDS teardown after a campaign the lease ended with a dead peer on the other host | OPEN on OpenDDS 3.33.0, masked (teardown skipped); not reproduced on 3.34.0 in three runs (`14fcb5a`) | owner (the upgrade decision) |
| USERDOC-1 | The user documentation after the remote provider | OPEN until the user documentation is updated | owner |

## C. Explicitly out of scope (this version)

- **Fault tolerance** (checkpoint / recover through a mid-solve node loss).
  Fault *handling* -- deterministic, application-selected response to a
  missing or failed subproblem -- is built and tested; fault *tolerance* is a
  later effort.
- **The enterprise deployment layer** -- node-ID range management and
  recycling across reboots/LANs, IP-address tracking and import from an
  external inventory, workbench-driven node installation, service-type
  resolution policies. Real work, deliberately not built for this version;
  none of it is needed for a maintainer to read, build, run, and evaluate
  the framework.

## D. The BH campaign close's open rows

Rows of the BH campaign close's open ledger that no entry of section B
carries, each with its status read at `7b322f6`:

| Row | Item | Owner | Status at 7b322f6 |
|---|---|---|---|
| 7 | retirement abandons every `pf_DecompApp` | collaborator | closed as C0-019 (`f0e2596`): the RMP's `pf_DecompApp` is deleted at its retirement |
| 9 | DIP compact-LP fathoming | collaborator | open, untouched |
| 10 | `InitVarsLimit=0` as a documented parameter (the literal behind the Phase-I start) | collaborator | open, untouched |
| 12 | the `mid_default = Abort` override | DP | open; its neighbor SUBMID is out of the track |
| 17 | `placement: spawn` cannot be submitted; the two CEILING rows | docs | open: the two CEILING ladder rows stand; a spawn placement is accepted and a conductor deployment executes it, while the submission path alone fails it as unresolved (read) |
| 18 | QoS composition as a finding class | docs | open, untouched |
| 20 | the `pf005x-degrade` lane assertion | TF | open; B39 (closed, `e4c727d`) made the fixture's account of the key true, and the decision about substitute above a mid is SUBMID's |
| 21 | `run_nested.sh --mixed-lane --degrade` parse spin | TF | open, untouched |
| 22 | BH0 stale-manifest risk | TF | open, untouched |

## E. The queue

The rows of the ledger's queue (its section 6) not yet done, in its order:

| Row | Name | What it is | Status at 7b322f6 |
|---|---|---|---|
| 19.B28 | client-lib1 | a programmatic client with an observer | deferred to this ledger unless an application integration is planned for the release |
| 19.B29 | conductor-verbs1 | `pf` speaks every verb; the catalog keeps update lineage | deferred to this ledger |
| 19.B30 | snapshot1 | a self-contained snapshot, so `--update` and `start` survive a moved source tree | deferred to this ledger |
| 19.B31 | WIN-1 | a native Windows build | deferred: Windows is not a release target; WSL2 is the platform |
| 19.B39 | cuopt2 | cuOpt hardened on the real library (B114) | not done; needs the owner's hardware |
| 19.C1 | B5 | the monolith oracle over Benders-over-Benders | not done |
| 19.C2 | BHS-2 and REF-4 | the Zimpl corpus to depth 6 and fan-out 32, AMPL as a second oracle, the ladder re-recorded | not done |
| 19.C2b | ZL-1 | the Zimpl seam's precision | not done |
| 19.C3 | E3 | nesting and scale, under the sanitizers | not done |
| 19.C4 | E7 | the workbench: every `pf_App` command and option, an in-campaign `pf command` | not done |
| 19.C5 | E6 | no GPU, on host C | not done; after the release |
| 19.C6 | Phase C fix passes | the second, shorter fix phase | not done |
| 19.C6a | GMAP-1 | the graph-map grammar (B88) | not done |
| 19.C6b | IDS-1 | the id scheme | not done |
| 19.C7 | MIDOBJ-1 | the mid-objective contract (XX-014) | not done |
| 19.C8 | MIDCAP-1 | the inner cap inside a branched search | not done |
| 19.C9 | MIDCERT-1 | nested certification: a mid executes a certify rider | not done |
| 19.D1 | NET-1 (1) | install on host B and host C | the host B half done; the host C half after the release |
| 19.D6 | the OpenDDS 3.34 measurement | 3.34.0 built beside 3.33.0 on both hosts and measured | measured at `14fcb5a`; the upgrade decision is the owner's, after the release |
| 19.E2b | COPY-2 | the old copyright holder outside the closing hygiene's scope | closed at `edf394a`: every notice of PlasticFog's own names one holder, Stan Stringfellow, and the Eclipse Public License 2.0; 126 models keep the older notice, because a kept record holds their digest, and stay as they are; the generator of the performance and like-for-like instances writes the same notice into the models it makes, so that an instance made again agrees with its recorded digests |
| 19.E3d | RERECORD-1 | the fixes that change recorded bytes, each moved byte of the capture's reference, the ladder's records and the snapshots re-recorded once and explained | entered at this close; before the release tag |
| 19.E4 | the release tag | the initial release on host A and host B | the owner's |
| 10 | BND-D | the collaborator's package: A4, A5, B10, XX-035, XX-008, XX-017's rays | after BH-2 |
| 20 | PRNG-1 | the speculation PRNG (B14, B13) | after BH-2, before any HiGHS upgrade |
| 21 | performance | PERF; the OpenDDS upgrade decision; the speed of the cuOpt lanes | after BH-2 |
| 22 | NETRES-1 | surviving a network outage | after the initial release |
| 23 | WIRE-1 | the wire version beside the commit | after the initial release |
| 24 | RIDER-HALT | a stop during the rider wait ends the campaign halted within one rider deadline | after the initial release |
| - | (unnamed) | B48's transport half | unqueued |

## F. Carried from the track's close

Each of these is owed by the close of the test-and-fix track (queue row 19.E3)
to whoever next takes the matching work:

- **A per-key rule for a mixed update**: today a mixed update names an unread
  execution key only when no execution stamp moved.
- **The per-binary chaos refusal**: a fault set on a binary that does not read
  it is accepted in silence; refusing it there takes its list from the table of
  `docs/design/chaos_mode.md`. The `:once` suffix of word faults, named beside
  it, has landed.
- **The time limit set-back**: the clp time limit's set-back, with its comment,
  to be exact for a stored deadline and safe on a throw (B107's change).
- **The generator's header on shipped copies**: the model files of
  `examples/nested_mixed/` and the spot update's inline model keep the ladder
  generator's header, which is not true of a shipped copy; changing those
  comment lines changes the example, whose snapshot is then written again by a
  live submission -- work for queue row 19.E3d.
- **A bound on queued time**: a separate bound for the time a submission spends
  queued; what `--wait` means stays the owner's to say.
- **File-scope state of the two managers**: the root's admission book and the
  leaf's held-module store are file-scope state that no unit can drive (the RMP
  manager's refusal state and the leaf's limit statics are members since
  queue row 19.E3b2).
- **The arrival map's bound**: the root's book clears its arrival map whole at
  its bound of 256, so a queued submission whose entry was cleared starts with
  `waited_ms=0`, and a waiting submission that never starts stays counted ahead
  of later ones until that bound.
- **Final-gate line counts** are taken over text streams only.
- **A sentence to make exact**: the page and the comment above the admission
  book say the module listener's thread waited for the book inside the writer's
  own locks, where the sanitizer's report shows that thread holding a second
  vendor mutex taken after the writer's lock; the cycle is the same.
- **SCOPE's second use**: a later use of SCOPE for anything but an update would
  mark leaf modules too, so the change that gives SCOPE a second use owes the
  mark a second look.
- **B112's figure**: one halted root campaign leaves K14 (C0-009) 12 reports and
  5128 bytes, N04 (C0-019) 1 and 320, and V02 85 and 47558 at the root's exit,
  and a second halted campaign doubles the bytes (10256, 640, 95116), so a root
  that goes on serving leaks that much per stop (measured twice under ASan; not
  fixed: the campaign leaves DIP by an exception thrown inside DIP's own pricing
  loop).
- **B122**: one `validation.invalid_data` record of a mid's RMP reader at a
  lane's teardown (one run in four; read), noted until a change that opens a
  module listener reads that branch.
- **B111's count**: at `a9d118a` 87 of the RMP manager's 149 stdout statements
  are written in parts, and 58 of the leaf's 106 (the script's count).
- **A campaign-end signal to resource leaves**: the complete design behind
  B124's limit, waiting for the wire after queue row 19.D5.
