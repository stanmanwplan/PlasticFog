# Track 1 close: the workbench

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

Track 1 of the Workbench & Engines campaign ran W0 through W5. This memo is
the close: what the workbench executes today, what it still refuses and where
each refusal is pinned, what the Rf_KB carries that this work supersedes, and
the roadmap ledger of everything named and not built.

It is a statement of state, not a summary of passes. Each pass has its own
memo and its own report.

---

## 1. What the workbench executes

### The front end

`pf`, a thin CLI, speaking JSON Lines over an AF_UNIX socket to a resident
`pf_Conductor`. Twenty-two verbs, one protocol version, and an empty
deferred-verb list -- this build defers no verb it has named, which is a
stronger statement than any non-empty list can make.

| Command | What it does |
|---|---|
| `pf ping` | liveness, pid, protocol, catalog and app dir |
| `pf capabilities [--json]` | the capability document; **sourced, not stated** -- see section 4 |
| `pf spec import/show/search/validate/diff/export` | the catalog: immutable, content-hashed, parent-linked revisions with exact-ID, tag and full-text retrieval |
| `pf run <app[@rev]>` | one submission, resolved and executed |
| `pf command pause\|resume\|stop` | a control command against a running problem |
| `pf status [--run ID]` | run status out of the catalog |
| `pf deploy plan\|start\|status\|stop` | the deployment planner and process supervisor |
| `pf campaign start\|status` | a repeated-execution campaign |
| `pf results <app>\|--run ID [--follow] [--export]` | the persistent results plane |
| `pf logs [--service] [--level] [--terminal tmux]` | the log router |
| `pf promptpack build --mode <m>` | the prompt-pack compiler |

`pf spec validate`'s authority is `pf_App --dry-run` -- the real binary on a
path that creates no DDS participant and contacts no registry -- rather than
the catalog's stored status, because the stored status is what the codec said
when the bytes were ingested, in whatever environment ran the import.

### What the conductor deliberately does NOT hold

**A DDS participant.** `pf_Submit_Flow::run()` ends every path with
`TheServiceParticipant->shutdown()`, a process-global one-way singleton, so a
resident daemon gets one in-process submission ever. The conductor therefore
EXECS the staged `pf_App` with its documented flags. Pass W3's probe measured
the second half of the reason: `TheServiceParticipant` pins the InfoRepo
endpoint at the first factory call for process life, so a resident
participant-holding daemon could not serve per-deployment InfoRepos at all.

### Deployment

`pf_Conductor_DeployPlan` resolves a document into a side-effect-free plan.
`pf_Conductor_Supervisor` starts and OWNS the processes in dependency order
(Register, Ovr, master, subs), verifies pidfile identity through `/proc`
cmdline after `execv`, drains on stop through TERM then KILL, and takes a
census by pid. Readiness is three kinds this build genuinely observes:
`process_banner`, `registry_registration`, `registry_query`. There is
deliberately no `service_status` kind, because `PF_SERVICE_STATUS` was
measured SILENT across a healthy startup and naming a kind the build cannot
observe would be a plan claiming a capability.

### Repeated execution

`pf_Conductor_RunScheduler`, a pure decision engine: `once | counted |
continuous | interval`, overlap `skip | queue`, stop on
`consecutiveFailures` (which RESETS on success) and `maxRuns`, warm start
`carry_when_compatible | cold`. The cadence grid is anchored at the
campaign's ORIGIN, so a cadence cannot drift by each run's duration.

### The results plane and the log plane

`pf_run` and `pf_result_event`, filled additively; a W1 database is migrated
in place by `ALTER TABLE` rather than rebuilt. Ingestion is EXEC-BASED and
DOCUMENT-GRANULAR: one row per envelope the run's own results document
carries, stored as the document carried it. No stream is simulated that the
documents do not support.

`pf_Conductor_LogRouter` fans in the supervisor's captured streams with
`[service|pid|utc]` labeling, a structured-only `--level` filter, tmux
presentation, and a genuinely silent default.

### The prompt pack

`pf promptpack build --mode <m>`, and a pure-script second path that produces
the same bytes. See `docs/design/prompt_pack.md`.

---

## 2. What still refuses, and where each refusal is pinned

Every entry below is pinned by a named test asserting the EXACT code, so a
future edit that widens a predicate by one condition fails a test rather than
silently starting to accept a document.

### 2.1 The workbench ratchet: fully retired

All six of W0's workbench entries are retired, and every pinning case was
FLIPPED rather than deleted, so each retirement is proved rather than merely
no longer contradicted.

| # | Was refused | Retired at | Lane |
|---|---|---|---|
| W1 | `placement.spawn` | W3 | `wb-spawn` |
| W2 | `placement.auto` | W3 | `wb-auto` |
| W3 | `runSpec.mode: counted` | W4 | `wb-repeat` |
| W4 | `runSpec.mode: continuous` | W4 | `wb-continuous` |
| W5 | `runSpec.mode: interval` | W4 | `wb-repeat` |
| W6 | `observability` differing from the defaults | W4 | `wb-logs` |

Pinned in **`tests/unit/pf_RefusalInventory_Workbench_Tests.cpp`** (46
checks). The file's count fell from 49 to 46 across W4 and its coverage grew:
seven four-check refusal cases became seven one-check accepted cases, and six
new pins were added -- `cron` and `event_triggered` as schema-invalid, count
and interval applicability in both directions, and the `logs.display` enum
survivor.

**W5 retires nothing, deliberately.** A pass that ships a document cannot earn
a retirement, and a retirement claimed by prose is the thing this campaign's
ratchet exists to prevent.

### 2.2 Semantic rules, which are not ratchet entries

Document errors rather than withheld capabilities. They survive every
retirement, and four of the six prompt-pack adversarials key on them for
exactly that reason.

| Code | Refused when |
|---|---|
| `placement.auto_empty` | an `auto` list with no entries |
| `placement.auto_nested` | an `auto` alternative that is itself `auto` |
| `run_spec.count_required` / `run_spec.count_not_applicable` | `count` present exactly when the mode is not `counted`, or absent when it is |
| `run_spec.interval_required` / `run_spec.interval_not_applicable` | the same, for `intervalSeconds` |
| `solver.guarantee_fallback_engine_required` | `action: fallback` with no engine |
| `solver.guarantee_fallback_engine_role_incompatible` | the fallback engine is illegal for the role |
| `catalog.application_id` | `applicationId` is not a stable ID |
| `coupling.owner_outside_boundary` | `ownerNodeId` names neither the parent nor the child of its boundary |
| `results.scope_not_master` | `returnScopes` names a node with no master-side role |

Pinned across `pf_RefusalInventory_Workbench_Tests.cpp`,
`tests/unit/pf_RefusalInventory_Tests.cpp` (25 checks) and now also
**`tests/promptpack/EXPECTED.tsv`**, which asserts code AND JSON Pointer
through the real validator.

### 2.3 What Track 2 still carries

| # | Refusal | Retiring pass | Pinned by |
|---|---|---|---|
| 7 | engine `cuopt` | **E3** | `pf_RefusalInventory_Tests.cpp` (`inventoryEnginesAndKinds`) |
| 8 | `kind: gpu` | **E3** | same |
| E1 | `solver.guarantee` present | **E4** | `tests/unit/pf_RefusalInventory_Engines_Tests.cpp` (17 checks) |

Entry 6 (`engine highs`) **retired at E2** -- lanes `pfe001`, `pfe004h`,
`pfe-mixed` -- and the capability document did not notice for a whole merge.
See section 4.

### 2.4 Not scheduled, and not claimed

Capability-expansion entries 1, 2, 3, 9, 11 and 12 (resource-over-price mid,
`lagrangian`, `primal_subgradient`, hybrid downward mixing, price-over-resource
mid with nonzero `pf_theta`, nested-RESOURCE tree) keep the status
`capability_expansion_close.md` gave them. Entries 4, 5 and 10 are soundness
rules rather than withheld capabilities and retire never.

---

## 3. What is frozen

`pf_problem_input.schema.json`, `pf_ProblemInput.h/.cpp` and
`pf_Results_Types.h/.cpp` are closed to SHAPE changes by both tracks, per
`workbench_contract.md` section 4. `tests/fixtures/pf_solver_state_transitions.csv`
stands at 76 rows and was not touched by any W pass.

---

## 4. The drift W5 ended, recorded because it is the campaign's sharpest lesson

The `capabilities` verb landed in W2 with a hand-kept engine list. Pass E2
retired `engine highs`; the runtime began dispatching it at three roles. The
capability document went on reporting `highs` as refused, retiring at E2.

**Nothing failed.** Both sites that pinned the list -- one end-to-end
assertion, one unit assertion -- went on passing, because each compared a
hand-kept expectation against a hand-kept statement, and two copies of one
stale sentence agree with each other indefinitely. The document was wrong
about the build it answers for, and the only thing that would ever have caught
it was a human reading two files side by side.

W5 removed the possibility rather than the instance. The engines list is now
READ from `pf_ProblemInput::solverEngineIsExecutable()` -- the same predicate
that decides the submit refusal -- and from `pf_SolverEngineRegistry`, with
`describeAll()`'s capability bits carried verbatim so a future probe outcome
flows through with no edit. `pf_PromptPack_Conformance` asserts that the
snapshot committed in the tree equals what the build generates.

Both pinning sites were flipped, each strictly sharper: they now assert the
role constraint (`highs` is executable and still illegal at a `priceMaster`),
the codec/registry split (`dip` is executable with no backend entry, because it
is a decomposition coordinator rather than an engine), and that `retiringPass`
appears on refused engines and nowhere else.

---

## 5. Rf_KB follow-ups

### 5.1 The prompt stack is SUPERSEDED

The Rf_KB's prompt material -- host A `.ini` paths, the raw-SQL registry,
generated C++, and the instruction "you must not ask follow-up questions" --
describes a system this runtime no longer is. **None of it was imported into
`promptpack/`**, and it should not be imported later.

The replacement for each, so the supersession is a mapping rather than a
deletion:

| Rf_KB | Replacement |
|---|---|
| Host A `.ini` problem paths | `pf.problem_definition.v1`, JSON, content-hashed, in the catalog |
| raw-SQL registry queries in the prompt | `placement.query` resolved by the runtime against the registry |
| generated C++ | nothing; the pack produces documents, and the runtime is already built |
| "you must not ask follow-up questions" | the clarification policy: eleven categories, at most five grouped questions per round, three assumption modes |

**Action for the KB:** mark the prompt-stack pages superseded and point them at
`docs/design/prompt_pack.md`. Do not delete them; they are the record of what
the system was.

### 5.2 The NSS binary catalog needs two additions

The Rf_KB's binary catalog predates the front end. Two binaries are missing
and should be added with the same fields the existing entries carry:

* **`pf`** -- the CLI. Thin by construction: it parses a word path into one
  verb plus arguments, autostarts a conductor if none answers, and prints.
  Links `pf_conductor_api` (and, since W5, the engine registry through it).
  No DDS.
* **`pf_Conductor`** -- the resident daemon. Holds the catalog handle, the
  deployment supervisor, the run scheduler, the results plane and the log
  router. Single instance via a lock with stale detection. **Holds no DDS
  participant**, for the reason in section 1.

Both are built by the `we/w` CMake block and are absent from every
`PF_PROBLEM_INPUT_ONLY` configure.

---

## 6. The roadmap ledger

Everything named across W0 through W5 and not built. Each row says what it
needs, so a later pass starts from a scope rather than a wish.

| # | Item | What it needs | Named in |
|---|---|---|---|
| 1 | **Per-run correlation ids** | `pf_Submit_Flow.cpp`, which no W pass owned. A campaign's runs currently share ONE correlation id, because `makeCorrelationId`'s sequence is per process and every run execs fresh. The cid is a REVISION identity; run identity is `runId`. The results plane's dedupe key was widened to `(run_id, correlation_id, node_id, seq)` to survive it, and `assert_wb_repeat.sh` asserts the collision as a measured fact so a future minting change fails the lane | **W4-F1** |
| 2 | **A TUI** | a terminal front end over the same twenty-two verbs. The protocol is already JSON Lines and the conductor already speaks it; what is missing is a client | W2 |
| 3 | **gRPC / remote control** | the control plane is AF_UNIX and local by construction. A remote transport needs authentication first: `pf_ProblemInput_README.md` is explicit that a SHA-256 digest does not authenticate who produced a document | W2 |
| 4 | **`cron` and `event_triggered` run modes** | they are deliberately NOT in the `runSpec.mode` enum, so they are refused as `schema.enum` rather than accepted and ignored. Absent from the vocabulary is a stronger guarantee than present and refused. Adding them means a real trigger source, not an enum entry | W0, W4 |
| 5 | **Restart policies** | the scheduler stops on consecutive failures; it does not restart a failed SERVICE. That is the supervisor's half and needs a health signal the supervisor can act on | W3, W4 |
| 6 | **A background campaign** | unblocks three things at once: `campaign status` answering about a campaign in flight, `overlap` deciding against a genuinely running run rather than an elapsed slot, and a live `--follow`. Needs a second serving thread and a second lock discipline | W4 |
| 7 | **A live event writer** | `pf_Conductor::answer()` returns a string, composing a verb's events and its reply into ONE write, so `--follow` is batched rather than live. The content and order are exact; only arrival is batched. A callback-based writer fixes it and is a protocol-path change wanting its own pass | W4 |
| 8 | **An experiment matrix** | run one revision across a grid of parameter or engine settings and compare. The results plane already persists per-run rows with the provenance pair; what is missing is the sweep and the comparison | W4 |
| 9 | **Semantic search over the catalog** | `spec search` is exact-ID, tag and full-text. Semantic retrieval needs an embedding store, which is a dependency this build does not carry | W1 |
| 10 | **Retention** | `pf_result_event` grows without bound and nothing prunes it. `logs.persist: false` is a WARNING about the run directory's lifetime, not a deletion this build performs, and the lane asserts the warning rather than a deletion | W4 |
| 11 | **Exporters beyond JSONL** | `pf results --export` writes JSON Lines only | W4 |
| 12 | **A queue-depth ceiling** | `overlap: queue` queues without a bound and says so. The scheduler reports `queueDepth`, which is the input a policy needs | W4 |
| 13 | **A second staged master directory** | this build stages exactly ONE RMP directory, so a NESTED topology cannot be spawned. It is why `wb-repeat`, `wb-continuous` and `wb-results` run against the harness's constellation rather than one they started | W3, W4 |
| 14 | **`PF_SUBPROB_POLICY_*` pass-through** to spawned services | W3 |
| 15 | **`results.stream: false` and `results.include` beyond `["overall"]` changing what `pf_App` streams** | they are ACCEPTED by the codec and the results plane serves every scope the documents carry, but the submitting application's streaming behavior lives in `pf_Submit_Flow`, which no W pass opened | W4 |
| 16 | **Cross-model evaluation of the prompt pack** | a HUMAN activity, outside this repository. No test here calls a model, and none should | W5 |

---

## 7. Test inventory at the close

| Target | Checks |
|---|---|
| `pf_Catalog_Tests` | 429 |
| `pf_Conductor_Tests` | 148 |
| `pf_Conductor_Supervisor_Tests` | supervisor units plus the W3 probe |
| `pf_Conductor_RunScheduler_Tests` | 62 |
| `pf_Conductor_LogRouter_Tests` | 55 |
| `pf_RefusalInventory_Workbench_Tests` | 46 |
| `pf_RefusalInventory_Tests` | 25 |
| `pf_RefusalInventory_Engines_Tests` | 17 |
| `pf_PromptPack_Conformance` | 51 |

End-to-end: the eight inherited lanes, plus `wb-basic`, `wb-spawn`,
`wb-discover`, `wb-auto`, `wb-repeat`, `wb-continuous`, `wb-results`,
`wb-logs`. Track 2 adds `pfe001`, `pfe004h`, `pfe-mixed`.
