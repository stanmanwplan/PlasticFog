#!/usr/bin/env bash
#
# run_local_same_answer.sh -- THE SAME-ANSWER REGRESSION.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# WHAT THIS GUARDS, AND WHY IT ASSERTS NO NUMBER.
#
# placement.local gives a block a second place to be priced: it
# compiles the child's staged unit AT THE PARENT'S RMP and solves it in the
# parent's process, in the window the round would otherwise spend waiting for a
# remote reply.  The whole design rests on ONE invariant, stated in the LR-D
# memo section (c):
#
#   for a given block and a given reduced-cost vector, the column a LOCAL solve
#   returns is a column a REMOTE solve of the same block would return.
#
# That invariant holds on this fixture, checked by hand: all-remote,
# all-local and mixed each answered 8.0, against a monolith of 8.00000000.  A
# one-time observation is not a guard.  THIS is the guard: it re-runs the three
# arms over ONE instance, ONE directory and ONE set of data files, and asserts
# they agree WITH EACH OTHER and with the monolith the agreement protocol
# assembles from the same document.
#
# IT HARDCODES NO OBJECTIVE, deliberately.  A test that asserted 8.0 would have
# two failure modes -- "local and remote disagree", which is the defect this
# guards, and "the instance's optimum legitimately changed", which is not -- and
# would report them identically.  Asserting arm == arm == monolith fails on the
# first and stays correct under the second.  The number is the monolith's to
# supply; this script never names it.
#
# THE FAILURE MODE IT IS AIMED AT: columns that ignore the
# parent's prices -- a leaf that solves its NATIVE objective returns a column
# that is optimal for the wrong problem.  A local pricing path that regressed
# the same way -- forgot to zero the objective, forgot to stamp the reduced
# costs, or stamped them through the wrong column map -- would still return a
# well-formed column, still converge, and still print an objective.  What it
# could not do is print the SAME objective and the SAME assignment as the remote
# arm of the same instance.  That is what is checked here.
#
# WHAT IT CHECKS, in the order it checks it:
#
#   1. VACUITY.  The three arms must actually differ in MECHANISM, or their
#      agreement means nothing.  A placement.local that silently degraded to a
#      remote solve would make every arm identical and every assertion below
#      pass.  So: the all-remote arm must log NO local solve and must have run
#      leaf services; the all-local arm must log local solves and must have run
#      NO leaf service at all; the mixed arm must have done BOTH.
#   2. EVERY ARM SOLVED.  status == optimal in each arm's own results.json.
#   3. THE OBJECTIVES AGREE -- every arm with every other arm, and every arm
#      with the monolith its own --agree run assembled and solved.
#   4. THE ASSIGNMENTS AGREE.  overall.primalValues, name for name and value for
#      value, across the arms.  A coincidentally equal TOTAL is weaker than an
#      equal ANSWER, and this fixture's optimum is unique (the oracle in
#      tests/fixtures/pfi001/README.md), so the assignment is checkable.
#   5. THE LOCAL COLUMNS AGREE ACROSS ARMS.  A block that is priced locally in
#      more than one arm must yield the same column, round for round, in each --
#      so a sibling's placement cannot change how a local block is priced.
#
# THE PER-BLOCK LOCAL-vs-REMOTE COLUMN CHECK IS NOT HERE, and that is a choice.
# The remote leaf reports its column as CONTAINER INDICES on its own stdout, and
# resolving those to full names needs that leaf's own column map -- which, as
# measured, is NOT the staged unit's .tbl for any block but the first
# one.  A permanent test parsing a solver manager's
# debug stdout would go red for a logging change and would be read as a pricing
# defect.  The per-block equivalence is covered where it can be asserted
# directly instead: pf_LocalPricing_Tests prices the staged child unit against
# hand-computed vectors chosen so the argmin FLIPS between them, with a control
# that the native objective does not leak, and checks highs and cbc return the
# identical column entry for entry.
# What THIS script adds is the
# end-to-end statement those cannot make: the whole campaign, run three ways,
# lands on one answer.
#
# THE TWO ARE NOT INTERCHANGEABLE, and that is measured rather than
# assumed.  Disabling the objective ZEROING -- the native-objective leak, D8's trap --
# leaves this script GREEN on this fixture: every column of both blocks carries a
# non-zero reduced cost in every round here, so each one is overwritten by a
# price and nothing native survives to leak.  pf_LocalPricing_Tests case C is the
# case that catches it, because it feeds a vector with ONE entry, which is the
# shape the wire actually carries.  Discarding the arriving prices -- the
# ignored-prices shape proper -- turns this script RED at once, and the mixed arm is
# where it shows worst: the campaign converges, reports status optimal, and
# answers 10.0 where its own all-remote twin answers 8.0.  So the unit test
# guards the column and this script guards the campaign, and a change that broke
# only one of the two would be caught by exactly one of them.
#
# ONE ARM AT A TIME.  Each arm is a full private constellation on the same
# domain and port, so the arms are run strictly in sequence and the script is
# registered RUN_SERIAL.
#
# Usage:
#   tests/e2e/run_local_same_answer.sh [--fixture DIR] [--domain N]
#       [--inforepo-port P] [--workdir DIR] [--keep] [--tolerance T]
#
# Exit status: 0 the arms agree, 1 they do not (or an arm failed), 2 usage.

# Deliberately no `set -e`: a failed arm must still reach the report below.
set -uo pipefail

# the harness's shared rules (the workdir this runner may remove)
. "$(dirname "${BASH_SOURCE[0]}")/lib.sh"

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"

FIXTURE="$REPO_ROOT/tests/fixtures/lr/local_leaf"
DOMAIN=250
INFOREPO_PORT=12350
WORKDIR=""
KEEP=0
# The lanes' tolerance, unchanged: run_document.sh, assert_inline.sh and
# assert_generalized.sh all compare objectives at 0.005, and the bh2 fixtures' expected.json
# carries the same number.  The arms are the same instance and are expected to
# agree exactly; the tolerance is the tree's, not a licence.
TOL=0.005

usage() {
  cat >&2 <<'USAGE'
Usage: run_local_same_answer.sh [options]

  --fixture DIR        the arm family to run   (default tests/fixtures/lr/local_leaf)
  --domain N           DDS domain id                             (default 250)
  --inforepo-port P    DCPSInfoRepo TCP port                     (default 12350)
  --workdir DIR        where the arms' run directories are staged
  --keep               retain the workdir on success (always retained on failure)
  --tolerance T        objective comparison tolerance            (default 0.005)

Runs the fixture's ALL-REMOTE, ALL-LOCAL and MIXED arms over one instance and
asserts they agree with each other and with the monolith.  It asserts NO
objective value of its own.
USAGE
  exit 2
}

while [ $# -gt 0 ]; do
  case "$1" in
    --fixture)       FIXTURE="${2:-}"; shift 2 ;;
    --domain)        DOMAIN="${2:-}"; shift 2 ;;
    --inforepo-port) INFOREPO_PORT="${2:-}"; shift 2 ;;
    --workdir)       WORKDIR="${2:-}"; WORKDIR_SUPPLIED=1; shift 2 ;;
    --keep)          KEEP=1; shift ;;
    --tolerance)     TOL="${2:-}"; shift 2 ;;
    -h|--help)       usage ;;
    *) echo "run_local_same_answer.sh: unknown argument '$1'" >&2; usage ;;
  esac
done

[ -d "$FIXTURE" ] || {
  echo "run_local_same_answer.sh: no fixture at '$FIXTURE'" >&2; exit 2; }
FIXTURE="$(cd "$FIXTURE" && pwd)"

# THE ARMS.  label : document : the mechanism the arm must actually exercise.
# They are named rather than globbed: the point of the family is that these
# three documents differ ONLY in their placements, and a fourth document
# appearing in the directory is not automatically a fourth arm of the same
# instance.
ARMS=(
  "all-remote:all_remote.problem.json:remote"
  "all-local:all_local.problem.json:local"
  "mixed:definition.problem.json:mixed"
)

for spec in "${ARMS[@]}"; do
  doc="${spec#*:}"; doc="${doc%%:*}"
  [ -f "$FIXTURE/$doc" ] || {
    echo "run_local_same_answer.sh: the fixture has no arm '$doc'" >&2; exit 2; }
done

if [ -z "$WORKDIR" ]; then
  WORKDIR="$REPO_ROOT/tests/e2e/.runs/$(date -u +%Y%m%dT%H%M%SZ)-sameanswer"
fi
mkdir -p "$WORKDIR" || exit 1
WORKDIR="$(cd "$WORKDIR" && pwd)"

echo "=== LOCAL/REMOTE SAME-ANSWER REGRESSION"
echo "    fixture : $FIXTURE"
echo "    workdir : $WORKDIR"
echo "    arms    : ${#ARMS[@]} (run one at a time; each is a private constellation)"
echo

FACTS="$WORKDIR/arms.json"
: > "$WORKDIR/arms.raw"
RC=0

for spec in "${ARMS[@]}"; do
  label="${spec%%:*}"
  rest="${spec#*:}"
  doc="${rest%%:*}"
  mech="${rest#*:}"
  armdir="$WORKDIR/$label"
  log="$WORKDIR/$label.log"

  echo "--- arm '$label' ($doc, mechanism must be $mech)"
  # --agree GATES each arm against its OWN monolith.  --expect is deliberately
  # NOT passed: no arm is compared with a number written into this script.
  "$REPO_ROOT/tests/e2e/run_document.sh" \
      --problem "$FIXTURE/$doc" --source-root "$FIXTURE" \
      --domain "$DOMAIN" --inforepo-port "$INFOREPO_PORT" \
      --workdir "$armdir" --keep --agree > "$log" 2>&1
  arc=$?
  obj="$(sed -n -E 's/^objective=(.*)$/\1/p' "$log" | head -1)"
  mono="$(sed -n -E 's/.*monolith=([-0-9.eE+]+).*/\1/p' "$log" | head -1)"
  echo "    rc=$arc objective=${obj:--} monolith=${mono:--}"
  if [ "$arc" != 0 ]; then
    echo "    ARM FAILED -- tail of $log:"
    tail -20 "$log" | sed 's/^/      /'
    RC=1
  fi
  printf '%s\t%s\t%s\t%s\t%s\t%s\n' \
      "$label" "$doc" "$mech" "$arc" "${obj:--}" "${mono:--}" >> "$WORKDIR/arms.raw"
  echo
done

if [ "$RC" != 0 ]; then
  echo "RESULT: FAIL (an arm did not complete; the arms were not compared)"
  echo "workdir retained: $WORKDIR"
  exit 1
fi

# ---------------------------------------------------------------------------
# THE COMPARISON.  Everything above produced evidence; nothing above judged it.
# ---------------------------------------------------------------------------
PF_SA_WORKDIR="$WORKDIR" PF_SA_TOL="$TOL" python3 - <<'PY'
import glob, json, os, re, sys

wd  = os.environ["PF_SA_WORKDIR"]
tol = float(os.environ["PF_SA_TOL"])

arms = []
with open(os.path.join(wd, "arms.raw")) as h:
    for line in h:
        label, doc, mech, rc, obj, mono = line.rstrip("\n").split("\t")
        arms.append({"label": label, "doc": doc, "mech": mech,
                     "objective": float(obj), "monolith": float(mono),
                     "dir": os.path.join(wd, label)})

failures = []
def check(ok, msg):
    if not ok:
        failures.append(msg)

COLUMN_RE = re.compile(
    r"PF_LOCAL_COLUMN round=(\d+) block=(\d+) id=(\d+) name=(\S+) value=(\S+)")

for a in arms:
    d = a["dir"]
    rmp_out = sorted(glob.glob(os.path.join(d, "rmp*.out")))
    sub_out = sorted(glob.glob(os.path.join(d, "sub*.out")))
    text = "".join(open(p, errors="replace").read() for p in rmp_out)
    a["local_solves"] = text.count("PF_LOCAL_SOLVE ")
    a["leaf_services"] = len(sub_out)
    a["columns"] = {}
    for r, b, bid, name, val in COLUMN_RE.findall(text):
        a["columns"].setdefault(bid, []).append((int(r), name, float(val)))
    for bid in a["columns"]:
        a["columns"][bid].sort()

    res = os.path.join(d, "app", "results.json")
    with open(res) as h:
        overall = json.load(h)["overall"]
    a["status"] = overall.get("status")
    a["primal"] = {p["name"]: float(p["value"])
                   for p in overall.get("primalValues", [])}

# -- 1. VACUITY.  The arms must differ in MECHANISM. ------------------------
for a in arms:
    if a["mech"] == "remote":
        check(a["local_solves"] == 0,
              "arm %s is the ALL-REMOTE control but logged %d local solves"
              % (a["label"], a["local_solves"]))
        check(a["leaf_services"] > 0,
              "arm %s is the ALL-REMOTE control but ran no leaf service"
              % a["label"])
    elif a["mech"] == "local":
        check(a["local_solves"] > 0,
              "arm %s designates every block LOCAL but logged no local solve at "
              "all -- placement.local did nothing, so the agreement below would "
              "be vacuous" % a["label"])
        check(a["leaf_services"] == 0,
              "arm %s designates every block LOCAL but ran %d leaf service(s)"
              % (a["label"], a["leaf_services"]))
    else:
        check(a["local_solves"] > 0,
              "arm %s is MIXED but logged no local solve" % a["label"])
        check(a["leaf_services"] > 0,
              "arm %s is MIXED but ran no leaf service" % a["label"])

# -- 2. EVERY ARM SOLVED. ---------------------------------------------------
for a in arms:
    check(a["status"] == "optimal",
          "arm %s reported status '%s', not optimal" % (a["label"], a["status"]))

# -- 3. THE OBJECTIVES AGREE -- arm with arm, and arm with monolith. --------
# No value is written here.  The assertion is EQUALITY, so it survives any
# legitimate change to the instance's optimum and fails only on a disagreement.
for i, a in enumerate(arms):
    for b in arms[i + 1:]:
        check(abs(a["objective"] - b["objective"]) <= tol,
              "objectives disagree: %s=%r vs %s=%r (tolerance %g)"
              % (a["label"], a["objective"], b["label"], b["objective"], tol))
    check(abs(a["objective"] - a["monolith"]) <= tol,
          "arm %s disagrees with its own monolith: run=%r monolith=%r"
          % (a["label"], a["objective"], a["monolith"]))

# -- 4. THE ASSIGNMENTS AGREE. ---------------------------------------------
ref = arms[0]
# the fixture has variables: an arm that reports none compares nothing, and three empty sets would agree
for a in arms:
    check(len(a["primal"]) > 0,
          "arm %s reports no primal values: the assignment comparison would compare nothing" % a["label"])
for a in arms[1:]:
    if set(a["primal"]) != set(ref["primal"]):
        check(False, "arm %s and arm %s report different variables: %s vs %s"
              % (ref["label"], a["label"],
                 sorted(ref["primal"]), sorted(a["primal"])))
        continue
    for name in sorted(ref["primal"]):
        check(abs(ref["primal"][name] - a["primal"][name]) <= tol,
              "arm %s and arm %s disagree on %s: %r vs %r"
              % (ref["label"], a["label"], name,
                 ref["primal"][name], a["primal"][name]))

# -- 5. THE LOCAL COLUMNS AGREE ACROSS ARMS. -------------------------------
# A block priced locally in more than one arm must be priced identically in
# each: a sibling's placement is not allowed to change a local block's column.
shared = {}
for a in arms:
    for bid, cols in a["columns"].items():
        shared.setdefault(bid, []).append((a["label"], cols))
compared_blocks = 0
for bid in sorted(shared):
    seen = shared[bid]
    if len(seen) < 2:
        continue
    compared_blocks += 1
    base_label, base_cols = seen[0]
    for label, cols in seen[1:]:
        check(cols == base_cols,
              "block %s is priced locally in arms %s and %s and the columns "
              "differ:\n      %s = %s\n      %s = %s"
              % (bid, base_label, label, base_label, base_cols, label, cols))

# the all-local and the mixed arm both price a block locally: a comparison of no block compared nothing
check(compared_blocks >= 1,
      "no block's local columns were found in two arms: the local-column comparison compared nothing")

# -- THE REPORT. -----------------------------------------------------------
print("arms:")
print("  %-12s %-28s %-14s %-14s %-8s %-6s %s"
      % ("label", "document", "objective", "monolith", "localsol", "leaves",
         "status"))
for a in arms:
    print("  %-12s %-28s %-14r %-14r %-8d %-6d %s"
          % (a["label"], a["doc"], a["objective"], a["monolith"],
             a["local_solves"], a["leaf_services"], a["status"]))
print()
print("objective equality : %s"
      % (" == ".join("%s(%r)" % (a["label"], a["objective"]) for a in arms)
         + " == monolith(%r)" % arms[0]["monolith"]))
print("assignment equality: %d variable(s) compared across %d arms"
      % (len(ref["primal"]), len(arms)))
print("local-column equality: %d block(s) priced locally in more than one arm"
      % compared_blocks)
print("tolerance          : %g   (no objective value is asserted by this test)"
      % tol)
print()

if failures:
    print("FAILURES (%d):" % len(failures))
    for f in failures:
        print("  - %s" % f)
    sys.exit(1)
sys.exit(0)
PY
CMP_RC=$?

if [ "$CMP_RC" = 0 ]; then
  echo "RESULT: PASS (the arms answer the same, and the monolith agrees)"
  if [ "$KEEP" = 1 ]; then
    echo "workdir retained: $WORKDIR"
  else
    pf_lib_remove_workdir "$WORKDIR" "${WORKDIR_SUPPLIED:-0}"
  fi
  exit 0
fi

echo "RESULT: FAIL (the arms do NOT answer the same)"
echo "workdir retained: $WORKDIR"
exit 1
