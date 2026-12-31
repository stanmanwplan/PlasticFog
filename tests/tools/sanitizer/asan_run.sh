#!/usr/bin/env bash
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# asan_run.sh -- run one command under the ASan recipe of record
# (README.md's UNIT recipe). Every option is on env's line;
# nothing is exported to the calling shell. README.md says why each is there.
#
# Usage: asan_run.sh <command> [args...]
set -u
: "${PF_REPO_ROOT:=$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)}"
exec env -u LD_PRELOAD \
  ASAN_OPTIONS=detect_leaks=1:halt_on_error=0:abort_on_error=0:detect_stack_use_after_return=1:malloc_context_size=96:verify_asan_link_order=0 \
  UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=0 \
  LSAN_OPTIONS=suppressions=$PF_REPO_ROOT/lsan.supp:print_suppressions=1 \
  PF_BUILD_DIR=$PF_REPO_ROOT/build-asan PF_RUNS_KEEP=0 "$@"
