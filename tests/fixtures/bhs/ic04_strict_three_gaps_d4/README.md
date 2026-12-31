# ic04_strict_three_gaps_d4

Three independent integrality losses occupy three different levels. Leaf rounding tightens t; an intermediate cap on x=kb deletes the nonzero integer subtree point; a fractional upper limit on the root's own integer u leaves a final root gap. All costs reach the root through M.y=x+t and R.u. This is a strict four-value sandwich at depth 4, not a lower-level objective accidentally added to the monolith.

Exact oracle values: z_IP = -1, z_DW_int = -5/3, z_DW_rel = -11/3, z_LP = -4.

Use `tests/tools/bhs/run_config.sh ic04_strict_three_gaps_d4` after installing this directory under `tests/fixtures/bhs/`. All masters use DIP; every price-subproblem binding uses CBC. No mid has an inner iteration or inner time cap. `expected.json` separates the mathematical target from mode-specific envelope predictions. Run with MATCH_GATE, EXACT_ROUND, CANONICAL_ORDER and VERIFY_POINT all set to 1.

The single indexed ZIMPL symbol `V[service-id, local-name]` preserves exact full names at parent/mid boundaries. Master rows stay inside constraint markers. Child bounds and leaf rows stay in guarded child block files. Bounds are explicit rows so every block variable occurs in its block. Mids contribute their rows only through their own solves; their parent stub contains the interface box alone. Lower-level native objectives are zero; only the root objective survives.

Root-owned variables and hidden MID variables are represented by independent integer box leaf blocks. A root-owned cost would otherwise be excluded by the service-id objective guard; a hidden master-only MID variable would otherwise be exported upward. This preserves all four mathematical values: the convex hull of an integer-bounded box is the box. Original coupling rows remain on their master, with exact variable renaming. See emission_audit.json for the complete renaming.

Schema validation: builtin_schema_subset (jsonschema unavailable). ZIMPL and the PlasticFog codec/reviewer were unavailable here; execute `pf_App --dry-run --deep` on the actual stack before measurements. The emitter uses indexed general integer variables with a signed common bounding interval, explicit coordinate bound rows, a single V symbol reused across levels, literal service-id guards, and denominator-cleared rows. The ladder's binary choice fixtures do not exercise this exact combination. Integer declarations and indexed upper bounds exist elsewhere, in `tests/fixtures/bh2`. Rational objective literals `(p / q)` are used only if the input requires them.
