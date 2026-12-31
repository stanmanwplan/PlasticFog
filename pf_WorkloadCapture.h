//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_WorkloadCapture.h -- THE CAPTURED WORKLOAD.
//
// THIS IS AN INSTRUMENT, NOT A FEATURE.
//
// WHY IT EXISTS. On SYNTHETIC shapes the GPU pays here: pool
// pricing 10x to 40x on the card, HiGHS interior point rather than PDLP on the
// master, and no crossover at all on PlasticFog's plan-mix leaf. Every one of
// those numbers is on a generator's idea of the workload. This switch writes
// the REAL one out of a live run so the same three questions can be re-asked
// on the matrices PlasticFog actually builds:
//
//   PF_TEST_CAPTURE_DIR=<dir> -- read once per process by every master. While the
//       capture window is open (the first 50 counted pricing rounds of this
//       master's campaign) it writes, into <dir>:
//
//   cap_dual_<service>.tsv    one record per round: the round's TRUE dense
//                             reduced-cost slice, as `idx:value` pairs over
//                             the non-zeroes, with the dense length. These are
//                             the dual vectors a pool pricing pass is scored
//                             against.
//   cap_req_<service>.tsv     one record per (round, block): the request this
//                             master built for that block, as the child
//                             receives it -- `name=value` over the non-zeroes.
//                             Fifty consecutive requests of any one block are
//                             a `grep` away, which is what part G3 replays.
//   cap_master_<service>_r<N>.mps      the restricted master as an LP, written
//                             through the vendor's own writeMps, on a
//                             GEOMETRIC LADDER of rounds -- 2, 6, 14, 26, 50,
//                             200, 800, 3200, 12800 -- which is the only
//                             ladder that means "early, middle and late" for
//                             both a root that runs 3 rounds and a stalled mid
//                             that runs 13868. Its row and column counts grow
//                             with the campaign, which is the point.
//   cap_master_<service>_r<N>.duals    the duals that master solve gave, one
//                             per row, beside the objective and the counts.
//   cap_pool_<service>.tsv    at the window's close, the whole COLUMN POOL as
//                             a sparse matrix -- one record per pooled point:
//                             its block, its key, and its `idx:value` pairs.
//                             Columns by rows, which is the shape a pricing
//                             pass multiplies.
//
// WHAT IT CANNOT CHANGE. Nothing is read back; no branch anywhere depends on a
// capture file; the dual and request window closes by itself after 50 rounds
// and the master ladder after 12800. With the switch unset the cost is one
// getenv-backed static comparison per round.
//
// WHY A LADDER AND NOT A FRACTION. A master LP at round 1 is the empty
// restricted master and says nothing about scale, and the campaign's own round
// count is not known while it is running -- so "late" has to be a constant
// ORDINAL and cannot be a fraction of a total nobody has yet. A geometric
// ladder is the ordinal that works at every scale this family produces: the
// f4 smoke's ROOT ran 3 to 4 rounds and a level-2 MID of the same run ran
// 13868, admitting four columns a round until its master held about 55000 of
// them. Rounds 2 to 50 describe the same fifty rounds the duals and requests
// do; rounds 200 to 12800 are there because on that mid round 50 is not
// "late", it is the first third of one percent, and the big master is the
// matrix part G most wants to measure.
//
// THE FILES ARE PER PROCESS AND APPEND-ONLY, one ::write(2) per record, for
// pf_WireTrace.h's measured reason: two threads through one buffered stream
// splice their lines, and a capture whose records are spliced is not a capture.

#ifndef PF_WORKLOAD_CAPTURE_H
#define PF_WORKLOAD_CAPTURE_H

#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <string>
#include <unistd.h>

/** The capture directory, or empty when PF_TEST_CAPTURE_DIR is unset. */
inline const std::string& pf_CaptureDir()
{
    static const std::string dir = []() -> std::string
    {
        const char* const raw = std::getenv("PF_TEST_CAPTURE_DIR");
        return (raw != nullptr && *raw != '\0') ? std::string(raw) : std::string();
    }();
    return dir;
}

inline bool pf_CaptureEnabled() { return !pf_CaptureDir().empty(); }

/** The capture window: the first N counted rounds of a master's campaign. */
inline unsigned long long pf_CaptureRounds() { return 50ULL; }

/**
* True at the rounds whose master LP is written: 2, 6, 14, 26, 50, 200, 800,
* 3200 and 12800.
*
* WHY GEOMETRIC, AND WHY IT RUNS PAST THE 50-ROUND WINDOW. The capture asks for
* the master "at three points (early, middle, late)", and a constant triple of
* 2, 26 and 50 only gives three if the process reaches 50 counted rounds. A
* ROOT may not: the f4 smoke's root finished in 3 to 4 rounds, which would
* have left exactly one LP. A MID is the opposite problem -- a
* depth-4 smoke froze one level-2 mid at a single objective for 13867 of
* 13868 rounds, admitting four columns a round until its restricted master
* held roughly 55000 of them, and on THAT campaign round 50 is not "late", it
* is the first third of one percent. So the ladder is geometric and it does
* not stop at the window: it gives at least three points to any process that
* reaches 14 rounds, five to one that reaches 50, and nine to the stalled mid
* whose 55000-column master is the matrix part G most wants to put on a GPU.
* The per-round dual slice and the pool dump stay inside the 50 consecutive
* rounds the capture specifies for them (pf_DecompApp::captureWorkloadRound).
*
* THE LADDER STOPS AT 12800 so that a campaign of any length writes at most
* nine LPs: a late master is large (tens of megabytes of MPS) and an unbounded
* ladder on a 10^6-round campaign would fill a disk, not take a capture.
*/
inline bool pf_CaptureMasterRound(const unsigned long long round)
{
    return round == 2ULL || round == 6ULL || round == 14ULL
        || round == 26ULL || round == 50ULL || round == 200ULL
        || round == 800ULL || round == 3200ULL || round == 12800ULL;
}

/**
* Append one record to <dir>/<name>, in ONE ::write(2).
*
* Opened and closed per record: the window is 50 rounds and the records are
* few, so a descriptor table per file would buy nothing and would have to be
* torn down on a path that a mid's per-campaign app does not own.
*/
inline void pf_CaptureWrite(const std::string& name, const std::string& text)
{
    if (!pf_CaptureEnabled()) return;
    const std::string path = pf_CaptureDir() + "/" + name;
    const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (fd < 0) return;
    std::size_t written = 0U;
    while (written < text.size())
    {
        const ssize_t n = ::write(fd, text.data() + written, text.size() - written);
        if (n <= 0) break;
        written += static_cast<std::size_t>(n);
    }
    ::close(fd);
}

#endif // PF_WORKLOAD_CAPTURE_H
