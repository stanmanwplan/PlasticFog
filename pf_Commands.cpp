//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_Commands.h"
#include "pf_DdsWaits.h"

#include "pf_Error.h"
#include "pf_OneshotWait.h"   // the one-shot sample rule: a registration ADD waits for the Register's own reader
#include <sstream>
#include <atomic>
#include <thread>
#include <chrono>

// THE ONE-SHOT SAMPLE RULE (pf_OneshotWait.h): is this envelope a service's registration ADD? A cmd_REGISTER carrying "A"
// (a heartbeat's is "B", the Register's request to re-announce "W"). Only a process's first one waits: a re-announce
// answers a Register that is already up, on the heartbeat's own thread.
static bool pfIsRegistrationAdd(const std::vector<std::unique_ptr<pf_Command>>& commands)
{
	for (const std::unique_ptr<pf_Command>& command : commands)
	{
		if (!command || command->getCmd() != pfCmd_ns::cmd_REGISTER) continue;
		const pfCmd_ns::opts options = command->getCmdOptions();
		for (const auto& option : options)
		{
			if (option.first == "A") return true;
		}
	}
	return false;
}
static std::atomic<bool> pfFirstAddWaited{false};

pf_Commands::pf_Commands()
{

}

pf_Commands::~pf_Commands()
{

}

pf_Commands::pf_Commands(const pf_Commands& other)
{
	*this = other;
}

pf_Commands& pf_Commands::operator=(const pf_Commands& other)
{
	if (this == &other)
	{
		return *this;
	}

	// Deep copy. Cloning rather than sharing is what lets the destructor be
	// defaulted: before this, every copy aliased the same pf_Command objects,
	// so freeing them here would have been a double free and NOT freeing them
	// leaked one command set per module per iteration.
	m_Commands.clear();
	m_Commands.reserve(other.m_Commands.size());
	for (unsigned int i = 0; i < other.m_Commands.size(); i++)
	{
		if (other.m_Commands[i])
		{
			m_Commands.push_back(std::unique_ptr<pf_Command>(other.m_Commands[i]->clone()));
		}
	}

	// The DDS members are deliberately NOT copied: they are per-object
	// publishing state, lazily built by publish(), and a copy must establish
	// its own rather than alias another object's writer.
	m_Recipient = other.m_Recipient;
	m_Version = other.m_Version;
	m_Processed = other.m_Processed;

	return *this;
}

void pf_Commands::setRecipient(unsigned long long recipient)
{
	m_Recipient = recipient;
}

unsigned long long pf_Commands::getRecipient()
{
	return m_Recipient;
}

void pf_Commands::setCommands(pf_Commands* pf_Commands_ptr)
{
	// Deep copy: the source keeps owning its commands, this object owns clones.
	m_Commands.clear();
	if (pf_Commands_ptr == nullptr)
	{
		return;
	}
	for (unsigned int i = 0; i < pf_Commands_ptr->m_Commands.size(); i++)
	{
		if (pf_Commands_ptr->m_Commands[i])
		{
			m_Commands.push_back(std::unique_ptr<pf_Command>(pf_Commands_ptr->m_Commands[i]->clone()));
		}
	}
};

void pf_Commands::setCommands(vector<pf_Command*> pf_Commands)
{
	// TAKES OWNERSHIP of every element, exactly as addCommand() does.
	m_Commands.clear();
	for (unsigned int i = 0; i < pf_Commands.size(); i++)
	{
		if (pf_Commands[i])
		{
			m_Commands.push_back(std::unique_ptr<pf_Command>(pf_Commands[i]));
		}
	}
};

vector<pf_Command*> pf_Commands::getCommands()
{
	// A non-owning VIEW over the commands this object owns. Source-compatible
	// with the ~90 call sites that iterate a vector<pf_Command*>; see the
	// lifetime warning on the declaration.
	vector<pf_Command*> view;
	view.reserve(m_Commands.size());
	for (unsigned int i = 0; i < m_Commands.size(); i++)
	{
		view.push_back(m_Commands[i].get());
	}
	return view;
};

void pf_Commands::addCommand(pf_Command* pf_Command_ptr)
{

#if Debug_Output >= 1
	std::cout << "\npf_Commands::addCommand()\n";
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "pf_Command_ptr->getCmd() = " << pf_Command_ptr->getCmd() << "\n\n";
	    std::cout << pf_record.str();
	}
#endif

	// TAKES OWNERSHIP. The pointer itself is stored, so a caller holding the
	// raw pointer may still mutate the command in place afterwards.
	m_Commands.push_back(std::unique_ptr<pf_Command>(pf_Command_ptr));
};

int pf_Commands::deleteCommand(pf_Command* pf_Command_ptr)
{
	for (auto it = m_Commands.begin(); it != m_Commands.end(); ++it) 
	{
		if (pf_Command_ptr->getCmd() == (*it)->getCmd())
		{
			m_Commands.erase(it);
			return 1;
		}
	}
	return 0;
};

void pf_Commands::clearCommands()
{
	m_Commands.clear();
};

void pf_Commands::reset()
{
	m_Commands.clear();
	m_Recipient = 0;
	m_Version = "none";
	m_Processed = 0;
	m_DdsInitialized = false;
	m_SubscriberAvailable_Timeout = { PF_DDS_MATCH_WAIT_SECONDS, 0 };
	m_SamplesAcknowleged_Timeout = { PF_DDS_ACK_WAIT_SECONDS, 0 };
	// TBD: Do the DDS member variables need to be reset here?
};

pf_Commands pf_Commands::makeAbandon(
	unsigned long long recipient,
	const std::string& submission,
	unsigned long long fromServiceId)
{
	// The "abandon" verb, addressed like pause and resume.
	pf_Command* abandon_ptr = new pf_Command;
	abandon_ptr->setCmd(pfCmd_ns::cmd_ABANDON);
	abandon_ptr->addCmdOption(pfCmd_ns::abandonTokenOption(), submission);
	abandon_ptr->addCmdOption(pfCmd_ns::abandonFromOption(), std::to_string(fromServiceId));

	pf_Commands commands;
	commands.addCommand(abandon_ptr);
	commands.setRecipient(recipient);
	return commands;
}

int pf_Commands::publish(pfMessenger::PF_COMMANDSDataWriter_var* dataWriter_ptr)
{
#if Debug_Output >= 1
	std::cout << "\npf_Commands::publish()\n";
#endif
	try
	{
#if Debug_Output >= 1
		std::cout << "\npf_Commands::publish()\n";
		std::cout << "Blocking until subscriber is available\n";
#endif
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
			// TBD: Set timouts via method calls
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

#if Debug_Output >= 1
		std::cout << "\npf_Commands::publish()\n";
		std::cout << "Finished blocking until subscriber is available\n";
#endif
		//Finished blocking
		m_Ws->detach_condition(m_Condition);

		// THE ONE-SHOT SAMPLE RULE (pf_OneshotWait.h): the wait above is for ANY reader. A service's one ADD waits for
		// the registry's OWN reader, named in USER_DATA. Always: no switch.
		bool oneshotAdd = false;
		pf_OneshotWaited oneshotFirst;
		if (pfIsRegistrationAdd(m_Commands) && !pfFirstAddWaited.exchange(true))
		{
			oneshotAdd = true;
			oneshotFirst = pf_OneshotAwait((*dataWriter_ptr).in(), m_Recipient, pf_OneshotBoundMs());
			if (oneshotFirst.named) pf_OneshotRecord("registration_add", m_Recipient, "matched", oneshotFirst);
		}

		// Publish the message
		pfMessenger::PF_COMMANDS aMessage;
		aMessage.recipient = m_Recipient;

#if Debug_Output >= 1
		std::cout << "\npf_Commands::publish()\n";
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "aMessage.recipient = " << aMessage.recipient << "\n";
		    std::cout << pf_record.str();
		}
#endif

		aMessage.pf_Command_seq.length(m_Commands.size());
		for (unsigned int i = 0; i < m_Commands.size(); i++)
		{
			aMessage.pf_Command_seq[i].command =
				m_Commands.at(i)->getCmd();
			aMessage.pf_Command_seq[i].options.commandOption_seq.length
				(m_Commands.at(i)->getCmdOptions().size());
			for (
				unsigned int j = 0;
				j < m_Commands.at(i)->getCmdOptions().size();
				j++
				)
			{
				aMessage.pf_Command_seq[i].options.commandOption_seq[j].option =
					m_Commands.at(i)->getCmdOptions().at(j).first.c_str();
				aMessage.pf_Command_seq[i].options.commandOption_seq[j].value =
					m_Commands.at(i)->getCmdOptions().at(j).second.c_str();
			}
		}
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
		// On expiry the sample went out blind above; one more bounded wait, and it is re-sent once.
		if (oneshotAdd && !oneshotFirst.named)
		{
			pf_OneshotRecord("registration_add", m_Recipient, "expired_written", oneshotFirst);
			const pf_OneshotWaited oneshotSecond = pf_OneshotAwait((*dataWriter_ptr).in(), m_Recipient, pf_OneshotBoundMs());
			(void)(*dataWriter_ptr)->write(aMessage, instanceHandle);
			pf_OneshotRecord("registration_add", m_Recipient, oneshotSecond.named ? "re_sent_matched" : "re_sent_unmatched", oneshotSecond);
		}
/*
#if Debug_Output >= 1
		std::cout << "\npf_Commands::publish()\n";
		std::cout << "Published message, waiting for samples to be ack'ed\n";
#endif
		// Wait for samples to be acknowledged
		DDS::Duration_t m_SamplesAcknowleged_Timeout = { PF_DDS_ACK_WAIT_SECONDS, 0 };
		if ((*dataWriter_ptr)->wait_for_acknowledgments(m_SamplesAcknowleged_Timeout) != DDS::RETCODE_OK)
		{
			ACE_ERROR_RETURN((LM_ERROR,
				ACE_TEXT("ERROR: %N:%l: pf_Commands::publish() -")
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


