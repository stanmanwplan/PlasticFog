# Zimpl authoring conventions, derived from code

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

This memo is one of the three documents pass **AG0** adds. It states every rule
that makes a Zimpl model PlasticFog-compliant, and every rule here is DERIVED
FROM THE CODE THAT ENFORCES IT: each is cited to a `file:function` with the
enforcing lines quoted, classed by whether anything actually checks it, and
named with the lane that exercises it. The predecessor ledger,
[`fr_campaign_schema.md`](fr_campaign_schema.md), is **FINAL and untouched**;
this pass edits no memo and no source file.

A rule that could not be cited to code in this tree is not written here. Where
a convention is stated only in a comment, a fixture or an earlier memo and
nothing enforces it, the rule says so in its CLASS cell: `UNCHECKED`. Those
rows are the reviewer's backlog, and each carries a PROPOSED CODE and a
PROPOSED POINTER for AG1/AG2 to pin or to overrule.

---

## Part 1. THE NORMATIVE SUMMARY

This is the one-page form: the conventions in prose a model could be handed.
It states the rules; Part 2 says who enforces each one and what happens when
it is broken.

### 1.1 One model per role, each compilable on its own

Every `resources.models` entry is a complete Zimpl program: its own sets, its
own parameters, its own variables. `model.language` is the constant `zimpl` and
there is no second front end. A model that references a symbol declared only in
another model does not compile, and the failure appears at solve time rather
than at validation.

### 1.2 The master's file has three parts, in this order

1. **The declarations** -- sets, params, vars, and the objective.
2. **The constraint region** -- one or more `#@begin_constraints` ...
   `#@end_constraints` blocks holding the rows that are the MASTER's alone.
3. **The includes** -- one `include "<file>";` per subproblem template, the
   filename in double quotes, nothing else on the line.

Parts 1 and 3 are what a child sees. Part 2 is what a child never sees: the
distribution builds each child's model as *(the master's file, with every
include line and every constraint region removed)* followed by *(that child's
own template)*. So a row you want only at the master goes inside the markers,
and a declaration you want at every child goes outside them.

`#@begin_constraints` must not be the first line of the file, each marker must
be alone on its line with no leading or trailing text, regions must be paired,
must not be nested, and must not be reversed. The absence of markers is legal.

### 1.3 Constraint names carry the decomposition

The block generator reads the compiled `.tbl`, not your source. Its two rules
are absolute:

* A row whose full name begins `rmp` belongs to the master. Name every master
  row `rmp_<nnn>_`.
* Every other row must carry, as a SUBSTRING of its full name, the service id
  of the child it belongs to. Indexing the row over the child index set is
  what puts the id there. Name these `sub<nnn>_<mmm>_`.

A constraint's full name must be at least nine characters. A row that is
neither `rmp`-prefixed nor carrying a known service id fails the setup.

A row relating a MASTER variable to a CHILD variable is a coupling row and
belongs to the master: name it `rmp_*` and put it inside the markers. Naming
it `sub*` pushes a master variable into a child's block, and -- because such a
name then carries two ids -- assigns the row to whichever id the substring scan
reaches first.

### 1.4 Scope every level to its own children

`subprobs.data` is a `per_service_id` resource. Its authored bytes are
DISCARDED and replaced by the list of every subproblem service id in the whole
document, so at a master it arrives whole rather than pruned to that master's
own children. Two consequences, both load-bearing:

* Guard every per-child row with `with card({<s,c> in <this level's data>}) >
  0`. Without it a level generates rows for ids it has no data for, and Zimpl
  refuses the model with `*** Error 106: Empty LHS, constraint trivially
  violated`.
* Scope every objective to its own level's ids (`with <s> in subprob_ids`).
  Zimpl keeps a column that carries a non-zero objective coefficient even when
  no row mentions it, and the objective travels into every child; an unscoped
  objective leaves a sibling's columns alive in a child's compiled model, where
  the child can set one and the parent will map the reply into the wrong block.

A MID must additionally be given its OWN children's ids under the bare name
`subprobs.data` -- authored at a distinct path such as `inner/subprobs.data`
with `distribution: all_nodes`, which reaches the mid under its bare file name
while the document-wide `per_service_id` collection keeps its own.

### 1.5 A master's data files are declared on its children

The master's own service binding needs no `dataRefs`. The distribution collects
every data module attached to each of a master's children and hands the whole
set to the master's compile. A `read` statement in a master model therefore
resolves against files declared on that master's CHILDREN.

Data file paths reach a service under their BARE names: `inner/choices.data` is
opened as `choices.data`.

### 1.6 The resource path is declared, not discovered

A `resource_directed` / `benders` boundary uses `coupling.mode:
side_declaration` and at least one declaration of `kind: variable`. Each
declaration gives `parentSymbol` and `childSymbol`: the master publishes an
allocation in its own names, the child fixes columns in its own, and the child
translates in both directions, so both spellings must be real columns of their
respective compiled models.

The declaration whose `couplingKey` is exactly `epigraph` is not a shared
column. It names the master's own recourse variable; the canonical spelling is
`pf_theta` and a model that declares `pf_theta` itself wins.

A resource subproblem's model must be CONTINUOUS. It must declare at least one
coupling column. Under a price-directed parent the recourse must additionally
be PURE FEASIBILITY: the epigraph must carry a zero objective coefficient in
the inner master model.

A resource child is not prefaced with its master's declarations, because it is
not a block of the master's model.

### 1.7 Names that must not travel through the graph serializer

The coupling name lists are serialized into a CSV whose entries split on `,`
and whose tokens split on whitespace. Coupling symbols are joined with `|`, so
a symbol containing `|`, `,` or a space breaks the loader mid-module.

### 1.8 The entry file's name is part of the output

The MPS `NAME` field is the first eight characters of the entry filename
exactly as it was passed. `Pf.zpl` and `10058.zpl` produce
`NAME            Pf.zpl` and `NAME          10058.zp`. Renaming a model file
changes bytes downstream consumers compare.

---

## Part 2. THE RULES, EACH CITED

Rendered as one labeled block per rule rather than one table row, because the
ENFORCING SITE field carries verbatim source and a markdown table cannot hold
it. The six fields are the required ones, in the required order.

Lane names are the `tests/e2e` invocations, given as the driver spells them.
`--` in a LANE(S) field means no lane reaches the rule; for an UNCHECKED rule
that is expected, and for a CHECKED rule it is a gap worth reading twice.

### Group A -- the codec's model rules

CHECKED-BY-CODEC means `pf_ProblemInput` refuses the DOCUMENT, so
`pf spec validate` and `pf_App --dry-run` both see it today.

---

**Z1. The model language is Zimpl and only Zimpl.**

* ENFORCING SITE -- `pf_problem_input.schema.json`, `$defs/model`:
  ```
  "language": {
    "const": "zimpl",
    "default": "zimpl"
  ```
  (lines 97-99)
* ENFORCEMENT POINT -- codec (JSON Schema)
* CLASS -- CHECKED-BY-CODEC
* LANE(S) -- every lane; `pf_PromptPack_Conformance` golden validations
* NOTES -- `frontends: ["zimpl"]` in the capability snapshot is the same fact
  read from the other side. Plan decision A11 fixes it for the AG campaign.

---

**Z2. A model source must not be empty.**

* ENFORCING SITE -- `pf_ProblemInput.cpp`, `validateZimplContent()`:
  ```
  report.error(pointer + "/source", "model.empty", "A model source must not be empty.");
  ```
  (line 581)
* ENFORCEMENT POINT -- codec
* CLASS -- CHECKED-BY-CODEC
* LANE(S) -- `pf_problem_input` (unit)
* NOTES -- fires before the marker scan, so an empty source produces one
  diagnostic rather than a cascade.

---

**Z3. A model source must not contain a NUL byte.**

* ENFORCING SITE -- `pf_ProblemInput.cpp`, `validateZimplContent()`:
  ```
  report.error(pointer + "/source", "model.nul_byte", "A model source contains a NUL byte.");
  ```
  (line 586)
* ENFORCEMENT POINT -- codec
* CLASS -- CHECKED-BY-CODEC
* LANE(S) -- `pf_problem_input_adversarial`
* NOTES -- does not return; the marker scan still runs.

---

**Z4. `#@begin_constraints` must not be the first line of a model.**

* ENFORCING SITE -- `pf_ProblemInput.cpp`, `validateZimplContent()`:
  ```
  "zimpl.marker_first_line",
  "#@begin_constraints must not be the first line because the current OverallProblem listener recognizes it only after a line break.");
  ```
  (lines 613-614)
* ENFORCEMENT POINT -- codec
* CLASS -- CHECKED-BY-CODEC
* LANE(S) -- `pf_problem_input_adversarial`
  (`assert(hasDiagnostic(markerReport, "zimpl.marker_first_line"))`,
  `pf_ProblemInput_Adversarial_Tests.cpp:614`)
* NOTES -- the rule exists because the listener searches for the literal
  `"\n#@begin_constraints"` (`pf_OpService_OverallProblem_Listener.cpp:534`).
  A first-line marker is invisible to the stripper, so the master's constraint
  rows would be spliced into every child. The codec's message names that
  mechanism directly. **This is the ONE first-line trap that is checked; see
  Z10 for its unchecked twin.**

---

**Z5/Z6. A marker line must be EXACTLY the directive.**

* ENFORCING SITE -- `pf_ProblemInput.cpp`, `validateZimplContent()`:
  ```
  if (containsBegin && line != beginMarker)
  ...
  if (containsEnd && line != endMarker)
  ```
  (lines 617 and 625; both raise `zimpl.marker_line`)
* ENFORCEMENT POINT -- codec
* CLASS -- CHECKED-BY-CODEC
* LANE(S) -- `pf_problem_input_adversarial`
  (`pf_ProblemInput_Adversarial_Tests.cpp:629`)
* NOTES -- one trailing space is a violation. A `\r` is stripped first
  (`if (!line.empty() && line.back() == '\r') line.remove_suffix(1U);`, line
  604), so a CRLF file is not refused for its line endings. Two sites, one
  code; the message names the line number.

---

**Z7. Constraint marker regions must not be nested.**

* ENFORCING SITE -- `pf_ProblemInput.cpp`, `validateZimplContent()`:
  ```
  "zimpl.marker_nested",
  "Constraint marker regions must not be nested.");
  ```
  (lines 641-642)
* ENFORCEMENT POINT -- codec
* CLASS -- CHECKED-BY-CODEC
* LANE(S) -- `pf_problem_input_adversarial`
* NOTES -- the listener's stripper pairs the first begin with the first
  following end, so a nested region would leave the inner end marker in the
  child's prefix as a bare comment and the outer region's tail unstripped.

---

**Z8. An end marker must not precede its begin.**

* ENFORCING SITE -- `pf_ProblemInput.cpp`, `validateZimplContent()`:
  ```
  "zimpl.marker_order",
  "A #@end_constraints marker appears before its matching begin marker.");
  ```
  (lines 653-654)
* ENFORCEMENT POINT -- codec
* CLASS -- CHECKED-BY-CODEC
* LANE(S) -- `pf_problem_input_adversarial`
* NOTES -- --

---

**Z9. Markers must be paired.**

* ENFORCING SITE -- `pf_ProblemInput.cpp`, `validateZimplContent()`:
  ```
  if (foundAny && depth != 0)
  ...
  "zimpl.marker_pairing",
  ```
  (lines 666-670)
* ENFORCEMENT POINT -- codec
* CLASS -- CHECKED-BY-CODEC
* LANE(S) -- `pf_problem_input_adversarial`
* NOTES -- `foundAny` is what makes a marker-free model legal. The RUNTIME
  twin of this rule is Z14, and the two are not the same check: the codec
  reports and continues, the listener abandons the distribution.

---

### Group B -- the stub and the distribution

These are the rules the OverallProblem listener imposes when it turns one
master model plus N templates into N+1 compile units. Almost none of them is
checked anywhere, and that is the finding, not an oversight in this memo.

---

**Z10. An `include` on the FIRST line of a master model is not stripped.**

* ENFORCING SITE -- `pf_OpService_OverallProblem_Listener.cpp`,
  `on_data_available()`:
  ```
  size_t pos1 = ovrSourceCode.find("\ninclude", posBeginSearch);
  ```
  (line 493)
* ENFORCEMENT POINT -- never
* CLASS -- **UNCHECKED**
* LANE(S) -- -- (no fixture places an include on line 1)
* NOTES -- exactly the trap Z4 exists to close, on the other directive, with
  no codec rule behind it. A first-line include survives into every child's
  prefix, so each child's compile then tries to include a template that is not
  among its staged files. `pf_ProblemGraph_Builder.cpp:103`'s `stubSourceOf()`
  has the identical search and the identical hole.
  * PROPOSED CODE -- `zimpl.include_first_line`
  * PROPOSED POINTER -- `/resources/models/<name>/source`

---

**Z11. An include's filename is taken from the next two double quotes, wherever they are.**

* ENFORCING SITE -- `pf_OpService_OverallProblem_Listener.cpp`,
  `on_data_available()`:
  ```
  posQuote1 = ovrSourceCode.find("\"", pos1 + 1);
  posQuote2 = ovrSourceCode.find("\"", posQuote1 + 1);
  subprobIncludeFileNames.push_back(ovrSourceCode.substr(posQuote1 + 1, posQuote2 - posQuote1 - 1));
  ```
  (lines 497-499)
* ENFORCEMENT POINT -- never
* CLASS -- **UNCHECKED**
* LANE(S) -- -- (every fixture writes `include "Sub_01.zpl";`)
* NOTES -- there is no check that the two quotes are on the include's own line.
  An include written without quotes takes the next quoted text anywhere later
  in the file. The convention that fixes it is stated in the file's own comment
  and nowhere enforced: *"At the end of this file there should be one include
  command per subproblem template. Each include statement must specify a file
  name delimited by double quotes, and nothing else."*
  (`pf_OpService_OverallProblem_Listener.cpp:691-693`)
  * PROPOSED CODE -- `zimpl.include_line`
  * PROPOSED POINTER -- `/resources/models/<name>/source`

---

**Z12. An include's filename is never compared with the child module's own file name.**

* ENFORCING SITE -- `pf_OpService_OverallProblem_Listener.cpp`,
  `on_data_available()`:
  ```
  // TBD: Not currently verifying that the include file names exactly match the connected
  // pf_Subprob_Module source code file names.
  ```
  (lines 486-487)
* ENFORCEMENT POINT -- never
* CLASS -- **UNCHECKED**
* LANE(S) -- --
* NOTES -- `subprobIncludeFileNames` is filled and never read again in this
  file. The child template's staged name comes from
  `getSubprobSourceCodeFile()`, which the builder set from the document's
  `source.file` basename (`pf_ProblemGraph_Builder.cpp:935`). A master that
  includes `Sub_1.zpl` while the document names `Sub_01.zpl` compiles at the
  master (the include was stripped) and fails nowhere until the master's own
  compile cannot resolve the read. The adjacent TBD also claims a warning for
  an include carrying a PATH; no such warning exists in this tree.
  * PROPOSED CODE -- `zimpl.include_unresolved`
  * PROPOSED POINTER -- `/resources/models/<name>/source`

---

**Z13. Everything inside the markers is the master's alone; everything outside travels to every child.**

* ENFORCING SITE -- `pf_OpService_OverallProblem_Listener.cpp`,
  `on_data_available()`:
  ```
  string prefacedSubprobSoureCode;
  prefacedSubprobSoureCode = rmpToSub_SourceCode + "\n" + (*assocSubprobModule_it)->getSubprobSourceCode();
  ```
  (lines 663-664; `rmpToSub_SourceCode` is the master's source with the
  includes and every marker region removed, built at lines 524-571)
* ENFORCEMENT POINT -- OverallProblem listener
* CLASS -- **UNCHECKED** (the split HAPPENS; nothing validates that what is
  inside is coupling and what is outside is shared)
* LANE(S) -- `run_scenario.sh --scenario pf001` / `pf002`, `run_nested.sh`,
  `run_workbench.sh`, `run_engines.sh --lane all`
* NOTES -- this is the single most consequential convention in the file and it
  is enforced only by consequence. A master row left OUTSIDE the markers is
  replicated into every child, where it references the master's own columns
  and either fails the child's compile or silently constrains a model it does
  not belong to. A declaration moved INSIDE the markers vanishes from every
  child's prefix, and the child's compile then fails on an undeclared symbol.
  * PROPOSED CODE -- `zimpl.constraint_region_scope`
  * PROPOSED POINTER -- `/resources/models/<name>/source`

---

**Z14. An unmatched `#@begin_constraints` abandons the distribution at runtime.**

* ENFORCING SITE -- `pf_OpService_OverallProblem_Listener.cpp`,
  `on_data_available()`:
  ```
  PF_RETURN_ERROR_VOID(
      pf_ErrorCategory::Compile,
      pf_ErrorCodes::ParseFailed,
      "RMP source contains an unmatched #@begin_constraints directive.");
  ```
  (lines 554-557)
* ENFORCEMENT POINT -- OverallProblem listener
* CLASS -- CHECKED-AT-RUNTIME
* LANE(S) -- -- (unreachable through `pf spec validate`, because Z9 refuses
  the document first)
* NOTES -- the runtime twin of Z9, and it is STRICTER in one direction and
  WEAKER in another: it returns from `on_data_available()` entirely (no NACK
  is published on this path, so the submitting app waits out its timeout),
  and it does not notice a reversed or nested pair at all.
  `pf_ProblemGraph_Builder.cpp:120`'s `stubSourceOf()` handles the same case
  by silently breaking out of the loop, which is a THIRD behavior for one
  input. Recorded for AG1: the extraction is what makes the three agree.

---

**Z15. A resource-directed child is NOT prefaced with its master's declarations.**

* ENFORCING SITE -- `pf_OpService_OverallProblem_Listener.cpp`,
  `on_data_available()`:
  ```
  subprobBeingProcessed_ptr->setSubprobSourceCode(
      childIsResourceDirected
          ? (*assocSubprobModule_it)->getSubprobSourceCode()
          : prefacedSubprobSoureCode);
  ```
  (lines 815-818)
* ENFORCEMENT POINT -- OverallProblem listener
* CLASS -- CHECKED-AT-RUNTIME (a branch, not a refusal)
* LANE(S) -- `run_resource.sh`, `run_nested.sh --mixed-lane`,
  `run_engines.sh --lane pfe004h`
* NOTES -- the predicate is `pf_AttributesSayResourceDirected()`, the one
  predicate both services branch on. Recorded as defect T1-F11 in
  [`benders_binding.md`](benders_binding.md) s8.1: prefacing imported the cell
  master's four BINARY slot variables into each robot, which the
  continuous-recourse rule (Z45) then correctly refused. The authoring
  consequence: a resource child's model must be self-contained, and it may not
  rely on a declaration living in its master's file.

---

**Z16. A `per_service_id` collection is narrowed to ONE id when it is published to a leaf.**

* ENFORCING SITE -- `pf_OpService_OverallProblem_Listener.cpp`,
  `on_data_available()`:
  ```
  int thisServiceId_pos = theServiceIds.find(to_string((*assocSubprobService_it)->getId()));
  if (thisServiceId_pos != string::npos)
      tmpDataCollectionServiceId->setData(to_string((*assocSubprobService_it)->getId()));
  ```
  (lines 855-860, condensed)
* ENFORCEMENT POINT -- OverallProblem listener
* CLASS -- CHECKED-AT-RUNTIME (a transform, not a refusal)
* LANE(S) -- every price lane
* NOTES -- the match is a SUBSTRING search over the newline-joined id list, so
  a service id that is a substring of another id in the same list matches the
  wrong entry. Every fixture id is five digits or four, and no pair overlaps;
  the hazard is real and unexercised. A leaf therefore reads a `subprobs.data`
  containing exactly its own id, which is what makes `forall <s> in
  subprob_ids` generate one row at a leaf and many at a master.

---

**Z17. A MASTER receives a `per_service_id` collection WHOLE.**

* ENFORCING SITE -- `pf_ProblemGraph_Builder.cpp`, `build()`:
  ```
  if (data->distribution == pf_DataDistribution::PerServiceId)
  {
      dataModule->setServiceIdsModule(true);
      dataModule->setData(idsAsLines(subproblemServiceIds));
  ```
  (lines 978-981)
* ENFORCEMENT POINT -- graph builder
* CLASS -- CHECKED-AT-RUNTIME (a transform, not a refusal)
* LANE(S) -- `run_nested.sh`, `run_workbench.sh`
* NOTES -- `subproblemServiceIds` is EVERY subproblem service id in the
  DOCUMENT, not this master's children. The authored bytes of the file are
  discarded outright: `tests/fixtures/pf003m/subprobs.data` reads `1048` and
  `10058`, and the collection the root actually receives carries all four ids.
  This is the mechanism behind Z31 and Z35, and it is recorded as authoring
  defect 1 in [`mid_node_runtime.md`](mid_node_runtime.md) s4b.1.

---

**Z18. A master's data files are declared on its CHILDREN's service bindings.**

* ENFORCING SITE -- `pf_OpService_OverallProblem_Listener.cpp`,
  `on_data_available()`:
  ```
  dataFiles = pfOvrGraph_ptr->findData(pf_Graph::ALL_DATA_MODULES, *assocSubprobModule_it);
  ...
  (*pfRmpModule_it)->setAssociatedSubprobFiles(theAssocSubprobFiles);
  ```
  (lines 609 and 623)
* ENFORCEMENT POINT -- OverallProblem listener
* CLASS -- **UNCHECKED**
* LANE(S) -- every lane (the mechanism), none (the rule)
* NOTES -- `tests/fixtures/pf003m/Pf_003.problem.json` gives `plant`'s
  `priceMaster` an EMPTY `dataRefs` while `Pf.zpl` reads `subprobs.data`,
  `rmp.data` and `choices.data`; those three are declared on `leaf_l` and
  `line_m`'s `priceSubproblem` bindings. Nothing anywhere reads a master
  model's `read` statements and checks that the named files will reach it, so
  a master whose children do not between them declare every file it reads
  fails at the master's own compile with a Zimpl error.
  * PROPOSED CODE -- `zimpl.data_unreachable`
  * PROPOSED POINTER -- `/topology/nodes/<node>/services/<role>/modelRef`

---

**Z19. A data file reaches a service under its BARE name.**

* ENFORCING SITE -- `pf_ProblemGraph_Builder.cpp`, `bareFileName()`:
  ```
  const std::size_t separator = path.find_last_of("/\\");
  return separator == std::string::npos ? path : path.substr(separator + 1U);
  ```
  (lines 186-187; called at line 973 for data and 888/935 for models)
* ENFORCEMENT POINT -- graph builder
* CLASS -- CHECKED-AT-RUNTIME (a transform, not a refusal)
* LANE(S) -- `run_nested.sh`, `run_workbench.sh`
* NOTES -- this is what lets two distinct resources land on one bare name in
  two different processes; see Z35. It also means two data resources whose
  paths differ only in directory collide when they reach the same service.
  The seam's duplicate handling is last-wins
  (`pf_ZimplSeam::addOrReplaceVirtualFile`, see Z51), so the collision is
  silent.

---

### Group C -- the block generator

Everything here reads the COMPILED `.tbl` and `.mps`, so these rules are about
what your model compiles TO, not what it says. All of them are
CHECKED-AT-RUNTIME by construction: they run in
`pf_RmpService_Solver_Manager::genBlockFile()`, inside a live RMP service,
after the Zimpl seam.

---

**Z20. A constraint's full name must be at least nine characters.**

* ENFORCING SITE -- `pf_RmpService_Solver_Manager.cpp`, `genBlockFile()`:
  ```
  if (fullName.size() < 9)
  ```
  (line 355; message "A constraint label in the Zimpl table file is too short
  to classify.")
* ENFORCEMENT POINT -- RMP setup
* CLASS -- CHECKED-AT-RUNTIME
* LANE(S) -- every price lane
* NOTES -- `fullName` is the `.tbl`'s fifth token INCLUDING its surrounding
  quotes, and for a constraint it is the authored label plus whatever Zimpl
  appends to it (an `_` for an unindexed row, `_;<indices>;` for an indexed
  one). So the nine is a bound on the COMPILED name, not on what you typed:
  `subto rmp_001:` compiles to `"rmp_001_"` and passes, while a short label
  such as `subto c1:` does not. The `rmp_<nnn>_` / `sub<nnn>_<mmm>_`
  convention satisfies the bound as a side effect rather than by design; a
  checker should measure the compiled name rather than repeat the number.

---

**Z21. A row whose full name begins `rmp` is the master's, and master rows are NOT written to the `.block`.**

* ENFORCING SITE -- `pf_RmpService_Solver_Manager.cpp`, `genBlockFile()`:
  ```
  if (fullName.at(1) == 'r' && fullName.at(2) == 'm' && fullName.at(3) == 'p')
  {
      // This is an RMP row. Insert -1 placeholder.
      blk_2_rows.insert(std::make_pair(-1, row_counter));
  ```
  (lines 364-367)
* ENFORCEMENT POINT -- RMP setup
* CLASS -- CHECKED-AT-RUNTIME
* LANE(S) -- every price lane
* NOTES -- indices 1..3 rather than 0..2 because index 0 is the `.tbl`'s
  opening quote. The `-1` is a placeholder and the emission loop iterates
  `id_2_blk` only (lines 720-739), so a master row appears in no block: the
  original code that emitted block 0 is commented out with the note *"This was
  bogus. RMP rows are not listed in .block file."* (line 698). The prefix test
  is `rmp` and nothing more, so `rmpx_1_` is a master row too.

---

**Z22. Every other row must carry a `subprobs.data` service id as a WHOLE TOKEN of its full name; the first id in file order wins.**

* ENFORCING SITE -- `pf_BlockPlan.cpp`, `generate()` (moved out of
  `genBlockFile()` at AG1a):
  ```
  if (pf_CarriesIdToken(fullName, *ids_it))
  { found = true; foundId = stoull(*ids_it); break; }
  ```
  (the `!found` arm raises "A non-RMP constraint row does not contain a
  recognized subproblem service ID.")
* ENFORCEMENT POINT -- RMP setup; mirrored at `--deep` by `pf_DeepCheck.cpp`
  (`carriesId`, the same function)
* CLASS -- CHECKED-AT-RUNTIME
* LANE(S) -- every price lane
* THE TOKEN RULE (plan1, 19.B10; XX-020) -- a service id is found in a name
  only as a WHOLE TOKEN: a maximal run of decimal digits equal to the id,
  bounded by the start or end of the name or by a non-digit character.
  `1005` is NOT in `sub000_001_;10058;` and IS in `sub000_001_;1005;`. ONE
  function decides it (`pf_CarriesIdToken`, `pf_ServiceIdToken.h`) for the
  block plan's row and column scans, the deep review's Z22 mirror and the mid's
  relay loop guard (`subproblem:1048` is not in `subproblem:10480`). Until
  plan1 all three were substring matches, and a leaf whose id was a decimal
  prefix of a sibling's captured the sibling's rows: xxb1-idsub (leaves 1005
  and 10058) compiled ONE block and never ended, and `--deep` refused it with
  `zimpl.row_spans_two_children`.
* NOTES -- indexing the row over the child index set is what puts the id in
  the name; there is no other mechanism. The scan runs in `subprobs.data` line
  order, which is why a row carrying TWO ids is assigned by file order rather
  than by meaning -- the structural change recorded in
  [`mid_node_runtime.md`](mid_node_runtime.md) s4b.1, where the mid's linking
  rows had to be renamed from `sub000_002` to `rmp_003` for exactly this
  reason. See Z29.

---

**Z23. Every service id a row names must have a block assignment.**

* ENFORCING SITE -- `pf_RmpService_Solver_Manager.cpp`, `genBlockFile()`:
  ```
  auto blockNum_it = m_RmpToSolve_ptr->m_AssociatedSubprobsBlocks.find(foundId);
  if (blockNum_it == m_RmpToSolve_ptr->m_AssociatedSubprobsBlocks.end())
  ```
  (lines 403-404; message "The RMP does not contain a block assignment for a
  referenced subproblem service.")
* ENFORCEMENT POINT -- RMP setup
* CLASS -- CHECKED-AT-RUNTIME
* LANE(S) -- every price lane
* NOTES -- **the block numbers are NOT generated here.** They are assigned in
  `pf_RmpService_Rmp_Listener.cpp:179-193` by the ARRIVAL ORDER of the
  RMP_MODULE's `assocSubprob_seq`, one per associated subproblem service. So a
  row naming an id that is in `subprobs.data` but is not one of THIS master's
  associated services fails here. This is authoring defect 2 of
  [`mid_node_runtime.md`](mid_node_runtime.md) s4b.1 seen from the code side,
  and see Z34 for the fix.

---

**Z24. A service id that appears on a variable row must also appear on some constraint row.**

* ENFORCING SITE -- `pf_RmpService_Solver_Manager.cpp`, `genBlockFile()`:
  ```
  "A subproblem ID referenced by a variable row does not occur in any constraint row.");
  ```
  (line 497)
* ENFORCEMENT POINT -- RMP setup
* CLASS -- CHECKED-AT-RUNTIME
* LANE(S) -- every price lane
* NOTES -- `id_2_blk` is filled ONLY from the constraint pass. So a child that
  contributes columns to the master's model but no row -- for instance a
  subproblem template whose only constraint was guarded away by a `with card`
  guard that came out false (Z31) -- fails the master's setup here rather than
  being silently ignored. A child with neither rows nor columns produces no
  error at all and simply gets no block.

---

**Z25. A variable's full name must be quoted, and the quotes must balance.**

* ENFORCING SITE -- `pf_RmpService_Solver_Manager.cpp`, `genBlockFile()`:
  ```
  if (theFullName[0] == '"')
      if (theFullName.size() >= 2 && theFullName.back() == '"')
  ```
  (lines 330-332, condensed; the failing arm raises "A decision-variable full
  name begins with a quote mark but does not end with one."; an empty full
  name raises "A variable row in the Zimpl table file has no full variable
  name.")
* ENFORCEMENT POINT -- RMP setup
* CLASS -- CHECKED-AT-RUNTIME
* LANE(S) -- every price lane
* NOTES -- this is a property of Zimpl's `-n cf` output rather than of your
  model, and it fails only if a variable's full name contains whitespace,
  because the `.tbl` scan is `ssTblLine >> token1 >> ... >> fullName`. An
  index-set member containing a space is therefore an authoring hazard here.

---

**Z26. Every abbreviated column in the MPS must appear in the `.tbl`.**

* ENFORCING SITE -- `pf_RmpService_Solver_Manager.cpp`, `genBlockFile()`:
  ```
  "An abbreviated RMP variable in the MPS file is absent from the corresponding table file.");
  ```
  (line 582)
* ENFORCEMENT POINT -- RMP setup
* CLASS -- CHECKED-AT-RUNTIME
* LANE(S) -- every price lane
* NOTES -- the check that makes `conNameFormat = Full` load-bearing (Z49). If
  the RMP compile were run without `-n cf` the abbreviations would not line up
  and this is where it would surface.

---

**Z27. All `v` rows must precede all `c` rows in the `.tbl`.**

* ENFORCING SITE -- `pf_RmpService_Solver_Manager.cpp`, `genBlockFile()`:
  ```
  else
  {
      break;
  }
  ```
  (lines 505-508; the `else` of `if (token2 == "v")` in the
  `m_RedCostX_idx` pass at line 453)
* ENFORCEMENT POINT -- RMP setup
* CLASS -- **UNCHECKED** (an assumption, silently relied on)
* LANE(S) -- every price lane satisfies it
* NOTES -- the second pass over the `.tbl` STOPS at the first non-`v` row. A
  `.tbl` interleaving variable and constraint rows would silently drop every
  variable after the first constraint from `abbrVar_2_BlkAndFn`, and those
  columns would then be treated as globals at line 636. Zimpl emits all `v`
  rows first today (`tests/fixtures/pf003m/M_rmp.tbl` shows seven `v`, then
  ten `c`, then one `o`), so the assumption holds; nothing states it.
  * PROPOSED CODE -- (none; this is a checker INVARIANT rather than a document
    rule -- AG1 should assert it, not refuse on it)
  * PROPOSED POINTER -- --

---

**Z28. A column belongs to the block of the ROWS it appears in; a column in no block row is the master's own and goes to no block.**

* ENFORCING SITE -- `pf_BlockPlan.cpp`, `generate()`: a first pass over the
  MPS `COLUMNS` section files each column under the block of every block row
  it has a coefficient in; the index loop then puts the column in exactly those
  blocks' reduced-cost indexes, or, with none, into `unblockedVarFullNames`
  and nowhere else:
  ```
  auto abbrVar2Blks_it = abbrVar_2_blks.find(abbrName);
  if (abbrVar2Blks_it != abbrVar_2_blks.end()) { /* index in each block */ }
  else { unblockedVarFullNames.insert(abbr2Fn_it->second); }
  ```
  and `pf_DecompApp::buildVarForBlock()` maps a child's reply value only for a
  column in that block's own index.
* ENFORCEMENT POINT -- RMP setup
* CLASS -- CHECKED-AT-RUNTIME (a transform, not a refusal)
* LANE(S) -- every price lane; `run_nested.sh`, `run_nested.sh --mixed-lane`
  for the mid's interface columns
* THE ONE RULE (plan1, 19.B10; XX-005, XX-021) -- it is DIP's rule:
  `DecompApp::createModels` marks a column active in a block from the block's
  rows (the `.block` file this unit writes) and files every other column
  master-only. Until plan1 the plan decided a column's block by the id in its
  NAME and BROADCAST a column with no id into every block's index, so the two
  classified some columns differently: Zimpl's objective constant (`__ObjO`,
  full name `@@ObjOffset`) and a master-only `extra` were priced to every child
  and folded back into their proposals (const-dw 16.0 for 15, mo-dw 4.999 for
  4), and a costed `BONUS[s]` in no row was priced to its child while DIP held
  it master-only, so the campaign never ended (xxb5-rowless). pf001's and
  pf002's `PATH_SELECTOR$<id>` columns, in `rmp_*` rows only, are the master's
  own under the rule, with both lanes unchanged.
* NOTES -- at a root such a column is a master variable; at a MID it is an
  INTERFACE column, one the mid's parent prices and the mid reports on (the
  parent's columns in the mid's model appear only in its `rmp_*` rows, so the
  set is the same one the mid's reply has always been keyed on). The authoring
  consequence: a column's NAME does not place it. A column meant for a child
  must have a coefficient in one of that child's rows; one named for a child
  and used in no child row is priced by the master, and `--deep` says so when
  it is costed (`advisory [zimpl.column_unblocked]`).

---

**Z29. A row relating a master variable to a child variable must be named `rmp_*`.**

* ENFORCING SITE -- `pf_OpService_OverallProblem_Listener.cpp`,
  `on_data_available()` (comment only):
  ```
  // It is not allowed to have RMP constraints that include more than one subproblem local
  // variable. If this type of logic is needed, then create constraints that relate
  // the subproblem local variables to global variables, ...
  ```
  (lines 686-688)
* ENFORCEMENT POINT -- never
* CLASS -- **UNCHECKED**
* LANE(S) -- `run_nested.sh` exercises the CORRECT form (`M_rmp.zpl`'s
  `rmp_003`); nothing exercises the refusal
* NOTES -- the same file's second TBD promises a check that does not exist:
  *"When parsing through the MPS file, if this condition is found, an error is
  generated"* (lines 925-927). No such error is generated anywhere. The failure
  mode is the one
  [`mid_node_runtime.md`](mid_node_runtime.md) s4b.1 measured: naming such a
  row `sub000_*` "both pushed a master variable into a child's block and,
  because the row name then carries the mid's own service id as well as a
  child's, assigned the row to whichever id the block generator's substring
  scan hit first." This is the single highest-value UNCHECKED rule in this
  memo, because it is silent and it produces a wrong answer rather than a
  failure.
  * PROPOSED CODE -- `zimpl.row_spans_two_children`
  * PROPOSED POINTER -- `/resources/models/<name>/source`

---

**Z30. Scope every objective to its own level's ids.**

* ENFORCING SITE -- none in code. The convention is stated in
  `tests/fixtures/pf003m/Pf_003.zpl`:
  ```
  minimize total_cost:
    sum <s,c> in choices with <s> in subprob_ids do (choice_cost[s,c] * PICK[s,c]);
  ```
  and its reason in the comment above it.
* ENFORCEMENT POINT -- never
* CLASS -- **UNCHECKED**
* LANE(S) -- `run_nested.sh` (which would report 6.0 against its oracle of 5.0
  if the rule were broken), `run_workbench.sh`
* NOTES -- authoring defect 3 of
  [`mid_node_runtime.md`](mid_node_runtime.md) s4b.1: *"Zimpl keeps a column
  that carries a non-zero objective coefficient even when no row of that child
  mentions it, and the objective travels into every child as part of the
  stub."* The leaked column maps cleanly by full name at the parent and is
  folded into the WRONG block's proposal. A reviewer can check this
  structurally: for each master, every column its compiled model declares must
  belong either to that master or to one of its own children.
  * PROPOSED CODE -- `zimpl.objective_leaks_sibling_columns`
  * PROPOSED POINTER -- `/resources/models/<name>/source`

---

**Z31. Guard every per-child row with `with card({...}) > 0`.**

* ENFORCING SITE -- none in code. The convention is stated in
  `tests/fixtures/pf003m/Sub_01.zpl`:
  ```
  subto sub000_001: forall <s> in subprob_ids with card({<s,c> in choices}) > 0 do
    sum <s,c> in choices: PICK[s,c] == 1;
  ```
* ENFORCEMENT POINT -- never (Zimpl itself refuses the compile)
* CLASS -- **UNCHECKED**
* LANE(S) -- `run_nested.sh`, `run_workbench.sh`
* NOTES -- the direct consequence of Z17. Without the guard a level generates
  a row for every subproblem service id in the DOCUMENT, and an id with no
  data at that level produces `sum` over an empty set, which Zimpl refuses
  with `*** Error 106: Empty LHS, constraint trivially violated`. The failure
  is a compile failure inside a live RMP service, reported as
  `Compile / ExternalProcessFailed`, so an author sees a Zimpl error rather
  than a PlasticFog rule. It is a no-op for a flat topology, which is why the
  rule stayed invisible until pf003m.
  * PROPOSED CODE -- `zimpl.unguarded_per_child_row`
  * PROPOSED POINTER -- `/resources/models/<name>/source`

---

### Group D -- the mid rules

---

**Z32. A mid's master half must declare every interface variable its subproblem half declares.**

* ENFORCING SITE -- `pf_ProblemGraph_Builder.cpp`, `build()`:
  ```
  "topology.mid_interface_unresolved",
  "A mid node's subproblem half declares interface variables that "
  "its master half does not. ...
  ```
  (lines 1494-1496)
* ENFORCEMENT POINT -- graph builder
* CLASS -- CHECKED-BY-CODEC (it runs inside `pf_App --dry-run`)
* LANE(S) -- `run_nested.sh`, `run_workbench.sh`; pinned in
  `tests/unit/pf_RefusalInventory_Tests.cpp`
* NOTES -- the comparison is over DECLARED VARIABLE BASE NAMES, taken by
  `declaredVariableNames()` from `stubSourceOf(parentMaster->getRmpSourceCode())`
  plus the mid's own sub-half source, against the mid's master-half source. The
  memo above the function states what it deliberately cannot see: at build time
  no model has been compiled, so there are no full names like `PICK$1048$m1`,
  and an index-set divergence under a shared base name survives to the
  injection-time check. **`declaredVariableNames()` recognizes exactly the
  `var NAME ...` statement form -- NAME on the line of `var` or a later one,
  never inside a string or a comment -- and nothing else**, so a model declaring its
  variables another way contributes no names and the rule goes silent rather
  than wrong.

---

**Z33. A mid's two halves must be placed on the same service.**

* ENFORCING SITE -- `pf_ProblemGraph_Builder.cpp`, `build()`:
  ```
  "graph.mid_placement_mismatch",
  "A mid node's subproblem half and master half are placed on "
  "different services. ...
  ```
  (lines 1426-1428)
* ENFORCEMENT POINT -- graph builder
* CLASS -- CHECKED-BY-CODEC
* LANE(S) -- `run_nested.sh`
* NOTES -- the v1 one-service rule. It is an authoring rule about the DOCUMENT
  rather than the Zimpl, but it is what makes Z32 meaningful: one process holds
  the single inner model that the master half prices over and the subproblem
  half reports on.

---

**Z34. A mid needs its OWN children's ids under the bare name `subprobs.data`.**

* ENFORCING SITE -- none in code. The mechanism is Z17 plus Z19; the
  convention is in `tests/fixtures/pf003m/Pf_003.problem.json`:
  ```
  "inner_subprobs": { "distribution": "all_nodes",
                      "source": { "file": "inner/subprobs.data" } }
  ```
* ENFORCEMENT POINT -- never
* CLASS -- **UNCHECKED**
* LANE(S) -- `run_nested.sh`, `run_workbench.sh`
* NOTES -- authoring defect 2 of
  [`mid_node_runtime.md`](mid_node_runtime.md) s4b.1. `genBlockFile()` opens a
  file of the literal name `subprobs.data`
  (`pf_RmpService_Solver_Manager.cpp:2064`) and matches variable full names
  against the ids in it. The document-wide `per_service_id` collection contains
  the mid's OWN sub-half id, and the mid's interface columns carry that id in
  their names, so the mid's block generator would demand a block for the mid
  itself and fail Z23. The fix is a second, `all_nodes` resource at a distinct
  path that arrives under the bare name.
  * PROPOSED CODE -- `zimpl.mid_missing_inner_subprob_ids`
  * PROPOSED POINTER -- `/topology/nodes/<mid>/services/priceMaster/dataRefs`

---

### Group E -- the resource path

---

**Z35. `side_declaration` requires at least one declaration.**

* ENFORCING SITE -- `pf_problem_input.schema.json`, `$defs/coupling`:
  ```
  "then": { "required": ["declarations"],
            "properties": { "declarations": { "minItems": 1 } } }
  ```
  (lines 684-692, condensed)
* ENFORCEMENT POINT -- codec (JSON Schema)
* CLASS -- CHECKED-BY-CODEC
* LANE(S) -- `run_resource.sh`, `run_nested.sh --mixed-lane`
* NOTES -- `authoring_convention` is the other mode and leaves symbol discovery
  to the conventions in Groups B and C. No resource fixture uses it; no price
  fixture uses `side_declaration` except the prompt pack's own examples.

---

**Z36. A declaration of `kind: variable` whose `couplingKey` is exactly `epigraph` is the epigraph binding, not a shared column.**

* ENFORCING SITE -- `pf_ProblemGraph_Builder.cpp`, `build()`:
  ```
  if (declaration.couplingKey == "epigraph")
  {
      epigraphSymbol = declaration.parentSymbol;
      continue;
  }
  ```
  (lines 1286-1290)
* ENFORCEMENT POINT -- graph builder
* CLASS -- CHECKED-AT-RUNTIME (a transform, not a refusal)
* LANE(S) -- `run_resource.sh`, `run_nested.sh --mixed-lane`
* NOTES -- the `continue` is what keeps `pf_theta` out of
  `coupling_master_names`, and therefore out of every published allocation.
  Publishing it would fix the master's own recourse variable in a child model
  that does not declare it. The spelling `epigraph` is a MAGIC STRING with no
  schema constant behind it; a declaration keyed `epigraph_var` is treated as
  an ordinary shared column and the failure is a child refusing an unknown
  column (Z43).

---

**Z37. The epigraph symbol defaults to `pf_theta`, and a model's own declaration wins.**

* ENFORCING SITE -- `pf_ProblemGraph_Builder.cpp`, `recourseCostIsPromoted()`:
  ```
  if (epigraphSymbol.empty()) epigraphSymbol = "pf_theta";
  ```
  (line 568; the canonical spelling is
  `pf_BendersCuts.h:86  inline const char* pf_BendersThetaName() { return "pf_theta"; }`)
* ENFORCEMENT POINT -- graph builder and RMP setup
* CLASS -- CHECKED-AT-RUNTIME
* LANE(S) -- `run_resource.sh`, `run_nested.sh --mixed-lane`
* NOTES -- the in-code note records that the two levels resolve the symbol "by
  the same two routes ... in the same order, so the two levels cannot disagree
  about WHICH column they are talking about." `pf_BendersMaster` synthesizes
  the column when the master model does not declare it; `Pf_004b.zpl` and
  `M_rmp.zpl` both declare it and the declaration wins.

---

**Z38. Both coupling vocabularies travel, and the CHILD translates.**

* ENFORCING SITE -- `pf_ProblemGraph_Builder.cpp`, `build()`:
  ```
  subproblem->second->addAttribute(prefix + "coupling_master_names", masterNames);
  subproblem->second->addAttribute(prefix + "coupling_child_names", childNames);
  ```
  (lines 1310-1311; the master gets `coupling_master_names` only, line 1308)
* ENFORCEMENT POINT -- graph builder, consumed at subproblem setup
* CLASS -- CHECKED-AT-RUNTIME
* LANE(S) -- `run_resource.sh` (names differ on purpose: `y1,y2`/`z1,z2` at the
  master, `g1,g2` at both robots), `run_nested.sh --mixed-lane` (names SHARED
  on purpose, so that sharing is not a special case)
* NOTES -- the child is the only process holding both halves of the pair, so
  the child is where `translateAllocationToChildNames()` runs. A cut must come
  back in the MASTER's names or it would install a row over columns the master
  does not carry.

---

**Z39. Coupling symbols are joined with `|`, never a comma and never a space.**

* ENFORCING SITE -- `pf_ProblemGraph_Builder.cpp`, `build()`:
  ```
  if (!masterNames.empty()) { masterNames += "|"; childNames += "|"; }
  ```
  (line 1298)
* ENFORCEMENT POINT -- graph builder
* CLASS -- **UNCHECKED** (the JOIN is done; nothing validates the SYMBOLS)
* LANE(S) -- `run_resource.sh`, `run_nested.sh --mixed-lane`
* NOTES -- the in-code note is a measurement, not a caution: *"pf_GraphMap
  serializes the distributed graph as a CSV whose entries are split on ',' and
  whose two tokens are split on whitespace, so a comma (or a space) inside an
  attribute VALUE terminates the entry and the loader fails mid-module.
  Measured, not assumed: the first pf004b run aborted the OverallProblem
  service with 'The state is st_MOD_SUB, but firstToken = y2'."* The schema
  constrains `parentSymbol`/`childSymbol` only to `minLength: 1`, so a symbol
  containing `|`, `,` or a space is spellable and destroys the distribution.
  * PROPOSED CODE -- `coupling.symbol_unserializable`
  * PROPOSED POINTER --
    `/topology/boundaries/<id>/coupling/declarations/<n>/parentSymbol`

---

**Z40. A boundary's two coupling vocabularies must be the same length.**

* ENFORCING SITE -- `pf_SubprobService_Solver_Manager.cpp`,
  `setupResourceSubproblem()`:
  ```
  "A resource boundary's two coupling vocabularies are different lengths, so "
  "an allocation could not be translated without guessing.");
  ```
  (lines 3397-3398)
* ENFORCEMENT POINT -- subproblem setup
* CLASS -- CHECKED-AT-RUNTIME
* LANE(S) -- `run_resource.sh`
* NOTES -- unreachable from a well-formed document, because the schema
  requires both symbols on every declaration and the builder appends to both
  lists together. It guards the WIRE rather than the document.

---

**Z41. A resource subproblem must declare at least one coupling variable.**

* ENFORCING SITE -- `pf_SubprobService_Solver_Manager.cpp`,
  `setupResourceSubproblem()`:
  ```
  "A resource subproblem has no coupling variables, so every cut it produced "
  "would be a constant and would bound nothing.");
  ```
  (lines 3414-3415)
* ENFORCEMENT POINT -- subproblem setup
* CLASS -- CHECKED-AT-RUNTIME
* LANE(S) -- `run_resource.sh`
* NOTES -- an epigraph-only boundary satisfies Z35 (one declaration) and fails
  here, because Z36 removes the epigraph from the coupling proper. That
  asymmetry is a document error the codec could catch and does not.

---

**Z42. Every declared child coupling name must be a column of the compiled child model.**

* ENFORCING SITE -- `pf_SubprobService_Solver_Manager.cpp`,
  `setupResourceSubproblem()`:
  ```
  "A declared coupling variable is not a column of the compiled subproblem model.");
  ```
  (line 3435)
* ENFORCEMENT POINT -- subproblem setup
* CLASS -- CHECKED-AT-RUNTIME
* LANE(S) -- `run_resource.sh`, `run_engines.sh --lane pfe004h`
* NOTES -- **REFUSED, not skipped**, and the in-code note says why: "a coupling
  name the model does not declare means the document and the model disagree,
  and every cut derived under that disagreement would be wrong in a way the
  master cannot detect." The lookup consults the MPS column names first and the
  `.tbl` full-name aliases second, never over them
  (`pf_TblFullNameToMpsName`, lines 3369-3380). There is NO equivalent check on
  the master side for `parentSymbol`.

---

**Z43. A resource subproblem's model must be continuous -- the DOCUMENT proxy.**

* ENFORCING SITE -- `pf_ProblemInput.cpp`, `validateProblemSemantics()`:
  ```
  if (service.role == pf_ServiceRole::ResourceSubproblem &&
      (service.solver.engine == pf_SolverEngine::Cbc ||
       service.solver.engine == pf_SolverEngine::Symphony ||
       service.solver.engine == pf_SolverEngine::Dip))
  ```
  (lines 3601-3604; code `problem.integer_resource_recourse`)
* ENFORCEMENT POINT -- codec
* CLASS -- CHECKED-BY-CODEC
* LANE(S) -- pinned by `inventoryIntegerRecourse()` in
  `tests/unit/pf_RefusalInventory_Tests.cpp`
* NOTES -- a PROXY, and the memo says so. It refuses an integer-capable ENGINE
  selection, which is the document declaring an integer recourse. It cannot
  see the model. Note that `highs` is integer-capable
  (`backend.caps.mip: true` in the capability snapshot) and is NOT in this
  list, while it IS legal at `resourceSubproblem`; `pfe004h` runs it and Z44
  is what actually holds.

---

**Z44. A resource subproblem's model must be continuous -- the COMPILED-MODEL check.**

* ENFORCING SITE -- `pf_SubprobService_Solver_Manager.cpp`,
  `setupResourceSubproblem()`:
  ```
  for (int column = 0; column < mps.getNumCols(); ++column)
  { if (!mps.isInteger(column)) continue; ++integerColumns; ...
  ```
  (lines 3331-3340, condensed; the refusal at 3346-3355 names the offending
  column and prints `PF_RESOURCE_REFUSED`)
* ENFORCEMENT POINT -- subproblem setup
* CLASS -- CHECKED-AT-RUNTIME
* LANE(S) -- `run_resource.sh` (which asserts the positive
  `continuous recourse confirmed` line for both robots)
* NOTES -- **the authoritative one.** A document may honestly select `clp` and
  supply a model with `var y binary` in it, and only the compiled model reveals
  that. [`benders_binding.md`](benders_binding.md) s7.2 states the guarantee
  split explicitly: the document rule is evidence about the ENGINE SELECTION,
  the runtime line is evidence about the MODEL.

---

**Z45. Under a price-directed parent the recourse must be pure feasibility -- the DOCUMENT proxy.**

* ENFORCING SITE -- `pf_ProblemGraph_Builder.cpp`, `build()`:
  ```
  "boundary.recourse_cost_not_supported",
  pf_RecourseCostPromotionRefusalText());
  ```
  (lines 1252-1253; the text is `pf_ResourceDrive.cpp:193-199` and reads in
  part "the epigraph variable must carry a zero objective coefficient in the
  inner master model")
* ENFORCEMENT POINT -- graph builder
* CLASS -- CHECKED-BY-CODEC
* LANE(S) -- pinned by `inventoryRecourseCostPromotion()` in
  `tests/unit/pf_RefusalInventory_Tests.cpp`
* NOTES -- a PROXY over MODEL TEXT: `pf_ModelObjectiveMentionsEpigraph()`
  strips Zimpl comments (tracking quotes, so a `#` inside a string is not a
  comment) and searches the objective statement for the epigraph symbol. It
  catches the case an author writes deliberately and nothing else.

---

**Z46. Under a price-directed parent the recourse must be pure feasibility -- the COMPILED-MODEL check.**

* ENFORCING SITE -- `pf_RmpService_Solver_Manager.cpp`:
  ```
  const double thetaCost = m_BendersMaster_ptr->thetaObjectiveAsAuthored();
  if (thetaCost != 0.0)
  ```
  (lines 6829-6830, under the comment "This is the AUTHORITATIVE check", 6825)
* ENFORCEMENT POINT -- RMP setup (a mid's inner campaign)
* CLASS -- CHECKED-AT-RUNTIME
* LANE(S) -- `run_nested.sh --mixed-lane`
* NOTES -- the pair Z45/Z46 is the same document-proxy / compiled-model split
  as Z43/Z44, on the other rule. Both memos name it as the pattern.

---

**Z47. Only one resource shape executes.**

* ENFORCING SITE -- `pf_ProblemGraph_Builder.cpp`,
  `resourceBoundaryIsExecutable()`:
  ```
  if (boundary.paradigm != pf_DecompositionParadigm::ResourceDirected) return false;
  if (boundary.binding != pf_DecompositionBinding::Benders) return false;
  ...
  if (child->second.role != pf_ProblemNodeRole::Subproblem) return false;
  ```
  (lines 592-603, condensed; the composed case at 627-629 additionally requires
  a PRICE-directed boundary above, a MID parent, and
  `!recourseCostIsPromoted(...)`)
* ENFORCEMENT POINT -- graph builder
* CLASS -- CHECKED-BY-CODEC (as a runtime-compatibility NOTE, refused at
  submit)
* LANE(S) -- `run_resource.sh`, `run_nested.sh --mixed-lane`; the refusing
  branches pinned by `inventoryNestedResourceTree()` and
  `inventoryResourceOverPriceMid()` in
  `tests/unit/pf_RefusalInventory_Tests.cpp`
* NOTES -- this is the authoring frontier for the resource path, and the
  survey's frontier table restates it row by row. A document failing any
  condition is VALID and is declined at submit rather than mis-executed.

---

### Group F -- the compile contract

---

**Z48. The RMP compiles with `-n cf`; a subproblem does not.**

* ENFORCING SITE -- `pf_RmpService_Solver_Manager.cpp`, `setupRmp()`:
  ```
  zimplRequest.conNameFormat = pf_ZimplConNameForm::Full;
  ```
  (line 2003) versus `pf_SubprobService_Solver_Manager.cpp`, `setupSubprob()`:
  ```
  zimplRequest.conNameFormat = pf_ZimplConNameForm::Default;
  ```
  (line 1430)
* ENFORCEMENT POINT -- RMP setup / subproblem setup
* CLASS -- CHECKED-AT-RUNTIME (a setting, not a refusal)
* LANE(S) -- every lane; both formats are pinned as fixtures by
  `tests/fixtures/zimpl_parity/rmp_pf002` (`-t mps -n cf`) and
  `sub_pf002` (`-t mps`)
* NOTES -- `Full` is what makes Zimpl emit the constraint-name detail Z21 and
  Z22 read; the subproblem never generated blocks and never needed it. The
  authoring consequence is indirect but real: the `.tbl` full names a master's
  rules depend on exist only at the master, so the same model text compiled at
  a child produces different names.

---

**Z49. Duplicate logical file names collapse LAST-WINS.**

* ENFORCING SITE -- `pf_RmpService_Solver_Manager.cpp`, `setupRmp()`:
  ```
  pf_ZimplSeam::addOrReplaceVirtualFile(
      zimplRequest.dataFiles, assocSubprobFile_it->fileName, assocSubprobFile_it->fileContent);
  ```
  (lines 1995-1998; the same call at
  `pf_SubprobService_Solver_Manager.cpp:1422-1425`)
* ENFORCEMENT POINT -- RMP setup / subproblem setup
* CLASS -- CHECKED-AT-RUNTIME (a transform, not a refusal)
* LANE(S) -- every lane
* NOTES -- [`pf_zimpl_seam.md`](pf_zimpl_seam.md) s1.3 records why: the graph
  hands the same data file over once per associated subproblem, and the removed
  filesystem code let each write overwrite the previous one. The facade rejects
  a request carrying two files of one name, so the collapse is required rather
  than convenient. Combined with Z19 this means two resources at different
  paths but one bare name silently become one.

---

**Z50. The entry file name reaches the MPS `NAME` field.**

* ENFORCING SITE -- `tests/fixtures/zimpl_parity/rmp_pf002/case.env`:
  ```
  # The entry file is named relative to the working directory because the MPS NAME
  # field is the first 8 characters of the filename AS TYPED (ratmpswrite.c:184);
  # an absolute path would change the output bytes.
  ```
* ENFORCEMENT POINT -- solve time (the compile)
* CLASS -- **UNCHECKED**
* LANE(S) -- `tests/tools/zimpl_parity.sh` (both cases pin the bytes)
* NOTES -- the goldens read `NAME            Pf.zpl` and
  `NAME          10058.zp`. The RMP's entry name is
  `getRmpSourceCodeFile()`, which the builder set from the document's
  `source.file` basename, so RENAMING A MODEL FILE MOVES BYTES a parity check
  compares. The subproblem's entry name is `<serviceId>.zpl`, minted by the
  service and independent of the document.
  * PROPOSED CODE -- (none; a checker INVARIANT, not a document rule)
  * PROPOSED POINTER -- --

---

**Z51. A subproblem's source gets a trailing newline appended.**

* ENFORCING SITE -- `pf_SubprobService_Solver_Manager.cpp`, `setupSubprob()`:
  ```
  entryFile.bytes = m_SubprobToSolve_ptr->getSubprobSourceCode();
  entryFile.bytes += "\n";
  ```
  (lines 1398-1399)
* ENFORCEMENT POINT -- subproblem setup
* CLASS -- CHECKED-AT-RUNTIME (a transform, not a refusal)
* LANE(S) -- every lane
* NOTES -- the in-code note is load-bearing for AG1: *"The removed write was
  'outFile << ... << std::endl', so the trailing newline is part of the bytes
  Zimpl used to see and has to stay part of them here -- the request digest and
  the goldens both depend on it."* THE RMP SIDE DOES NOT DO THIS
  (`pf_RmpService_Solver_Manager.cpp:1978` passes `getRmpSourceCode()`
  unchanged), so any parity oracle must reproduce the asymmetry exactly.

---

**Z58. A free recourse column of a resource subproblem must be bounded by its rows on at least one side.**

* ENFORCING SITE -- `pf_SubprobService_Solver_Manager.cpp`,
  `setupResourceSubproblem()`, after the linking system is built:
  ```
  "A recourse column of the resource subproblem has no bound on either side, its own or one its rows "
  "imply over the coupling columns' declared bounds, so no optimality cut can take its term."
  ```
* ENFORCEMENT POINT -- subproblem setup
* CLASS -- CHECKED-AT-RUNTIME
* LANE(S) -- none; the bounds and the cut are pinned by `pf_FreeRecourseColumnGetsItsCut`
  (`tests/unit/pf_BendersCuts_Tests.cpp`, case `free_column`)
* NOTES -- a recourse column with no bound of its own (free) enters an optimality
  cut at the bounds the subproblem's rows imply for it over the other columns'
  bounds and the coupling columns' DECLARED bounds (`pf_ImplyRecourseBounds`,
  propagated through the rows and rounded outward; read at setup, before any
  allocation fixes the coupling columns). Those bounds hold at every allocation
  the declared bounds admit, and outside them the subproblem has no point, so
  the cut stays valid at every allocation. A free column whose rows bound it on
  neither side could enter a cut only where its reduced cost is exactly zero,
  which a multiplier in double precision rarely gives (cost 3 over the entry
  0.1: no double u has u x 0.1 = 3), and every such round would answer nothing:
  the document is refused at setup instead, the column named
  (`recourse_column=`). Give the column a bound, or bound the coupling columns
  its rows hold it to. A column with a bound of its own keeps it, and the
  cut's repair of its multipliers is unchanged.

---

## Part 3. WHAT THIS DOCUMENT IS NOT

**It is not a Zimpl tutorial.** Nothing here explains `set`, `param`, `var`,
`subto` or `forall`; the Zimpl manual does that, and this memo assumes a model
that already compiles standalone. Every rule here is about what PlasticFog does
to a model that compiles, and about what it needs a model to have said.

**It is not a schema.** `pf_problem_input.schema.json` is the wire contract and
is frozen for the AG campaign (plan decision A13). Where a rule here is
enforced by the schema the row says so; where it is enforced by C++ semantic
validation the row names the code and the pointer.

**It is not the reviewer.** Every `UNCHECKED` row above is a statement about
this tree at commit `40b0822`, not a specification. The PROPOSED CODE and
PROPOSED POINTER on each are AG0's proposals under plan decision A4; AG1 and
AG2 pin the spellings, and are free to overrule a proposal, merge two rows, or
decline one as not worth checking. Nothing in this memo is adopted into any
ratchet: [`ag_campaign_schema.md`](ag_campaign_schema.md) s3 lists them as
PROPOSED and nowhere else.

**It is not exhaustive about the runtime.** It covers the authoring surface --
what a model must say. It does not cover the pricing protocol, the cut algebra,
the state machines, or the failure policies, each of which has its own memo.
