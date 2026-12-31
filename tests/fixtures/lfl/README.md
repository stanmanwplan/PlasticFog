# tests/fixtures/lfl -- the like-for-like instances

The instances the like-for-like tests run (`tests/e2e/lfl/run_lfl.sh`,
registered as `pf_e2e_lfl_*`). A like-for-like row is a measured row whose
answer and whose path are known to the digit; the tests run each again under
its recorded settings and hold it to the values it gave.

`MANIFEST.tsv` has one row per instance, in the form of
`tests/fixtures/perf/MANIFEST.tsv`: the generator's parameters, the seed, the
monolith's optimal objective (`oracle`) and every file of the instance with its
sha256.

| instance | what it is | how the test gets it |
|---|---|---|
| `f5_n256_t96_s20262201_wide_root_k4_lean` | 256 devices over 96 time slots: a root over 16 transformer coordinators, each over four leaves of 4 devices; lean copies. 82 services. | **kept** as files in the directory beside this file (382 files, 2.0 MB): this tree's generator does not reproduce it. `tests/tools/perf/check_instance.py` checks every file against the row before a run (`perf_run.sh --instance`) |
| `f4_d3_c44_choose_n200_s20261901_ib50` | depth 3, 4 x 4, CHOOSE leaves of 200, inner bound 50: an LP | **regenerated** from its row (`gen_perf.py --from-manifest`), refused on a digest miss |
| `f4_d3_c44_plan_p16_n100_int_s1_ub_xp`, `..._s2_...`, `..._s3_...` | depth 3, 4 x 4, PLAN leaves of 16 plans, integral, three seeds | regenerated |
| `f4_d4_c224_plan_p16_n100_int_s1_ub_xp` | the same family at depth 4 (2 x 2 x 4) | regenerated |

The digest rule is the perf manifest's: an instance is usable only when every
file its row names is there with the row's digest, and every harness that runs
one refuses it otherwise. A kept instance that has been edited is refused by
name (`DIGEST MISS (kept instance): <path>`).

`manifest_row.tsv` inside the kept directory is the instance's own copy of its
row; it is not one of the listed files.
