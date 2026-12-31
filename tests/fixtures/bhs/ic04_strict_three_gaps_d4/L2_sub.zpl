# Child-only block rows; each is guarded for per_service_id staging.
subto sub_11004_bound_b_lb: forall <s> in ids with s == "11004" do (1 * V["11004","b"]) >= 0;
subto sub_11004_bound_b_ub: forall <s> in ids with s == "11004" do (1 * V["11004","b"]) <= 1;
subto sub_11004_bound_t_lb: forall <s> in ids with s == "11004" do (1 * V["11004","t"]) >= 0;
subto sub_11004_bound_t_ub: forall <s> in ids with s == "11004" do (1 * V["11004","t"]) <= 2;
subto sub_11004_bound_x_lb: forall <s> in ids with s == "11004" do (1 * V["11004","x"]) >= 0;
subto sub_11004_bound_x_ub: forall <s> in ids with s == "11004" do (1 * V["11004","x"]) <= 3;
subto sub_11004_row_001: forall <s> in ids with s == "11004" do (-3 * V["11004","b"]) + (1 * V["11004","x"]) == 0;
subto sub_11004_row_002: forall <s> in ids with s == "11004" do (3 * V["11004","t"]) <= 4;
