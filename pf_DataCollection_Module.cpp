//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_DataCollection_Module.h"

#include "pf_Error.h"
#include <thread>
#include <chrono>
pf_DataCollection_Module::pf_DataCollection_Module()
{
	pf_Module::m_ModuleType = pf_Module::modTypes::data_modtype;
}

pf_DataCollection_Module::~pf_DataCollection_Module()
{

}

pf_Module::modTypes pf_DataCollection_Module::getModuleType()
{
	return m_ModuleType;
}

void pf_DataCollection_Module::setRecipient(unsigned long long id)
{
	m_Recipient = id;
};

unsigned long long pf_DataCollection_Module::getRecipient()
{
	return m_Recipient;
};

void pf_DataCollection_Module::setId(unsigned long long id)
{
	m_Id = id;
};

unsigned long long pf_DataCollection_Module::getId()
{
	return m_Id;
};

void pf_DataCollection_Module::setServiceIdsModule(bool serviceIdsModule)
{
	m_ServiceIdsModule = serviceIdsModule;
}

bool pf_DataCollection_Module::getServiceIdsModule()
{
	return m_ServiceIdsModule;
}

void pf_DataCollection_Module::setVersion(string version)
{
	m_Version = version;
};

string pf_DataCollection_Module::getVersion()
{
	return m_Version;
};

void pf_DataCollection_Module::setProcessed(bool processed)
{
	m_Processed = processed;
}

bool pf_DataCollection_Module::getProcessed()
{
	return m_Processed;
}

void pf_DataCollection_Module::setCommands(pf_Commands commands)
{
	m_Commands = commands;
};

pf_Commands pf_DataCollection_Module::getCommands()
{
	return m_Commands;
};

int pf_DataCollection_Module::addAttribute(string attrName, string attrValue)
{
	for (auto it = m_Attributes.begin(); it != m_Attributes.end(); it++)
	{
		if (it->first == attrName)
		{
			return pfRet_ns::ATTR_EXISTS;
		}
	}
	m_Attributes.push_back({ attrName,attrValue });
	return pfRet_ns::ATTR_OK;
}

int pf_DataCollection_Module::retrieveAttribute(string attrName, string& attrValue)
{
	for (auto it = m_Attributes.begin(); it != m_Attributes.end(); it++)
	{
		if (it->first == attrName)
		{
			attrValue = it->second;
			return pfRet_ns::ATTR_OK;
		}
	}
	return pfRet_ns::ATTR_NOT_FOUND;
}

int pf_DataCollection_Module::removeAttribute(string attrName)
{
	for (auto it = m_Attributes.begin(); it != m_Attributes.end(); it++)
	{
		if (it->first == attrName)
		{
			m_Attributes.erase(it);
			return pfRet_ns::ATTR_OK;
		}
	}
	return pfRet_ns::ATTR_NOT_FOUND;
}

void pf_DataCollection_Module::setAttributes(vector<pair<string, string>> attributes)
{
	m_Attributes.clear();
	m_Attributes = attributes;
}

vector<pair<string, string>> pf_DataCollection_Module::getAttributes()
{
	return m_Attributes;
}

void pf_DataCollection_Module::clearAttributes()
{
	m_Attributes.clear();
}

void pf_DataCollection_Module::setData(string data)
{
	m_Data = data;
}

string pf_DataCollection_Module::getData()
{
	return m_Data;
}

void pf_DataCollection_Module::trimData()
{
	// an empty collection has no last character to trim
	if (!m_Data.empty() && m_Data.back() == '\n')
	{
		m_Data.pop_back();
	}
}

void pf_DataCollection_Module::setFilePath(string filePath)
{
	m_FilePath = filePath;
}

string pf_DataCollection_Module::getFilePath()
{
	return m_FilePath;
}

void pf_DataCollection_Module::setFileName(string fileName)
{
	m_FileName = fileName;
}

string pf_DataCollection_Module::getFileName()
{
	return m_FileName;
}

void pf_DataCollection_Module::getSubscrAvailTimeout(long& sec, unsigned long& nsec)
{
	sec = m_SubscriberAvailable_Timeout.sec;
	nsec = m_SubscriberAvailable_Timeout.nanosec;
}

void pf_DataCollection_Module::getSampleAckTimeout(long& sec, unsigned long& nsec)
{
	sec = m_SamplesAcknowleged_Timeout.sec;
	nsec = m_SamplesAcknowleged_Timeout.nanosec;
}

int pf_DataCollection_Module::publish(pfMessenger::DATA_MODULEDataWriter_var* dataWriter_ptr)
{
	try
	{
		// ***********************************
		// Block until subscriber is available
		// ***********************************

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

		// ***********************************
		// Setup the message for publication
		// ***********************************

		// Add the main attributes via the corresponding message fields
		pfMessenger::DATA_MODULE aMessage;
		aMessage.recipient = m_Recipient;
		aMessage.id = m_Id;
		aMessage.containsServiceIds = m_ServiceIdsModule;
		aMessage.version = m_Version.c_str();
		aMessage.isProcessed = m_Processed;
		aMessage.dataFile.fileContent = m_Data.c_str();
		aMessage.dataFile.filePath = m_FilePath.c_str();
		aMessage.dataFile.fileName = m_FileName.c_str();

		// Add the attributes from m_Attributes
		unsigned int attrSize = m_Attributes.size();
		unsigned int attrIndex = 0;
		aMessage.dataAttributes.nodeAttribute_seq.length(attrSize);
		while (attrIndex != attrSize)
		{
			aMessage.dataAttributes.nodeAttribute_seq[attrIndex].attrName =
				(m_Attributes[attrIndex].first).c_str();
			aMessage.dataAttributes.nodeAttribute_seq[attrIndex].attrValue =
				(m_Attributes[attrIndex].second).c_str();
			attrIndex++;
		}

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

		// ******************************************
		// Write message and wait for acknowledgement
		// ******************************************

		// Write the message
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
		// Data readers must have a RELIABLE setting for the RELIABILITY QoS doc error? 
		// ...(which is the default) in order for wait_for_acknowledgements() to work.
		// Plus remove infinite loop from reg.
		/*
		// Wait for samples to be acknowledged
		// TBD: Remove:
		std::cout << "ABOUT TO WAIT IN pf_DataCollection_Module::publish()\n";
		if ((*dataWriter_ptr)->wait_for_acknowledgments(m_SamplesAcknowleged_Timeout) != DDS::RETCODE_OK)
		{
			ACE_ERROR_RETURN((LM_ERROR,
				ACE_TEXT("ERROR: %N:%l: pf_DataCollection_Module::publish() -")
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

