#!/usr/bin/env bash
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# validate_all.sh -- run the DEEP gate over every generated config and print one
# line per config.
#
# THE GATE IS `pf_App --dry-run --deep`, which docs/authoring/codes.md names as
# the same two gates `pf spec validate [--deep]` is:
#
#   "The **codec** is `pf spec validate` (and `pf_App --dry-run`); the
#    **reviewer** is the same with `--deep`."
#
# It is used here rather than `pf spec validate --file` because the latter
# autostarts a conductor and refuses without a staged --app-dir constellation
# ("this conductor is started without --app-dir, so it has no staged
# constellation to submit against"), and a conductor is not something a
# validation sweep should be starting 52 times.
#
# A kind=solve or kind=state config MUST validate clean (rc 0, no `error [`).
# A kind=refuse config must NOT: the whole point of it is the diagnostic, and
# this script prints the codes it got so the runner can compare them with
# expected.json.
#
# A kind=probe config is neither: it measures whether the RECIPE
# can express the document at all, and run_config.sh already classifies a
# probe the deep gate refuses as a CEILING, not a defect. Its verdict here is
# PROBE, printed like the others and counted as neither ok nor invalid, so the
# exit status is 0 exactly when no NON-probe config is INVALID (read as
# INVALID, the probes would keep the script from ever exiting 0).
#
# Usage: validate_all.sh [--out FILE] [config_id ...]

set -uo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
BUILD_DIR="${PF_BUILD_DIR:-$REPO_ROOT/build}"
CORPUS="$REPO_ROOT/tests/fixtures/bhs"
# The per-config log goes OUTSIDE the tree. The corpus under tests/fixtures is
# tracked on purpose (.gitignore:60 `!tests/fixtures/**`), so a log written next
# to a definition is an untracked file the sweep leaves behind -- 58 of them.
# /tmp/bhs/runs is the directory run_config.sh already writes <id>.log,
# <id>.validate.log and <id>.run.log into.
LOGDIR="${PF_BHS_LOGDIR:-/tmp/bhs/runs}"
OUT=""

while [ $# -gt 0 ]; do
  case "$1" in
    --out) OUT="${2:-}"; shift 2 ;;
    *) break ;;
  esac
done

mkdir -p "$LOGDIR"

if [ $# -gt 0 ]; then
  IDS=("$@")
else
  mapfile -t IDS < <(cd "$CORPUS" && ls -d */ 2>/dev/null | sed 's#/##' | sort)
fi

emit() { if [ -n "$OUT" ]; then printf '%s\n' "$*" | tee -a "$OUT"; else printf '%s\n' "$*"; fi; }
[ -n "$OUT" ] && : > "$OUT"

pass=0; fail=0; probe=0
for id in "${IDS[@]}"; do
  d="$CORPUS/$id"
  [ -f "$d/definition.problem.json" ] || continue
  kind="$(python3 -c "import json,sys;print(json.load(open('$d/expected.json'))['kind'])")"
  log="$LOGDIR/$id.validate.log"
  timeout 180 "$BUILD_DIR/pf_App" --problem "$d/definition.problem.json" \
      --source-root "$d" --dry-run --deep > "$log" 2>&1
  rc=$?
  errs="$(/usr/bin/grep -c '^error \[' "$log" 2>/dev/null || true)"
  codes="$(/usr/bin/grep -o '^error \[[a-z_.]*\]' "$log" 2>/dev/null | sed 's/^error \[//;s/\]$//' | sort -u | paste -sd, -)"
  notes="$(/usr/bin/grep -ci 'runtime compatibility\|compatibility note\|incompatib' "$log" 2>/dev/null || true)"
  warns="$(/usr/bin/grep -o -E '^(warning|advisory) \[[a-z_.]*\]' "$log" 2>/dev/null | sed -E 's/^(warning|advisory) \[//;s/\]$//' | sort -u | paste -sd, -)"   # the Advisory level too

  if [ "$kind" = "refuse" ]; then
    verdict="REFUSED-AS-DESIGNED"
    [ "$errs" = 0 ] && verdict="ACCEPTED"
    pass=$((pass+1))
  elif [ "$kind" = "probe" ]; then
    verdict=PROBE
    probe=$((probe+1))
  else
    if [ "$rc" = 0 ] && [ "$errs" = 0 ]; then verdict=VALID; pass=$((pass+1));
    else verdict=INVALID; fail=$((fail+1)); fi
  fi
  emit "$(printf '%-34s kind=%-6s rc=%-3s errors=%-2s %-20s codes=%s warnings=%s' \
      "$id" "$kind" "$rc" "$errs" "$verdict" "${codes:--}" "${warns:--}")"
done

emit "----"
emit "validated=$((pass+fail+probe)) ok=$pass invalid=$fail probe=$probe"
[ "$fail" = 0 ]
