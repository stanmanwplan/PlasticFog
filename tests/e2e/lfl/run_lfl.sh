#!/usr/bin/env bash
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# run_lfl.sh -- A LIKE-FOR-LIKE ROW AS A TEST: one measured row, run again the
# under its recorded settings, held to the values it gave.
#
# WHAT A LIKE-FOR-LIKE ROW IS. A row whose answer AND whose path are known to
# the digit: the objective, the proof word, the number of root rounds, the
# children's confirmations. The measuring passes re-ran these rows after every
# change to show that nothing had moved -- a transport change that costs a
# round, a gate that turns a certified answer into a merely proven one, a
# hosting default that loses a model all show here first. They were kept in a
# sandbox; this folder makes them the tree's own.
#
# Usage:
#   run_lfl.sh --case NAME  --domain N [--inforepo-port P] [--workroot DIR] [--keep]
#   run_lfl.sh --suite NAME --domain N [--inforepo-port P] [--workroot DIR] [--keep]
#   run_lfl.sh --list
#
# A CASE is tests/e2e/lfl/cases/NAME.lfl, one statement a line:
#   row <instance>          its row of tests/fixtures/lfl/MANIFEST.tsv
#   instance generate|kept  generate: tests/tools/perf/gen_perf.py makes it and
#                           refuses bytes that miss the row's digests; kept: the
#                           files under tests/fixtures/lfl/<instance>/, checked
#                           against the same digests (an instance this tree's
#                           generator does not make)
#   engine <name>           every price leaf's engine
#   columns <K>             the farm width (1: no farm)
#   timeout <seconds>       the run's cap
#   discovery repository|rtps
#                           the form the row is RECORDED under. repository:
#                           --inforepo-port is required and is named to the
#                           harness; rtps: no port is named, so the key
#                           pf.transport.discovery's default rules
#   key <k=v>               a configuration key the row SETS (--key to the
#                           harness): a row whose definition is a choice
#                           other than the default, such as the document's
#                           declaration pf.contract.copies_are_relaxations=1
#   env <file>              tests/e2e/lfl/env/<file>: the switches the row
#                           runs under, one VAR=VALUE a line (@WORKDIR@ is
#                           the case's work directory). Every PF_DIP_* and
#                           PF_TEST_* variable of the caller is unset first, and
#                           PF_CONFIG with them: a case runs under what it
#                           names and under the keys' defaults
#   needs host_map          the case is SKIPPED (exit 77) unless
#                           PF_E2E_LFL_HOST_MAP names a host map
#                           (pf.hosting.host_map's file: host and place
#                           lines) and PF_E2E_HOST_MAP, the harness's own file
#                           of ssh prefixes and the other host's paths, says
#                           how to reach every host that map places a
#                           service on
#   needs cuopt             the case is SKIPPED (exit 77) where a cuOpt binding
#                           cannot execute on this host: the cuOpt lanes' probe,
#                           the product's dry run of a document that binds cuOpt,
#                           refuses it naming the probe's outcome; a dry run that
#                           fails otherwise fails the case (exit 2)
#   revision <file> <s> [how]
#                           a SECOND REVISION of the document: after the
#                           first answer, the update document
#                           tests/e2e/lfl/updates/<file> (the files it names
#                           in <file without .json>.d/ beside it) is sent
#                           against that answer's snapshot <s> seconds after
#                           it, and the definition it commits is submitted
#                           (perf_run.sh --update-doc, PF_E2E_RESUBMIT=update);
#                           with `how` = same, the document the update's
#                           operations make of the first is submitted whole
#                           <s> seconds after the first answer by the
#                           application that submitted the first
#                           (PF_E2E_RESUBMIT=same; an update with no
#                           operation sends the first document again); its
#                           answer is document B, read by the revision_
#                           expectations
#   again <s>               DOCUMENT B AGAIN: <s> seconds after B's answer, B
#                           is submitted again, whole, by one more client at
#                           the revision B's update committed
#                           (PF_E2E_RESUBMIT_AGAIN; wants `revision ... same`);
#                           its answer is document C, read by the again_
#                           expectations
#   expect <field> <value>  status | proofStatus | contract | objective |
#                           objective_within | bound |
#                           bound_at_or_below_objective | envelope_rounds |
#                           rounds | proof | confirmed | verdict | root_record |
#                           diagnostic | fault_fired | ovr_record |
#                           mid_record | leaf_record | revision_<field> and
#                           again_<field> for each of status | proofStatus |
#                           contract | objective | objective_within | bound |
#                           envelope_rounds | diagnostic
#       status, proofStatus  the application's results document
#       contract             its top-level `contract`, the word beside
#                            proven_under_contract; `-` when it has none
#       root_record          a line of the ROOT master's own stream matches
#                            this extended regular expression (a record no
#                            field of the document carries)
#       diagnostic           a diagnostic of the overall envelope matches
#                            this regular expression (Python's re.search)
#       revision_<field>     the same field of document B's answer
#                            (results_b.json), where the case names a
#                            revision
#       again_<field>        the same field of document C's answer
#                            (results_c.json), where the case names again
#       ovr_record           a line of the distributor's (the OverallProblem
#                            service's) own stream matches this extended
#                            regular expression: the block order it staged
#       mid_record           a line of a mid master's own stream (any mid's:
#                            every master but the root) matches this
#                            extended regular expression
#       leaf_record          a line of a leaf's own streams (any leaf's)
#                            matches this extended regular expression
#       fault_fired          yes: a service of the run recorded that its
#                            test hook acted (a PF_TEST_FAULT event= line on
#                            any master's or leaf's stream); no: none did (a
#                            hook armed where nothing gives it occasion)
#       objective            its objective, TO THE DIGIT (the shortest text
#                            that reads back to the same number); `-` when
#                            none is published
#       objective_within     `<value> <rel>`: its objective lies within
#                            <rel> x max(1, |<value>|) of <value> (the scale
#                            of pf.contract.stop_tol): an answer whose last
#                            digits differ from run to run, such as one
#                            priced on from a GPU engine's point, held to
#                            another engine's answer on the same row
#       bound                its bestBound, the same way; `-` when none is
#       bound_at_or_below_objective
#                            yes: its bestBound lies at or below its
#                            objective (a minimization's bound: every row
#                            tests/tools/perf/gen_perf.py makes, and every
#                            kept instance, minimizes)
#       envelope_rounds      the rounds the overall envelope carries
#       rounds               the root's rounds, as the lane counts them
#       proof                a diagnostic of the envelope carries proof=<value>
#       confirmed            that many children's exact confirmations said
#                            `confirmed`, and none said anything else
#       verdict              the lane's verdict against the manifest's oracle
#     A value of status, proofStatus, contract, objective, bound or
#     envelope_rounds may be `@first` or `@revision`: the same field of
#     document A's or document B's answer, to the digit (an answer that does
#     not repeat from run to run, held to an earlier one of the same run).
#
# A SUITE is tests/e2e/lfl/suites/NAME.txt: case names, one a line, run in
# that order on one constellation at a time; it passes when every case does.
#
# THE WIRE IS ALWAYS NAMED: --domain has no default here. A case runs through
# tests/tools/perf/perf_run.sh --placement local, which refuses to start
# beside another constellation on the host.
#
# Exit status: 0 every expectation held; 1 one did not (each is named); 2
# usage, a refused instance, a busy host, or a cuOpt probe that gave no answer;
# 77 skipped (a case that needs a host map, with none given or with a host the
# harness cannot reach, or cuOpt, where the dry run says it cannot run).

set -uo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$HERE/../../.." && pwd)"
PERF_RUN="${PF_E2E_LFL_DRIVER:-$REPO_ROOT/tests/tools/perf/perf_run.sh}"   # PF_E2E_LFL_DRIVER: the harness's own replay of a driver
MANIFEST="$REPO_ROOT/tests/fixtures/lfl/MANIFEST.tsv"

CASE=""; SUITE=""; DOMAIN=""; PORT=""; WORKROOT=""; KEEP=0

usage() { sed -n '8,153p' "${BASH_SOURCE[0]}" >&2; exit 2; }

while [ $# -gt 0 ]; do
  case "$1" in
    --case)          CASE="${2:-}"; shift 2 ;;
    --suite)         SUITE="${2:-}"; shift 2 ;;
    --domain)        DOMAIN="${2:-}"; shift 2 ;;
    --inforepo-port) PORT="${2:-}"; shift 2 ;;
    --workroot)      WORKROOT="${2:-}"; shift 2 ;;
    --keep)          KEEP=1; shift ;;
    --list)          ls "$HERE/cases" | sed -n 's/\.lfl$//p'; exit 0 ;;
    -h|--help)       usage ;;
    *) echo "run_lfl.sh: unknown argument '$1'" >&2; usage ;;
  esac
done

if [ -n "$CASE" ] && [ -n "$SUITE" ]; then usage; fi
if [ -z "$CASE" ] && [ -z "$SUITE" ]; then usage; fi
[[ "$DOMAIN" =~ ^[0-9]+$ ]] || { echo "run_lfl.sh: --domain N is required (the wire is always named)" >&2; exit 2; }
[ -z "$PORT" ] || [[ "$PORT" =~ ^[0-9]+$ ]] || { echo "run_lfl.sh: --inforepo-port wants a number" >&2; exit 2; }

WORKROOT_MADE=0   # 1: this runner made the work root, so a pass removes it; a --workroot the caller named stays
if [ -z "$WORKROOT" ]; then
  WORKROOT="$REPO_ROOT/tests/e2e/.runs/$(date -u +%Y%m%dT%H%M%SZ)-lfl-${CASE:-$SUITE}"
  WORKROOT_MADE=1
fi
case "$WORKROOT" in /*) ;; *) echo "run_lfl.sh: --workroot wants an absolute path" >&2; exit 2 ;; esac
mkdir -p "$WORKROOT" || exit 2

# run_case NAME -> 0 held | 1 an expectation failed | 2 not run | 77 skipped
# The hosts a product host map places a service on (other than `local`) that the harness's own map does not say how to
# reach -- no `ssh <host> <prefix>` line, or no `host <host>` line naming repo=, build= and root= -- space-separated and
# sorted; empty when every one is reached. With no readable harness map, no host is reached.
lfl_unreached_hosts() {
  local product="$1" harness="$2" kw a b out="" host
  local -A placed=() reached_ssh=() reached_paths=()
  while read -r kw a b _; do
    [ "$kw" = place ] && [ -n "${b:-}" ] && [ "$b" != local ] && placed[$b]=1
  done < <(sed -e 's/#.*//' "$product")
  if [ -n "$harness" ] && [ -r "$harness" ]; then
    while read -r kw a b; do
      case "$kw" in
        ssh) [ -n "${a:-}" ] && [ -n "${b:-}" ] && reached_ssh[$a]=1 ;;
        host)
          case " ${b:-} " in *" repo="*) ;; *) continue ;; esac
          case " ${b:-} " in *" build="*) ;; *) continue ;; esac
          case " ${b:-} " in *" root="*) ;; *) continue ;; esac
          [ -n "${a:-}" ] && reached_paths[$a]=1 ;;
      esac
    done < <(sed -e 's/#.*//' "$harness")
  fi
  for host in "${!placed[@]}"; do
    [ -n "${reached_ssh[$host]:-}" ] && [ -n "${reached_paths[$host]:-}" ] || out="$out $host"
  done
  [ -n "$out" ] && printf '%s\n' $out | sort | paste -sd' ' -
}

# One field of an answer document as the expectations read it: lfl_document_field <results document> <field> <value>
# (the value is read only by `diagnostic`, `proof` and `objective_within`, which name what they look for).
lfl_document_field() {
  python3 -I -B - "$1" "$2" "$3" <<'PY'
import json, sys
path, field, value = sys.argv[1], sys.argv[2], sys.argv[3]
try:
    document = json.load(open(path))
except Exception as error:
    print("no results document (%s)" % error)
    sys.exit(0)
overall = document.get("overall", {})
if field == "status":
    print(overall.get("status"))
elif field == "proofStatus":
    print(document.get("proofStatus"))
elif field == "contract":
    v = document.get("contract")
    print("-" if v in (None, "") else v)
elif field == "objective":
    v = overall.get("objectiveValue")
    print("-" if v is None else (repr(v) if isinstance(v, float) else v))
elif field == "bound":
    v = overall.get("bestBound")
    print("-" if v is None else (repr(v) if isinstance(v, float) else v))
elif field == "objective_within":
    v = overall.get("objectiveValue")
    try:
        target, rel = (float(part) for part in value.split())
    except ValueError:
        print("objective_within wants a value and a relative tolerance, not '%s'" % value)
        sys.exit(0)
    if isinstance(v, bool) or not isinstance(v, (int, float)):
        print("no objective is published")
    elif abs(v - target) <= rel * max(1.0, abs(target)):
        print(value)
    else:
        print("objective %r lies %r from %r, beyond %r" % (v, abs(v - target), target, rel * max(1.0, abs(target))))
elif field == "bound_at_or_below_objective":
    b, v = overall.get("bestBound"), overall.get("objectiveValue")
    if any(isinstance(x, bool) or not isinstance(x, (int, float)) for x in (b, v)):
        print("the bound %r and the objective %r are not both published" % (b, v))
    elif b <= v:
        print("yes")
    else:
        print("the bound %r lies above the objective %r" % (b, v))
elif field == "envelope_rounds":
    print(overall.get("rounds"))
elif field == "diagnostic":
    import re
    texts = [text for text in overall.get("diagnostics", []) if isinstance(text, str)]
    print(value if any(re.search(value, text) for text in texts) else "no such diagnostic in the envelope")
else:
    words = sorted(set(part.split("=", 1)[1].split(";")[0].split()[0]
                       for text in overall.get("diagnostics", []) if isinstance(text, str)
                       for part in text.replace(";", " ").split() if part.startswith("proof=")))
    print(value if value in words else ("none" if not words else ",".join(words)))
PY
}

run_case() {
  local name="$1" file="$HERE/cases/$1.lfl"
  [ -r "$file" ] || { echo "run_lfl.sh: no case $name ($file)" >&2; return 2; }
  local row="" instance="generate" engine="highs" columns=1 timeout=900 discovery="" envfile="" needs="" revision="" again=""
  local resubmit=update
  local -a expects=() casekeys=() revise=()
  local word rest
  while read -r word rest; do
    case "$word" in
      ''|'#'*) ;;
      row)       row="$rest" ;;
      instance)  instance="$rest" ;;
      engine)    engine="$rest" ;;
      columns)   columns="$rest" ;;
      timeout)   timeout="$rest" ;;
      discovery) discovery="$rest" ;;
      env)       envfile="$rest" ;;
      key)       casekeys+=(--key "$rest") ;;
      needs)     needs="$rest" ;;
      revision)  revision="$rest" ;;
      again)     again="$rest" ;;
      expect)    expects+=("$rest") ;;
      *) echo "run_lfl.sh: case $name: unknown statement '$word'" >&2; return 2 ;;
    esac
  done < "$file"
  [ -n "$row" ] && [ -n "$envfile" ] && [ "${#expects[@]}" -gt 0 ] \
    || { echo "run_lfl.sh: case $name wants a row, an env file and at least one expectation" >&2; return 2; }
  [ -r "$HERE/env/$envfile" ] || { echo "run_lfl.sh: case $name: no env file $HERE/env/$envfile" >&2; return 2; }
  if [ -n "$revision" ]; then
    local update_doc update_after update_how
    read -r update_doc update_after update_how <<< "$revision"
    [ -r "$HERE/updates/$update_doc" ] && [[ "$update_after" =~ ^[0-9]+$ ]] \
      || { echo "run_lfl.sh: case $name: revision wants an update document of $HERE/updates and the seconds after the first answer" >&2; return 2; }
    case "${update_how:-update}" in
      update|same) resubmit="${update_how:-update}" ;;
      *) echo "run_lfl.sh: case $name: revision is sent by an update (update) or whole by the same application (same), not '$update_how'" >&2; return 2 ;;
    esac
    revise=(--update-doc "$HERE/updates/$update_doc" --update-after "$update_after")
  fi
  if [ -n "$again" ]; then
    [[ "$again" =~ ^[0-9]+$ ]] && [ -n "$revision" ] && [ "$resubmit" = same ] \
      || { echo "run_lfl.sh: case $name: again wants the seconds after B's answer and a revision sent whole by the same application (revision <file> <s> same)" >&2; return 2; }
  fi

  local -a wire=(--domain "$DOMAIN") keys=("${casekeys[@]+"${casekeys[@]}"}")
  case "$discovery" in
    repository)
      [ -n "$PORT" ] || { echo "run_lfl.sh: case $name was measured under the repository: --inforepo-port is required" >&2; return 2; }
      wire+=(--inforepo-port "$PORT") ;;
    rtps) ;;
    *) echo "run_lfl.sh: case $name: discovery is repository or rtps" >&2; return 2 ;;
  esac
  if [ "$needs" = "host_map" ]; then
    if [ -z "${PF_E2E_LFL_HOST_MAP:-}" ]; then
      echo "SKIP  $name: needs a host map -- PF_E2E_LFL_HOST_MAP=<file of host and place lines> (pf.hosting.host_map), with PF_E2E_HOST_MAP=<the harness's file of ssh prefixes and the other host's paths> beside it"
      return 77
    fi
    [ -r "$PF_E2E_LFL_HOST_MAP" ] || { echo "run_lfl.sh: PF_E2E_LFL_HOST_MAP=$PF_E2E_LFL_HOST_MAP cannot be read" >&2; return 2; }
    # WHERE a service runs is the product's map; HOW the harness reaches a host is its own (PF_E2E_HOST_MAP). A case
    # whose map places a service on a host the harness is not told how to reach cannot run here: it is skipped with
    # the host named, never failed.
    local unreached
    unreached=$(lfl_unreached_hosts "$PF_E2E_LFL_HOST_MAP" "${PF_E2E_HOST_MAP:-}")
    if [ -n "$unreached" ]; then
      echo "SKIP  $name: the host map places services on $unreached, which PF_E2E_HOST_MAP does not say how to reach (an 'ssh <host> <prefix>' line and a 'host <host> repo= build= root=' line)"
      return 77
    fi
    keys+=(--key "pf.hosting.host_map=$PF_E2E_LFL_HOST_MAP")
  elif [ "$needs" = "cuopt" ]; then
    # Whether a cuOpt binding can execute here is the product's answer: a dry run of a document that binds cuOpt
    # passes, or refuses it naming the probe's outcome (lib_missing, symbol_mismatch:<name>, no_gpu), and the case is
    # skipped with it. Any other failure of the dry run -- no pf_App, a pf_App that cannot start, a refusal that names
    # no probe outcome -- is no answer about cuOpt: the case fails, naming the exit and the dry run's last words.
    local probe probe_rc outcome said f
    probe="$(mktemp -d "${TMPDIR:-/tmp}/pf_lfl_cuopt_XXXXXX")" || return 2
    cp -f "$REPO_ROOT/tests/fixtures/pfe006/Pf_e006.zpl" "$probe/Pf.zpl"
    for f in Sub_01.zpl choices.data rmp.data subprobs.data Pf_e006_debt_cuopt.problem.json; do
      cp -f "$REPO_ROOT/tests/fixtures/pfe006/$f" "$probe/"
    done
    ( cd "$probe" && exec "${PF_BUILD_DIR:-$REPO_ROOT/build-tests}/pf_App" --problem "$probe/Pf_e006_debt_cuopt.problem.json" \
        --source-root "$probe" --dry-run ) > "$probe/probe.out" 2>&1
    probe_rc=$?
    outcome="$(sed -n 's/.*(cuopt probe: \([A-Za-z_:]*\)).*/\1/p' "$probe/probe.out" | head -1)"
    said="$(grep -av '^[[:space:]]*$' "$probe/probe.out" | tail -2 | tr '\n' ' ' | cut -c1-300)"
    rm -rf -- "$probe"
    if [ "$probe_rc" != 0 ]; then
      case "$outcome" in
        ''|ok)
          echo "FAIL  $name: the dry run that asks whether cuOpt can run here ended with exit $probe_rc and named no probe outcome: ${said:-no output}"
          return 2 ;;
      esac
      echo "SKIP  $name: needs cuOpt, which cannot run here (cuopt probe: $outcome)"
      return 77
    fi
  elif [ -n "$needs" ]; then
    echo "run_lfl.sh: case $name: needs '$needs' is not known" >&2; return 2
  fi
  local -a inst=()
  case "$instance" in
    generate) ;;
    kept) inst=(--instance "$REPO_ROOT/tests/fixtures/lfl/$row") ;;
    *) echo "run_lfl.sh: case $name: instance is generate or kept" >&2; return 2 ;;
  esac

  # where the case expects an optimum, the proof word it names is the one the document runner asserts
  local expect_status="" expect_proof=""
  for rest in "${expects[@]}"; do
    case "${rest%% *}" in
      status) expect_status="${rest#* }" ;;
      proofStatus) expect_proof="${rest#* }" ;;
    esac
  done

  local work="$WORKROOT/$name"
  [ ! -e "$work" ] || { echo "run_lfl.sh: $work exists" >&2; return 2; }
  echo "=== lfl case $name: row=$row engine=$engine columns=$columns timeout=$timeout discovery=$discovery instance=$instance env=$envfile domain=$DOMAIN${PORT:+ port=$PORT}"
  (
    # the case's environment and nothing else of this kind
    for v in $(compgen -e | grep -E '^PF_(DIP|TEST)_'); do unset "$v"; done
    unset PF_CONFIG PF_E2E_RESUBMIT PF_E2E_RESUBMIT_AGAIN PF_E2E_LAUNCH_PARALLEL PF_E2E_PAIR_PREFLIGHT PF_E2E_RTPS_SETTLE PF_CHAOS PF_E2E_EXPECT_PROOF
    [ "$needs" = "host_map" ] || unset PF_E2E_HOST_MAP
    while IFS= read -r line; do
      case "$line" in ''|'#'*) continue ;; esac
      line="${line//@WORKDIR@/$WORKROOT/$name.d}"
      export "${line?}"
    done < "$HERE/env/$envfile"
    if [ "$expect_status" = optimal ] && [ -n "$expect_proof" ]; then export PF_E2E_EXPECT_PROOF="$expect_proof"; fi
    [ "${#revise[@]}" -eq 0 ] || export PF_E2E_RESUBMIT="$resubmit"
    [ -z "$again" ] || export PF_E2E_RESUBMIT_AGAIN="$again"
    mkdir -p "$WORKROOT/$name.d"
    exec "$PERF_RUN" --manifest "$MANIFEST" --row "$row" "${inst[@]+"${inst[@]}"}" \
      --tsv "$WORKROOT/lfl.tsv" --columns "$columns" --placement local --engine "$engine" \
      "${wire[@]}" "${keys[@]+"${keys[@]}"}" --timeout "$timeout" --label "$name" --workdir "$work" --keep \
      "${revise[@]+"${revise[@]}"}"
  ) > "$WORKROOT/$name.log" 2>&1
  local rc=$?
  if [ "$rc" = 2 ]; then
    echo "FAIL  $name: the lane did not run (exit 2): $(tail -2 "$WORKROOT/$name.log" | tr '\n' ' ')"
    return 2
  fi
  # The driver returns 0 only for a completed campaign at-oracle. Status 1 also covers campaign or collection
  # failure and rows with another verdict. Status 1 beside an at-oracle row, or a status other than 0 or 1, is
  # the driver's own failure: it fails the case whatever the fields below say.
  local driver_note="" row_verdict
  row_verdict="$(awk -F'\t' -v l="$name" '$9==l{v=$11} END{print v}' "$WORKROOT/lfl.tsv" 2>/dev/null)"
  if [ "$rc" != 0 ] && [ "$rc" != 1 ]; then
    driver_note="the driver ended with status $rc"
  elif [ "$rc" = 1 ] && [ "$row_verdict" = at-oracle ]; then
    driver_note="the driver ended with status 1 beside a row it recorded at-oracle"
  fi

  # the expectations, against the application's document, the lane's row and the mids' streams
  local results="$work/run/app/results.json" read_from
  local held=0 failed=0 field value got
  for rest in "${expects[@]}"; do
    field="${rest%% *}"; value="${rest#* }"
    read_from="$results"
    case "$field" in
      revision_status|revision_proofStatus|revision_contract|revision_objective|revision_objective_within|revision_bound|revision_envelope_rounds|revision_diagnostic)
        # document B's answer (results_b.json), read as the first one is
        [ -n "$revision" ] || { echo "run_lfl.sh: case $name: $field wants a revision" >&2; return 2; }
        read_from="$work/run/app/results_b.json"
        field="${field#revision_}" ;;
      again_status|again_proofStatus|again_contract|again_objective|again_objective_within|again_bound|again_envelope_rounds|again_diagnostic)
        # document C's answer (results_c.json), read as the first one is
        [ -n "$again" ] || { echo "run_lfl.sh: case $name: $field wants again" >&2; return 2; }
        read_from="$work/run/app/results_c.json"
        field="${field#again_}" ;;
    esac
    # `@first` or `@revision` for a value: the same field of document A's or document B's answer, as read there
    case "$value" in
      @first|@revision)
        case "$field" in
          status|proofStatus|contract|objective|bound|envelope_rounds) ;;
          *) echo "run_lfl.sh: case $name: $value is a value of status, proofStatus, contract, objective, bound or envelope_rounds" >&2; return 2 ;;
        esac
        if [ "$value" = @revision ]; then
          [ -n "$revision" ] || { echo "run_lfl.sh: case $name: @revision wants a revision" >&2; return 2; }
          value="$(lfl_document_field "$work/run/app/results_b.json" "$field" "")"
        else
          value="$(lfl_document_field "$results" "$field" "")"
        fi ;;
    esac
    case "$field" in
      status|proofStatus|contract|objective|objective_within|bound|bound_at_or_below_objective|envelope_rounds|proof|diagnostic)
        got="$(lfl_document_field "$read_from" "$field" "$value")" ;;
      rounds)  got="$(awk -F'\t' -v l="$name" '$9==l{v=$16} END{print v}' "$WORKROOT/lfl.tsv" 2>/dev/null)" ;;
      root_record)
        if grep -aEq -- "$value" "$work/run/rmp.out" 2>/dev/null; then got="$value"; else got="no such line in the root's stream"; fi ;;
      verdict) got="$(awk -F'\t' -v l="$name" '$9==l{v=$11} END{print v}' "$WORKROOT/lfl.tsv" 2>/dev/null)" ;;
      ovr_record)
        if grep -aEq -- "$value" "$work/run/ovr.out" 2>/dev/null; then got="$value"; else got="no such line in the distributor's stream"; fi ;;
      mid_record)
        # every master's stream but the root's (rmp.out); grep over the files themselves, as for a leaf
        if grep -aEqs -- "$value" "$work"/run/rmp[0-9]*.out; then got="$value"; else got="no such line in a mid's stream"; fi ;;
      leaf_record)
        # grep over the files themselves: a reader that stops at its first match fails a pipe under pipefail
        if grep -aEqs -- "$value" "$work"/run/sub*.out "$work"/run/sub*.err; then got="$value"; else got="no such line in a leaf's stream"; fi ;;
      fault_fired)
        # grep over the files themselves: a reader that stops at its first match fails a pipe under pipefail
        if grep -aqs -- 'PF_TEST_FAULT event=' "$work"/run/rmp*.out "$work"/run/rmp*.err "$work"/run/sub*.out "$work"/run/sub*.err; then
          got=yes
        elif [ "$value" = no ]; then
          got=no
        else
          got="no service recorded that its test hook acted"
        fi ;;
      confirmed)
        local yes other
        yes="$(cat "$work"/run/rmp*.out 2>/dev/null | grep -a 'PF_ORACLE_CONFIRM event=check ' | grep -ac ' verdict=confirmed ')"
        other="$(cat "$work"/run/rmp*.out 2>/dev/null | grep -a 'PF_ORACLE_CONFIRM event=check ' | grep -avc ' verdict=confirmed ')"
        got="$yes"; [ "$other" = 0 ] || got="$yes confirmed and $other not"
        ;;
      *) echo "run_lfl.sh: case $name: unknown expectation '$field'" >&2; return 2 ;;
    esac
    case "$read_from" in
      "$results") ;;
      */results_b.json) field="revision_$field" ;;
      *) field="again_$field" ;;
    esac
    if [ "$got" = "$value" ]; then
      echo "PASS  $name: $field = $value"; held=$((held + 1))
    else
      echo "FAIL  $name: $field = '$got', expected '$value'"; failed=$((failed + 1))
    fi
  done
  echo "      $name: $(awk -F'\t' -v l="$name" '$9==l{print "verdict="$11" objective="$12" oracle="$13" wall_s="$14" rounds="$16}' "$WORKROOT/lfl.tsv" 2>/dev/null) :: $(grep -a 'PF_E2E_HOSTING ' "$work/run/summary.txt" 2>/dev/null | tail -1)"
  # The teardown: how the run's services ended, named in the lane's own log -- the harness's PF_E2E_EXIT record and
  # each `exit status <n>: <service>` line -- so that a lane that keeps no work directory still says it
  echo "      $name: $(grep -a 'PF_E2E_EXIT ' "$work/run/summary.txt" 2>/dev/null | tail -1)$(grep -a '^  exit status ' "$work/run/summary.txt" 2>/dev/null | sed 's/^  / :: /' | tr -d '\n')"
  if [ -n "$driver_note" ]; then
    echo "FAIL  $name: $driver_note"; failed=$((failed + 1))
  fi
  if [ "$failed" = 0 ]; then
    [ "$KEEP" = 1 ] || rm -rf -- "$work" "$WORKROOT/$name.d"
    return 0
  fi
  echo "      $name: the run is kept at $work (its log: $WORKROOT/$name.log)"
  return 1
}

if [ -n "$CASE" ]; then
  run_case "$CASE"; rc=$?
  case "$rc" in
    0)  echo "RESULT: PASS (lfl $CASE)" ;;
    77) echo "RESULT: SKIP (lfl $CASE)" ;;
    *)  echo "RESULT: FAIL (lfl $CASE) -- workroot $WORKROOT" ;;
  esac
  # A passing case keeps nothing: the run directory this runner made goes with its row table and trajectory (the lane's
  # own log carries the row's line); a failing case keeps all of it.
  if [ "$rc" = 0 ] && [ "$KEEP" = 0 ]; then
    if [ "$WORKROOT_MADE" = 1 ]; then rm -rf -- "${WORKROOT:?}"; else rmdir "$WORKROOT" 2>/dev/null; fi
  fi
  [ "$rc" = 77 ] && rmdir "$WORKROOT" 2>/dev/null   # a skipped case leaves nothing behind
  exit "$rc"
fi

LIST="$HERE/suites/$SUITE.txt"
[ -r "$LIST" ] || { echo "run_lfl.sh: no suite $SUITE ($LIST)" >&2; exit 2; }
# A row that fails keeps its work directory, and in it every service's own copy of its binary (about 2 GB for a row
# of the matrix), so a suite whose rows fail one after another can fill the disk. Before each row the disk holding the
# work root must have FREE_FLOOR_KB free; below it the suite stops and names the row it did not run.
FREE_FLOOR_KB=$((10 * 1024 * 1024))
total=0; passed=0; worst=0
while read -r name _; do
  case "$name" in ''|'#'*) continue ;; esac
  total=$((total + 1))
  free_kb="$(df -Pk -- "$WORKROOT" 2>/dev/null | awk 'NR == 2 {print $4}')"
  if ! [[ "$free_kb" =~ ^[0-9]+$ ]]; then
    echo "FAIL  suite $SUITE: the free space of the disk holding $WORKROOT could not be read: the suite stops before $name"
    break
  fi
  if [ "$free_kb" -lt "$FREE_FLOOR_KB" ]; then
    echo "FAIL  suite $SUITE: the disk holding $WORKROOT has $((free_kb / 1024)) MB free, below the floor of $((FREE_FLOOR_KB / 1048576)) GB: the suite stops before $name"
    break
  fi
  run_case "$name"; rc=$?
  if [ "$rc" = 0 ]; then passed=$((passed + 1)); elif [ "$rc" -gt "$worst" ] && [ "$rc" != 77 ]; then worst="$rc"; fi
  [ "$rc" = 77 ] && [ "$worst" = 0 ] && worst=1
done < "$LIST"
if [ "$passed" = "$total" ] && [ "$total" -gt 0 ]; then
  echo "RESULT: PASS (lfl suite $SUITE: $passed of $total)"
  if [ "$KEEP" = 0 ]; then
    if [ "$WORKROOT_MADE" = 1 ]; then rm -rf -- "${WORKROOT:?}"; else rm -f "$WORKROOT"/*.log 2>/dev/null; fi
  fi
  exit 0
fi
echo "RESULT: FAIL (lfl suite $SUITE: $passed of $total) -- workroot $WORKROOT"
[ "$worst" = 0 ] && worst=1
exit "$worst"
