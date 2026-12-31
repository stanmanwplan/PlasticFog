//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_WireTrace.h -- THE WIRE TRACE, behind one
// environment variable, stated exactly once.
//
// A TEST HOOK, A DIAGNOSTIC. It exists to answer ONE
// question about ONE reproducible failure, and it is the cheapest instrument
// that can answer it.
//
// THE FAILURE. Shape 2's 45-service tree
// (`d4_c424_n200`), stood up five times under the mid column pool: twice it
// reaches its oracle in about 70 s, and the other three times it WEDGES before
// root round 2 -- all 13 masters and all 32 leaves alive, the application
// alive, the host at load 0.17 to 0.46, and NOT ONE BYTE written by any of the
// 45 streams for 583 to 1334 seconds, with the master round counts frozen.
// Other deep runs show the same thing without reproducing it
// on demand; this tree does it better than half the time in seventy seconds.
//
// WHY THE EXISTING RECORDS CANNOT NAME THE CAUSE. Every record this runtime
// writes about pricing is written by the thread that DECIDED something: the
// master's `phase=publish`/`phase=reply` diagnostics, the child's
// `solver.pricing_round`, the listeners' stale/foreign warnings. A wedge is
// precisely the state in which nobody decides anything, so the stream simply
// stops and the last line before the silence is the last line of the last
// round that worked. What is missing is a record of the MESSAGES: who sent
// what to whom, who received it, who wrote a reply and what the writer
// returned. With that, the unanswered requests at the moment of the wedge are
// a WAIT-FOR GRAPH and the first broken edge is readable.
//
//   PF_TEST_WIRE_TRACE=1 -- read by EVERY service that touches a pricing
//       message: a master publishing a REDUCED_COSTS request, a child
//       receiving it, a child writing a SUBPROB_SOLUTION reply, a parent
//       receiving one. One line per message per end, FLUSHED, on the
//       service's own stderr beside every other record it writes.
//
// THE LINE'S GRAMMAR, kept constant so one awk pass builds the graph:
//
//   PF_WIRE dir=<send|recv|write|drop> topic=<REDUCED_COSTS|SUBPROB_SOLUTION>
//           rmp_svc=<id> sub_svc=<id> rmp=<module id> sub=<module id>
//           round=<iterCount> k=<farm exchange, 0 for k = 1>
//           seq=<this process's own counter> us=<monotonic microseconds>
//           rc=<writer return code, -1 where none applies>
//           matched=<the writer's matched subscription count at the write,
//                    -1 on a line no writer produced>
//           cid=<correlation or campaign identity, - when none>
//           note=<one token, - when none>
//
//   dir=send   a master called write() on a REDUCED_COSTS sample (rc carries
//              what write() returned, so a FAILED request is on the stream as
//              a send with a non-zero rc rather than as a silence);
//   dir=recv   a reader took the sample and ACCEPTED it for processing;
//   dir=write  a child called write() on a SUBPROB_SOLUTION reply, rc = the
//              writer's return code -- the record's "and per reply it WRITES
//              (writer return code)";
//   dir=drop   a reader took the sample and did NOT process it, with the
//              reason in note= (stale, foreign_submission, farm_inbox,
//              no_round, not_routed).
//
// WHICH END A LINE IS FROM is not a field, because it is implied: a `send` of
// REDUCED_COSTS is the master's, a `recv` of REDUCED_COSTS is the child's, a
// `write` of SUBPROB_SOLUTION is the child's and a `recv` of SUBPROB_SOLUTION
// is the parent's -- and the line sits in that service's own stderr file,
// which names the service. rmp_svc and sub_svc give the pair on every line, so
// an edge is identified without knowing which file it came from.
//
// WHY `matched` IS ON THE WRITE LINES. The leading hypothesis for a lost
// pricing message at depth is "a sample written before its writer matched the
// reader" -- volatile-style loss across a discovery race. That hypothesis is
// about a number the writer knows and nobody records:
// get_publication_matched_status().current_count at the instant of the write.
// With it on the line the hypothesis is decidable from the trace instead of
// argued from it: a request written at matched=0, or at a count below the
// children this master has, names the race; a request written at the full
// count does not.
//
// THE COST. One `getenv`-backed static comparison when off. When on, one
// formatted line of about 150 bytes per message per end -- four lines per
// (block, round) pair, measured on a successful run.
// The trace's cost is small by design: one line per message per end, and
// nothing at all when it is off.
//
// WHY A FILE OF ITS OWN, AND NOT STDERR. Writing this trace to std::cerr
// beside every other record is the obvious choice, for the
// obvious reason: the stream is already open, already flushed and already
// harvested. IT LOSES LINES, and the loss looks exactly like the defect.
//
// A master writes its pricing diagnostics from the campaign thread while the
// OpenDDS listener thread writes this trace, and std::cerr is unit-buffered,
// so each record is several small writes through one shared stream buffer.
// Two threads therefore SPLICE: one master's
// stream can hold 1662 occurrences of `PF_WIRE` but only 1660 LINES beginning with
// it, the two spliced lines two reply receipts -- which read as two
// LOST REPLIES in the wait-for graph. A trace whose own loss rate is of the
// order of the failure it is measuring cannot name a broken edge.
//
// So each process opens ONE file of its own, O_APPEND|O_CREAT, and writes each
// line with ONE ::write(2). O_APPEND plus a single write is atomic against
// every other writer of that file, there is no user-space buffer to splice in,
// and nothing can interleave with the service's own records because they are
// not on this descriptor at all. PF_TEST_WIRE_TRACE_DIR names the directory (the
// process's working directory when it is unset); the file is
// `pf_wire_<comm>_<pid>.log`, and the service identity is on every LINE
// anyway -- rmp_svc and sub_svc -- so the filename is a convenience, not the
// evidence.
//
// WHAT IS LOST BY LEAVING STDERR: nothing the graph needs. The trace is joined
// to the other streams by (rmp_svc, sub_svc, round), not by file.

//===========================================================================//
// AND THE SLICED WAIT THE TRACE POINTS TO: PF_TEST_REPLY_WAIT_SLICES=1.
//
// WHAT THE TRACE SHOWS, on reproductions of the 45-service tree. The first
// broken edge is a MID's request to ONE LEAF, and it is broken at the
// SUBSCRIPTION: the parent called write() and got RETCODE_OK, the leaf never
// received that sample or any later one, nothing is discarded anywhere, and
// the leaf's own REDUCED_COSTS reader had matched 12 of the 13 masters' writers
// -- one short, and the one missing is the parent that owes it a request. The
// three sibling leaves of the same mid each received and answered theirs. From
// the writer's side the same fact: the root's first write of a run reports
// matched=43 against 44 subproblem faces in the domain, so the race is on the
// stream every run, and a run wedges when the DataReader that is late is the DataReader
// that is about to be asked.
//
// WHY IT LOOKS LIKE A WEDGE RATHER THAN A TIMEOUT. The parent then waits inside
// its CUMULATIVE reply window (--timeout x (1 - 0.1 x (depth - 1)), 840 s
// at depth 4 under --timeout 1200) and writes nothing at all while it waits, so
// every stream in the tree goes silent with every service alive -- which is
// precisely what a deep run's streams show and cannot name.
//
// THE REMEDY, and why it is this one. A request written before its DataReader
// existed is not recoverable by waiting, and it is not recoverable by DDS: the
// writer's TRANSIENT_LOCAL history did not deliver it, which is the one thing
// the QoS is supposed to make impossible. So the master RE-ASKS. Under
// PF_TEST_REPLY_WAIT_SLICES=1 the collector's single long wait becomes a sequence of
// SLICES, and on each slice that expires with the slot still empty the master
// REBUILDS AND REPUBLISHES that block's request -- the same block, the same
// round, the same reduced-cost vector, the same alpha -- and RE-ARMS the slot
// to the new request's identity. A child that never saw the first request sees
// this one; a child that did see it has already answered and no slice expires.
//
// IT CANNOT CHANGE AN ANSWER. The vector is rebuilt from the SAME redCostX the
// round is pricing against, by the SAME builder every request goes through, so
// the child is asked the identical question. The only thing that changes is the
// request's iteration number, which is what makes the new request NEWER than
// the old one to the child's price watermark -- so the child accepts it, and a
// late reply to the ABANDONED request is rejected as stale by the re-armed
// slot, which is the behaviour the slot already has for every stale reply.
//
// THE NUMBERS: a slice of 5 seconds and at most 6 republishes of one block in
// one round, after which the wait runs plainly to its budget. Five seconds is
// two liveliness leases (the writers offer 5 s), so a slice cannot expire
// before the middleware would have told the master the peer is gone; and 6
// bounds the extra samples at 7 per block per round, well inside the
// KEEP_LAST(16) history the request writer carries for exactly this reason
// (App_Rmp_Service.cpp: "8x the protocol's maximum outstanding requests per
// instance").
//===========================================================================//

#ifndef PF_WIRE_TRACE_H
#define PF_WIRE_TRACE_H

#include "pf_Clock.h"
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstdio>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>
#include <fcntl.h>
#include <unistd.h>

/**
* THE WIRE-TRACE GATE: true iff PF_TEST_WIRE_TRACE is exactly "1".
* Read once per process, for pf_DualTrace.h's reason.
*/
inline bool pf_WireTraceEnabled()
{
    static const bool enabled = []() -> bool
    {
        const char* const raw = std::getenv("PF_TEST_WIRE_TRACE");
        return (raw != nullptr) && (std::string(raw) == "1");
    }();
    return enabled;
}

/**
* THE SLICED WAIT'S GATE: true iff PF_TEST_REPLY_WAIT_SLICES is exactly "1".
* Read once per process.
*/
inline bool pf_WedgeFixEnabled()
{
    static const bool enabled = []() -> bool
    {
        const char* const raw = std::getenv("PF_TEST_REPLY_WAIT_SLICES");
        return (raw != nullptr) && (std::string(raw) == "1");
    }();
    return enabled;
}

/** The sliced wait's slice, in seconds. See the block above for why 5. */
inline long pf_WedgeFixSliceSeconds() { return 5L; }

/** The most republishes of ONE block in ONE round. See the block above for why 6. */
inline int pf_WedgeFixMaxRepublishes() { return 6; }

/** This process's own message counter. Monotonic, never reset, one per line. */
inline unsigned long long pf_WireNextSeq()
{
    static std::atomic<unsigned long long> counter{0ULL};
    return counter.fetch_add(1ULL) + 1ULL;
}

/**
* THIS PROCESS'S WIRE-TRACE DESCRIPTOR, opened once, O_APPEND, never closed.
*
* O_APPEND is what makes a single ::write(2) atomic against every other writer
* of the same file, and never closing it is what keeps the descriptor valid
* from a DDS listener thread during teardown. -1 when the file could not be
* opened, and every line is then dropped rather than written somewhere else:
* a trace that silently fell back to another stream would be a trace whose
* loss mode is invisible, which is the defect this descriptor exists to prevent.
*/
inline int pf_WireFd()
{
    static const int fd = []() -> int
    {
        const char* const dir = std::getenv("PF_TEST_WIRE_TRACE_DIR");
        char comm[64];
        comm[0] = '\0';
        if (FILE* const self = std::fopen("/proc/self/comm", "r"))
        {
            if (std::fgets(comm, static_cast<int>(sizeof(comm)), self) != nullptr)
            {
                for (char* c = comm; *c != '\0'; ++c)
                {
                    if (*c == '\n' || *c == '/' || *c == ' ') { *c = '\0'; break; }
                }
            }
            std::fclose(self);
        }
        std::ostringstream path;
        path << ((dir != nullptr && *dir != '\0') ? dir : ".")
             << "/pf_wire_" << (comm[0] != '\0' ? comm : "svc")
             << "_" << static_cast<long>(::getpid()) << ".log";
        return ::open(path.str().c_str(),
                      O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    }();
    return fd;
}

/**
* ONE WIRE LINE, built and written in ONE ::write(2).
*
* Built into a local ostringstream and handed to the kernel as a single buffer:
* the listeners run on OpenDDS receive threads while the campaign thread
* publishes, and a trace whose lines are spliced together is not a trace. See
* the header for the measurement that forced this.
*
* \p returnCode is the writer's DDS return code where the line is about a
* write, and -1 on every line where no writer ran.
*/
inline void pf_WireLine(
    const char* direction,
    const char* topic,
    unsigned long long rmpServiceId,
    unsigned long long subprobServiceId,
    unsigned long long rmpId,
    unsigned long long subprobId,
    unsigned long round,
    unsigned long farmK,
    int returnCode,
    const std::string& correlation,
    const char* note,
    int matchedSubscriptions = -1)
{
    if (!pf_WireTraceEnabled()) return;
    const int fd = pf_WireFd();
    if (fd < 0) return;

    const long long micros =
        std::chrono::duration_cast<std::chrono::microseconds>(
            pf_RawClock::now().time_since_epoch()).count();

    std::ostringstream line;
    line << "PF_WIRE dir=" << direction
         << " topic=" << topic
         << " rmp_svc=" << rmpServiceId
         << " sub_svc=" << subprobServiceId
         << " rmp=" << rmpId
         << " sub=" << subprobId
         << " round=" << round
         << " k=" << farmK
         << " seq=" << pf_WireNextSeq()
         << " us=" << micros
         << " rc=" << returnCode
         << " matched=" << matchedSubscriptions
         << " cid=" << (correlation.empty() ? std::string("-") : correlation)
         << " note=" << ((note == nullptr || *note == '\0') ? "-" : note)
         << "\n";
    const std::string text = line.str();
    std::size_t written = 0U;
    while (written < text.size())
    {
        const ssize_t n = ::write(fd, text.data() + written, text.size() - written);
        if (n <= 0) break;   // a trace that cannot be written is not retried
        written += static_cast<std::size_t>(n);
    }
}

#endif // PF_WIRE_TRACE_H
