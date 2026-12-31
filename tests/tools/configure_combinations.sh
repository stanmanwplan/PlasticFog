#!/usr/bin/env bash
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# configure_combinations.sh -- EVERY COMBINATION OF THE TEST OPTIONS CONFIGURES.
#
# The four test options (PF_BUILD_UNIT_TESTS, PF_BUILD_PROBLEM_INPUT_TESTS,
# PF_BUILD_REGDB_TESTS, PF_BUILD_TEST_TOOLS) are independent switches, and a
# block of CMakeLists.txt that names a target another option defines stops the
# configure wherever that option is off. This configures the tree under each of
# the sixteen combinations, each into a scratch build directory of its own
# (removed on exit), with the generator and the compilers of the build that
# registered it, and prints one line per combination.
#
#   tests/tools/configure_combinations.sh <cmake> <source dir> <generator> <c compiler> <c++ compiler>
#
# Exit 0 when all sixteen configure; 1 otherwise, each failure with its first
# CMake error.

set -uo pipefail
CMAKE="${1:-}"; SOURCE="${2:-}"; GENERATOR="${3:-}"; CC_PATH="${4:-}"; CXX_PATH="${5:-}"
if [ ! -x "$CMAKE" ] || [ ! -f "$SOURCE/CMakeLists.txt" ] || [ -z "$GENERATOR" ]; then
  echo "configure_combinations.sh: usage: configure_combinations.sh <cmake> <source dir> <generator> <c compiler> <c++ compiler>" >&2
  exit 2
fi
T="$(mktemp -d)"; trap 'rm -rf "$T"' EXIT
on() { if [ "$1" -ne 0 ]; then echo ON; else echo OFF; fi; }
fails=0
for mask in $(seq 0 15); do
  unit=$(on $((mask & 1))); input=$(on $((mask & 2))); regdb=$(on $((mask & 4))); tools=$(on $((mask & 8)))
  dir="$T/c$mask"
  "$CMAKE" -S "$SOURCE" -B "$dir" -G "$GENERATOR" -DCMAKE_BUILD_TYPE=Debug \
      ${CC_PATH:+-DCMAKE_C_COMPILER="$CC_PATH"} ${CXX_PATH:+-DCMAKE_CXX_COMPILER="$CXX_PATH"} \
      -DPF_BUILD_UNIT_TESTS="$unit" -DPF_BUILD_PROBLEM_INPUT_TESTS="$input" \
      -DPF_BUILD_REGDB_TESTS="$regdb" -DPF_BUILD_TEST_TOOLS="$tools" > "$T/c$mask.log" 2>&1
  rc=$?
  options="unit tests $unit, problem-input tests $input, register tests $regdb, test tools $tools"
  if [ "$rc" -eq 0 ]; then
    echo "ok    $options"
  else
    echo "FAIL  $options: $(grep -m1 -A2 'CMake Error' "$T/c$mask.log" | tr -s ' \n' ' ' | cut -c1-240)"
    fails=$((fails + 1))
  fi
  rm -rf "$dir"
done
if [ "$fails" -eq 0 ]; then
  echo "PASS: all 16 combinations of the test options configure"
  exit 0
fi
echo "FAIL: $fails of 16 combinations of the test options do not configure"
exit 1
