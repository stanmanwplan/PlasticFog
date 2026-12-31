#include <sstream>
//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_SubprobSolution.h"

#include "pf_WireTrace.h"   // the wire trace's records and file, and the reply wait's slices hook

#include "pf_Error.h"
void pf_SubprobSolution::setSubprobSolution(pfVar_ns::subprobSolutionVars subprobSolutionVars)
{
	m_SubprobSolution = subprobSolutionVars;
}

pfVar_ns::subprobSolutionVars pf_SubprobSolution::getSubprobSolution()
{
	return m_SubprobSolution;
}

void pf_SubprobSolution::clearSubprobSolution()
{
	m_SubprobSolution.varValues.clear();
}

void pf_SubprobSolution::setRmpId(unsigned long long rmpId)
{
	m_RmpId = rmpId;
}

unsigned long long pf_SubprobSolution::getRmpId()
{
	return m_RmpId;
}

void pf_SubprobSolution::setRmpServiceId(unsigned long long rmpServiceId)
{
	m_RmpServiceId = rmpServiceId;
}

unsigned long long pf_SubprobSolution::getRmpServiceId()
{
	return m_RmpServiceId;
}


void pf_SubprobSolution::setSubprobId(unsigned long long subprobId)
{
	m_SubprobId = subprobId;
}

unsigned long long pf_SubprobSolution::getSubprobId()
{
	return m_SubprobId;
}

void pf_SubprobSolution::setSubprobServiceId(unsigned long long subprobServiceId)
{
	m_SubprobServiceId = subprobServiceId;
}

unsigned long long pf_SubprobSolution::getSubprobServiceId()
{
	return m_SubprobServiceId;
}

void pf_SubprobSolution::setIterCount(int iterCount)
{
	m_IterCount = iterCount;
}

unsigned long long pf_SubprobSolution::getIterCount()
{
	return m_IterCount;
}

void pf_SubprobSolution::setSearchNodeId(unsigned long long searchNodeId)
{
	m_SearchNodeId = searchNodeId;
}

unsigned long long pf_SubprobSolution::getSearchNodeId()
{
	return m_SearchNodeId;
}

void pf_SubprobSolution::setCommands(pf_Commands commands)
{
	m_Commands = commands;
}

// See the header: the leaf and the mid set it on every reply they publish.
void pf_SubprobSolution::setRetCodeValue(const std::string& retCodeValue)
{
	m_RetCodeValue = retCodeValue;
}

pf_Commands pf_SubprobSolution::getCommands()
{
	return m_Commands;
}

int pf_SubprobSolution::publish(pfMessenger::SUBPROB_SOLUTIONDataWriter_var* subprobSolutionDataWriter_ptr)
{
	try
	{
		// ***********************************
		// Setup the message for publication
		// ***********************************

		// Add the main attributes via the corresponding message fields
		pfMessenger::SUBPROB_SOLUTION aMessage;
		aMessage.rmpId = m_RmpId;
		aMessage.rmpServiceId = m_RmpServiceId;
		aMessage.subprobId = m_SubprobId;
		aMessage.subprobServiceId = m_SubprobServiceId;
		aMessage.iterCount = m_IterCount;
		aMessage.searchNodeId = m_SearchNodeId;

		// THE PROOF TOKEN, on the field the IDL already carries: the child sets
		// m_RetCodeValue on its replies (pf_ClaimProofToken()). The id half is
		// left as it is: nothing reads it, so no meaning is given to it.
		aMessage.retCode.value = m_RetCodeValue.c_str();

		// Add the commands from m_Commands
		aMessage.commands.pf_Command_seq.length(m_Commands.getCommands().size());
		for (unsigned int i = 0; i < m_Commands.getCommands().size(); i++)
		{
			aMessage.commands.pf_Command_seq[i].command =
				m_Commands.getCommands().at(i)->getCmd();
			aMessage.commands.pf_Command_seq[i].options.commandOption_seq.length
			(m_Commands.getCommands().at(i)->getCmdOptions().size());
			for (
				unsigned int j = 0;
				j < m_Commands.getCommands().at(i)->getCmdOptions().size();
				j++
				)
			{
				aMessage.commands.pf_Command_seq[i].options.commandOption_seq[j].option =
					m_Commands.getCommands().at(i)->getCmdOptions().at(j).first.c_str();
				aMessage.commands.pf_Command_seq[i].options.commandOption_seq[j].value =
					m_Commands.getCommands().at(i)->getCmdOptions().at(j).second.c_str();
			}
		}

		// Add the subproblem solution from m_SubprobSolution
		aMessage.costs.variable_seq.length(m_SubprobSolution.varValues.size());
		for (unsigned int i = 0; i < m_SubprobSolution.varValues.size(); i++)
		{
			aMessage.costs.variable_seq[i].id = m_SubprobSolution.varValues[i].id;
			aMessage.costs.variable_seq[i].fullName = m_SubprobSolution.varValues[i].fullName.c_str();
			aMessage.costs.variable_seq[i].type = (pfMessenger::varType)m_SubprobSolution.varValues[i].type;
			switch (m_SubprobSolution.varValues[i].type)
			{
			case pfVar_ns::varType::REAL:
				aMessage.costs.variable_seq[i].realValue = m_SubprobSolution.varValues[i].value.realValue;
				break;
			case pfVar_ns::varType::INTEGER:
				aMessage.costs.variable_seq[i].integerValue = m_SubprobSolution.varValues[i].value.integerValue;
				break;
			case pfVar_ns::varType::BINARY:
				if (m_SubprobSolution.varValues[i].value.binaryValue)
				{
					aMessage.costs.variable_seq[i].binaryValue = true;
				}
				else
				{
					aMessage.costs.variable_seq[i].binaryValue = false;
				}
				break;
			}
		}

		// ******************************************
		// Write message
		// ******************************************

#if Debug_Output >= 1
		std::cout << "\n\npf_SubprobSolution::publish()\n";
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "aMessage.rmpId = " << aMessage.rmpId << "\n";
		    std::cout << pf_record.str();
		}
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "aMessage.rmpServiceId = " << aMessage.rmpServiceId << "\n";
		    std::cout << pf_record.str();
		}
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "aMessage.subprobId = " << aMessage.subprobId << "\n";
		    std::cout << pf_record.str();
		}
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "aMessage.subprobServiceId = " << aMessage.subprobServiceId << "\n";
		    std::cout << pf_record.str();
		}
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "aMessage.iterCount = " << aMessage.iterCount << "\n";
		    std::cout << pf_record.str();
		}
		//std::cout << "aMessage.commands.pf_Command_seq.length() = " << aMessage.commands.pf_Command_seq.length() << "\n";
		//::DDS::DataWriterQos curQos;
		//subprobSolutionDataWriter->get_qos(curQos);
		//std::cout << "subprobSolutionDataWriter's durability.kind = " << curQos.durability.kind << "\n";
		std::cout << "About to call subprobSolutionDataWriter->write(aMessage, instanceHandle)\n";
#endif

		// Write the message
		DDS::InstanceHandle_t instanceHandle = (*subprobSolutionDataWriter_ptr)->register_instance(aMessage);
		DDS::ReturnCode_t error = (*subprobSolutionDataWriter_ptr)->write(aMessage, instanceHandle);
		// THE WIRE TRACE: THE REPLY'S WRITE AND THE WRITER'S
		// RETURN CODE. This is the one place in the runtime a pricing reply is
		// written, so it is the one place that can say whether the child wrote
		// it and what the writer said -- "and per reply it WRITES
		// (writer return code)", and the fact that separates a lost reply from
		// a reply never written. The farm's k rides on the reply's cmd_UTILIZE
		// option and is not held on this object, so k is 0 here and the
		// RECEIVING end's line carries the k it read off the sample.
		// Writes nothing with PF_TEST_WIRE_TRACE unset.
		int wireMatched = -1;
		if (pf_WireTraceEnabled())
		{
			DDS::PublicationMatchedStatus matchedStatus;
			if ((*subprobSolutionDataWriter_ptr)->get_publication_matched_status(matchedStatus)
					== DDS::RETCODE_OK)
			{
				wireMatched = static_cast<int>(matchedStatus.current_count);
			}
		}
		pf_WireLine("write", "SUBPROB_SOLUTION",
			m_RmpServiceId, m_SubprobServiceId, m_RmpId, m_SubprobId,
			static_cast<unsigned long>(m_IterCount), 0UL,
			static_cast<int>(error), m_RetCodeValue, "-", wireMatched);
		if (error != DDS::RETCODE_OK)
		{
			PF_RETURN_ERROR_NATIVE(
				1,
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportWriteFailed,
				"operation=write; return_code=" << error,
				"Transport sample write failed.");
		}
		else
		{
#if Debug_Output >= 1
			std::cout << "\n\npf_SubprobSolution::publish()\n";
			std::cout << "Successfully called subprobSolutionDataWriter->write(aMessage, instanceHandle)\n";
#endif
		}
	}
	catch (const CORBA::Exception&)
	{
		PF_RETURN_ERROR(
			1,
			pf_ErrorCategory::Transport,
			pf_ErrorCodes::TransportExternalException,
			"Transport middleware raised an exception.");
	}
	return 0;
};

