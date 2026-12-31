#!/usr/bin/env bash
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# clock_rule.sh -- NO SOURCE OF THE PRODUCT NAMES std::chrono::steady_clock.
#
# pf_Clock.h's rule: every duration the services and the application measure
# is taken on pf_RawClock (CLOCK_MONOTONIC_RAW), because the adjusted clock's
# rate runs 1.3 to 5 per cent off for hours on the hosts this product
# runs on. One use of steady_clock in one record puts that record on
# another clock than its neighbours', silently. This test reads the product's
# sources (the repository's root *.cpp and *.h) and the unit tests that time
# them (tests/unit) and fails, naming each line, if one names steady_clock.
#
# Exempt, by name: pf_Clock.h (it states the rule) and
# tests/unit/pf_Clock_Tests.cpp (it measures one clock against the other).
# The stand-alone measuring tools under tests/tools keep their own stopwatch.
# The same test holds the unit tests to sleeping on the raw clock.
#
#   clock_rule.sh            run from anywhere; exit 0 clean, 1 with the lines

set -u
cd "$(dirname "${BASH_SOURCE[0]}")/../.." || exit 2

hits="$(grep -n 'steady_clock' -- *.cpp *.h tests/unit/*.cpp tests/unit/*.h tests/unit/*/*.cpp tests/unit/*/*.h 2>/dev/null \
          | grep -v -e '^pf_Clock\.h:' -e '^tests/unit/pf_Clock_Tests\.cpp:')"
files="$(ls -- *.cpp *.h tests/unit/*.cpp tests/unit/*/*.cpp 2>/dev/null | wc -l)"
uses="$(grep -o 'pf_RawClock' -- *.cpp *.h 2>/dev/null | grep -v '^pf_Clock\.h:' | wc -l)"

if [ -n "$hits" ]; then
  echo "FAIL  std::chrono::steady_clock is named outside pf_Clock.h; a duration must be taken on pf_RawClock:"
  printf '%s\n' "$hits"
  echo "RESULT: FAIL (clock rule, $(printf '%s\n' "$hits" | wc -l) line(s))"
  exit 1
fi
# A UNIT TEST SLEEPS ON THE SAME CLOCK (tests/unit/pf_TestSleep.h): a library sleep of N ms is less than N ms of the raw
# clock on a host whose adjusted clock runs fast, and a check "at least N ms have passed" then fails.
sleeps="$(grep -n -E 'this_thread::sleep_for|usleep *\(|nanosleep *\(' -- tests/unit/*.cpp tests/unit/*/*.cpp 2>/dev/null \
          | grep -v -e '^tests/unit/pf_Clock_Tests\.cpp:')"
if [ -n "$sleeps" ]; then
  echo "FAIL  a unit test sleeps on the library's clock; use pf_TestSleepFor (tests/unit/pf_TestSleep.h):"
  printf '%s\n' "$sleeps"
  echo "RESULT: FAIL (clock rule, $(printf '%s\n' "$sleeps" | wc -l) sleep(s))"
  exit 1
fi
if [ "$uses" -lt 1 ]; then
  echo "FAIL  no source uses pf_RawClock: the rule is being read in the wrong directory ($(pwd))"
  exit 1
fi
echo "PASS  no source names steady_clock ($files files read; $uses uses of pf_RawClock in the product's sources); no unit test sleeps on the library's clock"
echo "RESULT: PASS (clock rule)"
