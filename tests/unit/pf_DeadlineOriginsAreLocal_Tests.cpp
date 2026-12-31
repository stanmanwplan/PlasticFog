//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_DeadlineOriginsAreLocal_Tests.cpp -- each master measures its reply budget on its own campaign clock: with a root
// and a mid whose origins differ by an arrival delay, or whose holds differ, the mid's cutoff can fall at or after the
// root's; only aligned origins and holds leave the mid a full margin before its parent. The arithmetic is the header's
// own (pf_CampaignClock, pf_BoundReplyDeadline); its values are unchanged by the pages that describe them.

#include "pf_ReplyDeadline.h"
#include <chrono>
#include <iostream>

int main()
{
    int pf_failures = 0;
    const long long pf_offsets[] = {0, 5000, 10000, 20000, 0};
    const long long pf_expectedMidCutoffs[] = {80000, 85000, 90000, 100000, 100000};
    for (int pf_case = 0; pf_case != 5; ++pf_case)
    {
        const auto pf_rootEpoch = pf_RawClock::time_point(std::chrono::seconds(3600));
        const auto pf_midEpoch = pf_RawClock::time_point(std::chrono::seconds(86400));
        pf_CampaignClock pf_root;
        pf_CampaignClock pf_mid;
        pf_root.startAt(pf_rootEpoch);
        pf_mid.startAt(pf_midEpoch + std::chrono::milliseconds(pf_offsets[pf_case]));
        if (pf_case == 4)
        {
            pf_mid.pauseAt(pf_midEpoch);
            (void)pf_mid.resumeAt(pf_midEpoch + std::chrono::seconds(20));
        }
        const long long pf_rootElapsed = pf_root.elapsedMsAt(pf_rootEpoch + std::chrono::seconds(20));
        const long long pf_midElapsed = pf_mid.elapsedMsAt(pf_midEpoch + std::chrono::seconds(20));
        const auto pf_rootBudget = pf_BoundReplyDeadline(1000L, 100L, pf_rootElapsed, 1L);
        const auto pf_midBudget = pf_BoundReplyDeadline(1000L, 100L, pf_midElapsed, 2L);
        const long long pf_rootCutoff = 20000LL + pf_rootBudget.remainingMs;
        const long long pf_midCutoff = 20000LL + pf_midBudget.remainingMs;
        const bool pf_fullMargin = pf_midCutoff + 10000LL <= pf_rootCutoff;
        const bool pf_ok = pf_rootCutoff == 90000LL
            && pf_midCutoff == pf_expectedMidCutoffs[pf_case]
            && pf_fullMargin == (pf_case == 0);
        std::cout << "case=" << pf_case << " arrival_delay_ms=" << pf_offsets[pf_case]
                  << " mid_hold_ms=" << (pf_case == 4 ? 20000 : 0)
                  << " root_elapsed_ms=" << pf_rootElapsed << " mid_elapsed_ms=" << pf_midElapsed
                  << " root_cutoff_ms=" << pf_rootCutoff << " mid_cutoff_ms=" << pf_midCutoff
                  << " child_full_margin_before_parent=" << pf_fullMargin << " ok=" << pf_ok << '\n';
        if (!pf_ok) ++pf_failures;
    }
    return pf_failures == 0 ? 0 : 1;
}