#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_AppUsage_Tests.py -- pf_App answers a command line it cannot use with its usage: with no arguments, with a mistyped
# option, and with only DDS options, it prints the usage on stderr and exits 4 (the command line is wrong), in a directory
# holding none of the files a run reads, and it starts nothing; --help prints the usage and exits 0; `--demo` alone
# reaches the built-in demonstration, which in that directory stops at its first file, its service id.
#   pf_AppUsage_Tests.py <pf_App>

import os
import subprocess
import sys
import tempfile

pf_Failures = 0


def pf_Check(pf_Holds, pf_What, pf_Detail):
    global pf_Failures
    if pf_Holds:
        print("PASS  " + pf_What)
        return
    pf_Failures += 1
    print("FAIL  " + pf_What + "\n" + pf_Detail)


def pf_Run(pf_App, pf_Arguments):
    with tempfile.TemporaryDirectory(prefix="pf_app_usage_") as pf_Empty:
        pf_Done = subprocess.run([pf_App] + pf_Arguments, cwd=pf_Empty, capture_output=True, text=True, timeout=60,
                                 stdin=subprocess.DEVNULL)
    pf_Detail = "  exit=%d\n  stdout:\n%s\n  stderr:\n%s" % (pf_Done.returncode, pf_Done.stdout[:1500],
                                                          pf_Done.stderr[:1500])
    return pf_Done, pf_Detail


def main():
    if len(sys.argv) != 2:
        print("usage: pf_AppUsage_Tests.py <pf_App>")
        return 2
    pf_App = os.path.abspath(sys.argv[1])

    pf_Done, pf_Detail = pf_Run(pf_App, [])
    pf_Check(pf_Done.returncode == 4 and pf_Done.stderr.startswith("Usage: pf_App --problem <file.json>")
             and pf_Done.stdout == "",
             "pf_App with no arguments prints its usage and exits 4", pf_Detail)

    pf_Done, pf_Detail = pf_Run(pf_App, ["--problme", "radio.problem.json"])
    pf_Check(pf_Done.returncode == 4
             and pf_Done.stderr.startswith("Unknown or incomplete argument: --problme\n")
             and "Usage: pf_App --problem <file.json>" in pf_Done.stderr and pf_Done.stdout == "",
             "a mistyped option is named, the usage printed, and pf_App exits 4", pf_Detail)

    pf_Done, pf_Detail = pf_Run(pf_App, ["-DCPSDebugLevel", "0"])
    pf_Check(pf_Done.returncode == 4 and pf_Done.stderr.startswith("Usage: pf_App --problem <file.json>"),
             "only DDS options and no --problem: the usage, exit 4", pf_Detail)

    pf_Done, pf_Detail = pf_Run(pf_App, ["--help"])
    pf_Check(pf_Done.returncode == 0 and pf_Done.stderr.startswith("Usage: pf_App --problem <file.json>"),
             "--help prints the usage and exits 0", pf_Detail)

    pf_Done, pf_Detail = pf_Run(pf_App, ["--demo"])
    pf_Check(pf_Done.returncode == 1 and "could not read its own service ID" in pf_Done.stderr
             and "Usage: pf_App" not in pf_Done.stderr,
             "--demo reaches the built-in demonstration (here it stops at its service-ID file, exit 1)", pf_Detail)

    print("ALL PASS" if pf_Failures == 0 else "FAILURES")
    return 0 if pf_Failures == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
