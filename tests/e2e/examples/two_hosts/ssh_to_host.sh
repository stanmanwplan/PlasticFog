#!/usr/bin/env bash
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# ssh_to_host.sh -- THE SSH WRAPPER a reach file's `ssh <host> <prefix>` line names. It runs one command on <host>,
# never asking for a password or a host key (BatchMode), over one connection per host that later commands reuse
# (ControlMaster, kept 15 minutes), and fails within ten seconds where the host does not answer.
#   ssh_to_host.sh <host> <command...>
#   PF_E2E_SSH_IDENTITY  the private key to offer (default: what ssh's own configuration offers)
#   PF_E2E_SSH_LOG       a file every command is appended to with its time and status (default: none)
# <host> is an ssh destination: a name ~/.ssh/config resolves (an alias with HostName, User and IdentityFile) or
# user@address.
set -u
host="${1:?usage: ssh_to_host.sh <host> <command...>}"
shift
opts=(-o BatchMode=yes -o ConnectTimeout=10 -o ServerAliveInterval=30
      -o ControlMaster=auto -o "ControlPath=${TMPDIR:-/tmp}/pf-ssh-%C" -o ControlPersist=900)
if [ -n "${PF_E2E_SSH_IDENTITY:-}" ]; then opts+=(-i "$PF_E2E_SSH_IDENTITY" -o IdentitiesOnly=yes); fi
log() { [ -z "${PF_E2E_SSH_LOG:-}" ] || printf '%s\t%s\t%s\t%s\n' "$(date -u +%Y-%m-%dT%H:%M:%S.%3NZ)" "$1" "$host" "$2" >> "$PF_E2E_SSH_LOG"; }
log START "$*"
ssh "${opts[@]}" "$host" "$@"
rc=$?
log END "rc=$rc"
exit "$rc"
