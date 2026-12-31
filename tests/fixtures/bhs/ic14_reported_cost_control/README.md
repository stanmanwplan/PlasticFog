# ic14_reported_cost_control

The mid reports an affine cost coordinate cost=1+2x, and only the root pays for it. This small positive-objective control checks explicitly the convention that a mid's inner objective is its parent's prices on its interface columns and zero on every other column, so a cost the mid reports is paid at the root alone: feasibility below the root encodes the report, and no native inner objective is added. The chosen optimum is an actual integer subtree point and every optimum is uniquely at x=0.

Exact oracle values: z_IP = 1, z_DW_int = 1, z_DW_rel = 1, z_LP = 1.

Use `tests/tools/bhs/run_config.sh ic14_reported_cost_control` after installing this directory under `tests/fixtures/bhs/`. All masters use DIP; every price-subproblem binding uses CBC. No mid has an inner iteration or inner time cap. `expected.json` separates the mathematical target from mode-specific envelope predictions. Run with MATCH_GATE, EXACT_ROUND, CANONICAL_ORDER and VERIFY_POINT all set to 1.

The single indexed ZIMPL symbol `V[service-id, local-name]` preserves exact full names at parent/mid boundaries. Master rows stay inside constraint markers. Child bounds and leaf rows stay in guarded child block files. Bounds are explicit rows so every block variable occurs in its block. Mids contribute their rows only through their own solves; their parent stub contains the interface box alone. Lower-level native objectives are zero; only the root objective survives.

Schema validation: builtin_schema_subset (jsonschema unavailable). ZIMPL and the PlasticFog codec/reviewer were unavailable here; execute `pf_App --dry-run --deep` on the actual stack before measurements. The emitter uses indexed general integer variables with a signed common bounding interval, explicit coordinate bound rows, a single V symbol reused across levels, literal service-id guards, and denominator-cleared rows. The ladder's binary choice fixtures do not exercise this exact combination. Integer declarations and indexed upper bounds exist elsewhere, in `tests/fixtures/bh2`. Rational objective literals `(p / q)` are used only if the input requires them.
