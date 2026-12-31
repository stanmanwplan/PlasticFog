//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_MasterRules.h -- RULES OF A MASTER'S CONTROL, each a function of exactly what it reads, so that the master's
// manager (pf_RmpService_Solver_Manager.cpp) and a test call the same sentence.

#ifndef PF_MASTER_RULES_H
#define PF_MASTER_RULES_H

#include <string>

//---------------------------------------------------------------------------
// The hold of a paused master.
//---------------------------------------------------------------------------
/**
 * Does the campaign a paused master holds END while it is held? A root's stop of its campaign in flight ends it; so
 * does a stop of the campaign a MID serves (the mid then answers that campaign's requests stopped); and so does its
 * parent's abandoning the campaign. None of them waits for the operator's resume.
 */
inline bool pf_PauseHoldEndedCampaign(bool rootStoppedCampaign, bool midCampaignStopped, bool campaignAbandoned)
{
    return rootStoppedCampaign || midCampaignStopped || campaignAbandoned;
}

/** Does the hold end here? At a resume, at the process's own stop, and where the campaign it holds has ended. */
inline bool pf_PauseHoldEnds(bool paused, bool processStopping, bool rootStoppedCampaign, bool midCampaignStopped,
                             bool campaignAbandoned)
{
    return !paused || processStopping
        || pf_PauseHoldEndedCampaign(rootStoppedCampaign, midCampaignStopped, campaignAbandoned);
}

//---------------------------------------------------------------------------
// A mid whose campaign a stop ended.
//---------------------------------------------------------------------------
/** Is a request that reaches a mid a request of the campaign a stop ended there? Then it is answered stopped and not
 *  solved, whichever face it arrived on -- a price request or an allocation. */
inline bool pf_MidRequestMeetsStoppedCampaign(const std::string& servedCampaign, const std::string& stoppedCampaign)
{
    return !servedCampaign.empty() && stoppedCampaign == servedCampaign;
}

//---------------------------------------------------------------------------
// An allocation that could not be written.
//---------------------------------------------------------------------------
/** How many times a master writes an allocation AGAIN after its write failed: the retries of the child's policy
 *  where that policy is to retry (a failed write is the one cause a retry answers: the child never received the
 *  allocation), none otherwise. Only when they are spent does the round fail. */
inline unsigned int pf_AllocationWriteRetries(bool policyIsRetry, unsigned int policyRetryCount)
{
    return policyIsRetry ? policyRetryCount : 0U;
}

#endif
