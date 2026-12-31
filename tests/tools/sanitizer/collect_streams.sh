#!/usr/bin/env bash
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# collect_streams.sh -- THE WORKDIR RULE, as one command: copy the service
# streams out of every workdir a retained capture left, then delete the
# workdirs.
#
# WHY. A retained sanitized run (capture_all.sh --retain, capture_lane.sh
# --retain, capture_scenario.sh --keep, a runner's --keep) leaves its workdir
# under tests/e2e/.runs, about 1.4 GB each: every service's staged binary copy
# rides along with the streams. PF_RUNS_KEEP=0, which the recipe requires,
# DISABLES the prune (tests/e2e/lib.sh, pf_lib_prune_runs: "0 disables the
# prune"), and even the default prune removes nothing younger than 60 minutes,
# nothing holding a KEEP file, never the newest 20, and runs only when a runner
# creates a workdir. So nothing ever removes them; a 24-lane sweep is 25 of
# them (a proof set can stop on ENOSPC with 78 left behind).
#
# WHAT IT DOES. For each <capture_dir>/<lane>/ (sorted): the workdirs are the
# path in <lane>/workdir.txt and every path on <lane>/lane.log's
# `workdir(s) retained:` line (pfe-mixed leaves a second one,
# <stamp>-pfe-mixed-defaults). The first goes to <out_dir>/<lane>/, any other
# to <out_dir>/<its name less the stamp>/. From each it copies *.err, *.out,
# summary.txt and document.log -- what classify.sh and a report read -- and
# ONLY THEN removes the workdir; a copy that fails keeps the workdir and says
# so. It removes nothing but a directory named <stamp>-<name> directly under a
# .../tests/e2e/.runs directory. One line per lane:
#   <lane> workdirs=<n> copied=<files> removed=<n> [kept=<path>...]
#
# Usage:
#   collect_streams.sh <capture_dir> <out_dir>
#
# The capture's own extraction (verdict_lines.txt, d7_*.txt, ...) stays where
# it is; <out_dir> may be the same directory as <capture_dir>'s parent but must
# not be <capture_dir> itself.
set -u

usage() {
  echo "usage: collect_streams.sh <capture_dir> <out_dir>" >&2
}

if [ "$#" -ne 2 ]; then usage; exit 2; fi
CAP="${1%/}"
OUT="${2%/}"
if [ ! -d "$CAP" ]; then echo "collect_streams.sh: no capture directory $CAP" >&2; exit 2; fi
if [ "$(cd "$CAP" && pwd)" = "$(mkdir -p "$OUT" && cd "$OUT" && pwd)" ]; then
  echo "collect_streams.sh: <out_dir> must not be <capture_dir>" >&2; exit 2
fi

# A workdir this script may remove: <...>/tests/e2e/.runs/<YYYYMMDDTHHMMSSZ>-<name>.
removable() {
  case "$1" in
    */tests/e2e/.runs/[0-9][0-9][0-9][0-9][0-9][0-9][0-9][0-9]T[0-9][0-9][0-9][0-9][0-9][0-9]Z-*) ;;
    *) return 1 ;;
  esac
  case "${1#*/tests/e2e/.runs/}" in */*) return 1 ;; esac
  return 0
}

RC=0
for LDIR in "$CAP"/*/; do
  LANE="$(basename "$LDIR")"
  WDS=()
  if [ -s "$LDIR/workdir.txt" ]; then
    WDS+=("$(head -1 "$LDIR/workdir.txt")")
  fi
  if [ -f "$LDIR/lane.log" ]; then
    for w in $(/usr/bin/grep -a -oE 'workdir\(s\) retained: .*' "$LDIR/lane.log" | tail -1 | sed -E 's/^workdir\(s\) retained: //'); do
      dup=0
      for seen in ${WDS[@]+"${WDS[@]}"}; do [ "$seen" = "$w" ] && dup=1; done
      [ "$dup" -eq 0 ] && WDS+=("$w")
    done
  fi
  n=0 copied=0 removed=0 kept=()
  for W in ${WDS[@]+"${WDS[@]}"}; do
    W="${W%/}"
    [ -d "$W" ] || continue
    n=$((n + 1))
    if [ "$n" -eq 1 ]; then
      DEST="$OUT/$LANE"
    else
      DEST="$OUT/$(basename "$W" | sed -E 's/^[0-9]{8}T[0-9]{6}Z-//')"
    fi
    mkdir -p "$DEST"
    ok=1
    for f in "$W"/*.err "$W"/*.out "$W"/summary.txt "$W"/document.log; do
      [ -f "$f" ] || continue
      if cp "$f" "$DEST/"; then copied=$((copied + 1)); else ok=0; fi
    done
    if [ "$ok" -eq 1 ] && removable "$W" && rm -rf -- "${W:?}"; then
      removed=$((removed + 1))
    else
      kept+=("$W"); RC=1
    fi
  done
  echo "$LANE workdirs=$n copied=$copied removed=$removed${kept[0]+ kept=${kept[*]}}"
done
exit "$RC"
