#!/usr/bin/env bash
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# score.sh -- THE AUTHORING EVALUATION SCORER.
#
# It scores a directory of CANDIDATE ENVELOPES that a human collected by running
# the prompt pack against one or more models, outside this repository. It reads
# files. It runs pf_App and, with --agree, tests/e2e/run_document.sh.
#
# IT CONTACTS NO MODEL AND NO NETWORK, and nothing in this repository does.
# Cross-model evaluation of the pack is a HUMAN activity: the protocol is
# docs/authoring/evaluation_protocol.md, the humans run the models, the raw
# envelopes are saved outside the tree, and this script turns them into numbers.
#
# ---------------------------------------------------------------- THE LAYOUT
#
#   <candidates_dir>/<generator>/<mode>/<request>/attempt1.json
#                                                 attempt1.report.txt   (optional)
#                                                 attempt2.json
#                                                 ...
#                                                 base.document.json    (optional)
#
#   generator  whatever the human calls the model and its settings.  It is a
#              directory name and this script never interprets it.
#   mode       the prompt-pack mode the pack is built for.
#   request    the held-out request id, e.g. nl1_natural_language_flat_dw.
#   attemptN   the RAW response envelope, saved verbatim.  N is the round: 1 is
#              the first answer and 2..4 are the answers to a fed-back report.
#   report     the validator report that is fed back to produce attempt N+1.
#              Recorded so the run is reconstructible; this script does not read
#              it, and says so rather than pretending to.
#   base       for a PATCH request: the definition the update is built against.
#              When it is present and the envelope is a patch_candidate, the
#              payload is APPLIED to it and the APPLIED document is what the two
#              gates judge -- which is exactly what the corpus's own patch golden
#              carries as applied.document.json.
#
# ------------------------------------------------------------- WHAT IT SCORES
#
# Per attempt, four verdicts, each from a command whose output is kept:
#
#   envelope   structural conformance to promptpack/schemas/response_envelope.
#              schema.json -- the required keys, the response_type enum, the
#              payload shape that follows from it, and the schemaVersion const.
#   codec      pf_App --problem <doc> --source-root <staged> --dry-run
#   deep       the same with --deep.  Its codes are collected for the histogram.
#   agree      (--agree only) tests/e2e/run_document.sh --agree, on the FIRST
#              deep-valid attempt of each request.  It starts a private
#              constellation, so it is opt-in and never runs by default.
#
# Per generator x mode: N requests, first-pass codec-valid, first-pass
# deep-valid, attempts-to-deep-valid (mean over the requests that got there, and
# the FAIL-at-3 count), the per-code histogram, and the agree=yes count.
#
# ---------------------------------------------------- WHAT A NUMBER DOES NOT SAY
#
# "deep-valid" is COMPILE-AND-STAGE, not solve.  "agree=yes" says the
# decomposition solved the problem the candidate WROTE; it does not say the
# candidate wrote the problem the request MEANT.  Only the hand oracle in each
# request file says that, and only where one is derivable.
#
# Usage:
#   tools/authoring_eval/score.sh <candidates_dir> [--agree]
#                                 [--pf-app PATH] [--out FILE] [--max-rounds N]

set -uo pipefail

CANDIDATES=""
AGREE=0
PF_APP=""
OUT=""
MAX_ROUNDS=4

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
REPO="$(cd "$REPO/.." && pwd)"

usage() {
  sed -n '2,60p' "$0" | sed 's/^# \{0,1\}//' >&2
  exit 2
}

while [ $# -gt 0 ]; do
  case "$1" in
    --agree)       AGREE=1; shift ;;
    --pf-app)      PF_APP="${2:-}"; shift 2 ;;
    --out)         OUT="${2:-}"; shift 2 ;;
    --max-rounds)  MAX_ROUNDS="${2:-}"; shift 2 ;;
    -h|--help)     usage ;;
    -*)            echo "score.sh: unknown argument '$1'" >&2; usage ;;
    *)             if [ -n "$CANDIDATES" ]; then
                     echo "score.sh: more than one candidates directory" >&2; usage
                   fi
                   CANDIDATES="$1"; shift ;;
  esac
done

[ -n "$CANDIDATES" ] || { echo "score.sh: <candidates_dir> is required" >&2; usage; }
[ -d "$CANDIDATES" ] || { echo "score.sh: no directory at '$CANDIDATES'" >&2; exit 2; }
CANDIDATES="$(cd "$CANDIDATES" && pwd)"

if [ -z "$PF_APP" ]; then
  for probe in "$REPO/build-tests/pf_App" "$REPO/build/pf_App" "$REPO/app/pf_App"; do
    [ -x "$probe" ] && { PF_APP="$probe"; break; }
  done
fi
[ -x "${PF_APP:-}" ] || { echo "score.sh: no executable pf_App (pass --pf-app)" >&2; exit 2; }

ENVELOPE_SCHEMA="$REPO/promptpack/schemas/response_envelope.schema.json"
RUN_DOCUMENT="$REPO/tests/e2e/run_document.sh"
[ -f "$ENVELOPE_SCHEMA" ] || { echo "score.sh: no envelope schema at $ENVELOPE_SCHEMA" >&2; exit 2; }

[ -n "$OUT" ] || OUT="$CANDIDATES/summary.md"

WORK="$(mktemp -d /tmp/pfscoreXXXXXX)"
trap 'rm -rf "$WORK"' EXIT

RECORDS="$WORK/records.tsv"
: > "$RECORDS"

echo "score.sh: candidates $CANDIDATES"
echo "score.sh: pf_App     $PF_APP"
echo "score.sh: agree      $([ "$AGREE" = 1 ] && echo on || echo off)"
echo

#---------------------------------------------------------------------------
# THE ENVELOPE CHECK AND THE DOCUMENT EXTRACTION, in one pass.
#
# It prints one line "OK <response_type>" and writes the document to $2, or
# prints "BAD <reason>" and writes nothing.  A patch_candidate whose base is
# given is APPLIED here, so the two gates always judge a
# pf.problem_definition.v1 and never an update.
#---------------------------------------------------------------------------
envelopeCheck() {
  python3 - "$1" "$2" "${3:-}" <<'PYENV'
import json, sys

# apply_update lives in patchlib.py, written into the work directory below and
# reached through PYTHONPATH.  ONE implementation of RFC 6902 / RFC 7396 in this
# script, because two would be where a difference comes from.
from patchlib import apply_update

envelope_path, doc_out, base_path = sys.argv[1], sys.argv[2], sys.argv[3]

def bad(reason):
    sys.stdout.write("BAD\t%s\n" % reason)
    sys.exit(0)

try:
    with open(envelope_path, "rb") as fh:
        envelope = json.load(fh)
except Exception as exc:
    bad("not JSON: %s" % str(exc).replace("\t", " ")[:120])

if not isinstance(envelope, dict):
    bad("top level is not an object")

REQUIRED = ["response_type", "request_id", "assumptions", "warnings", "payload"]
missing = [k for k in REQUIRED if k not in envelope]
if missing:
    bad("missing %s" % ",".join(missing))

extra = [k for k in envelope if k not in REQUIRED]
if extra:
    bad("additional propert(ies) %s" % ",".join(sorted(extra)))

TYPES = ["clarification_request", "problem_spec_candidate",
         "patch_candidate", "unsupported"]
rtype = envelope["response_type"]
if rtype not in TYPES:
    bad("response_type %r outside the enum" % rtype)

if not isinstance(envelope["request_id"], str) or not envelope["request_id"]:
    bad("request_id is not a non-empty string")

for key in ("assumptions", "warnings"):
    if not isinstance(envelope[key], list):
        bad("%s is not an array" % key)
for entry in envelope["assumptions"]:
    if not isinstance(entry, dict) or not entry.get("what") or not entry.get("why"):
        bad("an assumptions[] entry lacks what or why")
for entry in envelope["warnings"]:
    if not isinstance(entry, dict) or not entry.get("message"):
        bad("a warnings[] entry lacks message")

payload = envelope["payload"]
if not isinstance(payload, dict):
    bad("payload is not an object")

document = None

if rtype == "problem_spec_candidate":
    if set(payload) != {"document"}:
        bad("problem_spec_candidate payload must be exactly {document}")
    document = payload["document"]
    if not isinstance(document, dict):
        bad("payload.document is not an object")
    if document.get("schemaVersion") != "pf.problem_definition.v1":
        bad("schemaVersion is %r, not pf.problem_definition.v1"
            % document.get("schemaVersion"))

elif rtype == "patch_candidate":
    if set(payload) != {"document"}:
        bad("patch_candidate payload must be exactly {document}")
    update = payload["document"]
    if not isinstance(update, dict):
        bad("payload.document is not an object")
    if update.get("schemaVersion") != "pf.problem_update.v1":
        bad("schemaVersion is %r, not pf.problem_update.v1"
            % update.get("schemaVersion"))
    if not base_path:
        sys.stdout.write("OK\t%s\tno-base\n" % rtype)
        sys.exit(0)
    try:
        with open(base_path, "rb") as fh:
            base = json.load(fh)
    except Exception as exc:
        bad("base document unreadable: %s" % str(exc)[:100])
    mode = (update.get("update") or {}).get("mode")
    body = update.get("payload")
    try:
        document = apply_update(base, mode, body)
    except Exception as exc:
        sys.stdout.write("OK\t%s\tapply-failed: %s\n"
                         % (rtype, str(exc).replace("\t", " ")[:100]))
        sys.exit(0)

elif rtype in ("clarification_request", "unsupported"):
    if rtype == "clarification_request":
        questions = payload.get("questions")
        if not isinstance(questions, list) or not (1 <= len(questions) <= 5):
            bad("clarification_request needs 1 to 5 questions")
        for q in questions:
            for field in ("question_id", "question", "why_it_matters",
                          "suggested_default", "blocking"):
                if field not in q:
                    bad("a question lacks %s" % field)
    else:
        for field in ("requested", "detail"):
            if not payload.get(field):
                bad("unsupported payload lacks %s" % field)
    sys.stdout.write("OK\t%s\tno-document\n" % rtype)
    sys.exit(0)

with open(doc_out, "w") as fh:
    json.dump(document, fh, indent=2)
    fh.write("\n")
sys.stdout.write("OK\t%s\tdocument\n" % rtype)
PYENV
}

# RFC 6902 / RFC 7396 application.  The checker above imports it by name off
# PYTHONPATH rather than carrying its own copy, so this script holds exactly ONE
# implementation of patch application -- which is what the corpus's patch golden
# is checked against and what a second copy would drift from.
cat > "$WORK/patchlib.py" <<'PYPATCH'
import copy

def _resolve(doc, tokens):
    node = doc
    for token in tokens:
        token = token.replace("~1", "/").replace("~0", "~")
        if isinstance(node, list):
            node = node[int(token)]
        else:
            node = node[token]
    return node

def _split(path):
    if path == "":
        return []
    if not path.startswith("/"):
        raise ValueError("pointer %r does not start with /" % path)
    return path[1:].split("/")

def _set(doc, tokens, value, op):
    if not tokens:
        raise ValueError("cannot %s the whole document" % op)
    parent = _resolve(doc, tokens[:-1])
    last = tokens[-1].replace("~1", "/").replace("~0", "~")
    if isinstance(parent, list):
        if last == "-":
            parent.append(value)
            return
        index = int(last)
        if op == "add":
            parent.insert(index, value)
        else:
            parent[index] = value
        return
    if op == "replace" and last not in parent:
        raise ValueError("replace at absent pointer /%s" % "/".join(tokens))
    parent[last] = value

def _remove(doc, tokens):
    parent = _resolve(doc, tokens[:-1])
    last = tokens[-1].replace("~1", "/").replace("~0", "~")
    if isinstance(parent, list):
        parent.pop(int(last))
    else:
        del parent[last]

def _merge(target, patch):
    if not isinstance(patch, dict):
        return copy.deepcopy(patch)
    if not isinstance(target, dict):
        target = {}
    for key, value in patch.items():
        if value is None:
            target.pop(key, None)
        else:
            target[key] = _merge(target.get(key), value)
    return target

def apply_update(base, mode, body):
    doc = copy.deepcopy(base)
    if mode == "replace":
        if not isinstance(body, dict):
            raise ValueError("replace payload is not an object")
        return copy.deepcopy(body)
    if mode == "merge_patch":
        return _merge(doc, body)
    if mode == "json_patch":
        if not isinstance(body, list):
            raise ValueError("json_patch payload is not an array")
        for operation in body:
            op = operation.get("op")
            tokens = _split(operation.get("path", ""))
            if op in ("add", "replace"):
                _set(doc, tokens, copy.deepcopy(operation.get("value")), op)
            elif op == "remove":
                _remove(doc, tokens)
            elif op == "copy":
                _set(doc, tokens,
                     copy.deepcopy(_resolve(doc, _split(operation["from"]))), "add")
            elif op == "move":
                source = _split(operation["from"])
                value = copy.deepcopy(_resolve(doc, source))
                _remove(doc, source)
                _set(doc, tokens, value, "add")
            elif op == "test":
                if _resolve(doc, tokens) != operation.get("value"):
                    raise ValueError("test failed at %s" % operation.get("path"))
            else:
                raise ValueError("unknown op %r" % op)
        return doc
    raise ValueError("unknown update mode %r" % mode)
PYPATCH

# The checker needs apply_update in its namespace; PYTHONPATH is how it gets it.
export PYTHONPATH="$WORK${PYTHONPATH:+:$PYTHONPATH}"

#---------------------------------------------------------------------------
# THE SWEEP.
#---------------------------------------------------------------------------
# THE CODE SET OF ONE REPORT.
#
# The CAUSE TOKEN IS PART OF THE CODE HERE, and that is EXPECTED.tsv's own
# discipline rather than an embellishment: three of the corpus's eleven
# adversarials share `zimpl.compile_failed` and only the cause says which of the
# reviewer's four classifier branches fired.  A histogram keyed on the code alone
# would collapse a syntax error, an unresolved include and an unresolved data
# file into one bar and lose the only thing that distinguishes them.
firstCodes() {
  /usr/bin/grep -E '^(error|warning) \[[a-z_.]+\]' "$1" 2>/dev/null \
    | sed -E 's/^(error|warning) \[([a-z_.]+)\].*[[:space:]]cause=([a-z_]+).*$/\2(\3)/; t
              s/^(error|warning) \[([a-z_.]+)\].*$/\2/' \
    | sort -u
}

attemptCount=0
while IFS= read -r envelope; do
  [ -n "$envelope" ] || continue
  attemptCount=$((attemptCount+1))

  requestDir="$(dirname "$envelope")"
  request="$(basename "$requestDir")"
  mode="$(basename "$(dirname "$requestDir")")"
  generator="$(basename "$(dirname "$(dirname "$requestDir")")")"
  attemptName="$(basename "$envelope" .json)"
  round="$(printf '%s' "$attemptName" | sed -E 's/^attempt0*([0-9]+)$/\1/')"
  case "$round" in ''|*[!0-9]*) round=1 ;; esac

  stage="$WORK/stage/$generator/$mode/$request/$attemptName"
  mkdir -p "$stage"
  doc="$stage/doc.json"

  base=""
  [ -f "$requestDir/base.document.json" ] && base="$requestDir/base.document.json"

  envVerdict="$(envelopeCheck "$envelope" "$doc" "$base")"
  envStatus="$(printf '%s' "$envVerdict" | cut -f1)"
  envType="$(printf '%s' "$envVerdict" | cut -f2)"
  envNote="$(printf '%s' "$envVerdict" | cut -f3)"

  codec="skip"; deep="skip"; codes=""
  reportSeen="no"
  [ -f "$requestDir/$attemptName.report.txt" ] && reportSeen="yes"

  if [ "$envStatus" = "OK" ] && [ "$envNote" = "document" ] && [ -f "$doc" ]; then
    "$PF_APP" --problem "$doc" --source-root "$stage" --dry-run \
        > "$stage/codec.log" 2>&1
    [ "$?" = 0 ] && codec="valid" || codec="refused"

    "$PF_APP" --problem "$doc" --source-root "$stage" --dry-run --deep \
        > "$stage/deep.log" 2>&1
    [ "$?" = 0 ] && deep="valid" || deep="refused"

    codes="$(firstCodes "$stage/deep.log" | tr '\n' ',' | sed 's/,$//')"
    [ "$codec" = "refused" ] && \
      codes="$(firstCodes "$stage/codec.log" | tr '\n' ',' | sed 's/,$//')"
  fi

  # EVERY COLUMN IS NON-EMPTY, and that is required rather than tidy: `read`
  # with IFS=$'\t' collapses runs of tabs, because tab is an IFS WHITESPACE
  # character -- so an empty column would shift every column after it and the
  # agreement pass would be handed the wrong staging directory.  A `-` stands
  # for "no codes" and the summary treats it as empty.
  printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' \
      "$generator" "$mode" "$request" "$round" \
      "$envStatus" "$envType" "$envNote" \
      "$codec" "$deep" "${codes:--}" "$reportSeen" "$stage" >> "$RECORDS"

  printf '%-14s %-18s %-34s %-9s env=%-4s codec=%-8s deep=%-8s %s\n' \
      "$generator" "$mode" "$request" "$attemptName" \
      "$envStatus" "$codec" "$deep" "${codes:-}"
done <<EOF
$(find "$CANDIDATES" -mindepth 4 -maxdepth 4 -name 'attempt*.json' | sort)
EOF

if [ "$attemptCount" = 0 ]; then
  echo
  echo "score.sh: no attempts found under $CANDIDATES" >&2
  echo "score.sh: expected <generator>/<mode>/<request>/attemptN.json" >&2
  exit 1
fi

#---------------------------------------------------------------------------
# THE AGREEMENT PASS.  One run per REQUEST, on its FIRST deep-valid attempt.
# It starts a private constellation and is therefore opt-in.
#---------------------------------------------------------------------------
AGREEMENTS="$WORK/agree.tsv"
: > "$AGREEMENTS"
if [ "$AGREE" = 1 ]; then
  if [ ! -x "$RUN_DOCUMENT" ] && [ ! -f "$RUN_DOCUMENT" ]; then
    echo
    echo "score.sh: --agree asked for but $RUN_DOCUMENT is missing; skipping" >&2
  else
    echo
    echo "--- agreement pass ---"
    while IFS=$'\t' read -r generator mode request round envStatus envType envNote codec deep codes reportSeen stage; do
      [ "$deep" = "valid" ] || continue
      key="$generator/$mode/$request"
      /usr/bin/grep -qF "$(printf '%s\t' "$key")" "$AGREEMENTS" 2>/dev/null && continue

      expectFlag=()
      oracleFile="$CANDIDATES/$generator/$mode/$request/oracle.txt"
      if [ -f "$oracleFile" ]; then
        expectFlag=(--expect "$(head -1 "$oracleFile" | tr -d '[:space:]')")
      fi

      bash "$RUN_DOCUMENT" --problem "$stage/doc.json" --source-root "$stage" \
          "${expectFlag[@]}" --agree > "$stage/agree.log" 2>&1
      rc=$?
      verdict="$(sed -n -E 's/.*monolith=[^ ]+ solver=([a-z]+) agree=(yes|no).*/\2/p' \
                 "$stage/agree.log" | head -1)"
      [ -n "$verdict" ] || verdict="$(sed -n -E 's/.*monolith=none.*agree=(skip).*/\1/p' \
                 "$stage/agree.log" | head -1)"
      [ -n "$verdict" ] || verdict="norun"
      printf '%s\t%s\t%s\t%s\n' "$key" "$round" "$verdict" "$rc" >> "$AGREEMENTS"
      printf '%-14s %-18s %-34s attempt%-3s agree=%s (rc=%s)\n' \
          "$generator" "$mode" "$request" "$round" "$verdict" "$rc"
    done < "$RECORDS"
  fi
fi

#---------------------------------------------------------------------------
# THE TABLE, THE HISTOGRAM, AND summary.md.
#---------------------------------------------------------------------------
python3 - "$RECORDS" "$AGREEMENTS" "$OUT" "$MAX_ROUNDS" "$AGREE" "$CANDIDATES" <<'PYSUM'
import sys, collections, io

records_path, agree_path, out_path, max_rounds, agree_on, candidates = sys.argv[1:7]
max_rounds = int(max_rounds)
agree_on = agree_on == "1"

rows = []
with open(records_path) as fh:
    for line in fh:
        parts = line.rstrip("\n").split("\t")
        if len(parts) < 12:
            continue
        rows.append(dict(zip(
            ["generator", "mode", "request", "round", "env", "type", "note",
             "codec", "deep", "codes", "report", "stage"], parts)))

agreements = {}
try:
    with open(agree_path) as fh:
        for line in fh:
            parts = line.rstrip("\n").split("\t")
            if len(parts) >= 3:
                agreements[parts[0]] = parts[2]
except IOError:
    pass

cells = collections.OrderedDict()
for row in rows:
    key = (row["generator"], row["mode"])
    cells.setdefault(key, {})
    cells[key].setdefault(row["request"], []).append(row)

histogram = collections.Counter()
per_cell_histogram = collections.defaultdict(collections.Counter)
for row in rows:
    for code in [c for c in row["codes"].split(",") if c and c != "-"]:
        histogram[code] += 1
        per_cell_histogram[(row["generator"], row["mode"])][code] += 1

out = io.StringIO()
out.write("# Authoring evaluation: scored summary\n\n")
out.write("*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*\n\n")
out.write("Produced by `tools/authoring_eval/score.sh` over `%s`.\n" % candidates)
out.write("**No model was called by this script or by anything under this "
          "repository.** The envelopes were produced by humans running the "
          "protocol in `docs/authoring/evaluation_protocol.md`.\n\n")

header = ("| generator | mode | N | envelope-valid | first-pass codec | "
          "first-pass deep | attempts to deep (mean) | FAIL at %d | agree=yes |"
          % max_rounds)
divider = "|---|---|---|---|---|---|---|---|---|"

table_lines = [header, divider]
totals = dict(n=0, env=0, codec1=0, deep1=0, fail=0, agree=0, reached=0, rounds=0.0)

for (generator, mode), requests in cells.items():
    n = len(requests)
    env_ok = codec_first = deep_first = failed = agreed = reached = 0
    rounds_sum = 0.0
    for request, attempts in requests.items():
        attempts.sort(key=lambda r: int(r["round"]))
        first = attempts[0]
        if first["env"] == "OK":
            env_ok += 1
        if first["codec"] == "valid":
            codec_first += 1
        if first["deep"] == "valid":
            deep_first += 1
        winner = next((a for a in attempts if a["deep"] == "valid"), None)
        if winner is not None:
            reached += 1
            rounds_sum += int(winner["round"])
        else:
            failed += 1
        if agreements.get("%s/%s/%s" % (generator, mode, request)) == "yes":
            agreed += 1
    mean = ("%.2f" % (rounds_sum / reached)) if reached else "--"
    table_lines.append("| `%s` | `%s` | %d | %d | %d | %d | %s | %d | %s |" % (
        generator, mode, n, env_ok, codec_first, deep_first, mean, failed,
        (str(agreed) if agree_on else "not run")))
    totals["n"] += n; totals["env"] += env_ok
    totals["codec1"] += codec_first; totals["deep1"] += deep_first
    totals["fail"] += failed; totals["agree"] += agreed
    totals["reached"] += reached; totals["rounds"] += rounds_sum

mean_all = ("%.2f" % (totals["rounds"] / totals["reached"])) if totals["reached"] else "--"
table_lines.append("| **ALL** | | **%d** | **%d** | **%d** | **%d** | **%s** | **%d** | **%s** |"
                   % (totals["n"], totals["env"], totals["codec1"], totals["deep1"],
                      mean_all, totals["fail"],
                      str(totals["agree"]) if agree_on else "not run"))

out.write("## The table\n\n")
out.write("\n".join(table_lines))
out.write("\n\n")
out.write("* **N** -- requests attempted in this cell.\n")
out.write("* **envelope-valid** / **first-pass codec** / **first-pass deep** -- "
          "counted on `attempt1` only. A request repaired into validity is not "
          "a first-pass pass.\n")
out.write("* **attempts to deep** -- the mean round number of the FIRST "
          "deep-valid attempt, over the requests that reached one. `--` when "
          "none did.\n")
out.write("* **FAIL at %d** -- requests with no deep-valid attempt within %d "
          "rounds.\n" % (max_rounds, max_rounds))
out.write("* **agree=yes** -- requests whose first deep-valid attempt ran end to "
          "end and agreed with its own monolith. Only populated with `--agree`.\n\n")

out.write("## The code histogram\n\n")
if not histogram:
    out.write("No code was reported by any attempt.\n\n")
else:
    widest = max(len(c) for c in histogram)
    tallest = max(histogram.values())
    out.write("```\n")
    for code, count in sorted(histogram.items(), key=lambda kv: (-kv[1], kv[0])):
        bar = "#" * max(1, int(round(40.0 * count / tallest)))
        out.write("%-*s  %4d  %s\n" % (widest, code, count, bar))
    out.write("```\n\n")
    out.write("Counted **per attempt**, over every attempt of every request: an "
              "attempt refused twice with one code counts once, and a code that "
              "survives three repairs counts three times. `coverage.*` entries "
              "are advisories and change no exit status.\n\n")

if len(per_cell_histogram) > 1 and histogram:
    out.write("### By generator and mode\n\n")
    for (generator, mode), counter in per_cell_histogram.items():
        if not counter:
            continue
        out.write("* `%s` / `%s`: %s\n" % (
            generator, mode,
            ", ".join("`%s` x%d" % (c, n)
                      for c, n in sorted(counter.items(), key=lambda kv: (-kv[1], kv[0])))))
    out.write("\n")

out.write("## What these numbers do NOT say\n\n")
out.write("* **`deep-valid` is compile-and-stage, not solve.** It says every "
          "unit compiled and the authoring conventions hold. It says nothing "
          "about arithmetic.\n")
out.write("* **`agree=yes` says the decomposition solved the problem the "
          "candidate WROTE.** It does not say the candidate wrote the problem "
          "the request MEANT. Only the hand oracle in the request file says "
          "that, and only where one is derivable.\n")
out.write("* **A `FAIL at %d` is a fact about this pack, this build and these "
          "requests**, not a ranking of models.\n" % max_rounds)
out.write("* **The fed-back reports are recorded and not read here.** "
          "`attemptN.report.txt` exists so the run is reconstructible; this "
          "script does not parse it.\n")

with open(out_path, "w") as fh:
    fh.write(out.getvalue())

sys.stdout.write("\n")
sys.stdout.write("\n".join(table_lines))
sys.stdout.write("\n\n")
if histogram:
    widest = max(len(c) for c in histogram)
    tallest = max(histogram.values())
    sys.stdout.write("code histogram (per attempt)\n")
    for code, count in sorted(histogram.items(), key=lambda kv: (-kv[1], kv[0])):
        bar = "#" * max(1, int(round(40.0 * count / tallest)))
        sys.stdout.write("  %-*s  %4d  %s\n" % (widest, code, count, bar))
else:
    sys.stdout.write("code histogram: empty -- no attempt reported a code\n")
sys.stdout.write("\nwrote %s\n" % out_path)
PYSUM
summaryStatus=$?
if [ "$summaryStatus" != 0 ]; then
  echo
  echo "RESULT: FAILED (the summary was not written to $OUT: the summarizer ended with status $summaryStatus)"
  exit 1
fi

echo
echo "RESULT: SCORED ($attemptCount attempt(s))"
exit 0
