#!/usr/bin/env bash
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# run_ladder.sh -- run a LIST of bhs stress configs, ONE AT A TIME, and write the
# results to disk after every config.
#
# ONE AT A TIME IS NOT A CONVENIENCE. The DDS domain and the DCPSInfoRepo port
# (260 / 12360) are exclusive: two constellations on one domain would discover
# each other's services and every participation count in both runs would be a
# lie. So this script is strictly sequential, checks for a survivor between
# configs, and refuses to start the next config until the machine is quiet.
#
# THE RESULTS ARE WRITTEN AFTER EVERY CONFIG, not at the end. A ladder that is
# interrupted -- by a hang, by a severance, by the operator -- has already
# written everything it learned.
#
# Usage:
#   run_ladder.sh --depth 2 [--cap 300]
#   run_ladder.sh --configs a,b,c [--cap 300]
#   run_ladder.sh --all [--cap 300]
#
# Appends one JSON line per config to tests/fixtures/bhs/RESULTS.jsonl and
# rewrites the human table at tests/fixtures/bhs/RESULTS.md.

set -uo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
CORPUS="$REPO_ROOT/tests/fixtures/bhs"
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
RESULTS="$CORPUS/RESULTS.jsonl"
LADDER_STDERR="/tmp/bhs/ladder.stderr"
TABLE="$CORPUS/RESULTS.md"
CAP=300
SEL=""
MODE=""

while [ $# -gt 0 ]; do
  case "$1" in
    --depth)   MODE=depth; SEL="${2:-}"; shift 2 ;;
    --configs) MODE=list;  SEL="${2:-}"; shift 2 ;;
    --all)     MODE=all;   shift ;;
    --cap)     CAP="${2:-}"; shift 2 ;;
    *) echo "run_ladder.sh: unknown argument '$1'" >&2; exit 2 ;;
  esac
done
[ -n "$MODE" ] || { echo "usage: run_ladder.sh --depth N | --configs a,b | --all" >&2; exit 2; }

case "$MODE" in
  depth) mapfile -t IDS < <(python3 - "$CORPUS" "$SEL" <<'PY'
import json, os, sys
root, want = sys.argv[1], int(sys.argv[2])
ids = []
for d in sorted(os.listdir(root)):
    f = os.path.join(root, d, "expected.json")
    if os.path.isfile(f):
        e = json.load(open(f))
        if e["depth"] == want:
            ids.append(d)
print("\n".join(ids))
PY
) ;;
  list) IFS=, read -r -a IDS <<< "$SEL" ;;
  # LC_ALL=C: the ids in byte order, the order of the tracked record's rows. Under the shell's own setting
  # (en_US.UTF-8, for one) `sort` puts ic01x before ic01_x2b_mid, and ladder_check.sh's diff then differs by
  # the order alone.
  all)  mapfile -t IDS < <(cd "$CORPUS" && ls -d */ 2>/dev/null | sed 's#/##' | LC_ALL=C sort) ;;
esac

echo "run_ladder.sh: ${#IDS[@]} config(s), cap ${CAP}s each, sequential" >&2
# The per-config stderr is appended to LADDER_STDERR below. On a fresh machine
# that directory does not exist yet, and every append fails before run_config.sh
# is even reached -- the ladder then writes a RUNNER-ERROR row for every config.
# Create it here; this is the one place that truth is spelled.
mkdir -p "$(dirname "$LADDER_STDERR")"
touch "$RESULTS"

# Every selected configuration runs or is named as one that could not: a directory without its expected.json is a
# RUNNER-ERROR row, never skipped in silence, and a ladder that ran nothing, or could not run one, fails.
ran=0
unrunnable=0
for id in "${IDS[@]}"; do
  if [ ! -f "$CORPUS/$id/expected.json" ]; then
    unrunnable=$((unrunnable + 1))
    echo "run_ladder.sh: $id has no expected.json under $CORPUS: not run" >&2
    continue
  fi

  # The quiet gate between configs.
  waited=0
  while [ "$waited" -lt 30 ]; do
    left="$(pgrep -a 'pf_(App|RmpService|SubService|RegService|OvrService|Conductor)' 2>/dev/null)"
    [ -z "$left" ] && break
    sleep 1
    waited=$((waited + 1))
  done

  line="$("$HERE/run_config.sh" "$id" --cap "$CAP" 2>>"$LADDER_STDERR" | tail -1)"
  if [ -z "$line" ]; then
    unrunnable=$((unrunnable + 1))
    line="$(python3 -c "
import json
print(json.dumps({'config_id':'$id','depth':0,'kind':'?','outcome':'RUNNER-ERROR',
 'objective_dist':'-','objective_oracle':'-','objective_hand':'-','status':'-',
 'wall_s':0,'refusal_code_expected':'-','refusal_code_got':'-','leaks':'-',
 'notes':'run_config.sh produced no result line'}, sort_keys=True))")"
  fi
  # One line per config, latest wins: a re-run REPLACES the earlier record.
  if ! python3 - "$RESULTS" "$line" "$id" <<'PY'
import json, sys
path, line, pf_selected_id = sys.argv[1:4]
rec = json.loads(line)
if not isinstance(rec, dict) or rec.get("config_id") != pf_selected_id:
    raise ValueError("result does not name the selected configuration")
rows = []
try:
    for l in open(path):
        l = l.strip()
        if not l:
            continue
        r = json.loads(l)
        if r.get("config_id") != rec["config_id"]:
            rows.append(r)
except FileNotFoundError:
    pass
rows.append(rec)
with open(path, "w") as h:
    for r in rows:
        h.write(json.dumps(r, sort_keys=True) + "\n")
PY
  then
    unrunnable=$((unrunnable + 1))
    echo "run_ladder.sh: $id has no readable current result recorded" >&2
    continue
  fi
  ran=$((ran + 1))
  if ! python3 "$HERE/table.py" "$RESULTS" "$CORPUS" > "$TABLE"; then
    unrunnable=$((unrunnable + 1))
    echo "run_ladder.sh: $id result table could not be written" >&2
  fi
  printf '%-34s %s\n' "$id" "$(python3 -c "
import json,sys
r=json.loads('''$line''')
print('%-18s %6ss dist=%-16s oracle=%-14s hand=%-6s %s' % (
  r['outcome'], r['wall_s'], r['objective_dist'], r['objective_oracle'],
  r['objective_hand'], r['notes'][:70]))" 2>/dev/null || echo "$line")"
done

echo "---- results: $RESULTS ; table: $TABLE"
echo "run_ladder.sh: ran $ran of ${#IDS[@]} selected configuration(s); $unrunnable could not be run" >&2
[ "$ran" -gt 0 ] && [ "$unrunnable" = 0 ]
