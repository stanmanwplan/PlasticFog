#!/usr/bin/env bash
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# run_config.sh -- run ONE configuration of the ladder end to end and print ONE JSON result line.
#
# THE RECIPE, and why it is a WRAPPER rather than a second lane.
#
# tests/e2e/run_document.sh already takes a document as an argument, derives the
# constellation from the document's own explicit service ids, launches
# DCPSInfoRepo + reg + ovr + one RMP directory per master + one Subprob
# directory per leaf, submits through pf_App, waits for the envelope, collects
# results.json, tears the constellation down, and -- with --agree -- assembles
# and solves the document's MONOLITH through tests/tools/monolith_oracle.sh.
# That is exactly the deploy / submit / collect / teardown / oracle recipe this
# ladder needs, and reimplementing it here would put a second copy of it in the
# tree.  This script adds the four things a stress LADDER needs and that lane
# does not have:
#
#   1. a WALL-CLOCK CAP with a kill, so a hang is a recorded outcome and not a
#      stalled track;
#   2. the SECOND, INDEPENDENT oracle -- expected.json's hand enumeration --
#      which is what separates "the run is wrong" from "the assembler is wrong"
#      when the monolith and the run agree with each other and not with the
#      arithmetic;
#   3. the REFUSAL path, which never starts a constellation at all: a refused
#      document is judged at the gate its expectation names, and the assertion
#      that NOTHING is deployed is then trivially checkable;
#   4. the CLEAN-COMPLETION check: no surviving pf_ process, no held port.
#
# WHAT A CONFIGURATION EXPECTS is its expected.json, read below. A solving
# configuration states the word of proof its answer must carry (`proofStatus`,
# one of the results document's four words) and, where the word is
# `proven_under_contract`, the contract term (`contract`, the document's own
# top-level field). The word is handed to the document asserter
# (run_document.sh --expect-proof); the contract is compared here. A solving
# configuration that states no word is not run: no answer is held to a default.
# A state configuration may also name the application's exit (`exit`) and a
# fragment one of the envelope's diagnostics must carry (`noteFragment`).
#
# THE CONFIGURATION KEYS OF A RUN. A configuration whose folder holds keys.cfg
# (one key=value per line, `#` comments: the PF_CONFIG=@<file> form,
# pf_Config.h) runs under those keys, added to whatever PF_CONFIG this shell
# carries -- at the gate (pf_App --dry-run) and in every process of the run
# (run_document.sh --config).
#
# THE TWO GATES, quoted from docs/authoring/codes.md: "The **codec** is
# `pf spec validate` (and `pf_App --dry-run`); the **reviewer** is the same with
# `--deep`. The codec runs FIRST, so a document it refuses never reaches the
# reviewer."  A kind=refuse config is therefore judged at the gate its
# expected.json names and at no other.
#
# Usage: run_config.sh <config_id> [--cap SECONDS] [--outdir DIR]
# Prints: one JSON object on stdout (the last line), a human log on stderr.

set -uo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
BUILD_DIR="${PF_BUILD_DIR:-$REPO_ROOT/build}"
CORPUS="$REPO_ROOT/tests/fixtures/bhs"
DOMAIN="${PF_BHS_DOMAIN:-260}"
PORT="${PF_BHS_PORT:-12360}"
# THE DISCOVERY FORM of the run. `repository` (the default here): the form the
# corpus's RESULTS.jsonl is recorded under, a DCPSInfoRepo on $PORT.
# PF_BHS_DISCOVERY=rtps: the product's default form (pf.transport.discovery,
# docs/configuration/transport_and_hosting.md), with PF_BHS_PEERS=<file> for
# the unicast-peers form; tests/e2e/gate_rtps.sh runs the gate's rungs that way.
DISCOVERY="${PF_BHS_DISCOVERY:-repository}"
PEERS="${PF_BHS_PEERS:-}"
CAP=300
OUTDIR="/tmp/bhs/runs"

CONFIG="${1:-}"
shift || true
while [ $# -gt 0 ]; do
  case "$1" in
    --cap) CAP="${2:-}"; shift 2 ;;
    --outdir) OUTDIR="${2:-}"; shift 2 ;;
    *) echo "run_config.sh: unknown argument '$1'" >&2; exit 2 ;;
  esac
done

[ -n "$CONFIG" ] || { echo "usage: run_config.sh <config_id> [--cap S]" >&2; exit 2; }
DIR="$CORPUS/$CONFIG"
[ -f "$DIR/definition.problem.json" ] || {
  echo "run_config.sh: no config at $DIR" >&2; exit 2; }

mkdir -p "$OUTDIR"
LOG="$OUTDIR/$CONFIG.log"
: > "$LOG"

say() { printf '%s\n' "$*" | tee -a "$LOG" >&2; }

# THE RUNNER'S ASSERTER HAS THE LAST WORD ON A MATCH. A FAIL line in the document asserter's verdict (assert.raw in the
# run's work directory) -- a proof word other than the one asked, a leaf that never answered -- fails a rung whose
# status and objective match the hand oracle; so does a run that wrote no verdict. Prints the reason; succeeds when the
# asserter failed the run.
asserter_failed() {   # <run work directory>
  local raw="$1/assert.raw" fails
  [ -s "$raw" ] || { echo "the asserter wrote no verdict"; return 0; }
  fails="$(/usr/bin/grep -E '^FAIL' "$raw" | head -3 | tr '\n' ';')"
  [ -n "$fails" ] || return 1
  echo "$fails"
}

# ---------------------------------------------------------------------------
# What the config expects.
# ---------------------------------------------------------------------------
IFS=$'\t' read -r KIND GATE CODE NOTEFRAG EXPECT_OBJ EXPECT_STATUS DEPTH MIN_ROUND EXPECT_PROOF EXPECT_CONTRACT EXPECT_EXIT \
  < <(python3 - "$DIR/expected.json" <<'PY'
import json, sys
e = json.load(open(sys.argv[1]))
def g(k, d="-"):
    v = e.get(k)
    return d if v in (None, "") else str(v)
print("%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s" % (
    e["kind"], g("gate"), g("code"), g("noteFragment"),
    g("objective"), g("status"), e["depth"], g("minDeepestRound"),
    g("proofStatus"), g("contract"), g("exit")))
PY
)

# The configuration's own keys (keys.cfg), and the PF_CONFIG its runs are made under: this shell's, then those keys.
KEYS="$DIR/keys.cfg"
config_items() {
  { case "${PF_CONFIG:-}" in
      @*) cat -- "${PF_CONFIG#@}" 2>/dev/null ;;
      ?*) printf '%s\n' "$PF_CONFIG" | tr ';' '\n' ;;
    esac
    [ -f "$KEYS" ] && cat -- "$KEYS"
  } | sed -e 's/#.*$//' -e 's/^[[:space:]]*//' -e 's/[[:space:]]*$//' | /usr/bin/grep -a '=' | paste -sd';' -
}
GATE_ENV=()
[ -f "$KEYS" ] && GATE_ENV=(env "PF_CONFIG=$(config_items)")

# The results document's word of proof and its contract, "-" where it carries none.
document_proof() {   # <results.json>
  python3 - "$1" <<'PY' 2>/dev/null || echo "- -"
import json, sys
try:
    d = json.load(open(sys.argv[1]))
except Exception:
    d = {}
def word(v):
    return v if isinstance(v, str) and v and not any(c.isspace() for c in v) else "-"
d = d if isinstance(d, dict) else {}
print("%s %s" % (word(d.get("proofStatus")), word(d.get("contract"))))
PY
}

# What a state configuration expects beside its status and the run did not show: its exit, a fragment of the envelope's
# diagnostics. Prints each miss; nothing when there is none.
state_misses() {   # <run work directory>
  local misses=""
  if [ "$EXPECT_EXIT" != "-" ] && [ "$APPEXIT" != "$EXPECT_EXIT" ]; then
    misses="the application exited $APPEXIT where the configuration expects $EXPECT_EXIT"
  fi
  if [ "$NOTEFRAG" != "-" ] && ! python3 - "$1/app/results.json" "$NOTEFRAG" <<'PY' 2>/dev/null
import json, sys
diagnostics = (json.load(open(sys.argv[1])).get("overall") or {}).get("diagnostics") or []
sys.exit(0 if any(isinstance(x, str) and sys.argv[2] in x for x in diagnostics) else 1)
PY
  then
    misses="${misses:+$misses; }no diagnostic of the envelope carries '$NOTEFRAG'"
  fi
  printf '%s' "$misses"
}

say "=== $CONFIG   kind=$KIND depth=$DEPTH cap=${CAP}s domain=$DOMAIN $( [ "$DISCOVERY" = rtps ] && echo "discovery=rtps peers=${PEERS:-multicast}" || echo "port=$PORT" )"
[ -f "$KEYS" ] && say "keys: $(config_items) (keys.cfg)"

START=$(date +%s)
OUTCOME=""
NOTES=""
LEAKS="none"
OBJ_DIST="-"
OBJ_ORACLE="-"
OBJ_HAND="$EXPECT_OBJ"
STATUS="-"
GOT_CODES="-"
DOC_PROOF="-"
DOC_CONTRACT="-"

# ---------------------------------------------------------------------------
# The quiet check.  A survivor from ANY earlier run makes this run's verdict
# meaningless, so it is checked before as well as after.
# ---------------------------------------------------------------------------
survivors() {
  local out
  out="$(pgrep -a 'pf_(App|RmpService|SubService|RegService|OvrService|Conductor)' 2>/dev/null)"
  out="$out$(pgrep -a 'DCPSInfoRepo' 2>/dev/null)"
  printf '%s' "$out"
}
port_held() {
  ss -ltnH 2>/dev/null | /usr/bin/grep -q ":$PORT[[:space:]]" && echo held || echo free
}

PRE="$(survivors)"
if [ -n "$PRE" ]; then
  say "PRE-RUN SURVIVORS (killing before the run):"
  say "$PRE"
  pkill -x pf_App pf_RmpService pf_SubService pf_RegService pf_OvrService \
        pf_Conductor DCPSInfoRepo 2>/dev/null
  sleep 2
fi

# ---------------------------------------------------------------------------
# 1. VALIDATE.
# ---------------------------------------------------------------------------
if [ "$GATE" = "codec" ] || [ "$GATE" = "note" ]; then
  VAL_ARGS=(--dry-run)
  VAL_LABEL="codec (pf_App --dry-run)"
else
  VAL_ARGS=(--dry-run --deep)
  VAL_LABEL="reviewer (pf_App --dry-run --deep)"
fi

VLOG="$OUTDIR/$CONFIG.validate.log"
"${GATE_ENV[@]}" timeout 180 "$BUILD_DIR/pf_App" --problem "$DIR/definition.problem.json" \
    --source-root "$DIR" "${VAL_ARGS[@]}" > "$VLOG" 2>&1
VRC=$?
# The codes in byte order (LC_ALL=C): the row's refusal_code_got does not depend on the shell's language setting.
GOT_CODES="$(/usr/bin/grep -o '^error \[[a-z_.]*\]' "$VLOG" 2>/dev/null \
             | sed 's/^error \[//;s/\]$//' | LC_ALL=C sort -u | paste -sd, -)"
[ -n "$GOT_CODES" ] || GOT_CODES="-"
say "validate: $VAL_LABEL rc=$VRC codes=$GOT_CODES"

# ---------------------------------------------------------------------------
# 2. THE REFUSAL PATH.  No constellation is started, so "nothing is deployed"
#    is not an assertion about a teardown -- it is an assertion about this
#    script, checked by the survivor sweep at the end like every other run.
# ---------------------------------------------------------------------------
if [ "$KIND" = "refuse" ]; then
  if [ "$GATE" = "note" ]; then
    if /usr/bin/grep -qF "$NOTEFRAG" "$VLOG" \
       && /usr/bin/grep -q "would be refused at publish time" "$VLOG"; then
      OUTCOME="REFUSE-CORRECT"
      NOTES="note carried and publish refused"
    elif /usr/bin/grep -q "would be refused at publish time" "$VLOG"; then
      OUTCOME="WRONG-REFUSAL"
      NOTES="refused at publish, but the expected note text is absent"
    elif [ "$VRC" = 0 ]; then
      OUTCOME="UNEXPECTED-ACCEPT"
      NOTES="the document was accepted; no runtime-compatibility refusal"
    else
      OUTCOME="WRONG-REFUSAL"
      NOTES="refused, but not by the compatibility ratchet (rc=$VRC codes=$GOT_CODES)"
    fi
  else
    if [ "$VRC" = 0 ]; then
      OUTCOME="UNEXPECTED-ACCEPT"
      NOTES="expected $CODE; the document validated clean"
    elif printf '%s' ",$GOT_CODES," | /usr/bin/grep -qF ",$CODE,"; then
      OUTCOME="REFUSE-CORRECT"
      NOTES="code $CODE present"
    else
      OUTCOME="WRONG-REFUSAL"
      NOTES="expected $CODE, got $GOT_CODES"
    fi
  fi
else
  # -------------------------------------------------------------------------
  # 3. THE RUN.  An invalid document is NOT run: a runner that submitted a
  #    document the reviewer refused would be measuring the wrong thing.
  # -------------------------------------------------------------------------
  if [ "$VRC" != 0 ]; then
    if [ "$KIND" = "probe" ]; then
      # A PROBE measures whether the RECIPE can express the document at all.
      # pf_App --problem resolves placements itself, and a placement it cannot
      # express is a CEILING with docs impact -- not a defect in this harness.
      OUTCOME="CEILING"
      NOTES="pf_App refused the document's placements (rc=$VRC): $(/usr/bin/grep -m3 '^ERROR' "$VLOG" | tr '\n' ';')"
    else
      OUTCOME="RUNNER-ERROR"
      NOTES="the document did not pass the deep gate (rc=$VRC codes=$GOT_CODES); not run"
    fi
  elif [ "$KIND" = "solve" ] && [ "$EXPECT_PROOF" = "-" ]; then
    # No answer is held to a default word: a solving configuration states the word its answer must carry.
    OUTCOME="RUNNER-ERROR"
    NOTES="expected.json states no word of proof (proofStatus) for this solving configuration; not run"
  else
    RUNDIR="$OUTDIR/$CONFIG.work"
    rm -rf "$RUNDIR"
    RARGS=(--problem "$DIR/definition.problem.json"
           --source-root "$DIR"
           --domain "$DOMAIN"
           --timeout "$CAP" --workdir "$RUNDIR" --keep)
    if [ "$DISCOVERY" = rtps ]; then
      RARGS+=(--key pf.transport.discovery=rtps)
      [ -n "$PEERS" ] && RARGS+=(--key "pf.transport.peers=$PEERS")
    else
      RARGS+=(--inforepo-port "$PORT")
    fi
    # The configuration's own keys, in every process of the run.
    [ -f "$KEYS" ] && RARGS+=(--config "$KEYS")
    # --agree runs the MONOLITH oracle. A kind=state config has no objective to
    # agree about, so it is not asked for one. A solving config's word of proof
    # is handed to the document asserter, which fails the run on another word.
    if [ "$KIND" = "solve" ]; then RARGS+=(--agree --expect-proof "$EXPECT_PROOF"); fi

    RLOG="$OUTDIR/$CONFIG.run.log"
    # The hard cap is the lane's own timeout plus a margin for staging,
    # teardown and the monolith solve. SIGKILL after 30s more.
    HARD=$((CAP + 120))
    timeout -k 30 "$HARD" "$REPO_ROOT/tests/e2e/run_document.sh" "${RARGS[@]}" \
        > "$RLOG" 2>&1
    RRC=$?

    OBJ_DIST="$(sed -n -E 's/^objective=(.*)$/\1/p' "$RLOG" | head -1)"
    [ -n "$OBJ_DIST" ] || OBJ_DIST="-"
    OBJ_ORACLE="$(sed -n -E 's/.*monolith=([-0-9.eE+]+|infeasible|unbounded|unknown).*/\1/p' "$RLOG" | head -1)"
    [ -n "$OBJ_ORACLE" ] || OBJ_ORACLE="-"
    STATUS="$(python3 - "$RUNDIR/app/results.json" <<'PY' 2>/dev/null
import json, sys
try:
    d = json.load(open(sys.argv[1]))
    print(d["overall"].get("status", "-") or "-")
except Exception:
    print("-")
PY
)"
    [ -n "$STATUS" ] || STATUS="-"
    APPEXIT="$(cat "$RUNDIR/app_exit_code" 2>/dev/null || echo '-')"
    read -r DOC_PROOF DOC_CONTRACT < <(document_proof "$RUNDIR/app/results.json")
    say "run: rc=$RRC app_exit=$APPEXIT objective=$OBJ_DIST monolith=$OBJ_ORACLE status=$STATUS proof=$DOC_PROOF contract=$DOC_CONTRACT"

    # THE ORDER OF THESE TESTS IS THE CLASSIFICATION, and it is deliberate.
    #
    # A service that needed SIGKILL AT TEARDOWN has not crashed: the teardown
    # is the harness asking it to stop, and a process that does not answer a
    # TERM plus a real stdin token within 10s is a process that is already
    # stuck. That is the tail of a HANG, not a CRASH, so the hang tests run
    # FIRST and the SIGKILL is recorded as evidence beneath whatever class
    # actually applies. CRASH is reserved for a service that exited abnormally
    # while the campaign is still expected to be running.
    if [ "$RRC" = 124 ] || [ "$RRC" = 137 ]; then
      OUTCOME="HANG"
      NOTES="exceeded the ${HARD}s hard cap and was killed"
    elif [ "$APPEXIT" = "3" ] || [ "$APPEXIT" = "timeout" ]; then
      OUTCOME="HANG"
      NOTES="pf_App exit '$APPEXIT' -- it waited out its whole ${CAP}s results window and no envelope arrived"
    elif [[ "$APPEXIT" =~ ^[0-9]+$ ]] && [ "$APPEXIT" -ge 128 ]; then
      # the application ended on a signal: whatever its envelope said, the run did not end as one that answered
      OUTCOME="CRASH"
      NOTES="pf_App ended on a signal (exit $APPEXIT); envelope status '$STATUS'"
    elif [ "$KIND" = "state" ]; then
      STATE_MISSES="$(state_misses "$RUNDIR")"
      if [ "$STATUS" = "$EXPECT_STATUS" ] && [ -z "$STATE_MISSES" ]; then
        OUTCOME="STATE-CORRECT"
        # The lane's own tests expect a solved document, so its last line can be a FAIL under a row that is right.
        # Say so in one line directly under it, and what this row is judged by.
        LANE_RESULT="$(/usr/bin/grep '^RESULT:' "$RLOG" | tail -1)"
        if [[ "$LANE_RESULT" == "RESULT: FAIL "* ]]; then
          echo "ladder: the FAIL above is the lane's own tests, which expect a solved document; the ladder judges this configuration by the state its fixture expects, $EXPECT_STATUS, which the run reached" >> "$RLOG"
        fi
      else
        OUTCOME="WRONG-STATUS"
        NOTES="expected envelope status '$EXPECT_STATUS', got '$STATUS' (app exit $APPEXIT)${STATE_MISSES:+; $STATE_MISSES}"
      fi
    else
      # kind = solve.  THE HAND ORACLE DECIDES; the monolith is reported
      # beside it, and a disagreement between the two is itself recorded.
      #
      # STATUS FIRST -- the ONE rule run_document.sh prints
      # as oracle=/monolith=: a run `optimal` compares the numbers; a run
      # `infeasible`/`unbounded` matches iff the oracle is that word; any other
      # status (iteration_limit, time_limit, feasible, error) is SOLVE-UNPROVEN,
      # never SOLVE-MATCH, whatever the number (the lane's agree=unproven). The
      # monolith's own side is a value (proven optimal) or its status word.
      # The numbers compare RELATIVE:
      # |run - oracle| <= max(1e-6 * |oracle|, 1e-9).
      solve_rule() {
        python3 - "$1" "$2" "$3" <<'PY' 2>/dev/null || echo no
import math, sys
status, run, oracle = sys.argv[1:4]
if status not in ("optimal", "infeasible", "unbounded") or oracle == "unknown":
    print("unproven")
elif status != "optimal":
    print("yes" if oracle == status else "no")
else:
    try:
        # finite numbers only: an infinite oracle would take any value within an infinite tolerance
        r, o = float(run), float(oracle)
        print("yes" if math.isfinite(r) and math.isfinite(o)
                       and abs(r - o) <= max(1e-6 * abs(o), 1e-9) else "no")
    except ValueError:
        print("no")
PY
      }
      MONO_STATUS=optimal
      case "$OBJ_ORACLE" in infeasible|unbounded|unknown) MONO_STATUS="$OBJ_ORACLE" ;; esac
      MATCH_HAND="$(solve_rule "$STATUS" "$OBJ_DIST" "$OBJ_HAND")"
      MATCH_MONO="$(solve_rule "$MONO_STATUS" "$OBJ_ORACLE" "$OBJ_HAND")"
      if [ "$OBJ_DIST" = "none" ] || [ "$OBJ_DIST" = "-" ]; then
        OUTCOME="CRASH"
        NOTES="no objective and pf_App exit '$APPEXIT'"
      elif [ "$MATCH_HAND" = unproven ]; then
        OUTCOME="SOLVE-UNPROVEN"
        NOTES="run status '$STATUS' is not a proof: objective $OBJ_DIST beside the hand oracle $OBJ_HAND is an incumbent, not an answer (monolith=$OBJ_ORACLE)"
      elif [ "$MATCH_HAND" = yes ] && ASSERT_FAILS="$(asserter_failed "$RUNDIR")"; then
        OUTCOME="ASSERTER-FAIL"
        NOTES="the run matches the hand oracle $OBJ_HAND, and run_document.sh's asserter failed it (rc=$RRC): $ASSERT_FAILS"
      elif [ "$MATCH_HAND" = yes ] && [ "$DOC_CONTRACT" != "$EXPECT_CONTRACT" ]; then
        # the asserter held the word; the contract the proof stands under is the configuration's too
        OUTCOME="ASSERTER-FAIL"
        NOTES="the run matches the hand oracle $OBJ_HAND and carries the word $DOC_PROOF, under the contract '$DOC_CONTRACT' where this configuration expects '$EXPECT_CONTRACT'"
      elif [ "$MATCH_HAND" = yes ]; then
        OUTCOME="SOLVE-MATCH"
        if [ "$MATCH_MONO" != yes ]; then
          NOTES="the RUN matches the hand oracle $OBJ_HAND; the MONOLITH does not (monolith=$OBJ_ORACLE)"
          # The lane's last line can be a FAIL that is its whole-model comparison alone, where the whole-model solve
          # gave no value (its helper failed). Say so in one line directly under it, and what this row is judged by.
          LANE_RESULT="$(/usr/bin/grep '^RESULT:' "$RLOG" | tail -1)"
          if [[ "$LANE_RESULT" == "RESULT: FAIL "*"the monolith (none: its helper failed)"* ]]; then
            MONO_WHY="$(sed -n -E 's/^INFO  agree: FAIL [^ ]+  ([^:*]*[^:* ]).*/\1/p' "$RLOG" | head -1)"
            echo "ladder: the FAIL above is the lane's comparison with the whole-model solve alone, which gave no value (${MONO_WHY:-its helper failed}); the ladder judges this row by the hand oracle $OBJ_HAND and the asserter's checks, which passed" >> "$RLOG"
          fi
        fi
      else
        OUTCOME="WRONG-OBJECTIVE"
        if [ "$MATCH_MONO" = yes ]; then
          NOTES="run=$OBJ_DIST hand=$OBJ_HAND monolith=$OBJ_ORACLE -- the monolith reproduces the hand oracle and the RUN does not: a RUNTIME limit"
        else
          NOTES="run=$OBJ_DIST hand=$OBJ_HAND monolith=$OBJ_ORACLE -- neither reproduces the hand oracle"
        fi
      fi
    fi
    # ------------------------------------------------------------------
    # THE ROUND-COUNT EVIDENCE GATE.
    #
    # A config may declare "minDeepestRound". That is not a performance
    # expectation; it is proof that the run went THROUGH a specific wall
    # rather than around it.
    #
    # The wall is a lifetime write budget of max_samples_per_instance = 64
    # samples per (master, child) instance on every request/reply writer:
    # KEEP_ALL history plus TRANSIENT_LOCAL durability would never release an
    # acknowledged sample, so the 65th write to an instance would block for
    # max_blocking_time and fail RETCODE_TIMEOUT. The deepest mid of
    # d6-dwben writes exactly one RESOURCE_ALLOCATION per round per child, so
    # "the deepest mid completed more than 64 rounds" is the direct evidence
    # that no such budget is in force.
    #
    # The gate exists because the objective ALONE cannot tell the difference
    # between the wall being removed and the demand being reduced beneath it.
    # A future change that made this config green by shortening its round
    # count would still print 7.0, and would silently stop testing that
    # wall. This turns that into a failure with a name.
    if [ "$OUTCOME" = "SOLVE-MATCH" ] && [ "$MIN_ROUND" != "-" ] \
       && [ -n "${RUNDIR:-}" ] && [ -d "${RUNDIR:-/nonexistent}" ]; then
      DEEPEST_ROUND="$(/usr/bin/grep -ho 'PF_BENDERS_BOUND round=[0-9]*' \
          "$RUNDIR"/rmp*.out 2>/dev/null | sed 's/.*=//' | LC_ALL=C sort -n | tail -1)"
      [ -n "$DEEPEST_ROUND" ] || DEEPEST_ROUND=0
      say "evidence: deepest Benders round=$DEEPEST_ROUND (config requires > $MIN_ROUND)"
      if [ "$DEEPEST_ROUND" -le "$MIN_ROUND" ]; then
        OUTCOME="SOLVE-UNPROVEN"
        NOTES="objective matches, but the deepest mid completed only $DEEPEST_ROUND Benders rounds and this config requires more than $MIN_ROUND as evidence that no 64-sample write budget per (master, child) instance is in force; the run went AROUND the wall, not through it"
      fi
    fi

    if /usr/bin/grep -q "SIGKILL required" "$RLOG"; then
      NOTES="$NOTES [teardown needed SIGKILL: $(/usr/bin/grep -m3 'SIGKILL required' "$RLOG" | sed 's/^ *//' | tr '\n' ';')]"
    fi
  fi
fi

# ---------------------------------------------------------------------------
# 4. CLEAN COMPLETION.
# ---------------------------------------------------------------------------
sleep 1
POST="$(survivors)"
HELD="$(port_held)"
if [ -n "$POST" ] || [ "$HELD" = held ]; then
  LEAKS="$(printf '%s' "$POST" | tr '\n' ';')port=$HELD"
  say "LEAK: survivors and/or port $PORT still held -- $LEAKS"
  pkill -x pf_App pf_RmpService pf_SubService pf_RegService pf_OvrService \
        pf_Conductor DCPSInfoRepo 2>/dev/null
  sleep 2
  if [ "$OUTCOME" != "HANG" ] && [ "$OUTCOME" != "CRASH" ]; then
    OUTCOME="LEAK"
  else
    NOTES="$NOTES; ALSO LEAKED: $LEAKS"
  fi
fi

END=$(date +%s)
WALL=$((END - START))
say "outcome: $OUTCOME  (${WALL}s)  $NOTES"

# The JSON line, built from the ENVIRONMENT rather than from interpolation, so
# a note containing a quote cannot corrupt the record.
BHS_CONFIG="$CONFIG" BHS_DEPTH="$DEPTH" BHS_KIND="$KIND" BHS_OUTCOME="$OUTCOME" \
BHS_DIST="$OBJ_DIST" BHS_ORACLE="$OBJ_ORACLE" BHS_HAND="$OBJ_HAND" \
BHS_STATUS="$STATUS" BHS_WALL="$WALL" BHS_CODE_EXP="$CODE" \
BHS_CODE_GOT="$GOT_CODES" BHS_LEAKS="$LEAKS" BHS_NOTES="$NOTES" \
BHS_PROOF="$DOC_PROOF" BHS_CONTRACT="$DOC_CONTRACT" \
python3 - <<'PY'
import json, os
e = os.environ
print(json.dumps({
    "config_id": e["BHS_CONFIG"],
    "depth": int(e["BHS_DEPTH"]),
    "kind": e["BHS_KIND"],
    "outcome": e["BHS_OUTCOME"],
    "objective_dist": e["BHS_DIST"],
    "objective_oracle": e["BHS_ORACLE"],
    "objective_hand": e["BHS_HAND"],
    "status": e["BHS_STATUS"],
    "proof": e["BHS_PROOF"],
    "contract": e["BHS_CONTRACT"],
    "wall_s": int(e["BHS_WALL"]),
    "refusal_code_expected": e["BHS_CODE_EXP"],
    "refusal_code_got": e["BHS_CODE_GOT"],
    "leaks": e["BHS_LEAKS"],
    "notes": e["BHS_NOTES"],
}, sort_keys=True))
PY

case "$OUTCOME" in
  SOLVE-MATCH|REFUSE-CORRECT|STATE-CORRECT|CEILING) exit 0 ;;
  *) exit 1 ;;
esac
