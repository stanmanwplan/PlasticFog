# Child-only block rows; each is guarded for per_service_id staging.
subto sub_11003_bound_x_lb: forall <s> in ids with s == "11003" do (1 * V["11003","x"]) >= 0;
subto sub_11003_bound_x_ub: forall <s> in ids with s == "11003" do (1 * V["11003","x"]) <= 1;
subto sub_11003_row_001: forall <s> in ids with s == "11003" do (1 * V["11003","x"]) <= 1;
subto sub_11004_bound_x_lb: forall <s> in ids with s == "11004" do (1 * V["11004","x"]) >= 0;
subto sub_11004_bound_x_ub: forall <s> in ids with s == "11004" do (1 * V["11004","x"]) <= 1;
subto sub_11004_row_001: forall <s> in ids with s == "11004" do (1 * V["11004","x"]) <= 1;
