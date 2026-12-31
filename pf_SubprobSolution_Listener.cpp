#include <sstream>
//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_ReplyDeadline.h"   // pf_CampaignHold: the held time a master states on its reply
#include "pf_SubprobSolution_Listener.h"

#include "pf_Error.h"
#include "pf_ChildFarm.h"     // the child-side speculative farm and its wire options
#include "pf_WireTrace.h"     // the wire trace's records and file, and the reply wait's slices hook
#include "pf_PriceWatermark.h"   // the reply's campaign option
#include "pf_RmpService_Solver_Manager.h"
void pf_SubprobSolution_Listener::on_requested_deadline_missed
(
    DDS::DataReader_ptr /*reader*/,
    const DDS::RequestedDeadlineMissedStatus& /*status*/
)
{
}

void pf_SubprobSolution_Listener::on_requested_incompatible_qos
(
    DDS::DataReader_ptr /*reader*/,
    const DDS::RequestedIncompatibleQosStatus& /*status*/
)
{
}

void pf_SubprobSolution_Listener::on_sample_rejected
(
    DDS::DataReader_ptr /*reader*/,
    const DDS::SampleRejectedStatus& /*status*/
)
{
}

void pf_SubprobSolution_Listener::on_liveliness_changed
(
    DDS::DataReader_ptr /*reader*/,
    const DDS::LivelinessChangedStatus& status
)
{
	// LOG ONLY, deliberately.
	//
	// The transition CSV names ev_transport_fault but defines NO transition
	// rows for it, so dispatching an event here would be inventing machine
	// behaviour rather than transcribing it.
	//
	// The DELTAS carry the information: alive_count_change and
	// not_alive_count_change say what just happened, where the absolute
	// counts only say where things ended up.
	//
	// AND THE MARK. The status names the writer (last_publication_handle); the handle's
	// service id is learned from the samples this listener receives, and the
	// master's PEER-LIVENESS SET (pf_PeerLiveness.h) is marked: not_alive_count
	// up -> the id is lost by its lease (a frozen process, an unplugged host);
	// alive_count down with no not-alive -> the association went (a dead
	// process: an UNMATCH); alive_count up -> the id is alive again (a SIGCONT,
	// a plug). A handle no sample has named marks nothing -- the readiness
	// window names that child. The two waits read the set
	// each slice and end by name (transport.peer_lost); nothing is decided here.
	const char* mark = "none";
	unsigned long long markedId = 0ULL;
	pf_RmpService_Solver_Manager* const manager_ptr = m_SolverManager_ptr.load();
	if (manager_ptr != nullptr)
	{
		pf_PeerLiveness& peers = manager_ptr->peerLiveness();
		const pf_PeerLiveness::Handle handle = status.last_publication_handle;
		if (status.not_alive_count_change > 0)
		{
			if (peers.markLost(handle, pf_PeerTransition::NotAlive)) mark = "lost:not_alive";
		}
		else if (status.alive_count_change < 0)
		{
			if (peers.markLost(handle, pf_PeerTransition::Unmatched)) mark = "lost:unmatched";
		}
		else if (status.alive_count_change > 0)
		{
			if (peers.markAlive(handle)) mark = "alive";
		}
		markedId = peers.idOfHandle(handle);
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
		"Liveliness changed on a matched peer of the pricing request/reply pair.");
}

void pf_SubprobSolution_Listener::on_data_available(DDS::DataReader_ptr reader)
{
#if Debug_Output >= 1
    std::cout << "\n= = = = = = = pf_SubprobSolution_Listener::on_data_available() = = = = = = =\n";
#endif

    pfMessenger::SUBPROB_SOLUTIONDataReader_var reader_i =
        pfMessenger::SUBPROB_SOLUTIONDataReader::_narrow(reader);

    if (!reader_i)
    {
        PF_RETURN_ERROR_VOID_NATIVE(
            pf_ErrorCategory::Transport,
            pf_ErrorCodes::TransportTypeMismatch,
            "operation=_narrow",
            "Transport entity did not match the expected message type.");
    }

    pfMessenger::SUBPROB_SOLUTION message;
    DDS::SampleInfo info;

    // Drain every available sample per trigger rather than one: a single take
    // per notification strands queued samples until the next arrival wakes the
    // listener again.
    DDS::ReturnCode_t error;

    while ((error = reader_i->take_next_sample(message, info)) == DDS::RETCODE_OK)
    {

#if Display_Timing == 1
        std::cout << "\n pf_SubprobSolution_Listener::on_data_available()\n";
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

        if (info.valid_data)
        {
            // Set when a cost reply fails validation. Nothing follows the
            // command loop inside this sample body, so breaking out of it is
            // exactly "abandon this sample and take the next one".
            bool rejectSample = false;

            // THE REPLY TABLE'S SLOT, LOADED ONCE per
            // sample, and every use below is of this copy. The solver manager
            // stores null into the slot and then deletes the decomposition
            // application at a retire; the copy keeps the table alive until
            // this sample is done. Null means no application is current, and
            // the reply answers no outstanding request.
            pf_RmpService_Solver_Manager* const manager_ptr = m_SolverManager_ptr.load();
            const std::shared_ptr<pf_ReplyTable> replyTable_ptr =
                (manager_ptr != nullptr)
                    ? manager_ptr->getReplyTable()
                    : nullptr;

            // THE HANDLE LEARNS ITS ID. Every valid reply names
            // its child (subprobServiceId) and its writer
            // (SampleInfo::publication_handle); the pair is what lets a later
            // liveliness status name the child it is about. A new handle for
            // an id marked lost clears the mark (a restarted child).
            if (manager_ptr != nullptr && message.subprobServiceId != 0ULL
                && info.publication_handle != DDS::HANDLE_NIL)
            {
                manager_ptr->peerLiveness().learn(
                    static_cast<pf_PeerLiveness::Handle>(info.publication_handle), message.subprobServiceId);
            }

            for (unsigned int i = 0; i < message.commands.pf_Command_seq.length(); i++)
            {
                switch (message.commands.pf_Command_seq[i].command)
                {
                case pfCmd_ns::cmd_REQUEST:
#if Debug_Output >= 1
                    std::cout << "\n pf_SubprobSolution_Listener::on_data_available()\n";
                    std::cout << "cmd_REQUEST command: Should NOT be here!\n";
                    {
                        std::ostringstream pf_record;
                        pf_record.copyfmt(std::cout);
                        pf_record << "command = " << message.commands.pf_Command_seq[i].command << "\n";
                        std::cout << pf_record.str();
                    }
                    for (unsigned int j = 0; j < message.commands.pf_Command_seq[i].options.commandOption_seq.length(); j++)
                    {
                        {
                            std::ostringstream pf_record;
                            pf_record.copyfmt(std::cout);
                            pf_record << "Option " << j << " = " << message.commands.pf_Command_seq[i].options.commandOption_seq[j].option << "\n";
                            std::cout << pf_record.str();
                        }
                        {
                            std::ostringstream pf_record;
                            pf_record.copyfmt(std::cout);
                            pf_record << "Option value " << j << " = " << message.commands.pf_Command_seq[i].options.commandOption_seq[j].value << "\n";
                            std::cout << pf_record.str();
                        }
                    }
#endif
                    break;

                case pfCmd_ns::cmd_UTILIZE:
                {
#if Debug_Output >= 1
                    std::cout << "\npf_SubprobSolution_Listener::on_data_available()\n";
                    std::cout << "case pfCmd_ns::cmd_UTILIZE\n";
#endif
                    // The reply's campaign token: the replying
                    // child's adopted campaign, an option on this cmd_UTILIZE
                    // (the reply's retCode.value is the proof token's). Empty
                    // when the child stamped none (the legacy path).
                    // And a mid's account of the
                    // blocks priced in place of its own children
                    // (pf_SubstitutionsBelow::replyOption()), read by name in
                    // the same one pass, the first of each name taken.
                    std::string replyCampaign;
                    bool haveCampaign = false;
                    std::string replySubstituted;
                    bool haveSubstituted = false;
                    // And what a held master says it is held (pf_CampaignHold::replyOption()), ms.
                    long long replyHeldMs = 0LL;
                    // An extra reply of a child-side farm
                    // names its k here; 0 means "the k = 1 reply", which is
                    // every reply of every run with the gate off.
                    unsigned long replyFarmK = 0UL;
                    for (unsigned int j = 0; j < message.commands.pf_Command_seq[i].options.commandOption_seq.length(); j++)
                    {
                        const char* const optionName =
                            message.commands.pf_Command_seq[i].options.commandOption_seq[j].option.in();
                        const char* const optionValue =
                            message.commands.pf_Command_seq[i].options.commandOption_seq[j].value.in();
                        if (optionName != nullptr && !haveCampaign
                            && std::string(optionName) == pf_PriceWatermark::replyOption())
                        {
                            replyCampaign = (optionValue != nullptr) ? optionValue : "";
                            haveCampaign = true;
                        }
                        else if (optionName != nullptr && !haveSubstituted
                            && std::string(optionName) == pf_SubstitutionsBelow::replyOption())
                        {
                            replySubstituted = (optionValue != nullptr) ? optionValue : "";
                            haveSubstituted = true;
                        }
                        else if (optionName != nullptr && replyHeldMs == 0LL
                            && std::string(optionName) == pf_CampaignHold::replyOption())
                        {
                            std::istringstream parseHeld((optionValue != nullptr) ? optionValue : "");
                            parseHeld >> replyHeldMs;
                        }
                        else if (optionName != nullptr && replyFarmK == 0UL
                            && std::string(optionName) == PF_FARM_K_OPTION)
                        {
                            std::istringstream parseFarmK(
                                (optionValue != nullptr) ? optionValue : "");
                            parseFarmK >> replyFarmK;
                        }
                    }

                    // Decode the reply once, before it is routed: decoding a
                    // sample that is then rejected costs nothing but a few
                    // microseconds.
                    pfVar_ns::subprobSolutionVars arrivedSubprobSolution;
                    arrivedSubprobSolution.varValues.clear();
                    for (
                        unsigned int varIdx = 0;
                        varIdx != message.costs.variable_seq.length();
                        varIdx++
                        )
                    {
                        pfVar_ns::var aVar;
                        aVar.id = message.costs.variable_seq[varIdx].id;
                        aVar.fullName = message.costs.variable_seq[varIdx].fullName;
                        switch (message.costs.variable_seq[varIdx].type)
                        {
                        case pfMessenger::varType::REAL:
                            aVar.type = pfVar_ns::varType::REAL;
                            aVar.value.realValue = message.costs.variable_seq[varIdx].realValue;
                            break;
                        case pfMessenger::varType::INTEGER:
                            aVar.type = pfVar_ns::varType::INTEGER;
                            aVar.value.integerValue = message.costs.variable_seq[varIdx].integerValue;
                            break;
                        case pfMessenger::varType::BINARY:
                            aVar.type = pfVar_ns::varType::BINARY;
                            if (message.costs.variable_seq[varIdx].binaryValue)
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
                                "Received a cost variable with an unsupported value type.");
                            continue;
                        }
                        arrivedSubprobSolution.varValues.push_back(aVar);
                    }

                    //=======================================================//
                    // AN EXTRA FARMED REPLY IS NOT A
                    // SECOND ANSWER TO THE REQUEST, SO IT IS NOT ROUTED.
                    //
                    // It answers the SAME request (the same four ids and the
                    // same iteration) as the k = 1 reply the slot has already
                    // taken, so routeReply() would reject it as a
                    // DuplicateReply and the master would never see it. It goes
                    // to the table's farm inbox instead, where the farm block
                    // of solveRelaxedAll() drains it, and the slot the k = 1
                    // reply filled is left exactly as it is.
                    //
                    // BOTH HALVES OF THE GATE ARE TESTED: the variable in this
                    // process and the k option on the reply. With the gate off
                    // this is one comparison against zero on a reply that
                    // carries no such option, and the routing below is reached
                    // exactly as it always is.
                    //=======================================================//
                    if (replyFarmK >= 2UL && pf_ChildFarmEnabled()
                        && replyTable_ptr != nullptr)
                    {
                        pf_ReplyTable::pf_FarmReply farmed;
                        farmed.subprobServiceId = message.subprobServiceId;
                        farmed.iterCount = static_cast<unsigned long>(message.iterCount);
                        farmed.k = replyFarmK;
                        farmed.subprobSolution = arrivedSubprobSolution;
                        farmed.proofToken = std::string(
                            message.retCode.value.in() != nullptr ? message.retCode.value.in() : "");
                        replyTable_ptr->depositFarmReply(farmed);
                        // THE WIRE TRACE: a reply the parent
                        // took and routed to the farm inbox rather than to a
                        // slot. It is not a lost reply and it is not an answer
                        // to the k = 1 request, and the graph has to tell them
                        // apart. Writes nothing with PF_TEST_WIRE_TRACE unset.
                        pf_WireLine("drop", "SUBPROB_SOLUTION",
                            message.rmpServiceId, message.subprobServiceId,
                            message.rmpId, message.subprobId,
                            static_cast<unsigned long>(message.iterCount),
                            replyFarmK, -1, replyCampaign, "farm_inbox");
                        break;
                    }

                    // Batch pricing: a round is in flight, so this reply belongs
                    // to one block's slot. The table applies the four
                    // correlation checks per slot, and rejects for the same
                    // four reasons.
                    if (replyTable_ptr != nullptr && replyTable_ptr->isActive())
                    {
                        int routedBlock = -1;
                        pf_ExpectedReply routedExpected;
                        bool routedSearchNodeMismatch = false;
                        // THE ACCOUNT IS KEPT BY THE ROUTE'S OWN COMMIT. The
                        // table calls it for an accepted reply only -- after
                        // every identity check, before the slot is filled -- so
                        // the campaign thread can never take an answer whose
                        // account is not kept yet, and a reply the table
                        // refuses (another campaign's, a stale round's) keeps
                        // nothing (identity_rule_f5.md).
                        // Its held time, kept before the route as well: the wait this reply ends is closed with it.
                        if (replyHeldMs > 0LL && manager_ptr != nullptr)
                        {
                            manager_ptr->noteChildHeld(message.subprobServiceId, replyHeldMs);
                        }
                        const pf_ReplyRouteResult routeResult = replyTable_ptr->routeReply(
                            message.rmpId,
                            message.rmpServiceId,
                            message.subprobId,
                            message.subprobServiceId,
                            static_cast<unsigned long>(message.iterCount),
                            message.searchNodeId,
                            arrivedSubprobSolution,
                            routedBlock,
                            routedExpected,
                            routedSearchNodeMismatch,
                            // THE PROOF TOKEN, copied
                            // VERBATIM off the sample's existing retCode field
                            // and interpreted nowhere on this thread. It is
                            // carried into the slot and read by the master's
                            // adjudication in pf_DecompApp::solveRelaxedAll().
                            // NO ROUTING DECISION CONSULTS IT: the reply is
                            // accepted or rejected on the same four
                            // correlation checks either way, so a peer that
                            // sets the field and a peer that does not are
                            // routed identically. Empty on a reply that
                            // carried no token.
                            std::string(message.retCode.value.in() != nullptr
                                            ? message.retCode.value.in()
                                            : ""),
                            replyCampaign,
                            [&]()
                            {
                                if (haveSubstituted && manager_ptr != nullptr)
                                {
                                    manager_ptr->noteSubstitutionsBelow(
                                        message.subprobServiceId, replyCampaign, replySubstituted);
                                }
                            });

                        // Another campaign's reply with
                        // this slot's ids and iteration: not routed, the slot
                        // unchanged, ONE record naming both campaigns.
                        if (routeResult == pf_ReplyRouteResult::ForeignSubmission)
                        {
                            PF_LOG_WARNING_NATIVE(
                                pf_ErrorCategory::Transport,
                                pf_ErrorCodes::ReplyForeignSubmission,
                                "submission=" << (replyCampaign.empty() ? "-" : replyCampaign)
                                    << "; expected_submission="
                                    << (routedExpected.submission.empty() ? "-" : routedExpected.submission)
                                    << "; subprob_service_id=" << message.subprobServiceId
                                    << "; iteration=" << message.iterCount
                                    << "; kind=reply"
                                    << "; routing=batch"
                                    << "; block=" << routedBlock,
                                "Did not route a cost reply of another campaign into this campaign's slot.");
                            // THE WIRE TRACE: a reply the
                            // parent took and DISCARDED on identity.
                            pf_WireLine("drop", "SUBPROB_SOLUTION",
                                message.rmpServiceId, message.subprobServiceId,
                                message.rmpId, message.subprobId,
                                static_cast<unsigned long>(message.iterCount),
                                replyFarmK, -1, replyCampaign, "foreign_submission");
                            rejectSample = true;
                            break;
                        }

                        if (routeResult != pf_ReplyRouteResult::Accepted)
                        {
                            PF_LOG_WARNING_NATIVE(
                                pf_ErrorCategory::Transport,
                                pf_ErrorCodes::TransportStaleReply,
                                "reason=" << pf_ReplyRouteReasonText(routeResult)
                                    << "; routing=batch"
                                    << "; block=" << routedBlock
                                    << "; armed=" << (routedExpected.armed ? 1 : 0)
                                    << "; got_rmp_id=" << message.rmpId
                                    << "; expected_rmp_id=" << routedExpected.rmpId
                                    << "; got_rmp_service_id=" << message.rmpServiceId
                                    << "; expected_rmp_service_id=" << routedExpected.rmpServiceId
                                    << "; got_subprob_id=" << message.subprobId
                                    << "; expected_subprob_id=" << routedExpected.subprobId
                                    << "; got_subprob_service_id=" << message.subprobServiceId
                                    << "; expected_subprob_service_id=" << routedExpected.subprobServiceId
                                    << "; got_iteration=" << message.iterCount
                                    << "; expected_iteration=" << routedExpected.iterCount,
                                "Discarded a cost reply that does not answer any outstanding price request.");
                            // THE WIRE TRACE: a reply the
                            // parent took and DISCARDED, with the routing
                            // table's own reason as the note -- "reply
                            // discarded" is one of the five edge kinds Part B3
                            // has to be able to name.
                            pf_WireLine("drop", "SUBPROB_SOLUTION",
                                message.rmpServiceId, message.subprobServiceId,
                                message.rmpId, message.subprobId,
                                static_cast<unsigned long>(message.iterCount),
                                replyFarmK, -1, replyCampaign,
                                pf_ReplyRouteReasonText(routeResult));
                            rejectSample = true;
                            break;
                        }

                        // RESERVED-FIELD ECHO. Diagnostic only: the reply has
                        // already been ACCEPTED above. searchNodeId is constant 0
                        // in this release, so a mismatch means a peer is out of
                        // contract; it is reported and never acted on, so the
                        // reservation cannot create a new failure mode.
                        if (routedSearchNodeMismatch)
                        {
                            PF_LOG_WARNING_NATIVE(
                                pf_ErrorCategory::Validation,
                                pf_ErrorCodes::InvalidData,
                                "routing=batch"
                                    << "; block=" << routedBlock
                                    << "; got_search_node_id=" << message.searchNodeId
                                    << "; expected_search_node_id=" << routedExpected.searchNodeId,
                                "A subproblem solution echoed an unexpected reserved searchNodeId; the reply was accepted anyway.");
                        }

                        // THE WIRE TRACE: THE REPLY'S
                        // RECEIPT, recorded where the slot ACCEPTED it, so a
                        // `recv` line means the collector can see it.
                        // Writes nothing with PF_TEST_WIRE_TRACE unset.
                        pf_WireLine("recv", "SUBPROB_SOLUTION",
                            message.rmpServiceId, message.subprobServiceId,
                            message.rmpId, message.subprobId,
                            static_cast<unsigned long>(message.iterCount),
                            replyFarmK, -1, replyCampaign, "-");

                        // Accepted into the slot, whose gate the collector in
                        // solveRelaxedAll() is waiting on. Deliberately NOT
                        // raising ev_all_subprob_solutions_received here: a
                        // batch round raises it once, when every published
                        // block has been resolved, which is what the event's
                        // name has always meant.
                        break;
                    }

                    // NO ROUND IS IN FLIGHT, so the reply
                    // answers no outstanding request. Nothing here
                    // touches a module or the state machine on this thread: the
                    // reply is rejected with the batch path's record, its
                    // expectation all zero and its ready flag 0.
                    {
                        const pf_ExpectedReply expected;
                        PF_LOG_WARNING_NATIVE(
                            pf_ErrorCategory::Transport,
                            pf_ErrorCodes::TransportStaleReply,
                            "reason=no outstanding request"
                                << "; armed=0"
                                << "; ready=0"
                                << "; got_rmp_id=" << message.rmpId
                                << "; expected_rmp_id=" << expected.rmpId
                                << "; got_rmp_service_id=" << message.rmpServiceId
                                << "; expected_rmp_service_id=" << expected.rmpServiceId
                                << "; got_subprob_id=" << message.subprobId
                                << "; expected_subprob_id=" << expected.subprobId
                                << "; got_subprob_service_id=" << message.subprobServiceId
                                << "; expected_subprob_service_id=" << expected.subprobServiceId
                                << "; got_iteration=" << message.iterCount
                                << "; expected_iteration=" << expected.iterCount,
                            "Discarded a cost reply that does not answer the outstanding price request.");
                    }
                    // THE WIRE TRACE: a reply that arrived with
                    // no round in flight -- the parent is not waiting, so this
                    // is not the wedge's edge but it must not be mistaken for
                    // one.
                    pf_WireLine("drop", "SUBPROB_SOLUTION",
                        message.rmpServiceId, message.subprobServiceId,
                        message.rmpId, message.subprobId,
                        static_cast<unsigned long>(message.iterCount),
                        replyFarmK, -1, replyCampaign, "no_round");
                    rejectSample = true;
                    break;
                }

                case pfCmd_ns::cmd_SETUP:
#if Debug_Output >= 1
                    std::cout << "\n pf_SubprobSolution_Listener::on_data_available()\n";
                    std::cout << "cmd_SETUP command: Should NOT be here!\n";
                    {
                        std::ostringstream pf_record;
                        pf_record.copyfmt(std::cout);
                        pf_record << "command = " << message.commands.pf_Command_seq[i].command << "\n";
                        std::cout << pf_record.str();
                    }
                    for (unsigned int j = 0; j < message.commands.pf_Command_seq[i].options.commandOption_seq.length(); j++)
                    {
                        {
                            std::ostringstream pf_record;
                            pf_record.copyfmt(std::cout);
                            pf_record << "Option " << j << " = " << message.commands.pf_Command_seq[i].options.commandOption_seq[j].option << "\n";
                            std::cout << pf_record.str();
                        }
                        {
                            std::ostringstream pf_record;
                            pf_record.copyfmt(std::cout);
                            pf_record << "Option value " << j << " = " << message.commands.pf_Command_seq[i].options.commandOption_seq[j].value << "\n";
                            std::cout << pf_record.str();
                        }
                    }
#endif
                    break;

                case pfCmd_ns::cmd_SOLVE:
#if Debug_Output >= 1
                    std::cout << "\n pf_SubprobSolution_Listener::on_data_available()\n";
                    std::cout << "cmd_SOLVE command: Should NOT be here!\n";
                    {
                        std::ostringstream pf_record;
                        pf_record.copyfmt(std::cout);
                        pf_record << "command = " << message.commands.pf_Command_seq[i].command << "\n";
                        std::cout << pf_record.str();
                    }
                    for (unsigned int j = 0; j < message.commands.pf_Command_seq[i].options.commandOption_seq.length(); j++)
                    {
                        {
                            std::ostringstream pf_record;
                            pf_record.copyfmt(std::cout);
                            pf_record << "Option " << j << " = " << message.commands.pf_Command_seq[i].options.commandOption_seq[j].option << "\n";
                            std::cout << pf_record.str();
                        }
                        {
                            std::ostringstream pf_record;
                            pf_record.copyfmt(std::cout);
                            pf_record << "Option value " << j << " = " << message.commands.pf_Command_seq[i].options.commandOption_seq[j].value << "\n";
                            std::cout << pf_record.str();
                        }
                    }
#endif
                    break;

                default:
#if Debug_Output >= 1
                    std::cout << "\n pf_SubprobSolution_Listener::on_data_available()\n";
                    std::cout << "Unrecognized command: Should NOT be here!\n";
                    {
                        std::ostringstream pf_record;
                        pf_record.copyfmt(std::cout);
                        pf_record << "command = " << message.commands.pf_Command_seq[i].command << "\n";
                        std::cout << pf_record.str();
                    }
                    for (unsigned int j = 0; j < message.commands.pf_Command_seq[i].options.commandOption_seq.length(); j++)
                    {
                        {
                            std::ostringstream pf_record;
                            pf_record.copyfmt(std::cout);
                            pf_record << "Option " << j << " = " << message.commands.pf_Command_seq[i].options.commandOption_seq[j].option << "\n";
                            std::cout << pf_record.str();
                        }
                        {
                            std::ostringstream pf_record;
                            pf_record.copyfmt(std::cout);
                            pf_record << "Option value " << j << " = " << message.commands.pf_Command_seq[i].options.commandOption_seq[j].value << "\n";
                            std::cout << pf_record.str();
                        }
                    }
#endif
                    break;
                }

                if (rejectSample)
                {
                    break;
                }
            }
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

void pf_SubprobSolution_Listener::on_subscription_matched
(
    DDS::DataReader_ptr /*reader*/,
    const DDS::SubscriptionMatchedStatus& status
)
{
#if Debug_Output >= 1
    std::cout << "\n= = = = = = = pf_SubprobSolution_Listener::on_subscription_matched() = = = = = = =\n";
#endif
    // A writer that LEFT (current_count_change -1) is a dead
    // process or a departed one -- marked lost as an UNMATCH when its handle
    // is learned; one matched again (a reconnect) is alive. Not logged: a
    // healthy constellation matches at start-up, which is no news; the
    // liveliness hook above says what the marks became.
    pf_RmpService_Solver_Manager* const manager_ptr = m_SolverManager_ptr.load();
    if (manager_ptr != nullptr && status.last_publication_handle != DDS::HANDLE_NIL)
    {
        pf_PeerLiveness& peers = manager_ptr->peerLiveness();
        const pf_PeerLiveness::Handle handle = status.last_publication_handle;
        if (status.current_count_change < 0) (void)peers.markLost(handle, pf_PeerTransition::Unmatched);
        else if (status.current_count_change > 0) (void)peers.markAlive(handle);
    }
}

void pf_SubprobSolution_Listener::on_sample_lost
(
    DDS::DataReader_ptr /*reader*/,
    const DDS::SampleLostStatus& /*status*/
)
{
}

void pf_SubprobSolution_Listener::setSolverManager(pf_RmpService_Solver_Manager* solverManager_ptr)
{
    m_SolverManager_ptr.store(solverManager_ptr);
}
