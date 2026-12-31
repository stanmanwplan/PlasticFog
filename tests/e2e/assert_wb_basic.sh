#!/usr/bin/env bash
#
# assert_wb_basic.sh -- assertions for the WORKBENCH lane (scenario wb-basic).
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Reads a workdir produced by run_workbench.sh and asserts what the FRONT END
# did. Kept separate from the harness for the same reason every other lane
# keeps its asserter separate: a preserved workdir can be re-asserted without
# re-running nine processes.
#
# THE ORACLE IS READ, NOT RESTATED. ORACLE_OBJ is lifted out of
# assert_nested.sh, which is where the independently derived 5.0 lives (the
# hand-flattened Pf_003_mono.zpl, solved with the vendored SYMPHONY binary and
# cross-checked with cbc). wb001 is the same problem, so it must have the same
# answer, and a copy of the number here would be a copy that could drift.
#
# Every line printed is part of the byte-stable assertion output: no paths, no
# pids, no timings, no counts that vary between runs.
#
# Usage: assert_wb_basic.sh <workdir>
# Exit status: 0 all assertions passed, 1 otherwise.

set -uo pipefail

WORKDIR="${1:-}"
if [ -z "$WORKDIR" ] || [ ! -d "$WORKDIR" ]; then
  echo "usage: assert_wb_basic.sh <workdir>" >&2
  exit 2
fi

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"

# The nested lane's oracle, read from its asserter.
ORACLE_OBJ="$(sed -n -E 's/^ORACLE_OBJ=([0-9.]+).*/\1/p' "$REPO_ROOT/tests/e2e/assert_nested.sh" | head -1)"
ORACLE_TOL="$(sed -n -E 's/^ORACLE_TOL=([0-9.]+).*/\1/p' "$REPO_ROOT/tests/e2e/assert_nested.sh" | head -1)"

FAILURES=0
CHECKS=0

pass() { CHECKS=$((CHECKS + 1)); echo "PASS  $*"; }
bad()  { CHECKS=$((CHECKS + 1)); FAILURES=$((FAILURES + 1)); echo "FAIL  $*"; }

want_rc() {
  local label="$1" expected="$2" what="$3" actual
  actual="$(cat "$WORKDIR/out/$label.rc" 2>/dev/null)"
  if [ "$actual" = "$expected" ]; then
    pass "$what (exit $expected)"
  else
    bad "$what: expected exit $expected, got '${actual:-<none>}'"
  fi
}

OUT="$WORKDIR/out"

if [ -z "$ORACLE_OBJ" ] || [ -z "$ORACLE_TOL" ]; then
  bad "oracle: could not read ORACLE_OBJ/ORACLE_TOL out of assert_nested.sh"
else
  pass "oracle: read from assert_nested.sh, not restated here"
fi

#--------------------------------------------------------------------------
# 1. Autostart, and the conductor's own lifetime.
#--------------------------------------------------------------------------
want_rc autostart_suppressed 1 "autostart: --no-autostart with no socket FAILS rather than starting one"
want_rc autostart_spawn      0 "autostart: a missing socket makes pf start a conductor"
want_rc autostart_survives   0 "autostart: the daemon outlives the pf that started it"
want_rc autostart_stop       0 "autostart: conductor stop is acknowledged"

if grep -qx 'probe_socket_present=0' "$OUT/autostart_residue.txt" 2>/dev/null; then
  pass "autostart: conductor stop left no socket"
else
  bad "autostart: conductor stop left a socket behind"
fi
if grep -qx 'probe_lock_present=0' "$OUT/autostart_residue.txt" 2>/dev/null; then
  pass "autostart: conductor stop left no lock file"
else
  bad "autostart: conductor stop left a lock file behind"
fi

#--------------------------------------------------------------------------
# 2-8. Everything the JSON answers say. One interpreter, so the assertions
#      read as a single account rather than as thirty shell pipelines.
#--------------------------------------------------------------------------
REPORT=$(python3 - "$OUT" "$ORACLE_OBJ" "$ORACLE_TOL" "$REPO_ROOT" "$WORKDIR" <<'PY'
import json, os, sys, filecmp

out, oracle, tol, repo, workdir = sys.argv[1], float(sys.argv[2]), float(sys.argv[3]), sys.argv[4], sys.argv[5]
failures = 0

def ok(msg):
    print("PASS  " + msg)

def bad(msg):
    global failures
    failures += 1
    print("FAIL  " + msg)

def load(label):
    try:
        with open(os.path.join(out, label + ".json")) as handle:
            return json.load(handle)
    except Exception as exc:                       # noqa: BLE001 - reported, not raised
        bad("%s: its --json answer is unreadable (%s)" % (label, exc))
        return None

def rc(label):
    try:
        with open(os.path.join(out, label + ".rc")) as handle:
            return handle.read().strip()
    except Exception:
        return None

#--------------------------------------------------------------------- ping
ping = load("ping")
if ping is not None:
    ok("ping: the conductor answered") if ping.get("pong") is True \
        else bad("ping: pong is %r" % ping.get("pong"))
    if ping.get("protocolVersion") == 1:
        ok("ping: the conductor speaks protocol v1")
    else:
        bad("ping: protocolVersion is %r" % ping.get("protocolVersion"))

#------------------------------------------------------------- capabilities
first = load("capabilities_1")
second = load("capabilities_2")
if first is not None and second is not None:
    a = open(os.path.join(out, "capabilities_1.json"), "rb").read()
    b = open(os.path.join(out, "capabilities_2.json"), "rb").read()
    if a == b:
        ok("capabilities: --json is BYTE-identical across two invocations")
    else:
        bad("capabilities: --json differed between two invocations")

    if first.get("schema") == "pf.problem_definition.v1":
        ok("capabilities: the schema is pf.problem_definition.v1")
    else:
        bad("capabilities: schema is %r" % first.get("schema"))
    if first.get("frontends") == ["zimpl"]:
        ok("capabilities: the frontend list is exactly [zimpl]")
    else:
        bad("capabilities: frontends is %r" % first.get("frontends"))
    if first.get("coordinationMethods") == ["dantzig_wolfe", "benders"]:
        ok("capabilities: the coordination methods are dantzig_wolfe and benders")
    else:
        bad("capabilities: coordinationMethods is %r" % first.get("coordinationMethods"))

    # THE EXPECTATIONS ARE DERIVED from the same sources the document is
    # derived from -- the codec's executability predicate and the backend
    # registry -- so this case cannot agree with a document that has drifted:
    # a hand-kept list checked against a hand-kept expectation agrees with
    # itself indefinitely. It also asserts:
    #
    #   * the ROLE constraint (highs is executable and still illegal at a
    #     priceMaster);
    #   * the codec/registry SPLIT (dip is executable with no backend entry;
    #     symphony is executable WITH one), which is what proves both sources
    #     were read rather than one inferred from the other;
    #   * that `retiringPass` appears on refused engines and NOWHERE ELSE, so a
    #     pass name cannot outlive the refusal it annotates.
    engines = {e.get("name"): e for e in first.get("engines", [])}

    if first.get("engineBackendView") == "registry":
        ok("capabilities: engines are sourced -- engineBackendView is 'registry'")
    else:
        bad("capabilities: engineBackendView is %r, not 'registry'"
            % first.get("engineBackendView"))

    # THE cuOpt EXPECTATION FOLLOWS THE MACHINE. cuopt is an AVAILABILITY
    # refusal -- the one kind that moves with the machine (engines_close.md
    # s3): where libcuopt is installed the live probe answers `ok` and every
    # DERIVED capability surface reports cuopt executable. A constant naming
    # one machine's answer would fail on the other kind of machine, so the
    # expectation is derived from cuopt's OWN executable answer, as
    # pf_Conductor_Tests' cuopt block is, and BOTH branches are meaningful:
    #
    #   * the five machine-independent engines stay pinned by name on both
    #     branches -- cbc, clp, dip, highs, symphony -- so a drift in any of
    #     them still fails;
    #   * the refused set is pinned on both branches, so cuopt cannot quietly
    #     disappear from the document altogether;
    #   * on the EXECUTABLE branch cuopt must carry NO retiringPass, which is
    #     the "a pass name cannot outlive the refusal it annotates" invariant
    #     asserted against the engine that owns it, rather than only against
    #     the engines that never had one.
    cuopt_executable = bool(engines.get("cuopt", {}).get("executable"))
    machine_independent = ["cbc", "clp", "dip", "highs", "symphony"]

    executable = sorted(n for n, e in engines.items() if e.get("executable"))
    expected_executable = sorted(machine_independent + ["cuopt"]) \
        if cuopt_executable else machine_independent
    if executable == expected_executable:
        ok("capabilities: the executable engines are %s -- highs among them, because "
           "E2 retired its refusal%s"
           % (", ".join(expected_executable),
              "; cuopt among them, because the probe answers ok on this machine"
              if cuopt_executable else ""))
    else:
        bad("capabilities: executable engines are %r, expected %r"
            % (executable, expected_executable))

    refused = sorted(n for n, e in engines.items() if not e.get("executable"))
    expected_refused = [] if cuopt_executable else ["cuopt"]
    if refused == expected_refused:
        ok("capabilities: the refused engines are exactly %r -- cuopt is an "
           "AVAILABILITY refusal and this machine has the library%s"
           % (expected_refused, "" if cuopt_executable else " absent"))
    else:
        bad("capabilities: refused engines are %r, expected %r"
            % (refused, expected_refused))

    if cuopt_executable:
        if "retiringPass" not in engines.get("cuopt", {}):
            ok("capabilities: cuopt carries NO retiringPass while it is executable -- "
               "a pass name cannot outlive the refusal it annotates")
        else:
            bad("capabilities: cuopt is executable and still names a retiringPass: %r"
                % engines.get("cuopt", {}).get("retiringPass"))
    else:
        if engines.get("cuopt", {}).get("retiringPass") == "E3":
            ok("capabilities: cuopt names E3 as the pass that retires its refusal")
        else:
            bad("capabilities: cuopt does not name its retiring pass")

    stray = sorted(n for n, e in engines.items()
                   if e.get("executable") and "retiringPass" in e)
    if not stray:
        ok("capabilities: no EXECUTABLE engine carries a retiringPass -- a pass name "
           "cannot outlive the refusal it annotates")
    else:
        bad("capabilities: executable engines carrying a retiringPass: %r" % stray)

    # THE ROLE CONSTRAINT, reported for the first time.  highs runs at three
    # roles and is refused at a priceMaster, where dip is pinned.
    if engines.get("highs", {}).get("roles") == \
            ["priceSubproblem", "resourceMaster", "resourceSubproblem"]:
        ok("capabilities: highs is legal at three roles and NOT at priceMaster "
           "-- executable and role-constrained are different facts")
    else:
        bad("capabilities: highs roles are %r" % engines.get("highs", {}).get("roles"))

    if engines.get("dip", {}).get("roles") == ["priceMaster"]:
        ok("capabilities: dip is legal at priceMaster and nowhere else")
    else:
        bad("capabilities: dip roles are %r" % engines.get("dip", {}).get("roles"))

    # THE SPLIT.  dip is executable from a document and is deliberately absent
    # from the backend registry (it is a decomposition COORDINATOR, not an
    # engine -- pf_SolverEngine.h says so at length).  symphony is in both.  If
    # either source were inferred from the other, one of these two would fail.
    dipBackend = engines.get("dip", {}).get("backend", {})
    symBackend = engines.get("symphony", {}).get("backend", {})
    if dipBackend.get("registered") is False and symBackend.get("registered") is True:
        ok("capabilities: dip is executable with NO backend registry entry while "
           "symphony has one -- the codec and the registry were read separately")
    else:
        bad("capabilities: backend registration is dip=%r symphony=%r"
            % (dipBackend.get("registered"), symBackend.get("registered")))

    if isinstance(symBackend.get("caps"), dict) and "lp" in symBackend["caps"]:
        ok("capabilities: a registered engine carries describeAll's caps verbatim")
    else:
        bad("capabilities: symphony carries no verbatim backend caps")
    # Every placement mode executes (spawn and auto have lanes wb-spawn,
    # wb-discover and wb-auto): the check asserts BOTH that the four modes are
    # executable AND that nothing is left in the refused list.
    if first.get("placementModes", {}).get("executable") == ["explicit", "query", "spawn", "auto"] \
       and first.get("placementModes", {}).get("refused") == []:
        ok("capabilities: every placement mode executes -- spawn and auto retired at W3")
    else:
        bad("capabilities: placementModes is %r" % first.get("placementModes"))
    # Every run-spec mode executes (counted, continuous and interval run on
    # the scheduler), so a document that REPORTS the ratchet must say so: the
    # check reads the whole executable list AND that nothing is left in the
    # refused list.
    if first.get("runSpecModes", {}).get("executable") == \
            ["once", "counted", "continuous", "interval"] \
       and first.get("runSpecModes", {}).get("refused") == []:
        ok("capabilities: every runSpec mode executes -- counted, continuous and interval "
           "retired at W4")
    else:
        bad("capabilities: runSpecModes is %r" % first.get("runSpecModes"))
    if first.get("updates") is True and first.get("commands") is True:
        ok("capabilities: updates and commands both execute")
    else:
        bad("capabilities: updates/commands are %r/%r"
            % (first.get("updates"), first.get("commands")))

#-------------------------------------------------------------- spec import
imported = load("import")
if imported is not None:
    if imported.get("app") == "wb001.nested":
        ok("import: the application id came from catalog.applicationId (wb001.nested)")
    else:
        bad("import: app is %r" % imported.get("app"))
    if imported.get("rev") == 1:
        ok("import: the first import is revision 1")
    else:
        bad("import: rev is %r" % imported.get("rev"))

    # DELTAS (4)(a): the fixture is SELF-CONTAINED.
    unresolved = imported.get("unresolvedSources")
    if unresolved == []:
        ok("import: ZERO unresolved sources -- the wb001 fixture is self-contained")
    else:
        bad("import: unresolved sources %r; wb001 must resolve every reference" % unresolved)
    if imported.get("unresolvedCount") == 0:
        ok("import: the unresolved count agrees with the unresolved list")
    else:
        bad("import: unresolvedCount is %r" % imported.get("unresolvedCount"))
    if imported.get("validationStatus") == "valid":
        ok("import: validationStatus is 'valid'")
    else:
        bad("import: validationStatus is %r, expected 'valid'" % imported.get("validationStatus"))
    stored = imported.get("storedSources") or []
    if len(stored) == 14:
        ok("import: 14 files stored (the document plus its 13 referenced sources)")
    else:
        bad("import: %d file(s) stored, expected 14" % len(stored))
    if imported.get("identicalToParent") is False and imported.get("hasParent") is False:
        ok("import: a first revision has no parent to be identical to")
    else:
        bad("import: hasParent/identicalToParent are %r/%r"
            % (imported.get("hasParent"), imported.get("identicalToParent")))

#------------------------------------------------------------ re-import (D5)
reimported = load("reimport")
if reimported is not None and imported is not None:
    if reimported.get("rev") == 2:
        ok("re-import: identical bytes APPEND revision 2 -- the store is append-only")
    else:
        bad("re-import: rev is %r, expected 2" % reimported.get("rev"))
    if reimported.get("identicalToParent") is True:
        ok("re-import: the answer says 'identical to parent (same contentHash)'")
    else:
        bad("re-import: identicalToParent is %r" % reimported.get("identicalToParent"))
    if reimported.get("contentHash") == imported.get("contentHash"):
        ok("re-import: the content hash is unmoved, which is what makes it identical")
    else:
        bad("re-import: the content hash moved between identical imports")

#---------------------------------------------------------------- spec show
shown = load("show_summary")
if shown is not None:
    if shown.get("rev") == 2:
        ok("show: a bare application id resolves to its newest revision")
    else:
        bad("show: rev is %r, expected the latest (2)" % shown.get("rev"))
    if shown.get("problemId") == "wb_001_nested":
        ok("show: the summary carries the problem id wb_001_nested")
    else:
        bad("show: problemId is %r" % shown.get("problemId"))
    if shown.get("rootNodeId") == "plant":
        ok("show: the summary names the root node plant")
    else:
        bad("show: rootNodeId is %r" % shown.get("rootNodeId"))
    if shown.get("nodeCount") == 5 and shown.get("boundaryCount") == 4:
        ok("show: five nodes and four boundaries, which is the nested shape")
    else:
        bad("show: %r node(s), %r boundary/boundaries"
            % (shown.get("nodeCount"), shown.get("boundaryCount")))
    # DELTAS (4)(b): the stored status is NOT presented as a verdict.
    if "storedValidationStatus" in shown and "validationStatus" not in shown:
        ok("show: the stored status is named storedValidationStatus, never a validation verdict")
    else:
        bad("show: the stored status is presented as though it were a verdict")

#-------------------------------------------------------------- spec search
searched = load("search")
if searched is not None:
    candidates = searched.get("candidates")
    if isinstance(candidates, list) and len(candidates) >= 1:
        ok("search: a RANKED LIST comes back, never a bare answer")
    else:
        bad("search: candidates is %r" % candidates)
    if isinstance(candidates, list) and candidates:
        scores = [c.get("score") for c in candidates]
        if scores == sorted(scores, reverse=True):
            ok("search: the candidates are ordered by descending score")
        else:
            bad("search: the candidate scores are not non-increasing: %r" % scores)

#---------------------------------------------------------------- spec diff
diffed = load("diff")
if diffed is not None:
    if diffed.get("identical") is True:
        ok("diff: two identical revisions are reported identical")
    else:
        bad("diff: identical is %r" % diffed.get("identical"))
    if diffed.get("removed") == 0 and diffed.get("added") == 0:
        ok("diff: an identical pair produces no hunks, which agrees with the hash")
    else:
        bad("diff: -%r +%r on an identical pair" % (diffed.get("removed"), diffed.get("added")))

#-------------------------------------------------------------- spec export
exported = load("export")
if exported is not None:
    if exported.get("fileCount") == 14:
        ok("export: all 14 stored files are written back out")
    else:
        bad("export: fileCount is %r" % exported.get("fileCount"))
    original = os.path.join(repo, "tests", "fixtures", "wb001", "Wb_001.problem.json")
    written = os.path.join(out, "exported", "Wb_001.problem.json")
    if os.path.exists(written) and filecmp.cmp(original, written, shallow=False):
        ok("export: the exported document is BYTE-IDENTICAL to the fixture")
    else:
        bad("export: the exported document differs from the fixture")

#------------------------------------------------------------- ambiguity (d)
ambiguous_rc = rc("ambiguous")
if ambiguous_rc == "4":
    ok("ambiguity: a free-text reference FAILS with exit 4 rather than selecting silently")
else:
    bad("ambiguity: exit %r, expected 4" % ambiguous_rc)
ambiguous = load("ambiguous")
if ambiguous is not None:
    if isinstance(ambiguous.get("candidates"), list) and ambiguous.get("candidates"):
        ok("ambiguity: the failure lists the candidates it refused to choose between")
    else:
        bad("ambiguity: no candidate list came back with the refusal")
    if ambiguous.get("code") == "ambiguous":
        ok("ambiguity: the error code is 'ambiguous'")
    else:
        bad("ambiguity: the error code is %r" % ambiguous.get("code"))

#------------------------------------------------------------ spec validate
validated = load("validate")
if validated is not None:
    if validated.get("valid") is True:
        ok("validate: the document is valid against this runtime")
    else:
        bad("validate: valid is %r; refusals %r"
            % (validated.get("valid"), validated.get("refusals")))
    if validated.get("exitCode") == 0:
        ok("validate: the authority exited 0")
    else:
        bad("validate: the authority exited %r" % validated.get("exitCode"))
    # DELTAS (4)(b): validate is the AUTHORITY, and says which one it is.
    if validated.get("authority") == "pf_App --dry-run":
        ok("validate: the answer names its authority -- pf_App --dry-run, not the stored status")
    else:
        bad("validate: authority is %r" % validated.get("authority"))

#----------------------------------------------------------------- run
submitted = load("run")
if submitted is not None:
    if submitted.get("exitCode") == 0:
        ok("run: the submission exited 0")
    else:
        bad("run: pf_App exited %r" % submitted.get("exitCode"))
    if submitted.get("status") == "optimal":
        ok("run: the envelope status is optimal")
    else:
        bad("run: status is %r" % submitted.get("status"))
    value = submitted.get("objective")
    if isinstance(value, (int, float)) and abs(float(value) - oracle) <= tol:
        ok("run: objective %.6g (oracle %.6g +/-%.3f, read from assert_nested.sh)"
           % (float(value), oracle, tol))
    else:
        bad("run: objective %r, expected %.6g +/-%.3f" % (value, oracle, tol))
    if submitted.get("correlationId"):
        ok("run: the answer carries the campaign's own correlation id")
    else:
        bad("run: no correlationId came back")
    if submitted.get("timedOut") is False:
        ok("run: the child finished inside the conductor's deadline")
    else:
        bad("run: timedOut is %r" % submitted.get("timedOut"))

    # THE RESULTS DOCUMENT ITSELF, read from where the conductor said it is.
    results = submitted.get("resultsPath")
    if results and os.path.exists(results):
        ok("run: the results document is where the answer said it would be")
        try:
            with open(results) as handle:
                document = json.load(handle)
            if document.get("final") is True:
                ok("run: the results document is the TERMINAL envelope")
            else:
                bad("run: final is %r" % document.get("final"))
            overall = document.get("overall") or {}
            if overall.get("status") == "optimal":
                ok("run: the document and the conductor's answer agree on the status")
            else:
                bad("run: the document says status %r" % overall.get("status"))
            provenance = overall.get("provenance") or {}
            # THE COMPOSITION CHECK. "distributed" is what says the mid is
            # priced by the mid and not locally by the root's CBC fallback --
            # which reaches the same 5.0 and would prove nothing.
            if provenance.get("pricing") == "distributed":
                ok("run: provenance pricing = distributed (the mid really priced its own block)")
            else:
                bad("run: provenance pricing is %r" % provenance.get("pricing"))
            if not (overall.get("substitutedBlocks") or []):
                ok("run: no block was substituted")
            else:
                bad("run: substitutedBlocks is %r" % overall.get("substitutedBlocks"))
            if not (overall.get("serviceErrors") or []):
                ok("run: no service reported a structured failure")
            else:
                bad("run: serviceErrors %r" % overall.get("serviceErrors"))
        except Exception as exc:                   # noqa: BLE001 - reported, not raised
            bad("run: the results document does not parse (%s)" % exc)
    else:
        bad("run: no results document at the path the answer named")

    # THE SOURCE ROOT CAME OUT OF THE CATALOG.
    #
    # The staged app/ is a copy of the repository's app/, which carries its own
    # unrelated demo models (Pf.zpl for pf001/pf002, Sub_01.zpl, subprob.zpl).
    # So the claim is NOT "app/ is empty of models" -- that would be false, and
    # this lane measured it to be false before saying so. The claim is the one
    # that actually distinguishes the two sources: NONE of wb001's own
    # resources were staged, and the Pf.zpl sitting in app/ is a DIFFERENT file
    # from wb001's. A solve that reached the nested oracle therefore cannot
    # have read its models from app/.
    spec = submitted.get("specDirectory")
    if spec and os.path.exists(os.path.join(spec, "Pf.zpl")):
        ok("run: the models were supplied by a catalog export, not by staging")
    else:
        bad("run: the run's spec directory does not hold the exported models")

    app_dir = os.path.join(workdir, "app")
    wb_only = ["M_rmp.zpl", "Inner_Sub_01.zpl", "inner_choices.data", "inner_ids.data",
               "mid_id.data", "mid_options.data", "realizes.data", "choices.data", "inner"]
    leaked = [n for n in wb_only if os.path.exists(os.path.join(app_dir, n))]
    if not leaked:
        ok("run: none of wb001's own resources were staged into the application directory")
    else:
        bad("run: the application directory was staged with wb001 resources %r" % sorted(leaked))

    staged_root = os.path.join(app_dir, "Pf.zpl")
    fixture_root = os.path.join(repo, "tests", "fixtures", "wb001", "Pf.zpl")
    if os.path.exists(staged_root) and not filecmp.cmp(staged_root, fixture_root, shallow=False):
        ok("run: the Pf.zpl in app/ is the repository's demo model, NOT wb001's root model")
    else:
        bad("run: app/Pf.zpl is missing or is wb001's own root model")

#----------------------------------------------------------------- status
status = load("status")
if status is not None:
    if status.get("runCount") == 1:
        ok("status: the conductor remembers exactly the one run it made")
    else:
        bad("status: runCount is %r" % status.get("runCount"))
    if status.get("persistent") is False:
        ok("status: the answer states that run records are not persisted (the store's pf_run rows are a separate record)")
    else:
        bad("status: persistent is %r" % status.get("persistent"))

#---------------------------------------------------------------- commands
stopped = load("command_stop")
if stopped is not None:
    if stopped.get("published") is True:
        ok("command stop: the command was published")
    else:
        bad("command stop: published is %r" % stopped.get("published"))
    if stopped.get("target") == "line_m":
        ok("command stop: it was aimed at the node the CLI named")
    else:
        bad("command stop: target is %r" % stopped.get("target"))
    if stopped.get("exitCode") == 0:
        ok("command stop: the round trip exited 0")
    else:
        bad("command stop: exit %r" % stopped.get("exitCode"))
    # HONESTY ABOUT WHAT exit 0 MEANS. stop has carried no lifecycle report
    # since 2021, so the answer must NOT claim an acknowledgement.
    if stopped.get("ackSemantics") == "publish_only" and stopped.get("acknowledged") is False:
        ok("command stop: reported publish_only -- stop carries no acknowledgement in this runtime")
    else:
        bad("command stop: ackSemantics %r / acknowledged %r"
            % (stopped.get("ackSemantics"), stopped.get("acknowledged")))

paused = load("command_pause")
if paused is not None:
    if paused.get("ackSemantics") == "acknowledged":
        ok("command pause: reported acknowledged -- pause DOES report itself")
    else:
        bad("command pause: ackSemantics is %r" % paused.get("ackSemantics"))
    if paused.get("exitCode") == 0 and paused.get("acknowledged") is True:
        ok("command pause: every target acknowledged")
    else:
        bad("command pause: exit %r / acknowledged %r"
            % (paused.get("exitCode"), paused.get("acknowledged")))

print("__FAILURES__=%d" % failures)
PY
)

echo "$REPORT" | grep -v '^__FAILURES__='
PY_FAILURES="$(printf '%s\n' "$REPORT" | sed -n -E 's/^__FAILURES__=([0-9]+)$/\1/p')"
PY_CHECKS="$(printf '%s\n' "$REPORT" | grep -c -E '^(PASS|FAIL)  ')"
CHECKS=$((CHECKS + PY_CHECKS))
FAILURES=$((FAILURES + ${PY_FAILURES:-1}))

#--------------------------------------------------------------------------
# 9. The exit statuses the CLI produced, and the conductor's residue.
#--------------------------------------------------------------------------
want_rc ping           0 "cli: ping"
want_rc capabilities_1 0 "cli: capabilities"
want_rc import         0 "cli: spec import"
want_rc reimport       0 "cli: spec import (identical resubmission)"
want_rc show_summary   0 "cli: spec show --view summary"
want_rc search         0 "cli: spec search"
want_rc diff           0 "cli: spec diff"
want_rc export         0 "cli: spec export"
want_rc validate       0 "cli: spec validate"
want_rc run            0 "cli: run --wait"
want_rc status         0 "cli: status"
want_rc command_stop   0 "cli: command stop"
want_rc command_pause  0 "cli: command pause"
want_rc conductor_stop 0 "cli: conductor stop"

if grep -qx 'socket_present=0' "$OUT/conductor_residue.txt" 2>/dev/null; then
  pass "conductor stop: no socket left behind"
else
  bad "conductor stop: a socket was left behind"
fi
if grep -qx 'lock_present=0' "$OUT/conductor_residue.txt" 2>/dev/null; then
  pass "conductor stop: no lock file left behind"
else
  bad "conductor stop: a lock file was left behind"
fi

#--------------------------------------------------------------------------
if [ "$FAILURES" != 0 ]; then
  echo "ASSERT FAIL  (wb-basic) -- $FAILURES of $CHECKS check(s) failed"
  exit 1
fi

echo "ASSERT PASS  (wb-basic) -- $CHECKS check(s)"
exit 0
