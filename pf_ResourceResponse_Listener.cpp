//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_ResourceResponse_Listener.h"

#include "pf_Error.h"

#include <iostream>

void pf_ResourceResponse_Listener::setSink(Sink sink)
{
    m_Sink = sink;
}

void pf_ResourceResponse_Listener::setRmpServiceId(unsigned long long rmpServiceId)
{
    m_RmpServiceId = rmpServiceId;
}

void pf_ResourceResponse_Listener::setPeerLiveness(pf_PeerLiveness* peers_ptr)
{
    m_Peers_ptr = peers_ptr;
}

void pf_ResourceResponse_Listener::setCollectingIteration(unsigned long iterCount)
{
    const std::lock_guard<std::mutex> lock(m_Mutex);
    m_CollectingIteration = iterCount;
}

unsigned long pf_ResourceResponse_Listener::lateResponseCount() const
{
    const std::lock_guard<std::mutex> lock(m_Mutex);
    return m_LateResponses;
}

void pf_ResourceResponse_Listener::on_data_available(DDS::DataReader_ptr reader)
{
    pfMessenger::RESOURCE_RESPONSEDataReader_var reader_i =
        pfMessenger::RESOURCE_RESPONSEDataReader::_narrow(reader);

    if (!reader_i)
    {
        PF_RETURN_ERROR_VOID_NATIVE(
            pf_ErrorCategory::Transport,
            pf_ErrorCodes::TransportTypeMismatch,
            "operation=_narrow",
            "Transport entity did not match the expected message type.");
    }

    pfMessenger::RESOURCE_RESPONSE message;
    DDS::SampleInfo info;

    DDS::ReturnCode_t error;
    while ((error = reader_i->take_next_sample(message, info)) == DDS::RETCODE_OK)
    {
        if (!info.valid_data) continue;

        if (m_RmpServiceId != 0ULL && message.rmpServiceId != m_RmpServiceId)
        {
            continue;
        }

        // THE HANDLE LEARNS ITS ID -- every response of
        // this master's children, a late one too: it still proves who writes
        // under the handle.
        pf_PeerLiveness* const peers_ptr = m_Peers_ptr.load();
        if (peers_ptr != nullptr && info.publication_handle != DDS::HANDLE_NIL
            && message.subprobServiceId != 0ULL)
        {
            peers_ptr->learn(
                static_cast<pf_PeerLiveness::Handle>(info.publication_handle), message.subprobServiceId);
        }

        // EXACT-ROUND DROP. See the header: a cut is derived from a specific
        // allocation, so a response from another round must not be credited
        // to the one in flight. It is counted rather than silently discarded,
        // because a rising late count is how a reply timeout that is really a
        // slow child rather than a dead one shows itself.
        {
            const std::lock_guard<std::mutex> lock(m_Mutex);
            if (m_CollectingIteration != 0UL && message.iterCount != m_CollectingIteration)
            {
                ++m_LateResponses;
                PF_LOG_WARNING_NATIVE(
                    pf_ErrorCategory::Transport,
                    pf_ErrorCodes::TransportStaleReply,
                    "subprobServiceId=" << message.subprobServiceId
                        << "; iterCount=" << message.iterCount
                        << "; collecting=" << m_CollectingIteration,
                    "Discarded a resource response belonging to another round.");
                continue;
            }
        }

        if (message.searchNodeId != 0ULL)
        {
            PF_LOG_WARNING_NATIVE(
                pf_ErrorCategory::Transport,
                pf_ErrorCodes::InvalidData,
                "searchNodeId=" << message.searchNodeId,
                "A resource response carried a reserved searchNodeId; it is accepted unchanged.");
        }

        pf_ResponseSnapshot snapshot;
        snapshot.rmpId = message.rmpId;
        snapshot.rmpServiceId = message.rmpServiceId;
        snapshot.subprobId = message.subprobId;
        snapshot.subprobServiceId = message.subprobServiceId;
        snapshot.iterCount = message.iterCount;
        snapshot.searchNodeId = message.searchNodeId;
        snapshot.payloadKind = message.payloadKind.in() ? message.payloadKind.in() : "";
        snapshot.payloadJson = message.payloadJson.in() ? message.payloadJson.in() : "";
        snapshot.subproblemFeasible = message.subproblemFeasible;
        snapshot.qualityMetric = message.qualityMetric;

        if (m_Sink) m_Sink(snapshot);
    }
}

void pf_ResourceResponse_Listener::on_requested_deadline_missed(
    DDS::DataReader_ptr, const DDS::RequestedDeadlineMissedStatus&)
{
}

void pf_ResourceResponse_Listener::on_requested_incompatible_qos(
    DDS::DataReader_ptr, const DDS::RequestedIncompatibleQosStatus&)
{
}

void pf_ResourceResponse_Listener::on_sample_rejected(
    DDS::DataReader_ptr, const DDS::SampleRejectedStatus&)
{
}

void pf_ResourceResponse_Listener::on_liveliness_changed(
    DDS::DataReader_ptr, const DDS::LivelinessChangedStatus& status)
{
    // AND THE MARK, as the price pair's listener
    // marks: not_alive_count up -> lost by the lease; alive_count down with no
    // not-alive -> unmatched; alive_count up -> alive again. A handle no
    // response has named marks nothing.
    const char* mark = "none";
    unsigned long long markedId = 0ULL;
    pf_PeerLiveness* const livenessPeers_ptr = m_Peers_ptr.load();
    if (livenessPeers_ptr != nullptr && status.last_publication_handle != DDS::HANDLE_NIL)
    {
        const pf_PeerLiveness::Handle handle = status.last_publication_handle;
        if (status.not_alive_count_change > 0)
        {
            if (livenessPeers_ptr->markLost(handle, pf_PeerTransition::NotAlive)) mark = "lost:not_alive";
        }
        else if (status.alive_count_change < 0)
        {
            if (livenessPeers_ptr->markLost(handle, pf_PeerTransition::Unmatched)) mark = "lost:unmatched";
        }
        else if (status.alive_count_change > 0)
        {
            if (livenessPeers_ptr->markAlive(handle)) mark = "alive";
        }
        markedId = livenessPeers_ptr->idOfHandle(handle);
    }
    PF_LOG_WARNING_NATIVE(
        pf_ErrorCategory::Transport,
        pf_ErrorCodes::TransportLivelinessLost,
        "alive_count=" << status.alive_count
            << "; not_alive_count=" << status.not_alive_count
            << "; alive_count_change=" << status.alive_count_change
            << "; not_alive_count_change=" << status.not_alive_count_change
            << "; publication_handle=" << status.last_publication_handle
            << "; service_id=" << (markedId != 0ULL ? std::to_string(markedId) : std::string("unknown"))
            << "; mark=" << mark,
        "Liveliness changed on a matched peer of the resource allocation/response pair.");
}

void pf_ResourceResponse_Listener::on_subscription_matched(
    DDS::DataReader_ptr, const DDS::SubscriptionMatchedStatus& status)
{
    // A response writer that LEFT is a dead or departed
    // child -- unmatched when its handle is learned; matched again is alive.
    pf_PeerLiveness* const matchedPeers_ptr = m_Peers_ptr.load();
    if (matchedPeers_ptr == nullptr || status.last_publication_handle == DDS::HANDLE_NIL) return;
    const pf_PeerLiveness::Handle handle = status.last_publication_handle;
    if (status.current_count_change < 0) (void)matchedPeers_ptr->markLost(handle, pf_PeerTransition::Unmatched);
    else if (status.current_count_change > 0) (void)matchedPeers_ptr->markAlive(handle);
}

void pf_ResourceResponse_Listener::on_sample_lost(
    DDS::DataReader_ptr, const DDS::SampleLostStatus&)
{
}
