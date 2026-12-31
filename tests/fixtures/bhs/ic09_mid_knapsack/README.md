# ic09_mid_knapsack

Two identical binary leaves have a fractional packing relaxation at their mid. The mid reports the sum to a root whose own cap is slack. Correct integer pricing must solve the mid's coupled integer problem, although each separate leaf hull is already exact. This tests mid branching without a single leaf's parity equation.

Exact oracle values: z_IP = -1, z_DW_int = -1, z_DW_rel = -3/2, z_LP = -3/2.

Use `tests/tools/bhs/run_config.sh ic09_mid_knapsack` after installing this directory under `tests/fixtures/bhs/`. All masters use DIP; every price-subproblem binding uses CBC. No mid has an inner iteration or inner time cap. `expected.json` separates the mathematical target from mode-specific envelope predictions. Run with MATCH_GATE, EXACT_ROUND, CANONICAL_ORDER and VERIFY_POINT all set to 1.

The single indexed ZIMPL symbol `V[service-id, local-name]` preserves exact full names at parent/mid boundaries. Master rows stay inside constraint markers. Child bounds and leaf rows stay in guarded child block files. Bounds are explicit rows so every block variable occurs in its block. Mids contribute their rows only through their own solves; their parent stub contains the interface box alone. Lower-level native objectives are zero; only the root objective survives.

Schema validation: builtin_schema_subset (jsonschema unavailable). ZIMPL and the PlasticFog codec/reviewer were unavailable here; execute `pf_App --dry-run --deep` on the actual stack before measurements. The emitter uses indexed general integer variables with a signed common bounding interval, explicit coordinate bound rows, a single V symbol reused across levels, literal service-id guards, and denominator-cleared rows. The ladder's binary choice fixtures do not exercise this exact combination. Integer declarations and indexed upper bounds exist elsewhere, in `tests/fixtures/bh2`. Rational objective literals `(p / q)` are used only if the input requires them.
