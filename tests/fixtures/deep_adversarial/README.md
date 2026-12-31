# `tests/fixtures/deep_adversarial/` -- the deep reviewer's pin

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

One directory per case. Each holds a problem document, the models and data it
needs, an `EXPECTED` file naming the code AND the JSON Pointer the reviewer must
produce, and one README line saying what its single defect is.
`tests/tools/deep_inventory.sh` runs the REAL `pf_App --dry-run --deep` on each
one and asserts both halves; ctest registers it as `pf_DeepInventory`.

**EXPECTED mirrors `tests/promptpack/EXPECTED.tsv`'s format** -- tab-separated
`<code> <pointer>`, one line per required item -- because that file is how this
repository already pins a code together with a pointer, and two cases here share
a code so the pointer is what tells them apart. A line prefixed `!` is a
NEGATIVE expectation: the code must NOT appear.

**Nothing here is copied from a frozen fixture.** Every model is authored for
its case and is as small as the defect allows, so that what fails is the defect
and not the surrounding document. The one exception is `query_placement_control`,
which POINTS AT an existing fixture rather than copying it, and says so.

| Case | Its one defect | Expected |
|---|---|---|
| `syntax_error_leaf` | the leaf template writes `>>=` where Zimpl wants `>=` | `zimpl.compile_failed` at the LEAF model, `cause=syntax` (the MASTER reports it too, because it includes that template -- see the case's README) |
| `data_unresolved_leaf` | the leaf `read`s `absent.data`, which is declared on no service | `zimpl.compile_failed` at the LEAF model, `cause=data_unresolved` |
| `include_unresolved_master` | the master `include`s `No_Such_Child.zpl`, which is no child's template | `zimpl.compile_failed` at the MASTER model, `cause=include_unresolved` |
| `control_marker_codec` | an unmatched `#@begin_constraints` | the CODEC's `zimpl.marker_pairing`, and NEITHER `zimpl.compile_failed` NOR `zimpl.staging_failed` -- deep is never entered |
| `query_placement_control` | none. It is a VALID document whose placements are `query` | `placement.deep_requires_explicit` at each of the four bindings, and NO `zimpl.*` |
| `codec_epigraph_only_boundary` | the boundary's ONLY declaration is the epigraph | the CODEC's `coupling.epigraph_only_boundary` at the boundary's declarations, and NO `zimpl.compile_failed` |
| `codec_include_first_line` | the master's include is on line 1 | the CODEC's `zimpl.include_first_line` at the MASTER model, and NO `zimpl.compile_failed` |
| `codec_include_line` | the master's include carries no quotes | the CODEC's `zimpl.include_line` at the MASTER model, and NO `zimpl.compile_failed` |
| `codec_symbol_unserializable` | the child symbol is `g1,g2`: it contains a comma | the CODEC's `coupling.symbol_unserializable` at the declaration's `childSymbol`, and NO `zimpl.compile_failed` |
| `control_recourse_cost_codec` | a CONTROL: the mid's inner master gives `pf_theta` a nonzero objective coefficient on the mixed shape | `boundary.recourse_cost_not_supported` at the boundary, and NO `zimpl.recourse_cost_not_pure_feasibility` |
| `coverage_no_advisories` | none: `coverage_unproven_engine_level`'s document, run with `--no-advisories` (`case.flags`) | NO `coverage.unproven_shape`, and rc 0 |
| `coverage_unproven_engine_level` | none: the two level-2 leaves bind `highs`, legal and never run there by a lane | the advisory `coverage.unproven_shape` at each of the two leaves' engine, and rc 0 |
| `deep_data_unreachable` | the master reads `tariffs.data` and no child declares it | `zimpl.data_unreachable` at the root master's `modelRef` |
| `deep_mid_missing_inner_subprob_ids` | the mid's children declare no all_nodes `subprobs.data` | `zimpl.mid_missing_inner_subprob_ids` at the mid master's `dataRefs`, and NO `zimpl.compile_failed` |
| `depth_four_level_advisory` | none: a four-level price topology | the advisory `coverage.unproven_shape` at `/topology`, and NEITHER `topology.depth_limit` NOR `zimpl.compile_failed` |
| `maximize_master` | the master declares `maximize total` | `zimpl.maximize_unsupported` at the MASTER model, and NO `zimpl.compile_failed` |
| `monolith_unsupported_shape` | `coverage_unproven_engine_level` with every boundary's binding `lagrangian`, which the monolith assembler cannot express | `monolith.unsupported_shape` at the boundary's `binding`, under `--monolith` (`case.flags`) |
| `rule_block_unassigned` | the master spells its per-child id set inline instead of reading `subprobs.data` | `zimpl.block_unassigned` at the MASTER model |
| `rule_constraint_region_scope` | a per-child row (`sub000_009`) is declared inside the `#@begin_constraints` region | `zimpl.constraint_region_scope` at the MASTER model |
| `rule_integer_recourse_column` | robot B's recourse model declares `xb1` binary while the binding selects `clp` | `zimpl.integer_recourse_column` at robot B's model |
| `rule_objective_leaks_sibling_columns` | the master's objective has lost its `with <s> in subprob_ids` guard | `zimpl.objective_leaks_sibling_columns` at the CHILD model |
| `rule_row_spans_two_children` | a per-child row (`sub000_002`) is indexed over both child ids | `zimpl.row_spans_two_children` at the MASTER model |
| `rule_symbol_unresolved_child` | the boundary declares `childSymbol` `g9`, which robot B's model does not declare | `coupling.symbol_unresolved_child` at that declaration's `childSymbol` |
| `rule_symbol_unresolved_master` | the boundary declares `parentSymbol` `y9`, which the cell master's model does not declare | `coupling.symbol_unresolved_master` at that declaration's `parentSymbol` |
| `syntax_error_master` | the master writes `<==` where Zimpl wants `<=`, inside the constraint markers | `zimpl.compile_failed` at the MASTER model |
| `update_path_advisory` | none: an UPDATE (`case.update.json`) giving one leaf an options block, run through the update path | the advisory `solver.options_inert` at that leaf's `solver/options` |

## The cases' model sources: `file` and `inline`

Most cases carry their models as `file` sources beside the document, which is
what every lane fixture does. An **inline** model works as well: the graph
builder names an inline master's source file `Pf.zpl` and an inline child's
`<modelId>.zpl`, so an all-inline master reaches the compiler with an entry file
name (`tests/fixtures/pfi001/README.md`). Two cases carry every model inline --
`deep_mid_missing_inner_subprob_ids` and `depth_four_level_advisory` -- and
`deep_data_unreachable` carries inline data beside its file models.

## What a case does NOT do

It does not run a lane, open a socket, create a DDS participant or solve
anything. `pf_App --dry-run --deep` stops at the projection and compiles the
staged units in memory (`StorageMode` `MemoryOnly`), so a case is as cheap as a
unit test and is registered with the fast tool tests' labels.

## `zimpl.staging_failed` is pinned as UNREACHABLE, on purpose

The reviewer emits `zimpl.staging_failed` when the staging plan reports a master
group it could not assemble -- which, today, means an unmatched
`#@begin_constraints`. `control_marker_codec` is the case that would produce it,
and it does not: the codec refuses that document first, so `--deep` is never
entered. That is why the code appears here only as a NEGATIVE expectation. It is
kept in the reviewer rather than dropped because the plan can report the status
and a reviewer that dropped it on the floor would be lying by omission; the day
a document reaches the plan with an unassemblable master, the code is there to
say so.
