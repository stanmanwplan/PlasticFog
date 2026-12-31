//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_Clock.h"
#include "pf_OpService_OverallProblem_Listener.h"

#include "pf_ServiceStatus_Writer.h"
#include "pf_DistributionRules.h"      // the rules of this service's answers

// The staging PLAN and the ONE WALK.
//
// The staging TEXT rules live in pf_ZimplStaging, so the graph builder inside
// pf_App calls the same implementation instead of its own restatement of
// them, and the ORDER -- which compile units exist, in which order, with which
// bytes -- lives in pf_StagingPlan. The listener does not include
// pf_ZimplStaging.h, because it applies no text rule: pf_StagingPlan does,
// and this file EXECUTES what pf_StagingPlan decides.
//
// The ONE resource predicate (pf_ResourceDrive.h) is read by the walk, where
// the child's attributes are read.
#include "pf_StagingPlan.h"
#include "pf_StagingPlan_Graph.h"
#include "pf_CanonicalBlockOrder.h"   // the block order's rule
#include "pf_BlockOrderSeed.h"   // the test hook that shuffles the block order

#include <sstream>
#include <algorithm>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "pf_Error.h"
#include "pf_Chaos.h"
#include "pf_OverallProblem_Handoff.h"
#include "pf_ReadinessTable.h"   // the update's attribute, on a leaf module
#include "pf_Association.h"   // the transport's association helpers: match timelines, child restart requests, the reduced-cost counters
#include "pf_OneshotWait.h"   // the one-shot sample rule: the update's answer waits for the asking client's reader
#include <chrono>
#include <thread>
pf_OpService_OverallProblem_Listener::pf_OpService_OverallProblem_Listener
(
	pf_Rmp_Writer* rmpWriter_ptr, 
	pf_Subprob_Writer* subprobWriter_ptr
)
{
	m_Rmp_Writer_ptr = rmpWriter_ptr;
	m_Subprob_Writer_ptr = subprobWriter_ptr;
}

void pf_OpService_OverallProblem_Listener::on_requested_deadline_missed(
    DDS::DataReader_ptr /*reader*/,
    const DDS::RequestedDeadlineMissedStatus& /*status*/)
{
#if Debug_Output >= 1
    std::cout << "pf_OpService_OverallProblem_Listener::on_requested_deadline_missed()\n";
#endif
}

void pf_OpService_OverallProblem_Listener::on_requested_incompatible_qos(
    DDS::DataReader_ptr /*reader*/,
    const DDS::RequestedIncompatibleQosStatus& /*status*/)
{
}

void pf_OpService_OverallProblem_Listener::on_sample_rejected(
    DDS::DataReader_ptr /*reader*/,
    const DDS::SampleRejectedStatus& /*status*/)
{
#if Debug_Output >= 1
    std::cout << "In pf_OpService_OverallProblem_Listener::on_sample_rejected()\n";
#endif
}

void pf_OpService_OverallProblem_Listener::on_liveliness_changed(
    DDS::DataReader_ptr /*reader*/,
    const DDS::LivelinessChangedStatus& /*status*/)
{
#if Debug_Output >= 1
    std::cout << "pf_OpService_OverallProblem_Listener::on_liveliness_changed()\n";
#endif
}

// Ruling P4 producer P3: the NACK channel for this service.
//
// Static rather than a member because the listener instance is created inside
// pf_OpService_OverallProblem_Reader::setReader() and the service main never
// holds a pointer to it. There is exactly one OverallProblem listener per
// process, so a file-scope writer is the same object either way.
namespace
{
	pf_ServiceStatus_Writer* g_StatusWriter_ptr = nullptr;

	// The `ovr` chaos knobs (pf_Chaos.h). Touched only by the thread
	// that distributes a submission, one sample at a time.
	unsigned long g_ChaosModuleWrites = 0UL;
	bool g_ChaosMapCorrupted = false;
	// reject_graph:<word>:once -- set when the fault
	// APPLIES (the map edited, or the branch forced), read before it is tried.
	bool g_ChaosGraphRejected = false;

	// Where the listener hands samples, and the thread that
	// distributes them. The id is written once, by main, before the DataReader
	// exists; the stamp below reads it on the distributing thread only.
	pf_OverallProblemHandoffQueue* g_Handoff_ptr = nullptr;
	std::thread::id g_DistributionThread;

	// The `thread=` stamp at the END of a distribution or NACK record: `main`
	// when the service main publishes it -- the only thread that may --
	// and `other` if anything else ever did.
	const char* pf_PublishThreadName()
	{
		return std::this_thread::get_id() == g_DistributionThread ? "main" : "other";
	}

	// fail_module_publish:<n>: true for the n-th module write of the process,
	// counted over RMP and subproblem modules in distribution order.
	bool pf_ChaosFailThisModuleWrite()
	{
		const pf_Chaos& chaos = pf_Chaos::instance();
		if (!chaos.fail_module_publish) return false;
		g_ChaosModuleWrites++;
		if (g_ChaosModuleWrites != chaos.fail_module_publish) return false;
		pf_Chaos::applied("fail_module_publish", chaos.fail_module_publish);
		return true;
	}

	// corrupt_map:<line>[:once]: line <line> (1-based) of the graph MAP -- the
	// part after the .g structure, the text the service writes to its
	// ovrGraph_tmp.gmap -- becomes a bare `@es` before the map reader runs.
	void pf_ChaosCorruptMap(std::string& completeGraph)
	{
		const pf_Chaos& chaos = pf_Chaos::instance();
		if (!chaos.corrupt_map) return;
		if (chaos.corrupt_map_once && g_ChaosMapCorrupted) return;
		const std::string::size_type firstNewline = completeGraph.find('\n');
		if (firstNewline == std::string::npos) return;
		const std::string::size_type mapStart =
			firstNewline + 1U + strtoul(completeGraph.substr(0U, firstNewline).c_str(), NULL, 10);
		std::string::size_type lineStart = mapStart;
		for (unsigned long line = 1UL; line < chaos.corrupt_map && lineStart < completeGraph.size(); line++)
		{
			const std::string::size_type newline = completeGraph.find('\n', lineStart);
			lineStart = (newline == std::string::npos) ? completeGraph.size() : newline + 1U;
		}
		if (lineStart >= completeGraph.size())
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cerr);
			    pf_record << "chaos=corrupt_map NOT applied: the map has fewer than "
				<< chaos.corrupt_map << " lines" << std::endl;
			    std::cerr << pf_record.str();
			}
			return;
		}
		const std::string::size_type lineEnd = completeGraph.find('\n', lineStart);
		completeGraph.replace(lineStart,
			(lineEnd == std::string::npos ? completeGraph.size() : lineEnd) - lineStart, "@es");
		g_ChaosMapCorrupted = true;
		pf_Chaos::applied("corrupt_map", chaos.corrupt_map);
	}

	// WHAT ONE OVERALL_PROBLEM SAMPLE BUILDS, freed when
	// the sample is done with -- at the drain loop's label, at a `continue`,
	// and at an early return alike, since this object is destroyed on every
	// way out of the loop body: the
	// reconstructed graph, every module its graph map loaded (the next
	// pf_Graph's constructor clears the process-wide map WITHOUT deleting
	// them), each re-built pf_Subprob_Module and each cloned
	// pf_DataCollection_Module -- one set per submission.
	//
	// THE ORDER. The re-built subproblem modules first: they point at graph
	// modules and at the clones, and their destructors free neither. Then the
	// clones. Then the graph map's modules (clear(true), which deletes each
	// one) and the graph itself. A published module keeps a reference to its
	// writer's status condition, which is not an entity; releasing it leaves
	// every DDS entity to the participant's teardown.
	struct pf_OverallProblemSampleObjects
	{
		pf_Graph* graph = nullptr;
		std::vector<pf_Subprob_Module*> subprobs;
		std::vector<pf_DataCollection_Module*> dataCollections;

		pf_OverallProblemSampleObjects() = default;
		pf_OverallProblemSampleObjects(const pf_OverallProblemSampleObjects&) = delete;
		pf_OverallProblemSampleObjects& operator=(const pf_OverallProblemSampleObjects&) = delete;

		~pf_OverallProblemSampleObjects()
		{
			for (pf_Subprob_Module* subprob_ptr : subprobs) delete subprob_ptr;
			for (pf_DataCollection_Module* data_ptr : dataCollections) delete data_ptr;
			if (graph != nullptr)
			{
				if (graph->getGraphMap() != nullptr) graph->getGraphMap()->clear(true);
				delete graph;
			}
		}
	};
}

void pf_OpService_OverallProblem_Listener::setStatusWriter(pf_ServiceStatus_Writer* writer_ptr)
{
	g_StatusWriter_ptr = writer_ptr;
}

void pf_OpService_OverallProblem_Listener::setHandoffQueue(pf_OverallProblemHandoffQueue* queue_ptr)
{
	g_Handoff_ptr = queue_ptr;
	g_DistributionThread = std::this_thread::get_id();
}

void pf_OpService_OverallProblem_Listener::publishNack(
	const char* code,
	unsigned long long overallProblemId,
	unsigned long long recipient,
	const std::string& correlationId,
	const std::string& detail)
{
	// This is the NACK actually landing. Without it, a submission this service
	// could not distribute would produce one log line saying, in as many words,
	// that "the submitting app will time out" -- and then it would, with no
	// indication of why.
	//
	// scope "overall" plus a validation or transport category is what makes the
	// collector treat this as a NACK and short-circuit the application's wait,
	// rather than accumulating it as one more diagnostic.
	if (g_StatusWriter_ptr == nullptr)
	{
		return;
	}

	std::ostringstream fullDetail;
	fullDetail << "overall_problem_id=" << overallProblemId;
	if (!detail.empty())
	{
		fullDetail << "; " << detail;
	}

	// The NACK names the campaign it rejects whenever the
	// sample yields one: the collector ends a campaign only on a correlated
	// NACK, and files an uncorrelated one as a diagnostic while the client
	// waits to its window.
	const std::string codeText(code);
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "PF_OVR_NACK code=" << codeText
		<< " overall_problem_id=" << overallProblemId
		<< " correlation=" << (correlationId.empty() ? std::string("none") : correlationId)
		<< " thread=" << pf_PublishThreadName()
		<< " recipient=" << recipient   // at the END
		<< "\n";
	    std::cout << pf_record.str();
	}
	g_StatusWriter_ptr->publish(
		recipient,
		0ULL,
		correlationId,
		pf_NackCategoryOf(codeText),   // the category the code itself names
		codeText,
		"overall",
		0U,
		fullDetail.str());
}

void pf_OpService_OverallProblem_Listener::on_data_available(DDS::DataReader_ptr reader)
{
#if Debug_Output >= 1
	std::cout << "\n= = = = = = = = = pf_OpService_OverallProblem_Listener::on_data_available() = = = = = = = = =\n";
#endif

	// This method only TAKES the samples and hands them to the
	// service main; distribute() below publishes all RMPs and Subprobs, with
	// the correct associated data, to the correct node(s), on main's thread.

	// Narrow reader to an OVERALL_PROBLEMDataReader
	pfMessenger::OVERALL_PROBLEMDataReader_var ovrReader =
		pfMessenger::OVERALL_PROBLEMDataReader::_narrow(reader);
	if (!ovrReader)
	{
		PF_RETURN_ERROR_VOID_NATIVE(
			pf_ErrorCategory::Transport,
			pf_ErrorCodes::TransportTypeMismatch,
			"operation=_narrow",
			"Transport entity did not match the expected message type.");
	}

	// Drain every OVERALL_PROBLEM sample that is available on this trigger.
	// Taking exactly one per notification strands any further samples the
	// middleware has already queued until the next publication arrives.
	pfMessenger::OVERALL_PROBLEM ovrMessage;
	DDS::SampleInfo info;
	DDS::ReturnCode_t error;
	// TBD: We are not currently utilizing the OVERALL_PROBLEM attributes except graph (and recipient).

	while ((error = ovrReader->take_next_sample(ovrMessage, info)) == DDS::RETCODE_OK)
	{
#if Display_Timing == 1
		std::cout << "\npf_OpService_OverallProblem_Listener::on_data_available()\n";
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
			// THE LISTENER PUBLISHES NOTHING. It takes the sample
			// and hands it to the service main, which reconstructs the graph,
			// distributes the modules and sends every NACK (distribute()). A
			// write from here would run OpenDDS's writer path on this reader's
			// thread under its locks -- the shape the Register avoids the
			// same way (pf_UtilizeReplyQueue).
			if (g_Handoff_ptr == nullptr)
			{
				PF_LOG_ERROR_NATIVE(
					pf_ErrorCategory::State,
					pf_ErrorCodes::InvalidState,
					"overall_problem_id=" << ovrMessage.id,
					"An overall problem arrived with no handoff queue installed, so it was dropped.");
				continue;
			}
			g_Handoff_ptr->push(ovrMessage);
		}
		else
		{
			// A writer disposed the instance or left -- no data, and no error.
			if (info.instance_state == DDS::NOT_ALIVE_DISPOSED_INSTANCE_STATE
				|| info.instance_state == DDS::NOT_ALIVE_NO_WRITERS_INSTANCE_STATE)
			{
				continue;
			}
			PF_LOG_ERROR_NATIVE(
				pf_ErrorCategory::Validation,
				pf_ErrorCodes::InvalidData,
				"operation=take_next_sample",
				"Transport returned a sample that was not valid application data.");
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

void pf_OpService_OverallProblem_Listener::distribute(
	const pfMessenger::OVERALL_PROBLEM& ovrMessage,
	pf_Rmp_Writer* m_Rmp_Writer_ptr,
	pf_Subprob_Writer* m_Subprob_Writer_ptr)
{
	// What this sample builds, freed on every return below.
	// Abandoning a partially distributed overall problem is a `return`.
	pf_OverallProblemSampleObjects sampleObjects;

#if Debug_Output >= 1
	std::cout << "\npf_OpService_OverallProblem_Listener::distribute()\n";
	std::cout << "PARSE GRAPH, and PUBLISH RMPs and SUBPROBs\n";
#endif
	// ******************************************
	// PARSE GRAPH, and PUBLISH RMPs and SUBPROBs
	// ******************************************

	// TBD: Support commands. Currently, this assumes the command structure indicates to process
	// the Overall Problem, and run it immediately. But, the command structure needs to be 
	// supported at some point. 

	// THE REPUBLISH SCOPE AND THE PROBLEM REVISION.
	//
	// A spot update publishes the SAME complete graph a submission does --
	// it has to, because a mid's stub, a subproblem's block slice and the
	// data-collection split are all derived from the whole hierarchy -- and
	// then names the subset of modules that are actually to go on the wire.
	// Distributing the rest would push identical content at services that
	// already hold it and force each one through a needless halt/setup.
	//
	// Both values ride the OVERALL_PROBLEM's own PF_COMMANDS sequence,
	// which has existed since 2021 and which nothing has ever read. No IDL
	// change, and no new topic:
	//
	//   REV    the revision every module published from this graph is
	//          stamped with, as pf.problem_revision. Present on ordinary
	//          submissions too, so a service always holds a revision to
	//          compare the next arrival against.
	//   SCOPE  comma-separated module ids to publish. ABSENT means publish
	//          everything, which is what every submission without SCOPE
	//          does -- an unstamped OVERALL_PROBLEM distributes byte for
	//          byte as it always did.
	std::string ovrRevision;
	// An update's cmd_UPDATE carries its campaign's CID
	// beside REV and SCOPE; a first submission's sequence is empty.
	std::string sampleCorrelationId;
	std::string sampleReturnTo;   // an update's RT, the NACK's recipient
	std::set<unsigned long long> republishScope;
	bool haveRepublishScope = false;
	// What this distribution has done so far, for its answer (pf_DistributionRules.h): how many modules it has
	// written to their services, and which modules of the scope its walk of the graph has met.
	unsigned long modulesWritten = 0UL;
	std::set<unsigned long long> scopeMet;
	for (CORBA::ULong cmdIdx = 0; cmdIdx < ovrMessage.commands.pf_Command_seq.length(); cmdIdx++)
	{
		const pfMessenger::commandOptions& opts =
			ovrMessage.commands.pf_Command_seq[cmdIdx].options;
		for (CORBA::ULong optIdx = 0; optIdx < opts.commandOption_seq.length(); optIdx++)
		{
			const std::string name = opts.commandOption_seq[optIdx].option.in();
			const std::string value = opts.commandOption_seq[optIdx].value.in();
			if (name == "REV")
			{
				ovrRevision = value;
			}
			else if (name == "CID")
			{
				sampleCorrelationId = value;
			}
			else if (name == "RT")
			{
				sampleReturnTo = value;
			}
			else if (name == "SCOPE")
			{
				haveRepublishScope = true;
				std::string::size_type from = 0;
				while (from <= value.size())
				{
					const std::string::size_type comma = value.find(',', from);
					const std::string token = value.substr(
						from, comma == std::string::npos ? std::string::npos : comma - from);
					if (!token.empty())
					{
						republishScope.insert(strtoull(token.c_str(), NULL, 10));
					}
					if (comma == std::string::npos) break;
					from = comma + 1;
				}
			}
		}
	}

	if (haveRepublishScope)
	{
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_REPUBLISH_SCOPE revision="
			<< (ovrRevision.empty() ? std::string("0") : ovrRevision)
			<< " modules=" << republishScope.size() << "\n";
		    std::cout << pf_record.str();
		}
	}

	// Reconstruct the graph that is passed as an attribute of the overall problem
	pf_Graph* pfOvrGraph_ptr = new(pf_Graph);
	sampleObjects.graph = pfOvrGraph_ptr;
	std::string receivedGraph((ovrMessage.graph).in());
	pf_ChaosCorruptMap(receivedGraph);
	// reject_graph:unmatched_begin. Under `:once`
	// it is tried only while nothing has been rejected; applyUnmatchedBegin()
	// returns true when it APPLIED, and only then is the flag set.
	if (!(pf_Chaos::instance().reject_graph_once && g_ChaosGraphRejected)
		&& pf_Chaos::applyUnmatchedBegin(receivedGraph))
	{
		g_ChaosGraphRejected = true;
	}
	// Every NACK of this sample carries this. Read from the
	// map's TEXT, so it is known before, and whatever, the map reader does.
	const std::string nackCorrelationId =
		pf_OverallProblemCorrelationId(sampleCorrelationId, receivedGraph);
	// Every NACK of this sample is ADDRESSED to the submission
	// that sent it -- its RT, from the same line that carries the CID -- so a
	// client whose status reader filters by recipient still hears it. A map
	// whose lines carry no RT keeps the service's default recipient.
	const unsigned long long nackRecipient =
		pf_OverallProblemReturnTo(sampleReturnTo, receivedGraph, ovrMessage.recipient);
	// The root's CID wins; a disagreement is one diagnostic line.
	if (sampleCorrelationId.empty() && pf_GraphMapCorrelationIdsDisagree(receivedGraph))
	{
		PF_LOG_WARNING_NATIVE(
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::InvalidData,
			"correlation_id=" << (nackCorrelationId.empty() ? std::string("-") : nackCorrelationId)
				<< "; rule=root_line_wins",
			"The graph map's master lines name more than one CID; the root's line decides the "
			"correlation any NACK of this sample carries.");
	}

	// THE GUARDED READ. The graph-map reader throws on a map it
	// cannot parse; unguarded inside the DDS callback, with no try anywhere
	// in this file, that would terminate pf_OvrService and the client would
	// wait to its window. A throw and a nonzero return are both one
	// correlated NACK, graph.reconstruct_failed, and the service serves the
	// next sample. What the map reader built before it threw is freed by
	// sampleObjects.
	const bool graphRead = pf_ReconstructOrNack(
		[&]() { return pfOvrGraph_ptr->reconstructGraph(receivedGraph); },
		[&](const std::string& failure)
		{
			PF_LOG_ERROR_NATIVE(
				pf_ErrorCategory::Data,
				pf_ErrorCodes::GraphReconstructFailed,
				failure,
				"The published overall-problem graph could not be reconstructed; the submission "
				"is NACKed and this service goes on.");
			publishNack(
				pf_ErrorCodes::GraphReconstructFailed,
				ovrMessage.id,
				nackRecipient,
				nackCorrelationId,
				failure);
		});
	if (!graphRead)
	{
		return;
	}

#if Debug_Output >= 1
	std::cout << "\npf_OpService_OverallProblem_Listener::on_data_available()\n";
	std::cout << "Finished reconstructing graph\n";
#endif

	//=====================================================================
	// THE WALK IS NOT IN THIS CALLBACK.
	//
	// The RMP hierarchy walk, the per-child assembly and the per-unit
	// byte construction live in the staging plan, not inline in a DDS
	// callback: its TEXT rules and its ORDER are the whole of what a
	// reviewer has to reproduce in order to be byte-equal to the
	// runtime. Block NUMBERS are that order: the wire listener
	// assigns block k to the k-th arriving associated subproblem
	// (pf_RmpService_Rmp_Listener::on_data_available()), and arrival order is
	// the order addAssociatedSubprobService() is called in below.
	//
	// It is in two units because a measurement says it has to be.
	// pf_Graph.h, pf_Rmp_Module.h, pf_Subprob_Module.h and
	// pf_DataCollection_Module.h all pull ace/Log_Msg.h into any
	// translation unit that names them, so "takes the reconstructed
	// graph types" and "is DDS-free" cannot both be true of one file:
	//
	//   pf_StagingPlan_Graph  the WALK. Reads the graph and the
	//                         module classes, DDS-tainted by its
	//                         includes, compiled into exactly
	//                         pf_OvrService and pf_App. It decides
	//                         NO byte.
	//   pf_StagingPlan        the RULES, over a plain-std view.
	//                         DDS-free -- proven by
	//                         `g++ -fsyntax-only -I<repo>` with no
	//                         ACE/TAO/DDS include path -- and reached
	//                         by pf_StagingPlan_Tests without a
	//                         constellation.
	//
	// pf_App --dry-run --dump-staging calls the SAME two units, over
	// a graph it round-trips through the pf_GraphMap writer and
	// reader that reconstructGraph() above just used, so the two
	// sides cannot drift and the +1 trailing byte that round trip
	// puts on every model source arrives on both by the same route
	// instead of being reproduced by hand.
	//
	// WHAT IS LEFT HERE IS EXECUTION: allocate, stamp, associate,
	// publish, record. No byte and no order is computed below, and
	// a grep for a pf_ZimplStaging call site in this file returns
	// nothing at all.
	//=====================================================================
	// THE BLOCK ORDER (a rule, and its test hook) IS APPLIED INSIDE THE WALK, so both are announced here: the runtime
	// staging walk is this service's.
	pf_AnnounceCanonicalOrderGate();
	pf_AnnounceBlockOrderSeedGate();
	pf_StagingPlan_Graph::pf_StagingWalk stagingWalk;
	bool stagingHierarchyResolved =
		pf_StagingPlan_Graph::buildStagingInput(pfOvrGraph_ptr, stagingWalk);
	// Under `:once`, the first sample it rejects only.
	if (pf_Chaos::instance().reject_graph == "missing_mid_master"
		&& !(pf_Chaos::instance().reject_graph_once && g_ChaosGraphRejected))
	{
		pf_Chaos::applied("reject_graph", pf_Chaos::instance().reject_graph);
		stagingHierarchyResolved = false;
		g_ChaosGraphRejected = true;
	}

	if (!stagingHierarchyResolved)
	{
		// The graph says a subproblem is a mid's lower half but its
		// master half is not in the graph. Publishing it as an
		// ordinary leaf would hand a subproblem service a model it
		// cannot solve, so the whole submission is abandoned.
		PF_LOG_ERROR_CONTEXT(
			pf_ErrorCategory::Data,
			pf_ErrorCodes::LookupFailed,
			PF_ERROR_CONTEXT()
				.moduleId(stagingWalk.offendingModuleId)
				.serviceId(ovrMessage.recipient)
				.detail("peer_master_module_id", stagingWalk.peerMasterModuleId),
			"A mid node's subproblem half names a master peer that is not "
			"present in the graph, so the hierarchy cannot be resolved.");

		publishNack(
			pf_ErrorCodes::InvalidData,
			ovrMessage.id,
			nackRecipient,
			nackCorrelationId,
			"a mid node's master half is missing from the graph, so the "
			"submission cannot be distributed");
		return;
	}

	// A reconstructed graph with no RMP is always a defect. Either the
	// walk stopped early on a graph/graph-map desynchronization, or the
	// published graph carried no master module at all.
	//
	// Without this guard the loop below simply does not execute and
	// on_data_available() returns normally: no RMP is ever published,
	// nothing is logged anywhere, and the submitting app waits out its
	// entire timeout with no indication of what went wrong.
	if (stagingWalk.status == pf_StagingPlan_Graph::WalkStatus::NoMasters)
	{
		PF_LOG_ERROR_CONTEXT(
			pf_ErrorCategory::Data,
			pf_ErrorCodes::LookupFailed,
			PF_ERROR_CONTEXT()
				.moduleId(ovrMessage.id)
				.serviceId(ovrMessage.recipient)
				.detail("graph_map_entries",
					pfOvrGraph_ptr->getGraphMap()->getGraphMap().size()),
			"The reconstructed overall-problem graph contains no RMP module, so no "
			"work will be published; the submitting app is NACKed below.");

		publishNack(
			pf_ErrorCodes::InvalidData,
			ovrMessage.id,
			nackRecipient,
			nackCorrelationId,
			"the reconstructed graph contains no RMP module, so the submission "
			"cannot be distributed");
	}

	// THE PLAN. Every byte every service will compile, and the order
	// the masters associate their children in, decided once.
	const pf_StagingPlan::pf_StagingPlanResult stagingPlan =
		pf_StagingPlan::build(stagingWalk.input);

	// THE EXECUTION. Masters deepest first, and within a master its
	// children before itself, which is the publication order this
	// callback has always used: a mid has to be set up and listening
	// on its upward face before the parent that will price it starts
	// a solve.
	std::size_t stagingUnitIdx = 0U;

	for (std::size_t masterOrdinal = 0U;
		masterOrdinal < stagingPlan.masterStatus.size();
		masterOrdinal++)
	{
		// The plan REPORTS an unmatched #@begin_constraints and lets
		// the caller decide, because the two callers decide
		// differently. This one abandons the whole distribution: a stub
		// built from a half-stripped master would carry the master's own rows
		// into every child, so the check sits BEFORE this master's units.
		//
		// THE UNMATCHED BEGIN IS A NACK, so the client does not wait out its
		// window: ONE correlated NACK, data.parse_failed, category
		// validation, names the master, and the distribution is abandoned.
		if (stagingPlan.masterStatus[masterOrdinal]
			== pf_StagingPlan::MarkerStatus::UnmatchedBegin)
		{
			std::ostringstream unmatched;
			unmatched << "master_ordinal=" << masterOrdinal
				<< "; the RMP source contains an unmatched #@begin_constraints directive, so "
				<< "no stub can be built and the submission cannot be distributed";
			publishNack(
				pf_ErrorCodes::ParseFailed,
				ovrMessage.id,
				nackRecipient,
				nackCorrelationId,
				unmatched.str());
			PF_RETURN_ERROR_VOID(
				pf_ErrorCategory::Compile,
				pf_ErrorCodes::ParseFailed,
				"RMP source contains an unmatched #@begin_constraints directive.");
		}

		for (;
			stagingUnitIdx < stagingPlan.units.size()
				&& stagingPlan.units[stagingUnitIdx].masterOrdinal == masterOrdinal;
			stagingUnitIdx++)
		{
			const pf_StagingPlan::pf_StagingUnit& stagingUnit =
				stagingPlan.units[stagingUnitIdx];
			const pf_StagingPlan_Graph::NodeHandles& stagingHandles =
				stagingWalk.handles[stagingUnit.nodeIndex];

			//---------------------------------------------------------
			// A MASTER.
			//---------------------------------------------------------
			if (stagingUnit.role == pf_StagingPlan::NodeRole::RootMaster
				|| stagingUnit.role == pf_StagingPlan::NodeRole::MidMasterHalf)
			{
				pf_Rmp_Module* const pfRmpModule_ptr = stagingHandles.rmpModule;

				// The association is recorded for a mid exactly as it
				// is for a leaf: the parent's block for this child
				// names the sub-half module id and the service that
				// answers for it, which under the v1 one-service rule
				// is the mid's own service. The parent therefore
				// prices a mid and a leaf through the identical code
				// path. THIS ORDER IS THE BLOCK ORDER.
				pfRmpModule_ptr->clearAssociatedSubprobServices();
				for (std::size_t childSlot = 0U;
					childSlot < stagingUnit.orderedChildren.size();
					childSlot++)
				{
					pfRmpModule_ptr->addAssociatedSubprobService(
						stagingUnit.orderedChildren[childSlot].moduleId,
						stagingUnit.orderedChildren[childSlot].serviceId);
				}

				// The associated subprob files, which the RMP needs
				// when running Zimpl in order to produce stub
				// subprobs: one entry per child template plus one per
				// data module attached to a child, in the plan's
				// order, duplicates included. The manager collapses
				// them last-wins at request time, which is what the
				// removed pre-seam code's repeated file writes did.
				vector<pf_Rmp_Module::assocSubprobFile> theAssocSubprobFiles;
				for (std::size_t fileIdx = 0U;
					fileIdx < stagingUnit.assocSubprobFiles.size();
					fileIdx++)
				{
					pf_Rmp_Module::assocSubprobFile anAssocSubprobFile;
					anAssocSubprobFile.subprobId =
						stagingUnit.assocSubprobFiles[fileIdx].subprobId;
					anAssocSubprobFile.fileName =
						stagingUnit.assocSubprobFiles[fileIdx].fileName;
					anAssocSubprobFile.fileContent =
						stagingUnit.assocSubprobFiles[fileIdx].fileContent;
					theAssocSubprobFiles.push_back(anAssocSubprobFile);
				}
				pfRmpModule_ptr->setAssociatedSubprobFiles(theAssocSubprobFiles);

				// ***** RMP Services
				//
				// TBD: Document this...
				// If there are multiple RMP Services, then all instances of the pf_Rmp_Module
				// will reference the same set of pf_Subprob_Module instances and Subprob Service
				// pairs. So, it doesn't make sense to have more than one RMP Service, unless you
				// are using the services in some coordinated fashion, e.g. alternating between them
				// or employing different versions of the RMP code with the same set of subproblem
				// services and code. Two such RMP services should not be run simultaneously.
				//
				// A constraint spanning two subproblem indexes is refused
				// by the deep review (G1, zimpl.row_spans_two_children) and
				// at run time by pf_BlockPlan.cpp's twin of that rule, not
				// here.
				for (std::size_t serviceIdx = 0U;
					serviceIdx < stagingHandles.rmpServices.size();
					serviceIdx++)
				{
					pf_PhysicalNode_Module* const pfRmpService_ptr =
						stagingHandles.rmpServices[serviceIdx];

					// A mid's master half needs to arrive knowing that it is also
					// somebody's subproblem, and knowing whose. RMP_MODULE has no
					// field for any of that, but it does carry a general attribute
					// sequence that the RMP service already replays onto the
					// reconstructed module, so the dual identity travels there
					// rather than in a new IDL field.
					//
					// The subproblem-half source is the STUB the parent generated,
					// so it declares exactly the interface columns the parent will
					// send reduced costs for -- which is what the mid's inner
					// campaign injects them onto.
					if (stagingUnit.isMid)
					{
						pfRmpModule_ptr->addAttribute("pf.mid.is_subprob", "1");
						pfRmpModule_ptr->addAttribute(
							"pf.mid.subprob_module_id",
							to_string(stagingUnit.midSubHalfModuleId));
						pfRmpModule_ptr->addAttribute(
							"pf.mid.parent_rmp_id",
							to_string(stagingUnit.parentRmpModuleId));
						pfRmpModule_ptr->addAttribute(
							"pf.mid.parent_rmp_service_id",
							to_string(stagingUnit.parentRmpServiceId));
						pfRmpModule_ptr->addAttribute(
							"pf.mid.subprob_source", stagingUnit.midSubHalfSource);
					}

					// THE LOCAL BLOCKS' MODELS, CARRIED TO THIS
					// MASTER.
					//
					// A block designated placement.local is priced in THIS
					// master's own process, so its compiled unit has to be
					// sitting at the master rather than at a subproblem service
					// that will never exist. There is no IDL field for a
					// second model, and there does not need to be: RMP_MODULE
					// carries an open attribute sequence that the RMP service
					// already replays wholesale onto the reconstructed module
					// (pf_RmpService_Rmp_Listener::on_data_available()), which is
					// exactly how a mid's sub-half source reaches a mid on
					// pf.mid.subprob_source above. This is that precedent with
					// the id in the key, because a master may hold more than
					// one local block.
					//
					// THE MASTER'S OWN COMPILE REQUEST DOES NOT MOVE. These are
					// attributes, not assocSubprobFiles, and setupRmp() builds
					// its Zimpl request from the latter alone -- which is also
					// why the unit is not smuggled through subprobFiles_seq,
					// where the child's narrowed subprobs.data would collapse
					// last-wins over the master's whole one.
					//
					// The bytes are the CHILD's unit, copied by the plan from
					// the unit the child would itself have compiled. Nothing is
					// recomputed here.
					// WHICH KEYS AND WHICH BYTES IS A RULE, and it lives in
					// pf_StagingPlan::localAttributes() with every other rule
					// this callback used to hold inline -- so that a light
					// unit target asserts the exact attribute names a local
					// block arrives under, without a constellation. This loop
					// is the whole of the executor's share.
					const std::vector<std::pair<string, string> > localAttrs =
						pf_StagingPlan::localAttributes(stagingUnit);

					for (std::size_t localIdx = 0U;
						localIdx < localAttrs.size();
						localIdx++)
					{
						pfRmpModule_ptr->addAttribute(
							localAttrs[localIdx].first,
							localAttrs[localIdx].second);
					}

					// THE SCOPE GATE for a master. The walk-up rule in
					// docs/design/spot_updates_runtime.md decides whether an ancestor
					// is in the set: it is republished only when its OWN generated
					// source actually differs from the previous revision's, which for
					// a master means the stub it carries for a changed child changed.
					// A master whose stubs are identical holds a model that is still
					// correct and is left alone -- including, when the content rule
					// says so, the root.
					if (haveRepublishScope
						&& republishScope.count(stagingUnit.moduleId) == 0U)
					{
						continue;
					}
					if (haveRepublishScope) scopeMet.insert(stagingUnit.moduleId);

					if (!ovrRevision.empty())
					{
						pfRmpModule_ptr->addAttribute("pf.problem_revision", ovrRevision);
					}

					// Publish pf_Rmp_Module
					pfRmpModule_ptr->setRecipient(pfRmpService_ptr->getId());
					pfMessenger::RMP_MODULEDataWriter_var rmpModuleDataWriter = m_Rmp_Writer_ptr->getWriter();
					const int rmpPublishResult = pf_ChaosFailThisModuleWrite()
						? static_cast<int>(DDS::RETCODE_ERROR)
						: pfRmpModule_ptr->publish(&rmpModuleDataWriter);
					if (rmpPublishResult != 0)
					{
						// Without the master problem nothing downstream can run, so the
						// subproblems already published have nowhere to report to.
						// Abandon this overall problem instead of half-distributing it.
						PF_LOG_ERROR_NATIVE(
							pf_ErrorCategory::Transport,
							pf_ErrorCodes::TransportWriteFailed,
							"return_code=" << rmpPublishResult
								<< "; rmp_id=" << pfRmpModule_ptr->getId()
								<< "; recipient=" << pfRmpService_ptr->getId(),
							"An RMP module could not be published, so distribution of this "
							"overall problem was abandoned.");
						// The abandonment is said to the
						// client, which would otherwise wait its whole window.
						{
							std::ostringstream nackDetail;
							nackDetail << "module=rmp_module; module_id=" << pfRmpModule_ptr->getId()
								<< "; service_id=" << pfRmpService_ptr->getId()
								<< "; return_code=" << rmpPublishResult
								<< "; the module could not be written, so the distribution was abandoned"
								<< "; " << pf_NackWrittenField() << modulesWritten;
							publishNack(
								pf_ErrorCodes::TransportWriteFailed,
								ovrMessage.id,
								nackRecipient,
								nackCorrelationId,
								nackDetail.str());
						}
						return;
					}

					modulesWritten++;
					if (haveRepublishScope)
					{
						if (stagingUnit.isMid
							&& republishScope.count(stagingUnit.midSubHalfModuleId) != 0U)
						{
							scopeMet.insert(stagingUnit.midSubHalfModuleId);
						}
						for (const pf_StagingPlan::pf_StagingUnit& carriedUnit : stagingPlan.units)
						{
							if (carriedUnit.solveLocal
								&& carriedUnit.rmpModuleId == stagingUnit.moduleId
								&& republishScope.count(carriedUnit.moduleId) != 0U)
							{
								scopeMet.insert(carriedUnit.moduleId);
							}
						}
					}
					// The distribution record for a master. A mid is
					// reported at its own depth, so the lane can check that the
					// hierarchy came out the shape the problem document asked for.
					{
					    std::ostringstream pf_record;
					    pf_record.copyfmt(std::cout);
					    pf_record << "PF_DISTRIBUTION"
						<< " level=" << stagingUnit.level
						<< " nodeId=" << pfRmpModule_ptr->getId()
						<< " role=" << (stagingUnit.isMid ? "mid_rmp_module" : "rmp_module")
						<< " recipient=" << pfRmpService_ptr->getId()
						<< " thread=" << pf_PublishThreadName()
						<< "\n";
					    std::cout << pf_record.str();
					}
				}

				continue;
			}

			//---------------------------------------------------------
			// A CHILD.
			//
			// A mid child's lower half never reaches here: the plan
			// emits no unit for it, because the module is carried to
			// the mid by the RMP_MODULE for its master half and must
			// not also go out as a SUBPROB_MODULE. Doing both would
			// set up two solvers in the one mid service, racing over
			// the same inner model. Its ASSOCIATION is still
			// recorded above, which is what a parent needs in order to
			// price it.
			//---------------------------------------------------------

			// THE SCOPE GATE. A module the update did not touch,
			// and whose ancestors' generated content did not change, is not
			// republished: the service already holds identical content and
			// pushing it again would cost a halt and a recompile to arrive
			// back where it started.
			//
			// Placed BEFORE the allocation rather than before the publish on
			// purpose. The module below is handed data-collection pointers
			// that the GRAPH owns, so a skipped module could not simply be
			// deleted once built without risking a double free; not building
			// it at all raises no ownership question. The association has
			// already been recorded on the parent, which is what a
			// republished parent needs to know about a child it is not
			// resending.
			// A LOCAL BLOCK IS NOT PUBLISHED TO A SUBPROBLEM
			// SERVICE.
			//
			// Its designation says the solve runs in the parent master's
			// process, and its block id names a graph vertex rather than a
			// process: publishing a SUBPROB_MODULE at that id would hand the
			// model to whatever service happened to hold the number, or to
			// nothing at all. The bytes went out on the parent's RMP_MODULE
			// above instead.
			//
			// PLACED BEFORE THE SCOPE GATE, and that is load-bearing rather
			// than tidy. A local child's bytes travel on its PARENT's module,
			// so whether they reach a service is decided by the PARENT's scope
			// gate; letting the child's own gate `continue` first would only
			// have skipped a publish that no longer happens. Nothing below
			// this point runs for a local block, which is why no allocation is
			// made and nothing has to be unwound.
			if (stagingUnit.solveLocal)
			{
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "PF_DISTRIBUTION"
					<< " level=" << stagingUnit.level
					<< " nodeId=" << stagingUnit.moduleId
					<< " role=local_subprob"
					<< " recipient=" << stagingUnit.rmpServiceId
					<< " thread=" << pf_PublishThreadName()
					<< "\n";
				    std::cout << pf_record.str();
				}
				continue;
			}

			if (haveRepublishScope
				&& republishScope.count(stagingUnit.moduleId) == 0U)
			{
				continue;
			}
			if (haveRepublishScope) scopeMet.insert(stagingUnit.moduleId);

			// The graph and these modules are freed by
			// sampleObjects once the sample is done with.

			pf_Subprob_Module* const subprobBeingProcessed_ptr = new pf_Subprob_Module;
			sampleObjects.subprobs.push_back(subprobBeingProcessed_ptr);
			subprobBeingProcessed_ptr->setRecipient(stagingUnit.serviceId);
			subprobBeingProcessed_ptr->setId(stagingUnit.moduleId);
			subprobBeingProcessed_ptr->setRmpId(stagingUnit.rmpModuleId);
			// Resolved with the hierarchy, not read back off the module:
			// the module's recipient is not set until its own publish
			// loop below, and with several masters in the graph the
			// last-written value would name the wrong one.
			subprobBeingProcessed_ptr->setRmpServiceId(stagingUnit.rmpServiceId);
			subprobBeingProcessed_ptr->setVersion(
				stagingHandles.childModule->getVersion());
			subprobBeingProcessed_ptr->setProcessed(true);

			// THE PUBLISHED CHILD CARRIES THE GRAPH'S ATTRIBUTES.
			//
			// The graph's copy of the module has them (the serialized
			// .gmap carries every pf.boundary.* pair); this is the
			// re-built publication copy, and it carries them too.
			const vector<pair<string, string>> childAttributesToCarry =
				stagingHandles.childModule->getAttributes();
			for (auto childAttr_it = childAttributesToCarry.begin();
				childAttr_it != childAttributesToCarry.end();
				childAttr_it++)
			{
				subprobBeingProcessed_ptr->addAttribute(
					childAttr_it->first, childAttr_it->second);
			}

			// A RESOURCE CHILD MUST NOT BE
			// PREFACED WITH ITS MASTER'S MODEL.
			//
			// The price path hands a child the master's declaration
			// stub followed by the child's own template, because a
			// price subproblem is a BLOCK of the master's model and
			// has to declare the same interface columns the master
			// prices. A resource child is not a block of anything: it
			// is a separate recourse model coupled only through the
			// declared linking variables, and prefacing it would
			// import the master's whole variable set -- including,
			// there, four BINARY slot variables, which the
			// continuous-recourse rule then correctly refuses.
			//
			// WHICH of the two this is is decided by the plan, from
			// the CHILD's own attributes through the same
			// pf_AttributesSayResourceDirected() predicate both
			// services branch on. These bytes are read, not built.
			subprobBeingProcessed_ptr->setSubprobSourceCode(
				stagingUnit.publishedSourceBytes);
			subprobBeingProcessed_ptr->setCommands(
				stagingHandles.childModule->getCommands());

			// ***** Subprob - pf_DataCollection_Module's | No Service IDs
			for (std::size_t dataIdx = 0U;
				dataIdx < stagingHandles.leafDataExceptServiceIds.size();
				dataIdx++)
			{
				subprobBeingProcessed_ptr->addDataCollection(
					stagingHandles.leafDataExceptServiceIds[dataIdx]);
			}

			// ***** Subprob - pf_DataCollection_Module's | Service IDs
			//
			// Rule Z16's narrowing is the PLAN's; the listener does not
			// perform it. What the plan does is pinned by
			// pf_ZimplStaging_Tests: the match is a SUBSTRING search
			// over the newline-joined id list, so an id that is a
			// substring of another id in the same collection narrows
			// to the wrong entry.
			for (std::size_t dataIdx = 0U;
				dataIdx < stagingHandles.leafDataServiceIds.size();
				dataIdx++)
			{
				pf_DataCollection_Module* const pfSubDataServiceId_ptr =
					stagingHandles.leafDataServiceIds[dataIdx];

				pf_DataCollection_Module* tmpDataCollectionServiceId = new pf_DataCollection_Module;
				sampleObjects.dataCollections.push_back(tmpDataCollectionServiceId);
				tmpDataCollectionServiceId->setId(pfSubDataServiceId_ptr->getId());
				tmpDataCollectionServiceId->setVersion(pfSubDataServiceId_ptr->getVersion());
				tmpDataCollectionServiceId->setProcessed(true);
				tmpDataCollectionServiceId->setCommands(pfSubDataServiceId_ptr->getCommands());
				tmpDataCollectionServiceId->setAttributes(pfSubDataServiceId_ptr->getAttributes());
				tmpDataCollectionServiceId->setFilePath(pfSubDataServiceId_ptr->getFilePath());
				tmpDataCollectionServiceId->setFileName(pfSubDataServiceId_ptr->getFileName());
				tmpDataCollectionServiceId->setData(
					dataIdx < stagingUnit.narrowedServiceIdData.size()
						? stagingUnit.narrowedServiceIdData[dataIdx]
						: std::string());
				subprobBeingProcessed_ptr->addDataCollection(tmpDataCollectionServiceId);
			}

			// The revision every published module is stamped with. The
			// managers compare it against the one they hold: lower is
			// rejected as data, higher is adopted or deferred.
			if (!ovrRevision.empty())
			{
				subprobBeingProcessed_ptr->addAttribute("pf.problem_revision", ovrRevision);
			}

			// THE MARK OF AN UPDATE ON A LEAF.
			// A distribution that carries a scope is an update's -- pf_App
			// --update sends SCOPE with an update's distribution alone, and a
			// submission's carries REV and no scope -- so every subproblem
			// module published under one carries the attribute pf_App --update
			// stamps on the masters it republishes,
			// pf.update.republished_children, with the empty list `-` (a leaf
			// has no children); pf_ReadinessTable::republishedOf() reads its
			// presence as `selective`. It is what lets a leaf tell an update's
			// module, for which no release comes, from a later-revision
			// submission's. Stamped here, by the service, so that an update
			// sent by an application of any build is marked. It rests on the
			// scope alone: a later use of SCOPE for anything but an update
			// would mark that too.
			if (haveRepublishScope)
			{
				subprobBeingProcessed_ptr->addAttribute(pf_ReadinessTable::republishedAttribute(),
					pf_ReadinessTable::formatIds(std::vector<unsigned long long>()));
			}

			// pf_Association.h: the module waits for its
			// TARGET. Today the write below waits only for ANY matched
			// subscription on the SUBPROB_MODULE writer, so nothing ties the
			// write to the recipient's own reader. Under the switch the module
			// is held until the recipient's reader is among the writer's matched
			// subscriptions (named by the USER_DATA "recipient=<id>" the leaf
			// sets under the same switch), up to the bound; on expiry the
			// distribution is abandoned, named, exactly as a failed write
			// abandons it. Unset, this is one static comparison.
			if (pf_ModuleMatchWaitSeconds() > 0L)
			{
				const unsigned long long target = subprobBeingProcessed_ptr->getRecipient();
				const long boundMs = pf_ModuleMatchWaitSeconds() * 1000L;
				pfMessenger::SUBPROB_MODULEDataWriter_var moduleWriter = m_Subprob_Writer_ptr->getWriter();
				const pf_RawClock::time_point a1Start = pf_RawClock::now();
				pf_NamedWalk a1Walk = pf_WalkNamed(moduleWriter.in(), true);
				long a1WaitedMs = 0L;
				while (a1Walk.named.count(target) == 0U && a1WaitedMs < boundMs)
				{
					std::this_thread::sleep_for(std::chrono::milliseconds(100));
					a1WaitedMs = static_cast<long>(std::chrono::duration_cast<std::chrono::milliseconds>(
						pf_RawClock::now() - a1Start).count());
					a1Walk = pf_WalkNamed(moduleWriter.in(), true);
				}
				if (a1Walk.named.count(target) != 0U)
				{
					PF_LOG_INFO_NATIVE(
						pf_ErrorCategory::Transport,
						pf_ErrorCodes::TransportNoMatch,
						"phase=modulematch; gate=pf.hosting.module_match_wait_s=" << pf_ModuleMatchWaitSeconds()
							<< "; module=subprob_module; module_id=" << subprobBeingProcessed_ptr->getId()
							<< "; service_id=" << target
							<< "; outcome=matched; waited_ms=" << a1WaitedMs
							<< "; matched_subscriptions=" << a1Walk.handles
							<< "; named=" << a1Walk.named.size()
							<< "; unnamed=" << a1Walk.unnamed,
						"The module gate found the subproblem module's target reader "
						"among the module writer's matched subscriptions, so the module is written.");
				}
				else
				{
					PF_LOG_ERROR_NATIVE(
						pf_ErrorCategory::Transport,
						pf_ErrorCodes::TransportModuleUnmatched,
						"phase=modulematch; gate=pf.hosting.module_match_wait_s=" << pf_ModuleMatchWaitSeconds()
							<< "; module=subprob_module; module_id=" << subprobBeingProcessed_ptr->getId()
							<< "; service_id=" << target
							<< "; outcome=transport.module_unmatched; elapsed_ms=" << a1WaitedMs
							<< "; preflight=" << pf_PairPreflightVerdictFor(target)   // what the launcher's pair pre-flight found for this child
							<< "; matched_subscriptions=" << a1Walk.handles
							<< "; named=" << a1Walk.named.size()
							<< "; unnamed=" << a1Walk.unnamed
							<< "; named_ids=" << pf_IdText(a1Walk.named),
						"The subproblem module's target reader never appeared among the module writer's "
						"matched subscriptions inside the bound, so the module was not written and the "
						"distribution of this overall problem was abandoned.");
					{
						std::ostringstream nackDetail;
						nackDetail << "module=subprob_module; module_id=" << subprobBeingProcessed_ptr->getId()
							<< "; service_id=" << target
							<< "; code=transport.module_unmatched; elapsed_ms=" << a1WaitedMs
							<< "; preflight=" << pf_PairPreflightVerdictFor(target)
							<< "; the module's target reader was never matched, so the distribution was abandoned"
							<< "; " << pf_NackWrittenField() << modulesWritten;
						publishNack(
							pf_ErrorCodes::TransportModuleUnmatched,
							ovrMessage.id,
							nackRecipient,
							nackCorrelationId,
							nackDetail.str());
					}
					return;
				}
			}

			// Publish pf_Suprob_Module
			const int subprobPublishResult = pf_ChaosFailThisModuleWrite()
				? static_cast<int>(DDS::RETCODE_ERROR)
				: subprobBeingProcessed_ptr->publish(m_Subprob_Writer_ptr->getWriter());
			if (subprobPublishResult != 0)
			{
				// A subproblem that never reaches its service leaves the RMP
				// waiting on a block that will never price. Abandon this whole
				// overall problem rather than distributing half of it.
				PF_LOG_ERROR_NATIVE(
					pf_ErrorCategory::Transport,
					pf_ErrorCodes::TransportWriteFailed,
					"return_code=" << subprobPublishResult
						<< "; subprob_id=" << subprobBeingProcessed_ptr->getId()
						<< "; recipient=" << subprobBeingProcessed_ptr->getRecipient(),
					"A subproblem module could not be published, so distribution of "
					"this overall problem was abandoned.");
				// The abandonment is said to the client.
				{
					std::ostringstream nackDetail;
					nackDetail << "module=subprob_module; module_id=" << subprobBeingProcessed_ptr->getId()
						<< "; service_id=" << subprobBeingProcessed_ptr->getRecipient()
						<< "; return_code=" << subprobPublishResult
						<< "; the module could not be written, so the distribution was abandoned"
						<< "; " << pf_NackWrittenField() << modulesWritten;
					publishNack(
						pf_ErrorCodes::TransportWriteFailed,
						ovrMessage.id,
						nackRecipient,
						nackCorrelationId,
						nackDetail.str());
				}
				return;
			}

			modulesWritten++;
			// The distribution record. One line per module that actually goes
			// out, naming where in the hierarchy it sits and which service
			// received it -- the evidence of which master owns which subproblem
			// when a run has more than one master.
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_DISTRIBUTION"
				<< " level=" << stagingUnit.level
				<< " nodeId=" << subprobBeingProcessed_ptr->getId()
				<< " role=subprob_module"
				<< " recipient=" << subprobBeingProcessed_ptr->getRecipient()
				<< " thread=" << pf_PublishThreadName()
				<< "\n";
			    std::cout << pf_record.str();
			}
		}
	}

	// THE ANSWER TO AN UPDATE. Every failure above
	// returned with its NACK; reaching here, an update's SCOPE is distributed
	// in full, and the updater counts its update delivered only on this one
	// correlated record (a submission carries no SCOPE and hears nothing new).
	// A scope is answered as distributed only when every module it names is a module of the graph: one the walk
	// above never met is written nowhere, and the update is refused for it, not counted.
	if (haveRepublishScope)
	{
		const unsigned long long notMet = pf_ScopeModuleNotMet(republishScope, scopeMet);
		if (notMet != 0ULL)
		{
			std::ostringstream nackDetail;
			nackDetail << "module_id=" << notMet
				<< "; the update's scope names a module this problem's graph does not hold, so the update is not distributed"
				<< "; " << pf_NackWrittenField() << modulesWritten;
			publishNack(pf_ErrorCodes::InvalidData, ovrMessage.id, nackRecipient, nackCorrelationId, nackDetail.str());
			return;
		}
	}
	if (haveRepublishScope && g_StatusWriter_ptr != nullptr)
	{
		std::ostringstream answerDetail;
		answerDetail << "revision=" << (ovrRevision.empty() ? std::string("0") : ovrRevision)
			<< "; modules=" << scopeMet.size();
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_OVR_UPDATE_DISTRIBUTED " << answerDetail.str()
			<< " correlation=" << (nackCorrelationId.empty() ? std::string("none") : nackCorrelationId)
			<< " thread=" << pf_PublishThreadName()
			<< " recipient=" << nackRecipient
			<< "\n";
		    std::cout << pf_record.str();
		}
		// THE ONE-SHOT SAMPLE RULE (pf_OneshotWait.h): one VOLATILE sample, so it waits for the asking client's OWN
		// reader, named in USER_DATA; on expiry it is written anyway, and re-sent once after a second wait. Always.
		const bool oneshotAnswer = nackRecipient != 0ULL;
		pf_OneshotWaited oneshotFirst;
		if (oneshotAnswer)
		{
			oneshotFirst = pf_OneshotAwait(g_StatusWriter_ptr->dataWriter(), nackRecipient, pf_OneshotBoundMs());
			if (oneshotFirst.named) pf_OneshotRecord("update_answer", nackRecipient, "matched", oneshotFirst);
		}
		const auto sendAnswer = [&]()
		{
			g_StatusWriter_ptr->publish(
				nackRecipient,
				0ULL,
				nackCorrelationId,
				"state",
				pf_ErrorCodes::UpdateDistributed,
				"overall",
				0U,
				answerDetail.str());
		};
		sendAnswer();
		if (oneshotAnswer && !oneshotFirst.named)
		{
			pf_OneshotRecord("update_answer", nackRecipient, "expired_written", oneshotFirst);
			const pf_OneshotWaited oneshotSecond = pf_OneshotAwait(g_StatusWriter_ptr->dataWriter(), nackRecipient, pf_OneshotBoundMs());
			sendAnswer();
			pf_OneshotRecord("update_answer", nackRecipient, oneshotSecond.named ? "re_sent_matched" : "re_sent_unmatched", oneshotSecond);
		}
	}
}

void pf_OpService_OverallProblem_Listener::on_subscription_matched(
    [[maybe_unused]] DDS::DataReader_ptr reader,
    [[maybe_unused]] const DDS::SubscriptionMatchedStatus& status)
{
#if Debug_Output >= 1
    std::cout << "\n= = = = = = = = = pf_OpService_OverallProblem_Listener::on_subscription_matched() = = = = = = = = =\n";
    // get_topicdescription() and get_statuscondition()
    // hand their caller a reference. Held, and so released: unheld, they
    // would leak two references to the content-filtered topic and one to
    // the DataReader's status condition per match, and the filtered topic
    // would outlive the participant's teardown.
    DDS::TopicDescription_var topicDescription = reader->get_topicdescription();
    CORBA::String_var theTopicTypeName = topicDescription->get_type_name();
    {
        std::ostringstream pf_record;
        pf_record.copyfmt(std::cout);
        pf_record << "reader->get_topicdescription()->get_type_name() = " << theTopicTypeName.in() << "\n";
        std::cout << pf_record.str();
    }
    CORBA::String_var theTopicName = topicDescription->get_name();
    {
        std::ostringstream pf_record;
        pf_record.copyfmt(std::cout);
        pf_record << "reader->get_topicdescription()->get_name() = " << theTopicName.in() << "\n";
        std::cout << pf_record.str();
    }
    DDS::StatusCondition_var statusCondition = reader->get_statuscondition();
    {
        std::ostringstream pf_record;
        pf_record.copyfmt(std::cout);
        pf_record << "reader->get_statuscondition()->get_trigger_value() = " << statusCondition->get_trigger_value() << "\n";
        std::cout << pf_record.str();
    }
    {
        std::ostringstream pf_record;
        pf_record.copyfmt(std::cout);
        pf_record << "status.current_count = " << status.current_count << "\n";
        std::cout << pf_record.str();
    }
#endif
}

void pf_OpService_OverallProblem_Listener::on_sample_lost(
    DDS::DataReader_ptr /*reader*/,
    const DDS::SampleLostStatus& /*status*/)
{
}

void pf_OpService_OverallProblem_Listener::setSubprobWriter(pf_Subprob_Writer* subprobWriter_ptr)
{
    m_Subprob_Writer_ptr = subprobWriter_ptr;
}

pf_Subprob_Writer* pf_OpService_OverallProblem_Listener::getSubprobWriter()
{
    return m_Subprob_Writer_ptr;
}

void pf_OpService_OverallProblem_Listener::setRmpWriter(pf_Rmp_Writer* rmpWriter_ptr)
{
	m_Rmp_Writer_ptr = rmpWriter_ptr;
}

pf_Rmp_Writer* pf_OpService_OverallProblem_Listener::getRmpWriter()
{
	return m_Rmp_Writer_ptr;
}
