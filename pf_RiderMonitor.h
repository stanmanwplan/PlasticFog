//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

//===========================================================================//
// THE EVIDENCE SEAM (docs/design/rider_timeouts.md s5, s6).
//
// ONE adapter-shaped unit, and the only place in this build that turns a
// transport observation into the neutral peer vocabulary. Everything that
// consumes a peer state consumes pf_RiderPeerObservation and never a DDS type,
// so the vocabulary can outlive the transport that produced it.
//
// THE CONTRACT THIS UNIT IS BUILT TO (s6, all four clauses):
//
//  1. THE DEADLINE IS NORMATIVE, ALIVENESS IS BEST-EFFORT. Nothing here is
//     consulted by DETECTION. observe() is called only AFTER a deadline has
//     already expired, and its answer cannot move that answer.
//
//  2. STANDARD DCPS STATUSES AND QoS ONLY. The whole permitted surface is the
//     publication-match status of the writer the rider already travels on --
//     DDS::DataWriter::get_publication_matched_status(), a DDS specification
//     operation on an entity this build already creates. NO QoS is set, NO
//     listener is installed, NO status mask is changed, and NO entity is
//     created. A status mask governs listener CALLBACKS; reading a status
//     plainly is always permitted, which is why this seam needs no QoS change
//     to exist.
//
//  3. NEVER DISCOVERY-BACKEND-SPECIFIC. No InfoRepo table, no RTPS internal,
//     no participant registry, no side channel. The same two integers are
//     produced under InfoRepo discovery and under RTPS discovery, and where
//     they cannot be produced the answer is Unknown rather than a guess.
//
//  4. THE SEAM MAY ONLY WIDEN Unknown. It never contradicts a deadline, never
//     retracts a response and is never consulted before a deadline expires.
//
// THE NO-SEAM EQUIVALENCE, s6.1, STRUCTURALLY. A build with no seam at all
// behaves EXACTLY as a seam that reports Unknown, because "no seam" and
// "nothing observed" are the SAME OBJECT here: pf_RiderPeerObservation's
// default-constructed value is {Unknown, "none"}, and that is precisely what
// observe() returns for a null writer, for a failed status read, and for a
// caller that never calls it at all. There is exactly ONE spelling of absence
// and no code path can produce a second, which is what makes the equivalence a
// property of the type rather than of the discipline of its callers.
//
// WHY HEADER-ONLY. The build's source list is enumerated by hand, and every
// function here is small, branch-only and has one caller, so an inline unit
// costs nothing and needs no build-system change.
//===========================================================================//

#include <dds/DdsDcpsInfrastructureC.h>
#include <dds/DdsDcpsPublicationC.h>

#include <string>

/**
* The NEUTRAL peer vocabulary of docs/design/rider_timeouts.md s5, verbatim and
* in the memo's own order. Every value describes what is OBSERVED and none of
* them describes what it MEANS, which is the whole reason the vocabulary is
* four values and not a boolean.
*
* Unknown is a FIRST-CLASS VALUE AND NOT AN ERROR (s5). It covers "nothing is
* observed either way", and it explicitly covers "the seam is not consulted".
*/
enum class pf_RiderPeerState
{
    /** The peer is currently asserting itself on the relevant topic. */
    Asserting,

    /** The peer's process is up, with no assertion observed on the topic. */
    ProcessAlive,

    /** The peer is observed to leave. */
    Departed,

    /** Nothing is observed either way, including "not consulted". */
    Unknown
};

/** The record spelling of a peer state. Neutral words, no transport nouns. */
inline const char* pf_RiderPeerStateToString(pf_RiderPeerState state) noexcept
{
    switch (state)
    {
    case pf_RiderPeerState::Asserting:    return "asserting";
    case pf_RiderPeerState::ProcessAlive: return "process_alive";
    case pf_RiderPeerState::Departed:     return "departed";
    case pf_RiderPeerState::Unknown:      break;
    }
    return "unknown";
}

/**
* One observation, and its PROVENANCE.
*
* s4: "a peerState with no stated provenance is an opinion". evidenceSource is
* therefore not decoration -- it is what lets a reader weigh the one field of
* the failure record that is not exact.
*
* The default-constructed value is the ONE spelling of absence: Unknown with
* source "none". See the no-seam equivalence in this file's header comment.
*
* THE SOURCE NAMES NO DDS API (s4's neutrality rule applied to provenance, and
* the record's own "no DDS API name in user-facing text" rule). The seam that
* exists is spelled "endpoint_presence" -- what is observed is that peer
* endpoints for this exchange were, or were no longer, present -- and not by
* the name of the operation that produced it. A deployment that answered the
* same question through a different mechanism would report the same source.
*/
struct pf_RiderPeerObservation
{
    pf_RiderPeerState state = pf_RiderPeerState::Unknown;
    std::string evidenceSource = "none";

    /**
     * The two counts the observation rests on, or -1 when it rests on none.
     * Carried for the record's RECORDED half only; nothing branches on them
     * outside pf_RiderMonitor::observe().
     */
    int peersPresent = -1;
    int peersEverPresent = -1;
};

/**
* THE SEAM. One method, one entity, one question: are the peer endpoints of the
* rider exchange still present?
*
* WHAT IT CAN AND CANNOT ANSWER, stated because the limit is the interesting
* part. The permitted surface gives COUNTS, not identities: the DDS
* specification's SubscriptionBuiltinTopicData carries no content-filter
* expression, and this build's children are distinguished from one another only
* by the filter expression on their reduced-costs reader. So the seam can say
* "every peer that is ever here is gone" exactly, and it can say "no peer has
* left" exactly, and BETWEEN those two it cannot attribute the loss to the one
* child that owes this rider. The honest answer in that middle case is Unknown,
* and it is returned rather than guessed -- manufacturing an attribution is the
* precise failure mode s5's "unknown is first-class" clause exists to forbid.
*
* Attribution could be recovered by putting the service id in the DataReader's
* USER_DATA QoS, which is a matched-QoS change on every child endpoint. That is
* deliberately NOT done: see s6.2's permitted surface.
*/
class pf_RiderMonitor
{
public:

    /**
    * Observes the rider exchange's peer endpoints.
    *
    * \p riderWriter is the DataWriter the rider is published on -- the SAME
    * entity, not a second one created to watch it, which is what keeps the
    * observation about the exchange that actually timed out.
    *
    * Returns the ONE spelling of absence for a null writer and for a status
    * read that does not succeed. It never throws: it is called on the solver
    * thread inside a pricing round, and an exception there would convert a
    * best-effort observation into a run failure -- exactly the inversion of
    * quality that s6.1 forbids.
    */
    pf_RiderPeerObservation observe(DDS::DataWriter* riderWriter) const
    {
        pf_RiderPeerObservation observation;
        if (riderWriter == nullptr)
        {
            return observation;
        }

        DDS::PublicationMatchedStatus matched;
        matched.current_count = 0;
        matched.current_count_change = 0;
        matched.total_count = 0;
        matched.total_count_change = 0;

        DDS::ReturnCode_t status = DDS::RETCODE_ERROR;
        try
        {
            status = riderWriter->get_publication_matched_status(matched);
        }
        catch (...)
        {
            return observation;
        }

        if (status != DDS::RETCODE_OK)
        {
            return observation;
        }

        observation.evidenceSource = "endpoint_presence";
        observation.peersPresent = static_cast<int>(matched.current_count);
        observation.peersEverPresent = static_cast<int>(matched.total_count);
        observation.state = classify(observation.peersPresent, observation.peersEverPresent);
        return observation;
    }

    /**
    * The classification, separated from the read so the rule is readable and
    * so it can be stated in the report as a table rather than as prose.
    *
    *   everPresent == 0                  Unknown       nothing is ever there
    *   present == 0  && everPresent > 0  Departed      all peers left; this one is among them
    *   present <  everPresent            Unknown       a peer left, and WHICH is not observable
    *   present >= everPresent            ProcessAlive  no peer has left
    *
    * Asserting is NOT PRODUCIBLE from endpoint presence and is never returned
    * by this build. It is the value a finite LIVELINESS lease would produce,
    * and this monitor reads endpoint presence only. Returning ProcessAlive where
    * only Asserting would be stronger is the conservative direction: it claims
    * less about the peer, never more.
    */
    static pf_RiderPeerState classify(int present, int everPresent) noexcept
    {
        if (everPresent <= 0)      return pf_RiderPeerState::Unknown;
        if (present <= 0)          return pf_RiderPeerState::Departed;
        if (present < everPresent) return pf_RiderPeerState::Unknown;
        return pf_RiderPeerState::ProcessAlive;
    }
};
