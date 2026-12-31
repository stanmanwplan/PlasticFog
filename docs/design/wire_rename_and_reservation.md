# Wire rename and searchNodeId reservation -- design memo (capex/t1-0-wire-once)

Copyright (c) 2026 by Stan Stringfellow.
SPDX-License-Identifier: EPL-2.0

Status: written BEFORE any edit, as the pass requires. This memo is the
authority for what the rename touches and, just as importantly, for what it
deliberately does not.

This pass is the single deliberate wire/vocabulary break of the Capability
Expansion campaign. It carries the F24 payload-family correction, the
`searchNodeId` reservation, and a fixed list of mechanical opens. There is
ZERO behavior change: no arithmetic, no control flow, no QoS, no reordering.

---

## 0. Why the rename exists (F24)

The two pricing payload families were named for what a textbook column
generation write-up calls them from the master's point of view, not for what
they actually carry on this wire:

| Direction | Legacy name | What the payload actually is |
|---|---|---|
| RMP -> subproblem | `pf_Prices`, `PRICE_VARIABLES` | a **reduced-cost vector**: DIP's folded `redCostX` mapped through the `.tbl` indices |
| subproblem -> RMP | `pf_Costs`, `COST_VARIABLES` | a **subproblem solution** (a column proposal) from SYMPHONY; its `origCost`/`redCost` are computed RMP-side in `solveRelaxed` |

`docs/design/DESIGN_STATE_MACHINE.md` section 0 (ruling N5) established this
terminology in Pass 2 and deferred the identifier move to "the future rename
pass". This is that pass.

Corrected vocabulary used in prose and in every identifier this pass mints:

* downward (RMP -> subproblem) = **reduced costs**
* upward (subproblem -> RMP) = **subproblem solution** / **column proposal**

---

## (a) Complete symbol map

### a.1 Anchor map (as specified by the pass)

| From | To |
|---|---|
| `pf_Prices` | `pf_ReducedCosts` |
| `pf_Prices_Listener` | `pf_ReducedCosts_Listener` |
| `pf_Prices_Reader` | `pf_ReducedCosts_Reader` |
| `pf_Prices_Writer` | `pf_ReducedCosts_Writer` |
| `pf_Utilize_Prices` | `pf_Utilize_ReducedCosts` |
| `pf_Costs` | `pf_SubprobSolution` |
| `pf_Costs_Listener` | `pf_SubprobSolution_Listener` |
| `pf_Costs_Reader` | `pf_SubprobSolution_Reader` |
| `pf_Costs_Writer` | `pf_SubprobSolution_Writer` |
| `pf_Utilize_Costs` | `pf_Utilize_SubprobSolution` |
| IDL struct `PRICE_VARIABLES` | `REDUCED_COSTS` |
| IDL struct `COST_VARIABLES` | `SUBPROB_SOLUTION` |

### a.2 File renames (`git mv`, staged only)

```
pf_Prices.cpp           -> pf_ReducedCosts.cpp
pf_Prices.h             -> pf_ReducedCosts.h
pf_Prices_Listener.cpp  -> pf_ReducedCosts_Listener.cpp
pf_Prices_Listener.h    -> pf_ReducedCosts_Listener.h
pf_Prices_Reader.cpp    -> pf_ReducedCosts_Reader.cpp
pf_Prices_Reader.h      -> pf_ReducedCosts_Reader.h
pf_Prices_Writer.cpp    -> pf_ReducedCosts_Writer.cpp
pf_Prices_Writer.h      -> pf_ReducedCosts_Writer.h
pf_Utilize_Prices.cpp   -> pf_Utilize_ReducedCosts.cpp
pf_Utilize_Prices.h     -> pf_Utilize_ReducedCosts.h
pf_Costs.cpp            -> pf_SubprobSolution.cpp
pf_Costs.h              -> pf_SubprobSolution.h
pf_Costs_Listener.cpp   -> pf_SubprobSolution_Listener.cpp
pf_Costs_Listener.h     -> pf_SubprobSolution_Listener.h
pf_Costs_Reader.cpp     -> pf_SubprobSolution_Reader.cpp
pf_Costs_Reader.h       -> pf_SubprobSolution_Reader.h
pf_Costs_Writer.cpp     -> pf_SubprobSolution_Writer.cpp
pf_Costs_Writer.h       -> pf_SubprobSolution_Writer.h
```

Twenty files. Their `Zone.Identifier` companions are removed by Task 6 rather
than renamed.

### a.3 Generated type support (follows the IDL struct rename automatically)

```
PRICE_VARIABLESDataReader        -> REDUCED_COSTSDataReader
PRICE_VARIABLESDataReader_var    -> REDUCED_COSTSDataReader_var
PRICE_VARIABLESDataWriter        -> REDUCED_COSTSDataWriter
PRICE_VARIABLESDataWriter_var    -> REDUCED_COSTSDataWriter_var
PRICE_VARIABLESTypeSupportImpl   -> REDUCED_COSTSTypeSupportImpl
PRICE_VARIABLESTypeSupport_var   -> REDUCED_COSTSTypeSupport_var
COST_VARIABLESDataReader         -> SUBPROB_SOLUTIONDataReader
COST_VARIABLESDataReader_var     -> SUBPROB_SOLUTIONDataReader_var
COST_VARIABLESDataWriter         -> SUBPROB_SOLUTIONDataWriter
COST_VARIABLESDataWriter_var     -> SUBPROB_SOLUTIONDataWriter_var
COST_VARIABLESTypeSupportImpl    -> SUBPROB_SOLUTIONTypeSupportImpl
COST_VARIABLESTypeSupport_var    -> SUBPROB_SOLUTIONTypeSupport_var
```

### a.4 Topic-name string constants (the actual wire break)

`pf_Topic.cpp:99` and `pf_Topic.cpp:309` register the DDS topic names. These
are the bytes on the wire; both ends move together in this pass, which is why
it is a break and why it happens exactly once.

```
"COST_VARIABLES"   -> "SUBPROB_SOLUTION"    (pf_Topic.cpp:99)
"PRICE_VARIABLES"  -> "REDUCED_COSTS"       (pf_Topic.cpp:309)
```

`pf_Topic.h:23-24` carries a local `pfTopicType` enum whose enumerators are
spelled identically to the IDL structs; they move with them.

### a.5 C++ member, method and local identifiers

Reduced-cost side (`Prices` -> `ReducedCosts`):

```
m_Prices                      -> m_ReducedCosts
m_Prices_ptr                  -> m_ReducedCosts_ptr
m_Prices_DataWriter           -> m_ReducedCosts_DataWriter
m_PricesWriter                -> m_ReducedCostsWriter
m_PricesWriter_ptr            -> m_ReducedCostsWriter_ptr
m_DataWriter_Prices           -> m_DataWriter_ReducedCosts
m_UtilizePrices_ptr           -> m_UtilizeReducedCosts_ptr
m_Ts_PriceVariables           -> m_Ts_ReducedCosts
setPrices / getPrices         -> setReducedCosts / getReducedCosts
setPricesWriter/getPricesWriter -> setReducedCostsWriter / getReducedCostsWriter
setUtilizePrices/getUtilizePrices -> setUtilizeReducedCosts / getUtilizeReducedCosts
setUtilPrices                 -> setUtilReducedCosts
clearPrices                   -> clearReducedCosts
newPrices                     -> newReducedCosts
buildPricesForBlock           -> buildReducedCostsForBlock
topic_Prices_ptr              -> topic_ReducedCosts_ptr
topic_PricesFiltered_ptr      -> topic_ReducedCostsFiltered_ptr
Topic_Prices_Filtered         -> Topic_ReducedCosts_Filtered
subscriberPrices_ptr          -> subscriberReducedCosts_ptr
utilizePrices_ptr             -> utilizeReducedCosts_ptr
utilizePrices_it              -> utilizeReducedCosts_it
pricesWriter_ptr              -> reducedCostsWriter_ptr
cftNamePricesFiltered         -> cftNameReducedCostsFiltered
contentFilteredExpressionPrices -> contentFilteredExpressionReducedCosts
pf_PriceVars                  -> pf_ReducedCostVars
```

Subproblem-solution side (`Costs` -> `SubprobSolution`):

```
m_Costs                       -> m_SubprobSolution
m_Costs_ptr                   -> m_SubprobSolution_ptr
m_Costs_DataWriter            -> m_SubprobSolution_DataWriter
m_CostsWriter                 -> m_SubprobSolutionWriter
m_CostsWriter_ptr             -> m_SubprobSolutionWriter_ptr
m_DataWriter_Costs            -> m_DataWriter_SubprobSolution
m_UtilizeCosts_ptr            -> m_UtilizeSubprobSolution_ptr
m_Ts_CostVariables            -> m_Ts_SubprobSolution
setCosts / getCosts           -> setSubprobSolution / getSubprobSolution
setCostsWriter/getCostsWriter -> setSubprobSolutionWriter / getSubprobSolutionWriter
setUtilizeCosts/getUtilizeCosts -> setUtilizeSubprobSolution / getUtilizeSubprobSolution
setUtilCosts / getUtilCosts   -> setUtilSubprobSolution / getUtilSubprobSolution
clearCosts                    -> clearSubprobSolution
arrivedCosts                  -> arrivedSubprobSolution
injectedCosts                 -> injectedSubprobSolution
staleCosts                    -> staleSubprobSolution
topic_Costs_ptr               -> topic_SubprobSolution_ptr
topic_CostsFiltered_ptr       -> topic_SubprobSolutionFiltered_ptr
Topic_Costs_Filtered          -> Topic_SubprobSolution_Filtered
pfTopic_Costs_ptr             -> pfTopic_SubprobSolution_ptr
subscriberCosts_ptr           -> subscriberSubprobSolution_ptr
utilizeCosts_ptr              -> utilizeSubprobSolution_ptr
costsWriter_ptr               -> subprobSolutionWriter_ptr
costssWriter_ptr (sic)        -> subprobSolutionWriter_ptr
pfCosts_Writer_ptr            -> pfSubprobSolution_Writer_ptr
pf_Costs_Request_ptr          -> pf_SubprobSolution_Request_ptr
pf_Costs_Writer_qos           -> pf_SubprobSolution_Writer_qos
cftNameCosts                  -> cftNameSubprobSolution
contentFilteredExpressionCosts -> contentFilteredExpressionSubprobSolution
```

(seams2, S-1, D9: the serial path's mailbox `pf_Utilize_SubprobSolution`, its
`m_UtilizeSubprobSolution_ptr` and `utilizeSubprobSolution_ptr` and the
`set/getUtilizeSubprobSolution` and `set/getUtilSubprobSolution` accessors
named above were deleted with the path; `pf_ExpectedReply` stays in
`pf_Utilize_SubprobSolution.h` for the batch reply table.)

### a.6 `pfVar_ns` type aliases

Verdict recorded under (b): these are NOT excluded, so they move.

```
pfVar_ns::priceVars           -> pfVar_ns::reducedCostVars
pfVar_ns::priceVarsPerIter    -> pfVar_ns::reducedCostVarsPerIter
pfVar_ns::priceVarsPerIters   -> pfVar_ns::reducedCostVarsPerIters
pfVar_ns::costVars            -> pfVar_ns::subprobSolutionVars
pfVar_ns::costVarsPerIter     -> pfVar_ns::subprobSolutionVarsPerIter
pfVar_ns::costVarsPerIters    -> pfVar_ns::subprobSolutionVarsPerIters
```

All six are aliases of `pfVar_ns::vars` / `varsPerIter` / `varsPerIters`
(`pf_Globals.h:126-135`). Renaming an alias whose target is unchanged cannot
alter a single generated instruction, which is what makes this safe to fold
into a zero-behavior-change pass.

### a.7 Build and manifest

`CMakeLists.txt` source lists at lines 177-178, 192-193, 212, 329-330,
343-345, 360, 596, 603-604 carry the renamed file names as single tokens.
Per R13 these single-token edits are permitted outside the appended block.

`merge_manifest.csv` rows 50-57, 119-126, 184-187 index repo paths and are
updated so the provenance index keeps resolving.

---

## (b) EXCLUDED from the rename -- verbatim

### b.1 The `pfSolver_ns` solver-state enum (frozen)

These four enumerators are NOT renamed:

```
st_SENDING_PRICES
st_WAITING_COSTS
st_SENDING_COSTS
st_WAITING_PRICES
```

They are declared at `pf_Globals.h:204-207`.

### b.2 The frozen CSV fixture

`tests/fixtures/pf_solver_state_transitions.csv` is FROZEN. Every string
spelled in it is excluded from this rename. The fixture already uses the
corrected machine vocabulary in its `from_state`/`to_state` columns
(`st_SENDING_REDUCED_COSTS`, `st_WAITING_SUBPROB_SOLUTION`,
`st_SENDING_SUBPROB_SOLUTION`, `st_WAITING_REDUCED_COSTS`) and pins the four
legacy enumerators above in its `legacy_target` column, which is precisely the
mapping that `pf_SolverStateMachine` implements. Renaming the enumerators
would silently break that column.

Renaming machine vocabulary is a FUTURE FIXTURE-REVISION WINDOW, not this
pass. This pass renames the PAYLOAD family only. The two vocabularies are
independent: a payload class name is a wire concern, a state enumerator is an
internal machine concern, and the CSV is the contract for the latter.

### b.3 `pfVar_ns::priceVars` / `pfVar_ns::costVars` -- verdict

The exclusion is conditional: excluded IF AND ONLY IF they appear in the
frozen CSV or in Zimpl/`.tbl`-parsing string literals.

**Checked. Verdict: NOT excluded -- they are renamed (see a.6).**

Evidence:

```
$ /usr/bin/grep -c "priceVars\|costVars" tests/fixtures/pf_solver_state_transitions.csv
0
$ git grep -n "priceVars\|costVars" -- '*.zpl' '*.tbl' '*.mps' '*.block' data/ examples/ app/
(no output)
```

Neither name reaches a fixture or a parsed literal. Every occurrence is a C++
type alias or a local variable spelled after one.

### b.4 IDL leaf field names -- deliberately NOT renamed

The IDL *member* names inside the payload structs stay as they are:

```
REDUCED_COSTS.prices          (unchanged)
SUBPROB_SOLUTION.costs        (unchanged)
SUBPROB_MODULE.prices         (unchanged)
SUBPROB_MODULE.priceVars      (unchanged; no C++ reader exists)
```

Reasoning, recorded so the boundary is a decision and not an oversight:

1. The pass's map enumerates struct names, topic-name constants,
   `*DataReader`/`*DataWriter` types and C++ member names of the
   `m_Prices_DataWriter` / `m_Costs` / `m_Prices_ptr` shape. Every named
   example is a C++ identifier; no IDL leaf field is named.
2. `SUBPROB_MODULE` is not in the rename map at all, yet it carries `prices`
   and `priceVars`. Renaming the leaf fields of the two payload structs while
   `SUBPROB_MODULE` kept its own would leave the vocabulary half-corrected --
   the exact defect this pass exists to remove.
3. Leaf fields are read through `aMessage.prices.variable_seq[...]` at 40+
   sites in the marshaling loops. They are pure serialization plumbing, and
   touching them buys no vocabulary clarity at the class boundary while
   widening the blast radius of a zero-behavior-change pass.

Filed as a follow-up for the human, not as completed work.

### b.5 `pf_InjectStaleCosts`

The fault-injection tool's own name, its CMake target, and its binary path
(`PF_INJECT_TOOL` default, `tests/e2e/run_scenario.sh:154`) are unchanged. It
is a tool name, not a member of the payload family. Its *uses* of `pf_Costs`
and `COST_VARIABLES` are renamed like any other consumer.

### b.6 Forbidden and historical surfaces

| Surface | Why it keeps legacy spellings |
|---|---|
| `docs/design/*.md` | Design/plan memos. `DESIGN_STATE_MACHINE.md` records the pre-rename names as the Pass 2 state of the world. |
| `~/pf_run_reports/*` | Historical run reports, outside the repo. |

---

## (c) Harness-string audit

Every literal the map touches that an assert script parses. Both ends of each
row change in the same task or neither does (Task 2 step 4).

| Literal (before -> after) | Producer | Consumer |
|---|---|---|
| `About to publish pf_Costs` -> `About to publish pf_SubprobSolution` | `pf_SubprobService_Solver_Manager.cpp:1842` | `tests/e2e/assert_scenario.sh:318` (`PUBLISH_MARK`); `tests/e2e/run_scenario.sh:75` (`DEGRADE_MARK`) |
| `About to call m_Prices_ptr->publish()` -> `About to call m_ReducedCosts_ptr->publish()` | `pf_DecompApp.cpp:494` and `pf_DecompApp.cpp:1438` | `tests/e2e/run_scenario.sh:145` (`INJECT_MARK`); `tests/e2e/run_scenario.sh:176` (`SELFTEST_MARK`) |

Both producers were located. The Task 1 decision rule (STOP AMBER on an
unlocatable producer) therefore does not fire.

> **HARNESS-MARKS.** Neither row has a consumer any more. Both literals were
> `Debug_Output`-gated debug narration, so a `Debug_Output 0` build wrote
> neither and the consumers listed above saw nothing; they now read
> `$PF_MARK_SUBPROB_PUBLISH_BEGIN` and `$PF_MARK_PRICE_PUBLISH_BEGIN` from
> `tests/e2e/marks.sh`. The producers are unchanged and the literals survive as
> debug narration only, which `tests/tools/harness_marks_parity.sh` enforces.

Non-parsed literals in the same family, changed for vocabulary only:

| Literal | Site | Note |
|---|---|---|
| `topicType == COST_VARIABLES` | `pf_Topic.cpp:78` | diagnostic `std::cout`; no consumer |
| `topicType == PRICE_VARIABLES` | `pf_Topic.cpp:288` | diagnostic `std::cout`; no consumer |
| `Prices = ` | `pf_Prices_Listener.cpp:230` | diagnostic `std::cout`; no consumer |
| `Reduced Costs:` | `pf_DecompApp.cpp:664` | already corrected vocabulary; left alone |
| `Reduced Costs...` | `pf_SubprobService_Solver_Manager.cpp:164` | already corrected vocabulary; left alone |

Documentation consumers updated in the same task because they quote the
assertion contract: `tests/e2e/README.md` lines 33, 51, 69-71, 76-77, 85, 117,
123, 140, 278, 298, 302, 455.

No literal in `tests/e2e/assert_generalized.sh`, `tests/e2e/run_generalized.sh`
or `tests/e2e/lib.sh` is touched by the map (verified: zero hits).

---

## (d) The `searchNodeId` reservation

### d.1 What is added

Both renamed pricing structs gain one field, immediately after `iterCount`:

```idl
unsigned long long searchNodeId;  // Reserved: ALPS search-tree node id
                                  // for future parallel branch-and-price.
                                  // Always 0 in this release; replies
                                  // must echo the request's value.
```

### d.2 Why now

The rename is the one moment in the campaign when the wire is already
breaking. Adding the field here costs nothing extra; adding it later costs a
second break. The framework's branch-and-price future is parallel over the
ALPS search tree, and every pricing request/reply pair will need to say which
node it belongs to. Reserving the slot while it is provably constant is the
cheapest possible way to buy that.

### d.3 The contract, and why it cannot fail

* **Producers set 0.** `pf_DecompApp`'s `buildReducedCostsForBlock` (the batch
  path; the serial path, deleted by seams2, wrote it too) writes `0`.
* **Replies echo.** The subproblem reply copies the request's value back.
  While producers write 0 this is 0 == 0.
* **Validation is LOG-ONLY.** `pf_ExpectedReply` and the reply-table
  validation carry the value and compare it, but an echo mismatch emits a
  structured warning and the reply is still ACCEPTED. It is explicitly NOT a
  rejection reason.

The last point is the whole safety argument. A reserved field that is constant
in this release must not be able to invent a new failure mode. A mismatch is
impossible unless a peer is out of contract, and if one ever is, the operator
gets a warning rather than a stalled solve. When the field goes live, the
policy tightens in a pass that can test the tightening.

### d.4 Unit coverage

The reply-table test gains an echo-mismatch case that asserts warn-not-reject:
a reply whose `searchNodeId` differs from the recorded request's is accepted,
and the mismatch is observable.

---

## 5. Follow-ups this memo deliberately leaves open

1. IDL leaf field names (b.4) -- a future cosmetic pass, or never.
2. `docs/design/DESIGN_STATE_MACHINE.md` section 0's terminology table now
   describes pre-rename identifiers. Its "Inherited list for the future rename
   pass" is discharged by Task 7 of this pass; the table itself is left as the
   Pass 2 record.
3. The solver-state enum rename (b.1/b.2) awaits a fixture-revision window.

## 6. Note (eng1, 19.B19; wire1, 19.B19c): the value fields' widths

The rename left every leaf field's TYPE as well as its name. Since wire1 the two
value fields of `struct variable` (`Messenger.idl`) -- the fields that carry a
value on `REDUCED_COSTS.prices`, `SUBPROB_SOLUTION.costs` and
`SUBPROB_MODULE.prices` -- have the processes' widths: `realValue` is a
`double` (it was a `float`, about seven significant digits in both directions:
XX-032, XX-036) and `integerValue` is a `long long` (it was a 32-bit `long`
against the process's `long long`: eng1 Q2). eng1 measured the double and
reverted it because it moved the proof reference pair `pf002/verdict_lines.txt`
(`objective: 5.3299999` -> `5.33`; `path lengths: 1.17999995 1.48000002
1.49000001` -> `1.18000000 1.48000000 1.49000000`) and the ladder row
`d4-state-iterlimit` (`4.999999999999999` -> `5.0`), both recorded through the
float wire; wire1 landed it and re-recorded the two under D13. `lidarTarget`'s
nine floats (`HEADLIGHT_MODULE`) are not on the price wire and stay `float` (removed by DEAD-2, B138).
