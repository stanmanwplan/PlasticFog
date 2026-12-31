# tests/e2e/lfl/updates -- THE SECOND REVISIONS OF THE LIKE-FOR-LIKE CASES

Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.

A case that names `revision <file> <seconds>` (`tests/e2e/lfl/run_lfl.sh`) sends the update document `<file>` of this
directory against its first answer's snapshot, `<seconds>` after that answer, and submits the definition the update
commits; its answer is document B, which the case's `revision_*` expectations hold. The files an update document
names are in the directory beside it, `<file without .json>.d/`, and its paths are relative to that directory
(`tests/tools/perf/perf_run.sh --update-doc`).

`revision <file> <seconds> same` submits the definition the update commits from the application that submitted the
first document, whole, instead (`PF_E2E_RESUBMIT=same`). `again <seconds>` then submits that definition once more,
whole, from one more client, `<seconds>` after its answer, at the revision its update committed
(`PF_E2E_RESUBMIT_AGAIN`): document C, which the case's `again_*` expectations hold. An update with no operation makes
document B the first document again.

| update document | the change | used by |
|---|---|---|
| `x_lp_demand.update.json` | the root's global demand of the row `f4_d3_c44_choose_n200_s20261901_ib50` from 321 to 330: the data file `rmp` replaced by `x_lp_demand.update.d/upd_demand/rmp.data`, the row's own `rmp.data` with that one value changed. One side of one row of the root's fused LP moves: a data change, which the root starts warm (`pf_RootStart.h`) | `x_lp_clean`, `x_lp_leaf_stale`, `x_lp_seed_tiny`, `x_lp_seed_1e6`, `x_lp_leaf_figure`, `x_lp_gpu_root_contract`, `x_lp_gpu_root_strict`, `x_lp_gpu_root_warm_refused`, `x_lp_revised_again`, `x_lp_gpu_root_revised_again` |
| `x_lp_same.update.json` | none: no operation, against the row `f4_d3_c44_choose_n200_s20261901_ib50`. Submitted whole (`same`), document B is the first document again: the root's fused LP and its costs are the ones its kept answer answers, bit for bit, an unchanged revision (`pf_RootStart.h`) | `x_lp_same` |
| `x_int_same.update.json` | none: no operation, against the row `f4_d3_c44_plan_p16_n100_int_s3_ub_xp`. Submitted whole (`same`), document B is the integer cell's first document again: an unchanged revision, its fused MIP's kept result standing | `x_int_same` |
| `f5_prices.update.json` | the energy price per slot and the peak price of the row `f5_n1024_t96_s20262201_wide_coord_k16_lean` x 0.95: the data files `r_price` and `r_peak` replaced by `f5_prices.update.d/upd_prices/r_price.data` and `r_peak.data`, the row's own files with every price x 0.95, written to six significant digits | `f5_gpu_root_incumbent_closes` |
| `x_lp_mid_capacity.update.json` | the mid 1048's base capacity of the resource `ua`, of the row `f4_d3_c44_choose_n200_s20261901_ib50`, from 139 to 130: the data file `m1048_ocap` replaced by `x_lp_mid_capacity.update.d/upd_capacity/lv1_ocap.data`, the side of one row of the mid's model and of the root's fused LP | `x_lp_mid_revised`, `x_lp_mid_revised_compiled`, `x_lp_mid_revised_stale`, `x_lp_mid_revised_stale_compiled` |
