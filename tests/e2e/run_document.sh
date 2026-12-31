#!/usr/bin/env bash
#
# run_document.sh -- THE DOCUMENT LANE.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# WHAT THIS IS, AND WHY IT IS NOT run_generalized.sh WITH A FLAG.
#
# run_generalized.sh drives the generalized submission path against ONE
# hardcoded document. Its PROBLEM_DEF and MODEL_SRC are plain assignments with
# no environment fallback, its parser accepts only --domain, --inforepo-port,
# --timeout, --workdir and --keep, and it installs its model from a FILE. Its
# constellation is a constant list -- REGISTRANTS=(ovr rmp sub1 sub2 sub3) -- and
# the service ids come from the tracked directories' own .ini files rather than
# from the document. So it can run exactly one shape of exactly one instance.
#
# run_inline.sh removed the file-model assumption for ONE fixture (pfi001) and
# is otherwise the same set-up lane: FIXTURE_DIR, PROBLEM_DEF and EXTRAS are
# assignments too, and REGISTRANTS is (ovr rmp sub1 sub2).
#
# THIS LANE TAKES THE DOCUMENT AS AN ARGUMENT and derives the constellation
# from it. That is the whole difference, and it is what lets the corpus's ten
# goldens -- hand derivations (corpus.md s4) -- be run at all.
#
# It is a TOOL, not a matrix anchor: it is deliberately NOT in
# tests/tools/lanes.txt, because a lane whose argument is a document has no one
# normalized output to be stable against. Its runs are RECORDED.
#
# ----------------------------------------------------------------------
# WHAT IT DERIVES, AND HOW -- the differences from run_generalized.sh, stated
#
#  1. THE SERVICE DIRECTORIES COME FROM THE DOCUMENT.
#     run_generalized.sh stages a constant seven and trusts that the document's
#     explicit ids happen to match the tracked .ini files. This lane reads the
#     document's EXPLICIT service ids and WRITES them into the staged .ini
#     files, so a document is not required to have been written against the
#     tracked constellation's numbering.
#
#     Every priceMaster/resourceMaster id becomes an RMP-service directory,
#     root first and then each mid: rmp, rmp2, rmp3 ...  This is exactly
#     run_nested.sh's rmp2 recipe ("rmp2 is staged from the tracked rmp
#     directory and then given M's service id. There is no tracked rmp2/: a
#     second RMP service differs from the first ONLY in that id"), generalized
#     to any count.
#
#     Every priceSubproblem/resourceSubproblem id becomes a Subprob-service
#     directory sub1, sub2 ... in DESCENDING id order, which reproduces the
#     tracked numbering (sub1=10058, sub2=10048, sub3=10038) on every fixture
#     and golden in the tree.
#
#     A MID's SUB-half takes NO directory of its own. Its id is also a master
#     id, and pf_StagingPlan.h states why: a MidSubHalf "produces NO compile
#     unit of its own: the module is carried to the mid on the mid's RMP_MODULE
#     instead". run_nested.sh's six registrants for a five-node topology are the
#     same fact counted.
#
#  2. lib.sh's TABLES ARE EXTENDED LOCALLY, NOT EDITED.
#     pf_lib_binary_for and pf_lib_banner_for enumerate rmp|rmp2 and
#     sub1|sub2|sub3 by name, so they cannot answer for rmp3 or sub4. lib.sh is
#     shared by every runner, so this lane wraps them rather than edit it:
#     it asks lib.sh first and falls back to the same two answers for any
#     rmp<N> / sub<N>. The strings are lib.sh's own, quoted from it.
#
#  3. THE SOURCE ROOT IS STAGED FROM THE DOCUMENT'S OWN FILE REFERENCES.
#     Inline models and inline data need no file at all. A file-backed resource
#     is copied from --source-root preserving its RELATIVE path, which is what
#     "inner/subprobs.data" needs (corpus.md s2: a mid's own children's ids must
#     arrive under the bare name, so the document's one legitimate file lives at
#     a relative path). Pf.zpl is installed only when the ROOT master's model is
#     a FILE, per the fixtures' convention and for the reason run_generalized.sh
#     gives: the RMP service hardcodes the Pf.tbl/Pf.mps basename. When the root
#     master is INLINE, no model file is installed and app/ is scrubbed of every
#     .zpl -- run_inline.sh's step, for run_inline.sh's reason.
#
#  4. THE VERDICT LINES ARE NORMALIZED. The lane prints its assert's PASS/FAIL
#     lines through tests/tools/norm.sed, which is the same nine-rule
#     normalizer tests/tools/ag_matrix.sh applies to every matrix lane, so a
#     recorded verdict here is comparable with a recorded verdict there.
#
#  5. IT CAN RUN THE AGREEMENT PROTOCOL (--agree).
#     After the run, it assembles the document's MONOLITH through
#     `pf_App --dry-run --deep --monolith`, compiles it with the tree's Zimpl,
#     solves it with a CLI solver and prints
#
#       monolith=<value> solver=<name> agree=<yes|no>
#
#     against the objective the RUN produced. That is the one independent check
#     a user has that a decomposed run solved the problem they wrote: a lane
#     that agrees with itself proves nothing.
#
#     An `agree=no` means one of exactly two things, and the lane says which
#     when --expect is also given: the DOCUMENT is defective (the monolith and
#     the run agree with each other and neither matches the oracle), or the
#     RUNTIME hit a limit (the monolith matches the oracle and the run does
#     not).
#
#     --agree GATES: a lane asked to check agreement and told `agree=no` exits
#     non-zero. Without the flag not one byte of this lane's behaviour changes.
#
#     STATUS FIRST. The monolith is `<value>` only for
#     a proven optimum, else `infeasible`, `unbounded` or `unknown`, and every
#     comparison -- monolith= and --expect's oracle= alike -- is ONE rule on the
#     RUN's envelope status: `optimal` compares the numbers; `infeasible` or
#     `unbounded` agrees iff the oracle says the same word; anything else
#     (`iteration_limit`, `time_limit`, `feasible`, `error`, no envelope) and an
#     `unknown` oracle is `agree=unproven`, never yes, whatever the number. An
#     unproven lane ends `RESULT: UNPROVEN` and exits non-zero.
#     The assemble/compile/solve step itself is NOT reimplemented here -- it is
#     tests/tools/monolith_oracle.sh's ad-hoc mode, so the tree has ONE
#     implementation of it.
#
#  6. IT PRINTS THE OBJECTIVE, AND THE COVERAGE ROW IT PROVED.
#     objective=<value>, and with --expect also
#     oracle=<value|status> agree=<yes|no|unproven>.
#     On a clean end-to-end run it prints the tests/e2e/coverage.tsv row the
#     document PROVED and how to add it. It does NOT rewrite the tracked table
#     on its own; --record-coverage appends the row.
# ----------------------------------------------------------------------
#
# Usage:
#   tests/e2e/run_document.sh --problem <doc> --source-root <root> \
#       [--expect <objective>] [--domain 260 --inforepo-port 12360]
#   tests/e2e/assert_document.sh <workdir> [<oracle>]     # the assertions alone
#
# Exit status: 0 PASS (Optimal and every assertion held), 1 FAIL, 2 usage error.

# Deliberately no `set -e`: every failure path must reach the teardown trap.
set -uo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
. "$REPO_ROOT/tests/e2e/lib.sh"

BUILD_DIR="${PF_BUILD_DIR:-$REPO_ROOT/build}"
NORM_SED="$REPO_ROOT/tests/tools/norm.sed"
COVERAGE_TSV="$REPO_ROOT/tests/e2e/coverage.tsv"

PROBLEM=""
SOURCE_ROOT=""
EXPECT=""
EXPECT_PROOF=""
DOMAIN=250
INFOREPO_PORT=12350
# --inforepo-port NAMES THE REPOSITORY FORM. The discovery form is the key
# pf.transport.discovery (pf_Config.h; default rtps): PF_CONFIG's or --key's
# value when one is given; else `repository` when this command line names an
# InfoRepo port (a port named is the repository form: it is the only thing a
# port can mean); else the key's default, rtps.
INFOREPO_PORT_NAMED=0
# --key K=V (repeatable) and --config FILE: configuration keys for this run,
# added to whatever PF_CONFIG this shell carries and exported to every process
# the run starts (pf_Config.h: one door, PF_CONFIG).
declare -a PF_KEY_ARGS=()
PF_KEY_FILE=""
TIMEOUT=300
WORKDIR=""
KEEP=0
RECORD_COVERAGE=0
AGREE_PROTOCOL=0
THEN=""
# --command request_results asks the finished campaign for its
# results, against the snapshot the app wrote (the root node); --twice asks
# twice. The run then also requires every command exit 0 and one appended
# nodeResults[] entry per ask, each carrying the degradedBlocks and
# localBlocks of the campaign's own envelope.
COMMAND_VERB=""
COMMAND_WAIT=10
COMMAND_TWICE=0
# THE EXPECTED-STATUS MODE. --expect-status S: the run
# PASSES when the envelope status is S (and the oracle / monolith agree where
# they can); --expect-code C: when the application exits --expect-exit N
# (default 9) with the named code C among the serviceErrors it received. The
# asserter's status-bound checks (app exit, envelope status, objective,
# provenance, participation) give way to these; every other check still gates.
EXPECT_STATUS=""
EXPECT_CODE=""
EXPECT_EXIT=""
# --expect-record CODE@SCOPE (repeatable): with either mode, the named record
# must be among the serviceErrors the application received.
EXPECT_RECORDS=()
# --expect-line SERVICE=ERE (repeatable): with either mode,
# a line of that service's own stream (<SERVICE>.out or <SERVICE>.err) must
# match the extended regular expression -- a master's diagnostic record field
# no other option carries (the limit a wait took, and its source).
EXPECT_LINES=()
# --chaos SERVICE=SPEC puts PF_CHAOS=SPEC on ONE service's launch
# line, as run_nested.sh's --chaos does. SPEC is judged by the
# service, which refuses anything it does not define (chaos.invalid_spec).
CHAOS_ARG=""
CHAOS_SERVICE=""
CHAOS_SPEC=""
# --command-after SEC FILE: SEC seconds after the
# submission is launched, pf_App --command FILE against the snapshot the app
# wrote (results.json.topology.json), with --command-wait S; its output kept as
# cmd_after.out / cmd_after.err (an --expect-line service, cmd_after) and its
# exit in cmd_after_exit_code. With either expect mode the run also requires
# that exit to be 0. Empty = off.
COMMAND_AFTER_SEC=""
COMMAND_AFTER_FILE=""
COMMAND_AFTER_PID=""
# --hold-until FILE SEC: after the application exits, the
# teardown waits until FILE exists or SEC seconds pass, whichever comes first,
# so a client the caller started beside the submission (an update) is answered
# by the services it addressed; the wait is said in summary.txt either way.
# Empty = off.
HOLD_UNTIL_FILE=""
HOLD_UNTIL_SEC=""
# --command-expect-exit N: the exit the --command-after
# command must end with, where it is not 0 (a command whose acknowledgement
# wait ends unanswered exits 3). Empty = 0.
COMMAND_EXPECT_EXIT=""
# --app-grace S: S more seconds of the runner's wait on
# the application, for a lane whose application sits out its whole --wait
# (the window expiry): its window starts after its own startup, so the wait
# below, the same --timeout, can end first. Empty = none.
APP_GRACE=""
# --expect-app-exit N: with --expect-status, the
# application's exit must also be N (its asserter's app-exit check is set
# aside by that mode). Empty = the exit stays set aside.
EXPECT_APP_EXIT=""
# --expect-incumbent V, a feasible run's
# incumbent value (with --expect-status). Empty = not asserted.
EXPECT_INCUMBENT=""
EXPECT_BOUND=""
THEN_EXPECT_BOUND=""
# --expect-refused-start SERVICE=ERE: a mode of its own. SERVICE is launched
# alone beside the register service and must END ITSELF: exit 1 within 60 s,
# a line of its error stream matching ERE, no registration of it
# acknowledged. Nothing is submitted. A service still running when the wait
# ends has started without what it needs, and the run FAILS. Empty = off.
REFUSED_ARG=""
REFUSED_SERVICE=""
REFUSED_ERE=""
# --install-as NAME=RELPATH
# (repeatable) -- where the staging resolves a file the document names against
# the source root, a mapped NAME resolves to $SOURCE_ROOT/RELPATH instead of
# $SOURCE_ROOT/NAME, and is staged under NAME (a pf004b document names its
# root model Pf.zpl; its fixture directory holds it as Pf_004b.zpl, which
# run_resource.sh installs under that name). Empty = every name resolves to
# itself.
declare -A INSTALL_AS=()
# --inforepo-host H, the address the InfoRepo
# listens on and every process is pointed at; --advertise A, the address every
# process advertises to its peers, by the transport file lib.sh's
# pf_lib_address_args writes. Defaults localhost and none: the added
# arguments are an array that is empty unless A is given.
INFOREPO_HOST=localhost
ADVERTISE=""
PF_ADDRESS_ARGS=()

REGISTER_MARK="$PF_LIB_REGISTER_ACK_MARK"

usage() {
  cat >&2 <<'USAGE'
Usage: run_document.sh --problem <doc> --source-root <root> [options]

  --problem PATH           the pf.problem_definition.v1 document to run  (required)
  --source-root DIR        where the document's FILE-backed resources live (required)
  --expect VALUE           the hand oracle to compare the objective against
  --expect-proof WORD      the proof word the document must carry where the lane
                           expects an optimum (default proven; the four words of
                           proof_word.sh); another word, a weaker one or none
                           fails the run. Without it, PF_E2E_EXPECT_PROOF names
                           the word where set (a measuring driver's row)
  --domain N               DDS domain id                    (default 250)
  --inforepo-port P        DCPSInfoRepo TCP port            (default 12350). NAMING
                           IT NAMES THE REPOSITORY FORM: without it, and with no
                           pf.transport.discovery key, the run uses the key's
                           default, RTPS discovery.
  --key K=V                A configuration key for this run (repeatable), e.g.
                           pf.transport.discovery=repository,
                           pf.transport.peers=FILE, pf.hosting.host_map=FILE.
                           Added to PF_CONFIG and handed to every process.
  --config FILE            A file of key=value lines, read as --key lines are.
  --inforepo-host H        InfoRepo host (bind and connect) (default localhost)
  --advertise A            Address all processes advertise  (default none; given, writes pf_transport.ini)
  --timeout S              Seconds to wait for the campaign (default 300)
  --workdir DIR            Staging directory                (default tests/e2e/.runs/<UTC>-doc)
  --keep                   Retain the workdir on success (always retained on failure)
  --record-coverage        APPEND the proved row to tests/e2e/coverage.tsv
  --agree                  Run the AGREEMENT PROTOCOL: assemble the document's
                           monolith, solve it with a CLI solver, and compare.
                           Prints monolith=/solver=/agree= and GATES on it.
  --then PATH              After the first campaign ends, submit a SECOND
                           document to the SAME running constellation (HYG,
                           B62). It must name the same services (refused
                           otherwise); its file resources are read from the
                           same --source-root. Its app runs in app2/ and its
                           output is kept beside the first: app2.out,
                           app2_exit_code, app2/results.json; the run prints
                           then_* lines. The verdict stays the first
                           document's, except that a second campaign that
                           delivered no envelope FAILS the run.
  --command VERB           results1: request_results only. After the campaign
                           ends, pf_App --command request_results against the
                           app's snapshot, addressed to the root node, with
                           --command-wait S (default 10). The run also requires
                           exit 0 and the appended nodeResults[] entry; prints
                           command_* lines.
  --command-wait S         results1: the command's --wait.
  --expect-status S        results1 (plan1 Q6): the run PASSES when the envelope
                           status is S (optimal, infeasible, unbounded, error...)
                           and the oracle (--expect) and the monolith (--agree)
                           agree where they can. The asserter's status-bound
                           checks give way; every other check still gates.
  --expect-code C          results1 (plan1 Q6): a NAMED REFUSAL -- the run PASSES
                           when the application exits --expect-exit (default 9)
                           with code C among the serviceErrors it received.
  --expect-exit N          results1: the exit --expect-code requires (default 9).
  --expect-refused-start SERVICE=ERE
                           a mode of its own: SERVICE (ovr or a service the
                           document derives) is launched alone beside the
                           register service and must end itself -- exit 1
                           within 60 s, a line of SERVICE.err matching the
                           extended regular expression ERE, no registration
                           of it acknowledged. Nothing is submitted.
  --expect-record C@S      results1, with either mode (repeatable): the record
                           with code C and scope S must be among the
                           serviceErrors the application received.
  --expect-line SVC=ERE    limits1, with either mode (repeatable): a line of
                           service SVC's own stream (SVC.out or SVC.err)
                           must match the extended regular expression ERE.
  --twice                  results1, with --command: ask twice. Every reply must
                           carry the campaign's own envelope's degradedBlocks
                           and localBlocks (the same completed solve).
  --chaos SERVICE=SPEC     nack1: put PF_CHAOS=SPEC on ONE service's launch line
                           (run_nested.sh's --chaos). SERVICE is a directory
                           this run launches: reg, ovr, app, app2 (with
                           --then) or a service the document derives.
  --command-after SEC FILE patch1, with either expect mode: SEC seconds after
                           the submission, pf_App --command FILE against the
                           app's snapshot (--command-wait S, default 10). Its
                           output is cmd_after.out / cmd_after.err (the
                           --expect-line service cmd_after); the run also
                           requires its exit 0. NOTE lines name its timing.
  --hold-until FILE SEC    After the application exits, keep the constellation
                           up until FILE exists or SEC seconds pass, whichever
                           comes first, so a client started beside the
                           submission (an update) is answered by the services
                           it addressed; the wait is said in summary.txt.
  --command-expect-exit N  notify1, with --command-after: the exit the command
                           must end with instead of 0.
  --app-grace S            notify1: S more seconds of the wait on the app, for
                           an app expected to sit out its whole window.
  --expect-app-exit N      notify1b, with --expect-status: the application's
                           exit must be N (without it the exit is set aside).
  --expect-incumbent V     hygiene1 (eng1b Q5), with --expect-status: the
                           envelope's objectiveValue -- a feasible run's
                           incumbent, which --expect never compares (a
                           non-optimal run never agrees) -- must be V +/-0.005.
  --expect-bound B         the envelope's bestBound must be B TO THE DIGIT (the
                           shortest text that reads back to the same number;
                           '-' when none is published), in either mode; every run
                           prints its bound= line whether or not it is asked.
  --then-expect-bound B    the same for the --then document's envelope.
  --install-as NAME=RELPATH
                           admit6 (repeatable): a file the document (or the
                           --then document) names as NAME is read from
                           RELPATH under --source-root and staged as NAME --
                           e.g. Pf.zpl=Pf_004b.zpl for a pf004b document.

Runs ANY deep-valid definition -- inline or file models -- end to end from a
document path and a source root, against a private constellation derived from
the document's own explicit service ids. Prints the normalized verdict lines,
one objective= line, and the coverage row the run proved.
USAGE
  exit 2
}

while [ $# -gt 0 ]; do
  case "$1" in
    --problem)          PROBLEM="${2:-}"; shift 2 ;;
    --source-root)      SOURCE_ROOT="${2:-}"; shift 2 ;;
    --expect)           EXPECT="${2:-}"; shift 2 ;;
    --expect-proof)     EXPECT_PROOF="${2:-}"; shift 2 ;;
    --domain)           DOMAIN="${2:-}"; shift 2 ;;
    --inforepo-port)    INFOREPO_PORT="${2:-}"; INFOREPO_PORT_NAMED=1; shift 2 ;;
    --key)
      case "${2:-}" in
        pf.?*=*) PF_KEY_ARGS+=("${2}") ;;
        *) echo "run_document.sh: --key wants pf.<group>.<name>=<value>, got '${2:-}'" >&2; usage ;;
      esac
      shift 2 ;;
    --config)
      PF_KEY_FILE="${2:-}"
      [ -r "$PF_KEY_FILE" ] || { echo "run_document.sh: --config names no readable file: '$PF_KEY_FILE'" >&2; exit 2; }
      shift 2 ;;
    --inforepo-host)
      INFOREPO_HOST="${2:-}"
      [ -n "$INFOREPO_HOST" ] || { echo "run_document.sh: --inforepo-host wants a host or address" >&2; usage; }
      shift 2 ;;
    --advertise)
      ADVERTISE="${2:-}"
      [ -n "$ADVERTISE" ] || { echo "run_document.sh: --advertise wants an address" >&2; usage; }
      shift 2 ;;
    --timeout)          TIMEOUT="${2:-}"; shift 2 ;;
    --workdir)          WORKDIR="${2:-}"; WORKDIR_SUPPLIED=1; shift 2 ;;
    --keep)             KEEP=1; shift ;;
    --record-coverage)  RECORD_COVERAGE=1; shift ;;
    --agree)            AGREE_PROTOCOL=1; shift ;;
    --then)             THEN="${2:-}"; shift 2 ;;
    --command)          COMMAND_VERB="${2:-}"; shift 2 ;;
    --command-wait)     COMMAND_WAIT="${2:-}"; shift 2 ;;
    --twice)            COMMAND_TWICE=1; shift ;;
    --expect-status)    EXPECT_STATUS="${2:-}"; shift 2 ;;
    --expect-refused-start) REFUSED_ARG="${2:-}"; shift 2 ;;
    --expect-code)      EXPECT_CODE="${2:-}"; shift 2 ;;
    --expect-exit)      EXPECT_EXIT="${2:-}"; shift 2 ;;
    --expect-record)    EXPECT_RECORDS+=("${2:-}"); shift 2 ;;
    --expect-line)      EXPECT_LINES+=("${2:-}"); shift 2 ;;
    --chaos)            CHAOS_ARG="${2:-}"; shift 2 ;;
    --command-after)    COMMAND_AFTER_SEC="${2:-}"; COMMAND_AFTER_FILE="${3:-}"; shift 3 ;;
    --hold-until)       HOLD_UNTIL_FILE="${2:-}"; HOLD_UNTIL_SEC="${3:-}"; shift $(( $# < 3 ? $# : 3 )) ;;
    --command-expect-exit) COMMAND_EXPECT_EXIT="${2:-}"; shift 2 ;;
    --app-grace)        APP_GRACE="${2:-}"; shift 2 ;;
    --expect-app-exit)  EXPECT_APP_EXIT="${2:-}"; shift 2 ;;
    --expect-incumbent) EXPECT_INCUMBENT="${2:-}"; shift 2 ;;
    --expect-bound)     EXPECT_BOUND="${2:-}"; shift 2 ;;
    --then-expect-bound) THEN_EXPECT_BOUND="${2:-}"; shift 2 ;;
    --install-as)
      case "${2:-}" in
        ?*=?*) INSTALL_AS["${2%%=*}"]="${2#*=}" ;;
        *) echo "run_document.sh: --install-as wants NAME=RELPATH, got '${2:-}'" >&2; usage ;;
      esac
      shift 2 ;;
    -h|--help)          usage ;;
    *) echo "run_document.sh: unknown argument '$1'" >&2; usage ;;
  esac
done

[ -n "$PROBLEM" ]     || { echo "run_document.sh: --problem is required" >&2; usage; }

#--------------------------------------------------------------------------
# THE CONFIGURATION KEYS OF THIS RUN (pf_Config.h; lib.sh's pf_lib_key).
# PF_CONFIG as this shell carries it, then --config's lines, then each --key,
# made one inline list and exported: every process this run starts, here and
# on another host, reads it as its own. A key this harness acts on is read
# through pf_lib_key, which answers the product's default when none is named.
#--------------------------------------------------------------------------
if [ -n "$PF_KEY_FILE" ] || [ "${#PF_KEY_ARGS[@]}" -gt 0 ]; then
  pf_cfg_items="$(pf_lib_config_items | tr '\n' ';')"
  [ -n "$PF_KEY_FILE" ] && pf_cfg_items="$pf_cfg_items$(PF_CONFIG="@$PF_KEY_FILE" pf_lib_config_items | tr '\n' ';')"
  for pf_cfg_kv in "${PF_KEY_ARGS[@]+"${PF_KEY_ARGS[@]}"}"; do pf_cfg_items="$pf_cfg_items$pf_cfg_kv;"; done
  export PF_CONFIG="${pf_cfg_items%;}"
fi
PF_DISCOVERY="$(pf_lib_discovery_for "$INFOREPO_PORT_NAMED")"
case "$PF_DISCOVERY" in
  rtps|repository) ;;
  *) echo "run_document.sh: pf.transport.discovery is rtps or repository, not '$PF_DISCOVERY'" >&2; exit 2 ;;
esac
# A form this launcher RESOLVED to something other than the key's default (the repository, named by --inforepo-port)
# is handed down as the key, so that every process's own PF_CONFIG record names the form it is started under.
PF_DISCOVERY_HOW="the default"
if pf_lib_key_is_set pf.transport.discovery; then
  PF_DISCOVERY_HOW="the key"
elif [ "$PF_DISCOVERY" != "$(pf_lib_key_default pf.transport.discovery)" ]; then
  PF_DISCOVERY_HOW="named by --inforepo-port"
  pf_cfg_items="$(pf_lib_config_items | tr '\n' ';')"
  export PF_CONFIG="${pf_cfg_items}pf.transport.discovery=$PF_DISCOVERY"
fi
if [ "$(pf_lib_key pf.transport.data)" != tcp ]; then
  echo "run_document.sh: pf.transport.data=$(pf_lib_key pf.transport.data) is not built: tcp is the only value (RTPS/UDP data filters at the reader, so every reader takes every REDUCED_COSTS sample, and a message must stay under the MTU)" >&2
  exit 2
fi
[ -n "$SOURCE_ROOT" ] || { echo "run_document.sh: --source-root is required" >&2; usage; }
[ -f "$PROBLEM" ]     || { echo "run_document.sh: no document at '$PROBLEM'" >&2; exit 2; }
[ -d "$SOURCE_ROOT" ] || { echo "run_document.sh: no source root at '$SOURCE_ROOT'" >&2; exit 2; }
if [ -n "$COMMAND_VERB" ] && [ "$COMMAND_VERB" != "request_results" ]; then
  echo "run_document.sh: --command takes request_results" >&2; usage
fi
if [ -z "$COMMAND_VERB" ] && [ "$COMMAND_TWICE" = 1 ]; then
  echo "run_document.sh: --twice is a --command option" >&2; usage
fi
[[ "$COMMAND_WAIT" =~ ^[0-9]+$ ]] || { echo "run_document.sh: --command-wait wants whole seconds" >&2; usage; }
if [ -n "$EXPECT_STATUS" ] && [ -n "$EXPECT_CODE" ]; then
  echo "run_document.sh: --expect-status and --expect-code are two modes; give one" >&2; usage
fi
if [ -n "$REFUSED_ARG" ]; then
  if [ -n "$EXPECT_STATUS" ] || [ -n "$EXPECT_CODE" ]; then
    echo "run_document.sh: --expect-refused-start is a mode of its own; give it without --expect-status / --expect-code" >&2; usage
  fi
  REFUSED_SERVICE="${REFUSED_ARG%%=*}"
  REFUSED_ERE="${REFUSED_ARG#*=}"
  if [ -z "$REFUSED_SERVICE" ] || [ -z "$REFUSED_ERE" ] || [ "$REFUSED_ERE" = "$REFUSED_ARG" ]; then
    echo "run_document.sh: --expect-refused-start wants SERVICE=ERE, got '$REFUSED_ARG'" >&2; usage
  fi
fi
if [ -n "$EXPECT_EXIT" ] && { [ -z "$EXPECT_CODE" ] || ! [[ "$EXPECT_EXIT" =~ ^[0-9]+$ ]]; }; then
  echo "run_document.sh: --expect-exit wants whole numbers and --expect-code" >&2; usage
fi
[ -n "$EXPECT_CODE" ] && [ -z "$EXPECT_EXIT" ] && EXPECT_EXIT=9
if [ "${#EXPECT_RECORDS[@]}" -gt 0 ] && [ -z "$EXPECT_STATUS" ] && [ -z "$EXPECT_CODE" ]; then
  echo "run_document.sh: --expect-record is an --expect-status / --expect-code option" >&2; usage
fi
if [ "${#EXPECT_LINES[@]}" -gt 0 ] && [ -z "$EXPECT_STATUS" ] && [ -z "$EXPECT_CODE" ]; then
  echo "run_document.sh: --expect-line is an --expect-status / --expect-code option" >&2; usage
fi
if [ -n "$EXPECT_INCUMBENT" ] && [ -z "$EXPECT_STATUS" ]; then
  echo "run_document.sh: --expect-incumbent is an --expect-status option" >&2; usage
fi

if [ -n "$COMMAND_AFTER_SEC" ] || [ -n "$COMMAND_AFTER_FILE" ]; then
  [[ "$COMMAND_AFTER_SEC" =~ ^[0-9]+$ ]] || { echo "run_document.sh: --command-after wants whole seconds, got '$COMMAND_AFTER_SEC'" >&2; usage; }
  [ -s "$COMMAND_AFTER_FILE" ] || { echo "run_document.sh: --command-after: no such document '$COMMAND_AFTER_FILE'" >&2; usage; }
  if [ -z "$EXPECT_STATUS" ] && [ -z "$EXPECT_CODE" ]; then
    echo "run_document.sh: --command-after is an --expect-status / --expect-code option" >&2; usage
  fi
  COMMAND_AFTER_FILE="$(cd "$(dirname "$COMMAND_AFTER_FILE")" && pwd)/$(basename "$COMMAND_AFTER_FILE")"
fi
if [ -n "$COMMAND_EXPECT_EXIT" ]; then
  [ -n "$COMMAND_AFTER_FILE" ] || { echo "run_document.sh: --command-expect-exit is a --command-after option" >&2; usage; }
  [[ "$COMMAND_EXPECT_EXIT" =~ ^[0-9]+$ ]] || { echo "run_document.sh: --command-expect-exit wants a whole number" >&2; usage; }
fi
if [ -n "$EXPECT_APP_EXIT" ]; then
  [ -n "$EXPECT_STATUS" ] || { echo "run_document.sh: --expect-app-exit is an --expect-status option" >&2; usage; }
  [[ "$EXPECT_APP_EXIT" =~ ^[0-9]+$ ]] || { echo "run_document.sh: --expect-app-exit wants a whole number" >&2; usage; }
fi
if [ -n "$APP_GRACE" ]; then
  [[ "$APP_GRACE" =~ ^[0-9]+$ ]] || { echo "run_document.sh: --app-grace wants whole seconds" >&2; usage; }
fi
if [ -n "$HOLD_UNTIL_FILE" ] || [ -n "$HOLD_UNTIL_SEC" ]; then
  [ -n "$HOLD_UNTIL_FILE" ] || { echo "run_document.sh: --hold-until wants a marker file" >&2; usage; }
  [[ "$HOLD_UNTIL_SEC" =~ ^[0-9]+$ ]] || { echo "run_document.sh: --hold-until wants whole seconds, got '$HOLD_UNTIL_SEC'" >&2; usage; }
fi

PROBLEM="$(cd "$(dirname "$PROBLEM")" && pwd)/$(basename "$PROBLEM")"
if [ -n "$THEN" ]; then
  [ -f "$THEN" ] || { echo "run_document.sh: no second document at '$THEN'" >&2; exit 2; }
  THEN="$(cd "$(dirname "$THEN")" && pwd)/$(basename "$THEN")"
fi
SOURCE_ROOT="$(cd "$SOURCE_ROOT" && pwd)"
for name in "${!INSTALL_AS[@]}"; do
  case "$name/${INSTALL_AS[$name]}" in
    /*|*..*) echo "run_document.sh: --install-as names a file outside the source root: '$name=${INSTALL_AS[$name]}'" >&2; exit 2 ;;
  esac
done
# The source file a document-named file resolves to.
source_of() { if [ -n "${INSTALL_AS[$1]+set}" ]; then printf '%s/%s' "$SOURCE_ROOT" "${INSTALL_AS[$1]}"; else printf '%s/%s' "$SOURCE_ROOT" "$1"; fi; }
DOC_BASENAME="$(basename "$PROBLEM")"
DOC_LABEL="$(basename "$(dirname "$PROBLEM")")/$DOC_BASENAME"

if [ -z "$WORKDIR" ]; then
  WORKDIR="$REPO_ROOT/tests/e2e/.runs/$(date -u +%Y%m%dT%H%M%SZ)-doc"
fi
mkdir -p "$WORKDIR" || exit 1
WORKDIR="$(cd "$WORKDIR" && pwd)"

# HYG: the retention policy (lib.sh, pf_lib_prune_runs), called as this
# run's own workdir exists and is the newest. It writes to stderr only.
case "$WORKDIR" in
  "$REPO_ROOT/tests/e2e/.runs/"*) pf_lib_prune_runs "$REPO_ROOT/tests/e2e/.runs" "${PF_RUNS_KEEP:-20}" || true ;;
esac

#--------------------------------------------------------------------------
# lib.sh's two tables, EXTENDED rather than edited.
#
# pf_lib_binary_for and pf_lib_banner_for answer for rmp|rmp2 and
# sub1|sub2|sub3 by name. This lane can need rmp3 or sub4, so it asks lib.sh
# first and falls back to lib.sh's OWN answer for the family. Both strings are
# quoted from tests/e2e/lib.sh's pf_lib_binary_for() and pf_lib_banner_for().
#--------------------------------------------------------------------------
doc_binary_for() {
  local answer
  answer="$(pf_lib_binary_for "$1")"
  if [ -n "$answer" ]; then printf '%s' "$answer"; return 0; fi
  case "$1" in
    app[0-9]*) printf '%s' 'pf_App' ;;   # --then's second app (HYG)
    rmp[0-9]*) printf '%s' 'pf_RmpService' ;;
    sub[0-9]*) printf '%s' 'pf_SubService' ;;
    *) return 1 ;;
  esac
}

doc_banner_for() {
  local answer
  answer="$(pf_lib_banner_for "$1")"
  if [ -n "$answer" ]; then printf '%s' "$answer"; return 0; fi
  case "$1" in
    rmp[0-9]*) printf '%s' '*  PlasticFog RMP Service  *' ;;
    sub[0-9]*) printf '%s' '*  PlasticFog Subprob Service  *' ;;
    *) return 1 ;;
  esac
}

# The tracked directory an RMP / Subprob service directory is COPIED from. A
# second service of a role differs from the first only in its id.
doc_template_for() {
  case "$1" in
    rmp*) printf '%s' 'rmp' ;;
    sub*) printf '%s' 'sub1' ;;
    *)    printf '%s' "$1" ;;
  esac
}

# The .ini file that carries a directory's own service id.
doc_ini_for() {
  case "$1" in
    rmp*) printf '%s' 'pf_Rmp_Service_Id.ini' ;;
    sub*) printf '%s' 'pf_Subprob_Service_Id.ini' ;;
    *)    return 1 ;;
  esac
}

#===========================================================================#
# A SERVICE PLACED ON ANOTHER HOST: THE HOST MAP.
#
# WHERE each service runs is the product's key pf.hosting.host_map=<file>
# (pf_Config.h, pf_HostMap.h; the conductor's planner reads the same file):
#
#   host <name> address=<A>
#   place <service directory name | id:<service id>> <host name>
#
# HOW this harness reaches another host is a harness matter and stays in
# PF_E2E_HOST_MAP=<file>:
#
#   ssh <name> <the command prefix that runs one command line on that host>
#   host <name> repo=<clone> build=<build dir> [env=<environment script>]
#        root=<run root> [pids=<pid ledger>]
#
# (the product's own remote launch is the supervisor's, through pf_Launch and a
# deploy profile; it is not driven from a host map, so a constellation placed
# by this key is launched on its other hosts by this harness). A line of the
# wrong kind in either file is refused by name.
#
# Neither set (the default): nothing below runs and every launch is a local
# launch. `host local address=A` is THIS host: its services and the InfoRepo bind and
# advertise A instead of localhost -- exactly --inforepo-host A --advertise A,
# which stay the command line's when given. A host with an ssh line is a REMOTE
# host: a service placed there is staged, started, awaited, restarted and
# stopped through `<ssh prefix> <repo>/tests/e2e/host_remote.sh <verb> ...`,
# from that host's own clone and build (the two hosts run one commit), under
# that host's environment script and this shell's PF_* settings; its transport
# file names ITS address (lib.sh's form), its repository is this host's, its pid
# goes to that host's ledger and to $WORKDIR/pids.remote (never to
# $WORKDIR/pids: a remote pid must never be signalled here), its records live
# under <root>/<label>/ there and its streams are copied back into $WORKDIR at
# the teardown, so every reader of <name>.out and <name>.err finds them where a
# local service's are. Under RTPS discovery each host gets its own rtps.ini
# (lib.sh's pf_lib_rtps_ini, the unicast-peers form): SPDP, SEDP and the TCP
# data transport pinned to that host's address, the SPDP unicast port taken by
# the RTPS formula (SpdpPortMode=probe) and every host's ports named as unicast
# SPDP peers (SpdpSendAddrs), from pf.transport.peers when that key names a
# file and from the map's own placement otherwise. The registration wait is
# unchanged: the Register sees a service wherever it runs. app, reg and ovr are
# never placed. Records: PF_E2E_HOST lines in summary.txt, $WORKDIR/hostmap/.
#===========================================================================#
PF_HM_ON=0
declare -A PF_HM_ADDR=() PF_HM_SSH=() PF_HM_REPO=() PF_HM_BUILD=() PF_HM_ENV=() PF_HM_ROOT=() PF_HM_PIDS=()
declare -A PF_HM_HOST=()        # service directory name -> remote host name (absent = this host)
declare -A PF_HM_SID=() PF_HM_COUNT=() PF_HM_STAGED=()
declare -a PF_HM_PLACE=()       # the map's place lines, resolved once the document is read
PF_HM_LABEL="${PF_E2E_HOST_LABEL:-$(basename "$(dirname "$WORKDIR")")}"
PF_HM_PEER_MARGIN=12            # pf_TransportRtps.h's margin: the ports a host's count of participants leaves out
PF_HM_KEY_FILE="$(pf_lib_key pf.hosting.host_map)"
# THE TWO MAPS, read by lib.sh's pf_lib_read_host_maps: the product's placement (pf.hosting.host_map) and the harness's
# reach (PF_E2E_HOST_MAP). A reach file with no placement for this run is ignored; a placement on a host the reach
# does not name skips the run with its reason.
pf_lib_read_host_maps "$PF_HM_KEY_FILE"; pf_hm_rc=$?
if [ "$pf_hm_rc" = 77 ]; then echo "SKIP  run_document.sh: $PF_HM_SKIP" | tee -a "$WORKDIR/summary.txt"; exit 77; fi
[ "$pf_hm_rc" = 0 ] || exit "$pf_hm_rc"
if [ "$PF_HM_ON" = 1 ]; then
  # this host's services and the InfoRepo at this host's address (the command line's own values win)
  [ "$INFOREPO_HOST" = localhost ] && INFOREPO_HOST="${PF_HM_ADDR[local]}"
  if [ "$PF_DISCOVERY" != rtps ] && [ -z "$ADVERTISE" ]; then ADVERTISE="${PF_HM_ADDR[local]}"; fi
fi

# pf_hm_remote <host> <verb> [args...] -- one host_remote.sh command on a remote host, every argument quoted for its shell.
pf_hm_remote() {
  local host="$1" verb="$2" a cmd
  shift 2
  cmd="${PF_HM_REPO[$host]}/tests/e2e/host_remote.sh $verb"
  for a in "$@"; do cmd="$cmd $(printf '%q' "$a")"; done
  # shellcheck disable=SC2086
  ${PF_HM_SSH[$host]} "$cmd"
}
pf_hm_rundir() { printf '%s/%s' "${PF_HM_ROOT[$1]}" "$PF_HM_LABEL"; }

# pf_hm_args <host> -- the DDS arguments of a service on that host, one per line.
pf_hm_args() {
  local host="$1" rundir
  rundir="$(pf_hm_rundir "$host")"
  if [ "$PF_DISCOVERY" = rtps ]; then
    printf '%s\n' -DCPSConfigFile "$rundir/rtps.ini"
  else
    printf '%s\n' -DCPSConfigFile "$rundir/pf_transport.ini" -ORBListenEndpoints "iiop://${PF_HM_ADDR[$host]}:" \
      -DCPSInfoRepo "$INFOREPO_HOST:$INFOREPO_PORT"
  fi
}

# pf_hm_env <host> -- this shell's PF_* settings as that host's services take them: the harness's own and the root's
# host-local paths left out, a path under this run's workdir re-pointed to that host's run directory.
pf_hm_env() {
  local host="$1" v val rundir
  rundir="$(pf_hm_rundir "$host")"
  for v in $(compgen -e | /usr/bin/grep -E '^PF_' | sort); do
    case "$v" in
      PF_E2E_*|PF_BUILD_DIR|PF_F5_PHYS_CACHE|PF_RUNS_KEEP|pf.oracle.gpu_lock|PF_ORACLE_DUMP) continue ;;
    esac
    val="${!v}"
    case "$val" in "$WORKDIR"*) val="$rundir${val#"$WORKDIR"}" ;; esac
    printf 'export %s=%q\n' "$v" "$val"
  done
}

# pf_rtps_peers_file -- THE PEERS OF THIS RUN, as a peers file (`<address> <participants>` per host): the file the key
# pf.transport.peers names when it names one; else, under a host map, one written from the map's own placement
# ($WORKDIR/peers.txt: each host's address and the participants this run puts there). Prints its path, or nothing
# when the run has no peers (one host, no key: the multicast form).
pf_rtps_peers_file() {
  local keyed h
  keyed="$(pf_lib_key pf.transport.peers)"
  if [ -n "$keyed" ]; then printf '%s' "$keyed"; return 0; fi
  [ "$PF_HM_ON" = 1 ] || return 0
  for h in "${!PF_HM_ADDR[@]}"; do printf '%s %s\n' "${PF_HM_ADDR[$h]}" "${PF_HM_COUNT[$h]:-0}"; done | LC_ALL=C sort > "$WORKDIR/peers.txt"
  printf '%s' "$WORKDIR/peers.txt"
}

# pf_rtps_local_address <peers file> -- this host's own address among the peers: the host map's `local` when there is
# a map, else the line of the peers file whose address one of this host's interfaces holds.
pf_rtps_local_address() {
  local a
  if [ "$PF_HM_ON" = 1 ]; then printf '%s' "${PF_HM_ADDR[local]}"; return 0; fi
  for a in $(sed -e 's/#.*$//' "$1" | awk 'NF >= 2 {print $1}'); do
    if ip -4 -o addr show 2>/dev/null | awk '{split($4, b, "/"); print b[1]}' | /usr/bin/grep -qxF -- "$a"; then printf '%s' "$a"; return 0; fi
  done
  return 1
}

# pf_hm_rtps_ini <host> <file> -- that host's own RTPS discovery file in the unicast-peers form (lib.sh's
# pf_lib_rtps_ini; pf_TransportRtps.h): the data transport, SPDP and SEDP at its address; the SPDP unicast port by the
# formula 7400 + DG x domain + 10 + 2 x participant; every host's first <its participants + 12> such ports as peers.
pf_hm_rtps_ini() {
  local host="$1" file="$2"
  pf_lib_rtps_ini "$file" "$DOMAIN" "$(pf_lib_key pf.transport.domain_gain)" "$(pf_lib_key pf.transport.resend_period_s)" \
    "${PF_HM_ADDR[$host]}" "$PF_RTPS_PEERS" "${PF_E2E_RTPS_DEBUG:-0}"
}

# pf_hm_stage_all -- each remote host staged in ONE command: its transport file (or its rtps.ini), the run's PF_*
# environment, and one SERVICE line per service placed there.
pf_hm_stage_all() {
  local host name bundle rc
  mkdir -p "$WORKDIR/hostmap"
  : > "$WORKDIR/pids.remote"
  if [ "$PF_DISCOVERY" = rtps ]; then
    for host in "${!PF_HM_SSH[@]}"; do
      pf_hm_rtps_ini "$host" "$WORKDIR/hostmap/$host.rtps.ini" || return 1
    done
  fi
  for host in "${!PF_HM_SSH[@]}"; do
    [ "${PF_HM_COUNT[$host]:-0}" -gt 0 ] || continue
    bundle="$WORKDIR/hostmap/$host.bundle"
    {
      if [ "$PF_DISCOVERY" = rtps ]; then
        echo "FILE rtps.ini"; cat "$WORKDIR/hostmap/$host.rtps.ini"; echo "END_FILE"
      else
        echo "FILE pf_transport.ini"
        printf '%s\n' '[common]' 'DCPSGlobalTransportConfig=$file' '' '[transport/pf_tcp]' 'transport_type=tcp' \
          "local_address=${PF_HM_ADDR[$host]}:"
        echo "END_FILE"
      fi
      echo "FILE pf_env.sh"; pf_hm_env "$host"; echo "END_FILE"
      [ -n "${PF_E2E_RESTART_DIR:-}" ] && { echo "FILE restart27/.keep"; echo "END_FILE"; }
      for name in $REGISTRANT_DIRS; do
        [ "${PF_HM_HOST[$name]:-}" = "$host" ] || continue
        echo "SERVICE $name $(doc_template_for "$name") $(doc_binary_for "$name") $(doc_ini_for "$name") ${PF_HM_SID[$name]}"
      done
    } > "$bundle"
    pf_hm_remote "$host" stage "$(pf_hm_rundir "$host")" "${PF_HM_REPO[$host]}" "${PF_HM_BUILD[$host]}" "$DOMAIN" \
      "${PF_HM_PIDS[$host]:--}" "$PF_HM_LABEL" < "$bundle" > "$WORKDIR/hostmap/$host.stage.out" 2>&1
    rc=$?
    sed "s/^/  $host: /" "$WORKDIR/hostmap/$host.stage.out" | tee -a "$WORKDIR/summary.txt"
    [ "$rc" = 0 ] || return 1
    PF_HM_STAGED[$host]=1
  done
  return 0
}

# pf_hm_launch <name> [args...] -- launch()'s remote form: one start command; the pid it answers is that host's.
pf_hm_launch() {
  local name="$1" host bin out pid
  local -a extra=()
  shift
  host="${PF_HM_HOST[$name]}"; bin="$(doc_binary_for "$name")"
  [ -n "$CHAOS_SERVICE" ] && [ "$name" = "$CHAOS_SERVICE" ] && extra+=("PF_CHAOS=$CHAOS_SPEC")
  # shellcheck disable=SC2046
  out="$(pf_hm_remote "$host" start "$(pf_hm_rundir "$host")" "${PF_HM_ENV[$host]:-}" "$name" "$bin" \
           "${extra[@]+"${extra[@]}"}" -- "$@" $(pf_hm_args "$host") < /dev/null 2>&1)"
  pid="$(printf '%s\n' "$out" | awk '$1=="STARTED"{print $3}' | tail -1)"
  [ -n "$pid" ] || fail "could not start $name on $host: $out"
  echo "$name $host $pid" >> "$WORKDIR/pids.remote"
  echo "  launched $name ($bin) on $host (${PF_HM_ADDR[$host]}) pid=$pid" | tee -a "$WORKDIR/summary.txt"
}

# pf_hm_wait_banner <name> <seconds> -- the startup banner, wherever the service runs.
pf_hm_wait_banner() {
  local name="$1" limit="$2" host="${PF_HM_HOST[$1]:-}" out
  if [ -z "$host" ]; then
    pf_lib_wait_for "$WORKDIR/$name.out" "$(doc_banner_for "$name")" "$limit" "$name startup banner"
    return
  fi
  out="$(pf_hm_remote "$host" banner "$(pf_hm_rundir "$host")" "$name" "$limit" "$(doc_banner_for "$name")" < /dev/null 2>&1)" && return 0
  printf '%s\n' "$out"
  return 1
}

# pf_hm_stop_all -- every remote host's services of this run stopped as teardown() stops the local ones (TERM, the fifo
# token, 10 s, KILL), each host bounded by a timeout; pf_hm_collect_all -- their streams and that host's own records
# of the run copied back into the workdir.
# A stop that did not reach its host (the control channel, the timeout) is tried once more, and one that still did not
# is named and fails the run (REMOTE_STOP_FAILED): that host's services of this run may still be alive.
REMOTE_STOP_FAILED=0
pf_hm_stop_all() {
  local host attempt rc
  for host in "${!PF_HM_STAGED[@]}"; do
    for attempt in 1 2; do
      # shellcheck disable=SC2086
      timeout 120 ${PF_HM_SSH[$host]} "${PF_HM_REPO[$host]}/tests/e2e/host_remote.sh stop $(printf '%q' "$(pf_hm_rundir "$host")")" \
        < /dev/null 2>&1 | sed "s/^/  $host: /" | tee -a "$WORKDIR/summary.txt"
      rc="${PIPESTATUS[0]}"
      [ "$rc" = 0 ] && break
      echo "  $host: the remote stop ended with status $rc (attempt $attempt)" | tee -a "$WORKDIR/summary.txt"
    done
    if [ "$rc" != 0 ]; then
      REMOTE_STOP_FAILED=1
      echo "PF_E2E_REMOTE_STOP host=$host failed=1: this run's services on $host may still be alive" | tee -a "$WORKDIR/summary.txt"
    fi
  done
}
pf_hm_collect_all() {
  local host n
  for host in "${!PF_HM_STAGED[@]}"; do
    # shellcheck disable=SC2086
    timeout 600 ${PF_HM_SSH[$host]} "${PF_HM_REPO[$host]}/tests/e2e/host_remote.sh streams $(printf '%q' "$(pf_hm_rundir "$host")")" \
      < /dev/null 2> "$WORKDIR/hostmap/$host.streams.err" | tar -C "$WORKDIR" -xf - 2>> "$WORKDIR/hostmap/$host.streams.err"
    for n in remote_pids.txt remote_launch.log; do
      [ -e "$WORKDIR/$n" ] && mv -f "$WORKDIR/$n" "$WORKDIR/hostmap/$host.$n"
    done
    echo "  $host: streams copied back: $(awk -v h="$host" '$2==h{print $1}' "$WORKDIR/pids.remote" | sort -u | while read -r n; do [ -s "$WORKDIR/$n.out" ] && echo "$n"; done | wc -l) of $(awk -v h="$host" '$2==h{print $1}' "$WORKDIR/pids.remote" | sort -u | wc -l) services have a stream here" \
      | tee -a "$WORKDIR/summary.txt"
  done
}

# pf_hm_preflight -- THE PAIR PRE-FLIGHT, THE HARNESS'S COPY: EVERY PARENT-CHILD PAIR CONNECTED BOTH WAYS BEFORE
# ANYTHING IS SUBMITTED. In the product this is the conductor's supervisor's (pf_PairPreflight.h, the same rule, run
# before a deployment is reported ready); this harness launches its own constellations, so it keeps a copy, on by
# default, governed by the product's two keys: pf.hosting.pair_preflight_wait_s (default 15) and
# pf.hosting.pair_preflight_repair_s (default 60). PF_E2E_PAIR_PREFLIGHT=<wait seconds>[,<repair seconds>] names
# other seconds for one run (PF_E2E_PAIR_PREFLIGHT=off skips it); a --chaos run skips it (it injects the very fault
# the pre-flight would repair). The first
# K = 64 stand-up across two hosts left one feeder with no TCP link to one of its own leaves (the permanent pair
# miss: one of the two links a master and a child hold); the services' repair (pf.hosting.pair_repair) acts at the first request,
# INSIDE the submission (30 s of waiting, the writer re-created, the leaf restarted: 56 s), and the next submission of
# that constellation then failed in the same gate. Here, once every service is registered and the restart watcher is up,
# the socket tables of this host and of every remote host (host_remote.sh sockets) are read once a second
# (tests/e2e/pair_preflight.py: a pair is complete when each process holds a connection to a listener of the other);
# a pair still incomplete after <wait> seconds has its CHILD restarted through the restart watcher's own path
# (req.<id> for a leaf, reqmaster.<id> for a mid: nothing has been asked of it yet), once, and the tables are read
# again for up to <repair> seconds (default 60). Whatever the end, the run goes on (the services' own gates stand
# behind it). With or without a host map. Record: one PF_E2E_PREFLIGHT line in summary.txt and
# $WORKDIR/hostmap/preflight.txt (every reading that found a pair missing).
# PF_E2E_PAIR_PREFLIGHT_TEST=<child directory name>: that child's pair reads as missing until it has been restarted
# (the restart path on a healthy tree).
# THE PRE-FLIGHT'S RESULT, for the services (the key pf.hosting.pair_preflight_result): `outcome <complete|incomplete>`,
# then one `child <id> <verdict>` line per child whose pair is read incomplete at the end (incomplete) or is restarted and
# then held (repaired). A child the file does not name held from the first reading. Written by rename.
pf_hm_preflight_result() {
  local outcome="$1" asked="$2" out="$3" f="$WORKDIR/hostmap/preflight.result" id name
  {
    echo "outcome $outcome"
    printf '%s\n' "$out" | /usr/bin/grep -a '^MISSING' | sed -n 's/.* child_id=\([0-9]*\) .*/child \1 incomplete/p' | sort -u
    for name in $asked; do
      id="$(/usr/bin/grep -a "preflight: $name (id " "$WORKDIR/summary.txt" 2>/dev/null | sed -n 's/.*(id \([0-9]*\),.*/\1/p' | head -1)"
      [ -n "$id" ] && ! printf '%s\n' "$out" | /usr/bin/grep -aq "child_id=$id " && echo "child $id repaired"
    done
  } > "$f.tmp" 2>/dev/null && mv -f "$f.tmp" "$f"
}
pf_hm_preflight() {
  local spec="${PF_E2E_PAIR_PREFLIGHT:-}" wait repair t0 now deadline out rc host phase=wait asked="" answered w line id kind child lacks
  if [ "$spec" = off ]; then echo "  pair pre-flight: off (PF_E2E_PAIR_PREFLIGHT=off)" | tee -a "$WORKDIR/summary.txt"; return 0; fi
  if [ -n "$CHAOS_SERVICE" ]; then echo "  pair pre-flight: not run under --chaos" | tee -a "$WORKDIR/summary.txt"; return 0; fi
  [ -n "$spec" ] || spec="$(pf_lib_key pf.hosting.pair_preflight_wait_s),$(pf_lib_key pf.hosting.pair_preflight_repair_s)"
  wait="${spec%%,*}"; repair="${spec#*,}"
  [ "$repair" = "$spec" ] && repair="$(pf_lib_key pf.hosting.pair_preflight_repair_s)"
  case "$wait$repair" in *[!0-9]*|'') echo "  PF_E2E_PAIR_PREFLIGHT wants <seconds>[,<seconds>], got '$spec': not run" | tee -a "$WORKDIR/summary.txt"; return 0 ;; esac
  mkdir -p "$WORKDIR/hostmap"
  : > "$WORKDIR/hostmap/preflight.txt"
  t0=$(date +%s%3N); deadline=$(( t0 + wait * 1000 ))
  while :; do
    ss -Htanp 2>/dev/null | /usr/bin/grep -a 'users:(("pf_' > "$WORKDIR/hostmap/local.sockets"
    for host in "${!PF_HM_STAGED[@]}"; do
      pf_hm_remote "$host" sockets < /dev/null > "$WORKDIR/hostmap/$host.sockets" 2>/dev/null
    done
    if [ "$phase" = wait ] && [ -n "${PF_E2E_PAIR_PREFLIGHT_TEST:-}" ]; then
      out="$(python3 "$REPO_ROOT/tests/e2e/pair_preflight.py" "$PROBLEM" "$PLAN" "$WORKDIR" --test "$PF_E2E_PAIR_PREFLIGHT_TEST" 2>&1)"; rc=$?
    else
      out="$(python3 "$REPO_ROOT/tests/e2e/pair_preflight.py" "$PROBLEM" "$PLAN" "$WORKDIR" 2>&1)"; rc=$?
    fi
    now=$(date +%s%3N)
    if [ "$rc" = 0 ]; then
      echo "PF_E2E_PREFLIGHT $(printf '%s\n' "$out" | head -1) waited_ms=$((now - t0)) phase=$phase restarted=${asked:-none} outcome=complete" | tee -a "$WORKDIR/summary.txt"
      pf_hm_preflight_result complete "$asked" ""
      return 0
    fi
    { echo "== $(date -u +%FT%T.%3NZ) phase=$phase since_ms=$((now - t0))"; printf '%s\n' "$out"; } >> "$WORKDIR/hostmap/preflight.txt"
    if [ "$now" -lt "$deadline" ]; then sleep 1; continue; fi
    # PF_E2E_PAIR_PREFLIGHT_REPAIR=off reads and records the pairs and asks for NO restart (the pre-flight's repair off:
    # an incomplete pair is then met by the services' own gates and repair, which is what the repair-then-submit test wants)
    if [ "$phase" = wait ] && [ -n "${PF_E2E_RESTART_DIR:-}" ] && [ -n "$RESTART_WATCHER_PID" ] && [ "$rc" = 1 ] && [ "${PF_E2E_PAIR_PREFLIGHT_REPAIR:-on}" != off ]; then
      # each incomplete pair's child, once, by the restart watcher (it serves one request at a time)
      while IFS= read -r line; do
        case "$line" in MISSING*) ;; *) continue ;; esac
        child="$(printf '%s' "$line" | sed -n 's/.* child=\([^ ]*\) .*/\1/p')"
        id="$(printf '%s' "$line" | sed -n 's/.* child_id=\([0-9]*\) .*/\1/p')"
        kind="$(printf '%s' "$line" | sed -n 's/.* kind=\([a-z]*\) .*/\1/p')"
        lacks="$(printf '%s' "$line" | sed -n 's/.* lacks=\([a-z_]*\).*/\1/p')"
        [ -n "$id" ] && [ "$lacks" != process ] || continue
        case " $asked " in *" $child "*) continue ;; esac
        if [ "$kind" = master ]; then : > "$PF_E2E_RESTART_DIR/reqmaster.$id"; else : > "$PF_E2E_RESTART_DIR/req.$id"; fi
        asked="$asked $child"
        echo "  preflight: $child (id $id, $kind) lacks $lacks after ${wait}s: restart asked" | tee -a "$WORKDIR/summary.txt"
        w=0
        while [ "$w" -lt 300 ] && [ ! -e "$PF_E2E_RESTART_DIR/done.$id" ] && [ ! -e "$PF_E2E_RESTART_DIR/refused.$id" ] && [ ! -e "$PF_E2E_RESTART_DIR/failed.$id" ]; do
          sleep 0.2; w=$((w + 1))
        done
      done <<< "$out"
      asked="${asked# }"
      phase=repair; deadline=$(( $(date +%s%3N) + repair * 1000 ))
      [ -n "$asked" ] && continue
    fi
    echo "PF_E2E_PREFLIGHT $(printf '%s\n' "$out" | head -1) waited_ms=$((now - t0)) phase=$phase restarted=${asked:-none} outcome=incomplete" | tee -a "$WORKDIR/summary.txt"
    pf_hm_preflight_result incomplete "$asked" "$out"
    printf '%s\n' "$out" | /usr/bin/grep -a '^MISSING' | sed 's/^/  preflight: /' | tee -a "$WORKDIR/summary.txt"
    return 0
  done
}

# pf_hm_nic <tag> -- every host's NIC counters (the interface that holds its address), one PF_E2E_HOST line each.
pf_hm_nic() {
  local tag="$1" host dev line
  [ "$PF_HM_ON" = 1 ] || return 0
  dev="$(ip -4 -o addr show 2>/dev/null | awk -v a="${PF_HM_ADDR[local]}" '{split($4, b, "/"); if (b[1] == a) {print $2; exit}}')"
  [ -n "$dev" ] && echo "PF_E2E_HOST nic tag=$tag host=local dev=$dev rx_bytes=$(cat "/sys/class/net/$dev/statistics/rx_bytes") tx_bytes=$(cat "/sys/class/net/$dev/statistics/tx_bytes") ms=$(date +%s%3N)" \
    | tee -a "$WORKDIR/summary.txt"
  for host in "${!PF_HM_STAGED[@]}"; do
    line="$(pf_hm_remote "$host" nic "${PF_HM_ADDR[$host]}" < /dev/null 2>/dev/null | awk '$1=="NIC"{print "dev="$2" rx_bytes="$3" tx_bytes="$4" ms="$5}')"
    echo "PF_E2E_HOST nic tag=$tag host=$host $line" | tee -a "$WORKDIR/summary.txt"
  done
}

#--------------------------------------------------------------------------
# Teardown -- runs on every exit path.  run_generalized.sh's, verbatim in
# shape: the same TERM, the same real-token FIFO write, the same 10s grace, the
# same SIGKILL reporting, the same fd close idiom.
#--------------------------------------------------------------------------
declare -a PIDS=()
declare -a PIDNAMES=()
declare -a FIFO_FDS=()
INFOREPO_PID=""

#===========================================================================#
# THE DISCOVERY FORM (pf.transport.discovery; pf_Config.h, pf_TransportRtps.h).
#
# rtps (the key's default): the whole constellation is launched with OpenDDS's
# peer-to-peer RTPS discovery and NO DCPSInfoRepo is started. Every process
# takes `-DCPSConfigFile <workdir>/rtps.ini`, written by lib.sh's
# pf_lib_rtps_ini exactly as the product writes it:
#   * the MULTICAST form on one host with no peers (DG = 2, PG = 2,
#     ResendPeriod = 1: a domain gain that keeps the SPDP port inside 16 bits,
#     a resend period under which a stand-up is about four times faster than
#     under the 30 s default);
#   * the UNICAST-PEERS form when pf.transport.peers names a file or a host
#     map places a service on another host: every endpoint pinned to this
#     host's address, the SPDP port by the RTPS formula, every host's ports
#     named. Written when the placements are known (pf_rtps_setup, below).
# The data transport is TCP in both; the writers are at transport priority 0.
#
# repository (named by the key, or by --inforepo-port on this command line):
# a DCPSInfoRepo is started first and every process takes
# `-DCPSInfoRepo <host>:<port>`, as these launch lines always did.
#
# PF_E2E_RTPS_DEBUG=<n>, a harness diagnostic: OpenDDS's own DCPSDebugLevel in
# the generated file (level 4 logs SEDP's match decisions).
#===========================================================================#
PF_RTPS_PEERS=""
if [ "$PF_DISCOVERY" = rtps ]; then
  pf_lib_rtps_ini "$WORKDIR/rtps.ini" "$DOMAIN" "$(pf_lib_key pf.transport.domain_gain)" \
    "$(pf_lib_key pf.transport.resend_period_s)" "" "" "${PF_E2E_RTPS_DEBUG:-0}" \
    || { echo "run_document.sh: could not write $WORKDIR/rtps.ini" >&2; exit 1; }
  PF_DISCOVERY_ARGS=(-DCPSConfigFile "$WORKDIR/rtps.ini")
else
  PF_DISCOVERY_ARGS=(-DCPSInfoRepo "$INFOREPO_HOST:$INFOREPO_PORT")
fi
# pf_rtps_setup -- once the placements are known: this host's file in the unicast-peers form when the run has peers.
pf_rtps_setup() {
  local addr
  [ "$PF_DISCOVERY" = rtps ] || return 0
  PF_RTPS_PEERS="$(pf_rtps_peers_file)"
  [ -n "$PF_RTPS_PEERS" ] || { echo "  discovery: rtps, multicast SPDP (no peers file, one host)" | tee -a "$WORKDIR/summary.txt"; return 0; }
  [ -r "$PF_RTPS_PEERS" ] || { echo "  pf.transport.peers names no readable file: '$PF_RTPS_PEERS'" | tee -a "$WORKDIR/summary.txt"; return 1; }
  addr="$(pf_rtps_local_address "$PF_RTPS_PEERS")" \
    || { echo "  no line of the peers file $PF_RTPS_PEERS names an address of this host" | tee -a "$WORKDIR/summary.txt"; return 1; }
  pf_lib_rtps_ini "$WORKDIR/rtps.ini" "$DOMAIN" "$(pf_lib_key pf.transport.domain_gain)" \
    "$(pf_lib_key pf.transport.resend_period_s)" "$addr" "$PF_RTPS_PEERS" "${PF_E2E_RTPS_DEBUG:-0}" || return 1
  echo "  discovery: rtps, unicast SPDP peers from $PF_RTPS_PEERS ($(pf_lib_peer_addrs "$PF_RTPS_PEERS" "$DOMAIN" "$(pf_lib_key pf.transport.domain_gain)" | awk -F, '{print NF}') addresses), this host at $addr" \
    | tee -a "$WORKDIR/summary.txt"
}
APP_PID=""
TORN_DOWN=0
# THE RESTART DIRECTORY: where a master writes a restart request
# (req.<child service id>; pf.hosting.pair_repair=on), where the
# application's submission gate writes one (reqmaster.<id>;
# pf.gate.results_match_wait_s, on by default) and where this harness's pair
# pre-flight writes its own; this harness answers in it (done.<id> |
# refused.<id> | failed.<id>). Exported so every service sees it. ALWAYS: the
# submission gate and the pre-flight are on with no setting. In the product the
# conductor's supervisor owns a restart; this is the harness's stand-in.
RESTART_WATCHER_PID=""
export PF_E2E_RESTART_DIR="$WORKDIR/restart27"
mkdir -p "$PF_E2E_RESTART_DIR"
# the services read the directory, and where the pair pre-flight leaves its result, as KEYS (pf.hosting.restart_dir,
# pf.hosting.pair_preflight_result): both are added to the PF_CONFIG every process of this run is started with.
mkdir -p "$WORKDIR/hostmap"
export PF_CONFIG="${PF_CONFIG:+$PF_CONFIG;}pf.hosting.restart_dir=$PF_E2E_RESTART_DIR;pf.hosting.pair_preflight_result=$WORKDIR/hostmap/preflight.result"
: > "$WORKDIR/restart27.log"
: > "$WORKDIR/restart27.pids"

# pf_hosting_summary -- WHAT EVERY PROCESS OF THE RUN COST ITS HOST, from the processes' own records. Each service and
# the application writes `PF_HOSTING event=exit role=.. service=.. pid=.. memory_peak_mb=.. memory_peak_pss_mb=..
# clock_rate=.. discovery_bytes_per_s=..` on its own stream when it exits (pf_Hosting.h; no switch). They are gathered
# here, the other hosts' streams included, into hosting.tsv -- the table a placement of THIS tree can be computed from --
# and one PF_E2E_HOSTING line. The sums are sums of each process's own peak (an upper bound of the peak together). A
# process that had to be killed wrote no record: `records` says how many did.
pf_hosting_summary() {
  local out="$WORKDIR/hosting.tsv"
  printf 'stream\trole\tservice\tpid\tmemory_peak_mb\tmemory_peak_pss_mb\tclock_rate\tdiscovery_bytes_per_s\n' > "$out"
  local f
  for f in "$WORKDIR"/*.out; do
    [ -e "$f" ] || continue
    awk -v s="$(basename "$f" .out)" 'BEGIN { OFS = "\t" }
      /^PF_HOSTING event=exit / {
        split("", v)
        for (i = 3; i <= NF; i++) { k = $i; sub(/=.*/, "", k); x = $i; sub(/^[^=]*=/, "", x); v[k] = x }
        print s, v["role"], v["service"], v["pid"], v["memory_peak_mb"], v["memory_peak_pss_mb"], v["clock_rate"], v["discovery_bytes_per_s"]
      }' "$f" >> "$out" 2>/dev/null
  done
  awk -F'\t' 'NR > 1 { n++; rss += $5; pss += $6; if ($6 + 0 > pm) pm = $6 + 0
                        if (n == 1 || $7 + 0 < lo) lo = $7 + 0; if (n == 1 || $7 + 0 > hi) hi = $7 + 0; d += $8 }
    END { printf "PF_E2E_HOSTING records=%d memory_peak_mb_sum=%.0f memory_peak_pss_mb_sum=%.0f memory_peak_pss_mb_max=%.0f clock_rate_min=%.7f clock_rate_max=%.7f discovery_bytes_per_s_sum=%.0f table=hosting.tsv\n", n, rss, pss, pm, lo, hi, d }' \
    "$out" | tee -a "$WORKDIR/summary.txt"
}

teardown() {
  [ "$TORN_DOWN" = 1 ] && return
  TORN_DOWN=1

  echo "--- teardown ---" | tee -a "$WORKDIR/summary.txt"

  local i
  for i in "${!PIDS[@]}"; do
    kill -TERM "${PIDS[$i]}" 2>/dev/null
  done
  # the restart watcher and every process it relaunched (they are
  # not in PIDS: the watcher is a subshell). Nothing here when unset.
  if [ -n "$RESTART_WATCHER_PID" ]; then
    kill -TERM "$RESTART_WATCHER_PID" 2>/dev/null
    local rname rpid
    while read -r rname rpid; do
      [ -n "$rpid" ] && kill -TERM "$rpid" 2>/dev/null
    done < "$WORKDIR/restart27.pids"
  fi

  # pf_App, pf_RegService and pf_OvrService block in `cin >>`, and std::signal
  # installs with restart semantics, so the blocked read resumes rather than
  # failing. It must be a real token: operator>> skips whitespace, so a bare
  # newline leaves the read blocked and the process has to be SIGKILLed.
  local fd
  for fd in "${FIFO_FDS[@]}"; do
    printf '1\n' >&"$fd" 2>/dev/null
  done

  # the services on the other hosts, as every local one has its TERM and its token
  [ "$PF_HM_ON" = 1 ] && pf_hm_stop_all

  local waited=0
  while [ "$waited" -lt 100 ]; do
    local alive=0
    for i in "${!PIDS[@]}"; do
      kill -0 "${PIDS[$i]}" 2>/dev/null && alive=1
    done
    [ "$alive" = 0 ] && break
    sleep 0.1
    waited=$((waited + 1))
  done

  for i in "${!PIDS[@]}"; do
    if kill -0 "${PIDS[$i]}" 2>/dev/null; then
      echo "  SIGKILL required: ${PIDNAMES[$i]} (pid ${PIDS[$i]})" | tee -a "$WORKDIR/summary.txt"
      kill -KILL "${PIDS[$i]}" 2>/dev/null
    fi
  done
  if [ -n "$RESTART_WATCHER_PID" ]; then
    local rw=0
    while [ "$rw" -lt 50 ]; do
      local ralive=0 rn rp
      while read -r rn rp; do kill -0 "$rp" 2>/dev/null && ralive=1; done < "$WORKDIR/restart27.pids"
      [ "$ralive" = 0 ] && break
      sleep 0.1; rw=$((rw + 1))
    done
    while read -r rn rp; do
      if kill -0 "$rp" 2>/dev/null; then
        echo "  SIGKILL required: $rn (restarted, pid $rp)" | tee -a "$WORKDIR/summary.txt"
        kill -KILL "$rp" 2>/dev/null
      fi
    done < "$WORKDIR/restart27.pids"
  fi

  if [ -n "$INFOREPO_PID" ]; then
    kill -TERM "$INFOREPO_PID" 2>/dev/null
    waited=0
    while [ "$waited" -lt 50 ] && kill -0 "$INFOREPO_PID" 2>/dev/null; do
      sleep 0.1
      waited=$((waited + 1))
    done
    if kill -0 "$INFOREPO_PID" 2>/dev/null; then
      echo "  SIGKILL required: DCPSInfoRepo (pid $INFOREPO_PID)" | tee -a "$WORKDIR/summary.txt"
      kill -KILL "$INFOREPO_PID" 2>/dev/null
    fi
  fi

  # HOW EACH SERVICE ENDED. A service that is asked to stop returns 0 from its main; any other status -- 139 a
  # segmentation fault, 134 an abort, 137 the KILL above -- is named here, because a process can print its shutdown
  # message and still not end cleanly (met: one master in seventeen ended with no at-exit record).
  local st abnormal=0
  for i in "${!PIDS[@]}"; do
    st=0; { wait "${PIDS[$i]}"; st=$?; } 2>/dev/null
    # (the application's own exit code is the run's verdict and is reported where it exits: not counted here)
    if [ "$st" != 0 ] && [ "$st" != 127 ] && [ "${PIDNAMES[$i]}" != app ]; then
      abnormal=$((abnormal + 1))
      echo "  exit status $st: ${PIDNAMES[$i]} (pid ${PIDS[$i]})" | tee -a "$WORKDIR/summary.txt"
    fi
  done
  echo "PF_E2E_EXIT services=${#PIDS[@]} abnormal=$abnormal" | tee -a "$WORKDIR/summary.txt"
  [ -n "$INFOREPO_PID" ] && { wait "$INFOREPO_PID"; } 2>/dev/null

  # `exec {fd}>&-` would treat fd as a *name* to assign, not a number to close.
  for fd in "${FIFO_FDS[@]}"; do eval "exec ${fd}>&-" 2>/dev/null; done

  # the counters, then the other hosts' streams back into this workdir, where every reader looks for them
  if [ "$PF_HM_ON" = 1 ]; then pf_hm_nic teardown; pf_hm_collect_all; fi

  # every process's own hosting record, as each has exited and every stream is here
  pf_hosting_summary

  echo "  teardown complete" | tee -a "$WORKDIR/summary.txt"
}
# An interrupt or a termination tears the lane down and ends it (130, 143): a handler that returned into the
# script would let its later steps start what the teardown has just stopped.
trap teardown EXIT
trap 'teardown; exit 130' INT
trap 'teardown; exit 143' TERM

fail() {
  echo "FAIL: $*" | tee -a "$WORKDIR/summary.txt" >&2
  echo "--- tail of every stream ---" | tee -a "$WORKDIR/summary.txt"
  local f
  for f in "$WORKDIR"/*.out "$WORKDIR"/*.err; do
    [ -s "$f" ] || continue
    {
      echo "=== $(basename "$f") (last 40 lines) ==="
      tail -40 "$f"
    } | tee -a "$WORKDIR/summary.txt"
  done
  echo "workdir(s) retained: $WORKDIR" | tee -a "$WORKDIR/summary.txt" >&2
  echo "RESULT: FAIL (document $DOC_LABEL)" | tee -a "$WORKDIR/summary.txt" >&2
  exit 1
}

#--------------------------------------------------------------------------
# READ THE DOCUMENT.
#
# One python pass emits every fact this lane needs, as shell-assignable lines.
# It reads the document only; it writes nothing and it decides no byte of any
# model.
#--------------------------------------------------------------------------
RUN_START=$(date +%s)
: > "$WORKDIR/summary.txt"

PLAN="$WORKDIR/derived.txt"
# A function so that --then's second document is derived by the SAME pass.
derive_plan() {
python3 - "$1" <<'PYEOF'
import json, sys

MASTER_ROLES = ("priceMaster", "resourceMaster")
CHILD_ROLES  = ("priceSubproblem", "resourceSubproblem")

with open(sys.argv[1]) as handle:
    doc = json.load(handle)

topology = doc.get("topology") or {}
nodes    = topology.get("nodes") or {}
bounds   = topology.get("boundaries") or {}
res      = doc.get("resources") or {}
models   = res.get("models") or {}
datas    = res.get("data") or {}

rootId = topology.get("rootNodeId") or ""

# --- placement mode, and the explicit ids per (node, role) -----------------
modes = set()
masters = []   # (level, nodeId, serviceId, modelRef, role)
children = []  # (serviceId, nodeId, modelRef, role)

def levelOf(nodeId, seen=None):
    """Depth from the root, walked over the boundaries (parent -> child)."""
    if seen is None:
        seen = set()
    if nodeId == rootId or nodeId in seen:
        return 0
    seen.add(nodeId)
    for b in bounds.values():
        kids = b.get("childNodeIds") or ([b["childNodeId"]] if b.get("childNodeId") else [])
        if nodeId in kids:
            return 1 + levelOf(b.get("parentNodeId") or "", seen)
    return 0

for nodeId, node in nodes.items():
    for role, svc in (node.get("services") or {}).items():
        pl = svc.get("placement") or {}
        for key in ("explicit", "query", "spawn", "auto"):
            if key in pl:
                modes.add(key)
        ids = ((pl.get("explicit") or {}).get("serviceIds")) or []
        lvl = levelOf(nodeId)
        for sid in ids:
            if role in MASTER_ROLES:
                masters.append((lvl, nodeId, int(sid), svc.get("modelRef") or "", role))
            elif role in CHILD_ROLES:
                children.append((int(sid), nodeId, svc.get("modelRef") or "", role))

masterIds = set(m[2] for m in masters)

# A mid's SUB-half takes NO directory: its id is also a master id and the
# module is carried to the mid on the mid's own RMP_MODULE (pf_StagingPlan.h).
leaves = sorted(set(c for c in children if c[0] not in masterIds), key=lambda c: -c[0])

# Masters: the ROOT first, then each mid by increasing depth then id.
masters = sorted(set(masters), key=lambda m: (m[0], m[2]))

print("PLACEMENT_MODES=%s" % ",".join(sorted(modes) or ["none"]))
print("ROOT_NODE=%s" % rootId)

dirs = []
for i, (lvl, nodeId, sid, modelRef, role) in enumerate(masters):
    name = "rmp" if i == 0 else "rmp%d" % (i + 1)
    dirs.append(name)
    print("SERVICE=%s\t%d\t%s\t%s\t%s\t%d" % (name, sid, nodeId, role, modelRef, lvl))
for i, (sid, nodeId, modelRef, role) in enumerate(leaves):
    name = "sub%d" % (i + 1)
    dirs.append(name)
    print("SERVICE=%s\t%d\t%s\t%s\t%s\t%d" % (name, sid, nodeId, role, modelRef, levelOf(nodeId)))
print("REGISTRANT_DIRS=%s" % " ".join(dirs))

# --- the ROOT master's model: inline, or a file to install as Pf.zpl -------
rootModelFile = ""
rootModelKind = "none"
if masters:
    rootRef = masters[0][3]
    src = ((models.get(rootRef) or {}).get("source")) or {}
    if "inline" in src:
        rootModelKind = "inline"
    elif "file" in src:
        rootModelKind = "file"
        rootModelFile = src["file"]
print("ROOT_MODEL_KIND=%s" % rootModelKind)
print("ROOT_MODEL_FILE=%s" % rootModelFile)

# --- every FILE-backed resource, as a relative path to copy ----------------
for group in (models, datas):
    for rid, entry in group.items():
        src = (entry.get("source") or {})
        if "file" in src:
            print("COPYFILE=%s" % src["file"])

# --- THE COVERAGE COMBINATION ---------------------------------------------
# depth  : how many LEVELS the topology has (root only = 1)
# shape  : the per-boundary paradigm:binding sequence, ROOT-DOWN, deduplicated
#          in first-seen order, joined with '>'
# engines: engine@role@level triples, sorted
# place  : the placement form
depth = 1 + max([levelOf(n) for n in nodes] or [0])

seq = []
def walk(nodeId, seen):
    if nodeId in seen:
        return
    seen.add(nodeId)
    for bid in sorted(bounds):
        b = bounds[bid]
        if (b.get("parentNodeId") or "") != nodeId:
            continue
        token = "%s:%s" % (b.get("paradigm") or "?", b.get("binding") or "?")
        if token not in seq:
            seq.append(token)
        kids = b.get("childNodeIds") or ([b["childNodeId"]] if b.get("childNodeId") else [])
        for k in kids:
            walk(k, seen)
walk(rootId, set())

# THE ROLE DEFAULT IS APPLIED HERE, because the CODEC applies it and the reviewer
# reads the parsed document. pf_ProblemInput.cpp's defaultSolverEngineFor() is
# the table, and parseServiceBinding() is where the parser seeds it before
# parseSolver can override it -- so a document that omits `solver` and one that
# states the role default are the same document, and this lane's printed row must
# be the row the reviewer derives.
ROLE_DEFAULT_ENGINE = {
    "priceMaster":        "dip",
    "resourceMaster":     "cbc",
    "priceSubproblem":    "symphony",
    "resourceSubproblem": "clp",
}

triples = set()
for nodeId, node in nodes.items():
    lvl = levelOf(nodeId)
    for role, svc in (node.get("services") or {}).items():
        eng = ((svc.get("solver") or {}).get("engine")) or ROLE_DEFAULT_ENGINE.get(role, "dip")
        triples.add("%s@%s@%d" % (eng, role, lvl))

print("COV_DEPTH=%d" % depth)
print("COV_SHAPE=%s" % (">".join(seq) or "single_node"))
print("COV_ENGINES=%s" % ",".join(sorted(triples)))
print("COV_PLACEMENT=%s" % ("+".join(sorted(modes)) or "none"))
PYEOF
}
derive_plan "$PROBLEM" > "$PLAN" 2>"$WORKDIR/derive.err"

if [ ! -s "$PLAN" ]; then
  echo "run_document.sh: could not read '$PROBLEM'" >&2
  cat "$WORKDIR/derive.err" >&2
  exit 2
fi

getval() { /usr/bin/grep -m1 "^$1=" "$PLAN" | sed "s/^$1=//"; }

REGISTRANT_DIRS="$(getval REGISTRANT_DIRS)"
ROOT_MODEL_KIND="$(getval ROOT_MODEL_KIND)"
ROOT_MODEL_FILE="$(getval ROOT_MODEL_FILE)"
COV_DEPTH="$(getval COV_DEPTH)"
COV_SHAPE="$(getval COV_SHAPE)"
COV_ENGINES="$(getval COV_ENGINES)"
COV_PLACEMENT="$(getval COV_PLACEMENT)"

[ -n "$REGISTRANT_DIRS" ] || { echo "run_document.sh: the document names no explicit service ids -- this lane runs explicit placements only (see placement.deep_requires_explicit)" >&2; exit 2; }

# --then: the second document is submitted to the constellation the
# FIRST one derived, so it must name exactly the same services -- directory,
# service id and role, row for row. Anything else is refused here, before a
# process starts, rather than measured as a failure of the services.
PLAN2=""
if [ -n "$THEN" ]; then
  PLAN2="$WORKDIR/derived2.txt"
  derive_plan "$THEN" > "$PLAN2" 2>"$WORKDIR/derive2.err"
  if [ ! -s "$PLAN2" ]; then
    echo "run_document.sh: could not read the second document '$THEN'" >&2
    cat "$WORKDIR/derive2.err" >&2
    exit 2
  fi
  if ! cmp -s <(/usr/bin/grep '^SERVICE=' "$PLAN" | cut -f1,2,4) \
              <(/usr/bin/grep '^SERVICE=' "$PLAN2" | cut -f1,2,4); then
    echo "run_document.sh: --then refused: '$THEN' does not name the same services as '$PROBLEM'" >&2
    diff <(/usr/bin/grep '^SERVICE=' "$PLAN" | cut -f1,2,4) \
         <(/usr/bin/grep '^SERVICE=' "$PLAN2" | cut -f1,2,4) >&2
    exit 2
  fi
fi

{
  echo "document      : $PROBLEM"
  echo "source root   : $SOURCE_ROOT"
  echo "domain        : $DOMAIN"
  echo "inforepo port : $INFOREPO_PORT"
  echo "timeout       : ${TIMEOUT}s"
  echo "workdir       : $WORKDIR"
  echo "build dir     : $BUILD_DIR"
  echo "repo HEAD     : $(git -C "$REPO_ROOT" rev-parse HEAD)"
  echo "started       : $(date -u +%Y-%m-%dT%H:%M:%SZ)"
  echo "derived       : root model $ROOT_MODEL_KIND; services: $REGISTRANT_DIRS"
} | tee -a "$WORKDIR/summary.txt"

#--------------------------------------------------------------------------
# Stage.
#
# app, reg and ovr always; then one directory per service the document names.
# A second RMP or Subprob directory is a COPY of the tracked one with a
# different id written into its .ini, which is run_nested.sh's rmp2 recipe
# generalized (run_nested.sh, where it stages rmp2).
#--------------------------------------------------------------------------
echo "--- staging ---" | tee -a "$WORKDIR/summary.txt"

ALL_DIRS="app reg ovr $REGISTRANT_DIRS"

# --chaos SERVICE=SPEC, split and checked against what this run
# launches; the spec itself is the service's to judge.
if [ -n "$CHAOS_ARG" ]; then
  CHAOS_SERVICE="${CHAOS_ARG%%=*}"
  CHAOS_SPEC="${CHAOS_ARG#*=}"
  if [ -z "$CHAOS_SPEC" ] || [ "$CHAOS_SPEC" = "$CHAOS_ARG" ]; then
    fail "--chaos wants SERVICE=SPEC, got '$CHAOS_ARG'"
  fi
  case " $ALL_DIRS ${THEN:+app2 } " in
    *" $CHAOS_SERVICE "*) ;;
    *) fail "--chaos SERVICE must be one of: $ALL_DIRS${THEN:+ app2}; got '$CHAOS_SERVICE'" ;;
  esac
  echo "  chaos: PF_CHAOS='$CHAOS_SPEC' on $CHAOS_SERVICE's launch line" | tee -a "$WORKDIR/summary.txt"
fi
if [ -n "$REFUSED_SERVICE" ]; then
  case " ovr $REGISTRANT_DIRS " in
    *" $REFUSED_SERVICE "*) ;;
    *) fail "--expect-refused-start SERVICE must be one of: ovr $REGISTRANT_DIRS; got '$REFUSED_SERVICE'" ;;
  esac
  echo "  expecting $REFUSED_SERVICE to refuse its own start (its error stream matching '$REFUSED_ERE')" | tee -a "$WORKDIR/summary.txt"
fi
for d in $ALL_DIRS; do
  template="$(doc_template_for "$d")"
  [ -d "$REPO_ROOT/$template" ] || fail "no tracked directory to stage '$d' from (looked for $template)"
  rm -rf "${WORKDIR:?}/$d"
  cp -a "$REPO_ROOT/$template" "$WORKDIR/$d" || fail "could not stage $d from $template"
done

# The ids the DOCUMENT names, written into the staged .ini files. This is what
# makes the lane document-driven rather than constellation-driven.
while IFS=$'\t' read -r head sid nodeId role modelRef lvl; do
  name="${head#SERVICE=}"
  [ "$name" = "$head" ] && continue
  ini="$(doc_ini_for "$name")" || fail "no service-id .ini known for '$name'"
  printf '%s\n' "$sid" > "$WORKDIR/$name/$ini" \
    || fail "could not set $name's service id"
  echo "  $name <- $ini = $sid   ($nodeId $role model=$modelRef level=$lvl)" \
    | tee -a "$WORKDIR/summary.txt"
done < <(/usr/bin/grep '^SERVICE=' "$PLAN")

# the map's place lines, resolved against the services this document names (a directory name, or id:<service id>).
if [ "$PF_HM_ON" = 1 ]; then
  while IFS=$'\t' read -r head sid nodeId role modelRef lvl; do
    name="${head#SERVICE=}"
    [ "$name" = "$head" ] && continue
    PF_HM_SID[$name]="$sid"
  done < <(/usr/bin/grep '^SERVICE=' "$PLAN")
  for pf_hm_line in "${PF_HM_PLACE[@]+"${PF_HM_PLACE[@]}"}"; do
    read -r pf_hm_kw pf_hm_h pf_hm_rest <<< "$pf_hm_line"
    [ "$pf_hm_h" = local ] && continue
    [ -n "${PF_HM_ADDR[$pf_hm_h]:-}" ] || fail "pf.hosting.host_map places '$pf_hm_kw' on '$pf_hm_h', which the map does not define (host $pf_hm_h address=<A>)"
    [ -n "${PF_HM_SSH[$pf_hm_h]:-}" ] || fail "pf.hosting.host_map places '$pf_hm_kw' on '$pf_hm_h'; this harness starts a service on another host through PF_E2E_HOST_MAP's 'ssh $pf_hm_h <prefix>' line and that host's repo=, build= and root=, which it was not given"
    pf_hm_name=""
    case "$pf_hm_kw" in
      id:*) for name in "${!PF_HM_SID[@]}"; do [ "${PF_HM_SID[$name]}" = "${pf_hm_kw#id:}" ] && pf_hm_name="$name"; done ;;
      *)    [ -n "${PF_HM_SID[$pf_hm_kw]+set}" ] && pf_hm_name="$pf_hm_kw" ;;
    esac
    [ -n "$pf_hm_name" ] || fail "pf.hosting.host_map places '$pf_hm_kw', which this document does not name"
    PF_HM_HOST[$pf_hm_name]="$pf_hm_h"
  done
  # the participants each host will hold (the RTPS form's peer ports): reg, ovr, app and app2 here, then the services
  PF_HM_COUNT[local]=4
  for name in $REGISTRANT_DIRS; do
    pf_hm_h="${PF_HM_HOST[$name]:-local}"
    PF_HM_COUNT[$pf_hm_h]=$(( ${PF_HM_COUNT[$pf_hm_h]:-0} + 1 ))
  done
  for pf_hm_h in "${!PF_HM_ADDR[@]}"; do
    echo "PF_E2E_HOST host=$pf_hm_h address=${PF_HM_ADDR[$pf_hm_h]} participants=${PF_HM_COUNT[$pf_hm_h]:-0} discovery=$( [ "$PF_DISCOVERY" = rtps ] && echo rtps_unicast_peers || echo "repository@$INFOREPO_HOST:$INFOREPO_PORT" ) placed=$(for name in $REGISTRANT_DIRS; do [ "${PF_HM_HOST[$name]:-local}" = "$pf_hm_h" ] && [ "$pf_hm_h" != local ] && printf '%s,' "$name"; done)" \
      | tee -a "$WORKDIR/summary.txt"
  done
fi

for d in $ALL_DIRS; do
  bin="$(doc_binary_for "$d")" || fail "no binary known for directory '$d'"
  # a service placed on another host runs that host's own binary; its directory here keeps the id and the domain
  if [ -n "${PF_HM_HOST[$d]:-}" ]; then printf '%s\n' "$DOMAIN" > "$WORKDIR/$d/pf_Domain_Id.ini"; continue; fi
  pf_lib_install_binary "$BUILD_DIR/$bin" "$WORKDIR/$d" || fail "$PF_LIB_INSTALL_ERROR"
  printf '%s\n' "$DOMAIN" > "$WORKDIR/$d/pf_Domain_Id.ini"
done

#--------------------------------------------------------------------------
# The SOURCE ROOT the app reads.
#
# Inline models and data need no file. Every FILE-backed resource the document
# names is copied from --source-root at its RELATIVE path, because a relative
# path is load-bearing: corpus.md s2 records that a mid's own children's ids
# must arrive under the BARE name subprobs.data, which is why the one file in
# golden 3 is "inner/subprobs.data" rather than a bare name.
#
# app/ is scrubbed of the tracked demo models FIRST. When the root master is
# INLINE that scrub is the assertion run_inline.sh makes -- "the runtime could
# have compiled the file rather than the document's inline bytes" -- and when it
# is a FILE the scrub is harmless because the file is installed straight after.
#--------------------------------------------------------------------------
rm -f "$WORKDIR"/app/*.zpl

copied=0
while IFS= read -r line; do
  rel="${line#COPYFILE=}"
  [ "$rel" = "$line" ] && continue
  case "$rel" in /*|*..*) fail "the document names a file outside the source root: '$rel'" ;; esac
  src="$(source_of "$rel")"
  [ -f "$src" ] || fail "the document names '$rel' and $SOURCE_ROOT does not hold it"
  mkdir -p "$WORKDIR/app/$(dirname "$rel")" || fail "could not create app/$(dirname "$rel")"
  cp -f "$src" "$WORKDIR/app/$rel" || fail "could not stage $rel"
  echo "  staged file resource: $rel" | tee -a "$WORKDIR/summary.txt"
  copied=$((copied + 1))
done < <(/usr/bin/grep '^COPYFILE=' "$PLAN")

if [ "$ROOT_MODEL_KIND" = "file" ]; then
  # The RMP service hardcodes the Zimpl output basename (Pf.tbl / Pf.mps /
  # Pf.block) for the ROOT model, so a file-sourced root model is installed as
  # Pf.zpl -- run_generalized.sh's step, for run_generalized.sh's reason.
  [ -n "$ROOT_MODEL_FILE" ] || fail "the root master's model is a file source with no file name"
  cp -f "$(source_of "$ROOT_MODEL_FILE")" "$WORKDIR/app/Pf.zpl" \
    || fail "could not install $ROOT_MODEL_FILE as app/Pf.zpl"
  echo "  installed $ROOT_MODEL_FILE as app/Pf.zpl (root model is a FILE)" \
    | tee -a "$WORKDIR/summary.txt"
else
  # The inline default supplies the name Pf.zpl instead of this line.
  [ -z "$(find "$WORKDIR/app" -maxdepth 1 -name '*.zpl' -print -quit)" ] \
    || fail "app/ holds a .zpl and the root model is INLINE -- the run would prove nothing"
  echo "  installed NO model file (root model is INLINE; the inline default names it Pf.zpl)" \
    | tee -a "$WORKDIR/summary.txt"
fi

cp -f "$PROBLEM" "$WORKDIR/app/" || fail "could not stage $DOC_BASENAME"

# --then: the second app gets its own directory, staged exactly as app/ is --
# the tracked app directory, the build's pf_App, the domain, the demo models
# scrubbed, the second document's own file resources and root model -- so its
# results.json and its streams cannot overwrite the first's.
if [ -n "$THEN" ]; then
  THEN_BASENAME="$(basename "$THEN")"
  rm -rf "${WORKDIR:?}/app2"
  cp -a "$REPO_ROOT/app" "$WORKDIR/app2" || fail "could not stage app2"
  pf_lib_install_binary "$BUILD_DIR/pf_App" "$WORKDIR/app2" || fail "$PF_LIB_INSTALL_ERROR"
  printf '%s\n' "$DOMAIN" > "$WORKDIR/app2/pf_Domain_Id.ini"
  rm -f "$WORKDIR"/app2/*.zpl
  while IFS= read -r line; do
    rel="${line#COPYFILE=}"
    [ "$rel" = "$line" ] && continue
    case "$rel" in /*|*..*) fail "the second document names a file outside the source root: '$rel'" ;; esac
    [ -f "$(source_of "$rel")" ] || fail "the second document names '$rel' and $SOURCE_ROOT does not hold it"
    mkdir -p "$WORKDIR/app2/$(dirname "$rel")" && cp -f "$(source_of "$rel")" "$WORKDIR/app2/$rel" \
      || fail "could not stage $rel for the second document"
  done < <(/usr/bin/grep '^COPYFILE=' "$PLAN2")
  if [ "$(/usr/bin/grep -m1 '^ROOT_MODEL_KIND=' "$PLAN2" | sed 's/^ROOT_MODEL_KIND=//')" = "file" ]; then
    THEN_ROOT_FILE="$(/usr/bin/grep -m1 '^ROOT_MODEL_FILE=' "$PLAN2" | sed 's/^ROOT_MODEL_FILE=//')"
    cp -f "$(source_of "$THEN_ROOT_FILE")" "$WORKDIR/app2/Pf.zpl" \
      || fail "could not install $THEN_ROOT_FILE as app2/Pf.zpl"
  fi
  cp -f "$THEN" "$WORKDIR/app2/" || fail "could not stage $THEN_BASENAME"
  echo "  staged app2 for the second document $THEN_BASENAME (--then)" | tee -a "$WORKDIR/summary.txt"
fi

echo "  staged $(printf '%s' "$ALL_DIRS" | wc -w) directories; $copied file resource(s); staged $DOC_BASENAME; domain=$DOMAIN" \
  | tee -a "$WORKDIR/summary.txt"

mkdir -p "$WORKDIR/stdin"

# The discovery file's final form (the peers, when the run has any), then every remote host staged (one command
# each), then the counters before anything is launched.
pf_rtps_setup || fail "the RTPS discovery file could not be written (pf.transport.peers, pf.hosting.host_map)"
if [ "$PF_HM_ON" = 1 ]; then
  pf_hm_stage_all || fail "a remote host could not be staged (pf.hosting.host_map, PF_E2E_HOST_MAP)"
  pf_hm_nic staged
fi

#--------------------------------------------------------------------------
# Launch -- run_generalized.sh's launch(), unchanged except for the table
# lookup.
#--------------------------------------------------------------------------
launch() {
  local name="$1"
  shift
  local bin fifo fd
  bin="$(doc_binary_for "$name")" || fail "no binary known for '$name'"
  # a service the map places on another host
  if [ -n "${PF_HM_HOST[$name]:-}" ]; then pf_hm_launch "$name" "$@"; return; fi
  fifo="$WORKDIR/stdin/$name.fifo"

  rm -f "$fifo"
  mkfifo "$fifo" || fail "could not create fifo for $name"
  # O_RDWR keeps the FIFO open for the process lifetime without blocking, so
  # the service's `cin` never sees EOF; EOF turns the main loops into
  # 100%-CPU busy spins.
  exec {fd}<>"$fifo" || fail "could not open fifo for $name"
  FIFO_FDS+=("$fd")

  # --chaos reaches the ONE service it names, on its own line;
  # every other launch is unchanged by it.
  local chaos_spec=""
  [ -n "$CHAOS_SERVICE" ] && [ "$name" = "$CHAOS_SERVICE" ] && chaos_spec="$CHAOS_SPEC"
  if [ -n "$chaos_spec" ]; then
    ( cd "$WORKDIR/$name" && exec stdbuf -oL -eL env "PF_CHAOS=$chaos_spec" "./$bin" "$@" \
        "${PF_ADDRESS_ARGS[@]+"${PF_ADDRESS_ARGS[@]}"}" "${PF_DISCOVERY_ARGS[@]}" ) \
      <&"$fd" > "$WORKDIR/$name.out" 2> "$WORKDIR/$name.err" &
  else
    ( cd "$WORKDIR/$name" && exec stdbuf -oL -eL "./$bin" "$@" \
        "${PF_ADDRESS_ARGS[@]+"${PF_ADDRESS_ARGS[@]}"}" "${PF_DISCOVERY_ARGS[@]}" ) \
      <&"$fd" > "$WORKDIR/$name.out" 2> "$WORKDIR/$name.err" &
  fi

  local pid=$!
  PIDS+=("$pid")
  PIDNAMES+=("$name")
  [ "$name" = "app" ] && APP_PID="$pid"
  echo "$name $pid" >> "$WORKDIR/pids"
  echo "  launched $name ($bin) pid=$pid" | tee -a "$WORKDIR/summary.txt"
}

echo "--- launch ---" | tee -a "$WORKDIR/summary.txt"

# --advertise -- the run's transport file, and the arguments every
# service, app and pf_App line below takes before its -DCPSInfoRepo.
if [ -n "$ADVERTISE" ]; then
  while IFS= read -r arg; do PF_ADDRESS_ARGS+=("$arg"); done \
    < <(pf_lib_address_args "$WORKDIR" "$ADVERTISE")
  [ "${#PF_ADDRESS_ARGS[@]}" -gt 0 ] || fail "could not write $WORKDIR/pf_transport.ini"
  echo "  advertise: $ADVERTISE ($WORKDIR/pf_transport.ini)" | tee -a "$WORKDIR/summary.txt"
fi

pf_lib_retired_warn "$WORKDIR/summary.txt"
echo "PF_CONFIG role=harness cfg.transport.discovery=$PF_DISCOVERY ($PF_DISCOVERY_HOW) $(for pf_cfg_k in $(pf_lib_key_names); do [ "$pf_cfg_k" = pf.transport.discovery ] && continue; pf_cfg_v="$(pf_lib_key "$pf_cfg_k")"; printf 'cfg.%s=%s ' "${pf_cfg_k#pf.}" "${pf_cfg_v:--}"; done)" \
  | tee -a "$WORKDIR/summary.txt"
if [ "$PF_DISCOVERY" = rtps ]; then
  echo "  RTPS discovery (pf.transport.discovery=rtps): no DCPSInfoRepo started" | tee -a "$WORKDIR/summary.txt"
else
  ( cd "$WORKDIR" && exec stdbuf -oL -eL DCPSInfoRepo \
      -ORBListenEndpoints "iiop://$INFOREPO_HOST:$INFOREPO_PORT" -o repo.ior ) \
    > "$WORKDIR/inforepo.out" 2> "$WORKDIR/inforepo.err" &
  INFOREPO_PID=$!
  echo "inforepo $INFOREPO_PID" >> "$WORKDIR/pids"
  echo "  launched DCPSInfoRepo pid=$INFOREPO_PID on $INFOREPO_HOST:$INFOREPO_PORT" \
    | tee -a "$WORKDIR/summary.txt"

  waited=0
  while [ "$waited" -lt 150 ]; do
    [ -s "$WORKDIR/repo.ior" ] && break
    sleep 0.1
    waited=$((waited + 1))
  done
  [ -s "$WORKDIR/repo.ior" ] || fail "DCPSInfoRepo never wrote a non-empty repo.ior"
  echo "  repo.ior present" | tee -a "$WORKDIR/summary.txt"
fi

launch reg
pf_lib_wait_for "$WORKDIR/reg.out" "$(pf_lib_banner_for reg)" 30 "reg startup banner" \
  || fail "reg did not start"
# The register service must be listening before anything registers with it. Its
# banner prints at the top of main, before any DDS setup, so it is a weak gate
# and a settling second follows it -- the same allowance run_scenario.sh makes.
sleep 1

# --expect-refused-start: THE SERVICE THAT MUST REFUSE ITS OWN START, alone
# beside the register service. It passes by ending itself -- exit 1, the named
# line, no registration acknowledged -- and fails by still running, whatever
# it says: a service that came up without what it needs is the defect.
if [ -n "$REFUSED_SERVICE" ]; then
  launch "$REFUSED_SERVICE"
  pf_refused_pid="${PIDS[$(( ${#PIDS[@]} - 1 ))]}"
  pf_refused_t0=$(date +%s%3N)
  waited=0
  while [ "$waited" -lt 600 ] && kill -0 "$pf_refused_pid" 2>/dev/null; do
    sleep 0.1
    waited=$((waited + 1))
  done
  if kill -0 "$pf_refused_pid" 2>/dev/null; then
    pf_refused_acks="$(/usr/bin/grep -ac "$REGISTER_MARK" "$WORKDIR/reg.out" 2>/dev/null || true)"
    fail "$REFUSED_SERVICE is still running 60 s after its launch (registrations acknowledged: ${pf_refused_acks:-0}); it was expected to refuse its own start"
  fi
  wait "$pf_refused_pid"
  pf_refused_rc=$?
  pf_refused_ms=$(( $(date +%s%3N) - pf_refused_t0 ))
  echo "  $REFUSED_SERVICE ended itself: exit $pf_refused_rc after ${pf_refused_ms} ms" | tee -a "$WORKDIR/summary.txt"
  [ "$pf_refused_rc" = 1 ] \
    || fail "$REFUSED_SERVICE ended with exit $pf_refused_rc (expected 1: a refused start)"
  if [ -n "$CHAOS_SERVICE" ] && [ "$CHAOS_SERVICE" = "$REFUSED_SERVICE" ]; then
    /usr/bin/grep -aqF -- "chaos=${CHAOS_SPEC%%:*} applied" "$WORKDIR/$REFUSED_SERVICE.err" \
      || fail "$REFUSED_SERVICE.err has no 'chaos=${CHAOS_SPEC%%:*} applied' line: the fault did not fire"
    echo "  the fault fired: $(/usr/bin/grep -aF -- "chaos=${CHAOS_SPEC%%:*} applied" "$WORKDIR/$REFUSED_SERVICE.err" | head -1)" | tee -a "$WORKDIR/summary.txt"
  fi
  /usr/bin/grep -aqE -- "$REFUSED_ERE" "$WORKDIR/$REFUSED_SERVICE.err" \
    || fail "$REFUSED_SERVICE.err has no line matching '$REFUSED_ERE'"
  echo "  its own line: $(/usr/bin/grep -aE -- "$REFUSED_ERE" "$WORKDIR/$REFUSED_SERVICE.err" | head -1 | cut -c1-400)" | tee -a "$WORKDIR/summary.txt"
  sleep 1   # a registration it had sent would be acknowledged by this point
  pf_refused_acks="$(/usr/bin/grep -ac "$REGISTER_MARK" "$WORKDIR/reg.out" 2>/dev/null || true)"
  pf_refused_rows="$(/usr/bin/grep -ac '"code":"registry.row_recreated"' "$WORKDIR/reg.err" 2>/dev/null || true)"
  [ "${pf_refused_acks:-0}" = 0 ] && [ "${pf_refused_rows:-0}" = 0 ] \
    || fail "the register service acknowledged ${pf_refused_acks:-0} registration(s) and recreated ${pf_refused_rows:-0} row(s): $REFUSED_SERVICE registered before it ended"
  echo "  no registration of it was acknowledged (reg.out: 0, rows recreated: 0)" | tee -a "$WORKDIR/summary.txt"
  teardown
  echo "RESULT: PASS (document $DOC_LABEL; $REFUSED_SERVICE refused its own start, exit 1 in ${pf_refused_ms} ms)" | tee -a "$WORKDIR/summary.txt"
  if [ "$KEEP" = 1 ]; then
    echo "workdir(s) retained: $WORKDIR"
  else
    echo "removing workdir (pass --keep to retain): $WORKDIR"
    pf_lib_remove_workdir "$WORKDIR" "${WORKDIR_SUPPLIED:-0}"
  fi
  exit 0
fi

# ovr first, then every master root-down, then every leaf. The order is the
# order run_nested.sh launches its six in (ovr rmp rmp2 sub1 sub2 sub3), and
# the derivation above already emitted the service rows in that order.
#
# THE PARALLEL LAUNCHER (a harness option, PF_E2E_LAUNCH_PARALLEL=<n>, default
# 8: a stand-up 1.4 times faster than one at a time; at 16 registrations were
# lost before the one-shot sample rule, pf_OneshotWait.h, made a service's ADD
# wait for the Register's own reader). PF_E2E_LAUNCH_PARALLEL=0 is the loop
# below: one service at a time, each awaited for its
# banner and its registration before the next is started. Otherwise the services
# are started up to n at once WITHIN A LEVEL -- ovr alone, then the root, then
# the mids level by level (the derivation's SERVICE rows carry each master's
# level), then every leaf -- and each batch's banners and registrations are
# awaited as a batch. The module's wait for its target DataReader makes
# the order safe: no module is written before its DataReader is named. Records:
# one PF_E2E_LAUNCH line per batch (level, names, launch and registration
# times) and a summary line; launch29.tsv has every service's launch time (in
# both modes, a record only). Product note: in the product the conductor
# (pf_Conductor_Supervisor) launches services, so this is what it should do.
expected_registrations=0
PF_LAUNCH_T0=$(date +%s%3N)
PF_PAR="${PF_E2E_LAUNCH_PARALLEL:-8}"
case "$PF_PAR" in ''|*[!0-9]*) PF_PAR=8 ;; esac
if [ "$PF_PAR" = 0 ]; then
for name in ovr $REGISTRANT_DIRS; do
  launch "$name"
  echo "$name $(date +%s%3N)" >> "$WORKDIR/launch29.tsv"
  pf_hm_wait_banner "$name" 30 \
    || fail "$name did not start"
  expected_registrations=$((expected_registrations + 1))
  pf_lib_wait_for_count "$WORKDIR/reg.out" "$REGISTER_MARK" "$expected_registrations" 60 \
    "$name registration in reg.out" \
    || fail "$name never registered with the register service"
  echo "  $name registered (${expected_registrations} total)" | tee -a "$WORKDIR/summary.txt"
done
echo "PF_E2E_LAUNCH summary parallel=0 services=$expected_registrations first_launch_ms=$PF_LAUNCH_T0 all_registered_ms=$(date +%s%3N) standup_ms=$(( $(date +%s%3N) - PF_LAUNCH_T0 ))" \
  | tee -a "$WORKDIR/summary.txt"
else
  # the groups: ovr; the masters by level (root = level 0, the derivation's order within a level); then the leaves
  pf_groups=("ovr")
  pf_master_levels="$(/usr/bin/grep '^SERVICE=' "$PLAN" | awk -F'\t' '$1 ~ /^SERVICE=rmp/ {print $6}' | sort -n | uniq)"
  for lvl in $pf_master_levels; do
    names="$(/usr/bin/grep '^SERVICE=' "$PLAN" | awk -F'\t' -v L="$lvl" '$1 ~ /^SERVICE=rmp/ && $6 == L {sub(/^SERVICE=/, "", $1); print $1}' | tr '\n' ' ')"
    [ -n "${names// /}" ] && pf_groups+=("$names")
  done
  leaf_names="$(/usr/bin/grep '^SERVICE=sub' "$PLAN" | awk -F'\t' '{sub(/^SERVICE=/, "", $1); print $1}' | tr '\n' ' ')"
  [ -n "${leaf_names// /}" ] && pf_groups+=("$leaf_names")
  pf_batch=0
  for grp in "${pf_groups[@]}"; do
    set -- $grp
    while [ $# -gt 0 ]; do
      pf_names=(); k=0
      while [ $# -gt 0 ] && [ "$k" -lt "$PF_PAR" ]; do pf_names+=("$1"); shift; k=$((k + 1)); done
      pf_batch=$((pf_batch + 1))
      t0=$(date +%s%3N)
      for name in "${pf_names[@]}"; do
        launch "$name"
        echo "$name $(date +%s%3N)" >> "$WORKDIR/launch29.tsv"
      done
      for name in "${pf_names[@]}"; do
        pf_hm_wait_banner "$name" 60 \
          || fail "$name did not start"
      done
      expected_registrations=$((expected_registrations + ${#pf_names[@]}))
      # THE REGISTRATION RACE (found by L's n = 16): pf_Commands::publish() waits
      # for current_count >= 1 on the PF_COMMANDS writer -- ANY reader, the
      # registry's or not -- so under a batch's load a service's one ADD can go
      # out before the registry's reader is matched, and is lost; its first
      # heartbeat (10 s) rebuilds the row (registry.row_recreated in reg.err) and
      # no PF_REGISTRY_ACK line ever comes. The row exists: a batch counts both.
      pf_par_recreated=0
      pf_par_waited=0
      while :; do
        pf_par_acks="$(/usr/bin/grep -ac "$REGISTER_MARK" "$WORKDIR/reg.out" 2>/dev/null || true)"
        pf_par_recreated="$(/usr/bin/grep -ac '"code":"registry.row_recreated"' "$WORKDIR/reg.err" 2>/dev/null || true)"
        [ "$((${pf_par_acks:-0} + ${pf_par_recreated:-0}))" -ge "$expected_registrations" ] && break
        [ "$pf_par_waited" -ge 1800 ] \
          && fail "batch $pf_batch never registered with the register service (${pf_names[*]})"
        sleep 0.1
        pf_par_waited=$((pf_par_waited + 1))
      done
      t1=$(date +%s%3N)
      lvl="$(/usr/bin/grep "^SERVICE=${pf_names[0]}	" "$PLAN" | awk -F'\t' '{print $6}')"
      echo "PF_E2E_LAUNCH batch=$pf_batch level=${lvl:--} n=${#pf_names[@]} names=$(IFS=,; echo "${pf_names[*]}") launched_ms=$t0 registered_ms=$t1 wait_ms=$((t1 - t0)) registered_total=$expected_registrations recreated=${pf_par_recreated:-0}" \
        | tee -a "$WORKDIR/summary.txt"
    done
  done
  echo "PF_E2E_LAUNCH summary parallel=$PF_PAR batches=$pf_batch services=$expected_registrations recreated=${pf_par_recreated:-0} first_launch_ms=$PF_LAUNCH_T0 all_registered_ms=$(date +%s%3N) standup_ms=$(( $(date +%s%3N) - PF_LAUNCH_T0 ))" \
    | tee -a "$WORKDIR/summary.txt"
fi

#--------------------------------------------------------------------------
# pf.hosting.pair_repair=on: THE RESTART WATCHER.
#
# A master whose child's REDUCED_COSTS reader stays unmatched through its
# wait and a writer recreate asks for the child's service to be restarted by
# writing $PF_E2E_RESTART_DIR/req.<child service id>. This harness owns the
# processes, so it answers: a LEAF service (sub*) is stopped (TERM, KILL after
# 5 s), 3 s are left for its masters to see the unmatch, and it is relaunched
# exactly as launch() launched it -- the same binary, directory and arguments
# -- appending to its own .out/.err; then done.<id>. Once per child per run (a
# second request is refused.<id>), and never a master (refused.<id>): a mid
# carries a subtree. In the product the conductor, not a harness, owns a
# service restart. Unset, none of this runs.
#--------------------------------------------------------------------------
pf_restart_watcher() {
  local dir="$PF_E2E_RESTART_DIR" log="$WORKDIR/restart27.log"
  local req id name f oldpid bin fifo fd newpid t0 t1 w
  while :; do
    for req in "$dir"/req.* "$dir"/reqmaster.*; do
      [ -e "$req" ] || continue
      case "$req" in */reqmaster.*) id="${req##*/reqmaster.}"; reqkind=master ;; *) id="${req##*/req.}"; reqkind=leaf ;; esac
      mv -f "$req" "$dir/taken.$id.$(date +%s%N)" 2>/dev/null || continue
      echo "$(date -u +%FT%T.%3NZ) REQUEST id=$id kind=$reqkind" >> "$log"
      if [ -e "$dir/done.$id" ]; then
        echo "$(date -u +%FT%T.%3NZ) REFUSED id=$id reason=already_restarted_once" >> "$log"
        : > "$dir/refused.$id"; continue
      fi
      name=""
      for f in "$WORKDIR"/sub*/pf_Subprob_Service_Id.ini; do
        [ -e "$f" ] || continue
        if [ "$(tr -dc '0-9' < "$f")" = "$id" ]; then name="$(basename "$(dirname "$f")")"; break; fi
      done
      # the application's submission gate may name a master or the OverallProblem service: nothing has been submitted yet, so a restart costs them nothing.
      if [ -z "$name" ] && [ "$reqkind" = master ]; then
        for f in "$WORKDIR"/rmp*/pf_Rmp_Service_Id.ini "$WORKDIR"/ovr/pf_OverallProblem_Service_Id.ini; do
          [ -e "$f" ] || continue
          if [ "$(tr -dc '0-9' < "$f")" = "$id" ]; then name="$(basename "$(dirname "$f")")"; break; fi
        done
      fi
      if [ -z "$name" ]; then
        echo "$(date -u +%FT%T.%3NZ) REFUSED id=$id reason=not_a_leaf_service" >> "$log"
        : > "$dir/refused.$id"; continue
      fi
      # a leaf the map placed on another host is restarted THERE (host_remote.sh restart: the same stop, the same
      # 3 s, the same line again), by the pid that host recorded; nothing here is signalled.
      if [ -n "${PF_HM_HOST[$name]:-}" ]; then
        pf_hm_h="${PF_HM_HOST[$name]}"
        # shellcheck disable=SC2046
        pf_hm_out="$(pf_hm_remote "$pf_hm_h" restart "$(pf_hm_rundir "$pf_hm_h")" "${PF_HM_ENV[$pf_hm_h]:-}" "$name" \
                       "$(doc_binary_for "$name")" -- $(pf_hm_args "$pf_hm_h") < /dev/null 2>&1)"
        newpid="$(printf '%s\n' "$pf_hm_out" | awk '$1=="STARTED"{print $3}' | tail -1)"
        if [ -n "$newpid" ]; then
          echo "$name $pf_hm_h $newpid" >> "$WORKDIR/pids.remote"
          echo "$(date -u +%FT%T.%3NZ) RESTART id=$id name=$name host=$pf_hm_h new_pid=$newpid (host_remote.sh restart)" >> "$log"
          echo "$newpid" > "$dir/done.$id"
        else
          echo "$(date -u +%FT%T.%3NZ) FAILED id=$id name=$name host=$pf_hm_h reason=remote_restart: $pf_hm_out" >> "$log"
          : > "$dir/failed.$id"
        fi
        continue
      fi
      oldpid="$(awk -v n="$name" '$1==n{p=$2} END{print p}' "$WORKDIR/pids")"
      t0=$(date +%s%3N)
      [ -n "$oldpid" ] && kill -TERM "$oldpid" 2>/dev/null
      w=0
      while [ -n "$oldpid" ] && kill -0 "$oldpid" 2>/dev/null && [ "$w" -lt 50 ]; do sleep 0.1; w=$((w + 1)); done
      if [ -n "$oldpid" ] && kill -0 "$oldpid" 2>/dev/null; then kill -KILL "$oldpid" 2>/dev/null; fi
      t1=$(date +%s%3N)
      sleep 3
      bin="$(doc_binary_for "$name")"
      fifo="$WORKDIR/stdin/$name.r27.fifo"
      rm -f "$fifo"
      if ! mkfifo "$fifo" || ! exec {fd}<>"$fifo"; then
        echo "$(date -u +%FT%T.%3NZ) FAILED id=$id name=$name reason=fifo" >> "$log"
        : > "$dir/failed.$id"; continue
      fi
      printf '=== M-27 A2 RESTART %s: old pid %s stopped in %s ms; relaunching ===\n' \
        "$(date -u +%FT%T.%3NZ)" "$oldpid" "$((t1 - t0))" >> "$WORKDIR/$name.out"
      ( cd "$WORKDIR/$name" && exec stdbuf -oL -eL "./$bin" \
          "${PF_ADDRESS_ARGS[@]+"${PF_ADDRESS_ARGS[@]}"}" "${PF_DISCOVERY_ARGS[@]}" ) \
        <&"$fd" >> "$WORKDIR/$name.out" 2>> "$WORKDIR/$name.err" &
      newpid=$!
      echo "$name $newpid" >> "$WORKDIR/pids"
      echo "$name $newpid" >> "$WORKDIR/restart27.pids"
      echo "$(date -u +%FT%T.%3NZ) RESTART id=$id name=$name old_pid=$oldpid new_pid=$newpid stop_ms=$((t1 - t0))" >> "$log"
      echo "$newpid" > "$dir/done.$id"
    done
    sleep 0.2
  done
}
pf_restart_watcher &
RESTART_WATCHER_PID=$!
echo "  restart watcher pid=$RESTART_WATCHER_PID dir=$PF_E2E_RESTART_DIR" \
  | tee -a "$WORKDIR/summary.txt"

# The pair pre-flight (pf.hosting.pair_preflight_wait_s, _repair_s): every parent-child pair connected both ways
# before anything is submitted
pf_hm_preflight

#--------------------------------------------------------------------------
# A SETTLE BEFORE THE SUBMISSION, UNDER RTPS
# ONLY, A HARNESS OPTION.
#
# The submission path waits for the MASTERS (pf_Submit_Flow's match probe,
# matchWaitSeconds) and the masters' own readiness barrier waits for the
# LEAVES -- but the OverallProblem service distributes every subproblem module
# BEFORE either, so nothing waits for a leaf's association before writing to
# it. Under the central repository that is invisible: associations complete in
# about eleven seconds for the whole 45-service tree. Under RTPS it is not:
# an RTPS stand-up without a wait can die with
#   transport.write_failed; module=subprob_module; service_id=9958;
#   return_code=1; the module could not be written
# at the SAME leaf every time, 0 root rounds, before any pricing -- including
# a stand-up whose SPDP port is correct and whose truncation warnings are
# zero. So the RTPS arm cannot reach the measurement it exists to make without
# a settle. The module's write waits for its target DataReader
# (pf.hosting.module_match_wait_s) and transport priority is 0, so no
# measured arm needs the settle. PF_E2E_RTPS_SETTLE=<s> (default 0, a harness
# option) is what is left of it: a sleep under RTPS discovery only.
#
# THAT THE SETTLE IS NEEDED IS ITSELF A RESULT, and it is reported as one: the
# distribution of modules has no readiness gate on the leaves' associations,
# and on a slower discovery layer that is a deterministic failure rather than
# a race.
#--------------------------------------------------------------------------
if [ "$PF_DISCOVERY" = rtps ] && [ "${PF_E2E_RTPS_SETTLE:-0}" != 0 ]; then
  PF_RTPS_SETTLE="$PF_E2E_RTPS_SETTLE"
  echo "  RTPS settle: sleeping ${PF_RTPS_SETTLE}s for the leaves' associations before submitting" \
    | tee -a "$WORKDIR/summary.txt"
  sleep "$PF_RTPS_SETTLE"
fi

#--------------------------------------------------------------------------
# A SETTLE BEFORE THE SUBMISSION UNDER THE CENTRAL REPOSITORY, OPT-IN.
#
# At 81 to 87 services (f5 at 64 devices in its WIDE ROOT, DEPTH4 and DEPTH5
# shapes) the submission's constant match wait (PF_DDS_MATCH_WAIT_SECONDS, 60 s,
# a compile-time constant) expires in most stand-ups with one or two masters'
# result channels still unmatched (transport.no_match; results_participants
# 22/23 and 19/21), while the same tree matched in 2.4 s once: the
# repository is still completing the stand-up's associations when the
# application asks. PF_E2E_SUBMIT_SETTLE (seconds; unset or empty = no
# sleep, the default) is a sandbox-harness sleep before submitting, with
# nothing to do with the product -- the central-repository twin of the
# RTPS settle above, and, like it, that it is needed is a result.
#--------------------------------------------------------------------------
if [ -n "${PF_E2E_SUBMIT_SETTLE:-}" ] && [ "$PF_DISCOVERY" != rtps ]; then
  echo "  submit settle: sleeping ${PF_E2E_SUBMIT_SETTLE}s for the repository's associations before submitting" \
    | tee -a "$WORKDIR/summary.txt"
  sleep "$PF_E2E_SUBMIT_SETTLE"
fi

#--------------------------------------------------------------------------
# Submit -- the same four arguments run_generalized.sh submits with.
#--------------------------------------------------------------------------
pf_hm_nic registered   # the stand-up's own bytes end here
echo "--- submitting (document path, wait ${TIMEOUT}s) ---" | tee -a "$WORKDIR/summary.txt"
echo "PF_E2E_LAUNCH app_launch_ms=$(date +%s%3N) since_first_launch_ms=$(( $(date +%s%3N) - ${PF_LAUNCH_T0:-$(date +%s%3N)} ))" | tee -a "$WORKDIR/summary.txt"
launch app \
  --problem "$WORKDIR/app/$DOC_BASENAME" \
  --source-root "$WORKDIR/app" \
  --wait "$TIMEOUT" \
  --out results.json

# --command-after, SEC seconds after the submission, against the
# snapshot the app wrote, in the background so the app's wait below is the
# wait it is without it.
if [ -n "$COMMAND_AFTER_FILE" ]; then
  cp -f "$COMMAND_AFTER_FILE" "$WORKDIR/app/command_after.json" \
    || fail "could not stage --command-after $COMMAND_AFTER_FILE"
  printf 'submission launched at %s\n' "$(date -u +%H:%M:%S.%3N)" > "$WORKDIR/command_after_trace.txt"
  (
    sleep "$COMMAND_AFTER_SEC"
    w=0
    while [ "$w" -lt 300 ] && [ ! -s "$WORKDIR/app/results.json.topology.json" ]; do
      sleep 0.1
      w=$((w + 1))
    done
    printf 'command after %s s issued at %s\n' "$COMMAND_AFTER_SEC" "$(date -u +%H:%M:%S.%3N)" \
      >> "$WORKDIR/command_after_trace.txt"
    ( cd "$WORKDIR/app" && exec stdbuf -oL -eL ./pf_App \
        --command command_after.json \
        --against results.json.topology.json \
        --wait "$COMMAND_WAIT" \
        "${PF_ADDRESS_ARGS[@]+"${PF_ADDRESS_ARGS[@]}"}" \
        -DCPSInfoRepo "$INFOREPO_HOST:$INFOREPO_PORT" ) \
      > "$WORKDIR/cmd_after.out" 2> "$WORKDIR/cmd_after.err"
    rc=$?
    printf '%s\n' "$rc" > "$WORKDIR/cmd_after_exit_code"
    printf 'command after: exit %s at %s\n' "$rc" "$(date -u +%H:%M:%S.%3N)" \
      >> "$WORKDIR/command_after_trace.txt"
  ) &
  COMMAND_AFTER_PID=$!
fi

# The wait is on the PROCESS, not on a log marker: the app's whole contract on
# this path is submit, wait for the envelope, write it, exit.
waited=0
app_exited=0
while [ "$waited" -lt $((TIMEOUT * 10)) ]; do
  if ! kill -0 "$APP_PID" 2>/dev/null; then
    app_exited=1
    break
  fi
  sleep 0.1
  waited=$((waited + 1))
done

# --app-grace, the wait on the application extended.
if [ "$app_exited" = 0 ] && [ -n "$APP_GRACE" ]; then
  grace=0
  while [ "$grace" -lt $((APP_GRACE * 10)) ]; do
    if ! kill -0 "$APP_PID" 2>/dev/null; then app_exited=1; break; fi
    sleep 0.1
    grace=$((grace + 1))
  done
  echo "  app grace: ${grace} of $((APP_GRACE * 10)) tenths used" | tee -a "$WORKDIR/summary.txt"
fi
if [ "$app_exited" = 1 ]; then
  # `wait` on an already-reaped pid returns 127, so reap it here, once.
  wait "$APP_PID" 2>/dev/null
  APP_EXIT_CODE=$?
else
  APP_EXIT_CODE="timeout"
fi
printf '%s\n' "$APP_EXIT_CODE" > "$WORKDIR/app_exit_code"
pf_hm_nic app_exit

RUN_END=$(date +%s)
ELAPSED=$((RUN_END - RUN_START))
echo "wall clock    : ${ELAPSED}s" | tee -a "$WORKDIR/summary.txt"
echo "  app exited with '$APP_EXIT_CODE' after ${ELAPSED}s" | tee -a "$WORKDIR/summary.txt"

# The --command-after command has its own bounded wait; it ends
# before the teardown.
if [ -n "$COMMAND_AFTER_PID" ]; then
  wait "$COMMAND_AFTER_PID" 2>/dev/null
  echo "  command after: exit $(cat "$WORKDIR/cmd_after_exit_code" 2>/dev/null || echo none)" \
    | tee -a "$WORKDIR/summary.txt"
  sed 's/^/NOTE  trace /' "$WORKDIR/command_after_trace.txt" | tee -a "$WORKDIR/summary.txt"
  /usr/bin/grep -a -E '^PF_COMMAND|^ERROR|command\.|state\.rmp_patched' "$WORKDIR/cmd_after.out" "$WORKDIR/cmd_after.err" 2>/dev/null \
    | head -12 | sed 's/^/NOTE  /' | tee -a "$WORKDIR/summary.txt"
fi

# --hold-until, the constellation kept up after the application exits until
# the caller's marker file exists or its deadline passes.
if [ -n "$HOLD_UNTIL_FILE" ]; then
  held=0
  while [ "$held" -lt $((HOLD_UNTIL_SEC * 10)) ] && [ ! -e "$HOLD_UNTIL_FILE" ]; do
    sleep 0.1
    held=$((held + 1))
  done
  if [ -e "$HOLD_UNTIL_FILE" ]; then
    echo "  hold: $HOLD_UNTIL_FILE present after ${held} of $((HOLD_UNTIL_SEC * 10)) tenths" | tee -a "$WORKDIR/summary.txt"
  else
    echo "  hold: ${HOLD_UNTIL_SEC}s passed without $HOLD_UNTIL_FILE" | tee -a "$WORKDIR/summary.txt"
  fi
fi

# Let the RMP finish flushing its solution block before teardown.
sleep 2

# --then: the SECOND document, to the SAME services. Nothing is
# restarted: if the services do not take a second submission, that is the
# measurement, and it is reported as such rather than worked around.
APP2_EXIT_CODE=""
if [ -n "$THEN" ]; then
  echo "--- submitting the second document (--then; same constellation, wait ${TIMEOUT}s) ---" \
    | tee -a "$WORKDIR/summary.txt"
  for i in "${!PIDS[@]}"; do
    [ "${PIDNAMES[$i]}" = "app" ] && continue
    kill -0 "${PIDS[$i]}" 2>/dev/null \
      || echo "  ${PIDNAMES[$i]} (pid ${PIDS[$i]}) is NOT alive before the second submission" \
           | tee -a "$WORKDIR/summary.txt"
  done
  launch app2 \
    --problem "$WORKDIR/app2/$THEN_BASENAME" \
    --source-root "$WORKDIR/app2" \
    --wait "$TIMEOUT" \
    --out results.json
  APP2_PID="${PIDS[${#PIDS[@]}-1]}"
  waited=0
  app2_exited=0
  while [ "$waited" -lt $((TIMEOUT * 10)) ]; do
    if ! kill -0 "$APP2_PID" 2>/dev/null; then
      app2_exited=1
      break
    fi
    sleep 0.1
    waited=$((waited + 1))
  done
  if [ "$app2_exited" = 1 ]; then
    wait "$APP2_PID" 2>/dev/null
    APP2_EXIT_CODE=$?
  else
    APP2_EXIT_CODE="timeout"
  fi
  printf '%s\n' "$APP2_EXIT_CODE" > "$WORKDIR/app2_exit_code"
  echo "  second app exited with '$APP2_EXIT_CODE'" | tee -a "$WORKDIR/summary.txt"
  sleep 2
fi

# --command request_results, to the SAME running services,
# addressed through the snapshot the app wrote beside results.json.
COMMAND_OK=1
if [ -n "$COMMAND_VERB" ]; then
  cp -f "$WORKDIR/app/results.json" "$WORKDIR/app/results_before_command.json" 2>/dev/null \
    || fail "could not capture the campaign's envelope before request_results"
  python3 - "$WORKDIR/app/$DOC_BASENAME" "$WORKDIR/app/request_results.json" <<'PYEOF' \
    || fail "could not write the request_results document"
import json, sys
with open(sys.argv[1]) as handle:
    doc = json.load(handle)
cmd = {"schemaVersion": "pf.problem_command.v1",
       "command": {"id": "doc_request_results", "problemId": doc["problem"]["id"],
                   "verb": "request_results",
                   "targets": {"nodeIds": [doc["topology"]["rootNodeId"]]},
                   "applyToChildren": False}}
with open(sys.argv[2], "w") as handle:
    json.dump(cmd, handle, indent=2)
    handle.write("\n")
PYEOF
  labels="request_results"
  [ "$COMMAND_TWICE" = 1 ] && labels="request_results request_results_2"
  for label in $labels; do
    # the document as it stood before this command: what the command added is counted against it
    cp -f "$WORKDIR/app/results.json" "$WORKDIR/app/results_before_$label.json" 2>/dev/null \
      || fail "could not capture the document before command $label"
    echo "--- command $label (wait ${COMMAND_WAIT}s) ---" | tee -a "$WORKDIR/summary.txt"
    ( cd "$WORKDIR/app" && exec stdbuf -oL -eL ./pf_App \
        --command request_results.json \
        --against results.json.topology.json \
        --wait "$COMMAND_WAIT" \
        "${PF_ADDRESS_ARGS[@]+"${PF_ADDRESS_ARGS[@]}"}" \
        -DCPSInfoRepo "$INFOREPO_HOST:$INFOREPO_PORT" ) \
      > "$WORKDIR/cmd_$label.out" 2> "$WORKDIR/cmd_$label.err"
    rc=$?
    printf '%s\n' "$rc" > "$WORKDIR/cmd_${label}_exit_code"
    echo "  command $label: exit $rc" | tee -a "$WORKDIR/summary.txt"
  done
  sleep 1
fi

teardown

#--------------------------------------------------------------------------
# Assert.
#
# The verdict lines go through tests/tools/norm.sed -- the SAME nine-rule
# normalizer tests/tools/ag_matrix.sh applies to every matrix lane -- so a
# verdict recorded here is comparable with a verdict recorded there.
#--------------------------------------------------------------------------
echo "--- asserting ---" | tee -a "$WORKDIR/summary.txt"

PF_E2E_EXPECT_PROOF="${EXPECT_PROOF:-${PF_E2E_EXPECT_PROOF:-proven}}" "$REPO_ROOT/tests/e2e/assert_document.sh" "$WORKDIR" "$EXPECT" > "$WORKDIR/assert.raw" 2>&1
ASSERT_RC=$?
# The checks an expect mode sets aside (the run's status is the mode's to judge), and the proof word with them where
# the mode expects no optimum; where it expects one (--expect-status optimal) the word is asserted as in the default.
SET_ASIDE_CHECKS='app exit|envelope status|envelope objective|envelope provenance|participation|results document|derivation record'
[ "$EXPECT_STATUS" = optimal ] || SET_ASIDE_CHECKS="$SET_ASIDE_CHECKS|proof word"
cat "$WORKDIR/assert.raw" >> "$WORKDIR/summary.txt"

/usr/bin/grep -E '^[[:space:]]*(PASS|FAIL|INFO|WARN|ASSERT|RESULT|SKIP|ok|checks=)' "$WORKDIR/assert.raw" \
  | sed -E -f "$NORM_SED" > "$WORKDIR/assert.norm"
# In the
# expect modes a check the mode sets aside cannot fail the run, so it prints
# NOTE instead of FAIL; every other FAIL prints FAIL and fails it.
if [ -n "$EXPECT_STATUS" ] || [ -n "$EXPECT_CODE" ]; then
  sed -i -E 's/^FAIL  ('"$SET_ASIDE_CHECKS"')/NOTE  \1/' \
    "$WORKDIR/assert.norm"
fi
cat "$WORKDIR/assert.norm"

#--------------------------------------------------------------------------
# THE OBJECTIVE, and the ORACLE when one is given.
#--------------------------------------------------------------------------
OBJECTIVE="$(python3 - "$WORKDIR/app/results.json" <<'PYEOF' 2>/dev/null
import json, sys
try:
    with open(sys.argv[1]) as handle:
        doc = json.load(handle)
    print(doc["overall"]["objectiveValue"])
except Exception:
    print("none")
PYEOF
)"
[ -n "$OBJECTIVE" ] || OBJECTIVE="none"
echo "objective=$OBJECTIVE"

RUN_STATUS="$(python3 - "$WORKDIR/app/results.json" <<'PYEOF' 2>/dev/null
import json, sys
try:
    with open(sys.argv[1]) as handle:
        print(json.load(handle)["overall"].get("status") or "none")
except Exception:
    print("none")
PYEOF
)"
[ -n "$RUN_STATUS" ] || RUN_STATUS="none"

#--------------------------------------------------------------------------
# THE ONE RULE (the status, then the tolerance), the same
# in assert_document.sh's oracle note and tests/tools/bhs/run_config.sh's
# SOLVE-MATCH / SOLVE-UNPROVEN:
#
#   agree_verdict <run status> <run objective> <oracle value|status>
#     (a) run `optimal`                  -> the numbers, RELATIVE:
#         |run - oracle| <= max(1e-6 * |oracle|, 1e-9)  -> yes | no
#         (an absolute 0.005 would say yes to 6e-7 against 5e-7)
#     (b) run `infeasible`|`unbounded`   -> yes iff the oracle is that word
#     (c) any other run status, or an `unknown` oracle -> unproven, never yes
#--------------------------------------------------------------------------
agree_verdict() {
  python3 - "$1" "$2" "$3" <<'PYEOF' 2>/dev/null || echo no
import sys
status, run, oracle = sys.argv[1:4]
if status not in ("optimal", "infeasible", "unbounded") or oracle == "unknown":
    print("unproven")
elif status != "optimal":
    print("yes" if oracle == status else "no")
else:
    try:
        print("yes" if abs(float(run) - float(oracle))
                       <= max(1e-6 * abs(float(oracle)), 1e-9) else "no")
    except ValueError:
        print("no")
PYEOF
}

# The status of an ORACLE-side answer: a status word, or a value (optimal).
oracle_status() {
  case "$1" in
    infeasible|unbounded|unknown) printf '%s' "$1" ;;
    *)                            printf 'optimal' ;;
  esac
}

AGREE=""
if [ -n "$EXPECT" ]; then
  AGREE="$(agree_verdict "$RUN_STATUS" "$OBJECTIVE" "$EXPECT")"
  echo "oracle=$EXPECT agree=$AGREE"
fi

# THE BOUND, TO THE DIGIT: the envelope's bestBound as the shortest text that reads back to the same number, '-' when
# none is published, printed on every run; --expect-bound gates on it, as the like-for-like lanes' `expect bound` does.
envelope_bound() {   # <results.json>
  python3 -I -c 'import json, sys
try:
    v = json.load(open(sys.argv[1]))["overall"].get("bestBound")
    print("-" if v is None else (repr(v) if isinstance(v, float) else v))
except Exception:
    print("unread")' "$1" 2>/dev/null || echo unread
}
BOUND_TEXT="$(envelope_bound "$WORKDIR/app/results.json")"
echo "bound=$BOUND_TEXT${EXPECT_BOUND:+ expect_bound=$EXPECT_BOUND}" | tee -a "$WORKDIR/summary.txt"
THEN_BOUND_TEXT=""
if [ -n "$THEN" ]; then
  THEN_BOUND_TEXT="$(envelope_bound "$WORKDIR/app2/results.json")"
  echo "then_bound=$THEN_BOUND_TEXT${THEN_EXPECT_BOUND:+ then_expect_bound=$THEN_EXPECT_BOUND}" | tee -a "$WORKDIR/summary.txt"
fi
BOUND_HELD=1
[ -z "$EXPECT_BOUND" ] || [ "$BOUND_TEXT" = "$EXPECT_BOUND" ] || BOUND_HELD=0
[ -z "$THEN_EXPECT_BOUND" ] || [ "$THEN_BOUND_TEXT" = "$THEN_EXPECT_BOUND" ] || BOUND_HELD=0

#--------------------------------------------------------------------------
# THE AGREEMENT PROTOCOL (--agree).
#
# ONE IMPLEMENTATION: the assemble/compile/solve step is
# tests/tools/monolith_oracle.sh's ad-hoc mode, which is the same code its
# ctest target runs over every recorded oracle in the tree. This lane supplies
# the document and the source root it JUST RAN -- not a re-staged copy, because
# a re-stage would judge a different directory than the run used -- and turns
# the number that comes back into a verdict.
#--------------------------------------------------------------------------
MONO_VALUE=""
MONO_SOLVER=""
MONO_AGREE=""
if [ "$AGREE_PROTOCOL" = 1 ]; then
  echo "--- agreement protocol ---" | tee -a "$WORKDIR/summary.txt"
  "$REPO_ROOT/tests/tools/monolith_oracle.sh" \
      --pf-app "$BUILD_DIR/pf_App" \
      --document "$WORKDIR/app/$DOC_BASENAME" \
      --staged-root "$WORKDIR/app" \
      --label "$DOC_LABEL" \
      > "$WORKDIR/agree.raw" 2>&1
  MONO_RC=$?
  cat "$WORKDIR/agree.raw" >> "$WORKDIR/summary.txt"

  # The monolith is a proven value OR a status word.
  MONO_VALUE="$(sed -n -E 's/.*monolith=([-0-9.eE+]+|infeasible|unbounded|unknown).*/\1/p' "$WORKDIR/agree.raw" | head -1)"
  MONO_SOLVER="$(sed -n -E 's/.*solver=([a-z]+).*/\1/p' "$WORKDIR/agree.raw" | head -1)"

  if [ -z "$MONO_VALUE" ]; then
    # No value. The tool SKIPPED (no Zimpl binary, no CLI solver: its own SKIP lines, status 0), or the dry run it
    # assembles from refused the document (exit 4: a refused document has no monolith). Neither is a statement
    # about this run's arithmetic, so neither gates. Any other end without a value is the helper's own failure
    # -- it could not start, it crashed, it reported a FAIL -- and that gates like a disagreement.
    if pf_lib_monolith_skip_ok "$WORKDIR/agree.raw" "$MONO_RC"; then
      MONO_AGREE=skip
      echo "monolith=none solver=none agree=skip"
    else
      MONO_AGREE=no
      echo "monolith=none solver=none agree=no (the monolith helper ended with status $MONO_RC and gave no value)"
    fi
    /usr/bin/grep -E '^(SKIP|FAIL)' "$WORKDIR/agree.raw" | sed 's/^/INFO  agree: /'
  else
    MONO_AGREE="$(agree_verdict "$RUN_STATUS" "$OBJECTIVE" "$MONO_VALUE")"
    echo "monolith=$MONO_VALUE solver=$MONO_SOLVER agree=$MONO_AGREE"

    if [ "$MONO_AGREE" = no ] && [ -n "$EXPECT" ]; then
      # THE DIAGNOSIS, MECHANIZED. Which side matches the
      # hand oracle is what tells a document defect from a runtime limit.
      if [ "$(agree_verdict "$(oracle_status "$MONO_VALUE")" "$MONO_VALUE" "$EXPECT")" = yes ]; then
        echo "INFO  agree: the MONOLITH reproduces the oracle $EXPECT and the RUN"
        echo "INFO  agree: reported $OBJECTIVE. That is the shape of a RUNTIME LIMIT."
      else
        echo "INFO  agree: neither the monolith ($MONO_VALUE) nor the run ($OBJECTIVE)"
        echo "INFO  agree: reproduces the oracle $EXPECT. Suspect the ASSEMBLER first"
        echo "INFO  agree: -- it is wrong until proven otherwise -- then the document."
      fi
    fi
  fi
fi

#--------------------------------------------------------------------------
# THE COVERAGE ROW THIS RUN PROVED.
#
# The advisory SHRINKS BY ITSELF (owner ruling, T4): a clean end-to-end run
# prints the row it proved and how to add it. This script does NOT rewrite the
# tracked table on its own -- --record-coverage appends the row, and a run that
# used the flag says so.
#--------------------------------------------------------------------------
COV_ROW="$(printf '%s\t%s\t%s\t%s\t%s' \
  "$COV_DEPTH" "$COV_SHAPE" "$COV_ENGINES" "$COV_PLACEMENT" "run_document.sh:$DOC_LABEL")"

# A run whose remote stop did not reach a host has not ended its services there: it does not pass.
remote_stop_gate() {
  if [ "$REMOTE_STOP_FAILED" = 1 ]; then
    echo "RESULT: FAIL (document $DOC_LABEL, ${ELAPSED}s) -- a remote host's services were not stopped (PF_E2E_REMOTE_STOP) -- workdir(s) retained: $WORKDIR" \
      | tee -a "$WORKDIR/summary.txt" >&2
    exit 1
  fi
}

# Printed and recorded only by a run that PASSES: called just before its RESULT: PASS line, never by a run whose
# expectation, agreement, command or second document then fails it.
record_coverage_row() {
  if [ "$ASSERT_RC" = 0 ]; then
    echo "INFO  coverage: this run PROVED the combination below."
    printf 'coverage_row\t%s\n' "$COV_ROW"
    if [ "$RECORD_COVERAGE" = 1 ]; then
      if /usr/bin/grep -qF "$(printf '%s\t%s\t%s\t%s' "$COV_DEPTH" "$COV_SHAPE" "$COV_ENGINES" "$COV_PLACEMENT")" "$COVERAGE_TSV" 2>/dev/null; then
        echo "INFO  coverage: the row is ALREADY in tests/e2e/coverage.tsv -- nothing appended."
      else
        printf '%s\n' "$COV_ROW" >> "$COVERAGE_TSV" \
          && echo "INFO  coverage: APPENDED to tests/e2e/coverage.tsv (--record-coverage was used)."
      fi
    else
      echo "INFO  coverage: to retire the advisory for everyone, add that row to"
      echo "INFO  coverage: tests/e2e/coverage.tsv, or re-run with --record-coverage."
    fi
  fi
}

#--------------------------------------------------------------------------
# --then: the second campaign's envelope, beside the first's.
#--------------------------------------------------------------------------
THEN_ENVELOPE_OK=1
if [ -n "$THEN" ]; then
  python3 - "$WORKDIR/app2/results.json" "$APP2_EXIT_CODE" <<'PYEOF' | tee -a "$WORKDIR/summary.txt"
import json, sys
print("then_app_exit=%s" % sys.argv[2])
try:
    with open(sys.argv[1]) as handle:
        overall = json.load(handle)["overall"]
    status = overall.get("status")
    # an envelope with no status word (an empty overall, a null status) delivered no answer: it is none
    print("then_status=%s" % (status if isinstance(status, str) and status else "none"))
    print("then_objective=%s" % overall.get("objectiveValue"))
    print("then_rounds=%s" % overall.get("rounds"))
except Exception:
    print("then_status=none")
PYEOF
  /usr/bin/grep -q '^then_status=none' "$WORKDIR/summary.txt" && THEN_ENVELOPE_OK=0
fi

#--------------------------------------------------------------------------
# TWO PROBLEMS ON ONE CONSTELLATION -- a --then document of
# ANOTHER problem id (pf_e2e_two_problems): each campaign ends exit 0, optimal
# at its own document's metadata.expectedObjective; no service rejects the
# second problem as stale; every service that adopted the first
# document's committed revision adopts the second's after it.
#--------------------------------------------------------------------------
two_problems_verdict() {
  python3 - "$WORKDIR" "$PROBLEM" "$THEN" "$APP_EXIT_CODE" "$APP2_EXIT_CODE" <<'PYEOF'
import glob, json, os, re, sys
workdir, first, second, exit1, exit2 = sys.argv[1:6]
TOL = 0.005
failed = []
def ok(msg):  print("PASS  " + msg)
def bad(msg): print("FAIL  " + msg); failed.append(msg)
def problem(path):
    p = json.load(open(path)).get("problem") or {}
    revision = int(p.get("revision") or 0)
    return p.get("id"), (revision if revision else 1), float((p.get("metadata") or {}).get("expectedObjective") or "nan")
def overall(name):
    try:
        with open(os.path.join(workdir, name, "results.json")) as handle:
            return json.load(handle).get("overall") or {}
    except Exception:
        return {}
def read(path):
    with open(path, "rb") as handle:
        return handle.read().decode("utf-8", "replace").splitlines()
(id1, rev1, exp1), (id2, rev2, exp2) = problem(first), problem(second)
(ok if id1 and id2 and id1 != id2 else bad)("two problems on one constellation: %s (revision %d) then %s (revision %d)" % (id1, rev1, id2, rev2))
for label, name, code, expected in (("first, %s" % id1, "app", exit1, exp1), ("second, %s" % id2, "app2", exit2, exp2)):
    o = overall(name)
    good = code == "0" and o.get("status") == "optimal" and abs((o.get("objectiveValue") or 0) - expected) <= TOL
    (ok if good else bad)("campaign %s: app exit %s; %s %s (expected optimal %s, its document's expectedObjective)" % (label, code, o.get("status"), o.get("objectiveValue"), expected))
streams = [p for p in sorted(glob.glob(os.path.join(workdir, "*.out"))) if not re.match(r"(app\d*|reg|ovr|inforepo)\.out$", os.path.basename(p))]
stale = ["%s: %s" % (os.path.basename(p), l) for p in streams for l in read(p) if l.startswith("PF_UPDATE stale ")]
(ok if not stale else bad)("no service rejected the second problem as stale (%d PF_UPDATE stale line(s)%s)" % (len(stale), ("; " + stale[0]) if stale else ""))
missing = []
for p in streams:
    lines = read(p)
    at1 = [i for i, l in enumerate(lines) if re.match(r"PF_UPDATE adopted service=\d+ revision=%d " % rev1, l)]
    if not at1:
        continue
    if not [i for i, l in enumerate(lines) if i > at1[0] and re.match(r"PF_UPDATE adopted service=\d+ revision=%d " % rev2, l)]:
        missing.append(os.path.basename(p))
(ok if streams and not missing else bad)("every service that adopted revision %d of %s adopted revision %d of %s after it (%s)" % (rev1, id1, rev2, id2, ("missing: " + ",".join(missing)) if missing else "%d stream(s)" % len(streams)))
print("ASSERT %s  (two_problems)" % (("FAIL -- %d failed" % len(failed)) if failed else "PASS"))
sys.exit(1 if failed else 0)
PYEOF
}
TWO_PROBLEMS_OK=1
if [ -n "$THEN" ] && [ "$(python3 -c 'import json, sys; print((json.load(open(sys.argv[1])).get("problem") or {}).get("id"))' "$PROBLEM")" \
     != "$(python3 -c 'import json, sys; print((json.load(open(sys.argv[1])).get("problem") or {}).get("id"))' "$THEN")" ]; then
  two_problems_verdict 2>&1 | tee -a "$WORKDIR/summary.txt"
  [ "${PIPESTATUS[0]}" = 0 ] || TWO_PROBLEMS_OK=0
fi

#--------------------------------------------------------------------------
# --command's own lines and gate.
#--------------------------------------------------------------------------
if [ -n "$COMMAND_VERB" ]; then
  python3 - "$WORKDIR" "$COMMAND_TWICE" <<'PYEOF' | tee -a "$WORKDIR/summary.txt"
import json, sys
workdir, twice = sys.argv[1], sys.argv[2] == "1"
def read(name):
    try:
        with open(workdir + "/" + name, "rb") as handle:
            return handle.read().decode("utf-8", "replace").splitlines()
    except OSError:
        return []
labels = ["request_results"] + (["request_results_2"] if twice else [])
good = True
for label in labels:
    code = (read("cmd_%s_exit_code" % label) or ["none"])[0].strip()
    print("command_%s_exit=%s" % (label, code))
    good = good and code == "0"
def replies(name):
    global good
    try:
        with open(workdir + "/app/" + name) as handle:
            entries = json.load(handle).get("nodeResults") or []
        return [e for e in entries if e.get("commandId") == "doc_request_results"]
    except Exception:
        print("command_capture_error=%s" % name)
        good = False
        return []
# EACH command's own reply: what the document gained while that command ran, against the document as it stood
# before it (results_before_<label>.json); a reply already there, or two from one command, answers no other.
appended = []
for index, label in enumerate(labels):
    before = replies("results_before_%s.json" % label)
    after = replies("results_before_%s.json" % labels[index + 1]) if index + 1 < len(labels) else replies("results.json")
    added = after[len(before):] if len(after) >= len(before) else []
    print("command_%s_appended=%d" % (label, len(added)))
    good = good and len(added) >= 1
    appended.extend(added)
print("command_appended=%d" % len(appended))
for e in appended:
    env = e.get("envelope") or {}
    print("command_envelope producer=%s scope=%s status=%s objective=%s degradedBlocks=%s localBlocks=%s"
          % (e.get("producerServiceId"), env.get("scope"), env.get("status"), env.get("objectiveValue"),
             json.dumps(env.get("degradedBlocks", [])), json.dumps(env.get("localBlocks", []))))
# Every reply describes the campaign's own completed solve: the degradation
# and local-block records of the campaign's own envelope, every time.
try:
    with open(workdir + "/app/results_before_command.json") as handle:
        own = json.load(handle)["overall"]
    if not isinstance(own, dict):
        raise ValueError("the campaign's envelope is not an object")
except Exception:
    print("command_capture_error=results_before_command.json")
    good = False
    own = {}
print("command_own_envelope degradedBlocks=%s localBlocks=%s"
      % (json.dumps(own.get("degradedBlocks", [])), json.dumps(own.get("localBlocks", []))))
same = all((e.get("envelope") or {}).get("degradedBlocks", []) == own.get("degradedBlocks", [])
           and (e.get("envelope") or {}).get("localBlocks", []) == own.get("localBlocks", [])
           for e in appended)
print("command_replies_equal=%s" % ("yes" if same else "no"))
good = good and same
print("command_ok=%s" % ("yes" if good else "no"))
PYEOF
  /usr/bin/grep -q '^command_ok=yes' "$WORKDIR/summary.txt" || COMMAND_OK=0
fi

#--------------------------------------------------------------------------
# THE EXPECTED-STATUS MODE's verdict. The asserter's
# checks that assume an optimal, exit-0 run are set aside; each other FAIL it
# printed still fails the run.
#--------------------------------------------------------------------------
if [ -n "$EXPECT_STATUS" ] || [ -n "$EXPECT_CODE" ]; then
  EXPECT_RC=0
  # What is set aside is set aside from a verdict the asserter REACHED. One that ended before its verdict -- a usage
  # exit, an exception -- checked nothing, and the mode has nothing of its to read.
  if ! pf_lib_asserter_reached_verdict "$WORKDIR/assert.raw" "$ASSERT_RC"; then
    echo "expect_mode: the asserter did not reach its verdict (status $ASSERT_RC)"
    EXPECT_RC=1
  fi
  OTHER_FAILS="$(/usr/bin/grep -E '^FAIL' "$WORKDIR/assert.raw" \
    | /usr/bin/grep -v -E "^FAIL  ($SET_ASIDE_CHECKS)" || true)"
  SET_ASIDE="$(/usr/bin/grep -E "^FAIL  ($SET_ASIDE_CHECKS)" "$WORKDIR/assert.raw" \
    | sed -E 's/^FAIL  ([a-z ]+):.*/\1/' | paste -sd, - || true)"
  echo "expect_mode: the asserter's status-bound check(s) set aside: ${SET_ASIDE:-none}"
  if [ -n "$OTHER_FAILS" ]; then
    echo "$OTHER_FAILS" | sed 's/^/expect_mode: asserter /'
    EXPECT_RC=1
  fi
  if [ -n "$EXPECT_STATUS" ]; then
    if [ "$RUN_STATUS" = "$EXPECT_STATUS" ]; then
      echo "expect_status=$EXPECT_STATUS run_status=$RUN_STATUS match=yes app_exit=$APP_EXIT_CODE"
    else
      echo "expect_status=$EXPECT_STATUS run_status=$RUN_STATUS match=no app_exit=$APP_EXIT_CODE"
      EXPECT_RC=1
    fi
    { [ -n "$EXPECT" ] && [ "$AGREE" != yes ]; } && EXPECT_RC=1
    { [ "$AGREE_PROTOCOL" = 1 ] && [ "$MONO_AGREE" != yes ] && [ "$MONO_AGREE" != skip ]; } && EXPECT_RC=1
    if [ -n "$EXPECT_APP_EXIT" ]; then
      # The exit asked for, beside the status.
      if [ "$APP_EXIT_CODE" = "$EXPECT_APP_EXIT" ]; then
        echo "expect_app_exit=$EXPECT_APP_EXIT app_exit=$APP_EXIT_CODE match=yes"
      else
        echo "expect_app_exit=$EXPECT_APP_EXIT app_exit=$APP_EXIT_CODE match=no"
        EXPECT_RC=1
      fi
    fi
    if [ -n "$EXPECT_INCUMBENT" ]; then
      # The incumbent's VALUE, beside its status.
      INCUMBENT_MATCH="$(python3 -c 'import sys
try:
    print("yes" if abs(float(sys.argv[1]) - float(sys.argv[2])) <= 0.005 else "no")
except ValueError:
    print("no")' "$OBJECTIVE" "$EXPECT_INCUMBENT" 2>/dev/null)"
      echo "expect_incumbent=$EXPECT_INCUMBENT objective=$OBJECTIVE match=${INCUMBENT_MATCH:-no}"
      [ "$INCUMBENT_MATCH" = yes ] || EXPECT_RC=1
    fi
    if [ -n "$EXPECT_BOUND$THEN_EXPECT_BOUND" ]; then
      echo "expect_bound=${EXPECT_BOUND:--} bound=$BOUND_TEXT then_expect_bound=${THEN_EXPECT_BOUND:--} then_bound=${THEN_BOUND_TEXT:--} match=$([ "$BOUND_HELD" = 1 ] && echo yes || echo no)"
      [ "$BOUND_HELD" = 1 ] || EXPECT_RC=1
    fi
    if [ "$EXPECT_STATUS" = halted ]; then
      # THE HALTED ENVELOPE'S
      # SHAPE -- its diagnostics name the round the stop reached (the price
      # root's `at the head of pricing round N (M rounds completed)`, or the
      # resource root's `the resource loop ended at the boundary of round N`)
      # and its wallSeconds is the campaign's elapsed time, above 0.
      HALTED_SHAPE="$(python3 - "$WORKDIR/app/results.json" <<'PYEOF' 2>/dev/null
import json, re, sys
try:
    with open(sys.argv[1]) as handle:
        overall = json.load(handle).get("overall") or {}
except Exception:
    overall = {}
diagnostics = " | ".join(overall.get("diagnostics") or [])
shaped = re.search(r"at the head of pricing round [0-9]+ \([0-9]+ rounds completed\)", diagnostics) \
    or re.search(r"the resource loop ended at the boundary of round [0-9]+", diagnostics)
wall = overall.get("wallSeconds")
timed = isinstance(wall, (int, float)) and not isinstance(wall, bool) and wall > 0
print("%s %s %s" % ("yes" if shaped else "no", "yes" if timed else "no", wall))
PYEOF
)"
      echo "expect_halted_diagnostics=${HALTED_SHAPE%% *}"
      echo "expect_halted_wall_seconds=$(echo "$HALTED_SHAPE" | cut -d' ' -f2) wallSeconds=$(echo "$HALTED_SHAPE" | cut -d' ' -f3)"
      [ "${HALTED_SHAPE%% *}" = yes ] || EXPECT_RC=1
      [ "$(echo "$HALTED_SHAPE" | cut -d' ' -f2)" = yes ] || EXPECT_RC=1
    fi
  else
    CODE_FOUND="$(python3 - "$WORKDIR/app/results.json" "$EXPECT_CODE" <<'PYEOF' 2>/dev/null
import json, sys
try:
    with open(sys.argv[1]) as handle:
        doc = json.load(handle)
except Exception:
    doc = {}
errors = list(doc.get("serviceErrors") or []) + list((doc.get("overall") or {}).get("serviceErrors") or [])
print("yes" if any(e.get("code") == sys.argv[2] for e in errors) else "no")
PYEOF
)"
    [ -n "$CODE_FOUND" ] || CODE_FOUND=no
    if [ "$CODE_FOUND" != yes ]; then
      # No results document: the application's own stderr names the codes.
      /usr/bin/grep -aqF "code=$EXPECT_CODE " "$WORKDIR/app.err" 2>/dev/null && CODE_FOUND=yes
    fi
    echo "expect_code=$EXPECT_CODE found=$CODE_FOUND expect_exit=$EXPECT_EXIT app_exit=$APP_EXIT_CODE"
    { [ "$CODE_FOUND" = yes ] && [ "$APP_EXIT_CODE" = "$EXPECT_EXIT" ]; } || EXPECT_RC=1
    # the bound asked for is held in this mode too (a second campaign's, after a refused first)
    if [ -n "$EXPECT_BOUND$THEN_EXPECT_BOUND" ]; then
      echo "expect_bound=${EXPECT_BOUND:--} bound=$BOUND_TEXT then_expect_bound=${THEN_EXPECT_BOUND:--} then_bound=${THEN_BOUND_TEXT:--} match=$([ "$BOUND_HELD" = 1 ] && echo yes || echo no)"
      [ "$BOUND_HELD" = 1 ] || EXPECT_RC=1
    fi
  fi
  for want in "${EXPECT_RECORDS[@]}"; do
    RECORD_FOUND="$(python3 - "$WORKDIR/app/results.json" "${want%%@*}" "${want#*@}" <<'PYEOF' 2>/dev/null
import json, sys
try:
    with open(sys.argv[1]) as handle:
        doc = json.load(handle)
except Exception:
    doc = {}
errors = list(doc.get("serviceErrors") or []) + list((doc.get("overall") or {}).get("serviceErrors") or [])
print("yes" if any(e.get("code") == sys.argv[2] and e.get("scope") == sys.argv[3] for e in errors) else "no")
PYEOF
)"
    echo "expect_record=$want found=${RECORD_FOUND:-no}"
    [ "$RECORD_FOUND" = yes ] || EXPECT_RC=1
  done
  if [ -n "$COMMAND_AFTER_FILE" ]; then
    COMMAND_AFTER_EXIT="$(cat "$WORKDIR/cmd_after_exit_code" 2>/dev/null || echo none)"
    echo "expect_command_after=exit $COMMAND_AFTER_EXIT"
    if [ -n "$COMMAND_EXPECT_EXIT" ]; then
      # The exit asked for stands where the 0 below is read.
      echo "expect_command_exit=$COMMAND_EXPECT_EXIT command_after_exit=$COMMAND_AFTER_EXIT"
      if [ "$COMMAND_AFTER_EXIT" = "$COMMAND_EXPECT_EXIT" ]; then COMMAND_AFTER_EXIT=0; else COMMAND_AFTER_EXIT="not_$COMMAND_EXPECT_EXIT"; fi
    fi
    [ "$COMMAND_AFTER_EXIT" = 0 ] || EXPECT_RC=1
  fi
  for want in "${EXPECT_LINES[@]}"; do
    LINE_SERVICE="${want%%=*}"
    LINE_PATTERN="${want#*=}"
    LINE_FOUND=no
    /usr/bin/grep -aqE -- "$LINE_PATTERN" "$WORKDIR/$LINE_SERVICE.out" "$WORKDIR/$LINE_SERVICE.err" 2>/dev/null && LINE_FOUND=yes
    echo "expect_line=$LINE_SERVICE found=$LINE_FOUND pattern=$LINE_PATTERN"
    [ "$LINE_FOUND" = yes ] || EXPECT_RC=1
  done
  if [ "$EXPECT_RC" != 0 ]; then
    echo "RESULT: FAIL (document $DOC_LABEL, ${ELAPSED}s) -- the expectation (${EXPECT_STATUS:+status $EXPECT_STATUS}${EXPECT_CODE:+refusal $EXPECT_CODE, exit $EXPECT_EXIT}${EXPECT_RECORDS:+, records}) was not met (expect_* lines) -- workdir(s) retained: $WORKDIR" \
      | tee -a "$WORKDIR/summary.txt" >&2
    exit 1
  fi
  # The first document's expected status or refusal is the expectation; the
  # --then campaign after it must still deliver its envelope, in either
  # expect mode, as the plain verdict requires.
  if [ "$THEN_ENVELOPE_OK" != 1 ]; then
    echo "RESULT: FAIL (document $DOC_LABEL, ${ELAPSED}s) -- the second document (--then) delivered no envelope -- workdir(s) retained: $WORKDIR" \
      | tee -a "$WORKDIR/summary.txt" >&2
    exit 1
  fi
  # The command's and the two problems' own verdicts gate this mode as they gate the plain one.
  if [ "$COMMAND_OK" != 1 ]; then
    echo "RESULT: FAIL (document $DOC_LABEL, ${ELAPSED}s) -- the request_results command was not answered as asked (command_* lines) -- workdir(s) retained: $WORKDIR" \
      | tee -a "$WORKDIR/summary.txt" >&2
    exit 1
  fi
  if [ "$TWO_PROBLEMS_OK" != 1 ]; then
    echo "RESULT: FAIL (document $DOC_LABEL, ${ELAPSED}s) -- the two problems were not each served (two_problems lines) -- workdir(s) retained: $WORKDIR" \
      | tee -a "$WORKDIR/summary.txt" >&2
    exit 1
  fi
  remote_stop_gate
  record_coverage_row
  echo "RESULT: PASS (document $DOC_LABEL, ${ELAPSED}s)" | tee -a "$WORKDIR/summary.txt"
  if [ "$KEEP" = 1 ]; then
    echo "workdir(s) retained: $WORKDIR"
  else
    echo "removing workdir (pass --keep to retain): $WORKDIR"
    pf_lib_remove_workdir "$WORKDIR" "${WORKDIR_SUPPLIED:-0}"
  fi
  exit 0
fi

#--------------------------------------------------------------------------
# The verdict.  Exit 0 on Optimal and a clean assert; non-zero otherwise.
#--------------------------------------------------------------------------
if [ "$COMMAND_OK" != 1 ]; then
  echo "RESULT: FAIL (document $DOC_LABEL, ${ELAPSED}s) -- the request_results command was not answered as asked (command_* lines) -- workdir(s) retained: $WORKDIR" \
    | tee -a "$WORKDIR/summary.txt" >&2
  exit 1
fi
if [ "$THEN_ENVELOPE_OK" != 1 ]; then
  echo "RESULT: FAIL (document $DOC_LABEL, ${ELAPSED}s) -- the second document (--then) delivered no envelope -- workdir(s) retained: $WORKDIR" \
    | tee -a "$WORKDIR/summary.txt" >&2
  exit 1
fi
if [ "$TWO_PROBLEMS_OK" != 1 ]; then
  echo "RESULT: FAIL (document $DOC_LABEL, ${ELAPSED}s) -- the two problems were not each served (two_problems lines) -- workdir(s) retained: $WORKDIR" \
    | tee -a "$WORKDIR/summary.txt" >&2
  exit 1
fi
# An answer the run did not PROVE is neither a pass nor a
# disagreement. It is named before the assert's verdict, whose `envelope
# status` failure is the same fact seen from the envelope.
if [ "$AGREE" = unproven ] || [ "$MONO_AGREE" = unproven ]; then
  echo "RESULT: UNPROVEN (document $DOC_LABEL, ${ELAPSED}s) -- run status '$RUN_STATUS', objective $OBJECTIVE; oracle ${EXPECT:-none}, monolith ${MONO_VALUE:-none}: an unproven answer is never agreement -- workdir(s) retained: $WORKDIR" \
    | tee -a "$WORKDIR/summary.txt" >&2
  exit 1
fi
if [ "$ASSERT_RC" != 0 ]; then
  echo "RESULT: FAIL (document $DOC_LABEL, ${ELAPSED}s) -- workdir(s) retained: $WORKDIR" \
    | tee -a "$WORKDIR/summary.txt" >&2
  exit 1
fi
if [ -n "$EXPECT" ] && [ "$AGREE" != yes ]; then
  echo "RESULT: FAIL (document $DOC_LABEL, ${ELAPSED}s) -- objective $OBJECTIVE disagrees with oracle $EXPECT" \
    | tee -a "$WORKDIR/summary.txt" >&2
  exit 1
fi
if [ "$BOUND_HELD" != 1 ]; then
  echo "RESULT: FAIL (document $DOC_LABEL, ${ELAPSED}s) -- the bound ${BOUND_TEXT}${THEN:+ (then ${THEN_BOUND_TEXT})} is not the one asked (${EXPECT_BOUND:--}${THEN:+, then ${THEN_EXPECT_BOUND:--}}) -- workdir(s) retained: $WORKDIR" \
    | tee -a "$WORKDIR/summary.txt" >&2
  exit 1
fi
# --agree GATES. A lane asked to check agreement and told no is a lane
# that found something. A SKIP does not gate: a missing vendor binary is not a
# statement about this run.
if [ "$AGREE_PROTOCOL" = 1 ] && [ "$MONO_AGREE" = no ]; then
  echo "RESULT: FAIL (document $DOC_LABEL, ${ELAPSED}s) -- the monolith ${MONO_VALUE:-(none: its helper failed)} disagrees with the run's objective $OBJECTIVE" \
    | tee -a "$WORKDIR/summary.txt" >&2
  exit 1
fi

remote_stop_gate
record_coverage_row
echo "RESULT: PASS (document $DOC_LABEL, ${ELAPSED}s)" | tee -a "$WORKDIR/summary.txt"
if [ "$KEEP" = 1 ]; then
  echo "workdir(s) retained: $WORKDIR"
else
  echo "removing workdir (pass --keep to retain): $WORKDIR"
  pf_lib_remove_workdir "$WORKDIR" "${WORKDIR_SUPPLIED:-0}"
fi
exit 0
