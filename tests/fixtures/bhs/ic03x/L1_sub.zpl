# Child-only block rows; each is guarded for per_service_id staging.
subto sub_11003_bound_b_lb: forall <s> in ids with s == "11003" do (1 * V["11003","b"]) >= 0;
subto sub_11003_bound_b_ub: forall <s> in ids with s == "11003" do (1 * V["11003","b"]) <= 1;
subto sub_11003_bound_t_lb: forall <s> in ids with s == "11003" do (1 * V["11003","t"]) >= 0;
subto sub_11003_bound_t_ub: forall <s> in ids with s == "11003" do (1 * V["11003","t"]) <= 1;
subto sub_11003_bound_x_lb: forall <s> in ids with s == "11003" do (1 * V["11003","x"]) >= 0;
subto sub_11003_bound_x_ub: forall <s> in ids with s == "11003" do (1 * V["11003","x"]) <= 2;
subto sub_11003_row_001: forall <s> in ids with s == "11003" do (-2 * V["11003","b"]) + (1 * V["11003","x"]) == 0;
subto sub_11003_row_002: forall <s> in ids with s == "11003" do (2 * V["11003","t"]) <= 1;
