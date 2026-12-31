# ic08_hidden_projection_d4

The root sees only its mid child's integer-valued report x; the binary decision lives below that mid. The subtree can realize x=0 or x=2. Root capacity x<=1 makes its optimal report x=1: integral in every visible coordinate but absent from the projected subtree integer set. This failure survives even an exact convex hull of integer subtree points; master enforcement alone and branching only on visible original variables cannot discover the hidden half-and-half lift.

Exact oracle values: z_IP = 0, z_DW_int = -1, z_DW_rel = -1, z_LP = -1.

Use `tests/tools/bhs/run_config.sh ic08_hidden_projection_d4` after installing this directory under `tests/fixtures/bhs/`. All masters use DIP; every price-subproblem binding uses CBC. No mid has an inner iteration or inner time cap. `expected.json` separates the mathematical target from mode-specific envelope predictions. Run with MATCH_GATE, EXACT_ROUND, CANONICAL_ORDER and VERIFY_POINT all set to 1.

The single indexed ZIMPL symbol `V[service-id, local-name]` preserves exact full names at parent/mid boundaries. Master rows stay inside constraint markers. Child bounds and leaf rows stay in guarded child block files. Bounds are explicit rows so every block variable occurs in its block. Mids contribute their rows only through their own solves; their parent stub contains the interface box alone. Lower-level native objectives are zero; only the root objective survives.

Schema validation: builtin_schema_subset (jsonschema unavailable). ZIMPL and the PlasticFog codec/reviewer were unavailable here; execute `pf_App --dry-run --deep` on the actual stack before measurements. The emitter uses indexed general integer variables with a signed common bounding interval, explicit coordinate bound rows, a single V symbol reused across levels, literal service-id guards, and denominator-cleared rows. The ladder's binary choice fixtures do not exercise this exact combination. Integer declarations and indexed upper bounds exist elsewhere, in `tests/fixtures/bh2`. Rational objective literals `(p / q)` are used only if the input requires them.
