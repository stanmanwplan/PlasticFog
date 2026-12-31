//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_ReannounceGate.h -- WHICH RE-ANNOUNCEMENT REQUEST A SERVICE ANSWERS,
// decided by the DDS publication that sent it, never by a clock.
//
// WHY NOT A CLOCK. Answering a re-announcement request only when the
// request's source timestamp (the Register's clock) is later than the
// service's own announcement (the service's clock) compares two clocks once a
// constellation spans two hosts, and a deployment would have to bound their
// skew.
//
// THE RULE. A Register publishes its request ONCE, at its startup, on its
// durable commands writer, so a reader that matches later is replayed it
// (App_Register_Service.cpp). A service's heartbeat opens its reader
// after the service's ADD, so the FIRST publication it hears a request from is
// the Register that ADD went to: recorded, and NOT answered. The same
// publication again is not answered. A request from any OTHER publication --
// a restarted Register is a new participant and a new writer -- is answered
// once, and that publication becomes the one recorded.
//
// WHY NOT SIMPLY ANSWER EVERY REQUEST. A second ADD for an id the Register
// holds prints a second acknowledgement (replaced=1,
// pf_RegService_Commands_Listener.cpp), and the runners COUNT the mark.
//
// THE KNOWN LIMIT. A Register restarted inside the moment between a service's
// ADD and its reader first hearing that Register's request is taken for the
// first one, and is not answered; the service's row comes back with its next
// heartbeat, as a skipped request's does.
//
// No DDS include: the caller casts SampleInfo::publication_handle to long long,
// so tests/unit/pf_ReannounceGate_Tests.cpp links nothing.

#ifndef PF_REANNOUNCE_GATE_H
#define PF_REANNOUNCE_GATE_H

/**
 * One per heartbeat's request reader. Not thread-safe: the heartbeat thread
 * alone consults it.
 */
class pf_ReannounceGate
{
public:

    /**
     * Whether a request published by \p publicationHandle is answered. The
     * first handle ever seen: recorded, false. The recorded handle: false.
     * Any other: recorded, true. Every value, 0 and negative included, is an
     * ordinary handle.
     */
    bool shouldAnswer(long long publicationHandle)
    {
        if (!m_HaveSeenOne)
        {
            m_HaveSeenOne = true;
            m_LastHandle = publicationHandle;
            return false;
        }
        if (publicationHandle == m_LastHandle)
        {
            return false;
        }
        m_LastHandle = publicationHandle;
        return true;
    }

private:

    long long m_LastHandle = 0LL;
    bool m_HaveSeenOne = false;
};

#endif // PF_REANNOUNCE_GATE_H
