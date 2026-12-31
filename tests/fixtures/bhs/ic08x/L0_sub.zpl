# Child-only block rows; each is guarded for per_service_id staging.
subto sub_11002_bound_x_lb: forall <s> in ids with s == "11002" do (1 * V["11002","x"]) >= 0;
subto sub_11002_bound_x_ub: forall <s> in ids with s == "11002" do (1 * V["11002","x"]) <= 2;
subto sub_11002_bound_b_copy_copy_lb: forall <s> in ids with s == "11002" do (1 * V["11002","b_copy_copy"]) >= 0;
subto sub_11002_bound_b_copy_copy_ub: forall <s> in ids with s == "11002" do (1 * V["11002","b_copy_copy"]) <= 1;
