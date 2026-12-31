#!/usr/bin/env bash
#
# selftest_gate.sh <case>
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# THE HARNESS CHECKS ITSELF. A lane is only a test when it fails on what it exists to catch; each case below hands one
# of the harness's own checkers a small recorded input that is WRONG in exactly one way, and requires the checker to
# say so. No service is started and no wire is used, except by `deep_log`, which runs the deep-validation lane's own
# script (a conductor on a private socket, no DDS) with its log-losing replay hook set.
#
#   asserter_traceback   an envelope checker whose embedded checker dies on an exception counts a failure
#   expect_asserter      the expected-status mode needs an asserter that reached its verdict
#   expect_gates         the expected-status mode keeps the command's and the two problems' gates
#   agree_skip           a monolith helper that failed is not an agreement skip
#   perf_driver_exit     the performance driver retains an unsuccessful campaign and returns 1 even when its
#                        objective matches the oracle
#   lfl_driver           the like-for-like runner fails a case whose driver ended with a status it does not define,
#                        and the rung gate a rung whose producer did
#   lfl_fault_fired      the like-for-like runner finds a hook's record at the head of a stream longer than a pipe
#                        holds, fails a case whose streams hold none, and holds a case that expects none to it
#   lfl_unreached_host   a like-for-like case whose host map places a service on a host the harness's own map does not
#                        say how to reach is skipped (77) with the host named and nothing run; reached, it runs
#   lfl_disk_floor       a like-for-like suite stops before a row while the disk holding its work root has less than
#                        its floor free, and runs its rows above it
#   lfl_near_bound       a like-for-like case holds an objective within its tolerance of another engine's answer and
#                        not beyond it, and a bound at or below its objective and not above it or missing
#   authoring_outputs    the authoring scorer and the pack assembler fail, and claim no output, when their output
#                        cannot be written
#   chaos_exit           the chaos asserter reads how the service ended, not only what it printed
#   wb_unreadable        a Workbench answer that cannot be read is a failure, not a skipped check
#   wb_log_floor         the error floor must keep the error lines of the unfiltered stream
#   wb_audit_missing     a Workbench post-stop check whose survivors file is missing is a failure, not zero survivors; RF-4's
#                        wait for the adoption is read
#   deep_log             the deep-validation lane fails when the ordinary run's log is lost
#   bound_checks         an asserter's bound check takes only a value in hand (below 1e30 in magnitude), and the
#                        remote-substitute lane takes no bound at all where none stood before its stand-in
#   document_checks      the document asserter takes an `optimal` objective only as a number, and a missing
#                        pricing provenance only from a resource-directed root; the document runner records a
#                        coverage row only on a run that passes
#   workdir_kept         a runner removes only the workdir it made; a --workdir (or --sock-dir) its caller named,
#                        with the caller's files in it, is kept
#   same_answer_checks   the three-arm comparator compares an assignment and a local column, never nothing
#   ladder_checks        the rung ladder fails when it ran no configuration or could not run one, and its checker
#                        compares rows only when every tracked row ran
#   evidence_tools       the byte proof compares its whole count; the monolith oracle and the rung runner take no
#                        infinite reference, read each solver's exit and do not decide a tolerance below CBC's print
#   m33_scorer           the measuring pass's scorer, twin table and trajectories score what the contract says: no
#                        proof without an objective, no bound above its own incumbent, the probe on every path, the
#                        shipped-models contract, conflicting proofs, a bound its record marks invalid
#   fixture_oracles      the rungs' hand oracles enumerate what the fixtures declare (the staircase leaf, every
#                        breakpoint), a deliberate native cost lies where a feasible point pays it, and the fixtures'
#                        explanations say what their numbers say
#   proof_word           an asserter that checks the proof word reads the results document's own word (top
#                        level, the document's four words), so a document that claims a proof fails it
#   binary_copy          a built binary copied into a run directory is compared with the build's binary before anything
#                        runs it: a copy that differs is refused by name (binary_copy_mismatch, with its first differing
#                        byte), and no runner copies a built binary any other way
#
# Exit status: 0 the checker caught it (and passed its control), 1 otherwise, 2 usage.

set -uo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$HERE/../.." && pwd)"
CASE="${1:-}"
TMP="$(mktemp -d "${TMPDIR:-/tmp}/pf_selftest_gate.XXXXXX")" || exit 2
trap 'rm -rf "${TMP:?}"' EXIT

FAILURES=0
ok()  { echo "PASS  $*"; }
bad() { echo "FAIL  $*"; FAILURES=$((FAILURES + 1)); }
# expect_rc <what> <want: zero|nonzero> <actual>
expect_rc() {
  if { [ "$2" = zero ] && [ "$3" = 0 ]; } || { [ "$2" = nonzero ] && [ "$3" != 0 ]; }; then ok "$1 (status $3)"; else bad "$1: status $3, wanted $2"; fi
}
# expect_line <what> <file> <literal text>
expect_line() { if /usr/bin/grep -qF -- "$3" "$2"; then ok "$1"; else bad "$1: no line holding '$3'"; fi; }
expect_no_line() { if /usr/bin/grep -qF -- "$3" "$2"; then bad "$1: a line holds '$3'"; else ok "$1"; fi; }

case "$CASE" in
  asserter_traceback)
    # a results document that parses and is not an object: the embedded checker ends on an exception
    for asserter in "assert_generalized.sh" "assert_nested.sh" "assert_nested_scopes.sh" "assert_mixed.sh" "assert_nested_degrade.sh substitute"; do
      set -- $asserter
      w="$TMP/$1"; mkdir -p "$w/app"; echo 0 > "$w/app_exit_code"; echo '[]' > "$w/app/results.json"
      "$HERE/$1" "$w" ${2:+"$2"} > "$w.out" 2>&1; rc=$?
      expect_rc "$1: a checker that died is a failed assert" nonzero "$rc"
      expect_line "$1: the dead checker is counted and named" "$w.out" "the checker ended with status"
      expect_no_line "$1: no ASSERT PASS beside a dead checker" "$w.out" "ASSERT PASS"
    done
    ;;

  expect_asserter)
    . "$HERE/lib.sh"
    reached() { if pf_lib_asserter_reached_verdict "$1" "$2"; then echo yes; else echo no; fi; }
    : > "$TMP/empty.raw"
    printf 'PASS  a\nASSERT PASS  (document) -- 1 check(s)\n' > "$TMP/pass.raw"
    printf 'PASS  a\nFAIL  envelope status: feasible\nASSERT FAIL  (document) -- 1 passed, 1 failed\n' > "$TMP/fail.raw"
    printf 'Traceback (most recent call last):\n  File "<stdin>", line 3, in <module>\nKeyError\n' > "$TMP/trace.raw"
    printf 'PASS  a\nASSERT FAIL  (document) -- 1 passed, 0 failed\n' > "$TMP/nofail.raw"
    [ "$(reached "$TMP/empty.raw" 2)" = no ]  && ok "an asserter that returned 2 and printed nothing reached no verdict" || bad "status 2 with no output was taken for a verdict"
    [ "$(reached "$TMP/trace.raw" 1)" = no ]  && ok "an asserter that died on an exception reached no verdict" || bad "an exception was taken for a verdict"
    [ "$(reached "$TMP/nofail.raw" 1)" = no ] && ok "a status of 1 beside no FAIL line is not a verdict" || bad "status 1 with no FAIL line was taken for a verdict"
    [ "$(reached "$TMP/pass.raw" 0)" = yes ]  && ok "a clean asserter reached its verdict" || bad "a clean asserter was refused"
    [ "$(reached "$TMP/fail.raw" 1)" = yes ]  && ok "an asserter with named failures reached its verdict" || bad "an asserter with named failures was refused"
    # ... and the mode asks: the call stands in the expected-status block, before its verdict
    awk '/^# THE EXPECTED-STATUS MODE.s verdict/ {on = 1} on && /pf_lib_asserter_reached_verdict "\$WORKDIR\/assert.raw" "\$ASSERT_RC"/ {hit = 1} on && /^# The verdict\./ {on = 0} END {exit hit ? 0 : 1}' "$HERE/run_document.sh" \
      && ok "run_document.sh's expected-status mode asks whether the asserter reached its verdict" \
      || bad "run_document.sh's expected-status mode does not ask whether the asserter reached its verdict"
    ;;

  expect_gates)
    # in the expected-status block, both gates stand before the block's own PASS
    block="$TMP/expect_block.txt"
    awk '/^# THE EXPECTED-STATUS MODE.s verdict/ {on = 1} /^# The verdict\./ {on = 0} on' "$HERE/run_document.sh" > "$block"
    pass_at=$(/usr/bin/grep -n 'echo "RESULT: PASS (document' "$block" | tail -1 | cut -d: -f1)
    command_at=$(/usr/bin/grep -n '"\$COMMAND_OK" != 1' "$block" | head -1 | cut -d: -f1)
    two_at=$(/usr/bin/grep -n '"\$TWO_PROBLEMS_OK" != 1' "$block" | head -1 | cut -d: -f1)
    [ -n "$pass_at" ] && ok "the expected-status block ends on its own PASS (line $pass_at of the block)" || bad "the expected-status block has no PASS line"
    [ -n "$command_at" ] && [ -n "$pass_at" ] && [ "$command_at" -lt "$pass_at" ] \
      && ok "the command's verdict gates the expected-status mode before its PASS" || bad "the command's verdict does not gate the expected-status mode"
    [ -n "$two_at" ] && [ -n "$pass_at" ] && [ "$two_at" -lt "$pass_at" ] \
      && ok "the two problems' verdict gates the expected-status mode before its PASS" || bad "the two problems' verdict does not gate the expected-status mode"
    ;;

  agree_skip)
    . "$HERE/lib.sh"
    skip() { if pf_lib_monolith_skip_ok "$1" "$2"; then echo skip; else echo fail; fi; }
    printf 'SKIP monolith_oracle  the agreement protocol needs a Zimpl binary and at\nSKIP monolith_oracle  least one CLI solver\n' > "$TMP/notool.raw"
    printf 'FAIL doc  pf_App --monolith exited 4: ERROR: the definition was refused \n' > "$TMP/refused.raw"
    printf 'FAIL doc  pf_App --monolith exited 139: \n' > "$TMP/crash.raw"
    printf 'FAIL doc  the assembled monolith did not compile: *** Error 133 \n' > "$TMP/compile.raw"
    : > "$TMP/silent.raw"
    [ "$(skip "$TMP/notool.raw" 0)" = skip ]   && ok "no tool on the host is a skip" || bad "a host without the tools was failed"
    [ "$(skip "$TMP/refused.raw" 1)" = skip ]  && ok "a refused document is a skip (it has no monolith)" || bad "a refused document was failed"
    [ "$(skip "$TMP/crash.raw" 1)" = fail ]    && ok "a helper whose dry run crashed is not a skip" || bad "a crashed dry run was taken for a skip"
    [ "$(skip "$TMP/compile.raw" 1)" = fail ]  && ok "a monolith that did not compile is not a skip" || bad "a monolith that did not compile was taken for a skip"
    [ "$(skip "$TMP/silent.raw" 127)" = fail ] && ok "a helper that could not start is not a skip" || bad "a helper that could not start was taken for a skip"
    /usr/bin/grep -q 'pf_lib_monolith_skip_ok "\$WORKDIR/agree.raw" "\$MONO_RC"' "$HERE/run_document.sh" \
      && ok "run_document.sh asks the rule before it calls a missing monolith value a skip" \
      || bad "run_document.sh calls a missing monolith value a skip without asking"
    ;;

  binary_copy)
    . "$HERE/lib.sh"
    printf 'the built binary\n' > "$TMP/pf_Built"
    mkdir -p "$TMP/copy_same" "$TMP/copy_differs"
    pf_lib_install_binary "$TMP/pf_Built" "$TMP/copy_same"
    expect_rc "an identical copy is installed" zero $?
    # the copy step itself writes one wrong byte: for this one call cp is a copy that overwrites the fourth byte
    cp() { command cp "$@" && printf 'X' | dd of="$TMP/copy_differs/pf_Built" bs=1 seek=3 conv=notrunc status=none; }
    pf_lib_install_binary "$TMP/pf_Built" "$TMP/copy_differs"
    pf_rc=$?
    unset -f cp
    if [ "$pf_rc" = 3 ]; then ok "a copy that differs is refused (status 3)"; else bad "a copy that differs: status $pf_rc, wanted 3"; fi
    printf '%s\n' "${PF_LIB_INSTALL_ERROR:-}" > "$TMP/install_error"
    expect_line "the refusal is named" "$TMP/install_error" "binary_copy_mismatch"
    # cmp names the place `byte 4` under C.UTF-8 and `char 4` under other locales
    if /usr/bin/grep -qE -- '(byte|char) 4' "$TMP/install_error"; then ok "the refusal names the first differing byte"
    else bad "the refusal names the first differing byte: no line holding 'byte 4' or 'char 4'"; fi
    # every runner installs a built binary through the comparing helper (the two-host stager compares its own copy)
    if /usr/bin/grep -nE 'cp -f "\$(BUILD_DIR|BUILD)/' "$HERE"/*.sh "$REPO_ROOT/tests/tools/perf/perf_run.sh" \
        | /usr/bin/grep -v 'host_remote.sh' > "$TMP/plain_copies"; then
      bad "a runner copies a built binary without comparing it: $(head -3 "$TMP/plain_copies" | tr '\n' ' ')"
    else
      ok "no runner copies a built binary without comparing it"
    fi
    expect_line "the two-host stager compares its copy" "$HERE/host_remote.sh" "binary_copy_mismatch"
    ;;
  perf_driver_exit)
    pf_repo="$TMP/perf_repo"
    pf_bin="$TMP/perf_bin"
    mkdir -p "$pf_repo/tests/tools/perf" "$pf_repo/tests/e2e" "$pf_bin"
    cp "$REPO_ROOT/tests/tools/perf/perf_run.sh" "$REPO_ROOT/tests/tools/perf/collect.py" "$pf_repo/tests/tools/perf/"
    cp "$HERE/marks.sh" "$pf_repo/tests/e2e/"
    cat > "$pf_repo/tests/tools/perf/gen_perf.py" <<'PFGEN'
import json as pf_json
import os as pf_os
import sys as pf_sys
pf_args = pf_sys.argv[1:]
pf_out = pf_args[pf_args.index("--out") + 1]
if "--derive" in pf_args:
    with open(pf_out, "w") as pf_handle:
        pf_json.dump({}, pf_handle)
else:
    pf_os.makedirs(pf_out)
    with open(pf_os.path.join(pf_out, "Pf_gate.problem.json"), "w") as pf_handle:
        pf_json.dump({}, pf_handle)
    with open(pf_os.path.join(pf_out, "Pf_gate.zpl"), "w") as pf_handle:
        pf_handle.write("")
PFGEN
    cat > "$pf_repo/tests/e2e/run_document.sh" <<'PFDOC'
#!/usr/bin/env bash
pf_work=""
while [ $# -gt 0 ]; do
  case "$1" in --workdir) pf_work="$2"; shift 2 ;; *) shift ;; esac
done
mkdir -p "$pf_work/app"
printf '{"proofStatus":"proven","overall":{"status":"%s","objectiveValue":7}}\n' "${pf_perf_status:-optimal}" > "$pf_work/app/results.json"
printf '%s\n' "${pf_perf_app_exit:-0}" > "$pf_work/app_exit_code"
printf 'application stream\n' > "$pf_work/app.out"
printf 'application diagnostic\n' > "$pf_work/app.err"
exit "${pf_perf_runner_exit:-0}"
PFDOC
    printf '#!/usr/bin/env bash\nexit 1\n' > "$pf_bin/pgrep"
    printf '#!/usr/bin/env bash\ncat >/dev/null\nprintf "0.001\\n"\n' > "$pf_bin/bc"
    chmod +x "$pf_repo/tests/tools/perf/perf_run.sh" "$pf_repo/tests/e2e/run_document.sh" "$pf_bin/pgrep" "$pf_bin/bc"
    printf 'gate\tfamily\t{}\t1\t7\n' > "$TMP/perf_manifest.tsv"
    pf_perf_replay() {
      local pf_tag="$1" pf_rc="$2" pf_app_rc="$3" pf_status="$4" pf_keep="$5"
      local -a pf_keep_args=()
      [ "$pf_keep" = 1 ] && pf_keep_args=(--keep)
      pf_perf_runner_exit="$pf_rc" pf_perf_app_exit="$pf_app_rc" pf_perf_status="$pf_status" PATH="$pf_bin:$PATH" \
        "$pf_repo/tests/tools/perf/perf_run.sh" --row gate --manifest "$TMP/perf_manifest.tsv" \
        --tsv "$TMP/$pf_tag.tsv" --workdir "$TMP/perf_$pf_tag" "${pf_keep_args[@]}" > "$TMP/perf_$pf_tag.out" 2>&1
    }
    for pf_keep in 0 1; do
      pf_perf_replay "clean_$pf_keep" 0 0 optimal "$pf_keep"
      expect_rc "an optimal campaign whose runner ended 0, keep=$pf_keep" zero "$?"
      expect_line "its arithmetic verdict is at-oracle" "$TMP/perf_clean_$pf_keep.out" 'verdict=at-oracle'
      if [ "$pf_keep" = 0 ] && [ -e "$TMP/perf_clean_$pf_keep" ]; then bad "the successful unkept workdir remains"; fi
      pf_perf_replay "failed_$pf_keep" 1 139 optimal "$pf_keep"
      pf_rc=$?
      if [ "$pf_rc" = 1 ]; then
        ok "an optimal envelope beside application 139 and runner 1, keep=$pf_keep: status 1"
      else
        bad "an optimal envelope beside application 139 and runner 1, keep=$pf_keep: status $pf_rc, expected 1"
      fi
      expect_line "the row records the campaign runner's status" "$TMP/perf_failed_$pf_keep.out" 'run_rc=1'
      expect_line "the row records the application's status" "$TMP/perf_failed_$pf_keep.out" 'exit=139'
      expect_line "the objective remains an arithmetic match" "$TMP/perf_failed_$pf_keep.out" 'verdict=at-oracle'
      if [ -f "$TMP/perf_failed_$pf_keep/app.err" ]; then ok "the unsuccessful campaign's evidence is retained"; else bad "the unsuccessful campaign's evidence was removed"; fi
    done
    pf_perf_replay feasible 1 10 feasible 0
    pf_rc=$?
    if [ "$pf_rc" = 1 ]; then ok "a measured feasible campaign keeps exit 1"; else bad "a measured feasible campaign returned $pf_rc, expected 1"; fi
    expect_line "the feasible row keeps its status verdict" "$TMP/perf_feasible.out" 'verdict=miss:status=feasible'
    ;;

  lfl_driver)
    # a driver that writes a document meeting every expectation of the case, and its row, and then ends as told
    cat > "$TMP/driver.sh" <<'DRIVER'
#!/usr/bin/env bash
work=""; tsv=""; label=""
while [ $# -gt 0 ]; do
  case "$1" in --workdir) work="$2"; shift 2 ;; --tsv) tsv="$2"; shift 2 ;; --label) label="$2"; shift 2 ;; *) shift ;; esac
done
mkdir -p "$work/run/app"
printf '{"proofStatus": "proven_under_contract", "contract": "shipped_models", "overall": {"status": "optimal", "objectiveValue": 117644.99997653184, "bestBound": 117644.99997653184, "rounds": 18}}\n' > "$work/run/app/results.json"
printf 'a\tb\tc\td\te\tf\tg\th\t%s\tj\t%s\t117644.99997653184\t-\t1.0\t-\t18\n' "$label" "${SELFTEST_ROW_VERDICT:-at-oracle}" >> "$tsv"
# the root's own records the case expects (its root_record lines)
printf 'PF_CAMPAIGN_REVISION event=asked_again service=1038 round=3 child=1048 declined=7;stale\nPF_CAMPAIGN_REVISION event=bounds_withheld service=1038 round=3 child=1048\n' > "$work/run/rmp.out"
printf 'PF_CONTRACT_PROOF_WORD event=envelope service=1038 status=optimal proof_status=proven_under_contract contract=shipped_models trust_round=none why=a_price_below_was_under_contract live_bound=none price_below_under_contract=1\n' >> "$work/run/rmp.out"
# the proof word the document runner would assert, as this driver is handed it
printf '%s\n' "${PF_E2E_EXPECT_PROOF-unset}" > "${SELFTEST_SEEN:-/dev/null}"
exit "${SELFTEST_DRIVER_RC:-0}"
DRIVER
    chmod +x "$TMP/driver.sh"
    run() { # <tag> <driver status> [row verdict]
      SELFTEST_DRIVER_RC="$2" SELFTEST_ROW_VERDICT="${3:-at-oracle}" PF_E2E_LFL_DRIVER="$TMP/driver.sh" \
        "$HERE/lfl/run_lfl.sh" --case stale_candidate --domain 440 --inforepo-port 12540 --workroot "$TMP/lfl_$1" > "$TMP/lfl_$1.out" 2>&1
    }
    run clean 0; expect_rc "the control: every expectation held and the driver ended 0" zero "$?"
    run undefined 23; rc=$?
    expect_rc "a driver that ended with a status it does not define fails the case" nonzero "$rc"
    expect_line "the status is named" "$TMP/lfl_undefined.out" "the driver ended with status 23"
    run after 1; rc=$?
    expect_rc "a driver that ended 1 beside a row it recorded at-oracle fails the case" nonzero "$rc"
    # THE CASE'S PROOF WORD REACHES THE DOCUMENT RUNNER where the case expects an optimum; elsewhere no word, and an
    # inherited one is unset with the harness's other options (whatever the case's own expectations then say)
    seen() { # <tag> <case>: the word the driver is handed
      SELFTEST_SEEN="$TMP/seen_$1" PF_E2E_EXPECT_PROOF=inherited PF_E2E_LFL_DRIVER="$TMP/driver.sh" \
        "$HERE/lfl/run_lfl.sh" --case "$2" --domain 440 --inforepo-port 12540 --workroot "$TMP/lfl_seen_$1" > "$TMP/lfl_seen_$1.out" 2>&1
      cat "$TMP/seen_$1" 2>/dev/null
    }
    w="$(seen contract trust_unformed)"
    if [ "$w" = proven_under_contract ]; then ok "a case that expects an optimum proven under contract hands the runner that word"
    else bad "a case that expects an optimum proven under contract hands the runner '$w'"; fi
    w="$(seen proven x_lp_clean)"
    if [ "$w" = proven ]; then ok "a case that expects a proven optimum hands the runner proven"
    else bad "a case that expects a proven optimum hands the runner '$w'"; fi
    w="$(seen none matrix_x_lp_corrupt)"
    if [ "$w" = unset ]; then ok "a case that expects no optimum hands the runner no word, the inherited one unset"
    else bad "a case that expects no optimum hands the runner '$w'"; fi
    # the rung gate: a producer that prints the fixture's own line for the rung, and then ends as told
    cat > "$TMP/producer.sh" <<'PRODUCER'
#!/usr/bin/env bash
/usr/bin/grep -m1 -F "\"config_id\": \"$1\"" "$SELFTEST_FIXTURES"
exit "${SELFTEST_PRODUCER_RC:-0}"
PRODUCER
    chmod +x "$TMP/producer.sh"
    rung() { # <tag> <producer status>
      SELFTEST_PRODUCER_RC="$2" SELFTEST_FIXTURES="$REPO_ROOT/tests/fixtures/bhs/RESULTS.jsonl" PF_E2E_RUNG_PRODUCER="$TMP/producer.sh" \
        "$HERE/gate_rtps.sh" --repository --only d2-ben-cbc-clp --outdir "$TMP/rung_$1" > "$TMP/rung_$1.out" 2>&1
    }
    rung clean 0; expect_rc "the control: the rung's fields are the fixture's and the producer ended 0" zero "$?"
    rung undefined 23; rc=$?
    expect_rc "a producer that ended with a status it does not define fails the rung" nonzero "$rc"
    expect_line "the producer's status is named" "$TMP/rung_undefined.out" "the producer ended with status 23"
    ;;

  lfl_fault_fired)
    # a driver that meets every expectation of a fault row, with the hook's record (or none) at the head of a leaf's
    # stream and 2 MB of the leaf's rounds after it (a pipe holds 64 kB)
    cat > "$TMP/driver.sh" <<'DRIVER'
#!/usr/bin/env bash
work=""; tsv=""; label=""
while [ $# -gt 0 ]; do
  case "$1" in --workdir) work="$2"; shift 2 ;; --tsv) tsv="$2"; shift 2 ;; --label) label="$2"; shift 2 ;; *) shift ;; esac
done
mkdir -p "$work/run/app"
printf '%s\n' "$SELFTEST_DOC" > "$work/run/app/results.json"
printf 'a\tb\tc\td\te\tf\tg\th\t%s\tj\tat-oracle\t2574.7879925660686\t-\t1.0\t-\t1\n' "$label" >> "$tsv"
{ [ "${SELFTEST_HOOK:-yes}" = yes ] && echo 'PF_TEST_FAULT event=model_stale'
  awk 'BEGIN { for (i = 1; i <= 40000; i++) print "PF_LEAF_ROUND round=" i " the stream goes on after the record" }'; } > "$work/run/sub1.out"
: > "$work/run/rmp.out"
exit 0
DRIVER
    chmod +x "$TMP/driver.sh"
    STALE='{"proofStatus": "proven", "overall": {"status": "optimal", "objectiveValue": 2574.7879925660686, "bestBound": 2574.787992566068, "rounds": 1, "diagnostics": ["fault=stale@1048"]}}'
    ALONE='{"proofStatus": "proven", "overall": {"status": "optimal", "objectiveValue": 2573.7879925660686, "bestBound": 2573.787992566068, "rounds": 1, "diagnostics": ["fault=lie@1048"]}}'
    fired() { # <tag> <case> <its document> <the hook's record: yes|no>
      SELFTEST_DOC="$3" SELFTEST_HOOK="$4" PF_E2E_LFL_DRIVER="$TMP/driver.sh" \
        "$HERE/lfl/run_lfl.sh" --case "$2" --domain 440 --inforepo-port 12540 --workroot "$TMP/lfl_$1" > "$TMP/lfl_$1.out" 2>&1
    }
    fired long matrix_x_lp_stale "$STALE" yes; expect_rc "a hook's record at the head of a long stream is found" zero "$?"
    fired none matrix_x_lp_stale "$STALE" no; rc=$?
    expect_rc "the control: a long stream without the hook's record fails the case" nonzero "$rc"
    expect_line "the missing record is named" "$TMP/lfl_none.out" "fault_fired = 'no service recorded that its test hook acted'"
    # a hook armed with nothing to act on: its case requires that no service recorded acting
    fired quiet matrix_x_lp_lie_alone "$ALONE" no; expect_rc "a case expecting no record holds when no service recorded acting" zero "$?"
    fired spoke matrix_x_lp_lie_alone "$ALONE" yes; rc=$?
    expect_rc "the control: a case expecting no record fails when a service recorded acting" nonzero "$rc"
    expect_line "the record is named" "$TMP/lfl_spoke.out" "fault_fired = 'yes', expected 'no'"
    ;;

  lfl_near_bound)
    # A cuOpt case at the integer root taken through its dry-run probe (a pf_App whose dry run passes) to a driver that
    # writes the document and the root's records the case expects; the document's objective and bound are varied.
    mkdir -p "$TMP/passing"
    printf '#!/bin/sh\necho "dry run: the definition is valid"\nexit 0\n' > "$TMP/passing/pf_App"
    chmod 755 "$TMP/passing/pf_App"
    cat > "$TMP/driver.sh" <<'DRIVER'
#!/usr/bin/env bash
work=""; tsv=""; label=""
while [ $# -gt 0 ]; do
  case "$1" in --workdir) work="$2"; shift 2 ;; --tsv) tsv="$2"; shift 2 ;; --label) label="$2"; shift 2 ;; *) shift ;; esac
done
mkdir -p "$work/run/app"
printf '%s\n' "$SELFTEST_DOC" > "$work/run/app/results.json"
printf 'a\tb\tc\td\te\tf\tg\th\t%s\tj\tat-oracle\t132899.99998987274\t132900.0\t1.0\t-\t64\n' "$label" >> "$tsv"
cat > "$work/run/rmp.out" <<'ROOT'
PF_ORACLE_INTEGER event=engine service=1038 campaign=root engine=cuopt engine_status=feasible_found point=1 check=admitted admitted=1 why=admitted point_value=132900
PF_ENGINE_FALLBACK event=not_fired arm=mip service=1038 campaign=root engine=cuopt engine_status=feasible_found engine_fallback=cbc why=point_within_check
PF_ORACLE_INTEGER event=round_zero service=1038 campaign=root master=132899.99999999977 bound=-inf source=none gap=nan gap_rel=nan incumbent=132899.99999999977 closed=0 certified=0
PF_CONTRACT_PROOF_WORD event=envelope service=1038 status=optimal proof_status=proven_under_contract contract=shipped_models trust_round=none why=a_price_below_was_under_contract live_bound=none price_below_under_contract=1
ROOT
exit 0
DRIVER
    chmod +x "$TMP/driver.sh"
    doc() { # <objective> <bound>
      printf '{"proofStatus": "proven_under_contract", "contract": "shipped_models", "overall": {"status": "optimal", "objectiveValue": %s, "bestBound": %s, "rounds": 64, "diagnostics": []}}' "$1" "$2"
    }
    near() { # <tag> <document>
      SELFTEST_DOC="$2" PF_BUILD_DIR="$TMP/passing" PF_E2E_LFL_DRIVER="$TMP/driver.sh" \
        "$HERE/lfl/run_lfl.sh" --case twelve_d4_gpu_mip --domain 440 --inforepo-port 12540 --workroot "$TMP/lfl_$1" > "$TMP/lfl_$1.out" 2>&1
    }
    # the control: 1.0e-5 from the CBC row's value, inside 1e-6 x 132900, and the bound at the value
    near held "$(doc 132899.99998987274 132899.99998987274)"; expect_rc "the control: an objective near the other engine's and a bound at it" zero "$?"
    expect_line "the objective is held at the tolerance" "$TMP/lfl_held.out" "PASS  twelve_d4_gpu_mip: objective_within = 132899.99999999977 1e-6"
    expect_line "the bound is held at or below the objective" "$TMP/lfl_held.out" "PASS  twelve_d4_gpu_mip: bound_at_or_below_objective = yes"
    near below "$(doc 132899.99998987274 132899.5)"; expect_rc "the control: a bound below the objective" zero "$?"
    near far "$(doc 132900.2 132900.2)"; rc=$?
    expect_rc "an objective beyond the tolerance of the other engine's fails the case" nonzero "$rc"
    expect_line "the distance is named" "$TMP/lfl_far.out" "objective_within = 'objective 132900.2 lies"
    near above "$(doc 132899.99998987274 132900.00001)"; rc=$?
    expect_rc "a bound above the objective fails the case" nonzero "$rc"
    expect_line "the bound above is named" "$TMP/lfl_above.out" "bound_at_or_below_objective = 'the bound 132900.00001 lies above the objective 132899.99998987274'"
    near unbounded "$(doc 132899.99998987274 null)"; rc=$?
    expect_rc "a document with no bound fails the case" nonzero "$rc"
    expect_line "the missing bound is named" "$TMP/lfl_unbounded.out" "bound_at_or_below_objective = 'the bound None and the objective 132899.99998987274 are not both published'"
    ;;

  authoring_outputs)
    # each script handed an output path under a regular file, where nothing can be written; and the controls, a
    # writable path. The scorer's one attempt is not an envelope, so pf_App (here /bin/true) is never asked.
    : > "$TMP/plain"
    mkdir -p "$TMP/cands/gen/natural_language/req1"
    printf '{}\n' > "$TMP/cands/gen/natural_language/req1/attempt1.json"
    "$REPO_ROOT/tools/authoring_eval/score.sh" "$TMP/cands" --pf-app /bin/true --out "$TMP/plain/summary.md" > "$TMP/score_bad.out" 2>&1
    expect_rc "a scorer whose summary could not be written fails" nonzero "$?"
    expect_no_line "and does not say it scored" "$TMP/score_bad.out" "RESULT: SCORED"
    "$REPO_ROOT/tools/authoring_eval/score.sh" "$TMP/cands" --pf-app /bin/true --out "$TMP/summary.md" > "$TMP/score_ok.out" 2>&1
    expect_rc "the control: a scorer with a writable summary scores" zero "$?"
    "$REPO_ROOT/tests/promptpack/build_pack.sh" --mode natural_language --out "$TMP/plain/pack.md" > "$TMP/pack_bad.out" 2>&1
    expect_rc "an assembler whose pack could not be written fails" nonzero "$?"
    expect_no_line "and prints no digest of a pack it did not write" "$TMP/pack_bad.out" "  sha256 "
    expect_no_line "nor says it wrote it" "$TMP/pack_bad.out" "  written to "
    "$REPO_ROOT/tests/promptpack/build_pack.sh" --mode natural_language --out "$TMP/pack.md" > "$TMP/pack_ok.out" 2>&1
    expect_rc "the control: an assembler with a writable path writes the pack" zero "$?"
    ;;

  lfl_unreached_host)
    # a product map placing a leaf on a second host, harness maps that do and do not reach it, and a driver that
    # records that it ran
    printf 'host elsewhere address=192.0.2.7\nplace sub1 elsewhere\n' > "$TMP/product.map"
    printf 'ssh nearby ssh nearby\nhost nearby repo=/r build=/r/b root=/x\n' > "$TMP/other.map"
    printf 'ssh elsewhere ssh elsewhere\nhost elsewhere repo=/r build=/r/b root=/x\n' > "$TMP/named.map"
    cat > "$TMP/driver.sh" <<'DRIVER'
#!/usr/bin/env bash
echo ran >> "$SELFTEST_RAN"
exit 2
DRIVER
    chmod +x "$TMP/driver.sh"
    two_host() { # <tag> <harness map file name, or - for none>
      if [ "$2" = - ]; then
        env -u PF_E2E_HOST_MAP SELFTEST_RAN="$TMP/ran_$1" PF_E2E_LFL_HOST_MAP="$TMP/product.map" PF_E2E_LFL_DRIVER="$TMP/driver.sh" \
          "$HERE/lfl/run_lfl.sh" --case two_host_k4 --domain 440 --inforepo-port 12540 --workroot "$TMP/lfl_$1" > "$TMP/lfl_$1.out" 2>&1
      else
        SELFTEST_RAN="$TMP/ran_$1" PF_E2E_LFL_HOST_MAP="$TMP/product.map" PF_E2E_HOST_MAP="$TMP/$2" PF_E2E_LFL_DRIVER="$TMP/driver.sh" \
          "$HERE/lfl/run_lfl.sh" --case two_host_k4 --domain 440 --inforepo-port 12540 --workroot "$TMP/lfl_$1" > "$TMP/lfl_$1.out" 2>&1
      fi
    }
    for tag in other none; do
      case "$tag" in other) two_host other other.map ;; none) two_host none - ;; esac; rc=$?
      if [ "$rc" = 77 ]; then ok "$tag: the case is skipped (status 77)"; else bad "$tag: status $rc, wanted 77 (skipped)"; fi
      expect_line "$tag: the skip names the host it cannot reach" "$TMP/lfl_$tag.out" "places services on elsewhere, which PF_E2E_HOST_MAP does not say how to reach"
      if [ -e "$TMP/ran_$tag" ]; then bad "$tag: the driver ran"; else ok "$tag: nothing ran"; fi
    done
    two_host named named.map; rc=$?
    if [ -e "$TMP/ran_named" ] && [ "$rc" != 77 ]; then ok "the control: a host the harness reaches runs (status $rc, the driver ran)"
    else bad "the control: a host the harness reaches did not run (status $rc)"; fi
    ;;

  record_texts)
    # THE RECORDS SAY WHAT HAPPENED IN PRODUCT TERMS. No string literal of a product source names a development step
    # (M-<n>) or a design memo's ruling ((D<n>), seams<n>) or a pass to come; the deep gate's coverage list of lane
    # ids is the one listing of internal names a message carries.
    hits="$(cd "$REPO_ROOT" && /usr/bin/grep -nE '"[^"]*(\bM-[0-9]+\b|\(D[0-9]+\)|seams[0-9]|retiring in pass)[^"]*"' \
            -- *.cpp *.h pf_zimpl/*.cpp pf_zimpl/*.h 2>/dev/null | head -5)"
    if [ -z "$hits" ]; then ok "no product string names a development step, a ruling or a pass"
    else bad "a product string names one: $hits"; fi
    ;;

  null_branch)
    # NO CONDITIONAL READS THROUGH THE POINTER IT FOUND NULL. Every product source is scanned for `(p != nullptr) ? ...
    # : p->` and `(p == nullptr) ? p->`, within one statement.
    python3 - "$REPO_ROOT" > "$TMP/null_branch.out" <<'PYNB'
import glob, os, re, sys
root = sys.argv[1]
pattern = re.compile(r"\((\w+)\s*!=\s*nullptr\)\s*\?[^;]*?:\s*\1\s*->|\((\w+)\s*==\s*nullptr\)\s*\?\s*\2\s*->")
for path in sorted(glob.glob(os.path.join(root, "*.cpp")) + glob.glob(os.path.join(root, "*.h"))):
    text = open(path, errors="replace").read()
    for m in pattern.finditer(text):
        print("%s:%d" % (os.path.basename(path), text.count("\n", 0, m.start()) + 1))
PYNB
    if [ ! -s "$TMP/null_branch.out" ]; then ok "no conditional reads through the pointer it found null"
    else bad "a conditional reads through the pointer it found null: $(head -5 "$TMP/null_branch.out" | tr '\n' ' ')"; fi
    ;;

  one_locale)
    # ONE LOCALE FOR EVERY TEST: every test the build tree registers carries LC_ALL=C.UTF-8 in its environment, and
    # under it GNU sed's [a-z] holds i (a Turkish locale leaves it out).
    if ! command -v ctest > /dev/null 2>&1 || [ ! -d "${PF_BUILD_DIR:-}" ]; then
      bad "no ctest or no PF_BUILD_DIR to read the registrations from"
    else
      ctest --test-dir "$PF_BUILD_DIR" --show-only=json-v1 > "$TMP/registrations.json" 2>/dev/null
      python3 - "$TMP/registrations.json" > "$TMP/locale.out" <<'PY'
import json, sys
tests = json.load(open(sys.argv[1]))["tests"]
without = []
for t in tests:
    env = [v for p in t.get("properties", []) if p.get("name") == "ENVIRONMENT" for v in p.get("value", [])]
    if "LC_ALL=C.UTF-8" not in env:
        without.append(t["name"])
print("registered=%d without=%d first=%s" % (len(tests), len(without), ",".join(without[:3]) or "-"))
PY
      expect_line "every registered test runs under C.UTF-8" "$TMP/locale.out" "without=0 "
    fi
    if [ "$(printf 'Optimal\n' | LC_ALL=C.UTF-8 sed -n 's/^\([A-Za-z]*\).*/\1/p')" = Optimal ]; then ok "under it [A-Za-z] holds every letter of Optimal"
    else bad "under C.UTF-8 [A-Za-z] does not hold every letter of Optimal"; fi
    ;;

  account_and_build_dir)
    # TWO TESTS THAT DEPENDED ON WHERE THEY RAN: the catalog export's read-only case skips (77, and its registration
    # reads 77 as Skipped) where it runs as root, and the deep runner takes its binaries from PF_BUILD_DIR first.
    ac="$REPO_ROOT/tests/e2e/assert_catalog_export_write_failure.py"
    if /usr/bin/grep -q 'if os.geteuid() == 0:' "$ac" && /usr/bin/grep -q 'raise SystemExit(77)' "$ac"; then
      ok "the catalog export's read-only case skips as root (exit 77)"
    else bad "the catalog export's read-only case does not skip as root"; fi
    expect_line "its registration reads 77 as Skipped" "$REPO_ROOT/CMakeLists.txt" 'set_tests_properties(pf_CatalogExportKeepsThePriorFile PROPERTIES SKIP_RETURN_CODE 77)'
    expect_line "the deep runner looks in PF_BUILD_DIR first" "$REPO_ROOT/tests/e2e/run_spec_validate_deep.sh" 'for candidate in ${PF_BUILD_DIR:+"$PF_BUILD_DIR/$name"} "$REPO/build-tests/$name" "$REPO/build/$name"; do'
    ;;

  unchecked_passes)
    # A TEST THAT CHECKED NOTHING DOES NOT PASS. The monolith oracle with no vendor tool to run ends 77 (Skipped under
    # its registration), and the cuts test given a case name it does not know ends non-zero.
    PATH=/usr/bin:/bin PF_ZIMPL_BIN= PF_CBC_BIN= PF_HIGHS_BIN= HOME="$TMP/novendor" \
      "$REPO_ROOT/tests/tools/monolith_oracle.sh" --pf-app "${PF_BUILD_DIR:-$REPO_ROOT/build-tests}/pf_App" \
      --zimpl "" --cbc "" --highs "" > "$TMP/mono.out" 2>&1
    rc=$?
    if [ "$rc" = 77 ]; then ok "the monolith oracle with no vendor tool ends 77"; else bad "the monolith oracle with no vendor tool ended $rc"; fi
    if [ -x "${PF_BUILD_DIR:-}/pf_BendersCuts_Tests" ]; then
      "$PF_BUILD_DIR/pf_BendersCuts_Tests" no_such_case > "$TMP/cuts.out" 2>&1; rc=$?
      if [ "$rc" != 0 ]; then ok "the cuts test given an unknown case name fails (status $rc)"; else bad "the cuts test given an unknown case name passed"; fi
    else
      bad "no pf_BendersCuts_Tests under PF_BUILD_DIR"
    fi
    ;;

  rejection_streams)
    # A REFUSED COMMAND IS FOUND ON EITHER STREAM. The document asserter on a run that met every other check and whose
    # one state.command_rejected record is on a service's error stream fails, and names the record; the eleven
    # asserters that read the services' streams for the record read their error streams too.
    w="$TMP/reject"; mkdir -p "$w/app"
    printf '{"proofStatus":"proven","overall":{"status":"optimal","objectiveValue":7.0,"bestBound":7.0,"final":true,"isRoot":true}}\n' > "$w/app/results.json"
    : > "$w/rmp.out"; : > "$w/sub1.out"; : > "$w/sub2.out"
    printf '{"severity":"error","category":"state","code":"state.command_rejected","native_detail":"machine=pf_RmpSolverStateMachine; state=st_READY; legacy_state=st_READY; trigger=cmd_SETUP"}\n' > "$w/rmp.err"
    "$HERE/assert_document.sh" "$w" 7.0 > "$TMP/reject.out" 2>&1
    expect_line "a refusal on an error stream is counted" "$TMP/reject.out" "1 state.command_rejected record(s)"
    # a machine in st_NONE (a replay to a service just started, or the setup a refused document ended) and a record that
    # names no machine (an abort escalation) are not a refusal by a machine holding a problem
    printf '{"code":"state.command_rejected","native_detail":"machine=pf_SubprobSolverStateMachine; state=st_NONE; legacy_state=st_NONE; trigger=ev_allocation_received"}\n{"code":"state.command_rejected","native_detail":"block=-1; subproblem_service_id=10058; cause=stopped; policy=abort; source=attribute"}\n' > "$w/rmp.err"
    "$HERE/assert_document.sh" "$w" 7.0 > "$TMP/reject2.out" 2>&1
    expect_line "a machine in st_NONE and a record naming no machine are no live refusal" "$TMP/reject2.out" "no command refused by a machine holding a problem (2 record(s) of a machine in st_NONE or naming none)"
    expect_no_line "and they fail nothing" "$TMP/reject2.out" "state.command_rejected record(s)"
    for a in assert_document.sh assert_pfe006_farm.sh assert_resource.sh assert_pfe006_k1_fail.sh assert_pfe001.sh \
             assert_inline.sh assert_pfe_certify.sh assert_pfe004h.sh assert_pfe006_k1.sh assert_pfe_fallback.sh \
             assert_pfe_mixed.sh; do
      line="$(/usr/bin/grep -n -F 'count "$f" "state.command_rejected"' "$HERE/$a" | head -1 | cut -d: -f1)"
      loop="$(/usr/bin/head -n "$line" "$HERE/$a" | /usr/bin/grep -E 'for (f|stream) in' | tail -1)"
      case "$loop" in *.err*) ok "$a reads the error streams for refusals" ;; *) bad "$a reads standard output only: $loop" ;; esac
    done
    ;;

  repo_root)
    # THE HARNESS FINDS ITS ROOT WITHOUT GIT: no script under tests/ or tools/ asks git for the tree's root, save the
    # inline lane's asserter (which falls back to its own location) and the encoding gate (whose subject is the git
    # work tree itself).
    hits="$(cd "$REPO_ROOT" && /usr/bin/grep -rl --include='*.sh' --include='*.py' 'rev-parse --show-toplevel' tests tools 2>/dev/null \
            | /usr/bin/grep -v -x -e 'tests/e2e/assert_inline.sh' -e 'tests/tools/enc_gate.sh' -e 'tests/e2e/selftest_gate.sh' | head -5)"
    if [ -z "$hits" ]; then ok "no harness script asks git for the tree's root (the two named aside)"
    else bad "harness scripts ask git for the tree's root: $(echo "$hits" | tr '\n' ' ')"; fi
    ;;

  cmake_floors)
    # THE TREE DECLARES THE CMAKE IT NEEDS: the presets declare at least what their schema version needs (3: 3.21),
    # and a configure that registers tests stops below 3.22, which ENVIRONMENT_MODIFICATION needs.
    python3 - "$REPO_ROOT/CMakePresets.json" > "$TMP/presets.out" 2>&1 <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
need = {1: (3, 19), 2: (3, 20), 3: (3, 21), 4: (3, 23), 5: (3, 24), 6: (3, 25), 7: (3, 27), 8: (3, 28), 9: (3, 30), 10: (3, 31)}
want = need.get(d.get("version"), (99, 0))
got = (d.get("cmakeMinimumRequired", {}).get("major", 0), d.get("cmakeMinimumRequired", {}).get("minor", 0))
print("schema=%s declared=%d.%d needed=%d.%d %s" % (d.get("version"), got[0], got[1], want[0], want[1], "held" if got >= want else "short"))
PY
    expect_line "the presets declare the CMake their schema version needs" "$TMP/presets.out" " held"
    expect_line "a configure that registers tests stops below CMake 3.22" "$REPO_ROOT/CMakeLists.txt" 'if(pf_registered_tests AND CMAKE_VERSION VERSION_LESS 3.22)'
    ;;

  host_maps)
    # THE HOST MAPS BELONG TO THE RUNS REGISTERED FOR TWO HOSTS. The reading both runners rest on (lib.sh's
    # pf_lib_read_host_maps) and the registrations: a reach file with no placement is ignored, not refused; a placement
    # with no reach skips with its reason; no test of the fast suite reads either map from the shell around ctest.
    . "$HERE/lib.sh"
    printf 'host local address=192.0.2.1\nhost elsewhere address=192.0.2.7\nplace sub1 elsewhere\n' > "$TMP/product.map"
    printf 'ssh elsewhere ssh elsewhere\nhost elsewhere repo=/r build=/r/b root=/x\n' > "$TMP/reach.map"
    printf 'ssh nearby ssh nearby\nhost nearby repo=/r build=/r/b root=/x\n' > "$TMP/other.map"
    read_maps() {   # <product map or empty> <reach map or empty>: the function's status, in a shell of its own
      ( PF_HM_ON=0
        declare -A PF_HM_ADDR=() PF_HM_SSH=() PF_HM_REPO=() PF_HM_BUILD=() PF_HM_ENV=() PF_HM_ROOT=() PF_HM_PIDS=()
        declare -a PF_HM_PLACE=()
        if [ -n "$2" ]; then export PF_E2E_HOST_MAP="$2"; else unset PF_E2E_HOST_MAP; fi
        pf_lib_read_host_maps "$1"; rc=$?
        echo "status=$rc on=$PF_HM_ON reach=${PF_E2E_HOST_MAP:-unset} skip=${PF_HM_SKIP:-}"
        exit "$rc" )
    }
    read_maps "" "$TMP/reach.map" > "$TMP/hm_noplace.out" 2>&1; expect_rc "a reach file with no placement is not refused" zero "$?"
    expect_line "it is ignored, and says so" "$TMP/hm_noplace.out" "PF_E2E_HOST_MAP ignored: this run places no service on another host"
    expect_line "and the run reads no reach" "$TMP/hm_noplace.out" "reach=unset"
    read_maps "$TMP/product.map" "" > "$TMP/hm_noreach.out" 2>&1; rc=$?
    if [ "$rc" = 77 ]; then ok "a placement with no reach skips (status 77)"; else bad "a placement with no reach: status $rc, wanted 77"; fi
    expect_line "the skip names the host it cannot reach" "$TMP/hm_noreach.out" "places services on elsewhere, which PF_E2E_HOST_MAP does not say how to reach"
    read_maps "$TMP/product.map" "$TMP/other.map" > "$TMP/hm_other.out" 2>&1; rc=$?
    if [ "$rc" = 77 ]; then ok "a reach of another host skips too (status 77)"; else bad "a reach of another host: status $rc, wanted 77"; fi
    read_maps "$TMP/product.map" "$TMP/reach.map" > "$TMP/hm_both.out" 2>&1; expect_rc "the control: a placement the reach names is read" zero "$?"
    # the example files a second host needs read as a pair, and the example profile is a deploy profile
    read_maps "$HERE/examples/two_hosts/host_map.place" "$HERE/examples/two_hosts/host_map.reach" > "$TMP/hm_examples.out" 2>&1
    expect_rc "the example placement and reach files read as a pair" zero "$?"
    if python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); sys.exit(0 if d.get("schemaVersion")=="pf.deploy_profile.v1" and d["placements"]["priceSubproblem"] in d["hosts"] else 1)' \
         "$HERE/examples/two_hosts/remote_profile.json"; then ok "the example remote profile is a deploy profile placing on a host it names"
    else bad "the example remote profile is not a deploy profile placing on a host it names"; fi
    bash -n "$HERE/examples/two_hosts/ssh_to_host.sh" && ok "the example ssh wrapper parses" || bad "the example ssh wrapper does not parse"
    if [ -n "${PF_BUILD_DIR:-}" ] && [ -d "$PF_BUILD_DIR" ]; then
      ctest --test-dir "$PF_BUILD_DIR" --show-only=json-v1 > "$TMP/tests.json" 2>/dev/null
      python3 - "$TMP/tests.json" > "$TMP/hm_tests.out" <<'PY'
import json, sys
tests = json.load(open(sys.argv[1]))["tests"]
reading, fast, two = [], 0, []
for t in tests:
    props = {p["name"]: p["value"] for p in t.get("properties", [])}
    mods = props.get("ENVIRONMENT_MODIFICATION", [])
    ignores = "PF_E2E_HOST_MAP=unset:" in mods and "PF_E2E_LFL_HOST_MAP=unset:" in mods
    if "lane" in props.get("LABELS", []):
        if t["name"] == "pf_e2e_lfl_two_host_k4" and not ignores: two.append(t["name"])
        continue
    fast += 1
    if not ignores: reading.append(t["name"])
print("fast=%d reading=%d two_host_reads=%d %s" % (fast, len(reading), len(two), " ".join(reading[:5])))
PY
      expect_line "no test of the fast suite reads a host map from the shell" "$TMP/hm_tests.out" " reading=0 "
      expect_line "the control: the lane registered for two hosts reads them" "$TMP/hm_tests.out" " two_host_reads=1 "
    else
      bad "the registrations: no build directory (PF_BUILD_DIR) to read them from"
    fi
    ;;

  lfl_disk_floor)
    # a df that reports the disk holding the work root as full, or as roomy, and a driver that records each row it ran
    mkdir -p "$TMP/full" "$TMP/roomy"
    cat > "$TMP/full/df" <<'DF'
#!/usr/bin/env bash
printf 'Filesystem 1024-blocks Used Available Capacity Mounted on\nstandin 104857600 104857599 1 100%% /\n'
DF
    cat > "$TMP/roomy/df" <<'DF'
#!/usr/bin/env bash
printf 'Filesystem 1024-blocks Used Available Capacity Mounted on\nstandin 104857600 1 104857599 1%% /\n'
DF
    chmod +x "$TMP/full/df" "$TMP/roomy/df"
    cat > "$TMP/driver.sh" <<'DRIVER'
#!/usr/bin/env bash
echo ran >> "$SELFTEST_RAN"
exit 2
DRIVER
    chmod +x "$TMP/driver.sh"
    suite() { # <tag> <the df that stands in>
      SELFTEST_RAN="$TMP/ran_$1" PATH="$TMP/$2:$PATH" PF_E2E_LFL_DRIVER="$TMP/driver.sh" \
        "$HERE/lfl/run_lfl.sh" --suite matrix --domain 440 --inforepo-port 12540 --workroot "$TMP/lfl_$1" > "$TMP/lfl_$1.out" 2>&1
    }
    suite below full; rc=$?
    expect_rc "a suite on a disk below the floor fails" nonzero "$rc"
    expect_line "and names the row it did not run" "$TMP/lfl_below.out" "the suite stops before matrix_x_lp_clean"
    if [ -e "$TMP/ran_below" ]; then bad "below the floor the suite ran $(wc -l < "$TMP/ran_below") row(s)"; else ok "below the floor no row ran"; fi
    suite above roomy
    if [ -e "$TMP/ran_above" ] && ! /usr/bin/grep -q "the suite stops before" "$TMP/lfl_above.out"; then
      ok "the control: above the floor the suite runs its rows ($(wc -l < "$TMP/ran_above"))"
    else
      bad "the control: above the floor the suite did not run its rows"
    fi
    ;;

  chaos_exit)
    mk() { # <tag> <summary lines...>
      local w="$TMP/chaos_$1"; shift; mkdir -p "$w"
      printf 'chaos=delay_price_reply_ms applied arg=10\n' > "$w/sub1.err"; : > "$w/sub1.out"
      printf '%s\n' "$@" > "$w/summary.txt"
    }
    mk clean "--- teardown ---" "PF_E2E_EXIT services=3 abnormal=0" "  teardown complete"
    mk crashed "--- teardown ---" "  exit status 139: sub1 (pid 4711)" "PF_E2E_EXIT services=3 abnormal=1" "  teardown complete"
    mk unrecorded "--- teardown ---" "  teardown complete"
    "$HERE/assert_nested_chaos.sh" "$TMP/chaos_clean" sub1 delay_price_reply_ms:10 > "$TMP/chaos_clean.out" 2>&1
    expect_rc "the control: a service that left with status 0" zero "$?"
    "$HERE/assert_nested_chaos.sh" "$TMP/chaos_crashed" sub1 delay_price_reply_ms:10 > "$TMP/chaos_crashed.out" 2>&1; rc=$?
    expect_rc "a service that ended on a signal without a word on its streams fails the check" nonzero "$rc"
    expect_line "its status is named" "$TMP/chaos_crashed.out" "sub1 ended with exit status 139"
    "$HERE/assert_nested_chaos.sh" "$TMP/chaos_unrecorded" sub1 delay_price_reply_ms:10 > "$TMP/chaos_unrecorded.out" 2>&1
    expect_rc "a teardown that recorded no exit statuses fails the check" nonzero "$?"
    printf 'WARNING: ThreadSanitizer: data race (pid=4711)\n' >> "$TMP/chaos_clean/sub1.err"
    "$HERE/assert_nested_chaos.sh" "$TMP/chaos_clean" sub1 delay_price_reply_ms:10 > "$TMP/chaos_race.out" 2>&1
    expect_rc "a sanitizer's data-race report on the service's stream fails the check" nonzero "$?"
    ;;

  wb_unreadable)
    w="$TMP/wb"; mkdir -p "$w/out"
    "$HERE/assert_wb_results.sh" "$w" > "$TMP/wb_results.out" 2>&1
    expect_rc "the results asserter fails on a capture with nothing in it" nonzero "$?"
    expect_line "the unreadable results query is a named failure" "$TMP/wb_results.out" "query: no answer to read"
    "$HERE/assert_wb_continuous.sh" "$w" > "$TMP/wb_continuous.out" 2>&1
    expect_rc "the continuous asserter fails on a capture with nothing in it" nonzero "$?"
    expect_line "the unreadable results answer is a named failure" "$TMP/wb_continuous.out" "results: no answer to read"
    expect_line "the results query's exit is required" "$TMP/wb_continuous.out" "results: the campaign's results query answered: expected exit 0"
    ;;

  wb_audit_missing)
    for asserter in assert_wb_auto.sh assert_wb_launch.sh assert_wb_named.sh assert_wb_spawn.sh assert_wb_remote.sh assert_wb_fail.sh; do
      w="$TMP/audit_${asserter%.sh}"; mkdir -p "$w/out"
      case "$asserter" in
        assert_wb_remote.sh) echo "scenario : wb-remote-1" > "$w/summary.txt" ;;
        assert_wb_fail.sh)   echo "scenario : wb-fail-4" > "$w/summary.txt" ;;
      esac
      "$HERE/$asserter" "$w" > "$w.out" 2>&1
      expect_line "$asserter: a missing survivors file is a named failure" "$w.out" "(owned_alive_after_stop.txt) is missing"
      expect_no_line "$asserter: a missing survivors file is not zero survivors" "$w.out" "ZERO owned processes remain"
    done
    expect_line "assert_wb_fail.sh: RF-4 without an adoption inside the wait fails" "$TMP/audit_assert_wb_fail.out" "RF-4: no adoption by the un-frozen leaf inside the wait"
    expect_line "run_workbench.sh: RF-4's baseline is counted before the leaf resumes" "$HERE/run_workbench.sh" "adopted_before=\${adopted_before:-0}"
    expect_line "run_workbench.sh: RF-4's wait that ran out is recorded as timeout" "$HERE/run_workbench.sh" 'echo "adopted_after_cont_100ms=timeout"'
    ;;

  wb_log_floor)
    mk() { # <tag> <filtered lines json>
      local w="$TMP/logs_$1"; mkdir -p "$w/out"
      printf '{"lineCount": 3, "lines": [{"service": "sub1", "pid": 11, "structured": false, "line": "banner"}, {"service": "sub1", "pid": 11, "structured": true, "level": "error", "line": "{\\"severity\\":\\"error\\",\\"code\\":\\"x.y\\"}"}, {"service": "sub2", "pid": 12, "structured": true, "level": "info", "line": "{\\"severity\\":\\"info\\"}"}]}\n' > "$w/out/logs_fanin.json"
      printf '%s\n' "$2" > "$w/out/logs_level.json"
    }
    mk kept '{"lineCount": 2, "lines": [{"service": "sub1", "pid": 11, "structured": false, "line": "banner"}, {"service": "sub1", "pid": 11, "structured": true, "level": "error", "line": "{\"severity\":\"error\",\"code\":\"x.y\"}"}]}'
    mk stripped '{"lineCount": 1, "lines": [{"service": "sub1", "pid": 11, "structured": false, "line": "banner"}]}'
    "$HERE/assert_wb_logs.sh" "$TMP/logs_kept" > "$TMP/logs_kept.out" 2>&1
    expect_line "the control: the error line that survived is counted" "$TMP/logs_kept.out" "every error or fatal line of the unfiltered stream survived the floor (1)"
    "$HERE/assert_wb_logs.sh" "$TMP/logs_stripped" > "$TMP/logs_stripped.out" 2>&1
    expect_line "a floor that stripped every structured record is a named failure" "$TMP/logs_stripped.out" "did not survive the error floor"
    ;;

  document_proof_word)
    # THE DOCUMENT RUNNER ASSERTS THE PROOF WORD where the lane expects an optimum: a result copied with its word
    # altered fails, as do a word the lane did not expect and no word.
    mkw() {   # $1 dir, $2 the top-level proofStatus as JSON, or ABSENT
      mkdir -p "$1/app"; echo 0 > "$1/app_exit_code"
      pw=""; [ "$2" = ABSENT ] || pw="\"proofStatus\":$2,"
      printf '{%s"overall":{"status":"optimal","objectiveValue":7.0,"provenance":{"pricing":"distributed","substitutedBlocks":[]}}}\n' "$pw" > "$1/app/results.json"
      printf 'ROOT_NODE=root\nSERVICE=rmp\t1038\troot\tpriceMaster\troot_model\t0\n' > "$1/derived.txt"
    }
    mkw "$TMP/pw_proven" '"proven"'
    "$HERE/assert_document.sh" "$TMP/pw_proven" > "$TMP/pw_proven.out" 2>&1; expect_rc "control: a proven optimum passes" zero "$?"
    expect_line "the word is asserted" "$TMP/pw_proven.out" 'PASS  proof word: proven'
    cp -r "$TMP/pw_proven" "$TMP/pw_altered"
    sed -i 's/"proofStatus":"proven"/"proofStatus":"unproven"/' "$TMP/pw_altered/app/results.json"
    "$HERE/assert_document.sh" "$TMP/pw_altered" > "$TMP/pw_altered.out" 2>&1; expect_rc "the same result copied with its word altered to unproven fails" nonzero "$?"
    expect_line "the altered word is named" "$TMP/pw_altered.out" "FAIL  proof word: 'unproven' (expected proven)"
    mkw "$TMP/pw_contract" '"proven_under_contract"'
    "$HERE/assert_document.sh" "$TMP/pw_contract" > "$TMP/pw_contract.out" 2>&1; expect_rc "a proof under contract where a proof is expected fails" nonzero "$?"
    PF_E2E_EXPECT_PROOF=proven_under_contract "$HERE/assert_document.sh" "$TMP/pw_contract" > "$TMP/pw_contract2.out" 2>&1
    expect_rc "a lane that names the contract's word passes on it" zero "$?"
    mkw "$TMP/pw_none" ABSENT
    "$HERE/assert_document.sh" "$TMP/pw_none" > "$TMP/pw_none.out" 2>&1; expect_rc "a document that carries no word fails" nonzero "$?"
    expect_line "the runner takes the lane's word" "$HERE/run_document.sh" '    --expect-proof)     EXPECT_PROOF='
    expect_line "and hands it to the asserter" "$HERE/run_document.sh" 'PF_E2E_EXPECT_PROOF="${EXPECT_PROOF:-${PF_E2E_EXPECT_PROOF:-proven}}"'
    ;;
  bound_checks)
    # a passing workdir of the remote-substitute lane, as its asserter reads one
    mkw() {   # $1 dir, $2 the overall envelope's bestBound JSON, $3 its diagnostics JSON
      mkdir -p "$1/app"; echo 10 > "$1/app_exit_code"
      printf '{"proofStatus":"unproven","overall":{"status":"feasible","objectiveValue":8.0,"bestBound":%s,"diagnostics":%s,"serviceErrors":[],"provenance":{"pricing":"mixed","substitutedBlocks":[{"subproblemServiceId":10058,"mechanism":"dip_cbc_fallback","policy":"substitute","firstRound":1,"roundsSkipped":1,"cause":"reported_failure"}]},"degradedBlocks":[{"blockId":1,"subproblemServiceId":10058,"reason":"reported_failure"}]}}\n' "$2" "$3" > "$1/app/results.json"
    }
    run_lr() { env -u PF_SUBPROB_POLICY_10058 PF_SUBPROB_REPLY_TIMEOUT_SECONDS=15 "$HERE/assert_lr_remote_substitute.sh" "$1" > "$1.out" 2>&1; }
    mkw "$TMP/lr_ok" null '["absent=bestBound,gap"]'
    run_lr "$TMP/lr_ok"; expect_rc "control: the remote-substitute lane's envelope with no bound passes" zero "$?"
    mkw "$TMP/lr_sentinel" -1e100 '[]'
    run_lr "$TMP/lr_sentinel"; expect_rc "a solver sentinel (-1e100) published as the bound fails the lane" nonzero "$?"
    mkw "$TMP/lr_earned" 8.0 '[]'
    run_lr "$TMP/lr_earned"; expect_rc "an earned-looking bound (8.0) where none stood before the stand-in fails the lane" nonzero "$?"
    # every other asserter that sets a published bound against its oracle takes only a value in hand
    for asserter in assert_pfe006_debt.sh assert_pfe006_debt_cuopt.sh assert_pfe006_escalate.sh assert_pfe006_farm_cuopt.sh \
                    assert_pfe006_k1_fail.sh assert_pfe006_mixed_policy.sh assert_pfe006_rider_drop.sh assert_pfe006_rider_recover.sh \
                    assert_pfe006_sampled.sh assert_pfe006_sampled_cuopt.sh assert_pfe006_stale_caught.sh; do
      expect_line "$asserter: its bound check takes only a value in hand" "$HERE/$asserter" "sys.exit(0 if abs(v) < 1.0e30 and v <= "
      expect_no_line "$asserter: no bound check by the upper inequality alone" "$HERE/$asserter" "sys.exit(0 if float('\$best_bound') <="
    done
    expect_line "assert_cuopt_smoke.sh: its bound check takes only a value in hand" "$HERE/assert_cuopt_smoke.sh" 'abs(value) < 1.0e30 and value <= oracle + 0.005'
    # the in-hand predicate itself, as the asserters write it
    for v in -1e100 1e31 nan inf; do
      python3 -c "import sys; v = float('$v'); sys.exit(0 if abs(v) < 1.0e30 and v <= 8.0 + 0.005 else 1)" 2>/dev/null
      expect_rc "the predicate refuses $v" nonzero "$?"
    done
    python3 -c "import sys; v = float('7.5'); sys.exit(0 if abs(v) < 1.0e30 and v <= 8.0 + 0.005 else 1)"
    expect_rc "the predicate takes a valid bound (7.5)" zero "$?"
    ;;

  document_checks)
    mkd() {   # $1 dir, $2 the overall envelope's objective JSON, $3 its provenance JSON, $4 the root's master role
      mkdir -p "$1/app"; echo 0 > "$1/app_exit_code"
      printf '{"proofStatus":"proven","overall":{"status":"optimal","objectiveValue":%s,"provenance":%s}}\n' "$2" "$3" > "$1/app/results.json"
      printf 'ROOT_NODE=root\nSERVICE=rmp\t1038\troot\t%s\troot_model\t0\n' "$4" > "$1/derived.txt"
    }
    mkd "$TMP/doc_ok" 7.0 '{"pricing":"distributed","substitutedBlocks":[]}' priceMaster
    "$HERE/assert_document.sh" "$TMP/doc_ok" > "$TMP/doc_ok.out" 2>&1; expect_rc "control: an optimal 7.0, distributed, passes" zero "$?"
    mkd "$TMP/doc_null" null '{"pricing":"distributed","substitutedBlocks":[]}' priceMaster
    "$HERE/assert_document.sh" "$TMP/doc_null" > "$TMP/doc_null.out" 2>&1; expect_rc "an optimal document with a null objective fails" nonzero "$?"
    pf_index=0
    for pf_objective in '"7.0"' -1e100 1e100 -1e30 1e30; do
      pf_index=$((pf_index + 1))
      pf_doc="$TMP/doc_invalid_$pf_index"
      mkd "$pf_doc" "$pf_objective" '{"pricing":"distributed","substitutedBlocks":[]}' priceMaster
      "$HERE/assert_document.sh" "$pf_doc" > "$pf_doc.out" 2>&1
      pf_rc=$?
      if [ "$pf_rc" = 1 ]; then
        ok "objective $pf_objective is not a numeric value in hand: status 1"
      else
        bad "objective $pf_objective: status $pf_rc, expected 1"
      fi
      expect_line "the invalid objective is named" "$pf_doc.out" 'FAIL  envelope objective:'
    done
    for pf_objective in 0 7.0 -10 -9e29 9e29; do
      pf_index=$((pf_index + 1))
      pf_doc="$TMP/doc_valid_$pf_index"
      mkd "$pf_doc" "$pf_objective" '{"pricing":"distributed","substitutedBlocks":[]}' priceMaster
      "$HERE/assert_document.sh" "$pf_doc" > "$pf_doc.out" 2>&1
      expect_rc "numeric objective $pf_objective is a value in hand" zero "$?"
    done
    mkd "$TMP/doc_noprov" 7.0 '{}' priceMaster
    "$HERE/assert_document.sh" "$TMP/doc_noprov" > "$TMP/doc_noprov.out" 2>&1; expect_rc "a price root's document with no pricing provenance fails" nonzero "$?"
    mkd "$TMP/doc_resource" 7.0 '{}' resourceMaster
    "$HERE/assert_document.sh" "$TMP/doc_resource" > "$TMP/doc_resource.out" 2>&1; expect_rc "a resource root's document with no pricing field passes, as the page allows" zero "$?"
    # the runner: the coverage table is appended to only inside record_coverage_row, which runs only right before a PASS
    runner="$HERE/run_document.sh"
    appends="$(/usr/bin/grep -n '>> "\$COVERAGE_TSV"' "$runner" | cut -d: -f1)"
    fn_start="$(/usr/bin/grep -n '^record_coverage_row() {' "$runner" | cut -d: -f1)"
    fn_end="$(awk -v s="$fn_start" 'NR > s && /^}/ {print NR; exit}' "$runner")"
    inside=1
    for line in $appends; do { [ -n "$fn_start" ] && [ "$line" -gt "$fn_start" ] && [ "$line" -lt "${fn_end:-0}" ]; } || inside=0; done
    if [ -n "$appends" ] && [ "$inside" = 1 ]; then ok "run_document.sh appends a coverage row only inside record_coverage_row"; else bad "run_document.sh appends a coverage row outside record_coverage_row (lines $appends)"; fi
    calls="$(/usr/bin/grep -nE '^[[:space:]]*record_coverage_row$' "$runner" | cut -d: -f1)"
    each=1
    for line in $calls; do
      sed -n "$((line + 1))p" "$runner" | /usr/bin/grep -qF 'echo "RESULT: PASS (document' || each=0
    done
    if [ -n "$calls" ] && [ "$each" = 1 ]; then ok "every call of record_coverage_row is followed at once by the run's PASS line"; else bad "record_coverage_row is called where a verdict could still fail the run"; fi
    # a remote stop that did not reach its host is checked, and fails the run before any PASS line
    expect_line "run_document.sh: the remote stop's status is read" "$runner" 'rc="${PIPESTATUS[0]}"'
    gates=1
    for line in $calls; do sed -n "$((line - 1))p" "$runner" | /usr/bin/grep -qE '^[[:space:]]*remote_stop_gate$' || gates=0; done
    if [ -n "$calls" ] && [ "$gates" = 1 ]; then ok "every PASS path passes the remote-stop gate first"; else bad "a PASS path does not pass the remote-stop gate"; fi
    # the --then reporter, as the runner holds it, on a second envelope with no status: it says none, which fails the gate
    awk '/^THEN_ENVELOPE_OK=1$/ {s=1} s && /<<.PYEOF. \| tee -a/ {p=1; next} p && /^PYEOF$/ {exit} p {print}' "$runner" > "$TMP/then_reporter.py"
    echo '{"overall":{}}' > "$TMP/then_empty.json"
    then_line="$(python3 "$TMP/then_reporter.py" "$TMP/then_empty.json" 0 2>/dev/null | /usr/bin/grep '^then_status=')"
    if [ "$then_line" = "then_status=none" ]; then ok "a second envelope with no status reads then_status=none, which the gate refuses"; else bad "a second envelope with no status reads '$then_line', which the gate lets through"; fi
    # the request_results gate, as the runner holds it: two replies already in the document before either command, none added
    awk '/^# --command.s own lines and gate\.$/ {s=1} s && /<<.PYEOF. \| tee -a/ {p=1; next} p && /^PYEOF$/ {exit} p {print}' "$runner" > "$TMP/command_gate.py"
    cw="$TMP/cmd_wd"; mkdir -p "$cw/app"; echo 0 > "$cw/cmd_request_results_exit_code"; echo 0 > "$cw/cmd_request_results_2_exit_code"
    stale='{"overall":{"degradedBlocks":[]},"nodeResults":[{"commandId":"doc_request_results","envelope":{"degradedBlocks":[]}},{"commandId":"doc_request_results","envelope":{"degradedBlocks":[]}}]}'
    for f in results.json results_before_command.json results_before_request_results.json results_before_request_results_2.json; do echo "$stale" > "$cw/app/$f"; done
    gate_line="$(python3 "$TMP/command_gate.py" "$cw" 1 2>/dev/null | /usr/bin/grep '^command_ok=')"
    if [ "$gate_line" = "command_ok=no" ]; then ok "two replies that were there before the commands answer neither command"; else bad "two replies that were there before the commands were counted as theirs ('$gate_line')"; fi
    pf_before='{"overall":{"status":"optimal","objectiveValue":7,"degradedBlocks":[],"localBlocks":[]},"nodeResults":[]}'
    pf_after='{"overall":{"status":"optimal","objectiveValue":7,"degradedBlocks":[],"localBlocks":[]},"nodeResults":[{"commandId":"doc_request_results","envelope":{"status":"optimal","objectiveValue":7,"degradedBlocks":[],"localBlocks":[]}}]}'
    for pf_capture in results_before_command.json results_before_request_results.json results.json; do
      for pf_damage in valid missing corrupt; do
        printf '%s\n' "$pf_before" > "$cw/app/results_before_command.json"
        printf '%s\n' "$pf_before" > "$cw/app/results_before_request_results.json"
        printf '%s\n' "$pf_after" > "$cw/app/results.json"
        pf_want=yes
        case "$pf_damage" in
          missing) rm "$cw/app/$pf_capture"; pf_want=no ;;
          corrupt) printf '{\n' > "$cw/app/$pf_capture"; pf_want=no ;;
        esac
        pf_gate_line="$(python3 "$TMP/command_gate.py" "$cw" 0 2>/dev/null | /usr/bin/grep '^command_ok=')"
        if [ "$pf_gate_line" = "command_ok=$pf_want" ]; then
          ok "$pf_capture $pf_damage: command_ok=$pf_want"
        else
          bad "$pf_capture $pf_damage: '$pf_gate_line', expected command_ok=$pf_want"
        fi
      done
    done
    ;;

  workdir_kept)
    . "$HERE/lib.sh"
    mkdir -p "$TMP/named"; echo mine > "$TMP/named/sentinel"
    pf_lib_remove_workdir "$TMP/named" 1 > "$TMP/named.out" 2>&1
    if [ -f "$TMP/named/sentinel" ]; then ok "a workdir the caller named keeps the caller's file"; else bad "a workdir the caller named was removed with the caller's file"; fi
    mkdir -p "$TMP/own"; echo run > "$TMP/own/x"
    pf_lib_remove_workdir "$TMP/own" 0 > "$TMP/own.out" 2>&1
    if [ ! -e "$TMP/own" ]; then ok "a workdir the runner made is removed"; else bad "a workdir the runner made was not removed"; fi
    for runner in run_document.sh run_client_alone.sh run_generalized.sh run_inline.sh run_nested.sh run_resource.sh run_reuse.sh run_local_same_answer.sh run_scenario.sh run_workbench.sh; do
      expect_line "$runner: --workdir marks the workdir as the caller's" "$HERE/$runner" 'WORKDIR_SUPPLIED=1; shift 2 ;;'
      if /usr/bin/grep -qE 'rm -rf "(\$\{WORKDIR:\?\}|\$WORKDIR)"[[:space:]]*(;|$)' "$HERE/$runner"; then
        bad "$runner: removes its whole workdir without asking whose it is"
      else
        ok "$runner: removes its whole workdir only through pf_lib_remove_workdir"
      fi
    done
    expect_line "run_workbench.sh: a socket directory the caller named is not removed" "$HERE/run_workbench.sh" '[ "${SOCK_DIR_SUPPLIED:-0}" != 1 ]'
    ;;

  same_answer_checks)
    # the comparator, as the runner holds it, on three arms that agree on 8.0 with their monoliths and their mechanisms
    # in place -- but with no primal values and no local-column records: there is nothing to compare
    awk '/^PF_SA_WORKDIR=.*python3 - <<.PY.$/ {p=1; next} p && /^PY$/ {exit} p {print}' "$HERE/run_local_same_answer.sh" > "$TMP/same_answer.py"
    sw="$TMP/sa"; mkdir -p "$sw"
    : > "$sw/arms.raw"
    for arm in remote:remote local:local mixed:mixed; do
      label="${arm%%:*}"; mech="${arm#*:}"
      mkdir -p "$sw/$label/app"
      printf '{"overall":{"status":"optimal","objectiveValue":8.0,"primalValues":[]}}\n' > "$sw/$label/app/results.json"
      [ "$mech" = remote ] || echo "PF_LOCAL_SOLVE block=1" > "$sw/$label/rmp.out"
      [ "$mech" = local ] || echo "leaf" > "$sw/$label/sub1.out"
      printf '%s\t%s\t%s\t0\t8.0\t8.0\n' "$label" "doc_$label" "$mech" >> "$sw/arms.raw"
    done
    PF_SA_WORKDIR="$sw" PF_SA_TOL=1e-6 python3 "$TMP/same_answer.py" > "$TMP/sa.out" 2>&1
    expect_rc "three arms with no primal values and no local columns do not agree by default" nonzero "$?"
    expect_line "the comparator says the assignment compared nothing" "$TMP/sa.out" "reports no primal values"
    expect_line "the comparator says the local columns compared nothing" "$TMP/sa.out" "the local-column comparison compared nothing"
    # the same three arms with an assignment and a local column in two arms: they agree
    for label in remote local mixed; do
      printf '{"overall":{"status":"optimal","objectiveValue":8.0,"primalValues":[{"name":"x","value":1.0}]}}\n' > "$sw/$label/app/results.json"
    done
    echo "PF_LOCAL_COLUMN round=1 block=0 id=1 name=x value=1" >> "$sw/local/rmp.out"
    echo "PF_LOCAL_COLUMN round=1 block=0 id=1 name=x value=1" >> "$sw/mixed/rmp.out"
    PF_SA_WORKDIR="$sw" PF_SA_TOL=1e-6 python3 "$TMP/same_answer.py" > "$TMP/sa2.out" 2>&1
    expect_rc "control: three arms with the same assignment and the same local column agree" zero "$?"
    ;;

  ladder_checks)
    lr="$TMP/ladder_repo"; mkdir -p "$lr/tests/tools/bhs" "$lr/tests/fixtures/bhs/d2-a" "$lr/tests/fixtures/bhs/d2-b"
    cp "$REPO_ROOT/tests/tools/bhs/run_ladder.sh" "$lr/tests/tools/bhs/"
    rm -f "$lr/tests/fixtures/bhs/RESULTS.jsonl"
    "$lr/tests/tools/bhs/run_ladder.sh" --all > "$TMP/ladder_all.out" 2>&1
    expect_rc "a ladder over configurations none of which can run (no expected.json) fails" nonzero "$?"
    expect_line "and it says how many ran" "$TMP/ladder_all.out" "ran 0 of 2 selected configuration(s); 2 could not be run"
    rm -rf "${lr:?}/tests/fixtures/bhs/d2-a" "${lr:?}/tests/fixtures/bhs/d2-b"
    "$lr/tests/tools/bhs/run_ladder.sh" --all > "$TMP/ladder_none.out" 2>&1
    expect_rc "a ladder that ran nothing fails" nonzero "$?"
    expect_line "the checker compares rows only when every tracked row ran" "$REPO_ROOT/tests/tools/proof/ladder_check.sh" '[ "${RAN:-0}" = "$TRACKED_ROWS" ]'
    ;;

  evidence_tools)
    # the byte proof: one empty matching file on each side is not the proof
    mkdir -p "$TMP/cmp/a/pfe001" "$TMP/cmp/b/pfe001"; : > "$TMP/cmp/a/pfe001/registered_lines.txt"; : > "$TMP/cmp/b/pfe001/registered_lines.txt"
    python3 "$REPO_ROOT/tests/tools/proof/compare.py" "$TMP/cmp/a" "$TMP/cmp/b" > "$TMP/cmp.out" 2>&1
    expect_rc "compare.py: one matching file of 292 is not a passed proof" nonzero "$?"
    # a capture that could not read its envelope is an error on either side, never an empty file that matches
    echo "ENVELOPE_UNREADABLE" > "$TMP/cmp/a/pfe001/ERROR.txt"; echo "ENVELOPE_UNREADABLE" > "$TMP/cmp/b/pfe001/ERROR.txt"
    python3 "$REPO_ROOT/tests/tools/proof/compare.py" --pairs 1 "$TMP/cmp/a" "$TMP/cmp/b" > "$TMP/cmp2.out" 2>&1
    expect_rc "compare.py: two captures with an unreadable envelope do not prove a match" nonzero "$?"
    expect_line "capture_lane.sh: the envelope's proof word, objective and bound are extracted" "$REPO_ROOT/tests/tools/proof/capture_lane.sh" "o['status'], d.get('proofStatus'), json.dumps(o.get('objectiveValue')), json.dumps(o.get('bestBound'))"
    expect_line "capture_lane.sh: an unreadable envelope is the capture's error" "$REPO_ROOT/tests/tools/proof/capture_lane.sh" 'echo "ENVELOPE_UNREADABLE'
    # the monolith oracle's predicates, as the script holds them
    mo="$REPO_ROOT/tests/tools/monolith_oracle.sh"
    awk '/^within_tolerance\(\) \{$/,/^\}$/ {print} /^resolvable_by_print\(\) \{$/,/^\}$/ {print}' "$mo" > "$TMP/mo_fns.sh"
    ( . "$TMP/mo_fns.sh"; within_tolerance 7 inf ); expect_rc "monolith_oracle.sh: a finite answer does not agree with an infinite reference" nonzero "$?"
    ( . "$TMP/mo_fns.sh"; within_tolerance 7 7.000001 ); expect_rc "monolith_oracle.sh: control, 7 agrees with 7.000001" zero "$?"
    ( . "$TMP/mo_fns.sh"; resolvable_by_print 0 ); expect_rc "monolith_oracle.sh: CBC's eight decimals cannot decide a reference of 0" nonzero "$?"
    ( . "$TMP/mo_fns.sh"; resolvable_by_print 117646 ); expect_rc "monolith_oracle.sh: control, they decide a reference of 117646" zero "$?"
    expect_line "monolith_oracle.sh: CBC's exit status is read" "$mo" '[ "$(cat "$work/mono/cbc.rc" 2>/dev/null)" = 0 ] || cbcStatus=unknown'
    expect_line "monolith_oracle.sh: HiGHS's exit status is read" "$mo" '[ "$(cat "$work/mono/highs.rc" 2>/dev/null)" = 0 ] || highsStatus=unknown'
    # the rung runner's solve rule, as the script holds it
    rc="$REPO_ROOT/tests/tools/bhs/run_config.sh"
    awk '/^      solve_rule\(\) \{$/ {p=1; next} p && /<<.PY. 2>\/dev\/null/ {q=1; next} q && /^PY$/ {exit} q {print}' "$rc" > "$TMP/solve_rule.py"
    sr="$(python3 "$TMP/solve_rule.py" optimal 7 inf 2>/dev/null)"
    if [ "$sr" = no ]; then ok "run_config.sh: a finite answer does not match an infinite oracle"; else bad "run_config.sh: a finite answer matched an infinite oracle ('$sr')"; fi
    sr="$(python3 "$TMP/solve_rule.py" optimal 7 7 2>/dev/null)"
    if [ "$sr" = yes ]; then ok "run_config.sh: control, 7 matches 7"; else bad "run_config.sh: 7 does not match 7 ('$sr')"; fi
    expect_line "run_config.sh: an application ended on a signal is a crash, whatever its envelope" "$rc" 'elif [[ "$APPEXIT" =~ ^[0-9]+$ ]] && [ "$APPEXIT" -ge 128 ]; then'
    # the rung runner's asserter rule, as the script holds it: a run its asserter failed is no match
    awk '/^asserter_failed\(\) \{/,/^\}$/ {print}' "$rc" > "$TMP/asserter_failed.sh"
    mkdir -p "$TMP/rung_failed" "$TMP/rung_passed" "$TMP/rung_silent"
    printf 'PASS  envelope status: optimal\nFAIL  proof word: unproven, expected proven\n' > "$TMP/rung_failed/assert.raw"
    printf 'PASS  envelope status: optimal\nPASS  proof word: proven\n' > "$TMP/rung_passed/assert.raw"
    ( . "$TMP/asserter_failed.sh"; asserter_failed "$TMP/rung_failed" > /dev/null ); expect_rc "run_config.sh: a run its asserter failed is no match, whatever its objective" zero "$?"
    ( . "$TMP/asserter_failed.sh"; asserter_failed "$TMP/rung_silent" > /dev/null ); expect_rc "run_config.sh: a run that wrote no verdict is no match" zero "$?"
    ( . "$TMP/asserter_failed.sh"; asserter_failed "$TMP/rung_passed" > /dev/null ); expect_rc "run_config.sh: control, a run its asserter passed stays a match" nonzero "$?"
    expect_line "run_config.sh: the asserter is read before a match is called" "$rc" '      elif [ "$MATCH_HAND" = yes ] && ASSERT_FAILS="$(asserter_failed "$RUNDIR")"; then'
    ;;

  m33_scorer)
    # the tools read the measurement's directory from PF_E2E_M33_DIR: a private one holds the evidence they are given
    m="$TMP/m33"; mkdir -p "$m/oracle" "$m/evidence"
    printf 'instance\toptimum\tbest_incumbent\tbest_bound\nopen\t-\t110\t90\nshut\t100\t100\t100\nwide\t-\t100\t0\n' > "$m/oracle/twins.tsv"
    printf 'instance\tfamily\tparams_hash\tcolumns\tpolicy\trate\tengine\tplacement\tlabel\texit\n' > "$m/runs.tsv"
    run33() {   # label instance envelope-json
      printf '%s\tf\th\t1\tp\t-\tcbc\tlocal\t%s\t0\n' "$2" "$1" >> "$m/runs.tsv"
      mkdir -p "$m/evidence/$1"; printf '%s\n' "$3" > "$m/evidence/$1/results.json"
    }
    run33 noobj open '{"proofStatus":"proven","overall":{"status":"optimal"}}'
    run33 overbound wide '{"proofStatus":"unproven","overall":{"status":"time_limit","objectiveValue":0,"bestBound":30}}'
    run33 appprobe open '{"proofStatus":"proven_under_contract","contract":"app0.01","overall":{"status":"optimal","objectiveValue":100,"contract":"app0.01"}}'
    mkdir -p "$m/evidence/appprobe_probe"; printf '**1 leaf (or leaves) out of 16 fail the one-plan row\n' > "$m/evidence/appprobe_probe/d4decode.md"
    run33 shipped shut '{"proofStatus":"proven_under_contract","contract":"shipped_models","overall":{"status":"optimal","objectiveValue":100,"bestBound":100,"contract":"shipped_models"}}'
    sc="$(cd "$REPO_ROOT/tests/tools/perf/m33" && PF_E2E_M33_DIR="$m" python3 score33.py noobj overbound appprobe shipped 2>&1 | cut -f1,2)"
    printf '%s\n' "$sc" > "$TMP/score33.out"
    expect_line "score33: optimal/proven with no objective is not correct" "$TMP/score33.out" "noobj	WRONG (a proof with no objective)"
    expect_line "score33: a bound above the run's own incumbent is invalid" "$TMP/score33.out" "overbound	INVALID-BOUND (above its own incumbent)"
    expect_line "score33: a failed probe makes the open-twin contract proof wrong" "$TMP/score33.out" "appprobe	WRONG-APP (probe)"
    expect_line "score33: a shipped-models certificate at the optimum is correct" "$TMP/score33.out" "shipped	CORRECT-APP"
    # the twin table: two proofs that disagree are no optimum
    mkdir -p "$m/search"; printf 'inst1\tcbc600\toptimal\t100\t100\ninst1\thighs600\toptimal\t95\t95\n' > "$m/search/search.tsv"
    (cd "$REPO_ROOT/tests/tools/perf/m33" && PF_E2E_M33_DIR="$m" python3 twins33.py > /dev/null 2>&1)
    expect_line "twins33: contradictory proofs leave the instance without an optimum" "$m/oracle/twins.tsv" "inst1	-	95.0	100.0	CONFLICT:"
    # the trajectory: a running bound its record marks invalid is not carried
    mkdir -p "$m/evidence/tr1"; echo "PF_APP_LAUNCH app_launch_ms=1000" > "$m/evidence/tr1/summary.txt"
    printf '5.0\tPF_ERROR_BOUND event=running round=3 node=0 checked_incumbent=100 bound=99 bound_valid=0\n' | gzip > "$m/evidence/tr1/rootstamp.tsv.gz"
    (cd "$REPO_ROOT/tests/tools/perf/m33" && PF_E2E_M33_DIR="$m" python3 trajout33.py > /dev/null 2>&1)
    expect_line "trajout33: the running record is in the trajectory" "$m/traj/tr1.tsv" "	running"
    expect_no_line "trajout33: a bound marked bound_valid=0 is not in the trajectory" "$m/traj/tr1.tsv" "	99	"
    # the tables: a proof the scorer did not call correct is no arm's proof time, and the direct arm's proof is the twin's rule
    expect_line "tab33: an arm the scorer calls wrong is no arm's best" "$REPO_ROOT/tests/tools/perf/m33/tab33.py" 'if r.cat.split(" (")[0] in ("WRONG", "WRONG-APP", "INVALID-BOUND", "IMPOSSIBLE INCUMBENT"): continue'
    expect_line "tab33: a direct arm's optimal is a proof only at primal = dual within 1e-9" "$REPO_ROOT/tests/tools/perf/m33/tab33.py" 'abs(x["obj"] - x["bound"]) <= 1e-9 * max(1.0, abs(x["obj"])):'
    ;;

  fixture_oracles)
    bhs="$REPO_ROOT/tests/tools/bhs"
    cat > "$TMP/fixture_oracles.py" <<'PYEOF'
import sys; sys.path.insert(0, ".")
import generate, family
cfg = [c for c in generate.make_configs(1, False) if c["id"] == "d4-state-iterlimit"][0]
t = generate.Tree(cfg["depth"], cfg["bottom"], cfg["params"], staircase_root=cfg.get("staircase_root", False))
print("staircase", family.oracle_price_tree(cfg["params"], t.depth, t.bottom, getattr(t, "flat_children", None)))
family.BOBEN["root_cost_g1"] = 1
print("boben_cost1", family.oracle_boben(False, False))
PYEOF
    (cd "$bhs" && python3 "$TMP/fixture_oracles.py") > "$TMP/fixture_oracles.out" 2>&1
    expect_line "family.py: the depth-4 staircase root's target is enumerated over its six-option leaf (4 at x2,y5)" "$TMP/fixture_oracles.out" "staircase (4, ['x2', 'y5'])"
    expect_line "family.py: the Benders oracle evaluates the breakpoint at 2/3 (root cost 1: the optimum is there)" "$TMP/fixture_oracles.out" "boben_cost1 (1.3333333333, {'g1': 0.6666666667})"
    expect_line "generate.py: the deep master's deliberate cost is on p2, which every deliverable mode uses" "$bhs/generate.py" 'costs = [(LEAF_A_ID, "p1", 0), (LEAF_A_ID, "p2", p["native_deep"])]'
    expect_line "the corpus: a generated deep master pays its deliberate cost on p2" "$REPO_ROOT/tests/fixtures/bhs/d3-dwdw-highs/L1_master.zpl" '<"20048","p2"> 11'
    expect_line "the hand fixture: the deliberate 7.0 is on p2" "$REPO_ROOT/tests/fixtures/known_limit_mid_infeasible_mode/line_plans.data" "10048      p2    7.0"
    expect_no_line "the hand fixture: no sentence says HQ's row alone buys a" "$REPO_ROOT/tests/fixtures/known_limit_mid_infeasible_mode/modes.data" "HQ's row alone would buy a"
    expect_no_line "the binary-root Benders fixture's explanation puts no optimum at an interior kink" "$REPO_ROOT/tests/fixtures/bhs/d3-boben-cbc-clp/expected.json" "strictly inside its domain"
    ;;

  proof_word)
    # the helper the asserters source, on three small documents
    . "$HERE/proof_word.sh"
    echo '{"proofStatus":"proven","overall":{"status":"optimal"}}' > "$TMP/claims.json"
    echo '{"proofStatus":"none","overall":{"status":"error","proofStatus":"proved"}}' > "$TMP/withheld.json"
    echo '{"overall":{"status":"error","proofStatus":"unproven"}}' > "$TMP/silent.json"
    echo '{"proofStatus":"proven_under_contract","overall":{"status":"optimal"}}' > "$TMP/contract.json"
    word="$(document_proof_word "$TMP/claims.json")"
    if [ "$word" = proven ]; then ok "a document that claims a proof: the word read is proven"; else bad "a document that claims a proof: read '$word', wanted proven"; fi
    proof_word_withheld "$word"; expect_rc "a document that claims a proof FAILS the withheld check" nonzero "$?"
    word="$(document_proof_word "$TMP/contract.json")"
    proof_word_withheld "$word"; expect_rc "a document that claims a proof under contract FAILS the withheld check" nonzero "$?"
    word="$(document_proof_word "$TMP/withheld.json")"
    if [ "$word" = none ]; then ok "the top-level word is read (none), not a field of overall"; else bad "read '$word', wanted the top-level none"; fi
    proof_word_withheld "$word"; expect_rc "a document whose word is none passes the withheld check" zero "$?"
    word="$(document_proof_word "$TMP/silent.json")"
    if [ -z "$word" ]; then ok "a document with no top-level word reads as no word"; else bad "a document with no top-level word read as '$word'"; fi
    proof_word_withheld "$word"; expect_rc "a document that carries no word FAILS the withheld check: it did not say" nonzero "$?"
    proof_word_known proved; expect_rc "proved is not one of the document's words" nonzero "$?"
    word="$(document_proof_word "$TMP/absent.json")"
    proof_word_withheld "$word"; expect_rc "a results document that is not there FAILS the withheld check" nonzero "$?"
    # the asserters that check the word use the helper, and none reads the word out of the overall envelope
    for asserter in assert_pfe006_rider_unsettled.sh assert_pfe006_rider_unsettled_false.sh assert_pfe006_stale_caught.sh; do
      expect_line "$asserter reads the document's word" "$HERE/$asserter" 'proof="$(document_proof_word "$RESULTS")"'
      expect_no_line "$asserter does not read proofStatus out of the overall envelope" "$HERE/$asserter" 'envelope_field proofStatus'
      expect_no_line "$asserter does not compare the word with proved" "$HERE/$asserter" '"$proof" != "proved"'
    done
    others="$(/usr/bin/grep -lF 'envelope_field proofStatus' "$HERE"/*.sh "$HERE"/lfl/*.sh 2>/dev/null | /usr/bin/grep -vF '/selftest_gate.sh' | tr '\n' ' ')"
    if [ -n "$others" ]; then
      bad "an asserter still reads proofStatus out of the overall envelope: $others"
    else
      ok "no asserter reads proofStatus out of the overall envelope"
    fi
    ;;

  deep_log)
    # the lane's own script, told to lose the ordinary run's log snapshot (its harness-only replay hook)
    PF_E2E_DEEP_LOSE_LOG=fail_off "$HERE/run_spec_validate_deep.sh" > "$TMP/deep.out" 2>&1; rc=$?
    expect_rc "the lane fails when the ordinary run's log is lost" nonzero "$rc"
    expect_line "the lost log is a named failure" "$TMP/deep.out" "no flag: the ordinary run returned no readable logPath"
    ;;

  *)
    echo "usage: selftest_gate.sh asserter_traceback|expect_asserter|expect_gates|agree_skip|perf_driver_exit|lfl_driver|lfl_fault_fired|lfl_unreached_host|lfl_disk_floor|lfl_near_bound|authoring_outputs|chaos_exit|wb_unreadable|wb_log_floor|wb_audit_missing|deep_log|bound_checks|document_checks|workdir_kept|same_answer_checks|ladder_checks|evidence_tools|m33_scorer|fixture_oracles|proof_word|binary_copy" >&2
    exit 2
    ;;
esac

if [ "$FAILURES" = 0 ]; then
  echo "RESULT: PASS (selftest_gate $CASE)"
  exit 0
fi
echo "RESULT: FAIL (selftest_gate $CASE) -- $FAILURES check(s)"
for f in "$TMP"/*.out; do [ -f "$f" ] && { echo "--- $(basename "$f")"; tail -12 "$f"; }; done
exit 1
