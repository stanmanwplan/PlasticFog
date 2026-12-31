# tests/fixtures/revision_patch -- CHANGED REVISIONS OF TWO GENERATED TREES

Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.

Two instances of the f5 family (the district energy tree that
`tests/tools/perf/gen_f5.py` writes), at 64 and at 256 devices, and five
changed revisions of each, written by `tests/tools/perf/gen_revision.py`. The
registered test `pf_FamilyRevisionsPatchToTheCompiledBytes` reads them
(`tests/unit/pf_PatchedRevision_Tests.py families`).

## 1. What the test proves with them

For each instance and each revision, the test applies the revision's update
document to the base document with the product's own update path
(`pf_ZimplPatchCompare apply`: the same `submitValue` and `applyUpdate` that
`pf_App --update` runs), stages every node's unit before and after with
`pf_App --dry-run --dump-staging`, and then compiles every changed unit twice
(`pf_ZimplPatchCompare compare`): once from scratch, as a recompile would, and
once by patching the model the node compiled for revision 1 (`pf_ZimplPatch`).
It fails unless every patched model is the compiled one byte for byte, in the
form the engines are given (the MPS file and its name table), and unless every
node's outcome is the one it pins:

| revision | what it scales (a tenth is 6 of 64 devices, 26 of 256) | the class it is | outcome at the nodes it touches |
|---|---|---|---|
| `demand` | the EVs' energy over the day and the battery homes' household load per slot, for the first tenth of the EVs and battery homes in device id order | right-hand sides | the first feeder (1048) and three of its leaves are patched; its leaf 10028 reads the changed files but no entry it reads changed, so its model is the one it holds |
| `limits` | the EVs' charging rate and the batteries' rate and state-of-charge limits, for the same tenth | variable bounds | as `demand` |
| `prices` | the energy price per slot and the peak price | objective coefficients | the root (1038) is patched |
| `mixed` | `demand`, `limits` and `prices` together, and the root's base load per slot | bounds and sides at the feeder and its leaves; costs and sides at the root | as `demand`, and the root is patched |
| `demand-all` | the demand of the first tenth of all the devices, the flexible loads' load profiles included | structure: a load profile is a coefficient of the start-time columns | the first feeder and its four leaves recompile |

Every node the table does not name (the other three feeders and their twelve
leaves, and the root except under `prices` and `mixed`) must be staged exactly
as for the base revision: none of the files it reads changed.

The data files of a feeder's module are distributed to every node of that
module, so a coefficient changed for one device recompiles every node of the
module that reads the parameter, not only the leaf holding that device. That
is what `demand-all` pins.

## 2. The directories

| directory | devices | the tree | units |
|---|---|---|---|
| `f5_n64_wide_coord_k4_lean/` | 64 | the root, 4 feeders, 16 leaves of 4 devices each | 21 |
| `f5_n256_wide_coord_k16_lean/` | 256 | the root, 4 feeders, 16 leaves of 16 devices each | 21 |

Each directory is the generator's output with the monolith left out, plus the
five revisions:

- the base document `Pf_<instance>.problem.json`, the root model
  `Pf_<instance>.zpl` (staged as `Pf.zpl`), the models `Sub_01.zpl`,
  `M_<id>.zpl` and `L_<id>.zpl`, the root's data `r_*.data` and
  `subprobs.data`, and one directory `m<id>/` per feeder module with its data;
- `revision_<change>.update.json`: a `pf.problem_update.v1` document at base
  revision 1, one json_patch `replace` of a data resource's file per changed
  data file;
- `upd_<change>/`: the changed data files that document points at, under their
  own paths.

Left out: the monolith's model `Pf_<instance>_mono.zpl` and its data
`mono_*.data` (364 KB and 896 KB), which serve the monolithic oracle, a solve
of the whole problem at once that no compile of a node reads; and
`manifest_row.tsv`, the instance's row for the performance manifest
(`tests/fixtures/perf/MANIFEST.tsv`), which these instances are not part of.

## 3. Regenerating them

From the repository root, with a Python that has the generator's calibration
dependencies (HiGHS):

```
python3 tests/tools/perf/gen_perf.py --family f5 --seed 20262201 --out OUT64 \
    --tree 2,2,4,4 --slots 96 --shape WIDE_COORD --devices-per-leaf 4 --copies lean
python3 tests/tools/perf/gen_perf.py --family f5 --seed 20262201 --out OUT256 \
    --tree 2,2,4,16 --slots 96 --shape WIDE_COORD --devices-per-leaf 16 --copies lean
for c in demand demand-all limits prices mixed; do
  python3 tests/tools/perf/gen_revision.py OUT64 --out OUT64 --change $c
  python3 tests/tools/perf/gen_revision.py OUT256 --out OUT256 --change $c
done
```

then remove `mono_*.data`, `*_mono.zpl` and `manifest_row.tsv`. The result is
these directories byte for byte. `PF_F5_PHYS_CACHE`, when set, only spares the
calibration of the physical instance (`gen_f5.py`); the bytes are the same
without it.
