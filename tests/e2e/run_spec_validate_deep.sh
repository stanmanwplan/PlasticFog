#!/usr/bin/env bash
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# run_spec_validate_deep.sh -- `pf spec validate --deep` THROUGH THE REAL CLI AND
# THE REAL CONDUCTOR.
#
# WHAT IT PROVES, and each claim is one measurement:
#
#   1. The flag REACHES pf_App. The conductor's spec.validate verb execs
#      `pf_App --dry-run` and appends `--deep` when args.deep is true. The
#      lane submits a document the CODEC accepts and the REVIEWER refuses, so
#      the same document coming back valid without the flag and refused with it
#      is proof the flag travelled the whole way -- CLI -> control socket ->
#      conductor -> child argv -> pf_App.
#
#   2. The absent-flag path is UNCHANGED. Every case is run BOTH ways, and the
#      no-flag verdict is asserted to be exactly today's.
#
#   3. A passing document stays passing under --deep, and adds no refusal.
#
# WHY IT ASSERTS ON logPath RATHER THAN ON data.refusals. The conductor
# fills `refusals` from a filter for ERROR / WARNING / refus / "not executed"
# (pf_Conductor.cpp, the spec.validate verb), and a report line reads
# `error [code] pointer: message` -- LOWERCASE -- so a deep refusal does not
# match that filter and does not appear there. The verb returns `logPath`, which
# is the whole of pf_App's output, so that is what the deep line is read from.
# Widening the filter would change a shape other callers depend on.
#
# THERE IS NO DDS PARTICIPANT AND NO SOLVER. spec.validate runs pf_App
# --dry-run as a CHILD, which stops before any DDS entity is created. What this
# lane does start is a conductor daemon on a private socket, so it takes the
# e2e class's labels and RUN_SERIAL.
#
# Usage:
#   run_spec_validate_deep.sh [--pf P] [--conductor C] [--pf-app A]
#                             [--domain N] [--inforepo-port N] [--keep]

set -u

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
PF=""
CONDUCTOR=""
PF_APP=""
DOMAIN=260
INFOREPO_PORT=12360
KEEP=0

while [ $# -gt 0 ]; do
  case "$1" in
    --pf)             PF="${2:-}"; shift 2 ;;
    --conductor)      CONDUCTOR="${2:-}"; shift 2 ;;
    --pf-app)         PF_APP="${2:-}"; shift 2 ;;
    --domain)         DOMAIN="${2:-}"; shift 2 ;;
    --inforepo-port)  INFOREPO_PORT="${2:-}"; shift 2 ;;
    --keep)           KEEP=1; shift ;;
    -h|--help)        sed -n '2,40p' "${BASH_SOURCE[0]}"; exit 0 ;;
    *) echo "run_spec_validate_deep.sh: unknown argument '$1'" >&2; exit 2 ;;
  esac
done

for pair in "PF:pf" "CONDUCTOR:pf_Conductor" "PF_APP:pf_App"; do
  var="${pair%%:*}"; name="${pair##*:}"
  if [ -z "${!var}" ]; then
    for candidate in ${PF_BUILD_DIR:+"$PF_BUILD_DIR/$name"} "$REPO/build-tests/$name" "$REPO/build/$name"; do
      [ -x "$candidate" ] && { eval "$var=\"\$candidate\""; break; }
    done
  fi
done

CHECKS=0
FAILURES=0
pass() { CHECKS=$((CHECKS+1)); echo "PASS  $*"; }
fail() { CHECKS=$((CHECKS+1)); FAILURES=$((FAILURES+1)); echo "FAIL  $*"; }

for binary in "$PF" "$CONDUCTOR" "$PF_APP"; do
  if [ ! -x "$binary" ]; then
    echo "FAIL  not executable: '$binary'"
    echo "SPEC_VALIDATE_DEEP_RC=2"
    exit 2
  fi
done

#---------------------------------------------------------------------------
# A private conductor on a SHORT socket path. sockaddr_un.sun_path is 108
# bytes; the rule is to check that up front and name the byte count
# rather than let bind() fail with a symptom.
#---------------------------------------------------------------------------
WORK="$(mktemp -d /tmp/pfsvdXXXXXX)"
SOCK="$WORK/c.sock"
CONDUCTOR_PID=""

cleanup() {
  "$PF" --json --no-autostart --socket "$SOCK" conductor stop >/dev/null 2>&1 || true
  if [ -n "$CONDUCTOR_PID" ]; then
    waited=0
    while [ "$waited" -lt 100 ] && kill -0 "$CONDUCTOR_PID" 2>/dev/null; do
      sleep 0.1; waited=$((waited+1))
    done
    kill -0 "$CONDUCTOR_PID" 2>/dev/null && kill -TERM "$CONDUCTOR_PID" 2>/dev/null || true
  fi
  if [ "$KEEP" = "0" ]; then rm -rf "$WORK"; else echo "scratch: $WORK"; fi
}
trap cleanup EXIT

if [ "${#SOCK}" -ge 100 ]; then
  echo "FAIL  socket path is ${#SOCK} bytes, budget is 100"
  echo "SPEC_VALIDATE_DEEP_RC=2"
  exit 2
fi
pass "socket budget ok: ${#SOCK} bytes of the 108-byte sun_path limit"

#---------------------------------------------------------------------------
# The staged app directory. ensureRuntime() compares the conductor's --domain
# against app-dir/pf_Domain_Id.ini and REFUSES on a mismatch, which is what
# stops a conductor configured for one domain submitting into another. LF only.
#---------------------------------------------------------------------------
mkdir -p "$WORK/app" "$WORK/runs"
printf '%s\n' "$DOMAIN" > "$WORK/app/pf_Domain_Id.ini"

# ---------------------------------------------------------------------------
# stage_source_root <srcDir> <rootModelPath> <destDir> -- the lanes' recipe,
# which tests/tools/staging_parity.sh implements and this copies.
# ---------------------------------------------------------------------------
stage_source_root() {
  local src="$1" rootModel="$2" dest="$3" f
  rm -rf "$dest"; mkdir -p "$dest" || return 1
  for f in "$src"/*.zpl "$src"/*.data; do [ -f "$f" ] && cp -f "$f" "$dest/"; done
  if [ -d "$src/inner" ]; then
    mkdir -p "$dest/inner"
    for f in "$src/inner"/*; do [ -f "$f" ] && cp -f "$f" "$dest/inner/"; done
  fi
  cp -f "$rootModel" "$dest/Pf.zpl" || return 1
  return 0
}

PASSING_DOC="$REPO/tests/fixtures/pfe001/Pf_e001.problem.json"
FAILING_DOC="$REPO/tests/fixtures/deep_adversarial/syntax_error_leaf/case.problem.json"
FAILING_POINTER="/resources/models/child_template/source"

stage_source_root "$REPO/tests/fixtures/pfe001" \
                  "$REPO/tests/fixtures/pfe001/Pf_e001.zpl" "$WORK/root_pass" \
  || { echo "FAIL  could not stage the passing document's source root"; \
       echo "SPEC_VALIDATE_DEEP_RC=2"; exit 2; }
stage_source_root "$REPO/tests/fixtures/deep_adversarial/syntax_error_leaf" \
                  "$REPO/tests/fixtures/deep_adversarial/syntax_error_leaf/Master.zpl" \
                  "$WORK/root_fail" \
  || { echo "FAIL  could not stage the failing document's source root"; \
       echo "SPEC_VALIDATE_DEEP_RC=2"; exit 2; }

#---------------------------------------------------------------------------
# Launch the conductor in the foreground so the pid this lane tracks is the pid
# that serves.
#---------------------------------------------------------------------------
( exec "$CONDUCTOR" \
    --foreground \
    --socket "$SOCK" \
    --catalog-db "$WORK/catalog.sqlite" \
    --app-dir "$WORK/app" \
    --pf-app "$PF_APP" \
    --run-root "$WORK/runs" \
    --staging-root "$WORK" \
    --domain "$DOMAIN" \
    --inforepo-port "$INFOREPO_PORT" ) \
  > "$WORK/conductor.out" 2> "$WORK/conductor.err" &
CONDUCTOR_PID=$!

waited=0
while [ "$waited" -lt 200 ] && [ ! -e "$SOCK" ]; do sleep 0.1; waited=$((waited+1)); done
if [ ! -e "$SOCK" ]; then
  fail "the conductor never created its socket -- $(tail -2 "$WORK/conductor.err" 2>/dev/null)"
  echo; echo "SPEC_VALIDATE_DEEP_RC=1"; exit 1
fi
pass "conductor up on a private socket (pid $CONDUCTOR_PID, domain $DOMAIN)"

#---------------------------------------------------------------------------
# validate <label> <document> <root> <extra args...>
#---------------------------------------------------------------------------
validate() {
  local label="$1" document="$2" root="$3"; shift 3
  "$PF" --json --no-autostart --socket "$SOCK" \
      spec validate --file "$document" --source-root "$root" "$@" \
      > "$WORK/$label.json" 2> "$WORK/$label.err"
  printf '%s\n' "$?" > "$WORK/$label.rc"

  # THE LOG IS SNAPSHOTTED IMMEDIATELY, and that is not tidiness. The verb
  # writes EVERY validation to the same file -- `<runRoot>/validate.log`, which
  # it removes at the start of each call -- so the logPath two invocations
  # return is ONE path, and the second run has already overwritten the first by
  # the time anything reads it. Measured the hard way: a check comparing a
  # no-flag log against a --deep log read the --deep log twice. A caller that
  # wants to keep a validation log must copy it, and this lane is that caller.
  local produced; produced="$(field "$label" logPath)"
  if [ -n "$produced" ] && [ -f "$produced" ]; then
    cp -f "$produced" "$WORK/$label.log"
  else
    : > "$WORK/$label.log"
  fi
  # PF_E2E_DEEP_LOSE_LOG=<label>: the harness's own replay of a lost log (selftest_gate.sh) -- that run's snapshot
  # is emptied after it is taken.
  if [ "${PF_E2E_DEEP_LOSE_LOG:-}" = "$label" ]; then : > "$WORK/$label.log"; fi
}

# field <label> <key> -- one value out of the verb's response.
#
# THE CLI PRINTS THE VERB'S data OBJECT FLAT, at the top level of the JSON it
# writes -- `valid`, `exitCode`, `logPath`, `refusals` are keys of the document
# itself, not of a nested `data`. Measured, not assumed: `pf --json spec validate`
# on a passing fixture prints {"authority":...,"exitCode":0,"logPath":...,
# "refusals":[...],"valid":true}. The dotted form still works for a nested key.
field() {
  python3 - "$WORK/$1.json" "$2" <<'PY'
import json, sys
try:
    doc = json.load(open(sys.argv[1]))
except Exception:
    print(""); raise SystemExit(0)
node = doc
for key in sys.argv[2].split("."):
    if not isinstance(node, dict) or key not in node:
        print(""); raise SystemExit(0)
    node = node[key]
print(node if not isinstance(node, bool) else ("true" if node else "false"))
PY
}

echo "--- the PASSING document, both ways ---"

validate pass_off "$PASSING_DOC" "$WORK/root_pass"
[ "$(field pass_off valid)" = "true" ] \
  && pass "no flag: $(basename "$PASSING_DOC") is valid (exitCode $(field pass_off exitCode))" \
  || fail "no flag: $(basename "$PASSING_DOC") came back valid=$(field pass_off valid)"

validate pass_on "$PASSING_DOC" "$WORK/root_pass" --deep
if [ "$(field pass_on valid)" = "true" ]; then
  pass "--deep: $(basename "$PASSING_DOC") is STILL valid (exitCode $(field pass_on exitCode))"
else
  fail "--deep: $(basename "$PASSING_DOC") became valid=$(field pass_on valid) -- $(/usr/bin/grep -m1 -oE 'error \[[a-z_.]+\] [^:]+' "$WORK/pass_on.log" 2>/dev/null || echo 'no error line')"
fi

PASS_LOG="$WORK/pass_on.log"
if [ -n "$(field pass_on logPath)" ] && [ -s "$PASS_LOG" ]; then
  pass "--deep: the verb returned a readable logPath ($(wc -c < "$PASS_LOG") bytes)"
  if /usr/bin/grep -q "error \[zimpl\." "$PASS_LOG"; then
    fail "--deep: a passing document produced a zimpl.* refusal line"
  else
    pass "--deep: a passing document produced NO zimpl.* refusal line"
  fi
else
  fail "--deep: the verb returned no readable logPath"
fi

echo "--- the FAILING document, both ways: the flag is what changes the verdict ---"

validate fail_off "$FAILING_DOC" "$WORK/root_fail"
if [ "$(field fail_off valid)" = "true" ]; then
  pass "no flag: syntax_error_leaf is accepted -- the CODEC does not read Zimpl syntax"
else
  fail "no flag: syntax_error_leaf came back valid=$(field fail_off valid), so the codec already refused it and the deep half proves nothing"
fi

validate fail_on "$FAILING_DOC" "$WORK/root_fail" --deep
if [ "$(field fail_on valid)" = "false" ]; then
  pass "--deep: syntax_error_leaf is REFUSED (exitCode $(field fail_on exitCode))"
else
  fail "--deep: syntax_error_leaf came back valid=$(field fail_on valid)"
fi

FAIL_LOG="$WORK/fail_on.log"
if [ -n "$(field fail_on logPath)" ] && [ -s "$FAIL_LOG" ]; then
  if /usr/bin/grep -qF "error [zimpl.compile_failed] $FAILING_POINTER:" "$FAIL_LOG"; then
    pass "--deep: the log carries 'error [zimpl.compile_failed] $FAILING_POINTER:'"
    echo "        $(/usr/bin/grep -m1 -F "error [zimpl.compile_failed] $FAILING_POINTER:" "$FAIL_LOG")"
  else
    fail "--deep: the log does not carry the expected code at $FAILING_POINTER -- got: $(/usr/bin/grep -m1 -oE 'error \[[a-z_.]+\] [^:]+' "$FAIL_LOG" 2>/dev/null || echo none)"
  fi
  if /usr/bin/grep -q "cause=syntax" "$FAIL_LOG"; then
    pass "--deep: the message carries cause=syntax, which is the classifier's answer"
  else
    fail "--deep: the message carries no cause=syntax token"
  fi
else
  fail "--deep: the refusing run returned no readable logPath"
fi

FAIL_OFF_LOG="$WORK/fail_off.log"
if [ -n "$(field fail_off logPath)" ] && [ -s "$FAIL_OFF_LOG" ]; then
  if /usr/bin/grep -q "error \[zimpl.compile_failed\]" "$FAIL_OFF_LOG"; then
    fail "no flag: the same document produced a deep refusal WITHOUT --deep"
  else
    pass "no flag: the same document produced NO deep refusal -- the flag is what added it"
  fi
else
  fail "no flag: the ordinary run returned no readable logPath, so its log could not be read for a deep refusal"
fi

echo "--- teardown ---"
"$PF" --json --no-autostart --socket "$SOCK" conductor stop \
  > "$WORK/stop.json" 2> "$WORK/stop.err"
stop_rc=$?
waited=0
while [ "$waited" -lt 200 ] && kill -0 "$CONDUCTOR_PID" 2>/dev/null; do
  sleep 0.1; waited=$((waited+1))
done
if [ "$stop_rc" = "0" ] && ! kill -0 "$CONDUCTOR_PID" 2>/dev/null; then
  CONDUCTOR_PID=""
  pass "conductor stop: the daemon is gone"
else
  fail "conductor stop: exit $stop_rc, daemon still running=$(kill -0 "$CONDUCTOR_PID" 2>/dev/null && echo yes || echo no)"
fi
# THE RESIDUE IS MEASURED AFTER THE PROCESS IS GONE, not after the socket is.
if [ -e "$SOCK" ] || [ -e "$SOCK.lock" ]; then
  fail "teardown: socket or lock left behind"
else
  pass "teardown: neither socket nor lock left behind"
fi

echo
if [ "$FAILURES" = "0" ]; then
  echo "ASSERT PASS  (spec-validate-deep) -- $CHECKS check(s)"
  echo "SPEC_VALIDATE_DEEP_RC=0"
  exit 0
fi
echo "ASSERT FAIL  (spec-validate-deep, $FAILURES of $CHECKS checks failed)"
echo "SPEC_VALIDATE_DEEP_RC=1"
exit 1
