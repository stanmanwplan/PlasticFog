# Child-only block rows; each is guarded for per_service_id staging.
subto sub_11002_bound_cost_lb: forall <s> in ids with s == "11002" do (1 * V["11002","cost"]) >= 1;
subto sub_11002_bound_cost_ub: forall <s> in ids with s == "11002" do (1 * V["11002","cost"]) <= 5;
