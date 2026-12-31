#!/usr/bin/env bash
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# enc_gate.sh -- the PlasticFog encoding gate.
#
# No tracked source, script or CMake file holds a byte above 127. One that
# arrives in such a file -- a Latin-1 copyright sign (0xA9), a Windows-1252
# apostrophe (0x92), a U+FFFD (EF BF BD) where an editing tool rewrote a sign
# -- is invisible in a normal diff review, where the line reads as it read
# before, so the check is mechanical: a byte above 127 arriving in one of
# those files is exactly the change this gate reports.
#
# The gate compares the NON-ASCII BYTE COUNT of every file under review against
# the same file in HEAD. It deliberately does not care WHICH high bytes a file
# holds, only that the inventory did not change: that catches 0xA9 -> U+FFFD
# corruption, an over-correction of 0x92 into 0xA9, and the subtler case of
# newly authored prose introducing UTF-8 punctuation (em dashes) into a file
# whose HEAD revision had none.
#
# Files under review are the tracked files modified against HEAD plus the
# untracked, non-ignored files. An untracked file has no HEAD revision, so its
# expected count is zero -- matching the convention that a file
# written from scratch carries the copyright holder's ASCII box ("Copyright (c) 2026 by
# Stan Stringfellow") in its own comment leader. Absence of high bytes is
# intent; EF BF BD is a defect.
#
# U+FFFD is reported only when the worktree holds MORE of it than HEAD did.
# No tracked source carries one, so a file that gains one is reported.
#
# THE FIXTURE-MANIFEST EXEMPTION.
#
# A captured golden is not authored prose. It is a byte-for-byte record of what
# the runtime WROTE, and if the model it is captured from carries a UTF-8 em
# dash in a comment then the golden carries one too -- reproducing it is the
# whole point of the oracle, and "correcting" it would falsify the fixture. The
# delta rule cannot tell that case apart from newly authored prose introducing
# punctuation, because an untracked file's expected count is zero either way.
#
# So a file that lives under tests/fixtures/ and is LISTED in a MANIFEST.sha256
# in one of its ancestor directories is judged by that manifest instead: its
# digest either matches what is frozen or it does not. That is a strictly
# stronger check than the byte count for exactly the files it applies to -- it
# catches an ASCII-only tamper, which the delta rule cannot see at all.
#
# The search walks up from the file's own directory and stops after
# tests/fixtures. A golden directory with NO manifest above it is still judged
# by the delta, and every file outside tests/fixtures/ is untouched by this.
# Manifest paths are matched as whole fields, so a listed "./a/b.data" does not
# exempt an unlisted "./a/b.data.bak".
#
# Output contract (stdout, one record per line):
#
#   ENC-DELTA <file> head=<n> wt=<n>    non-ASCII byte inventory changed
#   UFFFD <file>                        gained a U+FFFD replacement character
#   ENC-MANIFEST <file> manifest=<p>    exempt from the delta rule: its digest
#                                       matches the fixture manifest at <p>
#   ENC-MANIFEST-FAIL <file> manifest=<p>
#                                       listed in that manifest and its digest
#                                       does NOT match
#   ENC_GATE_RC=<rc>                    always last; rc is the exit status
#
# Exit status is 1 if any ENC-DELTA, UFFFD or ENC-MANIFEST-FAIL line is
# printed, 0 otherwise. ENC-MANIFEST is a PASS record and does not fail the
# gate.
#
# Usage:
#   tests/tools/enc_gate.sh            run standalone from anywhere in the tree
#   . tests/tools/enc_gate.sh          source it, then call: enc_gate
#
# This file is ASCII with LF endings and must stay that way -- it is checked by
# itself on every pass.

# _enc_gate_count_high <path>  -- non-ASCII bytes on stdin's file
_enc_gate_count_high() {
  /usr/bin/perl -0777 -ne 'my $c = () = /[\x80-\xFF]/g; print $c+0' -- "$1" 2>/dev/null
}

# _enc_gate_count_high_stdin -- same, reading stdin (for `git show` pipelines)
_enc_gate_count_high_stdin() {
  /usr/bin/perl -0777 -ne 'my $c = () = /[\x80-\xFF]/g; print $c+0' 2>/dev/null
}

# _enc_gate_count_fffd <path>
_enc_gate_count_fffd() {
  /usr/bin/perl -0777 -ne 'my $c = () = /\xEF\xBF\xBD/g; print $c+0' -- "$1" 2>/dev/null
}

_enc_gate_count_fffd_stdin() {
  /usr/bin/perl -0777 -ne 'my $c = () = /\xEF\xBF\xBD/g; print $c+0' 2>/dev/null
}

# _enc_gate_manifest_dir <root> <relpath>
#   Prints the repo-relative directory of the nearest MANIFEST.sha256 above
#   <relpath>, or nothing. Only searches inside tests/fixtures/.
_enc_gate_manifest_dir() {
  local root="$1" rel="$2" dir

  case "$rel" in
    tests/fixtures/*) ;;
    *) return 1 ;;
  esac

  dir="$(dirname "$rel")"
  while :; do
    if [ -f "$root/$dir/MANIFEST.sha256" ]; then
      printf '%s\n' "$dir"
      return 0
    fi
    [ "$dir" = "tests/fixtures" ] && return 1
    [ "$dir" = "." ] && return 1
    dir="$(dirname "$dir")"
  done
}

# _enc_gate_manifest_verify <root> <manifestDir> <pathBelowManifestDir>
#   0 = listed and digest matches, 1 = listed and digest differs,
#   2 = not listed (caller falls back to the delta rule).
_enc_gate_manifest_verify() {
  local root="$1" mdir="$2" sub="$3" line

  line="$(/usr/bin/awk -v p="./$sub" '$2 == p { print; found = 1 } END { exit !found }' \
            "$root/$mdir/MANIFEST.sha256" 2>/dev/null)" || return 2
  [ -n "$line" ] || return 2

  ( cd "$root/$mdir" && printf '%s\n' "$line" | sha256sum -c --status - ) || return 1
  return 0
}

enc_gate() {
  local root
  root="$(git rev-parse --show-toplevel 2>/dev/null)" || {
    echo "enc_gate: not inside a git work tree" >&2
    echo "ENC_GATE_RC=2"
    return 2
  }

  local printed=0
  local f headHigh wtHigh headFffd wtFffd mdir mrc

  # Tracked files modified against HEAD, then untracked non-ignored files.
  # -z would be safer against exotic names; this tree has none, and the plain
  # form keeps the gate readable. Deletions are skipped: there is no worktree
  # file left to inspect.
  local -a files=()
  while IFS= read -r f; do
    [ -n "$f" ] && files+=("$f")
  done < <(
    git -C "$root" diff --name-only --diff-filter=d HEAD
    git -C "$root" ls-files --others --exclude-standard
  )

  for f in "${files[@]}"; do
    [ -f "$root/$f" ] || continue

    # The fixture-manifest exemption REPLACES the delta rule for a listed
    # golden. Everything else falls through to the byte-count comparison
    # exactly as before.
    if mdir="$(_enc_gate_manifest_dir "$root" "$f")"; then
      _enc_gate_manifest_verify "$root" "$mdir" "${f#$mdir/}"
      mrc=$?
      if [ "$mrc" = 0 ]; then
        printf 'ENC-MANIFEST %s manifest=%s\n' "$f" "$mdir/MANIFEST.sha256"
        continue
      elif [ "$mrc" = 1 ]; then
        printf 'ENC-MANIFEST-FAIL %s manifest=%s\n' "$f" "$mdir/MANIFEST.sha256"
        printed=1
        continue
      fi
    fi

    wtHigh="$(_enc_gate_count_high "$root/$f")"
    wtFffd="$(_enc_gate_count_fffd "$root/$f")"
    [ -n "$wtHigh" ] || wtHigh=0
    [ -n "$wtFffd" ] || wtFffd=0

    if git -C "$root" cat-file -e "HEAD:$f" 2>/dev/null; then
      headHigh="$(git -C "$root" show "HEAD:$f" 2>/dev/null | _enc_gate_count_high_stdin)"
      headFffd="$(git -C "$root" show "HEAD:$f" 2>/dev/null | _enc_gate_count_fffd_stdin)"
    else
      # No HEAD revision: a file written from scratch is expected to be ASCII.
      headHigh=0
      headFffd=0
    fi
    [ -n "$headHigh" ] || headHigh=0
    [ -n "$headFffd" ] || headFffd=0

    if [ "$headHigh" != "$wtHigh" ]; then
      printf 'ENC-DELTA %s head=%s wt=%s\n' "$f" "$headHigh" "$wtHigh"
      printed=1
    fi

    if [ "$wtFffd" -gt "$headFffd" ]; then
      printf 'UFFFD %s\n' "$f"
      printed=1
    fi
  done

  local rc=0
  [ "$printed" = 1 ] && rc=1
  printf 'ENC_GATE_RC=%s\n' "$rc"
  return "$rc"
}

# Standalone invocation. When sourced, BASH_SOURCE[0] != $0 and only the
# function definition is installed.
if [ "${BASH_SOURCE[0]}" = "$0" ]; then
  enc_gate
  exit $?
fi
