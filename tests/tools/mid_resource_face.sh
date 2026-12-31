#!/usr/bin/env bash
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# mid_resource_face.sh -- the harness for pf_MidResourceFace_Tests.
#
# The test binary is a real DDS participant, so it needs the same discovery every
# constellation lane needs: a DCPSInfoRepo of its own. This script gives it one
# on a PRIVATE port, runs the binary against it, and takes it down again -- so
# the lane leaves nothing behind and cannot be confused with a running
# constellation.
#
# It takes an InfoRepo port of its own (12377, outside run_document.sh's 12350
# default and outside the range the engine lanes walk) and the ctest entry is
# RUN_SERIAL, because two DDS lanes must not share a box. Both are the existing
# discipline, not a new one.
set -u

BIN="${1:?usage: mid_resource_face.sh <test binary> [inforepo port]}"
PORT="${2:-12377}"
WORKDIR="$(mktemp -d "${TMPDIR:-/tmp}/pf_mid_resource_face.XXXXXX")"
REPO_PID=""

cleanup() {
  if [ -n "$REPO_PID" ] && kill -0 "$REPO_PID" 2>/dev/null; then
    kill "$REPO_PID" 2>/dev/null
    # A bounded wait, then SIGKILL: an InfoRepo left running would hold the port
    # against the next run of this lane.
    for _ in $(seq 1 50); do
      kill -0 "$REPO_PID" 2>/dev/null || break
      sleep 0.1
    done
    kill -0 "$REPO_PID" 2>/dev/null && kill -9 "$REPO_PID" 2>/dev/null
  fi
  wait "$REPO_PID" 2>/dev/null
  rm -rf "$WORKDIR"
}
trap cleanup EXIT

( cd "$WORKDIR" && exec DCPSInfoRepo \
    -ORBListenEndpoints "iiop://localhost:$PORT" -o repo.ior ) \
  > "$WORKDIR/inforepo.out" 2> "$WORKDIR/inforepo.err" &
REPO_PID=$!

waited=0
while [ "$waited" -lt 150 ]; do
  [ -s "$WORKDIR/repo.ior" ] && break
  sleep 0.1
  waited=$((waited + 1))
done
if [ ! -s "$WORKDIR/repo.ior" ]; then
  echo "FAIL: DCPSInfoRepo never wrote a non-empty repo.ior on port $PORT"
  sed -n '1,40p' "$WORKDIR/inforepo.err" 2>/dev/null
  exit 1
fi

# Run from the work directory so the MPS files the test writes land there and
# are removed with it.
( cd "$WORKDIR" && exec "$BIN" -DCPSInfoRepo "localhost:$PORT" )
rc=$?
exit "$rc"
