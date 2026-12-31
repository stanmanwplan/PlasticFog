#include <sstream>
//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_ReducedCosts.h"

#include "pf_WireTrace.h"   // the wire trace's records and file, and the reply wait's slices hook

#include "pf_HarnessMarks.h"
#include "pf_VarValue.h"   // the one read of a var's value, whatever its type
 
#include "pf_Error.h"
void pf_ReducedCosts::setReducedCosts(pfVar_ns::reducedCostVars reducedCostVars)
{
	m_ReducedCosts = reducedCostVars;
}

pfVar_ns::reducedCostVars pf_ReducedCosts::getReducedCosts()
{
	return m_ReducedCosts;
}

void pf_ReducedCosts::clearReducedCosts()
{
	m_ReducedCosts.varValues.clear();
}

void pf_ReducedCosts::setRmpId(unsigned long long rmpId)
{
	m_RmpId = rmpId;
}

unsigned long long pf_ReducedCosts::getRmpId()
{
	return m_RmpId;
}

void pf_ReducedCosts::setRmpServiceId(unsigned long long rmpServiceId)
{
	m_RmpServiceId = rmpServiceId;
}

unsigned long long pf_ReducedCosts::getRmpServiceId()
{
	return m_RmpServiceId;
}


void pf_ReducedCosts::setSubprobId(unsigned long long subprobId)
{
	m_SubprobId = subprobId;
}

unsigned long long pf_ReducedCosts::getSubprobId()
{
	return m_SubprobId;
}

void pf_ReducedCosts::setSubprobServiceId(unsigned long long subprobServiceId)
{
	m_SubprobServiceId = subprobServiceId;
}

unsigned long long pf_ReducedCosts::getSubprobServiceId()
{
	return m_SubprobServiceId;
}

void pf_ReducedCosts::setIterCount(int iterCount)
{
	m_IterCount = iterCount;
}

unsigned long long pf_ReducedCosts::getIterCount()
{
	return m_IterCount;
}

void pf_ReducedCosts::setSearchNodeId(unsigned long long searchNodeId)
{
	m_SearchNodeId = searchNodeId;
}

unsigned long long pf_ReducedCosts::getSearchNodeId()
{
	return m_SearchNodeId;
}

void pf_ReducedCosts::setCommands(pf_Commands commands)
{
	m_Commands = commands;
}

pf_Commands pf_ReducedCosts::getCommands()
{
	return m_Commands;
}

void pf_ReducedCosts::setCorrelationId(const std::string& correlationId)
{
	m_CorrelationId = correlationId;
}

const std::string& pf_ReducedCosts::getCorrelationId() const
{
	return m_CorrelationId;
}

int pf_ReducedCosts::publish(pfMessenger::REDUCED_COSTSDataWriter_var* reducedCostsDataWriter_ptr)
{ 
	try
	{
		// ***********************************
		// Setup the message for publication
		// ***********************************

		// Add the main attributes via the corresponding message fields
		pfMessenger::REDUCED_COSTS aMessage;
		aMessage.rmpId = m_RmpId;
		aMessage.rmpServiceId = m_RmpServiceId;
		aMessage.subprobId = m_SubprobId;
		aMessage.subprobServiceId = m_SubprobServiceId;
		aMessage.iterCount = m_IterCount;
		aMessage.searchNodeId = m_SearchNodeId;
		// The campaign's correlation id, on the existing retCode.
		aMessage.retCode.value = m_CorrelationId.c_str();

#if Debug_Output >= 1
		std::cout << "\n\npf_ReducedCosts::publish()\n";
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "m_Commands.getCommands().size() = " << m_Commands.getCommands().size() << "\n";
		    std::cout << pf_record.str();
		}
		std::cout << "These commands were passed:\n";
#endif
		// Add the commands from m_Commands
		aMessage.commands.pf_Command_seq.length(m_Commands.getCommands().size());
		for (unsigned int i = 0; i < m_Commands.getCommands().size(); i++)
		{
#if Debug_Output >= 1
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "Command " << i << " = " << m_Commands.getCommands().at(i)->getCmd() << "\n";
			    std::cout << pf_record.str();
			}
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "Command options for " << i << " = ";
			    std::cout << pf_record.str();
			}
#endif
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
#if Debug_Output >= 1
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "Command option " << j << " = " << m_Commands.getCommands().at(i)->getCmdOptions().at(j).first.c_str() << "\n";
				    std::cout << pf_record.str();
				}
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "Command value  " << j << " = " << m_Commands.getCommands().at(i)->getCmdOptions().at(j).second.c_str() << "\n";
				    std::cout << pf_record.str();
				}
#endif
				aMessage.commands.pf_Command_seq[i].options.commandOption_seq[j].option =
					m_Commands.getCommands().at(i)->getCmdOptions().at(j).first.c_str();
				aMessage.commands.pf_Command_seq[i].options.commandOption_seq[j].value =
					m_Commands.getCommands().at(i)->getCmdOptions().at(j).second.c_str();
			}
		}

#if Debug_Output >= 1
		std::cout << "These prices were passed:\n";
#endif

		// Add the prices from m_ReducedCosts
		//
		// THE HARNESS MARK: the price vector's IDENTITY is accumulated here, in the
		// assembly loop and OUTSIDE every Debug_Output region, so that what the
		// mark reports is the vector that is actually assembled rather than the
		// vector a diagnostics switch happened to print.
		pf_HarnessMarks::PriceFingerprint priceFingerprint;
		aMessage.prices.variable_seq.length(m_ReducedCosts.varValues.size());
		for (unsigned int i = 0; i < m_ReducedCosts.varValues.size(); i++)
		{
#if Debug_Output >= 1
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "Price ID   " << i << " = " << m_ReducedCosts.varValues[i].id << "\n";
			    std::cout << pf_record.str();
			}
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "Price Type " << i << " = " << (pfMessenger::varType)m_ReducedCosts.varValues[i].type << "\n";
			    std::cout << pf_record.str();
			}
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "Price Full Name " << i << " = " << m_ReducedCosts.varValues[i].fullName << "\n";
			    std::cout << pf_record.str();
			}
#endif
			aMessage.prices.variable_seq[i].id = m_ReducedCosts.varValues[i].id;
			aMessage.prices.variable_seq[i].fullName = m_ReducedCosts.varValues[i].fullName.c_str();
			aMessage.prices.variable_seq[i].type = (pfMessenger::varType)m_ReducedCosts.varValues[i].type;
			// every entry is offered to the fingerprint, which hashes a REAL one alone (pf_HarnessMarks.h)
			priceFingerprint.addEntry(
				m_ReducedCosts.varValues[i].fullName,
				m_ReducedCosts.varValues[i].type == pfVar_ns::varType::REAL,
				pf_VarValueToDouble(m_ReducedCosts.varValues[i]));
			switch (m_ReducedCosts.varValues[i].type)
			{
			case pfVar_ns::varType::REAL:
				aMessage.prices.variable_seq[i].realValue = m_ReducedCosts.varValues[i].value.realValue;
#if Debug_Output >= 1
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "Price realValue " << i << " = " << m_ReducedCosts.varValues[i].value.realValue << "\n";
				    std::cout << pf_record.str();
				}
#endif
				break;
			case pfVar_ns::varType::INTEGER:
				aMessage.prices.variable_seq[i].integerValue = m_ReducedCosts.varValues[i].value.integerValue;
				break;
			case pfVar_ns::varType::BINARY:
				if (m_ReducedCosts.varValues[i].value.binaryValue)
				{
					aMessage.prices.variable_seq[i].binaryValue = true;
				}
				else
				{
					aMessage.prices.variable_seq[i].binaryValue = false;
				}
				break;
			}
		}

		// ******************************************
		// Write message
		// ******************************************

		// THE HARNESS MARK of the price publish, announced unconditionally, after
		// the message is assembled and BEFORE write() puts it on the wire --
		// hence _BEGIN. The harness reads this one line, not any Debug_Output
		// string out of rmp.out.
		// It carries the vector's IDENTITY, not its elements: n, and two
		// fingerprints. fp hashes the vector as it would print at six significant
		// digits -- the equality the farm lane's productive-round count needs, and
		// the reason rounds 5 and 6 of pfe006-farm stay one productive round and
		// one repeat despite their -2.84217e-14 noise. fpx hashes the same vector
		// at full precision and is narrated only.
		pf_HarnessMarks::emitLine(
			std::cout,
			pf_HarnessMarks::formatPricePublishBegin(
				m_SubprobServiceId,
				static_cast<long long>(m_IterCount),
				m_ReducedCosts.varValues.size(),
				priceFingerprint.fp(),
				priceFingerprint.fpx()));

#if Debug_Output >= 1
		std::cout << "\n\npf_ReducedCosts::publish()\n";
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
		//reducedCostsDataWriter->get_qos(curQos);
		//std::cout << "reducedCostsDataWriter's durability.kind = " << curQos.durability.kind << "\n";
		std::cout << "About to call reducedCostsDataWriter->write(aMessage, instanceHandle)\n";
#endif

		// Write the message
		// Initialised. Passing an UNINITIALISED handle to write() is undefined:
		// whatever the stack happened to hold would be handed to OpenDDS as an
		// instance handle, and whether the write succeeded would depend on the
		// stack layout of the callers above it -- one more call ahead of this
		// one can turn the garbage into a non-nil, invalid handle, so
		// every REDUCED_COSTS write fails with RETCODE_BAD_PARAMETER (3) and the
		// whole distributed pricing path went silently over to CBC.
		//
		// HANDLE_NIL is what the commented-out register_instance() call would
		// have produced the effect of: it tells the writer to look the
		// instance up from the sample's key fields. Every other publisher in
		// the tree (pf_SubprobSolution, pf_Commands, pf_Rmp_Module, ...) calls
		// register_instance() and so never had this exposure.
		DDS::InstanceHandle_t instanceHandle = DDS::HANDLE_NIL; // = (*reducedCostsDataWriter_ptr)->register_instance(aMessage);
#if Debug_Output >= 1
		// HERE HERE: TRY EVERY POSSILBE COMBINATION OF SETTING VARS, DECLARING VARS, 
		// ADDING LARGE BLOCKS BETWEEN VARS, LOOK AT ALL VALUES OF VARS, REMOVE
		// ALL POSSIBLE LINES THAT USE PTRS ETC UPON SEND/RECEIVE VALS...
		//
		// IF NECESSARY, INSTALL LATEST OPENDDS.
#endif
		DDS::ReturnCode_t error = (*reducedCostsDataWriter_ptr)->write(aMessage, instanceHandle);
		// THE WIRE TRACE: THE REQUEST'S SEND, with what write()
		// returned on the same line -- so a request that FAILED to go out is on
		// the stream as a send with a non-zero rc, which is the one thing a
		// silence can never say. Writes nothing with PF_TEST_WIRE_TRACE unset.
		// THE WRITER'S MATCHED SUBSCRIPTION COUNT AT THIS WRITE, which is
		// what decides the discovery-race hypothesis (pf_WireTrace.h).
		// Queried only with the gate on.
		int wireMatched = -1;
		if (pf_WireTraceEnabled())
		{
			DDS::PublicationMatchedStatus matchedStatus;
			if ((*reducedCostsDataWriter_ptr)->get_publication_matched_status(matchedStatus)
					== DDS::RETCODE_OK)
			{
				wireMatched = static_cast<int>(matchedStatus.current_count);
			}
		}
		pf_WireLine("send", "REDUCED_COSTS",
			m_RmpServiceId, m_SubprobServiceId, m_RmpId, m_SubprobId,
			static_cast<unsigned long>(m_IterCount), 0UL,
			static_cast<int>(error), m_CorrelationId, "-", wireMatched);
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
			std::cout << "Successfully called reducedCostsDataWriter->write(aMessage, instanceHandle)\n";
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

