#!/usr/bin/env bash
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# tsan_run.sh -- run one command under the TSan recipe of record
# (README.md's recipe, including setarch -R). Every option is on
# env's line; nothing is exported to the calling shell. README.md says why
# each is there.
#
# Usage: tsan_run.sh <command> [args...]
set -u
: "${PF_REPO_ROOT:=$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)}"
exec setarch "$(uname -m)" -R env -u LD_PRELOAD \
  TSAN_OPTIONS=halt_on_error=0:exitcode=0:second_deadlock_stack=1:history_size=7:suppressions=$PF_REPO_ROOT/tsan.supp \
  PF_BUILD_DIR=$PF_REPO_ROOT/build-tsan PF_RUNS_KEEP=0 "$@"
