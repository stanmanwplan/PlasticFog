# The authoring route

This page is for a reader who brings a model written elsewhere, in AMPL or
another algebraic modeling language, and wants it to run on PlasticFog. It
says what the route is, what checks its result, and what only you can check,
what it does with each part of your model, and how to read the answer back in
your model's terms. [Problem definitions, four ways](four-ways.md) follows one
small model through the route, and [Authoring with a language model](llm-authoring.md)
describes the [prompt pack](../glossary.md#prompt-pack).

## What the route is

PlasticFog runs a [problem definition](../glossary.md#problem-definition): one
document that holds the models, written in Zimpl, the data, and the tree of
services. Nothing in PlasticFog reads AMPL. The route is a translation: a
language model reads your model and writes a problem definition from it, under
the [prompt pack](../glossary.md#prompt-pack), a set of instructions and worked
examples that PlasticFog ships for each kind of input. For a model in another
modeling language, the pack's mode is `foreign_aml`.

Three checks then judge the result. Two are the
[gates](../glossary.md#gate): the [codec](../glossary.md#codec) gate checks the document, and the [deep
gate](../glossary.md#deep-gate) compiles every model as the services would. The third is the [agreement](../glossary.md#agreement)
check, below. None of them reads your original model.

**The translation sends your model to a model service.** The route works by
giving your model, its data, and the pack to a language model. Wherever that
model runs, your model and your data go there. Decide what a confidential model
may be sent to before you use the route.

## What the agreement check compares, and what only your solve catches

The agreement check runs the definition decomposed, then assembles the same
definition into one [single assembled model](../glossary.md#single-assembled-model),
solves that with one solver, and compares the two objectives. It shows that the
decomposition solved the problem the definition states.

It cannot show that the definition states your problem. A translation that
dropped a row, changed a coefficient, or read a set wrongly gives a definition
whose decomposed run and single model agree on the wrong problem. Only an
answer worked out apart from the definition catches that: your own model,
solved in your own system, with its objective compared with the run's. Where
you know the optimum, give it to the check with `--expect`, and the check
compares the run with it too. [Problem definitions, four
ways](four-ways.md#checking-and-running-each) shows what the check prints.

## What the route does with your model

The pack's `foreign_aml` mode tells the language model what to translate and
what to refuse. These are its instructions. No list of constructs was measured
against a set of models.

**Translated directly:** sets, aliases, subsets, and index tuples; scalar and
indexed parameters; linear expressions and linear constraint families with
quantifiers; variable bounds and integrality; and a constraint included on a
condition the data decides. Your names are kept.

**Refused, and named, never approximated:** nonlinear terms (products of
variables, powers, exponentials, logarithms); complementarity constraints;
constraint-programming globals such as `alldifferent`; stochastic extensions;
solver callbacks, lazy constraints, and user cuts; semi-continuous variables and
special ordered sets, unless the source also states a linear equivalent; and
sets or control flow that depend on data arriving after the model is built.
Each is either refused, or dropped with a warning that names it and quotes its
line. These are the language model's instructions, and nothing behind them
refuses a nonlinear objective: the model compiler drops a quadratic term
without a word ([The problems it solves](../getting-started/what-fits.md#the-problems-it-solves)).
Read the answer's model for one before you submit it.

**What the mode does not name.** Statements that drive a solve rather than
state a model (`solve`, `let`, loops, repeated solves, `display`) have no
translation. The radio station's `solve;` was dropped with a warning. The mode
has no rule of its own for AMPL tables, suffixes, double inequalities, or free
variables: the language model decides, and the gates judge what it wrote.

**A variable's bounds.** In AMPL a variable is free unless its declaration
bounds it; in Zimpl it is at least 0 unless its declaration says otherwise. A
translation that leaves a free variable's declaration as it was makes it
nonnegative: write `>= -infinity` for a free variable
([Zimpl language reference](zimpl-language.md#variables)).

**A maximization.** The mode translates an objective's sense. PlasticFog
minimizes only: every submission and every dry run refuses a `maximize`
(`zimpl.maximize_unsupported`). Negate the objective before you translate, or
ask the translation to ([Known
issues](../known-issues.md#maximize-in-the-prompt-packs-ampl-mode)).

**The solver and its settings.** `option solver cbc` becomes the engine of the
leaves where PlasticFog has that engine, and a price-directed master always runs
COIN-OR's Decomposition for Integer Programming framework (DIP). A solver PlasticFog lacks is a choice the language model must make
or ask about. Tolerances, gaps, and other options may be carried into a
definition's `solver.options`, and no engine reads them: the deep gate says so
in an advisory for each service's block, `solver.options_inert` ([Known
issues](../known-issues.md#settings-that-are-accepted-and-not-applied)).

**Data.** The mode keeps your split between model and data: the model goes in
`resources.models`, the data in `resources.data` in Zimpl's data format.
Generated definitions carry their data inline, but a definition can read the
data from your own files instead: a data entry whose `source` is
`{"file": "<name>"}` is read from the directory given as `--source-root`. Each
file is at most 16 MiB, and every number in it at most six significant digits
([The limits that decide whether a model fits](../getting-started/what-fits.md#the-limits-that-decide-whether-a-model-fits)).

## The decomposition, and the hint

A model written to be solved whole rarely says how it splits. The pack treats
translating the language and finding the decomposition as two problems. Its
test for the second: a constraint family that spans more than one value of the
candidate block index stays at the master, and a family indexed only by it is a
block family. A model in which no family spans two blocks has no decomposition,
and the translation should make one node.

If you know your split, say so in a `pf-hint` block after your model:

```text
hint:       decomposition
version:    1
paradigm:   price_directed | resource_directed
binding:    dantzig_wolfe | benders
blockIndex: <the index that separates the blocks>
masterRows: <constraint families that stay at the master>
blockRows:  <families that split, one block per blockIndex value>
blocks:     <the blockIndex values, one block each>
linking:    <masterSymbol> -> <childSymbol>
```

`hint` and `version` are required, and every other field is optional. A hint is
a proposal: the language model is told to check it against the model (that the
families it calls linking span more than one block, that the families it splits
are indexed by the block index, and that the decomposition architecture is one
PlasticFog runs), then to adopt it and record that in the answer's
`assumptions`, or to decline it there with the reason. Without a hint, the
language model applies the test above and records the split it chose; a request
that asks for questions instead is answered with a question about the split. The
radio station has two blocks; how a hint or the test scales to a model of many
blocks has not been measured.

## Service ids, and reading the answer back

**The ids in a generated definition stand in for yours.** A generated
definition places its services by the repository's own ids: the master 1038 and
the leaves 10058 and 10048. They are the ids of the directories the
repository ships, so the definition runs on a deployment staged from them. To
run it on services of your own, change each `placement.explicit.serviceIds` to
your service's id, and change every data file that names an id in the same
way: the file of children's ids (`subprobs.data`) is rewritten from the
placements at submission, and any other map of ids, such as the AMPL answer's
`studio_services.data`, is yours to change. Ids also appear in row and column
names, so keep your own numeric indices out of their values
([The limits that decide whether a model fits](../getting-started/what-fits.md#the-limits-that-decide-whether-a-model-fits)).

**Reading the answer back.** The answer names each column as the compiled
model names it, and a name longer than eight characters is cut: a stem, `@`,
and the column's number in the order the model creates its columns, counted
from 0 and written in hexadecimal. The radio station's answer names `AIR$10@0`
and `AIR$10@3`, the first and the fourth of its four `AIR` columns in the order
of `formats.data`: studio A live and studio B taped. Read a value back by that
number. The definition's `execution.results.variableFilter` keeps the columns
whose names begin with a name it lists, and keeps a cut name by its stem. An
answer carries at most 50,000 column values. A maximization translated as the minimization of its negation
reports the negated value: negate the objective and the bound to read them as
yours.

**The whole model, to solve with your own solver.** Two routes write it.
`pf_App --problem <definition> --source-root <dir> --dry-run --deep --monolith <file>`
writes the single assembled model as Zimpl, with the data files it reads; Zimpl turns it into an LP or Mathematical Programming System (MPS) file for any
solver, and its MPS writer keeps six
significant digits. The key `pf.oracle.dump_dir` names a directory where the
root writes the model it solved, its [gathered model](../glossary.md#the-gathered-model), once a run, as an MPS file
from the COIN-OR library's writer, with a file beside it that names each
block's rows and columns. That writer's fixed-width fields hold about eleven
significant digits of an ordinary value and seven of a very large or very small
one.

## The radio station's two definitions

`examples/radio_station/` holds the station twice. `radio.problem.json` places
each service by its id: the form both gates take, since the deep gate needs ids,
and the form that runs on services already started. `radio_spawn.problem.json`
places each service by `spawn`: the form the [workbench](../glossary.md#workbench)
deploys, starting and owning the services itself. The submission path refuses
the spawn form by name, because it starts nothing.

The two are one model: they differ in their names, their titles and
descriptions, one tag, and their placements, and their models and data are the
same text. This counts the lines that differ:

```bash
cd ~/dev/repos/resolvium_foundational_framework && diff <(python3 -m json.tool examples/radio_station/radio.problem.json) <(python3 -m json.tool examples/radio_station/radio_spawn.problem.json) | grep -c '^[<>]'
```

It prints `32`: the application's name, the problem's id, the title, the
description, the tag `spawn`, and the three placements, ids in one and `spawn`
in the other. No test compares the two files.

## The pack's size

A language model's whole input is the pack for its mode and then the request.
The packs' sizes at the release (measured on the tag):

```bash
cd ~/dev/repos/resolvium_foundational_framework && for m in natural_language mathematical_form foreign_aml legacy_zimpl patch; do bash tests/promptpack/build_pack.sh --mode $m --out /tmp/pack_$m.txt | grep TOTAL | sed "s/^ */$m /"; done
```

```
natural_language TOTAL      21786 words, 164038 bytes
mathematical_form TOTAL      11607 words, 82220 bytes
foreign_aml TOTAL      12818 words, 92485 bytes
legacy_zimpl TOTAL      12425 words, 87407 bytes
patch TOTAL      13888 words, 99704 bytes
```

The route's pack, `foreign_aml`, is 92,485 bytes. The natural-language pack is
the largest, because it carries four worked examples, each a request and its
answer. The language model holds the pack, your model, and its answer at once,
so a model with a large table of data leaves it less room: put the data in
files and name them, as above, rather than in the request.
