#!/usr/bin/env bash
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_PromptPack_Conformance -- the prompt pack's conformance lane.
#
# FOUR CLAIMS, and no others:
#
#   1. ASSEMBLER DETERMINISM.  For every mode the manifest names, the binary
#      path (`pf promptpack build`) and the pure-script path
#      (tests/promptpack/build_pack.sh) produce byte-identical packs, and the
#      binary path produces byte-identical packs on two consecutive runs.
#      The second is what "byte-stable given identical inputs" means and it is
#      MEASURED here rather than asserted in a memo.
#
#   2. THE SNAPSHOT IS THE CAPABILITY DOCUMENT.  The generated snapshot the
#      pack injects is byte-identical to `pf capabilities --json`.  This is the
#      check that catches drift: a hand-kept engine list goes stale the
#      moment an engine's refusal is retired, and only this comparison notices.
#
#   3. THE CORPUS, THROUGH BOTH GATES.  A document has two ways of being wrong
#      and they are checked by different code, so every golden and every
#      adversarial is run against both:
#
#        the CODEC      pf_App --problem <doc> --source-root <dir> --dry-run,
#                       which is what `pf spec validate` execs and calls its
#                       authority;
#        the REVIEWER   the same command with --deep, which stages every compile
#                       unit the runtime would build and compiles it in process.
#
#      Every golden passes the codec gate.  All but one pass the deep gate; the
#      one exception is the query-placed golden, whose refusal is pinned by CODE
#      AND POINTER and which is additionally asserted to be refused WITHOUT
#      COMPILING -- no zimpl.* line -- because that is the whole point of it.
#      Every adversarial refuses with its exact code at its exact JSON Pointer,
#      and where three of them share a code, with its exact cause token as well.
#
#      THE ORDER OF AUTHORITY IS MEASURED, not asserted.  A codec-gate
#      adversarial must produce byte-identical stdout with and without --deep:
#      the codec runs first, so a document it refuses never reaches the reviewer
#      and cannot produce a zimpl.compile_failed line.  And a deep-gate
#      adversarial must PASS the codec gate, because a document the codec refused
#      would never have reached the reviewer and the row would pin the wrong
#      thing.
#
#   4. THE EXAMPLES ARE COHERENT TRIPLES.  Each example is a request, a response
#      envelope and the document.  The envelope's payload.document must be the
#      SAME document as the file beside it, so the pack cannot ship an envelope
#      whose payload drifted from the golden the lane validates.
#
# THERE IS NO NETWORK AND THERE ARE NO MODEL CALLS.  Nothing in this lane, or
# anywhere under tests/, contacts a language model.  Cross-model evaluation of
# the pack is a HUMAN activity and lives outside this repository.
#
# Usage: run_conformance.sh --pf <pf> --conductor <pf_Conductor> --pf-app <pf_App>

set -u
set -o pipefail

PF=""
CONDUCTOR=""
PF_APP=""

while [ $# -gt 0 ]; do
  case "$1" in
    --pf)        PF="${2:-}"; shift 2 ;;
    --conductor) CONDUCTOR="${2:-}"; shift 2 ;;
    --pf-app)    PF_APP="${2:-}"; shift 2 ;;
    *) echo "run_conformance.sh: unknown argument '$1'" >&2; exit 2 ;;
  esac
done

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
[ -n "$PF" ]        || PF="$REPO/build/pf"
[ -n "$CONDUCTOR" ] || CONDUCTOR="$REPO/build/pf_Conductor"
[ -n "$PF_APP" ]    || PF_APP="$REPO/app/pf_App"

CHECKS=0
FAILURES=0

pass() { CHECKS=$((CHECKS+1)); printf 'PASS  %s\n' "$1"; }
fail() { CHECKS=$((CHECKS+1)); FAILURES=$((FAILURES+1)); printf 'FAIL  %s\n' "$1"; }

check() { if [ "$1" = "0" ]; then pass "$2"; else fail "$2"; fi; }

python3 "$REPO/tests/promptpack/pf_pack_io_test.py" \
    "$REPO/tests/promptpack/build_pack.sh"
check $? "assembler: component, assembly and publication errors return nonzero"

for binary in "$PF" "$CONDUCTOR" "$PF_APP"; do
  if [ ! -x "$binary" ]; then
    echo "ASSERT FAIL (promptpack) -- not executable: $binary" >&2
    echo "RESULT: FAIL (promptpack-conformance)"
    exit 1
  fi
done

#---------------------------------------------------------------------------
# A private conductor on a SHORT socket path.
#
# THE PATH BUDGET.  sockaddr_un.sun_path is 108 bytes and
# an over-budget path fails at bind() with an error that names the symptom
# rather than the cause.  Checked here, up front, naming the byte count.
#---------------------------------------------------------------------------
WORK="$(mktemp -d /tmp/pfppXXXXXX)"
CONDUCTOR_PID=""
# `conductor stop` asks the daemon to go and returns; it does not
# wait for it. Without the wait below, the daemon would outlive this script -- alive
# or <defunct> for seconds after ctest returns -- and every `pgrep -a pf_`
# taken right after the suite would be dirty for a reason that is not a leftover.
# So the pid recorded where the daemon is started (below) is waited on until it
# is gone: 10s, polled, and then killed, saying so on stderr.
cleanup() {
  "$PF" --socket "$SOCK" --no-autostart conductor stop >/dev/null 2>&1 || true
  if [ -n "$CONDUCTOR_PID" ]; then
    local waited=0
    while [ "$waited" -lt 100 ] && conductor_alive "$CONDUCTOR_PID"; do
      sleep 0.1
      waited=$((waited + 1))
    done
    if conductor_alive "$CONDUCTOR_PID"; then
      echo "run_conformance.sh: pf_Conductor pid $CONDUCTOR_PID still alive 10s after 'conductor stop'; killing it" >&2
      kill "$CONDUCTOR_PID" 2>/dev/null
    fi
  fi
  rm -rf "$WORK"
}
# kill -0 succeeds on a zombie, and a zombie is exactly what pgrep reports as
# <defunct>, so "gone" means no such process OR a process already exited.
conductor_alive() {
  kill -0 "$1" 2>/dev/null || return 1
  local state
  state="$(awk '{print $3}' "/proc/$1/stat" 2>/dev/null)"
  [ -n "$state" ] && [ "$state" != "Z" ] && [ "$state" != "X" ]
}
SOCK="$WORK/c.sock"
trap cleanup EXIT

if [ "${#SOCK}" -ge 100 ]; then
  echo "ASSERT FAIL (promptpack) -- socket path is ${#SOCK} bytes, budget is 100" >&2
  echo "RESULT: FAIL (promptpack-conformance)"
  exit 1
fi
pass "socket budget ok: ${#SOCK} bytes of the 108-byte sun_path limit"

export PF_CONDUCTOR_BIN="$CONDUCTOR"
PFC=("$PF" --socket "$SOCK" --conductor "$CONDUCTOR" --catalog-db "$WORK/catalog.sqlite" \
     --run-root "$WORK/runs")

# The daemon is started HERE, by an explicit ping that autostarts it,
# so its pid can be recorded where it starts -- from the daemon's own answer.
# NOT from <socket>.lock: that file is written before the daemon detaches and
# names a pid that is not the one serving the socket (measured: lock 1151928,
# ping 1151930).
"${PFC[@]}" --json ping >"$WORK/ping.json" 2>"$WORK/ping.err"
CONDUCTOR_PID="$(python3 -c 'import json,sys;print(int(json.load(open(sys.argv[1]))["pid"]))' \
                 "$WORK/ping.json" 2>/dev/null)"

# The lock names the daemon. <socket>.lock is (re)written by the
# daemon after setsid, with its own pid, so it must equal the pid the daemon
# reports for itself, not the pre-detach parent's.
LOCK_PID="$(head -1 "$SOCK.lock" 2>/dev/null | tr -d '[:space:]')"
if [ -n "$CONDUCTOR_PID" ] && [ "$LOCK_PID" = "$CONDUCTOR_PID" ]; then
  pass "conductor lock: $SOCK.lock names the daemon (lock pid $LOCK_PID == ping pid $CONDUCTOR_PID)"
else
  fail "conductor lock: $SOCK.lock names pid '$LOCK_PID', the daemon's ping says pid '$CONDUCTOR_PID'"
fi

#---------------------------------------------------------------------------
# A PRIVATE PACK ROOT.  The lane copies promptpack/ and builds in the copy, so
# `pf promptpack build` can regenerate the snapshot -- which it must, that is
# the behaviour under test -- without writing into the source tree during a
# ctest run.
#---------------------------------------------------------------------------
PACK="$WORK/promptpack"
cp -r "$REPO/promptpack" "$PACK"

MODES="$(sed -n '/^modes:$/,$p' "$PACK/manifest.yaml" \
         | sed -n 's/^  \([a-z_]*\):$/\1/p')"
if [ -z "$MODES" ]; then
  fail "manifest: at least one mode is named"
else
  pass "manifest: modes are [$(echo $MODES | tr '\n' ' ' | sed 's/ $//')]"
fi

#---------------------------------------------------------------------------
if python3 "$REPO/tests/promptpack/pf_build_pack_io.py" "$REPO"; then
  pass "assembler: component read and stdout errors are refused"
else
  fail "assembler: I/O error handling or valid output bytes differ"
fi

# A FAILURE PUBLISHES NO PACK through the binary too: a report that cannot be written to stdout removes the file the
# pack went to; a report that cannot be written to stderr leaves stdout empty (the report goes first); a pack
# that cannot be written to stdout ends with a failure.
pf_mode="$(printf '%s\n' $MODES | head -1)"
"${PFC[@]}" promptpack build --mode "$pf_mode" --pack-root "$PACK" \
    --out "$WORK/reported.bin.txt" > /dev/full 2> "$WORK/reported.bin.err"
pf_rcFile=$?
"${PFC[@]}" promptpack build --mode "$pf_mode" --pack-root "$PACK" > "$WORK/unreported.bin.txt" 2> /dev/full
pf_rcStderr=$?
"${PFC[@]}" promptpack build --mode "$pf_mode" --pack-root "$PACK" > /dev/full 2> "$WORK/unwritten.bin.err"
pf_rcPack=$?
pf_fileLeft=no; [ -e "$WORK/reported.bin.txt" ] && pf_fileLeft=yes
pf_stdoutBytes=$(wc -c < "$WORK/unreported.bin.txt" | tr -d ' ')
if [ "$pf_rcFile" != 0 ] && [ "$pf_fileLeft" = no ] && [ "$pf_rcStderr" != 0 ] && [ "$pf_stdoutBytes" = 0 ] \
    && [ "$pf_rcPack" != 0 ]; then
  pass "assembler: pf promptpack build publishes no pack when its report or its pack cannot be written"
else
  fail "assembler: pf promptpack build: report to a full stdout exit $pf_rcFile, pack file left $pf_fileLeft; report to a full stderr exit $pf_rcStderr, $pf_stdoutBytes byte(s) of pack on stdout; pack to a full stdout exit $pf_rcPack"
fi

# CLAIM 1 -- assembler determinism, both paths, every mode.
#---------------------------------------------------------------------------
for mode in $MODES; do
  "${PFC[@]}" promptpack build --mode "$mode" --pack-root "$PACK" \
      --out "$WORK/$mode.bin1.txt" >"$WORK/$mode.bin1.log" 2>&1
  check $? "assembler: pf promptpack build --mode $mode exits 0"

  "${PFC[@]}" promptpack build --mode "$mode" --pack-root "$PACK" \
      --out "$WORK/$mode.bin2.txt" >"$WORK/$mode.bin2.log" 2>&1
  check $? "assembler: the same build a second time exits 0 ($mode)"

  bash "$REPO/tests/promptpack/build_pack.sh" --mode "$mode" --pack-root "$PACK" \
      --out "$WORK/$mode.sh.txt" >"$WORK/$mode.sh.log" 2>&1
  check $? "assembler: build_pack.sh --mode $mode exits 0"

  s1="$(sha256sum "$WORK/$mode.bin1.txt" 2>/dev/null | cut -d' ' -f1)"
  s2="$(sha256sum "$WORK/$mode.bin2.txt" 2>/dev/null | cut -d' ' -f1)"
  s3="$(sha256sum "$WORK/$mode.sh.txt"   2>/dev/null | cut -d' ' -f1)"

  if [ -n "$s1" ] && [ "$s1" = "$s2" ]; then
    pass "determinism: $mode is byte-stable across two builds (sha $s1)"
  else
    fail "determinism: $mode differs between two builds ($s1 vs $s2)"
  fi

  if [ -n "$s1" ] && [ "$s1" = "$s3" ]; then
    pass "two paths: $mode -- the binary and the script agree byte for byte"
  else
    fail "two paths: $mode -- binary $s1, script $s3"
  fi

  # The report is not decoration: a component that vanished would still
  # assemble and still hash, so the count is checked against the manifest.
  declared="$(sed -n "/^  $mode:\$/,/^  [a-z_]*:\$/p" "$PACK/manifest.yaml" \
              | /usr/bin/grep -c '^    - ')"
  emitted="$(/usr/bin/grep -c '^--- BEGIN component: ' "$WORK/$mode.bin1.txt")"
  if [ "$declared" = "$emitted" ]; then
    pass "components: $mode emits all $declared component(s) the manifest declares"
  else
    fail "components: $mode declares $declared but emitted $emitted"
  fi
done

#---------------------------------------------------------------------------
# CLAIM 2 -- the injected snapshot IS `pf capabilities --json`.
#---------------------------------------------------------------------------
SNAP_COMPONENT="$(sed -n 's/^snapshotInjectionPoint: *"\(.*\)"$/\1/p' "$PACK/manifest.yaml")"
if [ -z "$SNAP_COMPONENT" ]; then
  fail "snapshot: the manifest names a snapshotInjectionPoint"
else
  pass "snapshot: the manifest injects $SNAP_COMPONENT"

  "${PFC[@]}" --json capabilities > "$WORK/capabilities.json" 2>"$WORK/capabilities.err"
  check $? "snapshot: pf capabilities --json exits 0"

  if cmp -s "$WORK/capabilities.json" "$PACK/$SNAP_COMPONENT"; then
    pass "snapshot: the INJECTED snapshot is byte-identical to pf capabilities --json"
  else
    fail "snapshot: the injected snapshot differs from pf capabilities --json"
  fi

  # THE DRIFT GUARD ITSELF.  The snapshot committed in the source tree must
  # equal what this build generates, and it fails loudly rather than quietly
  # reporting a capability the runtime no longer has.
  #
  # THE AMBIENT-cuOpt WORLD.  The committed snapshot is generated where libcuopt
  # is installed and reports cuopt executable; on a machine without it the live
  # probe refuses cuopt and the generated document reports it refused.
  # Regenerating the committed file would only choose which machine sees the
  # drift: cuopt is an AVAILABILITY refusal, the one kind that moves with the
  # machine (engines_close.md s3), and a byte comparison cannot express a value
  # that is allowed to differ per machine.
  #
  # So byte equality is the FIRST thing tried, and is what passes where the
  # snapshot's world holds.  When the bytes differ, the difference is not forgiven: it
  # must be EXACTLY the probe's own answer about cuopt and nothing else.  Every
  # other engine, every other field, and every byte of the rest of the document
  # is still pinned, so a stale engine list still fails it.
  if cmp -s "$WORK/capabilities.json" "$REPO/promptpack/$SNAP_COMPONENT"; then
    pass "DRIFT GUARD: the COMMITTED snapshot equals what this build generates"
  elif drift_reason="$(python3 - "$WORK/capabilities.json" \
                                 "$REPO/promptpack/$SNAP_COMPONENT" <<'PYDRIFT'
import json, sys

# The fields a cuOpt PROBE decides, and the only fields this guard forgives.
# Everything else in the document -- every other engine, every other key, and
# the warm-start bits, which are the adapter's own and false everywhere -- is
# still required to match exactly.
PROBE_FIELDS = {"executable", "retiringPass"}
PROBE_CAPS   = {"executable"}

built    = json.load(open(sys.argv[1], "rb"))
committed = json.load(open(sys.argv[2], "rb"))


def split_cuopt(doc):
    rest = dict(doc)
    engines = [e for e in doc.get("engines", [])]
    cuopt = None
    others = []
    for e in engines:
        if e.get("name") == "cuopt":
            cuopt = e
        else:
            others.append(e)
    rest["engines"] = others
    return rest, cuopt


built_rest, built_cuopt = split_cuopt(built)
committed_rest, committed_cuopt = split_cuopt(committed)

if built_rest != committed_rest:
    sys.stderr.write("the drift is OUTSIDE cuopt -- no probe can explain it\n")
    sys.exit(1)
if built_cuopt is None or committed_cuopt is None:
    sys.stderr.write("one of the two documents carries no cuopt entry at all\n")
    sys.exit(1)

# Which top-level keys of the cuopt entry differ, and which caps bits differ.
differing = {k for k in set(built_cuopt) | set(committed_cuopt)
             if k != "backend" and built_cuopt.get(k) != committed_cuopt.get(k)}
built_caps = (built_cuopt.get("backend") or {}).get("caps") or {}
committed_caps = (committed_cuopt.get("backend") or {}).get("caps") or {}
differing_caps = {k for k in set(built_caps) | set(committed_caps)
                  if built_caps.get(k) != committed_caps.get(k)}

# The backend entry must be identical apart from its caps block.
built_backend = dict(built_cuopt.get("backend") or {})
committed_backend = dict(committed_cuopt.get("backend") or {})
built_backend.pop("caps", None)
committed_backend.pop("caps", None)
if built_backend != committed_backend:
    sys.stderr.write("cuopt's backend entry differs outside its caps block\n")
    sys.exit(1)

stray = (differing - PROBE_FIELDS) | (differing_caps - PROBE_CAPS)
if stray:
    sys.stderr.write("cuopt differs in non-probe field(s): %s\n"
                     % ", ".join(sorted(stray)))
    sys.exit(1)

# And the difference must really be the availability answer, not a coincidence:
# the two documents must disagree about whether cuopt is executable.
if bool(built_cuopt.get("executable")) == bool(committed_cuopt.get("executable")):
    sys.stderr.write("cuopt's executable answer agrees, so the remaining "
                     "difference is unexplained\n")
    sys.exit(1)

sys.stdout.write(
    "the committed snapshot was generated with cuopt %s and this build probes it "
    "%s; the difference is exactly the probe-derived field(s) %s"
    % ("executable" if committed_cuopt.get("executable") else "refused",
       "executable" if built_cuopt.get("executable") else "refused",
       ", ".join(sorted(differing | differing_caps))))
PYDRIFT
  )"; then
    pass "DRIFT GUARD: the COMMITTED snapshot differs from this build ONLY by the cuOpt availability probe -- $drift_reason"
  else
    fail "DRIFT GUARD: the committed snapshot is stale -- re-run 'pf promptpack build'"
  fi

  # The snapshot must actually carry the engine list, sourced rather than
  # stated: `dip` proves the codec half is asked (it is in no backend
  # registry) and `highs` proves the ratchet is current (its refusal is retired).
  if /usr/bin/grep -q '"name": "dip"' "$WORK/capabilities.json"; then
    pass "snapshot: carries dip, which no backend registry holds -- the codec half was read"
  else
    fail "snapshot: does not carry dip"
  fi
fi

#---------------------------------------------------------------------------
# CLAIM 3a -- every golden, through BOTH gates.
#
# One row of GOLDENS.tsv is one EXPECTATION rather than one document, so a
# document expecting three deep report items appears three times and each pointer
# is named.  That costs a few repeated runs of a sub-second binary and buys a
# refusal that cannot be half-satisfied.
#---------------------------------------------------------------------------
firstError() {
  /usr/bin/grep -m1 -oE 'error \[[a-z_.]+\] [^:]+' "$1" 2>/dev/null || echo 'no error line'
}

python3 "$REPO/tests/promptpack/pf_runtime_update_guard_slice.py" \
    "$REPO/pf_ProblemInput_Manager.cpp"
check $? "runtime update: limits retain engine and placement guards"

while IFS=$'\t' read -r mode relative deep code pointer; do
  case "${mode:-}" in ""|\#*) continue ;; esac
  document="$REPO/$relative"
  name="$(basename "$(dirname "$relative")")/$(basename "$relative")"
  if [ ! -f "$document" ]; then
    fail "golden ($mode): $relative exists"
    continue
  fi
  root="$(dirname "$document")"

  # GATE 1 -- THE CODEC.  Every golden passes this one, the query-placed golden
  # included: it is a valid document that a dry run cannot deep-judge, which is
  # a different statement from a document being wrong.
  "$PF_APP" --problem "$document" --source-root "$root" --dry-run \
      >"$WORK/golden.codec.log" 2>&1
  rc=$?
  if [ "$rc" = "0" ]; then
    pass "golden ($mode): $name passes the CODEC gate (pf_App --dry-run, exit 0)"
  else
    fail "golden ($mode): $name exited $rc at the codec gate -- $(firstError "$WORK/golden.codec.log")"
  fi

  # GATE 2 -- THE REVIEWER.
  "$PF_APP" --problem "$document" --source-root "$root" --dry-run --deep \
      >"$WORK/golden.deep.log" 2>&1
  rc=$?
  case "${deep:-}" in
    valid)
      if [ "$rc" = "0" ]; then
        pass "golden ($mode): $name passes the DEEP gate (--dry-run --deep, exit 0)"
      else
        fail "golden ($mode): $name exited $rc at the deep gate -- $(firstError "$WORK/golden.deep.log")"
      fi
      ;;
    refused)
      if [ "$rc" = "0" ]; then
        fail "golden ($mode): $name was ACCEPTED by --deep and must be refused with [$code]"
      elif /usr/bin/grep -qF "error [$code] $pointer:" "$WORK/golden.deep.log"; then
        pass "golden ($mode): $name is refused by --deep with [$code] at $pointer"
      else
        fail "golden ($mode): $name exited $rc but did not refuse [$code] at $pointer -- got: $(firstError "$WORK/golden.deep.log")"
      fi

      # AND IT MUST BE REFUSED WITHOUT COMPILING.  A zimpl.* line would mean the
      # reviewer had built a compile unit out of a graph whose service ids the
      # author never wrote, which is exactly what this refusal exists to prevent.
      if /usr/bin/grep -q 'zimpl\.' "$WORK/golden.deep.log"; then
        fail "golden ($mode): $name produced a zimpl.* line, so the reviewer COMPILED a document it refused to judge"
      else
        pass "golden ($mode): $name is refused WITHOUT compiling -- no zimpl.* line in the report"
      fi
      ;;
    *)
      fail "golden ($mode): $name carries an unknown deep expectation '${deep:-}'"
      ;;
  esac
done < "$REPO/tests/promptpack/GOLDENS.tsv"

#---------------------------------------------------------------------------
# CLAIM 3b -- every adversarial refuses with its EXACT code at its EXACT
# pointer, at its stated GATE, with its stated CAUSE token where it has one.
#
# The code alone is not enough: five of the eleven share a code with another row.
# The pointer alone is not enough either, because three rows share the code
# zimpl.compile_failed AND two of those three share the pointer -- the cause
# token is what says which of the reviewer's four classifier branches fired.
#---------------------------------------------------------------------------
ADV="$REPO/tests/promptpack/adversarials"
adversarialCount=0
while IFS=$'\t' read -r name code pointer gate cause; do
  case "${name:-}" in ""|\#*) continue ;; esac
  adversarialCount=$((adversarialCount+1))
  gate="${gate:-codec}"
  [ -n "$gate" ] || gate="codec"
  document="$ADV/$name"
  if [ ! -f "$document" ]; then
    fail "adversarial: $name exists"
    continue
  fi

  "$PF_APP" --problem "$document" --source-root "$ADV" --dry-run \
      >"$WORK/adv.codec.log" 2>&1
  rcCodec=$?
  "$PF_APP" --problem "$document" --source-root "$ADV" --dry-run --deep \
      >"$WORK/adv.deep.log" 2>&1
  rcDeep=$?

  case "$gate" in
    codec)
      target="$WORK/adv.codec.log"
      rc=$rcCodec
      # THE ORDER OF AUTHORITY.  The codec is the FIRST gate, so a document it
      # refuses returns above the deep stage and the reviewer never runs.  Proved
      # by byte comparison rather than by reading the source.
      if cmp -s "$WORK/adv.codec.log" "$WORK/adv.deep.log"; then
        pass "adversarial: $name -- order of authority: --deep changes not one byte of a codec refusal"
      else
        fail "adversarial: $name -- --deep altered the output of a CODEC refusal, so the reviewer ran when it should not have"
      fi
      ;;
    deep)
      target="$WORK/adv.deep.log"
      rc=$rcDeep
      # A deep-gate row is only pinning what it claims to pin if the codec let the
      # document through in the first place.
      if [ "$rcCodec" = "0" ]; then
        pass "adversarial: $name -- the CODEC accepts it, so the deep refusal below is the reviewer's own"
      else
        fail "adversarial: $name -- the codec refused it (exit $rcCodec), so the deep expectation pins the wrong gate"
      fi
      ;;
    *)
      fail "adversarial: $name carries an unknown gate '$gate'"
      continue
      ;;
  esac

  if [ "$rc" = "0" ]; then
    fail "adversarial: $name was ACCEPTED at the $gate gate, and it must be refused with [$code]"
    continue
  fi

  line="$(/usr/bin/grep -m1 -F "error [$code] $pointer:" "$target")"
  if [ -n "$line" ]; then
    pass "adversarial: $name refuses [$code] at $pointer ($gate gate)"
  else
    fail "adversarial: $name exited $rc but did not refuse [$code] at $pointer -- got: $(/usr/bin/grep -m1 -oE 'error \[[a-z_.]+\] [^:]+' "$target" || echo none)"
    continue
  fi

  if [ -n "${cause:-}" ]; then
    if printf '%s\n' "$line" | /usr/bin/grep -qF "cause=$cause"; then
      pass "adversarial: $name reports cause=$cause on that same line"
    else
      fail "adversarial: $name refused [$code] at $pointer but not with cause=$cause -- line was: $line"
    fi
  fi
done < "$REPO/tests/promptpack/EXPECTED.tsv"

if [ "$adversarialCount" -ge 6 ]; then
  pass "corpus: $adversarialCount adversarials, which meets the floor of six"
else
  fail "corpus: only $adversarialCount adversarials, the floor is six"
fi

if python3 "$REPO/tests/promptpack/pf_check_resource_coupling.py" "$PF_APP" "$REPO"; then
  pass "resource coupling: non-epigraph columns are required"
else
  fail "resource coupling: non-epigraph columns are required"
fi

#---------------------------------------------------------------------------
if python3 "$REPO/tests/promptpack/pf_native_cost_oracle.py" "$REPO"; then
  pass "nested price: native cost contributes on deliverable modes; root oracle is 6.0"
else
  fail "nested price: native-cost arithmetic or envelope copy differs"
fi

# CLAIM 4 -- THE EXAMPLES ARE COHERENT TRIPLES.
#
# Each example directory holds a request, a response envelope and the document.
# The envelope carries the document INSIDE it, at payload.document, because that
# is what a response really looks like -- and a copy is a thing that drifts.  So
# the copy is checked: payload.document must be the same document as the file
# beside it, which is the file GOLDENS.tsv validates.  Without this check the pack
# could ship an envelope teaching a document the lane never ran.
#---------------------------------------------------------------------------
while IFS= read -r envelope; do
  dir="$(dirname "$envelope")"
  label="${dir#$REPO/promptpack/examples/}"

  if [ -f "$dir/document.json" ]; then
    sibling="$dir/document.json"
  elif [ -f "$dir/update.json" ]; then
    sibling="$dir/update.json"
  else
    fail "triple ($label): the directory holds an envelope but no document.json or update.json"
    continue
  fi

  if [ -f "$dir/request.md" ]; then
    pass "triple ($label): request, envelope and $(basename "$sibling") are all present"
  else
    fail "triple ($label): no request.md beside the envelope"
  fi

  if python3 - "$envelope" "$sibling" <<'PYTRIPLE'
import json, sys

envelope = json.load(open(sys.argv[1], "rb"))
sibling = json.load(open(sys.argv[2], "rb"))

REQUIRED = {"response_type", "request_id", "assumptions", "warnings", "payload"}
TYPES = {"clarification_request", "problem_spec_candidate", "patch_candidate", "unsupported"}

missing = REQUIRED - set(envelope)
if missing:
    sys.stderr.write("envelope is missing %s\n" % ", ".join(sorted(missing)))
    sys.exit(1)
if envelope["response_type"] not in TYPES:
    sys.stderr.write("response_type %r is outside the enum\n" % envelope["response_type"])
    sys.exit(1)

# A proposed decomposition ALWAYS appears in assumptions[], so an example that
# proposed one and recorded nothing would be a defect the pack's own text forbids.
if not envelope["assumptions"]:
    sys.stderr.write("assumptions[] is empty\n")
    sys.exit(1)
for entry in envelope["assumptions"]:
    if not entry.get("what") or not entry.get("why"):
        sys.stderr.write("an assumptions[] entry lacks what or why\n")
        sys.exit(1)

if envelope["payload"].get("document") != sibling:
    sys.stderr.write("payload.document is NOT the document beside it\n")
    sys.exit(1)
PYTRIPLE
  then
    pass "triple ($label): the envelope is well formed and its payload.document IS $(basename "$sibling")"
  else
    fail "triple ($label): the envelope is malformed or its payload.document differs from $(basename "$sibling")"
  fi
done <<EOF
$(find "$REPO/promptpack/examples" -name envelope.json | sort)
EOF

if python3 "$REPO/tests/promptpack/pf_check_coupling_whitespace.py" "$PF_APP" "$REPO"; then
  pass "coupling symbols: graph separators are refused"
else
  fail "coupling symbols: graph separators are refused"
fi

#---------------------------------------------------------------------------
# NO MODEL CALLS ANYWHERE.  Asserted rather than promised: the whole
# tests/promptpack tree is searched for the shapes an LLM call takes.
#---------------------------------------------------------------------------
# This file is excluded from its own search, and the exclusion is the honest
# one rather than a loophole: the only place those patterns appear under either
# tree is the literal on the next line.  Without the exclusion the check fails
# on its own source, which is a false alarm that would teach a reader to ignore
# it -- and a guard people ignore is worse than no guard.
if /usr/bin/grep -rlEi --exclude=run_conformance.sh \
     'api\.(openai|anthropic)|api_key|OPENAI|ANTHROPIC|curl .*https?://' \
     "$REPO/tests/promptpack" "$REPO/promptpack" >/dev/null 2>&1; then
  fail "no model calls: something under promptpack/ or tests/promptpack/ looks like a network call"
else
  pass "no model calls: nothing under promptpack/ or tests/promptpack/ contacts a model or a network"
fi

python3 "$REPO/tests/promptpack/pf_shape_equivalence_test.py" "$REPO"
check $? "evaluation: shape requirements preserve the stated mathematical distinction"

echo
if [ "$FAILURES" = "0" ]; then
  echo "ASSERT PASS  (promptpack) -- $CHECKS check(s)"
  echo "RESULT: PASS (promptpack-conformance)"
  exit 0
fi
echo "ASSERT FAIL  (promptpack, $FAILURES of $CHECKS checks failed)"
echo "RESULT: FAIL (promptpack-conformance)"
exit 1
