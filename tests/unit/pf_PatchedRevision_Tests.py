#!/usr/bin/env python3
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_PatchedRevision_Tests.py -- a revision patched into the model a node holds
# is, byte for byte, the model a compile of that revision produces.
#
#   pf_PatchedRevision_Tests.py fixtures <pf_App> <pf_ZimplPatchCompare>
#   pf_PatchedRevision_Tests.py families <pf_App> <pf_ZimplPatchCompare>
#   pf_PatchedRevision_Tests.py no_rhs <pf_App> <pf_ZimplPatchCompare>
#   pf_PatchedRevision_Tests.py spellings <pf_App> <pf_ZimplPatchCompare>
#
# fixtures: every update document under tests/fixtures/ (the table below names
# each one, and a document the table does not name fails the test).  The
# update is applied as `pf_App --update` applies it, after the updates the
# lanes apply before it; `pf_App --dry-run --dump-staging` writes the compile
# units of the revision before and of the revision after; pf_ZimplPatchCompare
# compiles each changed unit's held model, patches the revision into it and,
# where the patch answers, compiles the revision and compares the bytes.  A
# refused update must be refused with the code the table names.  Where a
# fixture's dry run refuses a revision only because this runtime does not
# execute GPU solvers (a node's solver kind `gpu` where cuOpt cannot load), it
# has written the revision's staging before that verdict, the staging an
# accepting runtime writes, and that staging is compared as any other; the
# case's line says so.  The families name no GPU solver, and any dry run of
# theirs that exits non-zero fails.
#
# families: the f5 instances at 64 and 256 devices under
# tests/fixtures/revision_patch/, each with five changed revisions
# (tests/tools/perf/gen_revision.py): demand, demand-all, limits, prices,
# mixed.  Every unit's outcome and class are pinned.
#
# no_rhs, spellings: the small models of tests/fixtures/revision_edges/, one
# revision each (its README names every case): the model is compiled, the
# revision is patched into it and compiled on its own
# (pf_ZimplPatchCompare probe), and each case is held to its outcome and
# class, a patched or unchanged model to the compiled bytes.  no_rhs: a model
# whose MPS has no RHS line, a side of which the revision moves.  spellings: a
# word of Zimpl in its second spelling and a string between single quotes,
# read as Zimpl reads them.  Every case must end within EDGE_LIMIT_S: a patch
# that does not is stopped there and fails its case.
#
# No comparison runs without a limit: a fixture's or a family's comparison
# that has not ended after COMPARE_LIMIT_S, and a fixture document named in
# WITHIN_EDGE_LIMIT after EDGE_LIMIT_S, is stopped and fails its case.
#
# Prints PASS or FAIL per case and exits 0 only when every case passes.  The
# scratch directory is removed when every case passes and named otherwise.

import json
import os
import shutil
import subprocess
import sys
import tempfile

REPO = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
FIX = os.path.join(REPO, "tests", "fixtures")
FAMILIES = os.path.join(FIX, "revision_patch")

P3 = ("pf003m/Pf_003.problem.json", "pf003m", "pf003m/Pf_003.zpl")
P4 = ("pf004b/Pf_004b.problem.json", "pf004b", "pf004b/Pf_004b.zpl")
D2 = ("bh2/smoke-d2-dw/definition.problem.json", "bh2/smoke-d2-dw", None)
LE = ("bh2/limits-engine/highs.problem.json", "bh2/limits-engine", None)
LE10 = ("bh2/limits-engine/highs_reply10.problem.json", "bh2/limits-engine", None)
LR = ("bh2/limits-reply/definition.problem.json", "bh2/limits-reply", None)

# update document -> (base, updates applied first, expected).  expected is "refused <code>", or the units whose
# inputs change with "<outcome> <class>" each: every other unit's inputs must be the held model's.
FIXTURES = {
    "bh2/client-alone/update_time_limit.json": (D2, [], {}),
    "bh2/exec-update-pf003m/update_c2_binding.json": (P3, [], {}),
    "bh2/exec-update-pf003m/update_inner_policy.json": (P3, [], {}),
    "bh2/exec-update-pf003m/update_root_caps.json": (P3, [], {}),
    "bh2/exec-update-pf004b/update_max_iterations.json": (P4, [], {}),
    "bh2/exec-update-pf004b/update_time_limit.json": (P4, [], {}),
    "bh2/exec-update-pf004b/update_tolerance.json": (P4, [], {}),
    "bh2/exec-update-pf004b/update_window.json": (P4, [], {}),
    "bh2/limits-engine/update_engine_3.json": (LE, [], {}),
    "bh2/limits-engine/update_engine_3_reply10.json": (LE10, [], {}),
    "bh2/limits-reply/update_reply_4.json": (LR, [], {}),
    "deep_adversarial/update_path_advisory/case.update.json": (D2, [], {}),
    "pf003m/update1_certmode.json": (P3, [], {}),
    "pf003m/update_c2.json": (P3, [], {"10038_subprob": "patched costs", "10048_subprob": "unchanged costs",
                                       "1048_rmp": "patched costs"}),
    "pf003m/update_smuggle.json": (P3, ["pf003m/update_c2.json"], {}),
    "pf003m/update_stale.json": (P3, ["pf003m/update_c2.json"], "refused manager.revision_conflict"),
    "pf003m/update_wrong_problem.json": (P3, ["pf003m/update_c2.json"], "refused manager.problem_mismatch"),
    "pf004b/update_robot_a.json": (P4, [], {"10058_subprob": "patched costs", "1038_rmp": "unchanged none"}),
    # robot A's model with no right-hand side (an MPS with an empty RHS section), and one side of it moved
    "pf004b/update_robot_a_no_sides.json": (P4, [], {"10058_subprob": "recompiled structure", "1038_rmp": "unchanged none"}),
    "pf004b/update_robot_a_range_side.json": (P4, ["pf004b/update_robot_a_no_sides.json"],
                                              {"10058_subprob": "patched sides", "1038_rmp": "unchanged none"}),
    "pf004b/update_robot_a_first_side.json": (P4, ["pf004b/update_robot_a_no_sides.json"],
                                              {"10058_subprob": "patched sides", "1038_rmp": "unchanged none"}),
}

# the seconds a comparison may take, and a small model's revision (a patch of milliseconds)
COMPARE_LIMIT_S = 540.0
EDGE_LIMIT_S = 1.0
# the fixture documents whose comparison is a small model's and must end within EDGE_LIMIT_S
WITHIN_EDGE_LIMIT = ("pf004b/update_robot_a_range_side.json", "pf004b/update_robot_a_first_side.json")

EDGES = os.path.join(FIX, "revision_edges")
# case -> the outcome and class its revision is held to (tests/fixtures/revision_edges/README.md)
EDGE_CASES = {
    "no_rhs": {
        "no_rhs_side": "patched sides",
        "no_rhs_side_unread": "unchanged sides",
        "no_rhs_text_side": "patched sides",
        "no_rhs_ranged": "patched sides",
        "no_rhs_ranged_data": "patched sides",
    },
    "spellings": {
        "mod_coefficient": "recompiled structure",
        "modulo_coefficient": "recompiled structure",
        "quoted_string_index": "patched sides",
    },
}

LEAVES = ("10028_subprob", "10038_subprob", "10048_subprob", "10058_subprob")


def family_expected(change):
    if change == "demand-all":
        return dict((u, "recompiled structure") for u in LEAVES + ("1048_rmp",))
    if change == "prices":
        return {"1038_rmp": "patched costs"}
    cls = {"demand": "sides", "limits": "bounds", "mixed": "bounds+sides"}[change]
    out = {"10028_subprob": "unchanged " + cls, "1048_rmp": "patched " + cls}
    out.update((u, "patched " + cls) for u in LEAVES[1:])
    if change == "mixed":
        out["1038_rmp"] = "patched costs+sides"
    return out


FAMILY_CHANGES = ("demand", "demand-all", "limits", "prices", "mixed")


def run(cmd, cwd=None, limit=None):
    """The command's exit and output; with a limit, a command that has not ended after `limit` seconds is killed and
    answers (None, what it had written)."""
    try:
        p = subprocess.run(cmd, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, universal_newlines=True,
                           timeout=limit)
    except subprocess.TimeoutExpired as late:
        out = late.stdout or ""
        return None, out if isinstance(out, str) else out.decode("utf-8", "replace")
    return p.returncode, p.stdout


def stage_fixture(src, root_model, dest):
    """What the lanes stage: the fixture's models and data, its inner/ directory, the root model as Pf.zpl."""
    os.makedirs(dest)
    for f in sorted(os.listdir(src)):
        if (f.endswith(".zpl") or f.endswith(".data")) and os.path.isfile(os.path.join(src, f)):
            shutil.copy(os.path.join(src, f), dest)
    if os.path.isdir(os.path.join(src, "inner")):
        shutil.copytree(os.path.join(src, "inner"), os.path.join(dest, "inner"))
    if root_model:
        shutil.copy(os.path.join(FIX, root_model), os.path.join(dest, "Pf.zpl"))


def dry_run(pf_app, document, root, units, cwd):
    os.makedirs(cwd, exist_ok=True)
    rc, out = run([pf_app, "--problem", document, "--source-root", root, "--dry-run", "--dump-staging", units], cwd=cwd)
    return rc, out


def refused_for_gpu_alone(rc, out):
    """A dry run that judged the definition refused at submit for one reason alone, that this runtime does not
    execute GPU solvers: exit 4, the line `compatibleWithCurrentRuntime = false`, and each note under it the
    runtime's GPU note."""
    lines = out.splitlines()
    if rc != 4 or "compatibleWithCurrentRuntime = false" not in lines:
        return False
    notes = []
    for line in lines[lines.index("compatibleWithCurrentRuntime = false") + 1:]:
        if not line.startswith("  note:"):
            break
        notes.append(line)
    return bool(notes) and all("does not execute GPU solvers" in n for n in notes)


def staged(rc, out, units):
    """The dry run wrote the revision's staging: it accepted the definition, or refused it for the GPU alone after
    writing the units."""
    if rc == 0:
        return True
    return refused_for_gpu_alone(rc, out) and os.path.isdir(units) and bool(os.listdir(units))


def parse_compare(text):
    """REVISION blocks -> {after dir: ({unit: "<outcome> <class>"}, summary line, [UNIT lines])}."""
    out, cur = {}, None
    for line in text.splitlines():
        if line.startswith("REVISION "):
            cur = line[len("REVISION "):]
            out[cur] = ({}, "", [])
        elif line.startswith("UNIT ") and cur is not None:
            f = line.split()
            kv = dict(x.split("=", 1) for x in f[2:] if "=" in x and not x.startswith("reason="))
            if kv.get("outcome") != "identical":
                out[cur][0][f[1]] = "%s %s" % (kv.get("outcome"), kv.get("class"))
            out[cur][2].append(line)
        elif line.startswith("SUMMARY ") and cur is not None:
            out[cur] = (out[cur][0], line, out[cur][2])
    return out


def check(name, expected, got, summary):
    if "mismatched=0" not in summary or "failed=0" not in summary:
        return "FAIL", "%s: %s" % (name, summary)
    if got != expected:
        return "FAIL", "%s: units %s, expected %s" % (name, json.dumps(got, sort_keys=True), json.dumps(expected, sort_keys=True))
    return "PASS", "%s: %s" % (name, summary[len("SUMMARY "):])


def update_documents():
    found = []
    for dirpath, dirnames, filenames in os.walk(FIX):
        dirnames.sort()
        if os.path.abspath(dirpath).startswith(FAMILIES):
            continue
        for f in sorted(filenames):
            if not f.endswith(".json"):
                continue
            path = os.path.join(dirpath, f)
            try:
                with open(path) as fh:
                    head = fh.read(4096)
                if '"pf.problem_update.v1"' not in head:
                    continue
                if json.load(open(path)).get("schemaVersion") == "pf.problem_update.v1":
                    found.append(os.path.relpath(path, FIX))
            except (ValueError, UnicodeDecodeError):
                continue
    return found


def case_fixtures(pf_app, tool, scratch):
    results = []
    for doc in update_documents():
        if doc not in FIXTURES:
            results.append(("FAIL", "%s: an update document the comparison does not name" % doc))
    for i, (doc, ((base, fixdir, root_model), chain, expected)) in enumerate(sorted(FIXTURES.items())):
        w = os.path.join(scratch, "f%02d" % i)
        root = os.path.join(w, "root")
        stage_fixture(os.path.join(FIX, fixdir), root_model, root)
        before, after = os.path.join(w, "before.json"), os.path.join(w, "after.json")
        rc, out = run([tool, "apply", os.path.join(FIX, base), root, before, after] +
                      [os.path.join(FIX, u) for u in chain + [doc]])
        if isinstance(expected, str):
            code = expected.split()[1]
            ok = rc == 3 and out.startswith("REFUSED apply") and ("[%s]" % code) in out
            results.append(("PASS" if ok else "FAIL", "%s: %s" % (doc, out.strip().splitlines()[-1] if out.strip() else "rc=%d" % rc)))
            continue
        if rc != 0:
            results.append(("FAIL", "%s: apply rc=%d: %s" % (doc, rc, out.strip()[:300])))
            continue
        failed = False
        no_gpu = []
        for side, document in (("before", before), ("after", after)):
            drc, dout = dry_run(pf_app, document, root, os.path.join(w, side), os.path.join(w, "cwd"))
            if not staged(drc, dout, os.path.join(w, side)):
                results.append(("FAIL", "%s: the %s revision's dry run exited %d: %s" % (doc, side, drc, dout.strip()[-300:])))
                failed = True
                break
            if drc != 0:
                no_gpu.append(side)
        if failed:
            continue
        limit = EDGE_LIMIT_S if doc in WITHIN_EDGE_LIMIT else COMPARE_LIMIT_S
        rc, out = run([tool, "compare", os.path.join(w, "before"), os.path.join(w, "after")], limit=limit)
        if rc is None:
            results.append(("FAIL", "%s: the comparison did not end within %g s" % (doc, limit)))
            continue
        parsed = parse_compare(out)
        got, summary, _ = parsed.get(os.path.join(w, "after"), ({}, "", []))
        if rc not in (0, 1) or not summary:
            results.append(("FAIL", "%s: compare rc=%d: %s" % (doc, rc, out.strip()[-300:])))
            continue
        verdict, detail = check(doc, expected, got, summary)
        if no_gpu:
            detail += " (this runtime does not execute GPU solvers: the %s revision's dry run refused it after writing" \
                      " its staging, which is compared)" % " and ".join(no_gpu)
        results.append((verdict, detail))
    return results


def case_families(pf_app, tool, scratch):
    results = []
    instances = sorted(d for d in os.listdir(FAMILIES) if os.path.isdir(os.path.join(FAMILIES, d)))
    if len(instances) != 2:
        return [("FAIL", "tests/fixtures/revision_patch holds %d instances, not the two" % len(instances))]
    for inst in instances:
        w = os.path.join(scratch, inst)
        root = os.path.join(w, "root")
        shutil.copytree(os.path.join(FAMILIES, inst), root)
        docs = [f for f in os.listdir(root) if f.endswith(".problem.json")]
        base = docs[0][:-len(".problem.json")]
        shutil.copy(os.path.join(root, base + ".zpl"), os.path.join(root, "Pf.zpl"))
        document = os.path.join(root, docs[0])
        afters, failed = [], False
        for change in FAMILY_CHANGES:
            upd = os.path.join(root, "revision_%s.update.json" % change)
            before, after = os.path.join(w, "before.json"), os.path.join(w, "after_%s.json" % change)
            rc, out = run([tool, "apply", document, root, before, after, upd])
            if rc != 0:
                results.append(("FAIL", "%s %s: apply rc=%d: %s" % (inst, change, rc, out.strip()[:300])))
                failed = True
                break
            drc, dout = dry_run(pf_app, after, root, os.path.join(w, "after_" + change), os.path.join(w, "cwd"))
            if drc != 0:
                results.append(("FAIL", "%s %s: the dry run exited %d: %s" % (inst, change, drc, dout.strip()[-300:])))
                failed = True
                break
            afters.append(os.path.join(w, "after_" + change))
        if failed:
            continue
        drc, dout = dry_run(pf_app, os.path.join(w, "before.json"), root, os.path.join(w, "before"), os.path.join(w, "cwd"))
        if drc != 0:
            results.append(("FAIL", "%s: the base revision's dry run exited %d: %s" % (inst, drc, dout.strip()[-300:])))
            continue
        rc, out = run([tool, "compare", os.path.join(w, "before")] + afters, limit=COMPARE_LIMIT_S)
        if rc is None:
            results.append(("FAIL", "%s: the comparison did not end within %g s" % (inst, COMPARE_LIMIT_S)))
            continue
        parsed = parse_compare(out)
        for change, after in zip(FAMILY_CHANGES, afters):
            got, summary, _ = parsed.get(after, ({}, "", []))
            if not summary:
                results.append(("FAIL", "%s %s: compare rc=%d: %s" % (inst, change, rc, out.strip()[-300:])))
                continue
            results.append(check("%s %s" % (inst, change), family_expected(change), got, summary))
    return results


def case_edges(group, tool):
    """Each small model of the group: its revision patched and compiled, held to its outcome, its class and the limit."""
    results = []
    named = set(c for cases in EDGE_CASES.values() for c in cases)
    for d in sorted(os.listdir(EDGES)):
        if os.path.isdir(os.path.join(EDGES, d)) and d not in named:
            results.append(("FAIL", "%s: a model under tests/fixtures/revision_edges the comparison does not name" % d))
    for name, expected in sorted(EDGE_CASES[group].items()):
        base = os.path.join(EDGES, name)
        rc, out = run([tool, "probe", "m.zpl", os.path.join(base, "before"), os.path.join(base, "after")], limit=EDGE_LIMIT_S)
        if rc is None:
            results.append(("FAIL", "%s: the patch did not end within %g s" % (name, EDGE_LIMIT_S)))
            continue
        line = next((x for x in out.splitlines() if x.startswith("PROBE ")), "")
        kv = dict(x.split("=", 1) for x in line.split()[1:] if "=" in x and not x.startswith("reason="))
        got = "%s %s" % (kv.get("outcome"), kv.get("class"))
        matched = kv.get("match") == ("-" if expected.startswith("recompiled") else "yes")
        ok = rc == 0 and got == expected and matched
        results.append(("PASS" if ok else "FAIL",
                        "%s: %s%s" % (name, line[len("PROBE "):] if line else "rc=%s: %s" % (rc, out.strip()[-300:]),
                                      "" if ok else " (expected %s)" % expected)))
    return results


def main(argv):
    if len(argv) != 3 or argv[0] not in ("fixtures", "families", "no_rhs", "spellings"):
        sys.stderr.write("usage: pf_PatchedRevision_Tests.py fixtures|families|no_rhs|spellings <pf_App> <pf_ZimplPatchCompare>\n")
        return 2
    case, pf_app, tool = argv[0], os.path.abspath(argv[1]), os.path.abspath(argv[2])
    if case in EDGE_CASES:
        results = case_edges(case, tool)
        for verdict, detail in results:
            print("%s %s" % (verdict, detail))
        bad = [r for r in results if r[0] != "PASS"]
        print("%s %s: %d cases, %d failed" % ("PASS" if not bad else "FAIL", case, len(results), len(bad)))
        return 1 if bad else 0
    scratch = tempfile.mkdtemp(prefix="pf_patched_revision.")
    results = (case_fixtures if case == "fixtures" else case_families)(pf_app, tool, scratch)
    for verdict, detail in results:
        print("%s %s" % (verdict, detail))
    bad = [r for r in results if r[0] != "PASS"]
    print("%s %s: %d cases, %d failed" % ("PASS" if not bad else "FAIL", case, len(results), len(bad)))
    if bad:
        print("scratch kept: %s" % scratch)
        return 1
    shutil.rmtree(scratch, ignore_errors=True)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
