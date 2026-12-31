# `docs/perf/` -- the performance campaign's results

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

This directory holds the performance campaign's two documents, written by the
campaign's closing pass from its reports:

- **the results document**, which states every figure the campaign takes with
  the instance, the variant, and the host it was taken on;
- **the insight register**, which records when [speculative farming](https://stanmanwplan.github.io/PlasticFog/glossary/#farming) produces
  value and how much, and what a GPU engine adds inside a distributed exact
  decomposition, each entry citing the figures it rests on.

The instances live in `tests/fixtures/perf/`: every instance is regenerated
from its row of `tests/fixtures/perf/MANIFEST.tsv`, used only when its bytes
match that row's digests, and judged against that row's oracle, the optimum of
its monolith solved by two independent routes. The instruments that make and
run them are in `tests/tools/perf/`.

A figure in a report is an instrument figure or a probe figure until the
results document states it.
