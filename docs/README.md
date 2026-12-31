# The documentation in this tree

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

The user documentation is published as a site,
<https://stanmanwplan.github.io/PlasticFog/>. Its sources are on the branch `documentation` of this repository.
This directory holds two kinds of page, and it matters which kind a page is.

A **reference page** says what the code does now. It is kept current with the
code, and a sentence in it that disagrees with the code is a defect of the
page.

A **record** was written when a part was designed, built, or closed, and it
keeps its history: the names of the development steps, their dates, their
rulings, the numbers as they stood then. A record's figures are those of its own
date and build, and they are not brought to the release. A record is corrected
where a review finds that the code has moved, but it is not rewritten, and some
sentences of the records still describe an earlier state: the site's
known-issues page counts them among the known issues. Read a record for why a
part is shaped as it is, and read a reference page for what it does.

The records are kept as they were written during development. They name work
packages, findings, dates, and commits of the development repository, which the
public repository does not hold. The names of the development machines in them
have been replaced by neutral ones: host A, host B, and host C. The one network
address that they give, `10.255.255.254`, is the address that the Windows
Subsystem for Linux (WSL2) gives every Linux guest, not a machine's own.

## Reference pages

| page | what it is the reference for |
|---|---|
| `configuration/keys.md` | every `pf.*` [configuration key](https://stanmanwplan.github.io/PlasticFog/glossary/#configuration-key) in one table: its kind, its default, what was measured for it |
| `configuration/correctness_contract.md` | what a [results document](https://stanmanwplan.github.io/PlasticFog/glossary/#results-document) says, the rules that keep an answer true, the [honest end](https://stanmanwplan.github.io/PlasticFog/glossary/#the-honest-end) at a limit, the tolerances, the trust model |
| `configuration/oracle_and_engines.md` | how a [campaign](https://stanmanwplan.github.io/PlasticFog/glossary/#campaign) proves in one round, the integer case, the engines, and the GPU at the root |
| `configuration/transport_and_hosting.md` | discovery, the data transport, the hosting waits, two hosts |
| `authoring/README.md`, `authoring_guide.md`, `codes.md`, `evaluation_protocol.md`, `agent_skill.md` | writing a [problem definition](https://stanmanwplan.github.io/PlasticFog/glossary/#problem-definition), the codes a validator answers with, how a generated definition is judged |
| `install/INSTALL_WITH_CLAUDE_CODE.md` | the prompt that has Claude Code walk a machine through the installation |
| `design/install_from_scratch.md` | the installation, step by step; its Appendix A says where it was proven |
| `design/env_foundational_framework.template.sh` | the environment script the installation copies into place |
| `design/test_suite.md` | the suite: its totals, and every registered test and [lane](https://stanmanwplan.github.io/PlasticFog/glossary/#lane) with what it sets up, exercises, and checks |

## Records

Dated statements of the whole:

| page | what it records |
|---|---|
| `capability_statement.md` | what was verified, refused, and open at one commit, named at its head |
| `forward_ledger.md` | the open work as it stood beside that statement |
| `design/tf_ledger.md` | the ledger of the test-and-fix track: every item, its evidence, and its status, to the release tag |
| `design/pre_release_ledger.md` | the same ledger continued from the release tag |
| `design/source_tree_first_assembly.md` | how this source tree was first assembled, and from which archives |

Design memos, one for each part, each written when the part was built:

| part | pages under `design/` |
|---|---|
| the state machine, the [failure policy](https://stanmanwplan.github.io/PlasticFog/glossary/#failure-policy), the control plane | `DESIGN_STATE_MACHINE.md`, `DESIGN_FAILURE_POLICY.md`, `control_plane.md`, `pf_commands_ownership.md`, `generalized_verb_attachment.md`, `resource_machine_rows.md` |
| nested and mixed decomposition | `mid_node_runtime.md`, `mixed_composition.md`, `benders_binding.md`, `benders_cut_algebra.md`, `dip_batch_pricing_memo.md` |
| readiness, teardown, and shared state | `readiness_barrier.md`, `dds_teardown.md`, `shared_object_rule.md`, `chaos_mode.md`, `wire_rename_and_reservation.md` |
| updates to a running system | `spot_updates_runtime.md` |
| the engines | `engine_seam.md`, `engine_highs.md`, `engine_runtime.md`, `engine_cuopt.md`, `engine_roles_guarantees.md`, `engines_close.md` |
| [speculative farming](https://stanmanwplan.github.io/PlasticFog/glossary/#farming) | `speculative_farming.md`, `rider_timeouts.md`, `speculative_farming_user_guide.md` (a user's guide as it was written when the mechanism was built; the published site's pages on speculative farming are the user documentation) |
| the [workbench](https://stanmanwplan.github.io/PlasticFog/glossary/#workbench) and the [conductor](https://stanmanwplan.github.io/PlasticFog/glossary/#conductor) | `workbench_contract.md`, `conductor_control_api.md`, `deployment_supervisor.md`, `run_policies_results_plane.md`, `workbench_close.md` |
| Zimpl and the model compiler | `zimpl_inprocess_survey.md`, `pf_zimpl_compiler.md`, `pf_zimpl_seam.md`, `zimpl_authoring_conventions.md`, `zimpl_feature_support.md`, `inline_models.md` |
| authoring and review | `authoring_survey.md`, `staging_units.md`, `staging_plan.md`, `deep_flag.md`, `reviewer_conformance.md`, `monolith_oracle.md`, `prompt_pack.md`, `corpus.md` |
| the schema's history, campaign by campaign | `capability_expansion_schema.md`, `capability_expansion_close.md`, `we_campaign_schema.md`, `we_campaign_close.md`, `sf_campaign_schema.md`, `sf_campaign_close.md`, `fr_campaign_schema.md`, `fr_campaign_close.md`, `ag_campaign_schema.md` |

`perf/README.md` describes the performance instances and their generator.
