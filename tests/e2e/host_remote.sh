#!/usr/bin/env bash
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# host_remote.sh -- THE REMOTE HALF OF PF_E2E_HOST_MAP.
#
# run_document.sh, given PF_E2E_HOST_MAP=<file>, places a service the map names
# on a second host. Everything that happens ON that host happens through this
# script, run there from that host's own clone (the two hosts run one commit),
# over the map's ssh command. It stages, starts, waits for a banner, restarts
# and stops services of ONE run directory, and hands their streams back. It
# never touches a process it did not start: every signal goes to a pid read
# from the run directory's own `pids` file.
#
#   host_remote.sh stage   <rundir> <repo> <build> <domain> <pidsfile> <label>     (the bundle on stdin)
#   host_remote.sh start   <rundir> <envscript> <name> <bin> [ENV=VAL ...] -- <args...>
#   host_remote.sh banner  <rundir> <name> <seconds> <banner text...>
#   host_remote.sh restart <rundir> <envscript> <name> <bin> -- <args...>
#   host_remote.sh stop    <rundir>
#   host_remote.sh streams <rundir>                                          (a tar of the streams and the records on stdout)
#   host_remote.sh nic     <interface address>                               (rx and tx bytes of the NIC that holds it)
#   host_remote.sh sockets                                                   (this host's PlasticFog sockets: PF_E2E_PAIR_PREFLIGHT)
#
# THE BUNDLE `stage` reads (one line protocol, so that one ssh command stages a
# whole host):
#   FILE <relative name>        the lines up to END_FILE are written to <rundir>/<name>
#   END_FILE
#   SERVICE <name> <template> <bin> <ini> <service id>
#                               <repo>/<template> copied to <rundir>/<name>, <build>/<bin> installed, the domain and the
#                               service id written, as run_document.sh stages a local service
# A run directory that already exists is moved aside (<rundir>.prev<N>): a
# run's records are never deleted here.
#
# THE RECORDS, all under <rundir>: <name>.out, <name>.err, stdin/<name>.fifo,
# pids ("<name> <pid>", the last line for a name is the live one), launch.log;
# and one line per started and stopped process in <pidsfile>, the host's own
# pid ledger (pid, time, purpose), when one is named.

set -u
VERB="${1:-}"; shift || true
say() { echo "$(date -u +%Y-%m-%dT%H:%M:%S.%3NZ) $*"; }

case "$VERB" in
stage)
  RUN="$1"; REPO="$2"; BUILD="$3"; DOMAIN="$4"; PIDSFILE="$5"; LABEL="$6"
  [ "$PIDSFILE" = "-" ] && PIDSFILE=""
  case "$RUN" in /*) ;; *) echo "host_remote.sh: the run directory must be absolute" >&2; exit 2 ;; esac
  if [ -e "$RUN" ]; then
    n=1; while [ -e "$RUN.prev$n" ]; do n=$((n + 1)); done
    mv "$RUN" "$RUN.prev$n" || { echo "host_remote.sh: could not move the old $RUN aside" >&2; exit 2; }
  fi
  mkdir -p "$RUN/stdin" || { echo "host_remote.sh: could not create $RUN" >&2; exit 2; }
  : > "$RUN/pids"; : > "$RUN/launch.log"
  printf '%s\n' "$PIDSFILE" > "$RUN/pidsfile"; printf '%s\n' "$LABEL" > "$RUN/label"
  n=0; cur=""
  while IFS= read -r line; do
    if [ -n "$cur" ]; then
      if [ "$line" = "END_FILE" ]; then cur=""; else printf '%s\n' "$line" >> "$RUN/$cur"; fi
      continue
    fi
    case "$line" in
      "FILE "*)
        cur="${line#FILE }"
        case "$cur" in /*|*..*) echo "host_remote.sh: the bundle names a file outside the run directory: '$cur'" >&2; exit 2 ;; esac
        mkdir -p "$(dirname "$RUN/$cur")" && : > "$RUN/$cur" ;;
      "SERVICE "*)
        set -- $line
        name="$2"; template="$3"; bin="$4"; ini="$5"; sid="$6"
        [ -d "$REPO/$template" ] || { echo "host_remote.sh: no tracked directory $REPO/$template to stage $name from" >&2; exit 2; }
        cp -a "$REPO/$template" "$RUN/$name" || { echo "host_remote.sh: could not stage $name" >&2; exit 2; }
        cp -f "$BUILD/$bin" "$RUN/$name/" || { echo "host_remote.sh: could not install $BUILD/$bin into $name" >&2; exit 2; }
        # the copy is compared with the build's binary before anything runs it: a copy that differs is the named
        # failure binary_copy_mismatch
        out="$(cmp -- "$BUILD/$bin" "$RUN/$name/$bin" 2>&1)" \
          || { echo "host_remote.sh: binary_copy_mismatch: the copy $RUN/$name/$bin differs from the build's $BUILD/$bin (${out:-unread})" >&2; exit 2; }
        printf '%s\n' "$DOMAIN" > "$RUN/$name/pf_Domain_Id.ini"
        printf '%s\n' "$sid" > "$RUN/$name/$ini"
        n=$((n + 1)) ;;
      "") ;;
      *) echo "host_remote.sh: a bundle line this script does not know: '$line'" >&2; exit 2 ;;
    esac
  done
  say "STAGED host=$(hostname) run=$RUN services=$n build=$BUILD stamp=$("$BUILD/pf_SubService" --version 2>/dev/null | head -1)" | tee -a "$RUN/launch.log"
  ;;

start|restart)
  RUN="$1"; ENVSCRIPT="$2"; NAME="$3"; BIN="$4"; shift 4
  EXTRA=()
  while [ $# -gt 0 ] && [ "$1" != "--" ]; do EXTRA+=("$1"); shift; done
  [ "${1:-}" = "--" ] && shift
  [ -d "$RUN/$NAME" ] || { echo "host_remote.sh: $RUN/$NAME is not staged" >&2; exit 2; }
  PIDSFILE="$(cat "$RUN/pidsfile" 2>/dev/null)"; LABEL="$(cat "$RUN/label" 2>/dev/null)"
  MODE=">"
  if [ "$VERB" = restart ]; then
    # run_document.sh's restart watcher (pf.hosting.pair_repair), for a service of this host: the old process stopped (TERM, KILL after
    # 5 s), 3 s left for its masters to see the unmatch, then the same line again, appending to its own streams.
    old="$(awk -v n="$NAME" '$1==n{p=$2} END{print p}' "$RUN/pids")"
    if [ -n "$old" ]; then
      kill -TERM "$old" 2>/dev/null
      w=0; while kill -0 "$old" 2>/dev/null && [ "$w" -lt 50 ]; do sleep 0.1; w=$((w + 1)); done
      kill -0 "$old" 2>/dev/null && kill -KILL "$old" 2>/dev/null
      [ -n "$PIDSFILE" ] && printf '%s\t%s\t%s\n' "$old" "$(date -u +%FT%TZ)" "STOPPED by pid (restart, host_remote.sh): $NAME label=$LABEL" >> "$PIDSFILE"
    fi
    sleep 3
    printf '=== M-27 A2 RESTART %s (host_remote.sh on %s): old pid %s stopped; relaunching ===\n' "$(date -u +%FT%T.%3NZ)" "$(hostname)" "$old" >> "$RUN/$NAME.out"
    MODE=">>"
  fi
  FIFO="$RUN/stdin/$NAME.fifo"
  [ "$VERB" = restart ] && FIFO="$RUN/stdin/$NAME.r27.fifo"
  rm -f "$FIFO"; mkfifo "$FIFO" || { echo "host_remote.sh: could not create the fifo for $NAME" >&2; exit 2; }
  # The service's own environment: this host's environment script (its libraries), then the run's PF_* settings as the
  # harness's shell held them, then this line's own assignments. stdin is the fifo opened read-write, so `cin` never sees
  # EOF (run_document.sh's launch(), for the same reason); a new session, so nothing of the ssh session reaches it.
  (
    # shellcheck disable=SC1090
    [ -n "$ENVSCRIPT" ] && [ -r "$ENVSCRIPT" ] && . "$ENVSCRIPT"
    # shellcheck disable=SC1091
    [ -r "$RUN/pf_env.sh" ] && . "$RUN/pf_env.sh"
    for kv in "${EXTRA[@]+"${EXTRA[@]}"}"; do export "${kv?}"; done
    cd "$RUN/$NAME" || exit 2
    if [ "$MODE" = ">>" ]; then
      exec setsid stdbuf -oL -eL "./$BIN" "$@" <> "$FIFO" >> "$RUN/$NAME.out" 2>> "$RUN/$NAME.err"
    else
      exec setsid stdbuf -oL -eL "./$BIN" "$@" <> "$FIFO" > "$RUN/$NAME.out" 2> "$RUN/$NAME.err"
    fi
  ) &
  pid=$!
  # the pid is the service's own once the two execs are done: wait for its name, at most 2 s
  w=0; comm=""
  while [ "$w" -lt 100 ]; do
    comm="$(cat "/proc/$pid/comm" 2>/dev/null)"
    [ "$comm" = "${BIN:0:15}" ] && break
    kill -0 "$pid" 2>/dev/null || break
    sleep 0.02; w=$((w + 1))
  done
  echo "$NAME $pid" >> "$RUN/pids"
  say "$VERB $NAME ($BIN) pid=$pid comm=$comm args=$*" >> "$RUN/launch.log"
  [ -n "$PIDSFILE" ] && printf '%s\t%s\t%s\n' "$pid" "$(date -u +%FT%TZ)" "pgid=$pid host=$(hostname) $NAME ($BIN) label=$LABEL run=$RUN ($VERB by host_remote.sh)" >> "$PIDSFILE"
  echo "STARTED $NAME $pid $(date +%s%3N)"
  ;;

banner)
  RUN="$1"; NAME="$2"; LIMIT="$3"; shift 3; NEEDLE="$*"
  w=0
  while [ "$w" -lt $((LIMIT * 10)) ]; do
    if [ -f "$RUN/$NAME.out" ] && grep -aqF -- "$NEEDLE" "$RUN/$NAME.out" 2>/dev/null; then echo "BANNER $NAME"; exit 0; fi
    sleep 0.1; w=$((w + 1))
  done
  echo "  timed out after ${LIMIT}s waiting for: $NAME startup banner on $(hostname)"
  exit 1
  ;;

stop)
  RUN="$1"
  [ -s "$RUN/pids" ] || { echo "STOPPED 0"; exit 0; }
  PIDSFILE="$(cat "$RUN/pidsfile" 2>/dev/null)"; LABEL="$(cat "$RUN/label" 2>/dev/null)"
  # the pid of each name is its LAST line; only those still alive are this call's (a second stop finds none)
  LIVE="$(awk '{p[$1]=$2} END{for (n in p) print n, p[n]}' "$RUN/pids" | while read -r name pid; do kill -0 "$pid" 2>/dev/null && echo "$name $pid"; done)"
  [ -n "$LIVE" ] || { echo "STOPPED 0 (none alive)"; exit 0; }
  n=0; forced=0
  while read -r name pid; do [ -n "$pid" ] && kill -TERM "$pid" 2>/dev/null && n=$((n + 1)); done <<< "$LIVE"
  # a service blocked in `cin >>` resumes only on a real token (run_document.sh's teardown)
  for f in "$RUN"/stdin/*.fifo; do
    [ -p "$f" ] || continue
    exec 3<>"$f" && { printf '1\n' >&3; exec 3>&-; }
  done
  w=0
  while [ "$w" -lt 100 ]; do
    alive=0
    while read -r name pid; do [ -n "$pid" ] && kill -0 "$pid" 2>/dev/null && alive=1; done <<< "$LIVE"
    [ "$alive" = 0 ] && break
    sleep 0.1; w=$((w + 1))
  done
  while read -r name pid; do
    [ -n "$pid" ] || continue
    if kill -0 "$pid" 2>/dev/null; then
      echo "  SIGKILL required: $name (pid $pid) on $(hostname)"
      kill -KILL "$pid" 2>/dev/null; forced=$((forced + 1))
    fi
    [ -n "$PIDSFILE" ] && printf '%s\t%s\t%s\n' "$pid" "$(date -u +%FT%TZ)" "STOPPED by pid (host_remote.sh stop): $name label=$LABEL" >> "$PIDSFILE"
  done <<< "$LIVE"
  say "stop: TERM sent to $n, KILL to $forced" >> "$RUN/launch.log"
  echo "STOPPED $n forced=$forced"
  ;;

streams)
  RUN="$1"
  cd "$RUN" || exit 2
  cp -f pids remote_pids.txt 2>/dev/null; cp -f launch.log remote_launch.log 2>/dev/null
  # shellcheck disable=SC2046
  tar -cf - $(ls -- *.out *.err remote_pids.txt remote_launch.log 2>/dev/null)
  ;;

sockets)
  # this host's PlasticFog sockets as `ss -Htanp` prints them (pair_preflight.py reads the listeners and the connections)
  ss -Htanp 2>/dev/null | grep -a 'users:(("pf_'
  ;;

nic)
  ADDR="$1"
  dev="$(ip -4 -o addr show 2>/dev/null | awk -v a="$ADDR" '{split($4, b, "/"); if (b[1] == a) {print $2; exit}}')"
  [ -n "$dev" ] || { echo "NIC none 0 0"; exit 0; }
  echo "NIC $dev $(cat "/sys/class/net/$dev/statistics/rx_bytes") $(cat "/sys/class/net/$dev/statistics/tx_bytes") $(date +%s%3N)"
  ;;

*)
  sed -n '8,45p' "${BASH_SOURCE[0]}" >&2
  exit 2
  ;;
esac
