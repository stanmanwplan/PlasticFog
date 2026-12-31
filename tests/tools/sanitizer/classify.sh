#!/usr/bin/env bash
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# classify.sh -- the one entry point: every sanitizer report in the given
# streams, logs and directories, as the signature table rows.py holds.
#
# Usage:
#   classify.sh [--first <appendix.md>] <corpus-dir-or-file>...
#
# A directory is walked for *.err, *.log, *.out and *.txt; a file is read as
# given. Prints one line per signature row (row id, label, sanitizer, kind, top
# in-tree frame, count, files, bytes) and a TOTAL line; exits 0 whatever it
# finds -- the table is the verdict, not the exit code. A U?? row is a
# signature the table does not have. README.md has the recipe that
# produces the streams.
set -u
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
if [ "$#" -lt 1 ]; then
  echo "usage: classify.sh [--first <appendix.md>] <corpus-dir-or-file>..." >&2
  exit 2
fi
python3 "$HERE/rows.py" "$@"
exit 0
