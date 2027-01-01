# Problem definitions, four ways

One small problem is written as a [problem
definition](../glossary.md#problem-definition) by hand in Zimpl, and then
generated in four ways from other statements of it — a model in AMPL, one flat
Zimpl model, a formulation written as mathematics, and a description in plain
words. Every definition is a file under `examples/radio_station/` in the source
tree. Each is accepted by both validation gates and runs to the same answer,
and each command below was run as it stands on a clean installation.

## The problem

A community radio station runs two studios off one night engineer, who gives
the building 5 hours a night. Each studio broadcasts in exactly one of two
formats:

| studio | format | cost | engineer-hours |
|---|---|---|---|
| A | live | 2 | 4 |
| A | taped | 6 | 2 |
| B | live | 3 | 4 |
| B | taped | 5 | 1 |

Of the four pairs, two need more than 5 hours. The cheaper of the other two is
A live with B taped: **the optimum is 7**, and it is the only pair at that
cost. Each studio's own cheapest format is live and the two together need 8
hours, so the studios cannot be solved apart: the sum of their separate
minima, 5, is better than the optimum and cannot be reached. That is what
makes the problem worth decomposing, and what makes 7 a test: a run that
failed to coordinate the studios could not land on it by accident.

## What every route arrives at

Wherever it starts, a definition of this problem says the same things:

- **three nodes**: the station, a [master](../glossary.md#master) that prices,
  and the two studios, its [leaves](../glossary.md#leaf), each a subproblem
  that answers with a column;
- **a master model** with the objective and, between the constraint markers,
  the one row the studios share, the engineer's hours;
- **a child template** with the row that is each studio's own, exactly one
  format, indexed by the studio's [service id](../glossary.md#service-id) so that the runtime can give each
  studio its row;
- **the data**, and which nodes receive it.

The [Zimpl reference](zimpl.md) has the conventions behind the second and the
third, and [Problem definitions](problem-definitions.md) every field of the
document.

## Written by hand, in Zimpl

`examples/radio_station/` holds the definition, `radio.problem.json`, two
models, and three data files. The master's model:

`examples/radio_station/Pf.zpl`:

```
# The radio station: the master of a price-directed decomposition over two
# studios that share one night engineer. The optimum is 7.
#
# A master model read from a file is named Pf.zpl.

# The service ids of this master's children. The same file tells the runtime
# which rows belong to which child, so the master reads the ids from it.
set subprob_ids := {read "subprobs.data" as "<1s>"};

# The shared resource: the engineer's hours in a night.
param engineer_hours := read "rmp.data" as "1n" use 1 comment "#";

# Each studio's formats, with what a format costs and the engineer-hours it
# takes.
set formats := {read "formats.data" as "<1s,2s>" comment "#"};

param format_cost [formats] := read "formats.data" as "<1s,2s> 3n" comment "#";
param format_hours[formats] := read "formats.data" as "<1s,2s> 4n" comment "#";

# AIR[s,f] is 1 when studio s broadcasts in format f.
var AIR[formats] binary;

# The objective travels into every child's model. The guard keeps a child from
# carrying its sibling's columns.
minimize night_cost:
  sum <s,f> in formats with <s> in subprob_ids do (format_cost[s,f] * AIR[s,f]);

#@begin_constraints
# The one row the studios share. Rows between the markers stay at the master,
# and a row named rmp_* belongs to the master's own block.
subto rmp_001:
  sum <s,f> in formats: (format_hours[s,f] * AIR[s,f]) <= engineer_hours;
#@end_constraints

# The child model, included by its file name on a line of its own.
include "studio_show.zpl";
```

The studios' template, which the master's last line includes:

`examples/radio_station/studio_show.zpl`:

```
# The rows of one studio: it broadcasts in exactly one format. The row is
# indexed by the studio's service id, which is how the runtime gives each
# studio its own row. The guard skips an id that has no formats.

subto sub000_001: forall <s> in subprob_ids with card({<s,f> in formats}) > 0 do
  sum <s,f> in formats: AIR[s,f] == 1;
```

`formats.data` holds the table above with each studio under its service id,
`rmp.data` the engineer's 5 hours, and `subprobs.data` the two service ids.

## The four generated definitions

The other four were not written by hand. Each starts from a statement of the
problem, `request.md` in its directory, and its `radio.problem.json` is the
document a language model returned for that request when it was given the
[prompt pack](llm-authoring.md#the-prompt-pack) for that kind of statement.
The pack is built for one of five input modes, four of which produce a
definition (the fifth, `patch`, produces an update to one), and the model's
whole input is the pack and then the request:

```bash
cd ~/dev/repos/resolvium_foundational_framework && bash tests/promptpack/build_pack.sh --mode natural_language --out /tmp/pack.txt && cat /tmp/pack.txt examples/radio_station/from_natural_language/request.md > /tmp/input.txt && wc -c /tmp/pack.txt /tmp/input.txt
```

The model answers with one JSON object. Its `payload.document` is the
definition; beside it the answer lists the assumptions it made and its
warnings. The definitions in the tree are the documents of the answers the
gates accepted, as they were returned: nothing in them was edited. All four
carry their models and their data inline, so each is one file.

| directory | the statement it starts from | the pack's mode |
|---|---|---|
| `from_ampl/` | a model in AMPL with its data, and a hint that names the decomposition | `foreign_aml` |
| `from_flat_zimpl/` | the problem as one Zimpl model for one solver | `legacy_zimpl` |
| `from_math/` | the formulation written as mathematics | `mathematical_form` |
| `from_natural_language/` | the problem in plain words | `natural_language` |

### From AMPL

The request is a model as it runs in AMPL today, with a hint: the author knows
how the model splits and says so.

`examples/radio_station/from_ampl/request.md`:

````
This is the model our station runs in AMPL today. We would like it on
PlasticFog, with each studio planned on its own machine. We already know how it
should split -- the hint is at the bottom.

```ampl
set STUDIOS;
set FORMATS;

param cost  {STUDIOS, FORMATS};
param hours {STUDIOS, FORMATS};
param engineer_hours;

var air {STUDIOS, FORMATS} binary;

minimize night_cost:
    sum {s in STUDIOS, f in FORMATS} cost[s,f] * air[s,f];

subject to Engineer:
    sum {s in STUDIOS, f in FORMATS} hours[s,f] * air[s,f] <= engineer_hours;

subject to OneFormat {s in STUDIOS}:
    sum {f in FORMATS} air[s,f] = 1;

data;
set STUDIOS := studio_a studio_b;
set FORMATS := live taped;
param cost :=
  studio_a live 2   studio_a taped 6
  studio_b live 3   studio_b taped 5;
param hours :=
  studio_a live 4   studio_a taped 2
  studio_b live 4   studio_b taped 1;
param engineer_hours := 5;

option solver cbc;
solve;
```

```pf-hint
hint:       decomposition
version:    1
paradigm:   price_directed
binding:    dantzig_wolfe
blockIndex: s
masterRows: Engineer
blockRows:  OneFormat
blocks:     studio_a, studio_b
linking:    air -> air
```
````

The answer lists what it assumed, and the first entry is the hint: it was
adopted after it was checked against the model, where `Engineer` is the only
row that spans both studios and `OneFormat` is indexed by studio alone. What
became of the rest:

- AMPL's `cost` and `hours` tables became one data resource, and
  `engineer_hours` another: the split between model and data survives, and no
  number moved into a model. The two sets are read from the same table.
- A third data resource is new: which service plans which studio. The source
  did not have it, because the source had no services.
- `option solver cbc` became the engine of the two studios, CBC; the master
  runs COIN-OR's Decomposition for Integer Programming framework (DIP), the engine a price
  master takes. `solve;` has no translation, and
  the answer's warnings say that it was dropped.
- Each studio got a template of its own, as the hint's two blocks ask.

The master's statements, without its comments but with its two constraint
markers, which are part of the model:

`night_plan`, in `examples/radio_station/from_ampl/radio.problem.json`:

```
set subprob_ids := { read "subprobs.data" as "<1n>" comment "#" };
set SF      := { read "schedule.data" as "<1s,2s>" comment "#" };
set STUDIOS := proj(SF, <1>);
set FORMATS := proj(SF, <2>);
param cost [SF] := read "schedule.data" as "<1s,2s> 3n" comment "#";
param hours[SF] := read "schedule.data" as "<1s,2s> 4n" comment "#";
param engineer_hours := read "engineer.data" as "1n" use 1 comment "#";
set SID_STUDIO := { read "studio_services.data" as "<1n,2s>" comment "#" };
set AIR := { <i,s,f> in SID_STUDIO * FORMATS with <s,f> in SF };
var air[AIR] binary;
minimize night_cost:
    sum <i,s,f> in AIR with <i> in subprob_ids do cost[s,f] * air[i,s,f];
#@begin_constraints
subto rmp_001:
    sum <i,s,f> in AIR do hours[s,f] * air[i,s,f] <= engineer_hours;
#@end_constraints
include "studio_a_block.zpl";
include "studio_b_block.zpl";
```

### From one flat Zimpl model

The request is a model that already runs, as one file under one solver:

`examples/radio_station/from_flat_zimpl/radio_flat.zpl`:

```
# The radio station's night as one flat model: two studios, one night engineer.
# Each studio airs exactly one format; the formats' engineer-hours must fit the
# engineer's night. The cheapest night costs 7: studio_a live, studio_b taped.

set STUDIOS := { "studio_a", "studio_b" };
set FORMATS := { "live", "taped" };

param format_cost[STUDIOS * FORMATS] :=
  <"studio_a","live">  2,
  <"studio_a","taped"> 6,
  <"studio_b","live">  3,
  <"studio_b","taped"> 5;

param format_hours[STUDIOS * FORMATS] :=
  <"studio_a","live">  4,
  <"studio_a","taped"> 2,
  <"studio_b","live">  4,
  <"studio_b","taped"> 1;

param engineer_hours := 5;

var air[STUDIOS * FORMATS] binary;

minimize night_cost:
  sum <s,f> in STUDIOS * FORMATS: format_cost[s,f] * air[s,f];

subto engineer:
  sum <s,f> in STUDIOS * FORMATS: format_hours[s,f] * air[s,f] <= engineer_hours;

subto one_format:
  forall <s> in STUDIOS: sum <f> in FORMATS: air[s,f] == 1;
```

It needs no services. Zimpl compiles it and any solver of the installation
solves it:

```bash
cd ~/dev/repos/resolvium_foundational_framework && zimpl -v0 -t lp -o /tmp/radio_flat examples/radio_station/from_flat_zimpl/radio_flat.zpl && "$COIN_OR_INSTALL_DIR/bin/cbc" /tmp/radio_flat.lp solve solu /dev/null | grep "Objective value"
```

It prints `Objective value: 7.00000000`.

The request asks that the model not be rewritten, and the definition keeps its
statements: the sets, the two tables with their numbers, the variable, the
objective, and the two rows are there, in the same order. What changed is what
decomposition needs. The studios' names became their service ids, and the set
of studios is read from the file of ids. A set of the studio-and-format pairs
indexes the tables and the variable. The shared row took a name that marks it
as the master's and went between the markers, and the row of each studio moved
to a template that the master includes:

`station_master`, in
`examples/radio_station/from_flat_zimpl/radio.problem.json`:

```
set STUDIOS := {read "subprobs.data" as "<1s>"};
set FORMATS := { "live", "taped" };
set SF := { <"10058","live">, <"10058","taped">,
            <"10048","live">, <"10048","taped"> };
param format_cost[SF] :=
  <"10058","live">  2,
  <"10058","taped"> 6,
  <"10048","live">  3,
  <"10048","taped"> 5;
param format_hours[SF] :=
  <"10058","live">  4,
  <"10058","taped"> 2,
  <"10048","live">  4,
  <"10048","taped"> 1;
param engineer_hours := 5;
var air[SF] binary;
minimize night_cost:
  sum <s,f> in SF with <s> in STUDIOS do (format_cost[s,f] * air[s,f]);
#@begin_constraints
subto rmp_001: sum <s,f> in SF: (format_hours[s,f] * air[s,f]) <= engineer_hours;
#@end_constraints
include "studio_rows.zpl";
```

`studio_rows`, in `examples/radio_station/from_flat_zimpl/radio.problem.json`:

```
subto sub000_001: forall <s> in STUDIOS with card({<s,f> in SF}) > 0 do
  sum <f> in FORMATS: air[s,f] == 1;
```

### From a mathematical statement

`examples/radio_station/from_math/request.md`:

```
This is our station's night-scheduling model. Two studios, one night engineer
whose hours are the allowance for the night. We would like it on PlasticFog.

    minimize   sum_{s in S} sum_{f in F_s} c_{s,f} x_{s,f}

    subject to sum_{s in S} sum_{f in F_s} h_{s,f} x_{s,f} <= H     (engineer)
               sum_{f in F_s} x_{s,f} = 1          for all s in S   (one_format)
               x_{s,f} in {0,1}

    S   = { A, B }
    F_A = { live, taped }       F_B = { live, taped }
    H   = 5
    c   = { (A,live) 2, (A,taped) 6, (B,live) 3, (B,taped) 5 }
    h   = { (A,live) 4, (A,taped) 2, (B,live) 4, (B,taped) 1 }
```

The definition keeps the symbols of the statement — `S`, `H`, `c`, `h`, `x` —
and moves the numbers into data resources:

`station_master`, in `examples/radio_station/from_math/radio.problem.json`:

```
set S := {read "subprobs.data" as "<1s>"};
param H := read "rmp.data" as "1n" use 1 comment "#";
set SF := {read "coefficients.data" as "<1s,2s>" comment "#"};
param c[SF] := read "coefficients.data" as "<1s,2s> 3n" comment "#";
param h[SF] := read "coefficients.data" as "<1s,2s> 4n" comment "#";
var x[SF] binary;
minimize total_cost:
  sum <s,f> in SF with <s> in S do (c[s,f] * x[s,f]);
#@begin_constraints
subto rmp_001: sum <s,f> in SF: (h[s,f] * x[s,f]) <= H;
#@end_constraints
include "studio_rows.zpl";
```

`coefficients`, in `examples/radio_station/from_math/radio.problem.json`:

```
10058      live    2        4
10058      taped   6        2
10048      live    3        4
10048      taped   5        1
```

### From plain words

`examples/radio_station/from_natural_language/request.md`:

```
We are a community radio station with two studios and one night engineer. The
engineer gives the building 5 hours a night, so whatever the two studios put on
the air has to fit inside those 5 hours.

Each studio airs exactly one show format each night. Studio A can go live, which
costs 2 and takes 4 of the engineer's hours, or run a taped show, which costs 6
and takes 2 hours. Studio B: a live show costs 3 and takes 4 hours, a taped show
costs 5 and takes 1 hour.

Every studio has to air something -- we do not leave a studio dark. We want the
cheapest night that fits in the engineer's 5 hours.
```

Plain words leave things open, and the answer says how it closed each of them.
Among the assumptions it lists: that "fit inside those 5 hours" allows all 5
to be used, which decides the answer, since the optimum uses exactly 5; that a
studio's choice of format is one or the other, never a share of each; and that
one night is the whole problem, with nothing carried from night to night.
Among its warnings: that the three service ids are stand-ins to be replaced by
a [constellation](../glossary.md#constellation)'s own, and that with any less than 5 hours the cheapest night
becomes both studios taped, at 11. That holds down to 3 hours; with fewer than
3 hours no night fits, and the problem is infeasible.

The master it wrote:

`station_master`, in
`examples/radio_station/from_natural_language/radio.problem.json`:

```
set subprob_ids := {read "subprobs.data" as "<1s>"};
param engineer_hours := read "rmp.data" as "1n" use 1 comment "#";
set formats := {read "formats.data" as "<1s,2s>" comment "#"};
param format_cost [formats] := read "formats.data" as "<1s,2s> 3n" comment "#";
param format_hours[formats] := read "formats.data" as "<1s,2s> 4n" comment "#";
var AIR[formats] binary;
minimize night_cost:
  sum <s,f> in formats with <s> in subprob_ids do (format_cost[s,f] * AIR[s,f]);
#@begin_constraints
subto rmp_001:
  sum <s,f> in formats: (format_hours[s,f] * AIR[s,f]) <= engineer_hours;
#@end_constraints
include "studio_block.zpl";
```

## Checking and running each

Both gates, on the hand-written definition and on the four generated ones:

```bash
cd ~/dev/repos/resolvium_foundational_framework && build/pf_App --problem examples/radio_station/radio.problem.json --source-root examples/radio_station --dry-run --deep > /dev/null 2>&1; echo "by hand: exit $?"; for d in from_ampl from_flat_zimpl from_math from_natural_language; do build/pf_App --problem examples/radio_station/$d/radio.problem.json --source-root examples/radio_station/$d --dry-run --deep > /dev/null 2>&1; echo "$d: exit $?"; done
```

Each line ends `exit 0`. The same command without the redirection prints a
gate's report.

A definition runs through the document runner, which starts the three services
the definition names, submits it, and then solves the same problem a second
time as one assembled model with a command-line solver. Here on a wire of its
own:

```bash
cd ~/dev/repos/resolvium_foundational_framework && tests/e2e/run_document.sh --problem examples/radio_station/from_ampl/radio.problem.json --source-root examples/radio_station/from_ampl --expect 7.0 --agree --domain 440 --inforepo-port 12540
```

It ends:

```
objective=7.0
oracle=7.0 agree=yes
bound=7.0
monolith=7.00000000 solver=cbc agree=yes
RESULT: PASS (document from_ampl/radio.problem.json, 4s)
```

`objective` is what the decomposed run reported, `oracle` the value given with
`--expect`, and `monolith` what one solver got from the whole problem. All
five definitions end with those lines, each with its own path in the last. Run
one at a time.

## How a generated definition is judged

Three verdicts, each from a command used above, and one number:

| verdict | the command | what it says |
|---|---|---|
| the codec gate | `pf_App --dry-run` | the document is well formed: the schema, the tree, the placements, the engines by role, the constraint markers |
| the deep gate | the same with `--deep` | every model compiles as the runtime would stage it, and the authoring conventions the compiler cannot see hold |
| agreement | `run_document.sh --agree` | the decomposition solved the problem the definition states: the run and a single-model solve give the same value |
| the hand oracle | none | the definition states the problem that was meant: here, 7 |

The last is the one no command can give. A definition can be accepted by both
gates and agree with its own single model, and still be a definition of
another problem. Only a value worked out apart from the definition catches
that, which is why a request carries one where one can be derived.

[Authoring with a language
model](llm-authoring.md#how-generated-definitions-are-evaluated) gives the
protocol by which a pack is evaluated over many requests and generators: one
fresh context for each request, the pack's exact bytes and the request as the
whole input, no answer edited by a person, and a refused answer repaired only
by the gate's own report, fed back as it is, at most three times. The four
definitions on this page were produced under those rules, with one difference
that the record of the run states: the model was driven through a coding
agent, which was told only to read its input from a file and to write its
answer to a file. They are four observations, one in each input mode. They are
not a rate and not a ranking of anything.
