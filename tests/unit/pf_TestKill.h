//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_TestKill.h -- how a test ends a child process it started.
//
// kill() reads a pid of 0 as the caller's own process group and -1 as EVERY process the caller may signal. fork()
// returns -1 when it fails, so a cleanup that hands fork()'s result to kill() unchecked can signal the whole session.
// A test signals a child through this function, which signals nothing unless the pid is a child's.

#ifndef PF_TEST_KILL_H
#define PF_TEST_KILL_H

#include <signal.h>
#include <sys/types.h>

/** Sends \p signal to \p pid when \p pid names one process (> 0); false, and no signal, otherwise.
 *  \p send is kill() itself; a test of this function passes a recorder. */
inline bool pf_TestKillChild(pid_t pid, int signal, int (*send)(pid_t, int) = ::kill)
{
    if (pid <= 0) return false;
    return send(pid, signal) == 0;
}

#endif
