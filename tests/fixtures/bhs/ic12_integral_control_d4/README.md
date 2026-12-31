# ic12_integral_control_d4

A depth-four integral relay control has the same visible cap and topology as the hidden-parity trap, but its leaf permits all three integer reports 0,1,2. The root's integral x=1 has a genuine full-tree integer lift. Every local relaxation has only integral endpoint vertices, so a discrepancy identifies composition or runtime behavior rather than a mathematical integrality gap.

Exact oracle values: z_IP = -1, z_DW_int = -1, z_DW_rel = -1, z_LP = -1.

Use `tests/tools/bhs/run_config.sh ic12_integral_control_d4` after installing this directory under `tests/fixtures/bhs/`. All masters use DIP; every price-subproblem binding uses CBC. No mid has an inner iteration or inner time cap. `expected.json` separates the mathematical target from mode-specific envelope predictions. Run with MATCH_GATE, EXACT_ROUND, CANONICAL_ORDER and VERIFY_POINT all set to 1.

The single indexed ZIMPL symbol `V[service-id, local-name]` preserves exact full names at parent/mid boundaries. Master rows stay inside constraint markers. Child bounds and leaf rows stay in guarded child block files. Bounds are explicit rows so every block variable occurs in its block. Mids contribute their rows only through their own solves; their parent stub contains the interface box alone. Lower-level native objectives are zero; only the root objective survives.

Schema validation: builtin_schema_subset (jsonschema unavailable). ZIMPL and the PlasticFog codec/reviewer were unavailable here; execute `pf_App --dry-run --deep` on the actual stack before measurements. The emitter uses indexed general integer variables with a signed common bounding interval, explicit coordinate bound rows, a single V symbol reused across levels, literal service-id guards, and denominator-cleared rows. The ladder's binary choice fixtures do not exercise this exact combination. Integer declarations and indexed upper bounds exist elsewhere, in `tests/fixtures/bh2`. Rational objective literals `(p / q)` are used only if the input requires them.
