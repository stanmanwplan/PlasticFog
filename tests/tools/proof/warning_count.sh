#!/usr/bin/env bash
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# warning_count.sh -- the warning COUNT: two numbers from one build log.
#
#   <product+test warning sites>  <error lines>
#
# -Wall -Wextra is on for every CXX target and the tree is clean at both
# Debug_Output values. COUNT is the measurement that says so, run after every
# build. Both numbers must be 0.
#
# WHAT IS COUNTED. A warning line is `<file>:<line>[:<col>]: warning: ...` at
# the start of a line. Sites are sorted and de-duplicated, because one header
# warning appears once per translation unit that includes it and 88 copies of
# one defect is still one defect. Errors are counted raw: an error line is
# never noise and never wants de-duplicating.
#
# WHAT IS NOT COUNTED, and where the list comes from. Three things are somebody
# else's business:
#   * the three vendor install roots, taken from the environment --
#     $OPENDDS_INSTALL_DIR, $COIN_OR_INSTALL_DIR, $HIGHS_INSTALL_DIR. The build
#     makes those headers SYSTEM wherever a target names them, so their
#     diagnostics are the vendor's; the roots come from the environment
#     because the build itself resolves them from the environment (see the
#     cacheVariables in CMakePresets.json), so the filter and the build can
#     never disagree about where the vendor is;
#   * /usr, the system headers;
#   * /opendds_generated/, the opendds_idl and tao_idl outputs, which the build
#     compiles -w.
# A machine path is never written here. On a machine whose vendor lives
# somewhere else, the environment says so and the filter follows.
#
# Usage:
#   warning_count.sh <build-log> [<build-log> ...]
#
# With more than one log, one "<warnings> <errors> <log>" line per log.
set -euo pipefail

usage() {
  cat <<'USAGE'
usage: warning_count.sh <build-log> [<build-log> ...]

  Prints "<product+test warning sites> <error lines>" for one log, or one
  "<warnings> <errors> <log>" line per log when given several.

  Vendor paths are excluded using $OPENDDS_INSTALL_DIR, $COIN_OR_INSTALL_DIR
  and $HIGHS_INSTALL_DIR, plus /usr and the generated-IDL directory.
USAGE
}

case "${1:-}" in
  -h|--help) usage; exit 0 ;;
esac

if [ "$#" -lt 1 ]; then usage >&2; exit 2; fi

# Build the exclusion ERE from the environment. An unset root contributes
# nothing rather than an empty alternative that would match every line.
EXCL='/opendds_generated/'
for root in "${OPENDDS_INSTALL_DIR:-}" "${COIN_OR_INSTALL_DIR:-}" "${HIGHS_INSTALL_DIR:-}" /usr; do
  [ -n "$root" ] || continue
  esc="$(printf '%s' "${root%/}/" | sed 's/[][\.*^$+?(){}|\\]/\\&/g')"
  EXCL="^$esc|$EXCL"
done

status=0
for LOG in "$@"; do
  if [ ! -f "$LOG" ]; then
    echo "warning_count.sh: no such log: $LOG" >&2
    status=2
    continue
  fi
  W="$(/usr/bin/grep -E '^[^ ]+:[0-9]+:([0-9]+:)? warning: ' "$LOG" \
        | /usr/bin/grep -v -E "$EXCL" | sort -u | wc -l || true)"
  E="$(/usr/bin/grep -c -E ' error: ' "$LOG" || true)"
  if [ "$#" -eq 1 ]; then
    echo "$W $E"
  else
    echo "$W $E $LOG"
  fi
done
exit "$status"
