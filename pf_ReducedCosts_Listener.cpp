#include <sstream>
//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
 
#include "pf_Association.h"   // the transport's association helpers: match timelines, child restart requests, the reduced-cost counters
#include "pf_ReducedCosts_Listener.h"

#include "pf_Error.h"
#include "pf_Chaos.h"   // drop_first_price_samples
#include "pf_WireTrace.h"   // the wire trace's records and file, and the reply wait's slices hook
void pf_ReducedCosts_Listener::on_requested_deadline_missed
(
    DDS::DataReader_ptr /*reader*/,
    const DDS::RequestedDeadlineMissedStatus& /*status*/
)
{
#if Debug_Output >= 1
    std::cout << "\n= = = = = = = pf_ReducedCosts_Listener::on_requested_deadline_missed() = = = = = = =\n";
#endif
}

void pf_ReducedCosts_Listener::on_requested_incompatible_qos
(
    DDS::DataReader_ptr /*reader*/,
    const DDS::RequestedIncompatibleQosStatus& /*status*/
)
{
#if Debug_Output >= 1
    std::cout << "\n= = = = = = = pf_ReducedCosts_Listener::on_requested_incompatible_qos() = = = = = = =\n";
#endif
}

void pf_ReducedCosts_Listener::on_sample_rejected
(
    DDS::DataReader_ptr /*reader*/,
    const DDS::SampleRejectedStatus& /*status*/
)
{
#if Debug_Output >= 1
    std::cout << "\n= = = = = = = pf_ReducedCosts_Listener::on_sample_rejected() = = = = = = =\n";
#endif
}

void pf_ReducedCosts_Listener::on_liveliness_changed
(
    DDS::DataReader_ptr /*reader*/,
    const DDS::LivelinessChangedStatus& status
)
{
#if Debug_Output >= 1
    std::cout << "\n= = = = = = = pf_ReducedCosts_Listener::on_liveliness_changed() = = = = = = =\n";
#endif

	// LOG ONLY, deliberately.
	//
	// The transition CSV names ev_transport_fault but defines NO transition
	// rows for it, so dispatching an event here would be inventing machine
	// behaviour rather than transcribing it.
	//
	// The DELTAS carry the information: alive_count_change and
	// not_alive_count_change say what just happened, where the absolute
	// counts only say where things ended up.
	PF_LOG_WARNING_NATIVE(
		pf_ErrorCategory::Transport,
		pf_ErrorCodes::TransportLivelinessLost,
		"alive_count=" << status.alive_count
			<< "; not_alive_count=" << status.not_alive_count
			<< "; alive_count_change=" << status.alive_count_change
			<< "; not_alive_count_change=" << status.not_alive_count_change,
		"Liveliness changed on a matched peer of the pricing request/reply pair.");
}

void pf_ReducedCosts_Listener::on_data_available(DDS::DataReader_ptr reader)
{

#if Debug_Output >= 1
    std::cout << "\n= = = = = = = pf_ReducedCosts_Listener::on_data_available() = = = = = = =\n";
#endif

    pfMessenger::REDUCED_COSTSDataReader_var reader_i =
        pfMessenger::REDUCED_COSTSDataReader::_narrow(reader);

    if (!reader_i)
    {
        PF_RETURN_ERROR_VOID_NATIVE(
            pf_ErrorCategory::Transport,
            pf_ErrorCodes::TransportTypeMismatch,
            "operation=_narrow",
            "Transport entity did not match the expected message type.");
    }

    // THE MAILBOX, LOADED ONCE from the courier's slot for
    // this callback; every use below is of this copy. The service's main owns
    // it and retires the slot only after this reader is deleted, so null means
    // the wiring is not in place: nothing here can be stale-guarded, and the
    // samples are left for a later callback.
    const std::shared_ptr<pf_Utilize_ReducedCosts> utilize_ptr =
        (m_ConstructsCourier_ptr != nullptr)
            ? m_ConstructsCourier_ptr->getUtilizeReducedCosts()
            : nullptr;
    if (utilize_ptr == nullptr)
    {
#if Debug_Output >= 1
        std::cout << "pf_ReducedCosts_Listener::on_data_available(): no pf_Utilize_ReducedCosts is wired; nothing taken.\n";
#endif
        return;
    }

    pfMessenger::REDUCED_COSTS message;
    DDS::SampleInfo info;

    // Drain every available sample per trigger rather than one: a single take
    // per notification strands queued samples until the next arrival wakes the
    // listener again.
    DDS::ReturnCode_t error;

    while ((error = reader_i->take_next_sample(message, info)) == DDS::RETCODE_OK)
    {
        // pf_Association.h: what this reader delivered,
        // by the id each sample is addressed to. Unset: one static comparison.
        if (pf_AssocRecord() && info.valid_data)
        {
            pf_RcCount(reader, message.subprobServiceId);
        }

#if Display_Timing == 1
        std::cout << "\npf_ReducedCosts_Listener::on_data_available()\n";
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cout);
            pf_record << "SampleInfo.sample_rank = " << info.sample_rank << std::endl;
            std::cout << pf_record.str();
            std::cout.flush();
        }
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cout);
            pf_record << "SampleInfo.instance_state = " << info.instance_state << std::endl;
            std::cout << pf_record.str();
            std::cout.flush();
        }
        std::cout << "Time = ";
        time_t now;
        now = time(0);
        char* dt;
        dt = ctime(&now);
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cout);
            pf_record << "The time in milliseconds is: " << dt << std::endl;
            std::cout << pf_record.str();
            std::cout.flush();
        }
        std::cout << "\n";
#endif

        // Stale-price defense, ahead of every other action on this sample: a
        // price set from an earlier iteration must never be solved, because
        // the reply would carry that earlier iterCount and be discarded by the
        // RMP anyway, after SYMPHONY has already burned the time.
        //
        // m_LastIter is also cleared at a campaign boundary by the solver
        // manager thread (resetIterationWatermarks()), so the read-modify-write
        // below runs under the map's mutex rather than relying on this reader's
        // receive thread being its only toucher.
        // THE CHAOS KNOB drop_first_price_samples. This child
        // ignores the first n price samples it receives after an adoption --
        // the root published, the child is silent -- a lost sample's symptom
        // without the transport; the named outcome the product owes is the
        // master's reply-timeout record for this child (pf_Chaos.h). Unset,
        // this is one untaken branch.
        if (info.valid_data && pf_Chaos::instance().drop_first_price_samples)
        {
            // The knob drops PRICES. A request for this child's model or for a point's confirmation travels on the
            // same topic and is not a price: it passes, and is not counted.
            bool price = true;
            for (unsigned int cmdIdx = 0; price && cmdIdx < message.commands.pf_Command_seq.length(); cmdIdx++)
            {
                for (unsigned int optIdx = 0; optIdx < message.commands.pf_Command_seq[cmdIdx].options.commandOption_seq.length(); optIdx++)
                {
                    const char* const optionName = message.commands.pf_Command_seq[cmdIdx].options.commandOption_seq[optIdx].option.in();
                    if (optionName != nullptr
                        && (std::string(optionName) == "pf.oracle.gather" || std::string(optionName) == "pf.oracle.confirm"))
                    {
                        price = false;
                        break;
                    }
                }
            }
            bool drop = false;
            if (price)
            {
                const std::lock_guard<std::mutex> dropLock(
                    utilize_ptr->m_LastIterMutex);
                if (utilize_ptr->m_ChaosPriceSamplesDropped
                    < pf_Chaos::instance().drop_first_price_samples)
                {
                    utilize_ptr->m_ChaosPriceSamplesDropped++;
                    drop = true;
                }
            }
            if (drop)
            {
                pf_Chaos::applied("drop_first_price_samples", pf_Chaos::instance().drop_first_price_samples);
                continue;
            }
        }

        // Whether the judge below took THIS sample as its campaign's boundary, carried into the sample's snapshot.
        bool requestBoundary = false;
        if (info.valid_data)
        {
            const pf_PriceWatermark::Key reducedCostKey(
                    message.rmpId,
                    message.rmpServiceId,
                    message.subprobId,
                    message.subprobServiceId);

            // THE SAMPLE'S CAMPAIGN: the master's
            // correlation id rides in the sample's retCode.value, and the
            // campaign token is its submission field. Empty for a master
            // whose module carries no correlation id (the legacy path).
            const std::string sampleCorrelationId(
                message.retCode.value.in() != nullptr ? message.retCode.value.in() : "");
            const std::string sampleCampaign =
                pf_PriceWatermark::campaignOfCorrelationId(sampleCorrelationId);

            const std::lock_guard<std::mutex> lastIterLock(
                utilize_ptr->m_LastIterMutex);

            const unsigned long thisIter =
                static_cast<unsigned long>(message.iterCount);

            // The IDL states that iterCount increments until it reaches its
            // max value and is then reset to 1; the watermark admits that
            // wraparound and nothing else older (pf_PriceWatermark::judge()).
            // Ahead of it: a sample of a campaign this face did not
            // adopt -- or any sample before the first adoption -- is dropped
            // here with ONE record and touches neither the watermark nor the
            // machine, so a master still pricing the previous campaign cannot
            // make this campaign's round 1 look stale.
            unsigned long lastIter = 0UL;
            const pf_PriceSampleVerdict verdict = utilize_ptr->m_Watermark.judgeRequest(
                reducedCostKey, sampleCampaign, thisIter, lastIter, requestBoundary);

            if (verdict == pf_PriceSampleVerdict::ForeignSubmission)
            {
                PF_LOG_WARNING_NATIVE(
                    pf_ErrorCategory::Transport,
                    pf_ErrorCodes::PricingForeignSubmission,
                    "submission=" << (sampleCampaign.empty() ? "-" : sampleCampaign)
                        << "; expected_submission="
                        << (utilize_ptr->m_Watermark.adopted()
                            ? (utilize_ptr->m_Watermark.campaign().empty()
                                ? std::string("-") : utilize_ptr->m_Watermark.campaign())
                            : std::string("none"))
                        << "; iteration=" << thisIter
                        << "; rmp_service_id=" << message.rmpServiceId
                        << "; rmp_id=" << message.rmpId
                        << "; subprob_service_id=" << message.subprobServiceId
                        << "; last_accepted_iteration=" << lastIter,
                    "Dropped a set of price variables of a campaign this service did not adopt; the watermark is unchanged.");
                // THE WIRE TRACE: a request the child TOOK and
                // did not process. A wedge in which the parent sent and the
                // child discarded looks identical to a lost request unless the
                // discard is on the stream.
                pf_WireLine("drop", "REDUCED_COSTS",
                    message.rmpServiceId, message.subprobServiceId,
                    message.rmpId, message.subprobId, thisIter, 0UL, -1,
                    sampleCorrelationId, "foreign_submission");
                continue;
            }

            if (verdict == pf_PriceSampleVerdict::Stale)
            {
                PF_LOG_WARNING_NATIVE(
                    pf_ErrorCategory::Transport,
                    pf_ErrorCodes::TransportStaleReply,
                    "reason=price iteration not newer than the last accepted one"
                        << "; rmp_id=" << message.rmpId
                        << "; rmp_service_id=" << message.rmpServiceId
                        << "; subprob_id=" << message.subprobId
                        << "; subprob_service_id=" << message.subprobServiceId
                        << "; got_iteration=" << thisIter
                        << "; last_accepted_iteration=" << lastIter,
                    "Discarded a stale set of price variables.");
                // THE WIRE TRACE, the same reason as above.
                pf_WireLine("drop", "REDUCED_COSTS",
                    message.rmpServiceId, message.subprobServiceId,
                    message.rmpId, message.subprobId, thisIter, 0UL, -1,
                    sampleCorrelationId, "stale");
                continue;
            }

            // Accepted: the watermark is advanced by judge(). The campaign's
            // correlation id is kept for the leaf's failure record.
            utilize_ptr->m_CampaignCorrelationId = sampleCorrelationId;

            // THE WIRE TRACE: THE REQUEST'S RECEIPT, recorded
            // where the sample is ACCEPTED and not where it is taken, so a
            // `recv` line means the child is going to act on this request.
            // Writes nothing with PF_TEST_WIRE_TRACE unset.
            pf_WireLine("recv", "REDUCED_COSTS",
                message.rmpServiceId, message.subprobServiceId,
                message.rmpId, message.subprobId, thisIter, 0UL, -1,
                sampleCorrelationId, "-");
        }

        // From here on this listener is thin: it snapshots the sample and
        // hands it to the Subprob Service's own event loop. Running the
        // SYMPHONY solve and publishing the reply from inside this DDS callback
        // would execute a multi-second solve on an OpenDDS receive thread and
        // block every further delivery on this reader for its duration.
        //
        // Everything captured below is BY VALUE. The listener returns as soon
        // as the event is queued, so nothing may point back into the sample,
        // into the DataReader's buffers, or into a pf_Commands owned here.

        if (info.valid_data)
        {

#if Debug_Output >= 1
            std::cout << "\npf_ReducedCosts_Listener::on_data_available()\n";
            std::cout << "Valid data\n";
#endif

            pf_ReducedCostsSnapshot snapshot;

            // Retrieve the basic reduced-cost message info
            snapshot.rmpId = message.rmpId;
            snapshot.rmpServiceId = message.rmpServiceId;
            snapshot.subprobId = message.subprobId;
            snapshot.subprobServiceId = message.subprobServiceId;
            snapshot.iterCount = static_cast<unsigned long>(message.iterCount);
            // the request's own campaign (its correlation id rides the sample's retCode.value), for the reply and
            // the records about it
            snapshot.correlationId = std::string(
                message.retCode.value.in() != nullptr ? message.retCode.value.in() : "");
            snapshot.campaign = pf_PriceWatermark::campaignOfCorrelationId(snapshot.correlationId);
            snapshot.namesCampaign = !snapshot.campaign.empty();
            snapshot.campaignBoundary = requestBoundary;

            // Reserved: carried through so the reply can echo it. Always 0 today.
            snapshot.searchNodeId = message.searchNodeId;

            // Retrieve the commands from the message, as values
            for (unsigned int cmdIdx = 0; cmdIdx < message.commands.pf_Command_seq.length(); cmdIdx++)
            {
                pfCmd_ns::pfCmd aCommand;
                aCommand.command = message.commands.pf_Command_seq[cmdIdx].command;
                for (unsigned int optIdx = 0; optIdx < message.commands.pf_Command_seq[cmdIdx].options.commandOption_seq.length(); optIdx++)
                {
                    aCommand.options.push_back(
                        std::make_pair(
                            std::string(message.commands.pf_Command_seq[cmdIdx].options.commandOption_seq[optIdx].option.in()),
                            std::string(message.commands.pf_Command_seq[cmdIdx].options.commandOption_seq[optIdx].value.in())));
                }
                snapshot.commands.push_back(aCommand);
            }

            // Retrieve the reduced-cost vector from the REDUCED_COSTS message

#if Debug_Output >= 1
            std::cout << "\npf_ReducedCosts_Listener::on_data_available()\n";
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cout);
                pf_record << "Qty of prices = " << message.prices.variable_seq.length() << "\n";
                std::cout << pf_record.str();
            }
            std::cout << "Reduced costs = \n";
            for (
                unsigned int varIdx = 0;
                varIdx != message.prices.variable_seq.length();
                varIdx++
                )
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cout);
                    pf_record << message.prices.variable_seq[varIdx].id << " "
                      << message.prices.variable_seq[varIdx].fullName << " "
                      << message.prices.variable_seq[varIdx].realValue << "\n";
                    std::cout << pf_record.str();
                }
            }
#endif

            snapshot.reducedCosts.varValues.clear();
            for (
                unsigned int varIdx = 0;
                varIdx != message.prices.variable_seq.length();
                varIdx++
                )
            {
                pfVar_ns::var aVar;
                aVar.id = message.prices.variable_seq[varIdx].id;
                aVar.fullName = message.prices.variable_seq[varIdx].fullName;

                switch (message.prices.variable_seq[varIdx].type)
                {
                case pfMessenger::varType::REAL:
                    aVar.type = pfVar_ns::varType::REAL;
                    aVar.value.realValue = message.prices.variable_seq[varIdx].realValue;
                    break;
                case pfMessenger::varType::INTEGER:
                    aVar.type = pfVar_ns::varType::INTEGER;
                    aVar.value.integerValue = message.prices.variable_seq[varIdx].integerValue;
                    break;
                case pfMessenger::varType::BINARY:
                    aVar.type = pfVar_ns::varType::BINARY;
                    if (message.prices.variable_seq[varIdx].binaryValue)
                    {
                        aVar.value.binaryValue = true;
                    }
                    else
                    {
                        aVar.value.binaryValue = false;
                    }
                    break;
                default:
                    PF_LOG_ERROR(
                        pf_ErrorCategory::Validation,
                        pf_ErrorCodes::InvalidData,
                        "Received a price variable with an unsupported value type.");
                    continue;
                }
                snapshot.reducedCosts.varValues.push_back(aVar);

            }

            // Hand off to the event loop. The solve and the reply publish
            // happen there, on the service's own thread.
            pf_SubprobEventQueue* eventQueue_ptr =
                (m_ConstructsCourier_ptr != nullptr)
                    ? m_ConstructsCourier_ptr->getSubprobEventQueue()
                    : nullptr;

            if (eventQueue_ptr == nullptr)
            {
                PF_LOG_ERROR_NATIVE(
                    pf_ErrorCategory::State,
                    pf_ErrorCodes::InvalidState,
                    "rmp_id=" << snapshot.rmpId
                        << "; subprob_service_id=" << snapshot.subprobServiceId
                        << "; iteration=" << snapshot.iterCount,
                    "No subproblem event queue is attached, so this reduced-cost vector was dropped.");
                continue;
            }

            eventQueue_ptr->postReducedCostsArrived(snapshot);
        }
        else
        {
        // TBD: Why is this error occuring after the problem is solved...?
            //ACE_ERROR((LM_ERROR,
            //    ACE_TEXT("%N:%l: pf_ReducedCosts_Listener::on_data_available() -")
            //    ACE_TEXT(" take_next_sample: invalid data!\n")));
        }
    }

    if (error != DDS::RETCODE_NO_DATA)
    {
        PF_LOG_ERROR_NATIVE(
            pf_ErrorCategory::Transport,
            pf_ErrorCodes::TransportReadFailed,
            "operation=take_next_sample; return_code=" << error,
            "Transport sample read failed.");
    }
}

void pf_ReducedCosts_Listener::on_subscription_matched
(
    DDS::DataReader_ptr /*reader*/,
    const DDS::SubscriptionMatchedStatus& /*status*/
)
{
#if Debug_Output >= 1
    std::cout << "\n= = = = = = = pf_ReducedCosts_Listener::on_subscription_matched() = = = = = = =\n";
#endif
}

void pf_ReducedCosts_Listener::on_sample_lost
(
    DDS::DataReader_ptr /*reader*/,
    const DDS::SampleLostStatus& /*status*/
)
{
#if Debug_Output >= 1
    std::cout << "\n= = = = = = = pf_ReducedCosts_Listener::on_sample_lost() = = = = = = =\n";
#endif
}

void pf_ReducedCosts_Listener::setConstructsCourier(pf_Constructs_Courier* constructsCourier_ptr)
{
    m_ConstructsCourier_ptr = constructsCourier_ptr;
}
