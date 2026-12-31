//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_OverallProblem.h"
#include "pf_DdsWaits.h"

#include "pf_Error.h"
#include <thread>
#include <chrono>
pf_OverallProblem::pf_OverallProblem()
{
};

pf_OverallProblem::pf_OverallProblem(int argc, ACE_TCHAR* argv[])
{
	m_Argc = argc;
	m_Argv = argv;
};

pf_OverallProblem::~pf_OverallProblem()
{
	if (m_DdsInitialized)
	{
		// Clean-up!
		m_Participant->delete_contained_entities();
		m_Dpf->delete_participant(m_Participant);
		TheServiceParticipant->shutdown();
	}
};

void pf_OverallProblem::setRecipient(unsigned long long recipient)
{
	m_Recipient = recipient;
};

unsigned long long pf_OverallProblem::getRecipient()
{
	return m_Recipient;
};

void pf_OverallProblem::setId(unsigned long long id)
{
	m_Id = id;
};

unsigned long long pf_OverallProblem::getId()
{
	return m_Id;
};

void pf_OverallProblem::setVersion(string version)
{
	m_Version = version;
};

string pf_OverallProblem::getVersion()
{
	return m_Version;
};

void pf_OverallProblem::setProcessed(bool processed)
{
	m_Processed = processed;
};

bool pf_OverallProblem::getProcessed()
{
	return m_Processed;
};

void pf_OverallProblem::setCommands(pf_Commands pf_Commands)
{
	m_Commands = pf_Commands;
};

pf_Commands pf_OverallProblem::getCommands()
{
	return m_Commands;
};

void pf_OverallProblem::setGraph(string pfGraph)
{
	m_Graph = pfGraph;
};

string pf_OverallProblem::getGraph()
{
	return m_Graph;
};

int pf_OverallProblem::publish(pfMessenger::OVERALL_PROBLEMDataWriter_var* dataWriter_ptr)
{
	try
	{
		// Block until subscriber is available
		m_Condition = (*dataWriter_ptr)->get_statuscondition();
		
		m_Condition->set_enabled_statuses(DDS::PUBLICATION_MATCHED_STATUS);

		m_Ws = new DDS::WaitSet;
		m_Ws->attach_condition(m_Condition);

		while (true)
		{
			if ((*dataWriter_ptr)->get_publication_matched_status(m_Matches) != ::DDS::RETCODE_OK)
			{
				PF_RETURN_ERROR_NATIVE(
					1,
					pf_ErrorCategory::Transport,
					pf_ErrorCodes::TransportDiscoveryFailed,
					"operation=get_publication_matched_status",
					"Transport publication-match status query failed.");
			}

			if (m_Matches.current_count >= 1)
			{
				break;
			}

			DDS::Duration_t m_SubscriberAvailable_Timeout = { PF_DDS_MATCH_WAIT_SECONDS, 0 };
			if (m_Ws->wait(m_Conditions, m_SubscriberAvailable_Timeout) != DDS::RETCODE_OK)
			{

				PF_RETURN_ERROR_NATIVE(
					1,
					pf_ErrorCategory::Transport,
					pf_ErrorCodes::TransportTimeout,
					"operation=wait",
					"Transport wait operation failed or timed out.");

			}

			std::this_thread::sleep_for(std::chrono::microseconds(0));

		}

		m_Ws->detach_condition(m_Condition);

		// Publish the message
		pfMessenger::OVERALL_PROBLEM  aMessage;
		aMessage.recipient = m_Recipient;
		aMessage.id = m_Id;
		aMessage.version = m_Version.c_str();
		aMessage.processed = m_Processed;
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
		aMessage.graph = m_Graph.c_str();
		
		DDS::InstanceHandle_t instanceHandle = (*dataWriter_ptr)->register_instance(aMessage);
		DDS::ReturnCode_t error = (*dataWriter_ptr)->write(aMessage, instanceHandle);
		if (error != DDS::RETCODE_OK)
		{
			PF_RETURN_ERROR_NATIVE(
				1,
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportWriteFailed,
				"operation=write; return_code=" << error,
				"Transport sample write failed.");
		}

		/*
		// Wait for samples to be acknowledged
		DDS::Duration_t m_SamplesAcknowleged_Timeout = { 30, 0 };
		if ((*dataWriter_ptr)->wait_for_acknowledgments(m_SamplesAcknowleged_Timeout) != DDS::RETCODE_OK)
		{
			ACE_ERROR_RETURN((LM_ERROR,
				ACE_TEXT("ERROR: %N:%l: pf_OverallProblem::publish() -")
				ACE_TEXT(" wait_for_acknowledgments failed!\n")),
				1);
		}
		*/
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

