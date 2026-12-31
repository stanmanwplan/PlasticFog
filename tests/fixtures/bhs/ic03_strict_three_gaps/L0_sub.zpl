# Child-only block rows; each is guarded for per_service_id staging.
subto sub_11002_bound_y_lb: forall <s> in ids with s == "11002" do (1 * V["11002","y"]) >= 0;
subto sub_11002_bound_y_ub: forall <s> in ids with s == "11002" do (1 * V["11002","y"]) <= 3;
subto sub_11004_bound_u_lb: forall <s> in ids with s == "11004" do (1 * V["11004","u"]) >= 0;
subto sub_11004_bound_u_ub: forall <s> in ids with s == "11004" do (1 * V["11004","u"]) <= 1;
