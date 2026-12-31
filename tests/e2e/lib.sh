#!/usr/bin/env bash
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# lib.sh -- helpers shared by the PlasticFog end-to-end harnesses.
#
# WHAT IS IN HERE, AND WHAT DELIBERATELY IS NOT.
#
# This file holds the PURE helpers: service-name lookups and the two log-polling
# waits. They have no global state, no side effects beyond reading a file, and
# identical bodies in every harness that needs them, so sharing them is free and
# a divergence between two copies would be a silent test defect.
#
# The STATEFUL machinery -- launch, teardown, staging -- is deliberately NOT
# shared, and that is a decision rather than an omission:
#
#   * run_scenario.sh brings the constellation up, runs ONE solve, and tears it
#     down; its teardown is entangled with three fault-injection watchers and
#     with the per-mode early-return paths.
#   * run_reuse.sh must keep the same services alive ACROSS two submissions and
#     must not tear anything down between them; its "launch" for the app half is
#     a launch-wait-reap cycle that run_scenario.sh has no concept of.
#
# Those two lifecycles are different shapes, not one shape with a flag, and
# forcing them into a common function would make both harder to read than the
# duplication it removed. run_scenario.sh keeps its own copies and sources this
# file only for the pure helpers.
#
# ONE EXCEPTION: pf_lib_prune_runs, the retention policy for
# tests/e2e/.runs, removes old workdirs. It is here because every runner that
# creates a workdir must apply the SAME rule, and a rule copied nine times is
# nine rules. Its guards are stated at the function.
#
# A SECOND: pf_lib_address_args writes ONE file, the run's own
# transport file inside the workdir it is given, for the runners' --advertise.
# Three runners take the option, and the form of the file and of the arguments
# that name it is a measured fact, stated once.
#
# A THIRD: THE CONFIGURATION KEYS, as a harness reads them. pf_lib_key answers
# a `pf.<group>.<name>` key the way the product's own reader does (pf_Config.h):
# the value PF_CONFIG names (inline `k=v;k=v`, or `@file`), else the key's
# default. The defaults below are the product's; the unit test pf_Config holds
# the two tables equal. pf_lib_rtps_ini writes the RTPS discovery file the
# product writes (pf_TransportRtps.h), byte for byte; the same test holds that.
#
# Sourced, never executed:
#
#   . "$(dirname "${BASH_SOURCE[0]}")/lib.sh"

# THE PRODUCT MARKS. PF_LIB_REGISTER_ACK_MARK and the three PF_MARK_... marks
# live in marks.sh, which is constants only, so an assert script that needs a
# mark and none of these helpers can source that file alone. Every runner that
# sources lib.sh keeps getting all four without an edit.
. "$(dirname "${BASH_SOURCE[0]}")/marks.sh"

# pf_lib_binary_for <service-dir-name> -- the executable that service runs.
#
# rmp2 is the NESTED lane's second RMP service, which hosts the mid. It
# runs the same binary from a directory staged from rmp/ with a different
# pf_Rmp_Service_Id.ini, so it is an alias here rather than a service of its
# own kind. See tests/e2e/run_nested.sh.
# A RUNNER REMOVES ONLY THE WORKDIR IT MADE FOR ITSELF. A workdir the caller named with --workdir is the caller's --
# it may hold the caller's own files -- and is kept: pf_lib_remove_workdir <workdir> <1 when the caller named it>.
pf_lib_remove_workdir() {
  if [ "${2:-0}" = 1 ]; then
    echo "workdir named by the caller (--workdir), not removed: $1"
  else
    rm -rf "${1:?}"
  fi
}

# pf_lib_install_binary <built binary> <run directory> -- copies a built binary into a run directory and compares the
# copy with the build's binary byte for byte before anything runs it. Returns 0 when the copy is identical; 1 when the
# copy could not be made; 3 when the copy differs from its source, which is the named failure binary_copy_mismatch
# (cmp's first differing byte in the message). PF_LIB_INSTALL_ERROR holds the message for the caller's fail line.
pf_lib_install_binary() {
  local src="$1" dir="$2" dst out
  dst="$dir/${src##*/}"
  PF_LIB_INSTALL_ERROR=""
  if ! cp -f -- "$src" "$dir/"; then
    PF_LIB_INSTALL_ERROR="could not install ${src##*/} into $dir"
    return 1
  fi
  if ! out="$(cmp -- "$src" "$dst" 2>&1)"; then
    PF_LIB_INSTALL_ERROR="binary_copy_mismatch: the copy $dst differs from the build's $src (${out:-unread})"
    return 3
  fi
  return 0
}

pf_lib_binary_for() {
  case "$1" in
    reg)  printf '%s' 'pf_RegService' ;;
    ovr)  printf '%s' 'pf_OvrService' ;;
    rmp|rmp2)  printf '%s' 'pf_RmpService' ;;
    sub1|sub2|sub3) printf '%s' 'pf_SubService' ;;
    app)  printf '%s' 'pf_App' ;;
  esac
}

# pf_lib_banner_for <service-dir-name> -- that service's startup banner.
#
# pf_App's banner does NOT contain the word "Service", so a single shared regex
# cannot stand in for this table.
pf_lib_banner_for() {
  case "$1" in
    reg)  printf '%s' '*  PlasticFog Register Service  *' ;;
    ovr)  printf '%s' '*  PlasticFog OverallProblem Service  *' ;;
    rmp|rmp2)  printf '%s' '*  PlasticFog RMP Service  *' ;;
    sub1|sub2|sub3) printf '%s' '*  PlasticFog Subprob Service  *' ;;
    app)  printf '%s' '*  PlasticFog App  *' ;;
  esac
}

# pf_lib_wait_for <file> <literal-string> <seconds> <label>
#
# Returns 0 as soon as the literal string appears, 1 on timeout. grep -a because
# the services' stdout can carry bytes that make grep treat the file as binary.
pf_lib_wait_for() {
  local file="$1" needle="$2" limit="$3" label="$4"
  local waited=0
  while [ "$waited" -lt $((limit * 10)) ]; do
    if [ -f "$file" ] && grep -aqF -- "$needle" "$file" 2>/dev/null; then
      return 0
    fi
    sleep 0.1
    waited=$((waited + 1))
  done
  echo "  timed out after ${limit}s waiting for: $label"
  return 1
}

# pf_lib_wait_for_count <file> <literal-string> <n> <seconds> <label>
#
# Waits until the literal string has appeared at least <n> times. This is what
# makes a log that ACCUMULATES across submissions usable as a gate: the second
# solve is "done" when the completion marker has appeared twice, not once.
#
# `grep -c` prints its count and exits 1 when the count is zero, so a `|| echo 0`
# fallback would append a second zero and break every numeric comparison below.
# Take the output as-is and normalise an empty result.
pf_lib_wait_for_count() {
  local file="$1" needle="$2" want="$3" limit="$4" label="$5"
  local waited=0 have=0
  while [ "$waited" -lt $((limit * 10)) ]; do
    have=$(grep -acF -- "$needle" "$file" 2>/dev/null)
    [ -n "$have" ] || have=0
    [ "$have" -ge "$want" ] && return 0
    sleep 0.1
    waited=$((waited + 1))
  done
  echo "  timed out after ${limit}s waiting for: $label (have $have, want $want)"
  return 1
}

# pf_lib_count_matches <file> <literal-string> -- occurrences, 0 when absent.
pf_lib_count_matches() {
  local have
  have=$(grep -acF -- "$2" "$1" 2>/dev/null)
  [ -n "$have" ] || have=0
  printf '%s' "$have"
}

# pf_lib_address_args <workdir> <address> -- THE ADDRESS OPTIONS.
#
# --advertise A on run_document.sh, run_scenario.sh and run_engines.sh: the
# address every process of a run advertises to its peers, for a constellation
# that spans hosts. Writes <workdir>/pf_transport.ini -- one
# TCP transport whose local_address is A, the port left to the system -- and
# prints, one per line, the arguments every service, app and pf_App line takes
# after its own and before its -DCPSInfoRepo: -DCPSConfigFile <that file> and
# -ORBListenEndpoints iiop://A: (the measured form: the app matched
# before publishing with builtin_data=1). NEVER -DCPSDefaultAddress: with it the
# built-in-topic transport advertised 0.0.0.0:0 and the app spent its whole
# pre-publish wait (measured). The InfoRepo takes no transport file.
# `$file` in the file is literal: OpenDDS's own name for the file's transports.
# Returns 1, printing nothing, when the file cannot be written.
pf_lib_address_args() {
  local workdir="$1" address="$2" file
  file="$workdir/pf_transport.ini"
  printf '%s\n' '[common]' 'DCPSGlobalTransportConfig=$file' '' \
    '[transport/pf_tcp]' 'transport_type=tcp' "local_address=$address:" > "$file" \
    || return 1
  printf '%s\n' -DCPSConfigFile "$file" -ORBListenEndpoints "iiop://$address:"
}

# pf_lib_prune_runs <runs_dir> <keep> -- THE RETENTION POLICY.
#
# Every runner leaves its workdir behind on a failure or a --keep, so every
# runner that creates a tests/e2e/.runs/<stamp>-<name> workdir calls this right
# AFTER creating its own, so its own is the newest and never a candidate.
#
# THE RULE. Candidates are the directories directly under <runs_dir> whose
# name matches ^[0-9]{8}T[0-9]{6}Z- . Sorted by name (the stamp), the newest
# <keep> are kept and the rest removed; the callers pass ${PF_RUNS_KEEP:-20}
# and 0 disables the prune. A candidate is NEVER removed when its mtime is
# younger than 60 minutes (an in-flight run from another window) or when it
# holds a file named KEEP (evidence pinned by hand).
#
# BELT AND BRACES. It refuses to act unless <runs_dir> ends in
# /tests/e2e/.runs, and the only argument rm -rf ever sees is
# <runs_dir>/<candidate>. It prints ONE line, `prune_runs: kept=K removed=N`,
# to STDERR and nothing to stdout: runners call it inside command
# substitutions, and their stdout is captured and compared.
pf_lib_prune_runs() {
  local runs_dir="${1:-}" keep="${2:-}"
  case "$keep" in
    ''|*[!0-9]*)
      echo "prune_runs: refused: keep '$keep' is not a non-negative integer; nothing removed" >&2
      return 1 ;;
  esac
  [ "$keep" -eq 0 ] && return 0
  runs_dir="${runs_dir%/}"
  case "$runs_dir" in
    */tests/e2e/.runs) ;;
    *)
      echo "prune_runs: refused: '$runs_dir' does not end in /tests/e2e/.runs; nothing removed" >&2
      return 1 ;;
  esac
  if [ ! -d "$runs_dir" ]; then
    echo "prune_runs: refused: '$runs_dir' is not a directory; nothing removed" >&2
    return 1
  fi

  local -a names=()
  local name
  while IFS= read -r name; do
    names+=("$name")
  done < <(find "$runs_dir" -mindepth 1 -maxdepth 1 -type d -printf '%f\n' 2>/dev/null \
             | LC_ALL=C /usr/bin/grep -E '^[0-9]{8}T[0-9]{6}Z-' | LC_ALL=C sort)

  local total=${#names[@]} first_kept=$(( ${#names[@]} - keep ))
  local now mtime i kept=0 removed=0
  now=$(date +%s)
  for ((i = 0; i < total; i++)); do
    name="${names[$i]}"
    if [ "$i" -ge "$first_kept" ] || [ -e "$runs_dir/$name/KEEP" ]; then
      kept=$((kept + 1)); continue
    fi
    mtime=$(stat -c %Y -- "$runs_dir/$name" 2>/dev/null) || mtime="$now"
    if [ $((now - mtime)) -lt 3600 ]; then
      kept=$((kept + 1)); continue
    fi
    if rm -rf -- "${runs_dir:?}/${name:?}"; then
      removed=$((removed + 1))
    else
      kept=$((kept + 1))
    fi
  done
  echo "prune_runs: kept=$kept removed=$removed" >&2
  return 0
}

#---------------------------------------------------------------------------
# THE CONFIGURATION KEYS (pf_Config.h's table, as a harness reads it).
#---------------------------------------------------------------------------

# pf_lib_key_default <key> -- the key's default; returns 1 for a key the product does not define.
pf_lib_key_default() {
  case "$1" in
    pf.transport.discovery)             printf '%s' 'rtps' ;;
    pf.transport.peers)                 printf '%s' '' ;;
    pf.transport.domain_gain)           printf '%s' '2' ;;
    pf.transport.resend_period_s)       printf '%s' '1' ;;
    pf.transport.data)                  printf '%s' 'tcp' ;;
    pf.gate.results_match_wait_s)       printf '%s' '60' ;;
    pf.hosting.pair_preflight_wait_s)   printf '%s' '15' ;;
    pf.hosting.pair_preflight_repair_s) printf '%s' '60' ;;
    pf.hosting.gather_chunk_bytes)      printf '%s' '2097152' ;;
    pf.hosting.model_wait_s)            printf '%s' '900' ;;
    pf.hosting.ready_timeout_s)         printf '%s' '1200' ;;
    pf.hosting.host_map)                printf '%s' '' ;;
    pf.hosting.module_match_wait_s)     printf '%s' '30' ;;
    pf.hosting.pair_repair)             printf '%s' 'on' ;;
    pf.hosting.pair_wait_s)             printf '%s' '30' ;;
    pf.hosting.match_gate_s)            printf '%s' '30' ;;
    pf.hosting.restart_dir)             printf '%s' '' ;;
    pf.hosting.pair_preflight_result)   printf '%s' '' ;;
    pf.contract.row_tol)                printf '%s' '1e-9' ;;
    pf.contract.stop_tol)               printf '%s' '1e-6' ;;
    pf.contract.window_bound_source)    printf '%s' 'gathered' ;;
    pf.contract.copies_are_relaxations) printf '%s' '0' ;;
    pf.contract.model_probe)            printf '%s' 'on' ;;
    pf.contract.model_probe_tol)        printf '%s' '1e-6' ;;
    pf.contract.model_probe_cap_s)      printf '%s' '0' ;;
    pf.oracle.placement)                printf '%s' 'all' ;;
    pf.oracle.dual_step)                printf '%s' 'on' ;;
    pf.oracle.confirm)                  printf '%s' 'recursive' ;;
    pf.oracle.confirm_wait_ms)          printf '%s' '5000' ;;
    pf.oracle.confirm_route)            printf '%s' 'auto' ;;
    pf.oracle.subtree_model)            printf '%s' 'gather' ;;
    pf.oracle.dump_dir)                 printf '%s' '' ;;
    pf.oracle.mid_full_point)           printf '%s' 'off' ;;
    pf.oracle.mid_warm)                 printf '%s' 'auto' ;;
    pf.oracle.mid_warm_topk)            printf '%s' '4' ;;
    pf.oracle.mid_compress)             printf '%s' 'auto' ;;
    pf.oracle.mid_budget)               printf '%s' 'auto' ;;
    pf.oracle.integer)                  printf '%s' 'mip_nodes' ;;
    pf.oracle.mip_s)                    printf '%s' '10' ;;
    pf.oracle.mip_gap)                  printf '%s' '0' ;;
    pf.oracle.mip_s_mid)                printf '%s' '0' ;;
    pf.oracle.mip_no_point)             printf '%s' 'warm' ;;
    pf.oracle.root_exact)               printf '%s' 'on' ;;
    pf.oracle.root_compress)            printf '%s' 'off' ;;
    pf.oracle.root_margin_s)            printf '%s' '0' ;;
    pf.oracle.root_budget_guard_s)      printf '%s' '60' ;;
    pf.oracle.root_round_budget)        printf '%s' '0' ;;
    pf.oracle.engine)                   printf '%s' 'auto' ;;
    pf.oracle.engine_exact)             printf '%s' 'auto' ;;
    pf.oracle.engine_exact_min_rows)    printf '%s' '50000' ;;
    pf.oracle.engine_gpu)               printf '%s' 'none' ;;
    pf.oracle.engine_gpu_min_rows)      printf '%s' '250000' ;;
    pf.oracle.engine_gpu_mip)           printf '%s' 'none' ;;
    pf.oracle.engine_tol)               printf '%s' '1e-9' ;;
    pf.oracle.engine_pcr)               printf '%s' 'on' ;;
    pf.oracle.engine_s)                 printf '%s' '0' ;;
    pf.oracle.point_contract)           printf '%s' '0' ;;
    pf.oracle.gpu_lock)                 printf '%s' '/tmp/pf_gpu.lock' ;;
    pf.oracle.dual_zero)                printf '%s' '1e-7' ;;
    pf.oracle.root_warm)                printf '%s' 'on' ;;
    *) return 1 ;;
  esac
}

# pf_lib_key_names -- every key, one per line, in the product's order.
pf_lib_key_names() {
  printf '%s\n' pf.transport.discovery pf.transport.peers pf.transport.domain_gain pf.transport.resend_period_s \
    pf.transport.data pf.gate.results_match_wait_s pf.hosting.pair_preflight_wait_s \
    pf.hosting.pair_preflight_repair_s pf.hosting.gather_chunk_bytes pf.hosting.model_wait_s \
    pf.hosting.ready_timeout_s pf.hosting.host_map pf.hosting.module_match_wait_s pf.hosting.pair_repair \
    pf.hosting.pair_wait_s pf.hosting.match_gate_s pf.hosting.restart_dir pf.hosting.pair_preflight_result \
    pf.contract.row_tol pf.contract.stop_tol pf.contract.window_bound_source pf.contract.copies_are_relaxations \
    pf.contract.model_probe pf.contract.model_probe_tol pf.contract.model_probe_cap_s \
    pf.oracle.placement pf.oracle.dual_step pf.oracle.confirm pf.oracle.confirm_wait_ms \
    pf.oracle.confirm_route pf.oracle.subtree_model pf.oracle.dump_dir pf.oracle.mid_full_point \
    pf.oracle.mid_warm pf.oracle.mid_warm_topk pf.oracle.mid_compress pf.oracle.mid_budget \
    pf.oracle.integer pf.oracle.mip_s pf.oracle.mip_gap pf.oracle.mip_s_mid \
    pf.oracle.mip_no_point pf.oracle.root_exact pf.oracle.root_compress pf.oracle.root_margin_s \
    pf.oracle.root_budget_guard_s pf.oracle.root_round_budget \
    pf.oracle.engine pf.oracle.engine_exact pf.oracle.engine_exact_min_rows pf.oracle.engine_gpu \
    pf.oracle.engine_gpu_min_rows pf.oracle.engine_gpu_mip pf.oracle.engine_tol pf.oracle.engine_pcr pf.oracle.engine_s \
    pf.oracle.point_contract pf.oracle.gpu_lock pf.oracle.dual_zero pf.oracle.root_warm
}

# pf_lib_config_items -- PF_CONFIG's `key=value` items, one per line: the file's lines for `@file`, else the
# inline list split at `;`. Comments (`#...`) and blank items are dropped. Prints nothing when PF_CONFIG is unset.
pf_lib_config_items() {
  local raw="${PF_CONFIG:-}"
  [ -n "$raw" ] || return 0
  if [ "${raw#@}" != "$raw" ]; then
    [ -r "${raw#@}" ] && cat -- "${raw#@}"
  else
    printf '%s\n' "$raw" | tr ';' '\n'
  fi | sed -e 's/#.*$//' -e 's/^[[:space:]]*//' -e 's/[[:space:]]*$//' | /usr/bin/grep -a '=' || true
}

# pf_lib_key_is_set <key> -- 0 when PF_CONFIG names the key.
pf_lib_key_is_set() {
  pf_lib_config_items | /usr/bin/grep -aq "^$(printf '%s' "$1" | sed 's/[.]/[.]/g')[[:space:]]*="
}

# pf_lib_read_host_maps <the product's map file, or empty> -- THE TWO HOST MAPS of a run that places services on another
# host, into the caller's PF_HM_* arrays (declared by the caller: PF_HM_ON, PF_HM_ADDR, PF_HM_PLACE, PF_HM_SSH,
# PF_HM_REPO, PF_HM_BUILD, PF_HM_ENV, PF_HM_ROOT, PF_HM_PIDS). The product's map (pf.hosting.host_map: `host <name>
# address=<A>`, `place <service|id:N> <host>`) says WHERE a service runs; the harness's (PF_E2E_HOST_MAP: `ssh <name>
# <prefix>`, `host <name> repo= build= env= root= pids=`) says how another host is reached. The maps belong to the runs
# that place a service on another host: a reach file in the environment with no placement for the run is IGNORED (one
# line says so, the variable is unset for the rest of the run); a placement on a host the reach does not name skips
# the run -- status 77, the reason in PF_HM_SKIP; a malformed line is refused, status 2.
pf_lib_read_host_maps() {
  local PF_HM_KEY_FILE="${1:-}" pf_hm_line pf_hm_kw pf_hm_h pf_hm_rest pf_hm_kv pf_hm_unreached=""
  PF_HM_SKIP=""
  if [ -n "${PF_E2E_HOST_MAP:-}" ] && [ -z "$PF_HM_KEY_FILE" ]; then
    echo "run_document.sh: PF_E2E_HOST_MAP ignored: this run places no service on another host (no pf.hosting.host_map)"
    unset PF_E2E_HOST_MAP
  fi
  if [ -n "$PF_HM_KEY_FILE" ]; then
    # THE PRODUCT'S HALF (pf.hosting.host_map): `host <name> address=<A>` and `place <service|id:N> <host>`.
    [ -r "$PF_HM_KEY_FILE" ] || { echo "run_document.sh: pf.hosting.host_map names no readable file: '$PF_HM_KEY_FILE'" >&2; return 2; }
    PF_HM_ON=1
    while IFS= read -r pf_hm_line; do
      read -r pf_hm_kw pf_hm_h pf_hm_rest <<< "$pf_hm_line"
      case "${pf_hm_kw:-}" in
        ''|'#'*) ;;
        host)
          [ -n "$pf_hm_h" ] || { echo "run_document.sh: pf.hosting.host_map: a host line names no host" >&2; return 2; }
          case "$pf_hm_rest" in
            address=?*) PF_HM_ADDR[$pf_hm_h]="${pf_hm_rest#address=}" ;;
            *) echo "run_document.sh: pf.hosting.host_map: host $pf_hm_h: a host line is 'host <name> address=<A>' (repo=, build=, env=, root= and pids= are the harness's, in PF_E2E_HOST_MAP), got '$pf_hm_rest'" >&2; return 2 ;;
          esac
          case "${PF_HM_ADDR[$pf_hm_h]}" in *[[:space:]]*) echo "run_document.sh: pf.hosting.host_map: host $pf_hm_h: a host line is 'host <name> address=<A>' and nothing more, got '$pf_hm_rest'" >&2; return 2 ;; esac ;;
        place) PF_HM_PLACE+=("$pf_hm_h $pf_hm_rest") ;;
        ssh)   echo "run_document.sh: pf.hosting.host_map: an ssh line is the harness's: it belongs in PF_E2E_HOST_MAP ('$pf_hm_line')" >&2; return 2 ;;
        *) echo "run_document.sh: pf.hosting.host_map: unknown line '$pf_hm_line'" >&2; return 2 ;;
      esac
    done < "$PF_HM_KEY_FILE"
    [ -n "${PF_HM_ADDR[local]:-}" ] || { echo "run_document.sh: pf.hosting.host_map names no 'host local address=<A>'" >&2; return 2; }
  fi
  if [ -n "${PF_E2E_HOST_MAP:-}" ]; then
    # THE HARNESS'S HALF (PF_E2E_HOST_MAP): `ssh <name> <prefix>` and `host <name> repo= build= env= root= pids=`.
    [ -r "$PF_E2E_HOST_MAP" ] || { echo "run_document.sh: PF_E2E_HOST_MAP names no readable file: '$PF_E2E_HOST_MAP'" >&2; return 2; }
    [ "$PF_HM_ON" = 1 ] || { echo "run_document.sh: PF_E2E_HOST_MAP says how another host is reached; WHERE a service runs is the key pf.hosting.host_map=<file> (host <name> address=<A>, place <service|id:N> <host>), which this run was not given" >&2; return 2; }
    while IFS= read -r pf_hm_line; do
      read -r pf_hm_kw pf_hm_h pf_hm_rest <<< "$pf_hm_line"
      case "${pf_hm_kw:-}" in
        ''|'#'*) ;;
        host)
          [ -n "$pf_hm_h" ] || { echo "run_document.sh: PF_E2E_HOST_MAP: a host line names no host" >&2; return 2; }
          for pf_hm_kv in $pf_hm_rest; do
            case "$pf_hm_kv" in
              repo=*)    PF_HM_REPO[$pf_hm_h]="${pf_hm_kv#repo=}" ;;
              build=*)   PF_HM_BUILD[$pf_hm_h]="${pf_hm_kv#build=}" ;;
              env=*)     PF_HM_ENV[$pf_hm_h]="${pf_hm_kv#env=}" ;;
              root=*)    PF_HM_ROOT[$pf_hm_h]="${pf_hm_kv#root=}" ;;
              pids=*)    PF_HM_PIDS[$pf_hm_h]="${pf_hm_kv#pids=}" ;;
              address=*) echo "run_document.sh: PF_E2E_HOST_MAP: host $pf_hm_h: a host's address is the product's: it belongs in the pf.hosting.host_map file" >&2; return 2 ;;
              *) echo "run_document.sh: PF_E2E_HOST_MAP: host $pf_hm_h: unknown key '$pf_hm_kv'" >&2; return 2 ;;
            esac
          done ;;
        ssh)   PF_HM_SSH[$pf_hm_h]="$pf_hm_rest" ;;
        place) echo "run_document.sh: PF_E2E_HOST_MAP: a place line is the product's: it belongs in the pf.hosting.host_map file ('$pf_hm_line')" >&2; return 2 ;;
        *) echo "run_document.sh: PF_E2E_HOST_MAP: unknown line '$pf_hm_line'" >&2; return 2 ;;
      esac
    done < "$PF_E2E_HOST_MAP"
  fi
  # every host a service is placed on: defined by the placement (its address), and reached by the reach file (its ssh
  # line, repo=, build= and root=); a host the reach file names and nothing is placed on is not this run's concern
  for pf_hm_line in "${PF_HM_PLACE[@]+"${PF_HM_PLACE[@]}"}"; do
    read -r pf_hm_kw pf_hm_h pf_hm_rest <<< "$pf_hm_line"
    [ "$pf_hm_h" = local ] && continue
    [ -n "${PF_HM_ADDR[$pf_hm_h]:-}" ] || { echo "run_document.sh: pf.hosting.host_map places '$pf_hm_kw' on '$pf_hm_h', which the map does not define (host $pf_hm_h address=<A>)" >&2; return 2; }
    if [ -n "${PF_HM_SSH[$pf_hm_h]:-}" ] && [ -n "${PF_HM_REPO[$pf_hm_h]:-}" ] && [ -n "${PF_HM_BUILD[$pf_hm_h]:-}" ] \
       && [ -n "${PF_HM_ROOT[$pf_hm_h]:-}" ]; then
      continue
    fi
    case " $pf_hm_unreached " in *" $pf_hm_h "*) ;; *) pf_hm_unreached="${pf_hm_unreached:+$pf_hm_unreached }$pf_hm_h" ;; esac
  done
  if [ -n "$pf_hm_unreached" ]; then
    PF_HM_SKIP="the host map places services on $pf_hm_unreached, which PF_E2E_HOST_MAP does not say how to reach (an 'ssh <host> <prefix>' line and the host's repo=, build= and root=)"
    return 77
  fi
  return 0
}

# pf_lib_key <key> -- the key's value: PF_CONFIG's (the last one named) else the default.
pf_lib_key() {
  local key="$1" value
  value="$(pf_lib_config_items | sed -n "s/^$(printf '%s' "$key" | sed 's/[.]/[.]/g')[[:space:]]*=[[:space:]]*//p" | tail -1)"
  if pf_lib_key_is_set "$key"; then printf '%s' "$value"; else pf_lib_key_default "$key"; fi
}

# pf_lib_discovery_for <inforepo port named: 0|1> -- THE DISCOVERY FORM a harness is to use (pf_Config.h,
# pf_DiscoveryFor): the key pf.transport.discovery when PF_CONFIG names it; else `repository` when the caller named
# an InfoRepo port on the harness's own command line (a port named IS the repository form); else the default, rtps.
pf_lib_discovery_for() {
  if pf_lib_key_is_set pf.transport.discovery; then pf_lib_key pf.transport.discovery
  elif [ "${1:-0}" = 1 ]; then printf '%s' repository
  else pf_lib_key_default pf.transport.discovery; fi
}

# pf_lib_retired_rows -- pf_Config.h's retired-names table, read between its fence lines: one `NAME|REPLACED BY`
# line a row. The harness reads the product's own table, never a copy.
pf_lib_retired_rows() {
  sed -n '/RETIRED NAMES BEGIN/,/RETIRED NAMES END/s/^ *{"\([A-Za-z0-9_]*\)", "\([^"]*\)".*/\1|\2/p' \
    "$(dirname "${BASH_SOURCE[0]}")/../../pf_Config.h"
}

# pf_lib_retired_warn <summary file> -- one line for each retired variable this shell's environment still carries: it
# is refused, not read; the line names what replaced it, in the table's own words.
pf_lib_retired_warn() {
  local out="${1:-/dev/null}" v r
  while IFS='|' read -r v r; do
    [ -n "$v" ] && [ -n "${!v+set}" ] || continue
    echo "PF_CONFIG refused retired=$v replaced_by=\"$r\"" | tee -a "$out"
  done < <(pf_lib_retired_rows)
}

#---------------------------------------------------------------------------
# THE RTPS DISCOVERY FILE (pf_TransportRtps.h, byte for byte).
#---------------------------------------------------------------------------

# pf_lib_peer_addrs <peers file> <domain> <domain gain> -- the SpdpSendAddrs value: for each `<address>
# <participants>` line of the file, that host's first (participants + 12) SPDP unicast ports,
# 7400 + DG x domain + 10 + 2 x k.
pf_lib_peer_addrs() {
  sed -e 's/#.*$//' "$1" | awk -v d="$2" -v g="$3" 'NF >= 2 {
      n = $2 + 12
      for (k = 0; k < n; k++) printf "%s%s:%d", (c++ ? "," : ""), $1, 7400 + g * d + 10 + 2 * k
    }'
}

# pf_lib_rtps_ini <file> <domain> <domain gain> <resend period s> [<this host's address> <peers file> [<debug level>]]
#
# Writes the RTPS discovery configuration a process is started with under pf.transport.discovery=rtps. With no
# address: the MULTICAST form (one host). With an address and a peers file: the UNICAST-PEERS form for that host --
# every endpoint pinned to the address, the SPDP port by the RTPS formula, every host's ports named. Returns 1,
# saying why on stderr, when the peers line would be cut by the configuration reader (4,095 characters).
pf_lib_rtps_ini() {
  local file="$1" domain="$2" gain="$3" resend="$4" addr="${5:-}" peers_file="${6:-}" debug="${7:-0}" peers=""
  if [ -n "$addr" ]; then
    peers="$(pf_lib_peer_addrs "$peers_file" "$domain" "$gain")"
    if [ $(( ${#peers} + 14 )) -gt 4095 ]; then
      echo "pf_lib_rtps_ini: the peers make a configuration line of $(( ${#peers} + 14 )) characters; a line is cut at 4095 when it is read" >&2
      return 1
    fi
  fi
  {
    printf '%s\n' '[common]' 'DCPSDefaultDiscovery=pf_rtps'
    [ "${debug:-0}" -gt 0 ] && printf 'DCPSDebugLevel=%s\n' "$debug"
    [ -n "$addr" ] && printf '%s\n' 'DCPSGlobalTransportConfig=$file'
    printf '\n%s\n' '[rtps_discovery/pf_rtps]'
    printf 'DG=%s\nPG=2\nResendPeriod=%s\n' "$gain" "$resend"
    if [ -n "$addr" ]; then
      printf 'SpdpPortMode=probe\nSpdpLocalAddress=%s\nSedpLocalAddress=%s:\nSpdpSendAddrs=%s\n' "$addr" "$addr" "$peers"
      printf '\n[transport/pf_tcp]\ntransport_type=tcp\nlocal_address=%s:\n' "$addr"
    fi
  } > "$file"
}

# pf_lib_asserter_reached_verdict <assert.raw> <status> -- true when an asserter REACHED its verdict: it printed its
# ASSERT line, its status is 0 or 1, and a status of 1 stands beside a FAIL line it named. A usage exit or an
# exception checked nothing; a mode that sets some of an asserter's checks aside has nothing of such a run to read.
pf_lib_asserter_reached_verdict() {
  /usr/bin/grep -qE '^ASSERT (PASS|FAIL)' "$1" 2>/dev/null || return 1
  case "$2" in
    0) return 0 ;;
    1) /usr/bin/grep -qE '^FAIL' "$1" 2>/dev/null ;;
    *) return 1 ;;
  esac
}

# pf_lib_monolith_skip_ok <agree.raw> <status> -- true when a monolith helper that gave NO value skipped for a reason
# that says nothing about the run: it found no tool (its own SKIP lines, status 0, no FAIL line), or the dry run it
# assembles from refused the document (pf_App's exit 4: a refused document has no monolith). Any other end without a
# value is the helper's failure.
pf_lib_monolith_skip_ok() {
  if [ "$2" = 0 ] && /usr/bin/grep -q '^SKIP' "$1" 2>/dev/null && ! /usr/bin/grep -q '^FAIL' "$1" 2>/dev/null; then
    return 0
  fi
  /usr/bin/grep -qE '^FAIL .*pf_App --monolith exited 4:' "$1" 2>/dev/null
}
