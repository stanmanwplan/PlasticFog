#!/bin/bash
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
# the run's PROPORTIONAL memory, in KB: the same set of processes as memsum.sh (the run's process group and every PlasticFog
# executable by comm), each one's Pss from /proc/<pid>/smaps_rollup, which charges a shared page once across its sharers.
PGID="${1:-0}"
[ "$PGID" -gt 1 ] 2>/dev/null || PGID=-1
NAMES=' pf_App pf_RmpService pf_SubService pf_RegService pf_OvrService pf_Register pf_OverallProblem DCPSInfoRepo pf_cli pf_Conductor pf_ResourceService '
{ ps -eo pid=,pgid= | awk -v g="$PGID" '$2==g{print $1}'
  for d in /proc/[0-9]*; do
    c=$(cat "$d/comm" 2>/dev/null) || continue
    case "$NAMES" in *" $c "*) echo "${d#/proc/}" ;; esac
  done
} | sort -un | while read -r p; do
    awk '$1=="Pss:"{print $2; exit}' "/proc/$p/smaps_rollup" 2>/dev/null
  done | awk '{s+=$1} END{print s+0}'
