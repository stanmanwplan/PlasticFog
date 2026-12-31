#!/usr/bin/env bash
#
# assert_resource_update.sh -- the verdict of run_resource.sh --update-lane
# (lane pf004b-upd).
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# WHAT IT CLAIMS. A spot update of a RESOURCE-directed (Benders) topology runs
# end to end: the update is accepted; its republish set names exactly the
# changed child (robot A, `changed`) and the root master above it
# (`stub_changed`) and not robot B; BEFORE the second submission the root
# adopts revision 2, and robot A refuses the selective update by name and keeps
# the model it served (a resource leaf hears no end of a campaign that
# succeeded, so it cannot tell the update from one between two rounds); the
# second campaign, a full submission on the same services, answers what a fresh
# solve of the committed definition answers (the twin); and the first campaign
# answered the base document's oracle.
#
# WHY THE TWIN AND NOT A NUMBER. The revised optimum is derived by hand in
# run_resource.sh (42), and it is printed below as INFO. The claim under test is
# that the UPDATED constellation solves the problem the update committed, and a
# constellation built from that definition alone is the independent answer to
# that.
#
# WHAT IT DOES NOT CLAIM. Deferral ordering: the first campaign has ended when
# the update is applied, so the root is idle and adopts at once. That ordering
# is the price path's claim (assert_nested_upd.sh).
#
# Usage: assert_resource_update.sh <workdir> [<oracle>]
# Exit status: 0 every check held, 1 otherwise.

set -uo pipefail

WORKDIR="${1:-}"
ORACLE="${2:-40.0}"
TOLERANCE="0.005"

[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_resource_update.sh: workdir missing" >&2; exit 1; }

PASS=0
FAIL=0

ok()   { echo "PASS  $*"; PASS=$((PASS + 1)); }
bad()  { echo "FAIL  $*"; FAIL=$((FAIL + 1)); }
info() { echo "INFO  $*"; }

UPD_OUT="$WORKDIR/upd.out"

# overall.<key> of a results document, or nothing.
overall() {
  python3 - "$1" "$2" <<'PYEOF' 2>/dev/null
import json, sys
try:
    with open(sys.argv[1]) as f:
        print(json.load(f)["overall"][sys.argv[2]])
except Exception:
    sys.exit(1)
PYEOF
}

near() {
  python3 -c "
import sys
try:
    sys.exit(0 if abs(float('$1') - float('$2')) <= $TOLERANCE else 1)
except Exception:
    sys.exit(1)" 2>/dev/null
}

service_id() { tr -d '[:space:]' < "$1" 2>/dev/null; }

echo "---- resource update lane assertions (pf004b-upd) ----"

#--------------------------------------------------------------------------
# 1. The first campaign: the base document's oracle.
#--------------------------------------------------------------------------
app1_exit="$(cat "$WORKDIR/app_exit_code" 2>/dev/null)"
status1="$(overall "$WORKDIR/app/results.json" status)"
objective1="$(overall "$WORKDIR/app/results.json" objectiveValue)"
if [ "$app1_exit" = 0 ] && [ "$status1" = "optimal" ] && near "$objective1" "$ORACLE"; then
  ok "first campaign: optimal $objective1, the base document's oracle $ORACLE (app exit 0)"
else
  bad "first campaign: status '$status1' objective '$objective1' app exit '$app1_exit' (expected optimal $ORACLE, exit 0)"
fi

#--------------------------------------------------------------------------
# 2. The update is accepted, and committed revision 2.
#--------------------------------------------------------------------------
upd_exit="$(cat "$WORKDIR/upd_exit_code" 2>/dev/null)"
if [ "$upd_exit" = 0 ]; then
  ok "update accepted: pf_App --update exited 0"
else
  bad "update accepted: pf_App --update exited '$upd_exit'"
  /usr/bin/grep -a -E 'ERROR|refused|names no module' "$WORKDIR/upd.err" 2>/dev/null | head -3 \
    | sed 's/^/INFO  update stderr: /'
fi
if /usr/bin/grep -aq "Problem definition committed: revision 2" "$UPD_OUT" 2>/dev/null; then
  ok "update: committed revision 2"
else
  bad "update: no commit at revision 2"
fi

#--------------------------------------------------------------------------
# 3. The republish set: robot A changed, the root above it stub_changed, and
#    nothing else (an EMPTY set here is the failure ruled out).
#--------------------------------------------------------------------------
child_line="$(/usr/bin/grep -a -E '^PF_REPUBLISH level=1 nodeId=robot_a moduleId=[0-9]+ role=subprob_module revision=2 reason=changed$' "$UPD_OUT" 2>/dev/null | head -1)"
root_line="$(/usr/bin/grep -a -E '^PF_REPUBLISH level=0 nodeId=cell moduleId=[0-9]+ role=rmp_module revision=2 reason=stub_changed$' "$UPD_OUT" 2>/dev/null | head -1)"
republished="$(/usr/bin/grep -ac '^PF_REPUBLISH level=' "$UPD_OUT" 2>/dev/null)"
[ -n "$republished" ] || republished=0
if [ -n "$child_line" ]; then
  ok "republish set: robot_a's subprob_module, revision 2, changed"
else
  bad "republish set: robot_a's subprob_module was not republished as changed at revision 2"
fi
if [ -n "$root_line" ]; then
  ok "republish set: cell's rmp_module, revision 2, stub_changed"
else
  bad "republish set: cell's rmp_module was not republished as stub_changed at revision 2"
fi
if [ "$republished" = 2 ]; then
  ok "republish set: exactly 2 modules (robot_b untouched)"
else
  bad "republish set: $republished module(s) republished (expected 2)"
fi
child_module="$(printf '%s' "$child_line" | sed -n -E 's/.* moduleId=([0-9]+) .*/\1/p')"
root_module="$(printf '%s' "$root_line" | sed -n -E 's/.* moduleId=([0-9]+) .*/\1/p')"

#--------------------------------------------------------------------------
# 4. Adoption, read from the streams as they stood BEFORE the second
#    submission (run_resource.sh copies them aside; that submission makes
#    every service print its own adoption line).
#--------------------------------------------------------------------------
rmp_id="$(service_id "$WORKDIR/rmp/pf_Rmp_Service_Id.ini")"
a_id="$(service_id "$WORKDIR/sub1/pf_Subprob_Service_Id.ini")"
b_id="$(service_id "$WORKDIR/sub2/pf_Subprob_Service_Id.ini")"
if [ -n "$root_module" ] && /usr/bin/grep -aq \
     "^PF_UPDATE adopted service=$rmp_id revision=2 module=$root_module\$" \
     "$WORKDIR/adopt_before_submit_rmp.txt" 2>/dev/null; then
  ok "adoption: the root (service $rmp_id) adopted revision 2, module $root_module"
else
  bad "adoption: the root (service $rmp_id) never adopted the republished module at revision 2"
fi
if /usr/bin/grep -aq "revision=2" "$WORKDIR/adopt_before_submit_sub1.txt" 2>/dev/null; then
  bad "adoption: robot_a (service $a_id) adopted a selective update while the campaign it served had no end from its parent"
elif /usr/bin/grep -aqE "outcome=module_refused; reason=resource_campaign_not_ended; service_id=$a_id;" \
     "$WORKDIR/sub1.err" "$WORKDIR/sub1.out" 2>/dev/null; then
  ok "adoption: robot_a (service $a_id) refused the selective update by name and kept the model it served"
else
  bad "adoption: robot_a (service $a_id) neither adopted the update nor refused it by name"
fi
if ! /usr/bin/grep -aq "revision=2" "$WORKDIR/adopt_before_submit_sub2.txt" 2>/dev/null; then
  ok "adoption: robot_b (service $b_id) adopted nothing before the second submission"
else
  bad "adoption: robot_b (service $b_id) adopted revision 2 without being republished"
fi

#--------------------------------------------------------------------------
# 4b. The model each service made for revision 2, read from its record
#     (`PF_ZIMPL revision`). The update changes a cost written in robot A's
#     model, so robot A applies it to the model it holds, in place; the root
#     and robot B read no value that changed and keep theirs; no service
#     recompiles. The unit and fixture tests prove the patched model is the
#     compiled one byte for byte; this says the services take that path.
#--------------------------------------------------------------------------
if /usr/bin/grep -aqE "PF_ZIMPL revision role=subprob revision=2 outcome=patched class=costs " \
     "$WORKDIR/sub1.out" 2>/dev/null; then
  ok "model: robot_a (service $a_id) patched its model in place at revision 2 (costs)"
else
  bad "model: robot_a (service $a_id) did not patch its model in place at revision 2 (costs)"
fi
if /usr/bin/grep -aqE "PF_ZIMPL revision role=subprob revision=2 outcome=unchanged " "$WORKDIR/sub2.out" 2>/dev/null \
   && /usr/bin/grep -aqE "PF_ZIMPL revision role=rmp revision=2 outcome=unchanged " "$WORKDIR/rmp.out" 2>/dev/null; then
  ok "model: the root and robot_b kept the models they hold at revision 2"
else
  bad "model: the root or robot_b did not keep the model it holds at revision 2"
fi
if ! /usr/bin/grep -aqE "PF_ZIMPL revision role=[a-z]+ revision=2 outcome=recompiled " \
     "$WORKDIR/sub1.out" "$WORKDIR/sub2.out" "$WORKDIR/rmp.out" 2>/dev/null; then
  ok "model: no service recompiled its model for revision 2"
else
  bad "model: a service recompiled its model for revision 2"
fi

#--------------------------------------------------------------------------
# 5. The second campaign equals the twin, and the optimum moved.
#--------------------------------------------------------------------------
app2_exit="$(cat "$WORKDIR/app2_exit_code" 2>/dev/null)"
status2="$(overall "$WORKDIR/app2/results.json" status)"
objective2="$(overall "$WORKDIR/app2/results.json" objectiveValue)"
twin_exit="$(cat "$WORKDIR/twin_exit_code" 2>/dev/null)"
twin_status="$(overall "$WORKDIR/twin/app/results.json" status)"
twin_objective="$(overall "$WORKDIR/twin/app/results.json" objectiveValue)"
info "second campaign: status '$status2' objective '$objective2' app exit '$app2_exit'"
info "twin:            status '$twin_status' objective '$twin_objective' lane exit '$twin_exit'"
info "hand arithmetic for the revision (run_resource.sh): 42"
if [ -n "$status2" ] && [ "$status2" = "$twin_status" ] && near "$objective2" "$twin_objective"; then
  ok "second campaign: $status2 $objective2, equal to the twin ($twin_status $twin_objective)"
else
  bad "second campaign: '$status2' '$objective2' differs from the twin ('$twin_status' '$twin_objective')"
fi
if [ "$app2_exit" = 0 ] && [ "$twin_exit" = 0 ]; then
  ok "second campaign and twin both exited 0"
else
  bad "second campaign exit '$app2_exit', twin exit '$twin_exit' (expected 0 and 0)"
fi
if [ -n "$objective2" ] && ! near "$objective2" "$objective1"; then
  ok "the update moved the optimum ($objective1 -> $objective2)"
else
  bad "the update did not move the optimum ('$objective1' -> '$objective2')"
fi

#--------------------------------------------------------------------------
# 6. An update republishes and does NOT solve. A republished root module that
#    carried a cmd_SOLVE would make the root, after adopting it, run a campaign
#    nobody asked for and publish its envelope to an updater that had exited,
#    under the correlation id the second submission then reuses. Read from
#    rmp.out: no `Published OVERALL_RESULTS` between the
#    root's adoption of the update's revision 2 and its adoption of app2's
#    module (the second submission), or the end of the stream if app2's never
#    came.
#--------------------------------------------------------------------------
rmp_adopt_lines="$(/usr/bin/grep -a -n "^PF_UPDATE adopted service=$rmp_id revision=2 " "$WORKDIR/rmp.out" 2>/dev/null | cut -d: -f1)"
update_adopt_at="$(printf '%s\n' "$rmp_adopt_lines" | sed -n 1p)"
submit_adopt_at="$(printf '%s\n' "$rmp_adopt_lines" | sed -n 2p)"
if [ -z "$update_adopt_at" ]; then
  bad "update does not solve: no revision-2 adoption line in rmp.out to measure from"
else
  [ -n "$submit_adopt_at" ] || submit_adopt_at="$(wc -l < "$WORKDIR/rmp.out")"
  orphans="$(awk -v from="$update_adopt_at" -v to="$submit_adopt_at" \
    'NR > from && NR < to && /Published OVERALL_RESULTS/ { print "rmp.out:" NR ": " $0 }' "$WORKDIR/rmp.out")"
  if [ -z "$orphans" ]; then
    ok "update does not solve: the root published no envelope between the update's adoption (rmp.out:$update_adopt_at) and the second submission's (rmp.out:$submit_adopt_at)"
  else
    bad "update does not solve: the root published an envelope between the update's adoption (rmp.out:$update_adopt_at) and the second submission's (rmp.out:$submit_adopt_at)"
    printf '%s\n' "$orphans" | cut -c1-220 | sed 's/^/INFO  orphan: /'
  fi
fi

echo "----"
if [ "$FAIL" -eq 0 ]; then
  echo "ASSERT PASS  (pf004b-upd) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  (pf004b-upd) -- $PASS passed, $FAIL failed"
exit 1
