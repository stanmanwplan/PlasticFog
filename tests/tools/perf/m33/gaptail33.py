#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
"""THE TRAJECTORY'S CLOCK (tools only). With no record of the root's incumbent and bound per round with a
timestamp: `phase=master` has a monotonic stamp and the master's value only; PF_TEST_GAP_TRACE event=node has the bound and
incumbent and no stamp. The streams are line-buffered (run_document.sh: stdbuf -oL), so this reader beside a run stamps
them as they arrive, within its poll of 0.25 s.
    gaptail33.py <label>
Reads work/<label>/run/rmp.out and rmp.err, writes evidence/<label>/rootstamp.tsv.gz: t_epoch_s <TAB> line. Leaves when the
workdir's run directory has come and gone, or at SIGTERM; never touches the run."""
import gzip, os, re, signal, sys, time

M = (os.environ.get("PF_E2E_M33_DIR") or sys.exit("%s: PF_E2E_M33_DIR names the measurement's directory" % os.path.basename(__file__)))
lbl = sys.argv[1]
R = os.path.join(M, "work", lbl, "run")
OUTP = os.path.join(M, "evidence", lbl, "rootstamp.tsv.gz")
OK = re.compile(rb"PF_TEST_GAP_TRACE event=(node |campaign_end)|PF_ORACLE_INTEGER event=(mip|round_zero|campaign)|PF_ORACLE_STEP event=(seed|campaign)|PF_TRUE_BOUND published"
                rb"|PF_ERROR_BOUND event=running|PF_ROOT_BUDGET event=budget_hit|PF_WINDOW_EXIT event=|PF_POINT_ACCEPT event=(incumbent_accepted|incumbent_refused|published)|PF_EXACT_INCUMBENT|phase=master;")
stop = [False]
signal.signal(signal.SIGTERM, lambda *_: stop.__setitem__(0, True))
os.makedirs(os.path.dirname(OUTP), exist_ok=True)
out = gzip.open(OUTP, "wb", compresslevel=1)
files = {"rmp.out": [None, b""], "rmp.err": [None, b""]}
seen = False
t_begin = time.time()
n = 0
while not stop[0]:
    if os.path.isdir(R):
        seen = True
    elif seen:
        break
    elif time.time() - t_begin > 3000:
        break
    for name, st in files.items():
        p = os.path.join(R, name)
        if st[0] is None:
            try:
                st[0] = open(p, "rb")
            except OSError:
                continue
        data = st[0].read()
        if not data:
            continue
        now = time.time()
        buf = st[1] + data
        lines = buf.split(b"\n")
        st[1] = lines.pop()
        for ln in lines:
            if OK.search(ln):
                out.write(b"%.3f\t" % now + ln[:2000] + b"\n")
                n += 1
    if n and n % 50 == 0:
        out.flush()
    time.sleep(0.25)
out.close()
