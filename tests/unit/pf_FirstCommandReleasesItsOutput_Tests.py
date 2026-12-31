#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_FirstCommandReleasesItsOutput_Tests.py -- the first pf command of a new home, piped into another program, ends:
# the conductor it starts does not hold the pipe. A home with no .plasticfog directory; `pf ping` with a socket in a
# directory that does not exist yet, its output read through a pipe to its end; the conductor's log is beside the
# socket; the conductor is stopped after.
#   pf_FirstCommandReleasesItsOutput_Tests.py <pf>

import os
import subprocess
import sys
import tempfile
import time

pf = sys.argv[1]
fail = 0


def check(ok, what):
    global fail
    print(("ok    " if ok else "FAIL  ") + what)
    fail += 0 if ok else 1


with tempfile.TemporaryDirectory(prefix="pf_first_command_") as d:
    home = os.path.join(d, "home")
    os.mkdir(home)
    sock = os.path.join(d, "not_yet", "conductor.sock")
    env = dict(os.environ, HOME=home)
    own = [pf, "--socket", sock, "--catalog-db", os.path.join(d, "catalog.sqlite"), "--run-root", os.path.join(d, "runs")]
    started = time.monotonic()
    ping = subprocess.Popen(own + ["ping"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env)
    try:
        out, _ = ping.communicate(timeout=60)
        ended = True
    except subprocess.TimeoutExpired:
        # the conductor the command started holds the pipe: the command is ended and the pipe left, never read to its end
        ping.kill()
        ping.wait()
        out = b""
        ended = False
    took = time.monotonic() - started
    print("first ping: ended=%s in %.1f s: %s" % (ended, took, out.decode(errors="replace").strip()[-200:]))
    check(ended and took < 60, "the first command's output, read through a pipe, ends")
    check(os.path.exists(sock + ".log"), "the conductor's log is beside its socket")
    subprocess.run(own + ["conductor", "stop"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=env, timeout=60)
print("PASS" if not fail else "FAIL (%d)" % fail)
sys.exit(1 if fail else 0)
