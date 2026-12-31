# Child-only block rows; each is guarded for per_service_id staging.
subto sub_11002_bound_a_lb: forall <s> in ids with s == "11002" do (1 * V["11002","a"]) >= 0;
subto sub_11002_bound_a_ub: forall <s> in ids with s == "11002" do (1 * V["11002","a"]) <= 1;
subto sub_11002_bound_b_lb: forall <s> in ids with s == "11002" do (1 * V["11002","b"]) >= 0;
subto sub_11002_bound_b_ub: forall <s> in ids with s == "11002" do (1 * V["11002","b"]) <= 1;
subto sub_11002_bound_c_lb: forall <s> in ids with s == "11002" do (1 * V["11002","c"]) >= 0;
subto sub_11002_bound_c_ub: forall <s> in ids with s == "11002" do (1 * V["11002","c"]) <= 1;
subto sub_11002_row_001: forall <s> in ids with s == "11002" do (1 * V["11002","a"]) + (1 * V["11002","b"]) + (1 * V["11002","c"]) == 1;
subto sub_11003_bound_d_lb: forall <s> in ids with s == "11003" do (1 * V["11003","d"]) >= 0;
subto sub_11003_bound_d_ub: forall <s> in ids with s == "11003" do (1 * V["11003","d"]) <= 1;
subto sub_11003_row_001: forall <s> in ids with s == "11003" do (1 * V["11003","d"]) <= 1;
