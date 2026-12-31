#!/usr/bin/env bash
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# config_parity.sh -- THE HARNESS READS THE PRODUCT'S KEYS THE PRODUCT'S WAY.
#
# tests/e2e/lib.sh carries a copy of three things the product defines, because
# a shell harness cannot include a header: the configuration keys and their
# defaults (pf_Config.h), the RTPS discovery file's text (pf_TransportRtps.h)
# and -- in tests/e2e/pair_preflight.py -- the pair pre-flight's rule
# (pf_PairPreflight.h). A copy that drifted would be a harness measuring a
# different product. This holds the three equal:
#
#   1. every key lib.sh names is a key of the product with the same default,
#      and the product names no key lib.sh lacks;
#   2. the retired variables lib.sh warns of are among the product's;
#   3. the RTPS discovery file lib.sh writes equals the product's byte for
#      byte, in the multicast form and in the unicast-peers form;
#   4. one socket table judged by pair_preflight.py and by the product's rule
#      gives the same verdict for every pair.
#
#   tests/tools/config_parity.sh <path to pf_Config_Tests>
#
# Prints ok / FAIL lines; exit 0 when every one is ok.

set -uo pipefail
REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
BIN="${1:-}"
[ -x "$BIN" ] || { echo "config_parity.sh: usage: config_parity.sh <pf_Config_Tests>" >&2; exit 2; }
. "$REPO_ROOT/tests/e2e/lib.sh"
T="$(mktemp -d)"; trap 'rm -rf "$T"' EXIT
fails=0
ok()  { echo "ok    $*"; }
bad() { echo "FAIL  $*"; fails=$((fails + 1)); }

# 1. the keys and their defaults
unset PF_CONFIG
"$BIN" --dump > "$T/product.keys"
pf_lib_key_names | while read -r k; do printf '%s=%s\n' "$k" "$(pf_lib_key_default "$k")"; done > "$T/harness.keys"
if cmp -s "$T/product.keys" "$T/harness.keys"; then ok "the keys and defaults: lib.sh's table equals pf_Config.h's ($(wc -l < "$T/product.keys") keys)"
else bad "the keys and defaults differ:"; diff "$T/product.keys" "$T/harness.keys" | sed 's/^/        /'; fi
while IFS='=' read -r k v; do
  [ "$(pf_lib_key "$k")" = "$v" ] || bad "pf_lib_key $k answers '$(pf_lib_key "$k")' with PF_CONFIG unset, the default is '$v'"
done < "$T/product.keys"
if [ "$(PF_CONFIG='pf.hosting.model_wait_s=7;pf.transport.discovery=repository' pf_lib_key pf.hosting.model_wait_s)" = 7 ] \
   && [ "$(PF_CONFIG='pf.hosting.model_wait_s=7;pf.transport.discovery=repository' pf_lib_discovery_for 0)" = repository ] \
   && [ "$(pf_lib_discovery_for 0)" = rtps ] && [ "$(pf_lib_discovery_for 1)" = repository ] \
   && [ "$(PF_CONFIG='pf.transport.discovery=rtps' pf_lib_discovery_for 1)" = rtps ]; then
  ok "PF_CONFIG and the discovery rule: the key when set, the repository when a port is named, else rtps"
else bad "PF_CONFIG or the discovery rule reads differently in lib.sh"; fi
printf 'pf.hosting.ready_timeout_s=5   # a comment\n\npf.gate.results_match_wait_s=0\n' > "$T/keys.cfg"
if [ "$(PF_CONFIG="@$T/keys.cfg" pf_lib_key pf.hosting.ready_timeout_s)" = 5 ] && [ "$(PF_CONFIG="@$T/keys.cfg" pf_lib_key pf.gate.results_match_wait_s)" = 0 ]; then
  ok "PF_CONFIG=@file: one key=value per line, # comments"
else bad "PF_CONFIG=@file reads differently in lib.sh"; fi

# 2. the retired variables
"$BIN" --retired | sort > "$T/product.retired"
pf_lib_retired_rows | cut -d'|' -f1 | sort > "$T/harness.retired"
missing="$(comm -3 "$T/product.retired" "$T/harness.retired" | tr -d '\t' | tr '\n' ' ')"
if [ -z "$missing" ] && [ -s "$T/harness.retired" ]; then ok "the retired variables lib.sh reads from pf_Config.h's table ($(wc -l < "$T/harness.retired")) are the product's ($(wc -l < "$T/product.retired")), both ways"
else bad "lib.sh's reading of the retired table and the product's differ: ${missing:-nothing read}"; fi

# 3. the RTPS discovery file, both forms
"$BIN" --rtps-ini 440 2 1 - > "$T/product.multicast.ini"
pf_lib_rtps_ini "$T/harness.multicast.ini" 440 2 1
if cmp -s "$T/product.multicast.ini" "$T/harness.multicast.ini"; then ok "the RTPS file, multicast form: byte for byte ($(wc -c < "$T/product.multicast.ini") bytes)"
else bad "the RTPS file's multicast form differs"; diff "$T/product.multicast.ini" "$T/harness.multicast.ini" | sed 's/^/        /'; fi
printf '# two hosts\n198.51.100.3 41\n198.51.100.4 44   # the second\n' > "$T/peers.txt"
"$BIN" --rtps-ini 440 2 1 198.51.100.3 "$T/peers.txt" > "$T/product.peers.ini"
pf_lib_rtps_ini "$T/harness.peers.ini" 440 2 1 198.51.100.3 "$T/peers.txt"
if cmp -s "$T/product.peers.ini" "$T/harness.peers.ini"; then ok "the RTPS file, unicast-peers form: byte for byte ($(wc -c < "$T/product.peers.ini") bytes, $(/usr/bin/grep -a '^SpdpSendAddrs=' "$T/product.peers.ini" | tr ',' '\n' | wc -l) peer addresses)"
else bad "the RTPS file's unicast-peers form differs"; diff "$T/product.peers.ini" "$T/harness.peers.ini" | cut -c1-200 | sed 's/^/        /'; fi
printf '198.51.100.3 110\n198.51.100.4 110\n' > "$T/many.txt"
if ! "$BIN" --rtps-ini 440 2 1 198.51.100.3 "$T/many.txt" > /dev/null 2>&1 && ! pf_lib_rtps_ini "$T/x.ini" 440 2 1 198.51.100.3 "$T/many.txt" 2> /dev/null; then
  ok "a peers line the configuration reader would cut (244 addresses) is refused by both"
else bad "a peers line over 4,095 characters is not refused by both"; fi

# 4. the pair rule: one socket table, two judges
mkdir -p "$T/w/hostmap"
cat > "$T/doc.json" <<'DOC'
{"topology": {"boundaries": {"b1": {"parentNodeId": "root", "childNodeId": "leaf1"},
                             "b2": {"parentNodeId": "root", "childNodeId": "leaf2"},
                             "b3": {"parentNodeId": "root", "childNodeId": "mid"},
                             "b4": {"parentNodeId": "mid", "childNodeId": "leaf3"}}}}
DOC
printf 'SERVICE=rmp\t1038\troot\tpriceMaster\tm\t0\nSERVICE=rmp2\t1048\tmid\tpriceMaster\tm\t1\nSERVICE=sub1\t10058\tleaf1\tpriceSubproblem\tm\t1\nSERVICE=sub2\t10048\tleaf2\tpriceSubproblem\tm\t1\nSERVICE=sub3\t10038\tleaf3\tpriceSubproblem\tm\t2\n' > "$T/plan.txt"
printf 'ovr 50\nrmp 100\nrmp2 150\nsub1 200\nsub2 300\nsub3 400\n' > "$T/w/pids"
cat > "$T/w/hostmap/local.sockets" <<'SS'
LISTEN 0      5      198.51.100.3:45000     0.0.0.0:*     users:(("pf_OvrService",pid=50,fd=30))
ESTAB  0      0      198.51.100.3:46100     198.51.100.3:45001 users:(("pf_OvrService",pid=50,fd=31))
ESTAB  0      0      198.51.100.3:46101     198.51.100.3:45005 users:(("pf_OvrService",pid=50,fd=32))
ESTAB  0      0      198.51.100.3:46102     198.51.100.3:45002 users:(("pf_OvrService",pid=50,fd=33))
ESTAB  0      0      198.51.100.3:46103     198.51.100.3:45004 users:(("pf_OvrService",pid=50,fd=34))
ESTAB  0      0      198.51.100.3:46110     198.51.100.3:45000 users:(("pf_RmpService",pid=100,fd=40))
ESTAB  0      0      198.51.100.3:46111     198.51.100.3:45000 users:(("pf_RmpService",pid=150,fd=40))
ESTAB  0      0      198.51.100.3:46112     198.51.100.3:45000 users:(("pf_SubService",pid=200,fd=40))
ESTAB  0      0      198.51.100.3:46113     198.51.100.3:45000 users:(("pf_SubService",pid=300,fd=40))
ESTAB  0      0      198.51.100.3:46114     198.51.100.3:45000 users:(("pf_SubService",pid=400,fd=40))
LISTEN 0      5      198.51.100.3:45001     0.0.0.0:*     users:(("pf_RmpService",pid=100,fd=30))
LISTEN 0      5      198.51.100.3:45005     0.0.0.0:*     users:(("pf_RmpService",pid=150,fd=30))
LISTEN 0      5      198.51.100.3:45002     0.0.0.0:*     users:(("pf_SubService",pid=200,fd=30))
LISTEN 0      5      198.51.100.3:45003     0.0.0.0:*     users:(("pf_SubService",pid=300,fd=30))
LISTEN 0      5      198.51.100.3:45004     0.0.0.0:*     users:(("pf_SubService",pid=400,fd=30))
ESTAB  0      0      198.51.100.3:46000     198.51.100.3:45002 users:(("pf_RmpService",pid=100,fd=31))
ESTAB  0      0      198.51.100.3:46001     198.51.100.3:45001 users:(("pf_SubService",pid=200,fd=33))
ESTAB  0      0      198.51.100.3:46002     198.51.100.3:45001 users:(("pf_SubService",pid=300,fd=31))
ESTAB  0      0      198.51.100.3:46003     198.51.100.3:45005 users:(("pf_RmpService",pid=100,fd=36))
ESTAB  0      0      198.51.100.3:46004     198.51.100.3:45001 users:(("pf_RmpService",pid=150,fd=31))
ESTAB  0      0      198.51.100.3:46005     198.51.100.3:45004 users:(("pf_RmpService",pid=150,fd=32))
SS
python3 "$REPO_ROOT/tests/e2e/pair_preflight.py" "$T/doc.json" "$T/plan.txt" "$T/w" > "$T/py.out" 2>&1
{ echo "$(head -1 "$T/py.out")"; /usr/bin/grep -a '^MISSING' "$T/py.out" | sed -n 's/.*parent=\([a-z0-9]*\) .*child=\([a-z0-9]*\) .*lacks=\([a-z_]*\).*/\1:\2 \3/p' | sort; } > "$T/py.verdict"
# the same nine pairs by pid for the product's rule: the four boundaries -- root(100)-leaf1(200), root-leaf2(300),
# root-mid(150), mid-leaf3(400) -- and the OverallProblem service (50) with each of the five services
"$BIN" --ss-table "$T/w/hostmap/local.sockets" 100:200 100:300 100:150 150:400 50:100 50:150 50:200 50:300 50:400 > "$T/cxx.out"
complete="$(/usr/bin/grep -c ' complete$' "$T/cxx.out")"
{ echo "PAIRS total=9 complete=$complete missing=$((9 - complete))"
  /usr/bin/grep -v ' complete$' "$T/cxx.out" | sed -e 's/^100:300 /rmp:sub2 /' -e 's/^100:200 /rmp:sub1 /' -e 's/^100:150 /rmp:rmp2 /' -e 's/^150:400 /rmp2:sub3 /' \
      -e 's/^50:100 /ovr:rmp /' -e 's/^50:150 /ovr:rmp2 /' -e 's/^50:200 /ovr:sub1 /' -e 's/^50:300 /ovr:sub2 /' -e 's/^50:400 /ovr:sub3 /' | sort; } > "$T/cxx.verdict"
if cmp -s "$T/py.verdict" "$T/cxx.verdict" && [ "$complete" = 6 ]; then
  ok "the pair rule: pair_preflight.py and pf_PairPreflight.h give one verdict on one table ($(head -1 "$T/py.verdict"); $(sed -n '2,$p' "$T/py.verdict" | tr '\n' ';'))"
else bad "the pair rule's two copies disagree:"; echo "        python: $(tr '\n' ';' < "$T/py.verdict")"; echo "        product: $(tr '\n' ';' < "$T/cxx.verdict")"; fi

echo "config_parity: $fails failed"
[ "$fails" = 0 ]
