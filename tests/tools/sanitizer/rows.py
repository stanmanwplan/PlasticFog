#!/usr/bin/env python3
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# rows.py -- map every classified report to one signature row of the
# sanitizer signature table, and print the table.
#
# No rule is keyed on a source line number: a rule that named a line would turn
# its row into a U?? row at the first edit above that line. Each is keyed on the
# function (or the constructed type) instead -- N01 also on "direct", since
# the commands inside its leaked pf_Commands are indirect leaks a few lines
# lower that the table counts in K14. Over the 27,755 saved reports the table
# is built from (r_asan.json and r_tsan.json) every report maps to the same
# row under these rules as under line-keyed ones.
#
# The row ids are the table's (K01..K15 known, N01..N07 new, V01..V03 vendor,
# X2 and K07b/K07c below). A report no rule maps prints as a U?? row: that is
# the classifier saying "this is a signature the table does not have",
# which is exactly what a GREEN's "no new row" check looks for.
#
# Usage (normally through classify.sh):
#   rows.py [--first <appendix.md>] <file-or-dir>...
#
# Output, one TSV line per row, sorted by row id:
#   row  label  sanitizer  kind  top-in-tree-frame  count  files=N  bytes=N
# where kind and frame are the row's most frequent (kind, frame) pair; then a
# TOTAL line. --first also writes each row's first occurrence in full.

import collections
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import classify  # noqa: E402

DDS = ('pf_Participant', 'pf_Topic', 'pf_FilteredTopic', 'pf_Publisher', 'pf_Subscriber', '_Writer.cpp',
       '_Reader.cpp', 'pf_Constructs_Courier', 'pf_Child_Status_Listener', 'pf_Domain')


def row(r):
    k = r['kind']
    w = r['where']
    top = w[2]
    t = r['text']
    if k.startswith('ASan heap-use-after-free') and 'runSymphony' in w[1]: return 'K01 C0-002 (ASan)'
    if k.startswith('TSan heap-use-after-free') and 'runSymphony' in w[1]: return 'K02 C0-002 (TSan)'
    if k.startswith('ASan alloc-dealloc-mismatch') and 'pf_FarkasRayFromSolver' in w[1] and 'pf_BendersCuts.cpp:' in top: return 'K03 C0-003/AO-001'
    if 'not a valid value for type' in k and 'MessengerC.h' in top: return 'K04 C0-007'
    if 'signed integer overflow' in k and 'Time_Value.inl:332' in top: return 'K05 C0-008'
    if k.startswith('TSan data race') and 'pf_HandleStopSignal' in w[1]: return 'K06 C0-004'
    if k.startswith('TSan heap-use-after-free') and 'App_Register_Service.cpp:' in top: return 'K07 C0-010 (heap-use-after-free)'
    if k.startswith('TSan destroy of a locked mutex'): return 'K08 C0-010 (destroy of a locked mutex)'
    if k.startswith('TSan unlock of an unlocked mutex'): return 'K09 C0-010 (unlock of an unlocked mutex)'
    if 'lock-order-inversion' in k:
        return 'N06 NEW lock-order-inversion in pf_Commands::publish on a DDS thread' if ('pf_Commands.cpp:' in top and 'pf_Commands::publish' in w[1]) else 'K10 C0-011'
    if k.startswith('TSan data race') and 'pf_Utilize.cpp:' in top and 'setUtilizeMap' in t and 'getUtilizeMap' in t: return 'K15 AF-004'
    if k.startswith('TSan data race') and 'pf_ZimplSeam.cpp:' in top and 'xsputn' in w[1]: return 'N05 NEW pf_ZimplSeam stdout-buffer swap race'
    if k.startswith('TSan data race') and w[0] in ('vendor', 'tree-location-only'): return 'V01 VENDOR vendor-only data race, no in-tree frame (its HiGHS worker-pool reports, C0-022, were 0 against the instrumented HiGHS at TSAN-V)'
    if k.startswith('TSan data race') and 'pf_EngineHighs_' in top: return 'N07 NOT-REPRODUCED C0-022 HiGHS teardown race in the HiGHS engine unit tests (0 against the TSan-instrumented HiGHS, TSAN-V)'
    # Three more keys, each taking only reports the rules above leave to U??:
    # X2 is a closed race, kept so a recurrence is named; K07b is the
    # heap-use-after-free on a pf_App --command client; V03 is a vendor TAO
    # race, in every process it has been seen in.
    if k.startswith('TSan data race') and '~pf_Rmp_Module' in w[1] and ('releaseModules' in t or 'setupRmp' in t) and ('blockForChildService' in t or 'onChildStatusArrived' in t): return 'X2 CLOSED X2 (AF-003, C0-005, C0-006, C0-012) module deleted under the DDS thread\'s map copy (SEAM-1b; seam1b Q3, TSAN-V)'
    if k.startswith('TSan heap-use-after-free') and 'runCommand' in w[1] and 'pf_Submit_Flow.cpp:' in top and 'PF_COMMANDSTypeSupportImpl::create_datawriter' in t: return 'K07b C0-023 the K07 shape on a pf_App --command client (seam1c Q2, TSAN-V)'
    if k.startswith('TSan heap-use-after-free') and 'runUpdate' in w[1] and 'pf_Submit_Flow.cpp:' in top and 'PF_COMMANDSTypeSupportImpl::create_datawriter' in t: return 'K07c C0-010 the K07 shape on a pf_App --update client, free and use on an OpenDDS thread (B103; hygiene1 HY-10 f)'
    if k.startswith('TSan data race') and 'TAO_Synch_Reply_Dispatcher::~TAO_Synch_Reply_Dispatcher' in t: return 'V03 VENDOR C0-024 a TAO reply dispatcher frees against an InfoRepo call (col0f3 Q2, seam1e Q1, TSAN-V)'
    if k.startswith('LSan'):
        if w[0] == 'vendor': return 'V02 VENDOR vendor-only leak stacks'
        f = top.split(':')[0]
        if 'pf_RegService_Commands_Listener.cpp' in f or f == 'pf_Service.cpp': return 'K11 AF-005'
        if 'actionPackageSubprobSolutionForRmp' in w[1] or 'pf_SubprobSolution.h' in f: return 'K13 AF-015'
        if k == 'LSan direct leak' and 'runSubproblemSolve' in w[1] and 'pf_SubprobService_Solver_Manager.cpp:' in top: return 'N01 NEW pf_Commands per subproblem solve'
        if 'pf_SubprobService_Subprob_Listener' in t: return 'N02 NEW pf_DataCollection_Module per SUBPROB_MODULE sample'
        if 'reconstructGraph' in t: return 'K12 AF-006'
        # K14: the Register's publish blocks (register_instance under the
        # TRANSIENT_LOCAL PF_COMMANDS writer), on the listener or -- where the
        # UTILIZE publish runs on the service's main thread -- carrying `main
        # App_Register_Service.cpp` instead of the listener frame.
        if 'pf_Commands::publish' in t and ('pf_RegService_Commands_Listener' in t or re.search(r' in main \S*App_Register_Service\.cpp:\d+', t)): return 'K14 C0-009'
        if 'pf_ResourceAllocation_Listener' in t: return 'K14 C0-009'
        if 'pf_AppService_Commands_Listener' in t: return 'N03 NEW main()-owned objects in pf_App / pf_SubService never freed'
        proc = os.path.basename(r['file']).split('.')[0]
        if proc == 'ovr' and not any(d in t for d in DDS) and 'App_OverallProblem_Service.cpp' not in f: return 'K12 AF-006'
        if 'pf_OpService_OverallProblem_Listener' in t: return 'K12 AF-006'
        if any(d in f for d in DDS) or any(('#' in l and any(d in l for d in DDS)) for l in t.splitlines()[:40]): return 'K14 C0-009'
        if re.match(r'App_\w+_Service\.cpp$', f) or 'pf_RegService_Commands_Listener.h' in f or 'tests/unit/' in f: return 'K14 C0-009'
        if 'setupRmp' in t or f in ('pf_DecompApp.cpp', 'pf_RmpService_Solver_Manager.cpp', 'pf_ReplyTable.cpp'): return 'N04 NEW the RMP pf_DecompApp never freed'
        if 'pf_Submit_Flow' in t or f == 'App.cpp' or 'App.cpp:' in t or (re.search(r'App_Subprob_Service\.cpp:\d+', t) and 'pf_Utilize_ReducedCosts' in t): return 'N03 NEW main()-owned objects in pf_App / pf_SubService never freed'
        return 'U?? UNMAPPED leak ' + top
    return 'U?? UNMAPPED ' + k + ' ' + top


def sanitizer(r):
    return 'TSan' if r['kind'].startswith('TSan') else 'ASan'


def table(reports):
    out = collections.OrderedDict()
    for r in reports:
        k = row(r)
        d = out.setdefault(k, dict(n=0, files=set(), san=set(), bytes=0, keys=collections.Counter(), first=None))
        d['n'] += 1
        d['files'].add(r['file'])
        d['san'].add(sanitizer(r))
        d['bytes'] += r.get('bytes', 0)
        w = r['where']
        d['keys'][(r['kind'], (w[2] + ' ' + classify.short(w[1])).strip())] += 1
        if d['first'] is None:
            d['first'] = r
    return out


def main(argv):
    first = None
    if len(argv) >= 2 and argv[0] == '--first':
        first = argv[1]
        argv = argv[2:]
    out = table(classify.collect(argv))
    total = 0
    for k in sorted(out):
        d = out[k]
        rid, _, label = k.partition(' ')
        (kind, frame), _ = d['keys'].most_common(1)[0]
        print('\t'.join([rid, label, '+'.join(sorted(d['san'])), kind, frame, str(d['n']),
                         'files=%d' % len(d['files']), 'bytes=%d' % d['bytes']]))
        total += d['n']
    print('TOTAL\trows=%d\treports=%d' % (len(out), total))
    if first:
        with open(first, 'w') as fh:
            for k in sorted(out):
                d = out[k]
                r = d['first']
                fh.write('#### %s -- %d occurrence(s) in %d file(s)\n\nFirst occurrence: `%s` line %d\n\n```\n%s\n```\n\n' % (
                    k, d['n'], len(d['files']), r['file'], r['line'],
                    '\n'.join(re.sub(r' \(BuildId: [0-9a-f]+\)', '', l)[:400] for l in r['text'].splitlines()[:70])))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
