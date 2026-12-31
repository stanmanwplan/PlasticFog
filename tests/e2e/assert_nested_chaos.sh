#!/usr/bin/env bash
#
# assert_nested_chaos.sh -- the knob's half of the verdict of
# `run_nested.sh --pause-when before-submit ... --chaos SERVICE=<spec>`
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# WHAT IT CLAIMS, on top of the lane's own verdict (which run_nested.sh runs
# first, unchanged):
#
#   1. every fault the spec names FIRED on the named service's stream --
#      `chaos=<fault> applied` in <service>.err; a knob that silently did
#      nothing would make every other line here meaningless;
#   2. the service refused nothing (no `chaos.invalid_spec:` line);
#   3. the service did not crash: no sanitizer report and no fatal-signal
#      line on its streams. Under hold_callback_ms the RMP's child-status hook
#      holds the copy it loaded from the pf_Shared slot while main may retire
#      the module it came from, so that copy must not point into the module;
#   4. the service left on its own at teardown (no `SIGKILL required` for it):
#      a held callback must not wedge the shutdown that releases the modules.
#
# When the spec names delay_module_adoption_ms:
#
#   5. the service still adopted after the delay: its stream carries a
#      `module_adopted_published` record after each applied line;
#   6. its parent waited: a state.children_ready record on an RMP stream,
#      the wait's length printed as a NOTE (a measurement, not a check);
#   7. no transport.stale_reply on any service stream -- no reply discarded.
#
# When the spec names client_depart_after_campaign (the
# service is app1 or app2, a pf_App):
#
#   8. the application departed in order: its stream carries the
#      state.client_departed record `phase=departure; order=orderly`
#      (pf_Participant::departOrderly()), written after the fault fired.
#
# Usage: assert_nested_chaos.sh <workdir> <service> <spec>
# Exit status: 0 every check held, 1 otherwise.

set -uo pipefail

WORKDIR="${1:-}"
SERVICE="${2:-}"
SPEC="${3:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_nested_chaos.sh: workdir missing" >&2; exit 1; }
[ -n "$SERVICE" ] && [ -n "$SPEC" ] || { echo "usage: assert_nested_chaos.sh <workdir> <service> <spec>" >&2; exit 1; }

PASS=0
FAIL=0
ok()  { echo "PASS  $*"; PASS=$((PASS + 1)); }
bad() { echo "FAIL  $*"; FAIL=$((FAIL + 1)); }
count() { local n; n=$(/usr/bin/grep -a -c -E -- "$2" "$1" 2>/dev/null); echo "${n:-0}"; }

ERR="$WORKDIR/$SERVICE.err"
OUT="$WORKDIR/$SERVICE.out"

echo "---- nested chaos assertions ($SERVICE=$SPEC) ----"

# 1. Every named fault fired.
IFS=',' read -r -a TOKENS <<< "$SPEC"
for token in "${TOKENS[@]}"; do
  fault="${token%%:*}"
  n=$(count "$ERR" "^chaos=${fault} applied arg=")
  if [ "$n" -gt 0 ]; then
    ok "chaos: $SERVICE applied $fault ($n line(s): $(/usr/bin/grep -a -m1 -E "^chaos=${fault} applied" "$ERR"))"
  else
    bad "chaos: $SERVICE never applied $fault (no 'chaos=${fault} applied' in $SERVICE.err)"
  fi
done

# 2. Nothing refused.
n=$(count "$ERR" '^chaos\.invalid_spec:')
[ "$n" -eq 0 ] && ok "chaos: $SERVICE refused nothing" || bad "chaos: $SERVICE refused the spec ($n chaos.invalid_spec line(s))"

# 3. No crash on the service's streams.
CRASH='ERROR: AddressSanitizer|WARNING: ThreadSanitizer|Segmentation fault|SIGSEGV|terminate called|Aborted \(core dumped\)'
n=$(( $(count "$ERR" "$CRASH") + $(count "$OUT" "$CRASH") ))
[ "$n" -eq 0 ] && ok "crash: no sanitizer report or fatal signal on $SERVICE's streams" \
  || bad "crash: $n crash marker(s) on $SERVICE's streams"

# 4. Left on its own at teardown.
n=$(count "$WORKDIR/summary.txt" "SIGKILL required: ${SERVICE} ")
[ "$n" -eq 0 ] && ok "teardown: $SERVICE left on SIGTERM" || bad "teardown: $SERVICE had to be SIGKILLed"
# ... and ended as a service asked to stop ends. A process can leave without a word on its streams: its exit
# status is the harness's record (`exit status <n>: <service>` for every status but 0, under PF_E2E_EXIT).
st=$(/usr/bin/grep -a -m1 -E "^  exit status [0-9]+: ${SERVICE} " "$WORKDIR/summary.txt" 2>/dev/null | sed -E 's/^  exit status ([0-9]+):.*/\1/')
if ! /usr/bin/grep -aq '^PF_E2E_EXIT ' "$WORKDIR/summary.txt" 2>/dev/null; then
  bad "teardown: the harness recorded no exit statuses (no PF_E2E_EXIT line): how $SERVICE ended is not known"
elif [ -n "$st" ]; then
  bad "teardown: $SERVICE ended with exit status $st"
else
  ok "teardown: $SERVICE ended with exit status 0"
fi

# 5-7. The adoption delay's own claims.
case ",$SPEC" in
  *,delay_module_adoption_ms:*)
    # A delayed module of a campaign the parent already ENDED
    # is retired at adoption (campaign.abandoned reason=late_adoption) rather
    # than adopted; that closes its delay as well. The ok line is unchanged
    # when nothing is retired.
    order=$(/usr/bin/grep -a -E -o '^chaos=delay_module_adoption_ms applied|outcome=module_adopted_published|reason=late_adoption' "$ERR" 2>/dev/null \
      | awk '/^chaos=/ {pending++} /module_adopted_published/ {if (pending > 0) {pending--; after++}} /late_adoption/ {if (pending > 0) {pending--; after++; retired++}} END {print after + 0, pending + 0, retired + 0}')
    after="${order%% *}"; rest="${order#* }"; left="${rest%% *}"; retired="${rest#* }"
    applied=$(count "$ERR" "^chaos=delay_module_adoption_ms applied arg=")
    if [ "$applied" -gt 0 ] && [ "$after" -eq "$applied" ] && [ "$left" -eq 0 ] && [ "$retired" -eq 0 ]; then
      ok "adoption: $SERVICE published module_adopted after each of its $applied delay(s)"
    elif [ "$applied" -gt 0 ] && [ "$after" -eq "$applied" ] && [ "$left" -eq 0 ]; then
      ok "adoption: $SERVICE closed each of its $applied delay(s): $((after - retired)) module_adopted_published, $retired retired as late_adoption (the parent had ended the campaign)"
    else
      bad "adoption: $SERVICE applied $applied delay(s), $after followed by module_adopted_published"
    fi
    ready=$(( $(count "$WORKDIR/rmp.err" '"code":"state.children_ready"') + $(count "$WORKDIR/rmp2.err" '"code":"state.children_ready"') ))
    [ "$ready" -gt 0 ] && ok "readiness: $ready state.children_ready record(s) on the RMP streams" \
      || bad "readiness: no state.children_ready record on the RMP streams"
    /usr/bin/grep -a -h -o -E 'path=[a-z_]+; outcome=[a-z_]+; children=[0-9,]+;( missing=[0-9,]+;)? revision=[0-9]+; correlation_id=[^;]+; waited_ms=[0-9]+' \
      "$WORKDIR/rmp.err" 2>/dev/null | sed -E 's/correlation_id=[^;]+; //; s/^/NOTE  root readiness: /'
    stale=0
    for f in "$WORKDIR"/*.err; do
      case "$(basename "$f")" in app*|cmd_*) continue ;; esac
      stale=$((stale + $(count "$f" '"code":"transport.stale_reply"')))
    done
    [ "$stale" -eq 0 ] && ok "stale: no transport.stale_reply on any service stream" \
      || bad "stale: $stale transport.stale_reply record(s) on the service streams"
    ;;
esac

# 8. The departure is orderly.
case ",$SPEC," in
  *,client_depart_after_campaign,*)
    order=$(/usr/bin/grep -a -E -o '^chaos=client_depart_after_campaign applied|phase=departure; order=orderly[^"]*' "$ERR" 2>/dev/null)
    if echo "$order" | awk '/^chaos=/ {fired=1} /^phase=departure/ {if (fired) after=1} END {exit !(after)}'; then
      ok "departure: $SERVICE departed in order after the fault ($(echo "$order" | /usr/bin/grep -m1 '^phase=departure'))"
    else
      bad "departure: no 'phase=departure; order=orderly' record after the fault on $SERVICE's stream"
    fi
    ;;
esac

if [ "$FAIL" -eq 0 ]; then
  echo "ASSERT PASS  (nested-chaos $SERVICE=$SPEC) -- $PASS"
  exit 0
fi
echo "ASSERT FAIL  (nested-chaos $SERVICE=$SPEC) -- $FAIL of $((PASS + FAIL))"
exit 1
