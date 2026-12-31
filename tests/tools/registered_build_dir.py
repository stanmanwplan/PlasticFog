#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
"""Reads a build directory's registered tests back (ctest --show-only=json-v1) and fails when one of them does not carry
PF_BUILD_DIR=<that directory> in its environment: a lane or a constellation test without it stages its services from
<tree>/build, whatever directory ctest is started in.
  registered_build_dir.py <build directory>"""
import json, os, subprocess, sys

build = os.path.realpath(sys.argv[1])
listing = subprocess.run(["ctest", "--test-dir", build, "--show-only=json-v1"], capture_output=True, text=True)
if listing.returncode != 0:
    sys.exit("FAIL  ctest --show-only ended with status %d: %s" % (listing.returncode, listing.stderr.strip()[:300]))
tests = json.loads(listing.stdout).get("tests") or []
want = "PF_BUILD_DIR=" + build
missing = []
for test in tests:
    environment = []
    for prop in test.get("properties") or []:
        if prop.get("name") == "ENVIRONMENT":
            environment = prop.get("value") or []
    named = [e for e in environment if e.startswith("PF_BUILD_DIR=")]
    if not named or os.path.realpath(named[-1].split("=", 1)[1]) != build:
        missing.append(test.get("name"))
print("registered tests: %d; without %s: %d" % (len(tests), want, len(missing)))
if not tests:
    sys.exit("FAIL  no test is registered in %s" % build)
if missing:
    sys.exit("FAIL  %d test(s) would stage another build's binaries: %s" % (len(missing), ", ".join(missing[:12])))
print("PASS  every registered test runs the binaries of %s" % build)
