# tests/fixtures/perf -- THE PERFORMANCE INSTANCES

Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.

This directory holds the instances the performance measurements run on: one
small exemplar per family, committed, and `MANIFEST.tsv`, the row of every
instance -- the exemplars and the grid instances, which are regenerated from
their rows and are not committed. Every file here is written by
`tests/tools/perf/gen_perf.py`; its README states how each family is built.

## 1. The families

Each family is a decomposition the measurements vary, and each has one
industrial reading:

- **f1 WIDE -- district dispatch.** W districts each choose one dispatch plan
  out of n, trading what a plan costs against the share of one fleet capacity
  it takes, and a flat price-directed root prices the fleet.
- **f2 DEEP -- plant, line and cell.** A plant buys an operating mode for each
  of its M production lines under a plant-wide capacity, and a line can run a
  mode only when each of its L cells takes the matching setting within the
  line's own capacity, so prices travel from the plant through the lines to
  the cells.
- **f3 PORTFOLIO -- portfolio bidding.** W sites each bid a mix of p candidate
  plans against one shared budget and cover their demand with items, each
  item available only as far as the plan mix supplies it.

Every variable is continuous, so each instance's monolith is one LP and its
optimum is the same on every exact engine to a tolerance.

## 2. The exemplars

| directory | parameters | seed | files |
|---|---|---|---|
| `f1_exemplar/` | `children=4 childsize=8 degeneracy=2 skew=2` | 20261028 | 8 |
| `f2_exemplar/` | `depth=3 children-per-level=2,2 childsize=4` | 20261029 | 22 |
| `f3_exemplar/` | `sites=3 plans-per-site=3 childsize=6` | 20261030 | 11 |

Each directory is exactly what the generator writes for its row: the base
document `Pf_<instance>.problem.json`, the root model `Pf_<instance>.zpl`, the
block-row templates, the monolith twin `Pf_<instance>_mono.zpl`, the `.data`
files and `manifest_row.tsv`. The document names its root model `Pf.zpl`, and
no file of that name is here: `Pf_<instance>.zpl` is installed under it when
an instance is staged, so `Pf.zpl` is the one reference the document leaves
unresolved, as in every pf00* and pfe00* fixture. Each exemplar solves in
seconds on one host.

## 3. The manifest

`MANIFEST.tsv` holds one tab-separated row per instance:

| column | what it holds |
|---|---|
| `instance` | the instance id, which is also the document's `problem.id` after `perf_` |
| `family`, `parameters`, `seed` | everything the generator reads to rebuild the instance |
| `oracle` | the optimal objective of the instance's monolith |
| `cpu_wall_median_s`, `cpu_wall_spread_s` | the HiGHS CLI on the twin's LP, N = 5 |
| `cuopt_wall_median_s`, `cuopt_wall_spread_s` | `cuopt_cli` on the twin's LP, N = 5 |
| `files` | `<path>:<sha256>` of every generated file but `manifest_row.tsv` |

The oracle comes from two routes that share nothing with a decomposed run but
the instance itself: `tests/tools/monolith_oracle.sh`'s assembled monolith, and
the instance's own twin, each compiled by Zimpl and solved by CBC and HiGHS,
and the two must agree. A decomposed run's envelope objective meets the oracle
when `|objective - oracle| <= max(1e-4 * |oracle|, 1e-6)`; a run that misses it
is a fact about the run, and the oracle is never moved to meet it. The wall
columns time the undecomposed problem: the median of five solves and their
spread (max - min), in seconds; `not-run` marks a solve that is not taken.

## 4. The regeneration rule

An instance is usable only when

```
tests/tools/perf/gen_perf.py --from-manifest tests/fixtures/perf/MANIFEST.tsv --row <instance> --out DIR
```

reproduces every file its row names with the row's digest. The generator
refuses otherwise, and so does every tool that runs an instance: a grid
instance is regenerated and checked before each use, and an exemplar
regenerates byte for byte into the directory committed here.
