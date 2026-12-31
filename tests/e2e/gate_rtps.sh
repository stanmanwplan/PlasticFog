#!/usr/bin/env bash
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# gate_rtps.sh -- THE RTPS GATE: the release gate's fifteen BHS rungs under the
# product's discovery form, against the corpus's own fixtures.
#
# WHY. The fixtures (tests/fixtures/bhs/RESULTS.jsonl) were recorded under
# repository discovery, and the fifteen rungs every release is gated on ran
# under it too. The product's default discovery form is RTPS
# (pf.transport.discovery, docs/configuration/transport_and_hosting.md): this
# script runs the SAME fifteen rungs, through the same runner
# (tests/tools/bhs/run_config.sh), under RTPS discovery with unicast SPDP
# peers -- every endpoint pinned to one address of this host, the form that
# also hosts across hosts -- and compares each rung with its fixture row
# field for field: outcome, status, objective_dist, objective_oracle,
# objective_hand, leaks, the refusal codes, kind and depth. So the product
# form is gated, and the repository form is not the only one.
#
#   tests/e2e/gate_rtps.sh [--address A] [--domain N] [--cap S] [--outdir DIR]
#                          [--only CONFIG_ID]... [--multicast] [--repository]
#
#   --address A    the address of THIS host the run is pinned to (default
#                  127.0.0.1); it is the one line of the peers file.
#   --multicast    RTPS discovery with no peers file (multicast SPDP).
#   --repository   the same fifteen under the repository (PF_BHS_PORT, default
#                  12360): the fixtures' own form, for a like-with-like run.
#   --only ID      run that rung only (repeatable).
#
# Prints one `RUNG <id> PASS|FAIL ...` line per rung and
# `gate_rtps: <n> of <m> rungs identical to the fixtures (<form>)`.
# Exit 0 when every rung is identical, 1 otherwise, 2 on a usage error.
# It sets no test hook and no key but the discovery form's.

set -uo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
FIXTURES="$REPO_ROOT/tests/fixtures/bhs/RESULTS.jsonl"
RUNGS=(d3-dwdw-symphony d4-dwdw-symphony d5-dwdw-symphony d6-dwdw-symphony
       probe-d3-narrow-bottom probe-d4-narrow-bottom d4-dwdw-highs
       d2-dw-leaf-cbc d2-dw-leaf-highs d2-dw-leaf-symphony
       d2-ben-cbc-clp d2-ben-cbc-highs d2-ben-clp-clp d2-ben-highs-clp d2-ben-highs-highs)
ADDRESS=127.0.0.1
DOMAIN="${PF_BHS_DOMAIN:-260}"
CAP=400
OUTDIR=""
FORM=peers
ONLY=()

while [ $# -gt 0 ]; do
  case "$1" in
    --address)    ADDRESS="${2:-}"; shift 2 ;;
    --domain)     DOMAIN="${2:-}"; shift 2 ;;
    --cap)        CAP="${2:-}"; shift 2 ;;
    --outdir)     OUTDIR="${2:-}"; shift 2 ;;
    --only)       ONLY+=("${2:-}"); shift 2 ;;
    --multicast)  FORM=multicast; shift ;;
    --repository) FORM=repository; shift ;;
    -h|--help)    sed -n '8,37p' "${BASH_SOURCE[0]}" >&2; exit 2 ;;
    *) echo "gate_rtps.sh: unknown argument '$1'" >&2; exit 2 ;;
  esac
done
[ -s "$FIXTURES" ] || { echo "gate_rtps.sh: no fixtures at $FIXTURES" >&2; exit 2; }
[ "${#ONLY[@]}" -gt 0 ] && RUNGS=("${ONLY[@]}")
[ -n "$OUTDIR" ] || OUTDIR="$REPO_ROOT/tests/e2e/.runs/$(date -u +%Y%m%dT%H%M%SZ)-gate-rtps"
mkdir -p "$OUTDIR" || exit 1
OUTDIR="$(cd "$OUTDIR" && pwd)"

export PF_BHS_DOMAIN="$DOMAIN"
case "$FORM" in
  peers)
    # one host: its address and room for the deepest rung's participants (the product adds its own margin)
    printf '# gate_rtps.sh: this host, pinned to %s\n%s 32\n' "$ADDRESS" "$ADDRESS" > "$OUTDIR/peers.txt"
    export PF_BHS_DISCOVERY=rtps PF_BHS_PEERS="$OUTDIR/peers.txt"
    FORMTEXT="RTPS discovery, unicast SPDP peers at $ADDRESS, domain $DOMAIN" ;;
  multicast)
    export PF_BHS_DISCOVERY=rtps; unset PF_BHS_PEERS
    FORMTEXT="RTPS discovery, multicast SPDP, domain $DOMAIN" ;;
  repository)
    export PF_BHS_DISCOVERY=repository; unset PF_BHS_PEERS
    FORMTEXT="repository discovery, domain $DOMAIN, port ${PF_BHS_PORT:-12360}" ;;
esac

echo "gate_rtps: ${#RUNGS[@]} rung(s), $FORMTEXT, cap ${CAP}s, records under $OUTDIR"
same=0
for id in "${RUNGS[@]}"; do
  "${PF_E2E_RUNG_PRODUCER:-$REPO_ROOT/tests/tools/bhs/run_config.sh}" "$id" --cap "$CAP" --outdir "$OUTDIR" \
    > "$OUTDIR/gate_rtps.$id.stdout" 2>> "$OUTDIR/gate_rtps.stderr"
  producer_rc=$?
  line="$(tail -1 "$OUTDIR/gate_rtps.$id.stdout")"
  printf '%s\n' "$line" >> "$OUTDIR/RESULTS.gate_rtps.jsonl"
  verdict="$(python3 - "$FIXTURES" "$id" "$line" <<'PY'
import json, sys
fields = ("outcome", "status", "objective_dist", "objective_oracle", "objective_hand", "leaks",
          "refusal_code_expected", "refusal_code_got", "kind", "depth")
fixture = None
for row in open(sys.argv[1]):
    row = row.strip()
    if row:
        d = json.loads(row)
        if d.get("config_id") == sys.argv[2]:
            fixture = d
try:
    got = json.loads(sys.argv[3])
except Exception:
    got = None
if fixture is None:
    print("FAIL no fixture row for this config")
elif got is None:
    print("FAIL the runner printed no result line")
else:
    diffs = ["%s: %s -> %s" % (k, fixture.get(k), got.get(k)) for k in fields if fixture.get(k) != got.get(k)]
    head = "%s %s objective=%s oracle=%s wall_s=%s" % (got.get("outcome"), got.get("status"), got.get("objective_dist"),
                                                       got.get("objective_oracle"), got.get("wall_s"))
    print(("PASS " + head) if not diffs else ("FAIL " + head + " :: " + "; ".join(diffs)))
PY
)"
  # The producer's statuses are 0 (the outcome it expects) and 1 (another outcome: the fields above show it). Any
  # other status is the producer's own failure, and the rung fails whatever line it left.
  case "$producer_rc" in
    0|1) ;;
    *) verdict="FAIL ${verdict#* } :: the producer ended with status $producer_rc" ;;
  esac
  echo "RUNG $id $verdict"
  case "$verdict" in PASS*) same=$((same + 1)) ;; esac
done
echo "gate_rtps: $same of ${#RUNGS[@]} rungs identical to the fixtures ($FORMTEXT)"
[ "$same" = "${#RUNGS[@]}" ]
