# Child-only block rows; each is guarded for per_service_id staging.
subto sub_11002_bound_y_lb: forall <s> in ids with s == "11002" do (1 * V["11002","y"]) >= 0;
subto sub_11002_bound_y_ub: forall <s> in ids with s == "11002" do (1 * V["11002","y"]) <= 2;
subto sub_11002_bound_A_x_copy_lb: forall <s> in ids with s == "11002" do (1 * V["11002","A_x_copy"]) >= 0;
subto sub_11002_bound_A_x_copy_ub: forall <s> in ids with s == "11002" do (1 * V["11002","A_x_copy"]) <= 1;
subto sub_11002_bound_B_x_copy_lb: forall <s> in ids with s == "11002" do (1 * V["11002","B_x_copy"]) >= 0;
subto sub_11002_bound_B_x_copy_ub: forall <s> in ids with s == "11002" do (1 * V["11002","B_x_copy"]) <= 1;
