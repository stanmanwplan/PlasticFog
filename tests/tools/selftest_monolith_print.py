#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************

import pathlib as pf_pathlib
import re as pf_re
import subprocess as pf_subprocess
import sys as pf_sys
import tempfile as pf_tempfile

pf_root = (pf_pathlib.Path(pf_sys.argv[1]) if len(pf_sys.argv) > 1
           else pf_pathlib.Path(__file__).resolve().parents[2])


def pf_executable(pf_path, pf_content):
    pf_path.write_text(pf_content)
    pf_path.chmod(0o755)


pf_cases = (
    ("positive_rounding", "0.00000001", "0.000000006", "0.000000006", 0, "agree=yes solver=highs"),
    ("negative_rounding", "-0.00000001", "-0.000000006", "-0.000000006", 0, "agree=yes solver=highs"),
    ("small_disagreement", "0.00000001", "0.000000026", "0.000000026", 1, "disagree on ONE lp file"),
    ("cbc_only", "0.00000001", None, "0.000000006", 1, "agree=unproven"),
    ("ordinary_equal", "117646.00000000", "117646", "117646", 0, "agree=yes solver=cbc"),
    ("ordinary_different", "117646.00000000", "117647", "117647", 1, "disagree on ONE lp file"),
    ("adhoc_precise", "0.00000001", "0.000000006", None, 0, "monolith=0.000000006 solver=highs"),
    ("adhoc_cbc_only", "0.00000001", None, None, 0, "monolith=unknown solver=cbc"),
    ("adhoc_ordinary", "117646.00000000", "117646", None, 0, "monolith=117646.00000000 solver=cbc"),
)
pf_failed = 0
with pf_tempfile.TemporaryDirectory(prefix="pf_monolith_print_") as pf_tmp:
    pf_dir = pf_pathlib.Path(pf_tmp)
    (pf_dir / "source").mkdir()
    (pf_dir / "document.json").write_text("{}")
    pf_lane_text = (pf_root / "tests/e2e/run_document.sh").read_text()
    pf_agree_match = pf_re.search(r"(?ms)^agree_verdict\(\) \{.*?^\}", pf_lane_text)
    if pf_agree_match is None:
        raise RuntimeError("agree_verdict function was not found")
    (pf_dir / "pf_agree.sh").write_text(pf_agree_match.group(0)
                                           + '\nagree_verdict "$1" "$2" "$3"\n')
    pf_executable(pf_dir / "pf_app", """#!/usr/bin/env python3
import sys as pf_sys
from pathlib import Path as pf_Path
pf_Path(pf_sys.argv[pf_sys.argv.index("--monolith") + 1]).write_text("minimize cost: 0;\\n")
""")
    pf_executable(pf_dir / "pf_zimpl", """#!/usr/bin/env python3
from pathlib import Path as pf_Path
pf_Path("m.lp").write_text("Minimize\\n obj: 0\\nEnd\\n")
""")
    for pf_label, pf_cbc, pf_highs, pf_oracle, pf_rc, pf_marker in pf_cases:
        pf_executable(pf_dir / "pf_cbc", "#!/usr/bin/env python3\n"
                      "print('Result - Optimal solution found')\n"
                      "print('Objective value: " + pf_cbc + "')\n")
        if pf_highs is not None:
            pf_executable(pf_dir / "pf_highs", "#!/usr/bin/env python3\n"
                          "print('Model status : Optimal')\n"
                          "print('Objective value : " + pf_highs + "')\n")
        pf_highs_path = pf_dir / ("pf_highs" if pf_highs is not None else "pf_absent")
        pf_args = [
            "bash", str(pf_root / "tests/tools/monolith_oracle.sh"),
            "--pf-app", str(pf_dir / "pf_app"), "--zimpl", str(pf_dir / "pf_zimpl"),
            "--cbc", str(pf_dir / "pf_cbc"), "--highs", str(pf_highs_path),
            "--document", str(pf_dir / "document.json"), "--source-root", str(pf_dir / "source"),
            "--workdir", str(pf_dir / "work"), "--label", pf_label]
        if pf_oracle is not None:
            pf_args += ["--oracle", pf_oracle]
        pf_result = pf_subprocess.run(pf_args, capture_output=True, text=True, timeout=20)
        pf_ok = pf_result.returncode == pf_rc and pf_marker in pf_result.stdout
        print(pf_label, "expected_rc=" + str(pf_rc), "actual_rc=" + str(pf_result.returncode),
              "expected_marker=" + pf_marker, "matched=" + str(int(pf_ok)), sep="\t")
        if not pf_ok:
            print(pf_result.stdout + pf_result.stderr)
            pf_failed += 1
        if pf_label in ("adhoc_precise", "adhoc_cbc_only"):
            pf_match = pf_re.search(r"monolith=(\S+)", pf_result.stdout)
            pf_value = pf_match.group(1) if pf_match is not None else "missing"
            for pf_run, pf_expected_agreement in (
                    ("0.000000006", "yes" if pf_highs is not None else "unproven"),
                    ("0.00000001", "no" if pf_highs is not None else "unproven")):
                pf_agreement = pf_subprocess.run([
                    "bash", str(pf_dir / "pf_agree.sh"), "optimal", pf_run, pf_value],
                    capture_output=True, text=True, timeout=5)
                pf_actual_agreement = pf_agreement.stdout.strip()
                print(pf_label, "run=" + pf_run, "monolith=" + pf_value,
                      "expected=" + pf_expected_agreement, "actual=" + pf_actual_agreement, sep="\t")
                pf_failed += pf_actual_agreement != pf_expected_agreement
raise SystemExit(1 if pf_failed else 0)