//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_PriceWatermark -- THE CHILD SERVES THE CAMPAIGN
//  IT ADOPTED.
//
//  A REDUCED_COSTS sample names its master and an iteration, and the
//  iteration restarts at 1 in every campaign. A child keeps one watermark per
//  (rmpId, rmpServiceId, subprobId, subprobServiceId) and discards a sample
//  that is not newer than it -- which is right inside one campaign and wrong
//  across two: a master still pricing campaign 1 after the child adopted
//  campaign 2 would raise the child's watermark, and campaign 2's round 1
//  would then be discarded as stale -- unless the sample says which campaign
//  it is.
//
//  So the sample names its campaign: the master's correlation id
//  rides in REDUCED_COSTS::retCode.value, and the campaign token is its
//  submission field (pf_Results_SubmissionOf, which campaignOfCorrelationId() calls). This class holds the child's
//  half of the rule, for one face (a leaf's, or a mid's upward face):
//
//    - the campaign the face ADOPTED (the token of the module it set up,
//      campaignOf() below), and whether it has adopted anything at all;
//    - the watermark per correlation key, inside that campaign.
//
//  judge() decides one sample: a sample of any other campaign -- or any
//  sample before the first adoption -- is ForeignSubmission, and touches
//  NEITHER the watermark NOR anything else; a sample of the adopted campaign
//  is measured against the watermark (Stale, or Accepted
//  and recorded). adopt() is the campaign boundary: the adopted token changes
//  and every watermark is forgotten, whatever state the service's machine is
//  in.
//
//  THE LEGACY PATH. A module no builder stamped (`pf_App --demo`)
//  carries neither a correlation id nor a pf.submission token, and its
//  master's samples carry no correlation id: both ends read the EMPTY token.
//  An empty token matches an empty token and nothing else -- the readiness
//  table's own fallback for a tokenless module -- so that path needs no
//  token, and a tokened sample never matches a tokenless
//  campaign or the reverse.
//
//  A LEAF FINISHES THE CAMPAIGN IT IS IN. A leaf
//  that holds an update's module while it serves a campaign names the held
//  module's campaign here (hold()). judge() then takes the FIRST sample of
//  that campaign -- the first request under another token -- as the campaign
//  boundary: the face adopts it (every watermark forgotten) and judges the
//  sample inside it, and the listener records the decision on that request's
//  own snapshot (judgeRequest()), so the manager adopts the held module when
//  it takes up exactly that request and for no other request with the same
//  key and iteration. Until then the adopted campaign's samples are accepted
//  and a sample of any third campaign is ForeignSubmission.
//  adopt() ends a hold: whatever is adopted next is the campaign served.
//
//  EVERY OTHER NODE HOLDS. The hold covers any campaign that is not the one
//  served: a
//  child that receives a module of ANOTHER SUBMISSION while it serves a
//  campaign queues that module's campaign here (hold(campaign, true)), in
//  arrival order, beside the one held update. The root runs one campaign
//  at a time and in submission order, so the first request under a queued
//  campaign is that campaign's boundary: judge() adopts it, keeps the
//  campaigns queued AFTER it (each still waits for its own first request) and
//  forgets those queued BEFORE it (their campaigns passed without a request
//  to this face), and takeBoundary() reports the sample as it does for the
//  held update.
//
//  NOT THREAD-SAFE. The owning object (pf_Utilize_ReducedCosts) holds its mutex
//  around every call: judge() runs on the OpenDDS receive thread, adopt() and
//  clearMarks() on the service's own thread. Standard library only, so the
//  rule is unit-tested without a constellation (pf_PriceWatermark_Tests).

#pragma once

#include "pf_WatermarkWrap.h"

#include <algorithm>
#include <cstddef>
#include <map>
#include <string>
#include <tuple>
#include <vector>

// pf_Results_Gateway.cpp: the submission field of a minted correlation id.
std::string pf_Results_SubmissionOf(const std::string& correlationId);

enum class pf_PriceSampleVerdict
{
    Accepted,           // the adopted campaign's, and newer than its watermark
    ForeignSubmission,  // another campaign's, or no campaign adopted yet
    Stale               // the adopted campaign's, and not newer
};

class pf_PriceWatermark
{
public:

    typedef std::tuple<unsigned long long, unsigned long long,
        unsigned long long, unsigned long long> Key;

    /**
    * The campaign token a child adopts with a module: the submission field of
    * the module's own correlation id when it carries one (a master's module,
    * so a mid's upward face), else the module's pf.submission token (a leaf's
    * module carries no CID; pf_App mints the correlation id's submission field
    * AS that token, so the two are one value for every submission). An update
    * republishes a leaf module with a new pf.submission and no CID, so a leaf
    * adopting an update mid-campaign reads the update's token.
    */
    static std::string campaignOf(
        const std::string& correlationIdSubmission,
        const std::string& moduleToken)
    {
        return correlationIdSubmission.empty() ? moduleToken : correlationIdSubmission;
    }

    /**
    * The campaign token of a correlation id: its submission field, the text
    * after "-<appServiceId>." up to the next '.' or the end, or empty for a
    * string that is not a minted id. ONE RULE, ONE SPELLING:
    * pf_Results_SubmissionOf (pf_Results_Gateway.cpp, the gateway's own parser),
    * which every binary that calls this links -- pf_SubService among them.
    * pf_ClientIdentity_Tests pins
    * the shared rule through this name on minted ids, a command's ".cmd-<id>"
    * suffix and non-ids.
    */
    static std::string campaignOfCorrelationId(const std::string& id)
    {
        return pf_Results_SubmissionOf(id);
    }

    /**
    * The option on a reply's cmd_UTILIZE that carries the replying child's
    * campaign token (SUBPROB_SOLUTION's retCode.value is the proof token's),
    * spelled once for both producers and the master's listener.
    */
    static const char* replyOption() { return "SUBMISSION"; }

    /** Two campaign tokens name one campaign: equal, the empty one included. */
    static bool sameCampaign(const std::string& a, const std::string& b)
    {
        return a == b;
    }

    /**
    * THE CAMPAIGN BOUNDARY: this face serves \p campaign, and every
    * watermark is forgotten -- at EVERY adoption, whatever state the
    * service's machine is in (a reset riding the halt block would miss a
    * machine resting in st_NONE, which never enters it, and the next
    * campaign's round 1 would be measured against the previous campaign's
    * last round).
    */
    void adopt(const std::string& campaign)
    {
        m_Adopted = true;
        m_Campaign = campaign;
        m_LastIter.clear();
        m_Held = false;
        m_HeldCampaign.clear();
        m_Queued.clear();
        m_Boundary = false;
    }

    /**
    * A module of \p campaign is held until this face's
    * campaign boundary; the adopted campaign is still the one served.
    *
    * With \p queued, \p campaign is a module of another
    * submission held in arrival order, beside the held update: it joins
    * the queue (once) and nothing else changes. The first request under any
    * queued campaign is that campaign's boundary (judge()).
    */
    void hold(const std::string& campaign, bool queued = false)
    {
        if (queued)
        {
            if (std::find(m_Queued.begin(), m_Queued.end(), campaign) == m_Queued.end())
            {
                m_Queued.push_back(campaign);
            }
            return;
        }
        m_Held = true;
        m_HeldCampaign = campaign;
        m_Boundary = false;
    }

    /** The held module is discarded: nothing is held. */
    void release()
    {
        m_Held = false;
        m_HeldCampaign.clear();
        m_Boundary = false;
    }

    bool holding() const { return m_Held; }
    const std::string& heldCampaign() const { return m_HeldCampaign; }
    /** The queued campaigns, oldest first. */
    const std::vector<std::string>& queuedCampaigns() const { return m_Queued; }

    /**
    * True ONCE, for the request judge() took as the campaign
    * boundary -- \p key and \p iter are that sample's -- so its taker adopts
    * the held module before it answers that request, and no earlier request
    * of the previous campaign still queued is answered with it. The
    * same for a queued campaign's boundary; campaign() then names
    * the campaign whose module the taker adopts.
    */
    bool takeBoundary(const Key& key, unsigned long iter)
    {
        if (!m_Boundary || key != m_BoundaryKey || iter != m_BoundaryIter) return false;
        m_Boundary = false;
        return true;
    }

    /**
    * Forgets every watermark and keeps the adopted campaign: the
    * abandon path's reset (the campaign is over; the next adoption names the
    * next one and resets again).
    */
    void clearMarks()
    {
        m_LastIter.clear();
    }

    bool adopted() const { return m_Adopted; }
    const std::string& campaign() const { return m_Campaign; }

    /**
    * Decides one sample. ForeignSubmission leaves every watermark as it stands;
    * Stale leaves it too; Accepted records \p thisIter as the key's new
    * watermark. \p lastOut is the key's watermark before the call (0 for a
    * key never seen), for the caller's record.
    *
    * The watermark rule is the listener's, moved here unchanged: the first
    * sample for a key always passes; a later one must be strictly newer, or
    * be the IDL's wraparound (a count in the top 1/16 of the range followed
    * by one in the bottom 1/16).
    */
    pf_PriceSampleVerdict judge(
        const Key& key,
        const std::string& sampleCampaign,
        unsigned long thisIter,
        unsigned long& lastOut)
    {
        lastOut = 0UL;
        // The first sample of the held campaign is the boundary.
        if (m_Held && m_Adopted && sameCampaign(sampleCampaign, m_HeldCampaign)
            && !sameCampaign(sampleCampaign, m_Campaign))
        {
            adopt(m_HeldCampaign);
            m_Boundary = true;
            m_BoundaryKey = key;
            m_BoundaryIter = thisIter;
        }
        // The first sample of a queued campaign is ITS
        // boundary; the campaigns queued after it keep waiting.
        else if (m_Adopted && !sameCampaign(sampleCampaign, m_Campaign))
        {
            const std::vector<std::string>::iterator queued_it =
                std::find(m_Queued.begin(), m_Queued.end(), sampleCampaign);
            if (queued_it != m_Queued.end())
            {
                const std::vector<std::string> later(queued_it + 1, m_Queued.end());
                adopt(sampleCampaign);
                m_Queued = later;
                m_Boundary = true;
                m_BoundaryKey = key;
                m_BoundaryIter = thisIter;
            }
        }
        if (!m_Adopted || !sameCampaign(sampleCampaign, m_Campaign))
        {
            const std::map<Key, unsigned long>::const_iterator seen_it = m_LastIter.find(key);
            if (seen_it != m_LastIter.end()) lastOut = seen_it->second;
            return pf_PriceSampleVerdict::ForeignSubmission;
        }

        const std::map<Key, unsigned long>::iterator lastIter_it = m_LastIter.find(key);
        const bool firstForKey = (lastIter_it == m_LastIter.end());
        const unsigned long lastIter = firstForKey ? 0UL : lastIter_it->second;
        lastOut = lastIter;

        const bool isNewer = firstForKey
            || (thisIter > lastIter)
            || pf_IterationWrapped(lastIter, thisIter);   // the one spelling, pf_WatermarkWrap.h
        if (!isNewer)
        {
            return pf_PriceSampleVerdict::Stale;
        }

        if (firstForKey)
        {
            m_LastIter.emplace(key, thisIter);
        }
        else
        {
            lastIter_it->second = thisIter;
        }
        return pf_PriceSampleVerdict::Accepted;
    }

    /**
    * judge() and the campaign boundary in one step, under the one mutex its
    * owner holds: \p boundaryOut is true when this accepted sample is the boundary
    * judge() has just taken (takeBoundary() for exactly this sample). The
    * decision then travels with the request itself
    * (pf_ReducedCostsSnapshot::campaignBoundary), so a later sample with the
    * same key and iteration -- the next campaign's round 1 beside this one's
    * -- can neither take it nor be taken for it.
    */
    pf_PriceSampleVerdict judgeRequest(
        const Key& key,
        const std::string& sampleCampaign,
        unsigned long thisIter,
        unsigned long& lastOut,
        bool& boundaryOut)
    {
        const pf_PriceSampleVerdict verdict = judge(key, sampleCampaign, thisIter, lastOut);
        boundaryOut = verdict == pf_PriceSampleVerdict::Accepted && takeBoundary(key, thisIter);
        return verdict;
    }

    /** The key's watermark, or 0 when it has none. Diagnostic; the unit test reads it. */
    unsigned long watermark(const Key& key) const
    {
        const std::map<Key, unsigned long>::const_iterator it = m_LastIter.find(key);
        return (it == m_LastIter.end()) ? 0UL : it->second;
    }

private:

    bool m_Adopted = false;
    std::string m_Campaign;
    std::map<Key, unsigned long> m_LastIter;
    // The held module's campaign, and the boundary sample.
    bool m_Held = false;
    std::string m_HeldCampaign;
    bool m_Boundary = false;
    // The queued campaigns, oldest first.
    std::vector<std::string> m_Queued;
    Key m_BoundaryKey;
    unsigned long m_BoundaryIter = 0UL;
};
