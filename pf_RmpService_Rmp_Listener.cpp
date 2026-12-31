//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
 
#include "pf_RmpService_Rmp_Listener.h"

#include "pf_Error.h"
#include "pf_Association.h"          // the transport's association helpers: match timelines, child restart requests, the reduced-cost counters
#include "pf_Rmp_Module.h"        // the REDUCED_COSTS writer a pair repair re-created

#include <sstream>
#include <iostream>

#include <chrono>
#include <string>

#include "pf_Results_Gateway.h"
#include "pf_ReadinessTable.h"   // the submission and update attributes, spelled once
pf_RmpService_Rmp_Listener::pf_RmpService_Rmp_Listener(pf_Constructs_Courier* constructsCourier_ptr)
{
	m_ReducedCostsWriter = constructsCourier_ptr->getReducedCostsWriter()->getWriter();
	m_Constructs_Courier_ptr = constructsCourier_ptr;
#if Debug_Output >= 1
	std::cout << "\npf_RmpService_Rmp_Listener::pf_RmpService_Rmp_Listener()\n";
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "constructsCourier_ptr->getReducedCostsWriter() = " << constructsCourier_ptr->getReducedCostsWriter() << "\n";
	    std::cout << pf_record.str();
	}
#endif
}

pf_RmpService_Rmp_Listener::~pf_RmpService_Rmp_Listener()
{
}

void pf_RmpService_Rmp_Listener::on_requested_deadline_missed(
	DDS::DataReader_ptr /*reader*/,
	const DDS::RequestedDeadlineMissedStatus& /*status*/)
{
}

void pf_RmpService_Rmp_Listener::on_requested_incompatible_qos(
	DDS::DataReader_ptr /*reader*/,
	const DDS::RequestedIncompatibleQosStatus& /*status*/)
{
}

void pf_RmpService_Rmp_Listener::on_sample_rejected(
	DDS::DataReader_ptr /*reader*/,
	const DDS::SampleRejectedStatus& /*status*/)
{
}

void pf_RmpService_Rmp_Listener::on_liveliness_changed(
	DDS::DataReader_ptr /*reader*/,
	const DDS::LivelinessChangedStatus& /*status*/)
{
}

void pf_RmpService_Rmp_Listener::on_data_available(DDS::DataReader_ptr reader)
{
	//=========================================
	// This method retrieves the pf_Rmp_Module
	// content, and hands it off to the main app,
	// which provides it to the solver manager.
	//=========================================

#if Debug_Output >= 1
	std::cout << "\npf_RmpService_Rmp_Listener::on_data_available()\n";
#endif

	//=========================================
	// Read the message
	//=========================================

	// Narrow reader to a RMP_MODULEDataReader
	pfMessenger::RMP_MODULEDataReader_var rmpReader =
		pfMessenger::RMP_MODULEDataReader::_narrow(reader);
	if (!rmpReader)
	{
		PF_RETURN_ERROR_VOID_NATIVE(
			pf_ErrorCategory::Transport,
			pf_ErrorCodes::TransportTypeMismatch,
			"operation=_narrow",
			"Transport entity did not match the expected message type.");
	}

	// Drain every pf_Rmp_Module sample that is available on this trigger.
	// Taking exactly one per notification strands any further samples the
	// middleware has already queued until the next publication arrives.
	pfMessenger::RMP_MODULE rmpMessage;
	DDS::SampleInfo info;
	DDS::ReturnCode_t retCode_Take;
	while ((retCode_Take = rmpReader->take_next_sample(rmpMessage, info)) == DDS::RETCODE_OK)
	{
#if Display_Timing == 1
		std::cout << "\npf_RmpService_Rmp_Listener::on_data_available()\n";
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

		//===============================================
		// Build a pf_Rmp_Module from the message content
		//===============================================
		if (info.valid_data)
		{
			// Always create a new pf_Rmp_Module to pass to the solver.
			// Note: On an update, only the updated fields and the pf_Rmp_Module ID
			// need to be provided by the app. In this case, this new pf_Rmp_Module
			// will only contain updated info. Subsequently, 
			// the pf_RmpService_Solver_Manager will be instructed by the
			// cmd_UPDATE to update an existing pf_Rmp_Module with the new
			// fields provided in this pf_Rmp_Module.
			pf_Rmp_Module* rmpToSolve_ptr = new pf_Rmp_Module;

			//===============================================
			// Set the atomic values
			//===============================================

			rmpToSolve_ptr->setId(rmpMessage.id);                 // Key: RMP Module
			rmpToSolve_ptr->setRecipient(rmpMessage.recipient);   // Key: RMP Service
			rmpToSolve_ptr->setVersion(rmpMessage.version.in());
			rmpToSolve_ptr->setResultsDest(rmpMessage.resultsDestination);
			rmpToSolve_ptr->setRmpSourceCode(rmpMessage.rmpSourceCode.fileContent.in());
			rmpToSolve_ptr->setRmpSourceCodeFile(rmpMessage.rmpSourceCode.fileName.in());
			// THE REPAIR BEFORE THE SUBMISSION. (1) A pair repair of an earlier submission deletes this service's
			// REDUCED_COSTS writer and creates it again: this module is handed the LIVE one, not the copy this listener
			// made when the service started. (2) A restart may be asked once per child per SUBMISSION: a module arriving
			// begins a new one.
			{
				const unsigned long pfRecreations = pf_Rmp_Module::recreatedReducedCostsWriter(m_ReducedCostsWriter);
				const unsigned long pfSubmission = pf_RestartNewSubmission();
				if (pfRecreations > 0UL)
				{
					{
					    std::ostringstream pf_record;
					    pf_record.copyfmt(std::cout);
					    pf_record << "PF_PAIR_REPAIR event=module_takes_recreated_writer rmp_id=" << rmpMessage.id
						<< " recreations=" << pfRecreations << " submission=" << pfSubmission << " restart_scope=submission\n";
					    std::cout << pf_record.str();
					}
					std::cout.flush();
				}
			}
			rmpToSolve_ptr->setReducedCostsWriter(&m_ReducedCostsWriter);
			// The ceiling (maxIterCount) arrives among the attributes below as
			// pf.limits.pricingCallCeiling, stamped from the document's
			// solver.limits.pricingCallCeiling; the solver manager applies it when
			// it adopts the module. The iteration count is no attribute: it starts
			// at 0, and the manager carries it across a same-campaign adoption.
#if Debug_Output >= 1
			std::cout << "\npf_RmpService_Rmp_Listener::on_data_available()\n";
			{
				std::ostringstream pf_record;
				pf_record.copyfmt(std::cout);
				pf_record << "rmpMessage.rmpSourceCode.fileName.in() = " << rmpMessage.rmpSourceCode.fileName.in() << "\n";
				std::cout << pf_record.str();
			}
			{
				std::ostringstream pf_record;
				pf_record.copyfmt(std::cout);
				pf_record << "rmpMessage.rmpSourceCode.fileContent.in() = \n" << rmpMessage.rmpSourceCode.fileContent.in() << "\n";
				std::cout << pf_record.str();
			}
#endif

			//============================================================
			// Retrieve data files that are associated with the RMP itself
			//============================================================

			for (
				unsigned int dataIdx = 0;
				dataIdx != rmpMessage.dataCollection_seq.length();
				dataIdx++
				)
			{
				pf_DataCollection_Module* dataCollectionToAdd_ptr;
				dataCollectionToAdd_ptr = new (pf_DataCollection_Module);
				dataCollectionToAdd_ptr->setFileName(rmpMessage.dataCollection_seq[dataIdx].theFileName.in());
				dataCollectionToAdd_ptr->setData(rmpMessage.dataCollection_seq[dataIdx].theFileContent.in());
				dataCollectionToAdd_ptr->setId(rmpMessage.dataCollection_seq[dataIdx].theId);
				// The module takes the collection under the id it is sent with, and the solver manager owns the
				// module; a collection the module refuses (an id repeated within this sample) is freed here, so
				// this listener is left owning nothing.
				if (rmpToSolve_ptr->addDataCollection(dataCollectionToAdd_ptr) != pfRet_ns::DATA_OK)
				{
					delete dataCollectionToAdd_ptr;
				}
			}

			//=============================================================
			// Retrieve data files for the subprobs associated with the RMP
			//=============================================================
		
			// Associated Subprob Files
			// 
			// Retrieve the Zimpl code for the subproblems that are attached to the RMP.
			// This includes each attached subprob Id along with its Zimpl source and the
			// file name to be used when that source is saved.
			rmpToSolve_ptr->clearAssociatedSubprobFiles();
			pf_Rmp_Module::assocSubprobFile anAssocSubprobFile;
			for (
				unsigned int assocSubprobFile_idx = 0;
				assocSubprobFile_idx != rmpMessage.subprobFiles_seq.length();
				assocSubprobFile_idx++
				)
			{
				anAssocSubprobFile.subprobId = rmpMessage.subprobFiles_seq[assocSubprobFile_idx].subprobId;
				anAssocSubprobFile.fileContent = rmpMessage.subprobFiles_seq[assocSubprobFile_idx].fileContent.in();
				anAssocSubprobFile.fileName = rmpMessage.subprobFiles_seq[assocSubprobFile_idx].fileName.in();
				rmpToSolve_ptr->addAssociatedSubprobFile(anAssocSubprobFile);
			}

			// Associated Subprob Services
		
			// We generate block numbers here, and later retrieve them
			// when generating the .block file. Here we directly set the RMP's
			// m_AssociatedSubprobsBlocks, and then call the method to generate
			// the RMP's reverse association, from blocks to subprob service IDs.
			rmpToSolve_ptr->m_AssociatedSubprobsBlocks.clear();
			pair<unsigned long long, int> assocSubprobBlock;
			assocSubprobBlock.second = 0;
			// Retrieve each associated subprob ID and its service ID, and then
			// fill in various structures in pf_Rmp_Module with the results.
			for (unsigned int i = 0; i < rmpMessage.assocSubprob_seq.length(); i++)
			{
				rmpToSolve_ptr->addAssociatedSubprobService
				(
					rmpMessage.assocSubprob_seq[i].assocSubprobId,
					rmpMessage.assocSubprob_seq[i].assocSubprobServiceId
				);
				assocSubprobBlock.first = rmpMessage.assocSubprob_seq[i].assocSubprobServiceId;
				rmpToSolve_ptr->m_AssociatedSubprobsBlocks.insert(assocSubprobBlock);
				assocSubprobBlock.second++; // Increment the generated block number
			}
			// Set the RMP's member that holds the reverse association,
			// blocks to subprob service IDs. Reject only this message if its
			// associations are inconsistent; do not terminate the service.
			if (!rmpToSolve_ptr->genAssociatedBlocksSubprobs())
			{
				delete rmpToSolve_ptr;
				continue;
			}

			//=============================================================
			// Retrieve various constructs associated with the RMP
			//=============================================================
			
			// Retrieve the RMP attributes (if any)
			for (
				unsigned int attr_idx = 0;
				attr_idx != rmpMessage.rmpAttributes.nodeAttribute_seq.length();
				attr_idx++
				)
			{
				rmpToSolve_ptr->addAttribute
				(
					rmpMessage.rmpAttributes.nodeAttribute_seq[attr_idx].attrName.in(),
					rmpMessage.rmpAttributes.nodeAttribute_seq[attr_idx].attrValue.in()
				);
			}

			// Retrieve the RMP commands (e.g. cmd_SETUP, cmd_SOLVE)
			pf_Commands pfCommands;
			pf_Command* pfCommand_ptr;
			for (unsigned int cmd_idx = 0; cmd_idx < rmpMessage.commands.pf_Command_seq.length(); cmd_idx++)
			{
				pfCommand_ptr = new pf_Command;
				pfCommand_ptr->setCmd((pfCmd_ns::cmdId)(rmpMessage.commands.pf_Command_seq[cmd_idx].command));
				for (
					unsigned int cmdOption_idx = 0; 
					cmdOption_idx < rmpMessage.commands.pf_Command_seq[cmd_idx].options.commandOption_seq.length(); 
					cmdOption_idx++
					)
				{
					pfCommand_ptr->addCmdOption
					(
						rmpMessage.commands.pf_Command_seq[cmd_idx].options.commandOption_seq[cmdOption_idx].option.in(),
						rmpMessage.commands.pf_Command_seq[cmd_idx].options.commandOption_seq[cmdOption_idx].value.in()
					);
				}
				pfCommands.addCommand(pfCommand_ptr);
			}
			rmpToSolve_ptr->setCommands(pfCommands);

			// Correlation is only knowable once the module's commands are
			// assembled, because the campaign ID rides on them as the CID option.
			// Structured records emitted below this point carry it.
			std::string incomingCorrelationId;
			pf_Results_FindCorrelationId(pfCommands, incomingCorrelationId);
			const pf_ErrorContextScope rmpModuleScope(
				PF_ERROR_CONTEXT()
					.correlationId(incomingCorrelationId)
					.moduleId(rmpMessage.id)
					.serviceId(rmpMessage.recipient));

			//=============================================================
			// Hand off the pf_Rmp_Module to the main app
			//=============================================================

			// PUSH AND RETURN. The module goes on the
			// queue main owns (pf_Utilize_Rmp.h) and this callback goes on to the
			// next sample: no wait, no spin and no discard on the RMP's one
			// inbound DDS thread, so a module that arrives while main is busy
			// waits its turn in the queue while every SUBPROB_SOLUTION, status
			// and command sample keeps flowing. A module past the queue's bound
			// is refused here, by name, and freed -- never dropped silently.
			//
			// What the admission needs is read
			// off the module BEFORE the offer -- once queued it is main's -- and
			// reported after it, accepted or refused, to the admission observer
			// (the solver manager), which tells a root's submitting application
			// that it waits, or that it is refused (the NACK).
			pf_RmpAdmission admission;
			admission.rmpId = rmpMessage.id;
			admission.recipient = rmpMessage.recipient;
			admission.correlationId = incomingCorrelationId;
			{
				std::uint64_t returnTo = 0U;
				(void)pf_Results_FindReturnTo(pfCommands, returnTo);
				admission.returnTo = returnTo;
				bool isMidModule = false;
				bool isUpdate = false;
				for (const std::pair<std::string, std::string>& attribute : rmpToSolve_ptr->getAttributes())
				{
					if (attribute.first == "pf.mid.is_subprob" && attribute.second == "1") isMidModule = true;
					if (attribute.first == pf_ReadinessTable::republishedAttribute()) isUpdate = true;
				}
				admission.submission = pf_ReadinessTable::submissionOf(rmpToSolve_ptr->getAttributes());
				bool carriesSetup = false;
				for (pf_Command* const command_ptr : pfCommands.getCommands())
				{
					if (command_ptr != nullptr && command_ptr->getCmd() == pfCmd_ns::cmd_SETUP) carriesSetup = true;
				}
				admission.rootSubmission = !isMidModule && !isUpdate && carriesSetup;
			}
			std::size_t queuedDepth = 0U;
			if (!m_Constructs_Courier_ptr->getUtilizeRmp()->push(rmpToSolve_ptr, queuedDepth))
			{
				delete rmpToSolve_ptr;
				rmpToSolve_ptr = 0;
				PF_LOG_ERROR_NATIVE(
					pf_ErrorCategory::State,
					pf_ErrorCodes::InvalidState,
					"phase=handoff; outcome=module_refused; rmp_id=" << rmpMessage.id
						<< "; recipient=" << rmpMessage.recipient
						<< "; queued=" << queuedDepth
						<< "; bound=" << pf_Utilize_Rmp::kModuleCapacity,
					"The RMP module queue is full, so this module was refused and freed; "
					"main has not collected the modules already waiting.");
				admission.refused = true;
				admission.depth = queuedDepth;
				m_Constructs_Courier_ptr->getUtilizeRmp()->noteAdmission(admission);
				continue;
			}
			admission.depth = queuedDepth;
			m_Constructs_Courier_ptr->getUtilizeRmp()->noteAdmission(admission);
			if (queuedDepth > 1U)
			{
				// Narration, never per sample: only a module that waits behind
				// another says so.
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "PF_RMP_MODULE_QUEUED rmp_id=" << rmpMessage.id
					<< " recipient=" << rmpMessage.recipient
					<< " depth=" << queuedDepth
					<< " bound=" << pf_Utilize_Rmp::kModuleCapacity << "\n";
				    std::cout << pf_record.str();
				}
			}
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

	if (retCode_Take != DDS::RETCODE_NO_DATA)
	{
		PF_LOG_ERROR_NATIVE(
			pf_ErrorCategory::Transport,
			pf_ErrorCodes::TransportReadFailed,
			"operation=take_next_sample; return_code=" << retCode_Take,
			"Transport sample read failed.");
	}
}

void pf_RmpService_Rmp_Listener::on_subscription_matched(
	DDS::DataReader_ptr /*reader*/,
	const DDS::SubscriptionMatchedStatus& /*status*/)
{
}

void pf_RmpService_Rmp_Listener::on_sample_lost(
	DDS::DataReader_ptr /*reader*/,
	const DDS::SampleLostStatus& /*status*/)
{
}

void pf_RmpService_Rmp_Listener::setReducedCostsWriter(pfMessenger::REDUCED_COSTSDataWriter_var reducedCostsWriter)
{
	m_ReducedCostsWriter = reducedCostsWriter;
}

pfMessenger::REDUCED_COSTSDataWriter_var pf_RmpService_Rmp_Listener::getReducedCostsWriter()
{
	return m_ReducedCostsWriter;
}