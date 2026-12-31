# `docs/authoring/` -- writing a PlasticFog problem definition

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

The user-facing half of the authoring campaign. Everything else in
`docs/design/` says why the machinery is shaped as it is; these four pages say
**what you write, how you check it, and what this build will run.**

| Page | Read it when |
|---|---|
| **[`authoring_guide.md`](authoring_guide.md)** | **Start here.** What a [problem definition](https://stanmanwplan.github.io/PlasticFog/glossary/#problem-definition) is, the three routes to writing one, the two-gate loop, and what each gate proves, unsupported versus unproven, the four known limits, which Zimpl features run, the inline naming rules, engines by role, and a ten-step walkthrough of a first definition |
| **[`codes.md`](codes.md)** | The validator refused you. Every code, its pointer form, and a one-line repair |
| **[`agent_skill.md`](agent_skill.md)** | You want a coding agent to do the loop. **Point your agent at this file** |
| **[`evaluation_protocol.md`](evaluation_protocol.md)** | You are running the cross-model evaluation of the [prompt pack](https://stanmanwplan.github.io/PlasticFog/glossary/#prompt-pack), or reading its numbers |

---

## The agent skill is OPT-IN, by path

**[`agent_skill.md`](agent_skill.md)** becomes active because a human says
"follow `docs/authoring/agent_skill.md`", and it stops being active the moment
they stop saying so. **There is no root instruction file in this repository and
none is created** -- no `CLAUDE.md`, no `AGENTS.md` -- so nothing here directs an
agent that was not pointed at it.

## Nothing in this repository calls a model

Not a test, not a tool, not a [lane](https://stanmanwplan.github.io/PlasticFog/glossary/#lane). `tests/promptpack/run_conformance.sh` greps
`promptpack/` and `tests/promptpack/` for the shapes a model call takes and turns
red if it finds one. The prompt pack is text that a person or an agent gives to
a model somewhere else; the cross-model evaluation is a human activity run
outside this tree; `tools/authoring_eval/score.sh` scores what comes back and
calls nothing.

## The rest of the instrument

| Where | What |
|---|---|
| `promptpack/` | the pack itself: the core protocol, the two schemas, the generated [capability snapshot](https://stanmanwplan.github.io/PlasticFog/glossary/#capability-snapshot), the five mode files, ten worked triples, and the repair protocol |
| `tests/promptpack/eval/requests/` | the fourteen held-out evaluation requests, one per mode-and-shape cell, each with a [hand oracle](https://stanmanwplan.github.io/PlasticFog/glossary/#hand-oracle) |
| `tools/authoring_eval/score.sh` | the scorer: envelope, [codec](https://stanmanwplan.github.io/PlasticFog/glossary/#codec), deep, and optionally agree, into one table and one histogram |
| `tests/e2e/run_document.sh` | the document lane: runs any deep-valid definition end to end, and with `--agree` checks it against its own assembled monolith |
