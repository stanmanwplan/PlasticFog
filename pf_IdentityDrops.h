//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_IdentityDrops -- THE RECORD OF A SAMPLE OF ANOTHER GENERATION.
//
//  A sample belongs to exactly one generation: the campaign, round, writer or
//  publication the channel's own fields name. A consumer that serves one
//  generation and receives a sample of another drops it -- it is not solved,
//  answered, merged or allowed to move anything the current generation owns --
//  and the drop is never silent: it is counted per channel and written as one
//  line the harness reads,
//
//    PF_IDENTITY event=dropped channel=<channel> sample=<its generation> current=<the consumer's> count=<n>
//
//  where <n> is this process's count of drops on that channel so far. The
//  counts are kept per channel name (a closed set of literals), so the table
//  never grows past the channels a binary has.

#pragma once

#include <iostream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>

namespace pf_IdentityDropsDetail
{
inline std::mutex& mutex()
{
    static std::mutex m;
    return m;
}
inline std::map<std::string, unsigned long long>& counts()
{
    static std::map<std::string, unsigned long long> c;
    return c;
}
}  // namespace pf_IdentityDropsDetail

/** Counts one dropped sample on \p channel and writes its record; returns the channel's count after it. */
inline unsigned long long pf_NoteIdentityDrop(const char* channel, const std::string& sample, const std::string& current)
{
    unsigned long long n = 0ULL;
    {
        std::lock_guard<std::mutex> lock(pf_IdentityDropsDetail::mutex());
        n = ++pf_IdentityDropsDetail::counts()[channel];
    }
    std::ostringstream line;
    line << "PF_IDENTITY event=dropped channel=" << channel << " sample=" << (sample.empty() ? "-" : sample)
         << " current=" << (current.empty() ? "-" : current) << " count=" << n << "\n";
    {
        std::ostringstream pf_record;
        pf_record.copyfmt(std::cout);
        pf_record << line.str() << std::flush;
        std::cout << pf_record.str();
        std::cout.flush();
    }
    return n;
}

/** This process's count of dropped samples on \p channel. */
inline unsigned long long pf_IdentityDropCount(const char* channel)
{
    std::lock_guard<std::mutex> lock(pf_IdentityDropsDetail::mutex());
    const std::map<std::string, unsigned long long>::const_iterator found = pf_IdentityDropsDetail::counts().find(channel);
    return found == pf_IdentityDropsDetail::counts().end() ? 0ULL : found->second;
}
