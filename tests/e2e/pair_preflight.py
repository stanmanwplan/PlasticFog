#!/usr/bin/env python3
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pair_preflight.py -- PF_E2E_PAIR_PREFLIGHT: IS EVERY PARENT-CHILD PAIR CONNECTED BOTH WAYS?
#
# A master prices a child over two TCP links of OpenDDS's transport, one opened by each process toward the other's
# listener. A permanent pair miss is a pair that holds at most one of the two, and a K = 64
# stand-up across two hosts can meet one (a feeder with no connection to one of its leaves, the leaf's own connection to
# the feeder in place). The services' own repair (pf.hosting.pair_repair) acts at the first request, inside the submission. This
# reads the socket tables BEFORE the submission and names the pairs that lack a link, so that run_document.sh can
# have the child restarted (its own restart watcher's path) while nothing has been asked yet.
#
#   pair_preflight.py <document> <derived plan> <workdir> [--test <child name>]
#
# THE PAIRS. (1) One per boundary: (the parent's master service, the child's master service when the child is a mid,
# else its leaf service): a price travels on it. (2) One per service: (the OverallProblem service, that master or
# leaf): its MODULE travels on it. The second kind matters because a stand-up of 82 services can leave the OverallProblem
# service with no link to one leaf: the module's own gate names it thirty seconds into the submission
# (transport.module_unmatched) and the submission ended there; nothing had read that pair before it.
#
# READS: the document's boundaries (parent node -> child nodes) and the derived plan's SERVICE rows (directory name,
# service id, node, role, level): the pair of a boundary is (the parent's master service, the child's master service
# when the child is a mid, else its leaf service); <workdir>/pids (name pid, the last line of a name is the live
# one) and <workdir>/pids.remote (name host pid); the socket tables <workdir>/hostmap/<host>.sockets, one per host
# (`local` and each remote host), as `ss -Htanp` prints them for that host's PlasticFog processes.
# A pair is COMPLETE when the parent's process holds an established connection to a listener of the child's process
# and the child's process holds one to a listener of the parent's.
#
# PRINTS: one `PAIRS total= complete= missing=` line, then one `MISSING parent=<name> parent_id= child=<name>
# child_id= kind=<leaf|master> lacks=<parent_to_child|child_to_parent|both|process>` line per incomplete pair.
# Exit 0 when every pair is complete, 1 when one is not, 2 on a usage or input error. --test <child name>: that
# child's pair is reported missing whatever the tables say (a test hook: the restart path on a healthy tree).

import json
import os
import re
import sys


def main(argv):
    if len(argv) < 4:
        sys.stderr.write("usage: pair_preflight.py <document> <derived plan> <workdir> [--test <child name>]\n")
        return 2
    doc_path, plan_path, workdir = argv[1], argv[2], argv[3]
    test = argv[argv.index("--test") + 1] if "--test" in argv else None
    with open(doc_path) as h:
        topo = json.load(h).get("topology") or {}
    # the plan: node -> its master's directory name and id, and its leaf's
    master, leaf, sid = {}, {}, {}
    for ln in open(plan_path):
        if not ln.startswith("SERVICE="):
            continue
        name, s, node, role, _model, _lvl = ln.rstrip("\n")[len("SERVICE="):].split("\t")
        sid[name] = int(s)
        (master if name.startswith("rmp") else leaf)[node] = name
    pairs = []
    for b in (topo.get("boundaries") or {}).values():
        p = master.get(b.get("parentNodeId") or "")
        for c in (b.get("childNodeIds") or ([b["childNodeId"]] if b.get("childNodeId") else [])):
            cn = master.get(c) or leaf.get(c)
            if p and cn:
                pairs.append((p, cn))
    # the distribution pairs: the OverallProblem service with every master and every leaf (its module travels there)
    for name in sorted(sid, key=lambda n: (not n.startswith("rmp"), len(n), n)):
        pairs.append(("ovr", name))
    # the processes: name -> (host, pid)
    proc = {}
    try:
        for ln in open(os.path.join(workdir, "pids")):
            a = ln.split()
            if len(a) == 2:
                proc[a[0]] = ("local", a[1])
    except OSError:
        pass
    try:
        for ln in open(os.path.join(workdir, "pids.remote")):
            a = ln.split()
            if len(a) == 3:
                proc[a[0]] = (a[1], a[2])
    except OSError:
        pass
    # the socket tables: per host, pid -> its listening ports; pid -> the (peer address, peer port) of its connections
    listen, conn, addrs = {}, {}, {}
    hm = os.path.join(workdir, "hostmap")
    for f in sorted(os.listdir(hm)) if os.path.isdir(hm) else []:
        if not f.endswith(".sockets"):
            continue
        host = f[:-len(".sockets")]
        L, C, A = {}, {}, set()
        for ln in open(os.path.join(hm, f), errors="replace"):
            m = re.match(r"(LISTEN|ESTAB)\s+\d+\s+\d+\s+(\S+):(\d+)\s+(\S+):(\S+)\s+users:\(\(\"[^\"]+\",pid=(\d+)", ln)
            if not m:
                continue
            st, la, lp, pa, pp, pid = m.groups()
            if st == "LISTEN":
                L.setdefault(pid, set()).add(lp)
            else:
                C.setdefault(pid, set()).add((pa, pp))
                A.add(la)
        listen[host], conn[host], addrs[host] = L, C, A

    def linked(a, b):
        """does a's process hold a connection to a listener of b's process?"""
        (ha, pa), (hb, pb) = proc[a], proc[b]
        ports = listen.get(hb, {}).get(pb, set())
        for (peer_addr, peer_port) in conn.get(ha, {}).get(pa, set()):
            # a port number alone could name a listener of another host (each host draws its ports from the same
            # range): the peer address must be one b's host uses
            if peer_port in ports and (not addrs.get(hb) or peer_addr in addrs[hb]):
                return True
        return False

    missing = []
    for p, c in pairs:
        kind = "master" if c.startswith("rmp") else "leaf"
        if p not in proc or c not in proc:
            missing.append((p, c, kind, "process"))
            continue
        down, up = linked(p, c), linked(c, p)
        if test and c == test:
            down = False
        if not (down and up):
            missing.append((p, c, kind, "both" if not (down or up) else ("parent_to_child" if not down else "child_to_parent")))
    print("PAIRS total=%d complete=%d missing=%d" % (len(pairs), len(pairs) - len(missing), len(missing)))
    for p, c, kind, lacks in missing:
        print("MISSING parent=%s parent_id=%d child=%s child_id=%d kind=%s lacks=%s" % (p, sid.get(p, 0), c, sid.get(c, 0), kind, lacks))
    return 1 if missing else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
