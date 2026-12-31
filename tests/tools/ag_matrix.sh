#!/usr/bin/env bash
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# ag_matrix.sh -- the CPU matrix driver: it runs every line of lanes.txt.
#
# Its normalizer rules are docs/design/ag_campaign_schema.md s2.1's eight and
# s2.2's ninth (`gaps [<GAPS>]`). It is in the tree because a stability claim
# rests on it, and a driver a stability claim rests on should not live only in
# /tmp.
#
# IT NEEDS TWO SIBLING FILES, both tracked beside it and read from this
# script's own directory: norm.sed (the nine normalizer rules) and lanes.txt
# (the lane invocations).
#
# Usage: ag_matrix.sh <outdir> [laneFilter]
set -u
S="$(cd "$(dirname "$0")" && pwd)"
OUT="$1"; FILTER="${2:-}"
mkdir -p "$OUT"
cd "$S/../.."

envproof() {
  for v in PF_PRICING_FORCE_UNPROVEN PF_PRICING_FORCE_FALSE_EMPTY \
           PF_PRICING_FORCE_RIDER_STALL PF_E2E_CUOPT PF_CUOPT_LIB \
           LD_PRELOAD PF_ZIMPL_DUMP_DIR; do
    if [ -z "${!v+x}" ]; then echo "$v=[<UNSET>]"; else echo "$v=[${!v}]"; fi
  done
}
envproof > "$OUT/ENV_PROOF.txt"

: > "$OUT/TABLE.txt"
while IFS='|' read -r id inv; do
  [ -z "$id" ] && continue
  if [ -n "$FILTER" ] && [ "$id" != "$FILTER" ]; then continue; fi
  pre=""
  case "$inv" in
    ZIMPLCLI\ *) pre="PF_ZIMPL_BACKEND=cli"; inv="${inv#ZIMPLCLI }" ;;
  esac
  t0=$(date +%s)
  if [ -n "$pre" ]; then
    env PF_ZIMPL_BACKEND=cli $inv --domain 260 --inforepo-port 12360 > "$OUT/$id.raw" 2>&1
  else
    $inv --domain 260 --inforepo-port 12360 > "$OUT/$id.raw" 2>&1
  fi
  rc=$?
  t1=$(date +%s)
  /usr/bin/grep -E '^[[:space:]]*(PASS|FAIL|INFO|WARN|ASSERT|RESULT|SKIP|ok|checks=)' "$OUT/$id.raw" \
    | sed -E -f "$S/norm.sed" > "$OUT/$id.norm"
  lines=$(wc -l < "$OUT/$id.norm")
  sha=$(sha256sum "$OUT/$id.norm" | cut -c1-16)
  printf '%s %s %s %s %s\n' "$id" "$lines" "$sha" "$rc" "$((t1-t0))" >> "$OUT/TABLE.txt"
  printf '%-3s lines=%-4s sha16=%s rc=%s %ss\n' "$id" "$lines" "$sha" "$rc" "$((t1-t0))"
done < "$S/lanes.txt"

envproof > "$OUT/ENV_PROOF_END.txt"
