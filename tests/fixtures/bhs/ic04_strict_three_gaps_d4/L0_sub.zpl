# Child-only block rows; each is guarded for per_service_id staging.
subto sub_11002_bound_y_lb: forall <s> in ids with s == "11002" do (1 * V["11002","y"]) >= 0;
subto sub_11002_bound_y_ub: forall <s> in ids with s == "11002" do (1 * V["11002","y"]) <= 5;
subto sub_11005_bound_u_lb: forall <s> in ids with s == "11005" do (1 * V["11005","u"]) >= 0;
subto sub_11005_bound_u_ub: forall <s> in ids with s == "11005" do (1 * V["11005","u"]) <= 1;
