# Child-only block rows; each is guarded for per_service_id staging.
subto sub_11003_bound_x_lb: forall <s> in ids with s == "11003" do (1 * V["11003","x"]) >= 0;
subto sub_11003_bound_x_ub: forall <s> in ids with s == "11003" do (1 * V["11003","x"]) <= 2;
subto sub_11003_bound_b_copy_lb: forall <s> in ids with s == "11003" do (1 * V["11003","b_copy"]) >= 0;
subto sub_11003_bound_b_copy_ub: forall <s> in ids with s == "11003" do (1 * V["11003","b_copy"]) <= 1;
