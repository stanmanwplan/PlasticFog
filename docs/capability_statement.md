# PlasticFog -- Capability Statement

*State of the framework at commit `7b322f6` (2026-10-26). This supersedes the
copy in the documentation site's campaign inputs (committed there at `2a39a94`).
Every claim here rests on an entry or a queue row of the track ledger,
[`docs/design/tf_ledger.md`](design/tf_ledger.md), named beside it, or names
the commit at which an earlier report measured it. A figure
that was measured carries the commit it was measured at; a claim that was read
in the code rather than measured, or that a unit test holds rather than a lane,
says so. The open work is in the companion
[Forward Ledger](forward_ledger.md).*

---

## 1. What is verified

### 1.1 Nested decomposition

PlasticFog decomposes a mathematical optimization problem into a tree of
coordinating solvers, where a node can be simultaneously a subproblem to
its parent and a master to its children, recursively. Two coordination
methods are supported: **Dantzig-Wolfe** (price-directed) and **Benders**
(resource-directed).

The following adjacent (parent-method -> child-method) nesting combinations
**solve, and are verified** against an independent oracle:

| Outer method | Inner node | Status | Verified |
|---|---|---|---|
| Dantzig-Wolfe | Dantzig-Wolfe (mid or leaf) | **Solves** | depth 6 |
| Dantzig-Wolfe | Benders (mid or leaf) | **Solves** | depth 6 |
| Benders | Benders (mid or leaf), **continuous linking** | **Solves** | depth 3 |

"Verified" means: a deterministic generator produces schema-valid problem
definitions across these shapes at depths 2 through 6 from a fixed seed -- the
58 configurations of the BH-S ladder in `tests/fixtures/bhs/` -- each is solved
by the distributed system, and the distributed objective is checked against an
independent hand computation and, for every solving row but two, against a
flatten-and-solve-whole monolith. The two exceptions are the Benders-over-Benders
rows: the monolith assembler cannot express a nested-resource monolith, so
their check is the hand computation alone (B5, queue row 19.C1, open).

The corpus regenerates byte for byte from that fixed seed (measured at
`0053559`), so the verification is reproducible, not a one-time result.

The ladder's 58 rows classify as 35 SOLVE-MATCH, 15 REFUSE-CORRECT,
6 STATE-CORRECT (a document whose correct answer is a status -- infeasible,
unbounded, a limit -- reports that status) and 2 CEILING, with none
WRONG-STATUS and none HANG (recorded at `ee238cc`, S-005; S-007 and S-008
closed); the record re-runs identically at `7b322f6` (58 of 58, queue row
19.E3b4).

The distributed answer matching the whole-problem answer is not incidental
-- it is the property the corpus exists to establish, because a
decomposition that returns a *different* optimum than solving the problem
whole is a silent correctness failure.

The generated corpus found exactly such a failure at three levels of nesting
-- a wrong optimum, S-001 -- and it was fixed before this verification held
(measured at `0053559`).

### 1.2 A Benders node can have children

A common point of confusion: a Benders node is **not** restricted to leaf
recourse. Under a Dantzig-Wolfe parent, a Benders node can itself be a
master over its own children (this is the "DW-over-Benders" row above), and
it is verified to depth 6. So a topology such as

```
DW (top)  ->  DW (mid)  ->  Benders (mid)  ->  leaf recourse
```

-- for example, price-coordination across lines and cells, with a Benders
node coordinating the resource recourse within a cell -- is fully within the
verified set. Every coupling boundary in that topology is either
DW-over-DW or DW-over-Benders.

### 1.3 Local / remote parallel solving

A subproblem may be designated **local** (`placement: local`), meaning it
is solved **in-process by the master** rather than by a remote service over
the message bus -- solving the child's own model, concurrently with the
remote subproblems that round. The local work overlaps the idle window in
which the master is awaiting remote replies, so no new thread and no change
to the underlying decomposition engine is involved.

A local solve returns the **same objective** a remote solve of that block
returns -- over the same instance, run all-remote, all-local, and mixed, all
matching each other and the monolith oracle -- and this equivalence is a
**permanent regression test** (`pf_LocalSameAnswer`), so the guarantee cannot
silently rot. The column SET is not fixed across the arms: once in about twenty
runs the all-local and mixed arms priced one block with different columns at
the same objective (B85, open, not reproduced since). Local blocks solve with
CPU engines (HiGHS / CBC / CLP); SYMPHONY is refused at a local binding, and a
local binding carries no guarantee and no speculation. Their provenance is
recorded in the results envelope.

### 1.4 Mechanical assurance

**The suite.** `ctest --test-dir build-tests` runs 241 tests: 94 fast tests and
147 lanes, six of the lanes carrying the label `cuopt` and fifteen the label
`remote` (a second host). At `7b322f6` it passed 238 of 238 with the fifteen
remote lanes live on a second host; a reference capture of 24 lanes compared
292 pairs with none differing, and the 58-row ladder re-ran identically
(queue row 19.E3b4). Every build of both trees is free of compiler warnings
(0 and 0 at `7b322f6`, the same row).

**The shipped build.** The product ships at `Debug_Output 0`, and the harness
judges every lane by unconditional records rather than by debug prints; the
full suite passed at `Debug_Output 0` and at `Debug_Output 1` at `da7a9f9`
(queue row 19.E1).

**The terminal invariant.** No run converges on an unproven certification
claim: a claim still unsettled at a candidate-terminal round ends the run with
`solver.terminal_claim_unsettled` (status error, application exit 9), the claim
named (ledger TI, closed at `710b2d3`).

**Sanitizers.** The framework carries a sanitizer recipe -- AddressSanitizer
with UndefinedBehaviorSanitizer and LeakSanitizer, and ThreadSanitizer -- and a
classifier that maps every report to a row of one signature table
(`tests/tools/sanitizer/`); a change is held to the table not growing. Reports
raised inside OpenDDS and TAO that the framework does not cause are excluded
by name as vendor rows (C0-007, C0-023, C0-024). The recipe runs at the shipped
default; at `d9d9608` ASan on `pfe001` and on `pf_e2e_setupfail-leaf` and TSan on
row V10 and on `pf_e2e_setupfail-mid` showed the mapped rows only, no unknown
row (queue row 19.E3b2). It is run by a change that touches a seam, not by
every suite run; two reports stay open (B84, B127). The tree also carries a
curated static-analysis configuration (`.clang-tidy`), and the concurrency
findings of the bug-hunt campaign were adjudicated against a reconstructed
threading contract (both at `0053559`).

### 1.5 cuOpt

What review accepts and refuses: a price child bound to `cuopt` is accepted only
with a certifier that proves or as `best_effort` (otherwise
`solver.price_engine_cannot_prove`), and `cuopt` is refused at a master. A price
block bound to `cuopt` must be continuous: the deep review refuses an integral
one as `solver.engine_mip_capability_required`, as it refuses `clp` there. A
live submission is not deep-reviewed; there the cuOpt wrapper refuses the
integral block by name, the root prices it by substitution, and the application
exits 11.

The six cuOpt lanes are registered (label `cuopt`). Beside the two smoke lanes
and the two `pfe006` twins, `pf_e2e_pfe006-sampled-cuopt` runs the sampled
certification policy on claims cuOpt leaves unproven, every draw checked
against the seeded stream at its child and round, and `pf_e2e_pfe004h-cuopt`
runs the resource role on the real library: pf004b's 40.0, each optimal
recourse round cut from cuOpt's own multipliers and each infeasible one
re-solved by `clp` for its ray. The six were measured on two machines -- an RTX
5090 and an RTX 5070 Laptop GPU, both under WSL2 with the venv's
`libcuopt-cu13` and the session's preloaded `libcudart` -- and on each the two
twins ran 20 times with the same solve counts, rounds, claims and objective
every time. cuOpt's dual orientation is pinned on both devices by a
probe-gated case of `pf_EngineCuOpt_Loader`: the memo 2x2's multipliers
(3, 5, 0) and a binding `<=` row's +3, through the wrapper's normalization.

A leaf's declared `engineTimeLimitSeconds` is handed to cuOpt as its
`time_limit` parameter, and a stop there is reported as a time-limited,
unproven solve; that stop is pinned on the stub, since the suite's instances
solve in milliseconds. Otherwise the wrapper sets no parameter: a solve runs on
the library's defaults, and each solve creates and destroys its problem with no
warm start (read, not measured). Not measured: speed (queue row 21), and a
sanitized run -- under the ASan recipe, even with the preload kept, the probe
answers `no_gpu`, because the device is invisible to a process whose shadow gap
ASan protects.

### 1.6 A running constellation: bursts, updates, stops and commands

**Bursts at a resource constellation.** A burst of submissions at a resource
(Benders) constellation is admitted one campaign at a time and every campaign
of it is answered, each from its own module -- of one definition (four
campaigns, optimal 40.0) and of two (a twin queued behind a held campaign:
40.0, 40.0, 42.0, 42.0) -- measured 3 of 3 under ctest on `pf004b` (queue rows
19.B33 and 19.B40; B115, closed at `e5bbc53`). A submission of a later revision
queued behind a running Benders campaign is held by the resource leaves to its
release, and the running campaign answers from its own model (B116, closed at
`5d92d98`; the later burst 40, 40, 42, 42 measured 3 of 3 under ctest). The
revision gates compare revisions within one problem id, so the first submission
of another problem is served (B120, closed at `509b6cb`). On every tree before
`e5bbc53` a burst of two definitions at one revision at a Benders constellation
could answer the held campaign from the later definition, exit 0 (measured 2 of
2 at `a9d118a`).

Read, not measured: a lost release has no fallback at a resource leaf -- its
campaign ends `transport.children_not_ready` by name; a burst that reaches a
leaf before its first adoption is adopted on arrival, as a leaf's first module
always is; no order needs the re-announcement. A queued submission is told its
place again each time a campaign ahead of it starts, and a queued campaign's
window runs from its submission (a ruling recorded at `a9d118a`, open to
reversal).

**Below a mid.** A mid holds a later revision's module of another submission to
its release (measured; B121, closed at `509b6cb`). What stays a limit: a mid's
first campaign holds nothing, and a lost release has no fallback at a resource
leaf below a mid (read; no runner queues a submission at such a constellation);
a queued campaign at a mid above holding resource leaves is dated at its
adoption (read). The hold record words a price leaf's boundary as its first
request and a resource leaf's as its parent's release.

**Updates.** The leaf modules an update republishes carry the update's
attribute, stamped by the OverallProblem service. An update sent while a
Benders campaign is held with a submission queued behind it is refused (B124,
closed at `5c70195`; measured). With nothing queued behind it, a resource leaf
that has adopted a campaign refuses a selective update of its model until its
parent ends the campaign with `cmd_ABANDON` (`reason=resource_campaign_not_ended`;
tested, `pf_ResourceUpdateIsRefusedMidCampaign`): a campaign that ends normally
sends the leaf nothing, so a revised resource model is submitted in full, or
applied after an explicit abandon (docs/design/benders_binding.md s6.1). A mixed update names an unread execution key only
when no execution stamp moved. Where the OverallProblem service was built
before `5d92d98` and the leaves after it, an update is applied at the masters
and not at a resource leaf, which holds its unmarked module and drops it at the
next campaign's release (measured, one run, the negative control); a client of
any build is served.

**Stops and substitution below the root.** A stop below the root answers:
under Substitute the campaign completes without the node, exit 11; under Abort
it ends halted, exit 12 (queue row 19.B42). A block a mid priced in place of
its own child's service is listed in the root envelope for the solve and
counted in the exit, the root's `pricing` word then reading `mixed` (measured
on the three c1 lanes, 3 of 3 each under ctest; queue row 19.B38). A mid that
prices in place of a child and then fails gives its parent no answer, so
nothing of that inner campaign reaches the root, while an error envelope can
list a block from answers the mid gave before it failed (measured on row V6).
The limits, each read unless said: a mid's own envelope under `returnScopes`
lists its own blocks only; a mid below a mid is held by a unit and a read, no
lane running one with a fault; the round fields of such an entry are not
counted at the root (`firstRound` -1, measured on row V10); the account of a
reply that was not accepted stays kept; one answer names at most 16 blocks and
counts the rest (held by a unit); nothing is carried on a cut, because a
resource child is never priced in place of; one event of a service can stand
several times in a document's top-level `serviceErrors` (its own record, its
master's republication of a parked outcome, a mid's relay, the master's own
record of what it then did). `transport.acknowledgment_failed` has no lane.
Three orderings at a root's start are reads only -- no lane aims a submission
at the window between the unlock and the publishes -- and no unit holds the
lock scope of the root's start (lanes and sanitized runs hold it).

**Commands.** A control command is read at a pricing round's head (idle, or in
the pause loop), so a patch issued in a campaign's last round is refused after
it. `pf command patch` is proven as a document until queue row 19.C4 measures it
in a campaign, and a patched bound at a resource mid is held by a unit and a
read until then. The pause loop is unbounded by design: a forgotten pause holds
a constellation indefinitely, its campaign clock stopped. Every submission
waits a results window of at least 1 s; a window of 0 (publish and leave) is
refused. The application waits for the records of the origins its envelope
names, in four spellings, and every origin is named for `solver.block_unbounded`
only.

**Ceilings and clocks.** Two ceilings bound every campaign whatever the
document says: 10000 pricing rounds (`pf_Rmp_Module.h`, `m_MaxIterCount`) and
100 Benders rounds when the document's `maxIterations` is 0
(`pf_BendersMaster.h`, `iterationLimit`). An envelope's `wallSeconds` is DIP's
real elapsed setup and solve time for a completed price campaign, the campaign
clock (steady, pauses excluded) for a halted one, and the Benders loop's steady
clock for a resource campaign (read). A master launched by the supervisor with
the tunables set is held by a unit until queue row 19.C4 reads a launched
master; its solve time under them is unmeasured. The rule of B108 (a HiGHS LP
infeasibility stopped by a declared time limit is filed as time-limited) is
measured on a resource child only. The snapshot schema is held to its writer by
hand only.

---

## 2. What is refused, and why

Some nesting combinations are **refused by design**. The refusals fire
correctly -- a maintainer who writes such a definition gets a clean
refusal, never a wrong answer or a hang -- and they fall into two distinct
categories, which matter to keep separate.

### 2.1 Refused because the construction is mathematically unsound (permanent)

**Any nesting whose inner linking is integer-valued, where the outer method
is Benders.** A Benders cut is built from the dual of the child's value
function; when the child's linking to its parent is integer, that value
function is non-convex and has no valid dual -- a cut built from a
mixed-integer master's terminal multipliers can cut off the true optimum.
This is the same soundness rule the framework already enforces at a leaf
(integer recourse has no dual), applied one level up.

This refusal is **permanent and correct**, and it is enforced by a single
predicate (`canCertify`) checked both when a definition is validated and
again at runtime before any cut is emitted -- so it cannot be bypassed by
submitting a definition directly.

The wrong answer this prevents is concrete and was measured at `279f03c`: fed
the multipliers the guard withholds, a parent converges and reports a
*plausible, structurally valid, optimal* result at the wrong objective (2.5
against the true 4.0). The guard is why that cannot happen.

### 2.2 Refused because it is not yet built (a scoping boundary, not a wall)

**Benders-over-Dantzig-Wolfe** -- a Benders node coordinating a
*continuous*-linked child that is itself a Dantzig-Wolfe master. This
construction is **sound** (the whole problem has a well-defined optimum;
the refusal is about the distributed mechanism, not the mathematics), but
it requires a feasibility certificate from a converged pricing subtree that
is not yet implemented. It is refused today, correctly, and is a
well-specified feature -- not a research risk -- should it be needed.

The distinction between 2.1 and 2.2 is the honest answer to "why is this
refused": the integer cases are refused because they *cannot* be made
sound; the continuous Benders-over-DW case is refused because it has not
been *built*.

---

## 3. What is open

Stated plainly, because a maintainer should have the real picture. Each item
is carried, with its owner, in the [Forward Ledger](forward_ledger.md).

- **Distributed branch-and-price.** The framework is single-tree: it prices
  the root relaxation but does not branch on a fractional relaxation with
  remote pricing. When a Dantzig-Wolfe relaxation is fractional and would
  require branching, the fractional condition is detected and logged -- it
  is not silently mis-solved -- but branch enforcement over remotely-priced
  blocks is not implemented. Some existing problems' relaxations are integral
  and never branch; those solve. The general
  branch-and-price-over-distributed-subproblems case is the natural place for
  collaboration with a decomposition specialist (A1).

- **Fault tolerance.** The framework handles a missing or failed subproblem
  deterministically (per an application-selected policy), but does not
  checkpoint and recover through a mid-solve node loss. Checkpoint/recover is
  out of scope for this version (C).

- **The monolith check of nested-resource documents.** `--deep` and the
  monolith assembler cannot process a nested-resource monolith, so the two
  solving Benders-over-Benders ladder rows are checked against the hand
  computation alone (B5, queue row 19.C1).

- **Known defects and limits, none of them a wrong answer on a verified
  path:** a stop that halts a root's campaign leaks at the root's exit, and a
  root that goes on serving leaks that much per stop (B112); lines a master
  writes to its stdout in parts can be cut by another thread's print (B111);
  `pf_App` can abort in its DDS teardown after a campaign the lease ended with
  a dead peer on the other host, masked on OpenDDS 3.33.0 (B135); a service's
  static teardown can hang when the InfoRepo was drained with it (B134); the
  graph map carries user text unescaped (B88).

- **Closed:** the remote infeasibility mislabeled as a reply timeout (B1, at `3a333e6`), the
  debug-path string leak in the message-bus wrappers (B2, at `d8c6ced`), the
  assembled monolith that failed its oracle under AddressSanitizer (B3, an
  artifact of the recipe, at `2d7d314`), the speculative-farming
  use-after-free (B4, no distinct defect, at `2d7d314`) and the integral price
  block bound to `cuopt` that review accepted (B114, refused by the deep
  review).

---

## 4. How to read this

The verified set (section 1) records the cases measured by the reproducible
corpus and the suite that passed 238 of 238 at `7b322f6`. It is evidence for
those cases, not a guarantee for every accepted definition. The implementation
refuses the unsupported forms it recognizes; acceptance does not establish
that a decomposition faithfully represents its intended model.

A fused-MIP certificate depends on accurate child-supplied models and correct
confirmations of private rows. Probe agreement does not prove model identity:
a model that agrees at the probed prices but differs elsewhere can still yield
`optimal` for the wrong model, read `proven_under_contract` with
`contract=shipped_models` wherever the live bound does not close the
certificate. Read the answer's `contract`, its
`trust=shipped_models` and bound-validity diagnostics, and the limits in
[the correctness contract](configuration/correctness_contract.md), sections 6
and 9. The open work in section 3 and the forward ledger is dated evidence;
consult the current correctness and configuration references for the
conditions that apply to a new definition.
