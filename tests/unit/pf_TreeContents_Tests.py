#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_TreeContents_Tests.py -- what the repository carries, read from its index (the files a commit of this tree holds;
# an edit not yet added is not read):
#   license   the root holds LICENSE, the text of the Eclipse Public License 2.0, by its first line and its sha256, and
#             THIRD_PARTY_NOTICES.md, which names that license and, in its first section, the four files and the patch
#             that hold code of other projects, each of them in the tree, and the three texts of LICENSES/; LICENSES/
#             holds those three texts, each by its sha256, and nothing else. No line of a tracked file holds both a
#             copyright mark and the holder that the older notices named (FORMER_HOLDER), apart from this file, the
#             models in KEPT, each of which still does, and the tools in WRITERS, each of which still holds such a
#             line, the notice it writes into the models it makes; no tracked file holds the closing words of the
#             older notices (RESERVED), apart from the notice of another party in OTHER_PARTIES.
#   unused    the tree carries nothing that no build, test or service uses: a staged service directory holds no
#             launch script (the conductor and the lane runners start the services) and no ini file that the service
#             staged there does not read; the material no build uses is not in the tree; no header copies one of a
#             library the build finds through pkg-config (such a copy would be compiled in place of the system's);
#             no script or source names that material; and no script or source names a path of the development
#             machine (its clone, its own Python environment, its report directories).
#   pf_TreeContents_Tests.py <source root> license|unused

import hashlib
import re
import subprocess
import sys

ROOT = sys.argv[1] if len(sys.argv) > 1 else '.'
CASE = sys.argv[2] if len(sys.argv) > 2 else ''
FAILURES = []

# each staged service directory, and the sources of the service that runs in it: an ini file of the directory is
# one of these sources reads by its quoted name
STAGED = {
    'app': ['pf_Submit_Flow.cpp', 'App.cpp'],
    'ovr': ['App_OverallProblem_Service.cpp'],
    'reg': ['App_Register_Service.cpp'],
    'rmp': ['App_Rmp_Service.cpp', 'pf_RmpService_Solver_Manager.cpp'],
    'sub1': ['App_Subprob_Service.cpp', 'pf_SubprobService_Solver_Manager.cpp'],
    'sub2': ['App_Subprob_Service.cpp', 'pf_SubprobService_Solver_Manager.cpp'],
    'sub3': ['App_Subprob_Service.cpp', 'pf_SubprobService_Solver_Manager.cpp'],
}
# material that no build, test or service uses: directories of design-era code, generators and review kits, byte copies
# of the staged application's data files, a converter no target links, and notes kept for the development itself
UNUSED = ['pf_transport_layer/', 'pf_zimpl_delta_policy/', 'rf_deterministic_codegen/', 'schema_evolution_kt/', 'data/',
          'pf_Mps2English.cpp', 'pf_Mps2English.h', 'tests/README.md']
UNUSED_PATTERN = re.compile(r'^tests/[^/]*TRACK[^/]*\.md$')
# the names by which a script or a source would reach that material: its directories and its converter
UNUSED_NAMES = re.compile(r'pf_transport_layer|pf_zimpl_delta_policy|rf_deterministic_codegen|schema_evolution_kt|pf_Mps2English')
# a path of the development machine: its clone, its own Python environment, its pass and report directories
DEVELOPMENT_PATH = re.compile(r'dev/explore/|venvs/pf-explore|pf_explore/|pf_run_reports')
CODE = re.compile(r'\.(sh|py|c|cc|cpp|h|hpp|cmake)$|(^|/)CMakeLists\.txt$')
THIS_FILE = 'tests/unit/pf_TreeContents_Tests.py'

# the license of PlasticFog's own code, and the texts of the licenses of the parts that come from other projects
LICENSE_FIRST_LINE = 'Eclipse Public License - v 2.0'
LICENSE_SHA256 = '8c349f80764d0648e645f41ef23772a70c995a0924b5235f735f4a3d09df127c'
TEXTS = {
    'LICENSES/EPL-1.0.txt': 'e1ccf8bb76e262f656585f50f8d91195c6a682f554c50686500ef23c79350568',
    'LICENSES/GPL-3.0-or-later.txt': '3972dc9744f6499f0f9b2dbf76696f2ae7ad8af9b23dde66d6af86c9dfb36986',
    'LICENSES/LGPL-3.0-or-later.txt': 'e3a994d82e644b03a792a930f574002658412f62407f5fee083f2555c5f23118',
}
# the first section of THIRD_PARTY_NOTICES.md names each of these as it is written there, and each is in the tree as
# the file it names
FIRST_SECTION = '## In this source tree'
NAMED = {
    'pf_AlpsDecompModel.h': 'pf_AlpsDecompModel.h',
    'vendor_patches/dip/': 'vendor_patches/dip/0001-batch-pricing-hook.patch',
    'pf_zimpl/pf_ZimplBridgeGlue.c': 'pf_zimpl/pf_ZimplBridgeGlue.c',
    'ngraph.hpp': 'ngraph.hpp',
    'set_ops.hpp': 'set_ops.hpp',
}
COPYRIGHT_MARK = re.compile('\\(c\\)|\\(C\\)|\u00a9|Copyright')
FORMER_HOLDER = 'PlasticFog Technology Corp'
# built from two parts, so that no line of this file holds it
RESERVED = 'All rights' + ' reserved'
# the notice of another party that holds RESERVED: Zimpl's banner, in the block that this file transcribes from Zimpl
OTHER_PARTIES = ['pf_zimpl/pf_ZimplBridgeGlue.c']
# the models that keep the older notice, because a kept record holds their digest
KEPT = {
    # the 5 models of the nested example: their digests are held by the topology that a live submission wrote
    'examples/nested_mixed/': ['B1_master.zpl', 'L0_sub.zpl', 'Leaf_A.zpl', 'Leaf_B.zpl', 'Pf.zpl'],
    # 38 models of the bh2 fixtures, smoke-d2-dw's two and 36 byte copies of them: their digests are held by the
    # client-alone topology, a snapshot that a run of smoke-d2-dw wrote
    'tests/fixtures/bh2/big-dw/': ['L0_sub.zpl'],
    'tests/fixtures/bh2/bigid-dw/': ['L0_sub.zpl'],
    'tests/fixtures/bh2/const-dw/': ['L0_sub.zpl'],
    'tests/fixtures/bh2/dup-it/': ['L0_sub.zpl', 'Pf.zpl'],
    'tests/fixtures/bh2/gmap-bs-data/': ['L0_sub.zpl'],
    'tests/fixtures/bh2/gmap-em-line/': ['L0_sub.zpl'],
    'tests/fixtures/bh2/gmap-space-file/': ['L0 sub.zpl'],
    'tests/fixtures/bh2/hugeid-dw/': ['L0_sub.zpl'],
    'tests/fixtures/bh2/idcap-dw/': ['L0_sub.zpl'],
    'tests/fixtures/bh2/idsub-narrow/': ['L0_sub.zpl'],
    'tests/fixtures/bh2/inf-dw/': ['L0_sub.zpl'],
    'tests/fixtures/bh2/it1-dw/': ['L0_sub.zpl', 'Pf.zpl'],
    'tests/fixtures/bh2/limits-readiness/': ['L0_sub.zpl', 'Pf.zpl'],
    'tests/fixtures/bh2/limits-reply/': ['L0_sub.zpl', 'Pf.zpl'],
    'tests/fixtures/bh2/limits-resolve/': ['L0_sub.zpl', 'Pf.zpl'],
    'tests/fixtures/bh2/max-dw/': ['L0_sub.zpl'],
    'tests/fixtures/bh2/mo-dw/': ['L0_sub.zpl'],
    'tests/fixtures/bh2/neg-dw/': ['L0_sub.zpl'],
    'tests/fixtures/bh2/opt-comma/': ['L0_sub.zpl', 'Pf.zpl'],
    'tests/fixtures/bh2/psid-content-dw/': ['L0_sub.zpl', 'Pf.zpl'],
    'tests/fixtures/bh2/setupfail-root/': ['L0_sub.zpl'],
    'tests/fixtures/bh2/small-dw/': ['L0_sub.zpl'],
    'tests/fixtures/bh2/smoke-d2-dw/': ['L0_sub.zpl', 'Pf.zpl'],
    'tests/fixtures/bh2/tl-dw/': ['L0_sub.zpl', 'Pf.zpl'],
    'tests/fixtures/bh2/twoobj-dw/': ['Pf.zpl'],
    'tests/fixtures/bh2/xxb1-idsub/': ['L0_sub.zpl'],
    'tests/fixtures/bh2/xxb5-rowless/': ['L0_sub.zpl'],
    'tests/fixtures/bh2/xxb6-global/': ['L0_sub.zpl'],
    'tests/fixtures/bh2/zero-dw/': ['L0_sub.zpl'],
    # 2 byte copies of performance instance models, and the 81 instance models: their digests are held by the
    # performance and like-for-like instance manifests, which only the lanes and the timed runs check, and by the
    # rows of the measured instances
    'tests/fixtures/known_limit_pricing_ceiling/': ['Pf.zpl', 'Sub_01.zpl'],
    'tests/fixtures/lfl/f5_n1024_t96_s20262201_wide_coord_k16_lean/': ['L_1048.zpl', 'L_1058.zpl', 'L_1068.zpl',
                                                                       'L_1078.zpl', 'L_1088.zpl', 'L_1098.zpl',
                                                                       'L_1108.zpl', 'L_1118.zpl', 'L_1128.zpl',
                                                                       'L_1138.zpl', 'L_1148.zpl', 'L_1158.zpl',
                                                                       'L_1168.zpl', 'L_1178.zpl', 'L_1188.zpl',
                                                                       'L_1198.zpl', 'M_1048.zpl', 'M_1058.zpl',
                                                                       'M_1068.zpl', 'M_1078.zpl', 'M_1088.zpl',
                                                                       'M_1098.zpl', 'M_1108.zpl', 'M_1118.zpl',
                                                                       'M_1128.zpl', 'M_1138.zpl', 'M_1148.zpl',
                                                                       'M_1158.zpl', 'M_1168.zpl', 'M_1178.zpl',
                                                                       'M_1188.zpl', 'M_1198.zpl',
                                                                       'Pf_f5_n1024_t96_s20262201_wide_coord_k16_lean.zpl',
                                                                       'Pf_f5_n1024_t96_s20262201_wide_coord_k16_lean_mono.zpl',
                                                                       'Sub_01.zpl'],
    'tests/fixtures/lfl/f5_n256_t96_s20262201_wide_root_k4_lean/': ['L_1048.zpl', 'L_1058.zpl', 'L_1068.zpl',
                                                                    'L_1078.zpl', 'L_1088.zpl', 'L_1098.zpl',
                                                                    'L_1108.zpl', 'L_1118.zpl', 'L_1128.zpl',
                                                                    'L_1138.zpl', 'L_1148.zpl', 'L_1158.zpl',
                                                                    'L_1168.zpl', 'L_1178.zpl', 'L_1188.zpl',
                                                                    'L_1198.zpl', 'M_1048.zpl', 'M_1058.zpl',
                                                                    'M_1068.zpl', 'M_1078.zpl', 'M_1088.zpl',
                                                                    'M_1098.zpl', 'M_1108.zpl', 'M_1118.zpl',
                                                                    'M_1128.zpl', 'M_1138.zpl', 'M_1148.zpl',
                                                                    'M_1158.zpl', 'M_1168.zpl', 'M_1178.zpl',
                                                                    'M_1188.zpl', 'M_1198.zpl',
                                                                    'Pf_f5_n256_t96_s20262201_wide_root_k4_lean.zpl',
                                                                    'Pf_f5_n256_t96_s20262201_wide_root_k4_lean_mono.zpl',
                                                                    'Sub_01.zpl'],
    'tests/fixtures/perf/f1_exemplar/': ['Pf_f1_exemplar.zpl', 'Pf_f1_exemplar_mono.zpl', 'Sub_01.zpl'],
    'tests/fixtures/perf/f2_exemplar/': ['L1_sub.zpl', 'M_rmp.zpl', 'Pf_f2_exemplar.zpl', 'Pf_f2_exemplar_mono.zpl',
                                         'Sub_01.zpl'],
    'tests/fixtures/perf/f3_exemplar/': ['Pf_f3_exemplar.zpl', 'Pf_f3_exemplar_mono.zpl', 'Sub_01.zpl'],
}
# the tools that write the older notice into the models they make, so that an instance made again agrees with the
# digests its row of an instance manifest records: each holds that notice in a line of its own text
WRITERS = ['tests/tools/perf/gen_perf.py']


def git(*args):
    return subprocess.run(['git', '-C', ROOT] + list(args), capture_output=True, text=True)


def tracked():
    return [p for p in git('ls-files', '--cached', '-z').stdout.split('\0') if p]


def indexed(path):
    """the index's copy of a file, or None where the index holds none"""
    r = git('show', ':' + path)
    return r.stdout if r.returncode == 0 else None


def indexed_bytes(path):
    """the bytes of the index's copy of a file, or None where the index holds none"""
    r = subprocess.run(['git', '-C', ROOT, 'show', ':' + path], capture_output=True)
    return r.stdout if r.returncode == 0 else None


def grep_index(fixed):
    """the return code of git grep, and (path, line) for each line of a tracked text file that holds the string"""
    r = subprocess.run(['git', '-C', ROOT, 'grep', '--cached', '-I', '-n', '-z', '-F', '-e', fixed], capture_output=True)
    found = []
    for record in r.stdout.split(b'\n'):
        if record:
            path, _number, line = record.split(b'\0', 2)
            found.append((path.decode('utf-8', 'surrogateescape'), line.decode('utf-8', 'replace')))
    return r.returncode, found


def check(what, ok, detail=''):
    print(('PASS  ' if ok else 'FAIL  ') + what + ('' if ok or not detail else '\n  ' + detail))
    if not ok:
        FAILURES.append(what)


def case_license():
    data = indexed_bytes('LICENSE')
    check('the root holds LICENSE', data is not None, 'no LICENSE in the index')
    data = data or b''
    lines = data.decode('utf-8', 'replace').splitlines()
    check('its first line is ' + LICENSE_FIRST_LINE, bool(lines) and lines[0] == LICENSE_FIRST_LINE, repr(lines[:1]))
    check('it is the text of the Eclipse Public License 2.0, by its sha256',
          hashlib.sha256(data).hexdigest() == LICENSE_SHA256, hashlib.sha256(data).hexdigest())
    notices = indexed('THIRD_PARTY_NOTICES.md')
    check('the root holds THIRD_PARTY_NOTICES.md', notices is not None, 'no THIRD_PARTY_NOTICES.md in the index')
    notices = notices or ''
    check('it names the Eclipse Public License 2.0', 'Eclipse Public License 2.0' in ' '.join(notices.split()))
    start = notices.find(FIRST_SECTION)
    end = notices.find('\n## ', start + 1) if start >= 0 else -1
    section = notices[start:end] if start >= 0 and end > start else ''
    check('it opens its first section with ' + FIRST_SECTION, bool(section))
    files = set(tracked())
    for name, path in NAMED.items():
        check('its first section names %s, and the tree holds %s' % (name, path),
              ('`%s`' % name) in section and path in files, 'named: %s; in the tree: %s' % (
                  ('`%s`' % name) in section, path in files))
    for text in sorted(TEXTS):
        check('it names ' + text, ('`%s`' % text) in notices)
    held = sorted(p for p in files if p.startswith('LICENSES/'))
    check('LICENSES/ holds the three texts and nothing else', held == sorted(TEXTS), ' '.join(held))
    for text, digest in sorted(TEXTS.items()):
        data = indexed_bytes(text) or b''
        check(text + ', by its sha256', hashlib.sha256(data).hexdigest() == digest, hashlib.sha256(data).hexdigest())
    kept = {d + n for d, names in KEPT.items() for n in names}
    writers = set(WRITERS)
    rc, found = grep_index(FORMER_HOLDER)
    check('the index can be searched for that holder', rc in (0, 1), 'git grep exited %d' % rc)
    marked = {p for p, line in found if COPYRIGHT_MARK.search(line)}
    others = sorted(marked - kept - writers - {THIS_FILE})
    check('no line of a tracked file holds a copyright mark and that holder, apart from this file, KEPT and WRITERS',
          not others, ' '.join(others))
    lost = sorted(kept - marked)
    check('each of the %d models in KEPT still holds the older notice' % len(kept), not lost,
          ' '.join(lost))
    unwritten = sorted(writers - marked)
    check('each of the %d tools in WRITERS still holds a line with a copyright mark and that holder' % len(writers),
          not unwritten, ' '.join(unwritten))
    rc, found = grep_index(RESERVED)
    check('the index can be searched for the closing words of the older notices', rc in (0, 1), 'git grep exited %d' % rc)
    holding = sorted({p for p, _line in found} - set(OTHER_PARTIES))
    check('no tracked file holds them, apart from OTHER_PARTIES', not holding,
          ' '.join(holding))


def case_unused():
    files = tracked()
    for directory, sources in sorted(STAGED.items()):
        held = [p for p in files if p.startswith(directory + '/') and '/' not in p[len(directory) + 1:]]
        scripts = [p for p in held if p.endswith('.sh')]
        check('%s/ holds no launch script' % directory, not scripts, ' '.join(scripts))
        read = ''.join(indexed(s) or '' for s in sources)
        unread = [p for p in held if p.endswith('.ini') and ('"%s"' % p.split('/')[-1]) not in read]
        check('%s/ holds no ini file its service does not read' % directory, not unread, ' '.join(unread))
    present = [u for u in UNUSED if any(p == u or (u.endswith('/') and p.startswith(u)) for p in files)]
    present += [p for p in files if UNUSED_PATTERN.match(p)]
    check('the material no build uses is not in the tree', not present, ' '.join(present))
    cmake = indexed('CMakeLists.txt') or ''
    modules = set()
    for m in re.finditer(r'pkg_check_modules\(\s*\w+\s+(?:REQUIRED\s+)?([^)]*)\)', cmake):
        modules.update(w for w in m.group(1).split() if re.match(r'^[a-z][\w.+-]*$', w))
    check('pkg-config modules read from CMakeLists.txt', 'sqlite3' in modules, 'modules: %s' % sorted(modules))
    copies = [p for p in files if p.split('/')[-1] in {m + '.h' for m in modules}]
    check('no header copies one of a library found through pkg-config', not copies, ' '.join(copies))
    hits = git('grep', '--cached', '-l', '-E', UNUSED_NAMES.pattern).stdout.split('\n')
    named = [p for p in hits if p and CODE.search(p) and p != THIS_FILE]
    check('no script or source names the material that is not in the tree', not named, ' '.join(named))
    hits = git('grep', '--cached', '-l', '-E', DEVELOPMENT_PATH.pattern).stdout.split('\n')
    named = [p for p in hits if p and CODE.search(p) and p != THIS_FILE]
    check('no script or source names a path of the development machine', not named, ' '.join(named))


if CASE == 'license':
    case_license()
elif CASE == 'unused':
    case_unused()
else:
    sys.exit('usage: pf_TreeContents_Tests.py <source root> license|unused')
print('FAILURES' if FAILURES else 'ALL PASS')
sys.exit(1 if FAILURES else 0)
