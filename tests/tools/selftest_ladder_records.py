#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************

import json as pf_json
import os as pf_os
import pathlib as pf_pathlib
import shutil as pf_shutil
import subprocess as pf_subprocess
import sys as pf_sys
import tempfile as pf_tempfile

pf_root = (pf_pathlib.Path(pf_sys.argv[1]) if len(pf_sys.argv) > 1
           else pf_pathlib.Path(__file__).resolve().parents[2])


def pf_executable(pf_path, pf_content):
    pf_path.write_text(pf_content)
    pf_path.chmod(0o755)


pf_failed = 0
with pf_tempfile.TemporaryDirectory(prefix="pf_ladder_records_") as pf_tmp:
    for pf_case in ("truncated", "valid", "recorded_negative"):
        pf_dir = pf_pathlib.Path(pf_tmp) / pf_case
        for pf_name in ("tests/tools/bhs", "tests/tools/proof", "tests/fixtures/bhs/d2-a", "mockbin"):
            (pf_dir / pf_name).mkdir(parents=True, exist_ok=True)
        for pf_name in ("tests/tools/bhs/run_ladder.sh", "tests/tools/bhs/table.py",
                        "tests/tools/proof/ladder_check.sh", "tests/tools/proof/ladder_normalize.py"):
            pf_shutil.copyfile(pf_root / pf_name, pf_dir / pf_name)
            (pf_dir / pf_name).chmod(0o755)
        (pf_dir / "tests/fixtures/bhs/d2-a/expected.json").write_text("{}\n")
        pf_record = {"config_id": "d2-a", "depth": 2, "kind": "solve",
                     "outcome": "WRONG-OBJECTIVE" if pf_case == "recorded_negative" else "SOLVE-MATCH",
                     "objective_dist": "7", "objective_oracle": "7", "objective_hand": "7",
                     "status": "optimal", "wall_s": 1, "refusal_code_expected": "-",
                     "refusal_code_got": "-", "leaks": "none", "notes": ""}
        pf_line = pf_json.dumps(pf_record)
        (pf_dir / "tests/fixtures/bhs/RESULTS.jsonl").write_text(pf_line + "\n")
        (pf_dir / "tests/fixtures/bhs/RESULTS.md").write_text("tracked table\n")
        pf_reply = '{"config_id":"d2-a"' if pf_case == "truncated" else pf_line
        pf_child_rc = 0 if pf_case == "valid" else 1
        pf_executable(pf_dir / "tests/tools/bhs/run_config.sh",
                      "#!/usr/bin/env python3\nprint(" + repr(pf_reply) + ")\nraise SystemExit(" + str(pf_child_rc) + ")\n")
        pf_executable(pf_dir / "mockbin/pgrep", "#!/usr/bin/env bash\nexit 1\n")
        for pf_args in (("git", "init", "-q"), ("git", "add", "."),
                        ("git", "-c", "user.name=Selftest", "-c", "user.email=selftest@example.invalid",
                         "commit", "-qm", "fixture")):
            pf_subprocess.run(pf_args, cwd=pf_dir, check=True, capture_output=True)
        pf_env = pf_os.environ.copy()
        pf_env["PATH"] = str(pf_dir / "mockbin") + pf_os.pathsep + pf_env["PATH"]
        pf_work = pf_pathlib.Path(pf_tmp) / (pf_case + "_work")
        pf_result = pf_subprocess.run([
            "bash", str(pf_dir / "tests/tools/proof/ladder_check.sh"), str(pf_work)],
            cwd=pf_dir, env=pf_env, capture_output=True, text=True, timeout=20)
        pf_expected = 1 if pf_case == "truncated" else 0
        pf_ok = pf_result.returncode == pf_expected
        if pf_case == "truncated":
            pf_log = (pf_work / "ladder.log").read_text()
            pf_ok = pf_ok and "ran 0 of 1 selected configuration(s); 1 could not be run" in pf_log
        print(pf_case, "expected_rc=" + str(pf_expected),
              "actual_rc=" + str(pf_result.returncode), "matched=" + str(int(pf_ok)), sep="\t")
        if not pf_ok:
            print(pf_result.stdout + pf_result.stderr)
            pf_failed += 1
raise SystemExit(1 if pf_failed else 0)