#include <sstream>
//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_SubprobService_Subprob_Listener.h"

#include "pf_Error.h"
pf_SubprobService_Subprob_Listener::pf_SubprobService_Subprob_Listener()
{
}

pf_SubprobService_Subprob_Listener::pf_SubprobService_Subprob_Listener(pf_Constructs_Courier* constructsCourier_ptr)
{
	m_SubprobSolutionWriter = constructsCourier_ptr->getSubprobSolutionWriter()->getWriter();
	m_Constructs_Courier_ptr = constructsCourier_ptr;
}

pf_SubprobService_Subprob_Listener::~pf_SubprobService_Subprob_Listener()
{
	// The solver manager this listener makes as a member
	// (never used; the service's manager is the courier's) is this listener's
	// to free. The listener dies once its reader is deleted by the
	// participant's teardown and its wrapper has let go of it.
	delete m_SubprobSolver_Manager_ptr;
}

void pf_SubprobService_Subprob_Listener::on_requested_deadline_missed(
	DDS::DataReader_ptr /*reader*/,
	const DDS::RequestedDeadlineMissedStatus& /*status*/)
{
}

void pf_SubprobService_Subprob_Listener::on_requested_incompatible_qos(
	DDS::DataReader_ptr /*reader*/,
	const DDS::RequestedIncompatibleQosStatus& /*status*/)
{
}

void pf_SubprobService_Subprob_Listener::on_sample_rejected(
	DDS::DataReader_ptr /*reader*/,
	const DDS::SampleRejectedStatus& /*status*/)
{
}

void pf_SubprobService_Subprob_Listener::on_liveliness_changed(
	DDS::DataReader_ptr /*reader*/,
	const DDS::LivelinessChangedStatus& /*status*/)
{
}

void pf_SubprobService_Subprob_Listener::on_data_available(DDS::DataReader_ptr reader)
{
	// This method retrieves the pf_Subprob_Module content, and hands it off to 
	// the solver.

	// Narrow reader to a SUBPROB_MODULEDataReader
	pfMessenger::SUBPROB_MODULEDataReader_var subprobReader =
		pfMessenger::SUBPROB_MODULEDataReader::_narrow(reader);
	if (!subprobReader)
	{
		PF_RETURN_ERROR_VOID_NATIVE(
			pf_ErrorCategory::Transport,
			pf_ErrorCodes::TransportTypeMismatch,
			"operation=_narrow",
			"Transport entity did not match the expected message type.");
	}

	// Drain every pf_Subprob_Module sample that is available on this trigger.
	// Taking exactly one per notification strands any further samples the
	// middleware has already queued until the next publication arrives.
	pfMessenger::SUBPROB_MODULE subprobMessage;
	DDS::SampleInfo info;

	DDS::ReturnCode_t error;

	while ((error = subprobReader->take_next_sample(subprobMessage, info)) == DDS::RETCODE_OK)
	{

#if Display_Timing == 1
		std::cout << "\npf_SubprobService_Subprob_Listener::on_data_available()\n";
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
			// Always create a new pf_Subprob_Module to pass to the solver.
			// Note: On an update, only the updated fields and the pf_Subprob_Module ID
			// need to be provided by the app. In this case, this new pf_Subprob_Module
			// will only contain updated info. Subsequently, 
			// the pf_SubprobService_Solver_Manager will be instructed by the
			// cmd_UPDATE to update an existing pf_Subprob_Module with the new
			// fields provided in this pf_Subprob_Module.
			pf_Subprob_Module* subprobToSolve_ptr = new pf_Subprob_Module;
			subprobToSolve_ptr->clear();

			pfVar_ns::reducedCostVar pf_ReducedCostVar;
			pfVar_ns::reducedCostVars pf_ReducedCostVars;
			pf_ReducedCostVars.varValues.clear();

			subprobToSolve_ptr->setId(subprobMessage.id);                       // Key: Subprob Module
			subprobToSolve_ptr->setRecipient(subprobMessage.recipient);         // Key: Subprob Service
			subprobToSolve_ptr->setRmpId(subprobMessage.rmpId);                 // Key: RMP Module
			subprobToSolve_ptr->setRmpServiceId(subprobMessage.rmpServiceId);   // Key: RMP Service
			//subprobToSolve_ptr->setIterCount(subprobMessage.iterCount);         // Key: Iter Count
			subprobToSolve_ptr->setVersion(subprobMessage.version.in());
			subprobToSolve_ptr->setProcessed(subprobMessage.isProcessed);

			// Allow for the possibility that an initial set of prices are provided 
			// along with the subprob itself. Normally, this should not be the case.
			// Normally, the subprob would just be setup, and then be placed into a
			// state where it is ready to receive prices, and and then subsequently
			// receive the prices and solve the subproblem. 
			for (
				unsigned int varIdx = 0;
				varIdx != subprobMessage.prices.variable_seq.length();
				varIdx++
				)
			{
				pf_ReducedCostVar.id = subprobMessage.prices.variable_seq[varIdx].id;
				switch (subprobMessage.prices.variable_seq[varIdx].type)
				{
				case pfMessenger::varType::REAL:
					pf_ReducedCostVar.value.realValue = subprobMessage.prices.variable_seq[varIdx].realValue;
					pf_ReducedCostVar.type = pfVar_ns::REAL;
					break;
				case pfMessenger::varType::BINARY:
					pf_ReducedCostVar.type = pfVar_ns::BINARY;
					if (subprobMessage.prices.variable_seq[varIdx].binaryValue)
					{
						pf_ReducedCostVar.value.binaryValue = true;
					}
					else
					{
						pf_ReducedCostVar.value.binaryValue = false;
					}
					break;
				case pfMessenger::varType::INTEGER:
					pf_ReducedCostVar.type = pfVar_ns::INTEGER;
					pf_ReducedCostVar.value.integerValue = subprobMessage.prices.variable_seq[varIdx].integerValue;
					break;
				default:
					PF_LOG_ERROR(
						pf_ErrorCategory::Validation,
						pf_ErrorCodes::InvalidData,
						"Received a subproblem price variable with an unsupported value type.");
					continue;
				}
				pf_ReducedCostVars.varValues.push_back(pf_ReducedCostVar);
			}
			subprobToSolve_ptr->setReducedCosts(pf_ReducedCostVars);

			// Set the subprob source code
			subprobToSolve_ptr->setSubprobSourceCode(subprobMessage.subprobSourceCode.fileContent.in());

			// Retrieve the data files associated with this subprob
			for (
				unsigned int dataIdx = 0;
				dataIdx != subprobMessage.dataCollection_seq.length();
				dataIdx++
				)
			{
				pf_DataCollection_Module* dataCollectionToAdd_ptr;
				dataCollectionToAdd_ptr = new (pf_DataCollection_Module);
				dataCollectionToAdd_ptr->setFileName(subprobMessage.dataCollection_seq[dataIdx].theFileName.in());
				dataCollectionToAdd_ptr->setData(subprobMessage.dataCollection_seq[dataIdx].theFileContent.in());
				dataCollectionToAdd_ptr->setId(subprobMessage.dataCollection_seq[dataIdx].theId);
				// The module takes the collection, and the solver
				// manager owns the module; a collection the module refuses (an
				// id repeated within this sample) is freed here, so this
				// listener is left owning nothing.
				if (subprobToSolve_ptr->addDataCollection(dataCollectionToAdd_ptr) != pfRet_ns::DATA_OK)
				{
					delete dataCollectionToAdd_ptr;
				}
			}

			// Retrieve the attributes for this subprob
			for (
				unsigned int attrIdx = 0;
				attrIdx != subprobMessage.subprobAttributes.nodeAttribute_seq.length();
				attrIdx++
				)
			{
				subprobToSolve_ptr->addAttribute
				(
					subprobMessage.subprobAttributes.nodeAttribute_seq[attrIdx].attrName.in(),
					subprobMessage.subprobAttributes.nodeAttribute_seq[attrIdx].attrValue.in()
				);
			}

			// Retrieve the commands for this subprob
			pf_Commands pfCommands;
			pf_Command* pfCommand_ptr;
			for (unsigned int cmdIdx = 0; cmdIdx < subprobMessage.commands.pf_Command_seq.length(); cmdIdx++)
			{
				pfCommand_ptr = new pf_Command;
				pfCommand_ptr->setCmd((pfCmd_ns::cmdId)(subprobMessage.commands.pf_Command_seq[cmdIdx].command));
				for (unsigned int optIdx = 0; optIdx < subprobMessage.commands.pf_Command_seq[cmdIdx].options.commandOption_seq.length(); optIdx++)
				{
					pfCommand_ptr->addCmdOption
					(
						subprobMessage.commands.pf_Command_seq[cmdIdx].options.commandOption_seq[optIdx].option.in(),
						subprobMessage.commands.pf_Command_seq[cmdIdx].options.commandOption_seq[optIdx].value.in()
					);
				}
				pfCommands.addCommand(pfCommand_ptr);
			}

			subprobToSolve_ptr->setCommands(pfCommands);

			// Pass along the DDS data writer for writing costs (which is set earlier,
			// when this pf_SubprobService_Subprob_Listener is instantiated). 
			subprobToSolve_ptr->setSubprobSolutionWriter(m_SubprobSolutionWriter);

			// Hand the subprob off to the Subprob Service's event loop, which
			// calls manage() on its own thread, so setupSubprob() -- which shells
			// out to Zimpl and writes several files -- never runs inside a DDS
			// callback.
			//
			// The Utilize handoff is populated, so a
			// reader of pf_Utilize_Subprob sees the module that arrived; the
			// queue, not the flag, is the wakeup.
			if (m_Constructs_Courier_ptr->getUtilizeSubprob() != nullptr)
			{
				m_Constructs_Courier_ptr->getUtilizeSubprob()->setSubprob(subprobToSolve_ptr);
				m_Constructs_Courier_ptr->getUtilizeSubprob()->setReady(true);
			}

			pf_SubprobEventQueue* eventQueue_ptr =
				m_Constructs_Courier_ptr->getSubprobEventQueue();

			if (eventQueue_ptr == nullptr)
			{
				// No queue means no event loop to hand to. Falling back to the
				// direct call keeps the service working rather than silently
				// discarding a module, and says so.
				PF_LOG_WARNING_NATIVE(
					pf_ErrorCategory::State,
					pf_ErrorCodes::InvalidState,
					"subprob_module_id=" << subprobToSolve_ptr->getId(),
					"No subproblem event queue is attached, so this module was managed on the "
					"listener thread instead of on the service event loop.");

				m_Constructs_Courier_ptr->getSubprobSolverManager()->
					manage(subprobToSolve_ptr, m_Constructs_Courier_ptr);
			}
			else
			{
				eventQueue_ptr->postModuleArrived(subprobToSolve_ptr);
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

	if (error != DDS::RETCODE_NO_DATA)
	{
		PF_LOG_ERROR_NATIVE(
			pf_ErrorCategory::Transport,
			pf_ErrorCodes::TransportReadFailed,
			"operation=take_next_sample; return_code=" << error,
			"Transport sample read failed.");
	}
}

void pf_SubprobService_Subprob_Listener::on_subscription_matched
(
	DDS::DataReader_ptr /*reader*/,
	const DDS::SubscriptionMatchedStatus& /*status*/
)
{
}

void pf_SubprobService_Subprob_Listener::on_sample_lost
(
	DDS::DataReader_ptr /*reader*/,
	const DDS::SampleLostStatus& /*status*/
)
{
}

void pf_SubprobService_Subprob_Listener::setSubprobSolutionWriter(pfMessenger::SUBPROB_SOLUTIONDataWriter_var subprobSolutionWriter)
{
	m_SubprobSolutionWriter = subprobSolutionWriter;
}

pfMessenger::SUBPROB_SOLUTIONDataWriter_var pf_SubprobService_Subprob_Listener::getSubprobSolutionWriter()
{
	return m_SubprobSolutionWriter;
}