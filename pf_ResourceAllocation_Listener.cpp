//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_ResourceAllocation_Listener.h"
#include "pf_IdentityDrops.h"

#include "pf_Error.h"
#include "pf_WatermarkWrap.h"

#include <iostream>

bool pf_ResourceAllocation_Listener::Key::operator<(const Key& other) const
{
    if (rmpId != other.rmpId) return rmpId < other.rmpId;
    if (rmpServiceId != other.rmpServiceId) return rmpServiceId < other.rmpServiceId;
    if (subprobId != other.subprobId) return subprobId < other.subprobId;
    return subprobServiceId < other.subprobServiceId;
}

void pf_ResourceAllocation_Listener::setSink(Sink sink)
{
    m_Sink = sink;
}

void pf_ResourceAllocation_Listener::setSubprobServiceId(unsigned long long subprobServiceId)
{
    m_SubprobServiceId = subprobServiceId;
}

void pf_ResourceAllocation_Listener::resetIterationWatermarks()
{
    const std::lock_guard<std::mutex> lock(m_Mutex);
    m_Watermarks.clear();
    m_Writers.clear();
    m_RetiredWriters.clear();
    m_HeardWriters.clear();
}

bool pf_ResourceAllocation_Listener::acceptIteration(
    unsigned long long rmpId,
    unsigned long long rmpServiceId,
    unsigned long long subprobId,
    unsigned long long subprobServiceId,
    unsigned long iterCount,
    long long writerInstance)
{
    Key key;
    key.rmpId = rmpId;
    key.rmpServiceId = rmpServiceId;
    key.subprobId = subprobId;
    key.subprobServiceId = subprobServiceId;

    const std::lock_guard<std::mutex> lock(m_Mutex);
    const std::map<Key, unsigned long>::iterator found = m_Watermarks.find(key);
    // A WRITER THE KEY HAS SEEN REPLACED STAYS REPLACED: its delayed samples belong to the generation before the
    // current writer's and are dropped and counted, never taken for a producer that started again (which would
    // reset the current writer's watermark), until resetIterationWatermarks() starts every key afresh.
    if (writerInstance != 0LL)
    {
        const std::map<Key, std::set<long long>>::const_iterator retired = m_RetiredWriters.find(key);
        if (retired != m_RetiredWriters.end() && retired->second.count(writerInstance) != 0U)
        {
            const std::map<Key, long long>::const_iterator current = m_Writers.find(key);
            pf_NoteIdentityDrop("RESOURCE_ALLOCATION",
                "rmpId=" + std::to_string(rmpId) + ",subprobServiceId=" + std::to_string(subprobServiceId)
                    + ",writer=" + std::to_string(writerInstance) + ",iter=" + std::to_string(iterCount),
                "writer=" + std::to_string(current != m_Writers.end() ? current->second : 0LL));
            return false;
        }
    }
    // A CHANGE OF WRITER starts the key's watermark afresh with the new writer, as a key heard for the first time
    // does: within one writer a count that is not newer is stale, but another writer's count is not this one's.
    // The writer replaced is RETIRED only by a restart -- a writer this key has never heard, counting at or below
    // the key's watermark, as a master that starts again counts from one: the replaced writer then belongs to the
    // producer's earlier life. A writer the key has heard before, or a new one counting above the watermark,
    // retires no one: the writer it replaced may still be live, and a live writer retired is a round that never
    // completes.
    bool producerRestarted = false;
    if (found != m_Watermarks.end() && writerInstance != 0LL)
    {
        const std::map<Key, long long>::const_iterator heard = m_Writers.find(key);
        producerRestarted = (heard != m_Writers.end() && heard->second != 0LL && heard->second != writerInstance);
        if (producerRestarted && m_HeardWriters[key].count(writerInstance) == 0U && iterCount <= found->second)
        {
            m_RetiredWriters[key].insert(heard->second);
        }
    }
    if (producerRestarted)
    {
        PF_LOG_INFO_NATIVE(
            pf_ErrorCategory::Solver,
            pf_ErrorCodes::SolverPricingDiag,
            "phase=resource_allocation; rmpId=" << rmpId
                << "; subprobServiceId=" << subprobServiceId
                << "; iterCount=" << iterCount << "; lastIter=" << found->second
                << "; outcome=producer_restarted",
            "A resource allocation arrived from a writer this key had not heard before; its rounds are counted afresh.");
    }
    const bool firstForKey = (found == m_Watermarks.end()) || producerRestarted;
    const unsigned long lastIter = firstForKey ? 0UL : found->second;

    // THE WRAP IS HONOURED, as the price
    // path's watermark honours it (pf_PriceWatermark::judge(), through the one
    // spelling in pf_WatermarkWrap.h): a count in the top sixteenth of the
    // range followed by one in the bottom sixteenth is the IDL's reset, never
    // a stale sample. Every other count that is not strictly newer is stale.
    const bool wrapped = !firstForKey && pf_IterationWrapped(lastIter, iterCount);
    if (!firstForKey && iterCount <= lastIter && !wrapped)
    {
        PF_LOG_WARNING_NATIVE(
            pf_ErrorCategory::Transport,
            pf_ErrorCodes::TransportStaleReply,
            "rmpId=" << rmpId
                << "; subprobServiceId=" << subprobServiceId
                << "; iterCount=" << iterCount << "; lastIter=" << lastIter,
            "Discarded a stale resource allocation.");
        return false;
    }

    if (wrapped)
    {
        // Said out loud, in the master's resource diagnostic style, so a lane
        // can read that the wrap is taken and not merely that nothing is
        // discarded.
        PF_LOG_INFO_NATIVE(
            pf_ErrorCategory::Solver,
            pf_ErrorCodes::SolverPricingDiag,
            "phase=resource_allocation; rmpId=" << rmpId
                << "; subprobServiceId=" << subprobServiceId
                << "; iterCount=" << iterCount << "; lastIter=" << lastIter
                << "; outcome=wrap_accepted",
            "Accepted a resource allocation whose iteration count wrapped to the IDL's reset value.");
    }

    m_Watermarks[key] = iterCount;
    if (writerInstance != 0LL)
    {
        m_Writers[key] = writerInstance;
        m_HeardWriters[key].insert(writerInstance);
    }
    return true;
}

void pf_ResourceAllocation_Listener::on_data_available(DDS::DataReader_ptr reader)
{
    pfMessenger::RESOURCE_ALLOCATIONDataReader_var reader_i =
        pfMessenger::RESOURCE_ALLOCATIONDataReader::_narrow(reader);

    if (!reader_i)
    {
        PF_RETURN_ERROR_VOID_NATIVE(
            pf_ErrorCategory::Transport,
            pf_ErrorCodes::TransportTypeMismatch,
            "operation=_narrow",
            "Transport entity did not match the expected message type.");
    }

    pfMessenger::RESOURCE_ALLOCATION message;
    DDS::SampleInfo info;

    // Drain every available sample per trigger rather than one: a single take
    // per notification strands queued samples until the next arrival wakes the
    // listener again. Same reason as pf_ReducedCosts_Listener.
    DDS::ReturnCode_t error;
    while ((error = reader_i->take_next_sample(message, info)) == DDS::RETCODE_OK)
    {
        if (!info.valid_data) continue;

        // Addressed elsewhere. The topic is content-filtered on the way in,
        // but the key is checked here too: a filter that failed to install
        // would otherwise let this service solve another child's allocation
        // and answer with a cut over the wrong coupling.
        if (m_SubprobServiceId != 0ULL && message.subprobServiceId != m_SubprobServiceId)
        {
            continue;
        }

        // STALE DROP, ahead of every other action on this sample. An
        // allocation from an earlier iteration must never be solved: the
        // response would carry that earlier iterCount and be discarded by the
        // master anyway, after Clp had already burned the time.
        //
        // The decision itself is acceptIteration(), a function of its own so
        // the rejection can be asserted by a unit test rather than only
        // observed through a constellation.
        if (!acceptIteration(
                message.rmpId,
                message.rmpServiceId,
                message.subprobId,
                message.subprobServiceId,
                message.iterCount,
                static_cast<long long>(info.publication_handle)))
        {
            continue;
        }

        // searchNodeId is echoed with a warn-not-reject discipline: the
        // field is reserved and always 0 in this release, so a non-zero value
        // is a peer from a future build rather than a fault. Warn, carry it
        // through unchanged, and let the response echo it.
        if (message.searchNodeId != 0ULL)
        {
            PF_LOG_WARNING_NATIVE(
                pf_ErrorCategory::Transport,
                pf_ErrorCodes::InvalidData,
                "searchNodeId=" << message.searchNodeId,
                "A resource allocation carried a reserved searchNodeId; it is echoed unchanged.");
        }

        pf_AllocationSnapshot snapshot;
        snapshot.rmpId = message.rmpId;
        snapshot.rmpServiceId = message.rmpServiceId;
        snapshot.subprobId = message.subprobId;
        snapshot.subprobServiceId = message.subprobServiceId;
        snapshot.iterCount = message.iterCount;
        snapshot.searchNodeId = message.searchNodeId;
        snapshot.payloadKind = message.payloadKind.in() ? message.payloadKind.in() : "";
        snapshot.payloadJson = message.payloadJson.in() ? message.payloadJson.in() : "";

        // Commands copied BY VALUE, field by field, exactly as
        // pf_ReducedCosts_Listener does it. No raw pf_Command* is ever
        // retained -- pf_Commands ownership semantics are untouched (R6).
        for (unsigned int cmdIdx = 0;
             cmdIdx < message.commands.pf_Command_seq.length(); cmdIdx++)
        {
            pfCmd_ns::pfCmd aCommand;
            aCommand.command = message.commands.pf_Command_seq[cmdIdx].command;
            for (unsigned int optIdx = 0;
                 optIdx < message.commands.pf_Command_seq[cmdIdx].options.commandOption_seq.length();
                 optIdx++)
            {
                aCommand.options.push_back(
                    std::make_pair(
                        std::string(message.commands.pf_Command_seq[cmdIdx]
                                        .options.commandOption_seq[optIdx].option.in()),
                        std::string(message.commands.pf_Command_seq[cmdIdx]
                                        .options.commandOption_seq[optIdx].value.in())));
            }
            snapshot.commands.push_back(aCommand);
        }

        if (m_Sink) m_Sink(snapshot);
    }
}

void pf_ResourceAllocation_Listener::on_requested_deadline_missed(
    DDS::DataReader_ptr, const DDS::RequestedDeadlineMissedStatus&)
{
}

void pf_ResourceAllocation_Listener::on_requested_incompatible_qos(
    DDS::DataReader_ptr, const DDS::RequestedIncompatibleQosStatus&)
{
}

void pf_ResourceAllocation_Listener::on_sample_rejected(
    DDS::DataReader_ptr, const DDS::SampleRejectedStatus&)
{
}

void pf_ResourceAllocation_Listener::on_liveliness_changed(
    DDS::DataReader_ptr, const DDS::LivelinessChangedStatus& status)
{
    // Log-only, exactly as on the price pair: the frozen CSV names
    // ev_transport_fault but defines no transition rows for it, so dispatching
    // an event here would be inventing machine behaviour rather than
    // transcribing it.
    PF_LOG_WARNING_NATIVE(
        pf_ErrorCategory::Transport,
        pf_ErrorCodes::TransportLivelinessLost,
        "alive_count=" << status.alive_count
            << "; not_alive_count=" << status.not_alive_count
            << "; alive_count_change=" << status.alive_count_change
            << "; not_alive_count_change=" << status.not_alive_count_change,
        "Liveliness changed on a matched peer of the resource allocation/response pair.");
}

void pf_ResourceAllocation_Listener::on_subscription_matched(
    DDS::DataReader_ptr, const DDS::SubscriptionMatchedStatus&)
{
}

void pf_ResourceAllocation_Listener::on_sample_lost(
    DDS::DataReader_ptr, const DDS::SampleLostStatus&)
{
}
