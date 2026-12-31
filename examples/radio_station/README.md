# The radio station

A problem small enough to solve by hand, in the form PlasticFog runs.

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
cost. Each studio's own cheapest format is live, and the two together need 8
hours, so the studios cannot be solved apart: the sum of their separate
minima, 5, is better than the optimum and cannot be reached.

## The files

| file | what it is |
|---|---|
| `radio.problem.json` | the problem definition, with every service placed by its id (`explicit`): the form the two validation gates take, and the form that attaches to services already running |
| `radio_spawn.problem.json` | the same problem with every service placed by `spawn`: a deployment starts the services and owns them |
| `Pf.zpl` | the master's model: the objective, and between the markers the one row the studios share |
| `studio_show.zpl` | a studio's row: exactly one format |
| `formats.data` | each studio's formats, costs and hours, by the studio's service id |
| `rmp.data` | the engineer's hours |
| `subprobs.data` | the studios' service ids |
| `launcher.profile.json` | a deployment profile for one host on which every service is started through the launcher, `pf_Launch`: the user documentation's workbench tutorial copies it to `~/.plasticfog/profiles/launcher.json` |

The station is the master of a flat price-directed decomposition
(Dantzig-Wolfe); each studio is a subproblem. Studio A is service 10058 and
studio B is service 10048, the ids of the staged directories `sub1` and
`sub2`.

## Checking it

From the repository's root, both gates on the explicit form:

```bash
build/pf_App --problem examples/radio_station/radio.problem.json --source-root examples/radio_station --dry-run
build/pf_App --problem examples/radio_station/radio.problem.json --source-root examples/radio_station --dry-run --deep
```

Each exits 0.

## Running it

The user documentation's page "Installation and startup" runs
`radio_spawn.problem.json` through the workbench, step by step. The expected
result: status `optimal`, proof word `proven`, objective 7.0, bound 7.0, gap
0, in 0 rounds, with the diagnostic `proof=certified_mip;trust=shipped_models`.

With the harness, on a DDS domain and a port of your own, the explicit form
runs decomposed and as one whole model, and both are compared with the
hand-computed optimum:

```bash
tests/e2e/run_document.sh --problem examples/radio_station/radio.problem.json --source-root examples/radio_station --expect 7.0 --agree --domain 440 --inforepo-port 12540
```

It ends `RESULT: PASS`.

## The same problem, four other ways

The files above were written by hand. Each directory below starts from another
statement of the same problem and holds the problem definition that was
generated from it. The prompt pack for the statement's kind
(`docs/authoring/authoring_guide.md`, section 2), followed by the text of
`request.md`, was given to a language model, and `radio.problem.json` is the
document of its answer, as it was returned. Each carries its models and its
data inline, places its services by the same three ids, is accepted by both
gates and runs to 7.

| directory | the statement it starts from | the pack's mode |
|---|---|---|
| `from_ampl/` | `request.md`: the model in AMPL with its data, and a hint that names the decomposition | `foreign_aml` |
| `from_flat_zimpl/` | `radio_flat.zpl`: the problem as one Zimpl model for one solver; `request.md` is that model's statements under three lines of request | `legacy_zimpl` |
| `from_math/` | `request.md`: the formulation written as mathematics | `mathematical_form` |
| `from_natural_language/` | `request.md`: the problem in plain words | `natural_language` |

The pack for a mode is built by a script of the tree, and the model's input is
the pack and then the request, with nothing between or after:

```bash
bash tests/promptpack/build_pack.sh --mode natural_language --out /tmp/pack.txt
cat /tmp/pack.txt examples/radio_station/from_natural_language/request.md > /tmp/input.txt
```

Each file is the document of the answer the gates accepted, as it was
returned: nothing in it was edited. `docs/authoring/evaluation_protocol.md` is
the procedure that was followed; under it an answer a gate refuses is repaired
only by the gate's own report, given back as it is.

Both gates, on each of the four:

```bash
for d in from_ampl from_flat_zimpl from_math from_natural_language; do build/pf_App --problem examples/radio_station/$d/radio.problem.json --source-root examples/radio_station/$d --dry-run --deep > /dev/null 2>&1; echo "$d: exit $?"; done
```

Each line ends `exit 0`. Each runs as the hand-written one does, one at a
time:

```bash
tests/e2e/run_document.sh --problem examples/radio_station/from_ampl/radio.problem.json --source-root examples/radio_station/from_ampl --expect 7.0 --agree --domain 440 --inforepo-port 12540
```

and ends with the same four lines: `objective=7.0`, `oracle=7.0 agree=yes`,
`monolith=7.00000000 solver=cbc agree=yes` and `RESULT: PASS`.

The flat model needs no services. It compiles with Zimpl and solves with any
solver of the installation:

```bash
zimpl -v0 -t lp -o /tmp/radio_flat examples/radio_station/from_flat_zimpl/radio_flat.zpl && "$COIN_OR_INSTALL_DIR/bin/cbc" /tmp/radio_flat.lp solve solu /dev/null | grep "Objective value"
```

It prints `Objective value:                7.00000000`.
