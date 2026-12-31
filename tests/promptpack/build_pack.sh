#!/usr/bin/env bash
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# THE SECOND ASSEMBLER, and it exists so the pack is usable without building
# C++.  A prompt pack that can only be assembled by a compiled binary is a pack
# people will copy by hand once and then hold a stale copy of forever.
#
# It is byte-for-byte the same assembler as `pf promptpack build`, and that is
# ASSERTED rather than intended: pf_PromptPack_Conformance runs both paths over
# the same pack root and compares sha256.  Two implementations is a cost paid
# deliberately; the equality check is what makes it safe to pay.
#
# THE ONE THING IT DOES NOT DO is regenerate the capability snapshot.  It has no
# registry to ask.  It assembles whatever snapshot is on disk, which is why the
# conformance lane runs the binary path FIRST -- the binary regenerates, the
# script agrees.  A script that quietly wrote its own snapshot would be a second
# source of capability truth, which is the exact failure this whole pass exists
# to end.
#
# Usage:
#   build_pack.sh --mode <m> [--pack-root DIR] [--out FILE|-]
#
# Default pack root: $PF_PROMPTPACK_DIR, else the promptpack/ beside this
# script's repository root.  Default output: stdout.

set -euo pipefail

MODE=""
PACK_ROOT="${PF_PROMPTPACK_DIR:-}"
OUT="-"

while [ $# -gt 0 ]; do
  case "$1" in
    --mode)      MODE="${2:-}"; shift 2 ;;
    --pack-root) PACK_ROOT="${2:-}"; shift 2 ;;
    --out)       OUT="${2:-}"; shift 2 ;;
    -h|--help)
      sed -n '2,26p' "$0" | sed 's/^# \{0,1\}//'
      exit 0 ;;
    *)
      echo "build_pack.sh: unknown argument '$1'" >&2
      exit 2 ;;
  esac
done

if [ -z "$MODE" ]; then
  echo "build_pack.sh: --mode <m> is required" >&2
  exit 2
fi

if [ -z "$PACK_ROOT" ]; then
  script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
  PACK_ROOT="$(cd "$script_dir/../.." && pwd)/promptpack"
fi

MANIFEST="$PACK_ROOT/manifest.yaml"
if [ ! -r "$MANIFEST" ]; then
  echo "build_pack.sh: no readable manifest at $MANIFEST" >&2
  exit 1
fi

#---------------------------------------------------------------------------
# THE MANIFEST SUBSET, parsed exactly as promptpack/manifest.yaml's own header
# states it and as pf_Conductor.cpp's parsePromptPackManifest() implements it:
#
#   * a blank line, or a line whose first non-space character is '#', is skipped
#   * `key: "value"` at column 0 sets a scalar
#   * `modes:` at column 0 opens the mode table
#   * `  <name>:` at two spaces names a mode
#   * `    - "path"` at four spaces appends one component to that mode
#
# Kept this small precisely so two implementations of it can be believed.
#---------------------------------------------------------------------------
PACK_VERSION=""
COMPONENTS=()
in_modes=0
current_mode=""

trim() {
  local s="$1"
  s="${s#"${s%%[![:space:]]*}"}"
  s="${s%"${s##*[![:space:]]}"}"
  printf '%s' "$s"
}

unquote() {
  local s="$1"
  if [ "${#s}" -ge 2 ] && [ "${s:0:1}" = '"' ] && [ "${s: -1}" = '"' ]; then
    s="${s:1:${#s}-2}"
  fi
  printf '%s' "$s"
}

while IFS= read -r raw || [ -n "$raw" ]; do
  body="$(trim "$raw")"
  [ -z "$body" ] && continue
  case "$body" in \#*) continue ;; esac

  case "$raw" in
    " "*)
      [ "$in_modes" -eq 0 ] && continue
      case "$raw" in
        "    -"*)
          if [ -z "$current_mode" ]; then
            echo "build_pack.sh: a component is listed before any mode is named" >&2
            exit 1
          fi
          if [ "$current_mode" = "$MODE" ]; then
            COMPONENTS+=("$(unquote "$(trim "${body#-}")")")
          fi
          ;;
        "  "*)
          case "$body" in
            *:) current_mode="${body%:}" ;;
          esac
          ;;
      esac
      ;;
    *)
      if [ "$body" = "modes:" ]; then
        in_modes=1
        current_mode=""
        continue
      fi
      in_modes=0
      current_mode=""
      key="$(trim "${body%%:*}")"
      value="$(unquote "$(trim "${body#*:}")")"
      [ "$key" = "packVersion" ] && PACK_VERSION="$value"
      ;;
  esac
done < "$MANIFEST"

if [ -z "$PACK_VERSION" ]; then
  echo "build_pack.sh: the manifest states no packVersion" >&2
  exit 1
fi
if [ "${#COMPONENTS[@]}" -eq 0 ]; then
  echo "build_pack.sh: the manifest names no mode '$MODE', or the mode is empty" >&2
  exit 1
fi

#---------------------------------------------------------------------------
# Missing components are FATAL, never skipped.  A pack silently short one
# component assembles, hashes, and reads as complete, which is the one failure
# mode an assembler must not have.
#---------------------------------------------------------------------------
# A component is a path inside the pack root: an absolute path or one that climbs out of it (..) is refused.
for rel in "${COMPONENTS[@]}"; do
  case "/$rel/" in
    //*|*/../*) echo "build_pack.sh: the manifest names a component that is not a path inside the pack root: $rel" >&2; exit 1 ;;
  esac
done
missing=()
for rel in "${COMPONENTS[@]}"; do
  [ -f "$PACK_ROOT/$rel" ] || missing+=("$rel")
done
if [ "${#missing[@]}" -gt 0 ]; then
  echo "build_pack.sh: the manifest names ${#missing[@]} component(s) that do not exist under $PACK_ROOT, first: ${missing[0]}" >&2
  exit 1
fi

#---------------------------------------------------------------------------
# Assemble.  The format is stated in pf_Conductor.cpp beside the C++ writer;
# the ONE transformation applied to any component is that a file whose last
# byte is not a newline gets one, so its last line cannot run into the END
# marker.  Everything else is a copy.
#---------------------------------------------------------------------------
tmp="$(mktemp)"
trap 'rm -f "$tmp"' EXIT

# The assembly stops at its first failed step (its own errexit). The script's errexit is off around it, so that failure
# is read here and reported as an incomplete pack, status 1, never as the failed tool's own status.
set +e
(
set -e
{
  printf '=== PlasticFog prompt pack ===\n'
  printf 'packVersion: %s\n' "$PACK_VERSION"
  printf 'mode: %s\n' "$MODE"
  printf 'components: %d\n\n' "${#COMPONENTS[@]}"
} > "$tmp"

for rel in "${COMPONENTS[@]}"; do
  printf -- '--- BEGIN component: %s ---\n' "$rel" >> "$tmp"
  cat "$PACK_ROOT/$rel" >> "$tmp"
  # Append a newline only when the file does not already end with one.
  if [ -s "$PACK_ROOT/$rel" ]; then
    last="$(tail -c 1 "$PACK_ROOT/$rel" | od -An -tu1 | tr -d ' \n')"
    [ "$last" = "10" ] || printf '\n' >> "$tmp"
  else
    printf '\n' >> "$tmp"
  fi
  printf -- '--- END component: %s ---\n\n' "$rel" >> "$tmp"
done
)
pf_assemblyStatus=$?
set -e
if [ "$pf_assemblyStatus" != 0 ]; then
  echo "build_pack.sh: the pack could not be assembled completely" >&2
  exit 1
fi

# The pack's digest is taken before the pack is written: a pack whose digest cannot be taken is an incomplete
# assembly, status 1, and nothing reaches the output.
if ! pf_packHash="$(sha256sum "$tmp" | cut -d' ' -f1)" || [ -z "$pf_packHash" ]; then
  echo "build_pack.sh: the pack's digest could not be taken" >&2
  exit 1
fi

#---------------------------------------------------------------------------
# The per-component report goes to stderr when the pack goes to stdout, so a
# caller that pipes the pack gets the pack and nothing else.  Word counts use
# the SAME definition as countWords() in pf_Conductor.cpp: a word is a maximal
# run of characters that are none of space, tab, CR, LF.
#
# A FAILURE PUBLISHES NO PACK.  To a file the pack is written first, the report
# then names it, and a report that cannot be completed removes the file.  To
# stdout the report is written first, so a report that cannot be written leaves
# the pack unwritten.
#---------------------------------------------------------------------------
if [ "$OUT" = "-" ]; then
  report=/dev/stderr
else
  report=/dev/stdout
  if ! mkdir -p "$(dirname "$OUT")" || ! cp "$tmp" "$OUT"; then
    echo "build_pack.sh: the pack could not be written to $OUT" >&2
    exit 1
  fi
fi

# The report: its first failed step is read here and reported, status 1.
set +e
(
set -e
{
  printf 'prompt pack  mode %s  packVersion %s\n' "$MODE" "$PACK_VERSION"
  printf '  root       %s\n' "$PACK_ROOT"
  printf '  snapshot   read from disk (this path never regenerates it)\n'
  total_words=0
  for rel in "${COMPONENTS[@]}"; do
    words="$(awk '{ pf_n = split($0, pf_fields, /[ \t\r]+/); for (pf_i = 1; pf_i <= pf_n; ++pf_i) if (pf_fields[pf_i] != "") ++pf_count } END { print pf_count + 0 }' "$PACK_ROOT/$rel")"
    bytes="$(wc -c < "$PACK_ROOT/$rel" | tr -d ' ')"
    printf '  %s words  %s bytes  %s\n' "$words" "$bytes" "$rel"
    total_words=$((total_words + words))
  done
  pf_packBytes="$(wc -c < "$tmp" | tr -d ' ')"
  printf '  TOTAL      %d words, %s bytes\n' "$total_words" "$pf_packBytes"
  printf '  sha256     %s\n' "$pf_packHash"
  [ "$OUT" = "-" ] || printf '  written to %s\n' "$OUT"
} > "$report"
)
pf_reportStatus=$?
set -e
if [ "$pf_reportStatus" != 0 ]; then
  if [ "$OUT" = "-" ]; then
    echo "build_pack.sh: the pack report could not be completed; no pack was written" >&2
  else
    rm -f -- "$OUT"
    echo "build_pack.sh: the pack report could not be completed; the pack written to $OUT is removed" >&2
  fi
  exit 1
fi

if [ "$OUT" = "-" ] && ! cat "$tmp"; then
  echo "build_pack.sh: the pack could not be written to stdout" >&2
  exit 1
fi

exit 0
