//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_Subprob_Module.h"
#include "pf_DdsWaits.h"

#include "pf_Error.h"
#include <thread>
#include <chrono>
pf_Subprob_Module::pf_Subprob_Module()
{
	pf_Module::m_ModuleType = pf_Module::modTypes::subprob_modtype;
}

pf_Subprob_Module::~pf_Subprob_Module()
{

}

pf_Module::modTypes pf_Subprob_Module::getModuleType()
{
	return m_ModuleType;
}

void pf_Subprob_Module::clear()
{
	m_Recipient = 0;
	m_Id = 0;
	m_RmpId = 0;
	m_RmpServiceId = 0;
	m_Version = "none";
	m_Commands.reset();
	m_SubprobSourceCode_File = "";
	m_IsProcessed = false;
	m_SubprobSourceCode = "";
	m_Attributes.clear();
	m_DataCollections.clear();
	m_SubscriberAvailable_Timeout = { PF_DDS_MATCH_WAIT_SECONDS, 0 };
	m_SamplesAcknowleged_Timeout = { PF_DDS_ACK_WAIT_SECONDS, 0 };
}

void pf_Subprob_Module::setRecipient(unsigned long long id)
{
	m_Recipient = id;
};

unsigned long long pf_Subprob_Module::getRecipient()
{
	return m_Recipient;
};

void pf_Subprob_Module::setId(unsigned long long id)
{
	m_Id = id;
};

unsigned long long pf_Subprob_Module::getId()
{
	return m_Id;
};

void pf_Subprob_Module::setRmpId(unsigned long long id)
{
	m_RmpId = id;
}

unsigned long long pf_Subprob_Module::getRmpId()
{
	return m_RmpId;
}

void pf_Subprob_Module::setRmpServiceId(unsigned long long id)
{
	m_RmpServiceId = id;
}

unsigned long long pf_Subprob_Module::getRmpServiceId()
{
	return m_RmpServiceId;
}

void pf_Subprob_Module::setSubprobSolutionWriter(pfMessenger::SUBPROB_SOLUTIONDataWriter_var subprobSolutionDataWriter)
{
	m_SubprobSolution_DataWriter = subprobSolutionDataWriter;
}

pfMessenger::SUBPROB_SOLUTIONDataWriter_var pf_Subprob_Module::getSubprobSolutionWriter()
{
	return m_SubprobSolution_DataWriter;
}

void pf_Subprob_Module::setIterCount(unsigned int iterCount)
{
	m_IterCount = iterCount;
};

unsigned int pf_Subprob_Module::getIterCount()
{
	return m_IterCount;
};

void pf_Subprob_Module::setVersion(string version)
{
	m_Version = version;
};

string pf_Subprob_Module::getVersion()
{
	return m_Version;
};

void pf_Subprob_Module::setProcessed(bool processed)
{
	m_IsProcessed = processed;
}

bool pf_Subprob_Module::getProcessed()
{
	return m_IsProcessed;
}

void pf_Subprob_Module::setCommands(pf_Commands commands)
{
	m_Commands = commands;
};

pf_Commands pf_Subprob_Module::getCommands()
{
	return m_Commands;
};

void pf_Subprob_Module::setSubprobSourceCode(string subprob)
{
	m_SubprobSourceCode = subprob;
};

string pf_Subprob_Module::getSubprobSourceCode()
{
	return m_SubprobSourceCode;
};

void pf_Subprob_Module::setSubprobSourceCodeFile(string subprobFile)
{
	m_SubprobSourceCode_File = subprobFile;
};

string pf_Subprob_Module::getSubprobSourceCodeFile()
{
	return m_SubprobSourceCode_File;
};

int pf_Subprob_Module::addAttribute(string attrName, string attrValue)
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

int pf_Subprob_Module::retrieveAttribute(string attrName, string& attrValue)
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

int pf_Subprob_Module::removeAttribute(string attrName)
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

void pf_Subprob_Module::setAttributes(vector<pair<string, string>> attributes)
{
	m_Attributes.clear();
	m_Attributes = attributes;
}

vector<pair<string, string>> pf_Subprob_Module::getAttributes()
{
	return m_Attributes;
}

void pf_Subprob_Module::clearAttributes()
{
	m_Attributes.clear();
}

int pf_Subprob_Module::addDataCollection(pf_DataCollection_Module* dataCollection_ptr)
{
	unsigned long long id;
	id = dataCollection_ptr->getId();
	for (auto it = m_DataCollections.begin(); it != m_DataCollections.end(); it++)
	{
		if ((*it)->getId() == id)
		{
			return pfRet_ns::DATA_EXISTS;
		}
	}
	m_DataCollections.push_back(dataCollection_ptr);
	return pfRet_ns::DATA_OK;
}

int pf_Subprob_Module::retrieveDataCollection(unsigned long long id, pf_DataCollection_Module*& retrievedDataCollection)
{
	for (auto it = m_DataCollections.begin(); it != m_DataCollections.end(); it++)
	{
		if ((*it)->getId() == id)
		{
			retrievedDataCollection = *it;
			return pfRet_ns::DATA_OK;
		}
	}
	return pfRet_ns::DATA_NOT_FOUND;
}

int pf_Subprob_Module::removeDataCollection(unsigned long long id, bool deleteDataCollection)
{
	bool didRemoval = false;
	// Every instance with this id is removed. The loop goes on from the iterator the erase returns: the one
	// it erased is no longer an iterator of this vector.
	for (auto it = m_DataCollections.begin(); it != m_DataCollections.end(); )
	{
		if ((*it)->getId() == id)
		{
			if (deleteDataCollection)
			{
				delete(*it);
			}
			it = m_DataCollections.erase(it);
			didRemoval = true;
		}
		else
		{
			++it;
		}
	}
	if (didRemoval)
	{
		return(pfRet_ns::DATA_OK);
	}
	else
	{
		return(pfRet_ns::DATA_NOT_FOUND);
	}
}

void pf_Subprob_Module::setDataCollections(vector<pf_DataCollection_Module*> dataCollections)
{
	m_DataCollections = dataCollections;
}

vector <pf_DataCollection_Module*> pf_Subprob_Module::getDataCollections()
{
	return m_DataCollections;
}

void pf_Subprob_Module::clearDataCollections()
{
	m_DataCollections.clear();
}

int pf_Subprob_Module::addReducedCostVar(pfVar_ns::reducedCostVar price)
{
	// TBD: Cost IDs must be unique within m_ReducedCosts
	m_ReducedCosts.varValues.push_back(price);
	return pfRet_ns::DATA_OK;
}

void pf_Subprob_Module::setReducedCosts(pfVar_ns::reducedCostVars prices)
{
	m_ReducedCosts = prices;
}

pfVar_ns::reducedCostVars pf_Subprob_Module::getReducedCosts()
{
	return m_ReducedCosts;
}

void pf_Subprob_Module::clearReducedCosts()
{
	m_ReducedCosts.varValues.clear();
}

void pf_Subprob_Module::getSubscrAvailTimeout(long& sec, unsigned long& nsec)
{
	sec = m_SubscriberAvailable_Timeout.sec;
	nsec = m_SubscriberAvailable_Timeout.nanosec;
}

void pf_Subprob_Module::getSampleAckTimeout(long& sec, unsigned long& nsec)
{
	sec = m_SamplesAcknowleged_Timeout.sec;
	nsec = m_SamplesAcknowleged_Timeout.nanosec;
}

int pf_Subprob_Module::publish(pfMessenger::SUBPROB_MODULEDataWriter_var subprobDataWriter)
{
	try
	{
		// ***********************************
		// Block until subscriber is available
		// ***********************************

		m_Condition = subprobDataWriter->get_statuscondition();
		m_Condition->set_enabled_statuses(DDS::PUBLICATION_MATCHED_STATUS);
		m_Ws = new DDS::WaitSet;
		m_Ws->attach_condition(m_Condition);
		while (true)
		{
			if (subprobDataWriter->get_publication_matched_status(m_Matches) != ::DDS::RETCODE_OK)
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
		pfMessenger::SUBPROB_MODULE aMessage;
		aMessage.recipient          = m_Recipient;
		aMessage.id                 = m_Id;
		aMessage.version            = m_Version.c_str();
		aMessage.isProcessed        = m_IsProcessed;
		aMessage.rmpId              = m_RmpId;
		aMessage.rmpServiceId       = m_RmpServiceId;
		aMessage.subprobSourceCode.fileContent = m_SubprobSourceCode.c_str();

		// Add the data from m_DataCollections
		unsigned int dataCollectionSize = m_DataCollections.size();
		unsigned int dataCollectionIndex = 0;
		aMessage.dataCollection_seq.length(dataCollectionSize);
		while (dataCollectionIndex != dataCollectionSize)
		{
			aMessage.dataCollection_seq[dataCollectionIndex].theId =
				m_DataCollections[dataCollectionIndex]->getId();
			aMessage.dataCollection_seq[dataCollectionIndex].theFileName =
				m_DataCollections[dataCollectionIndex]->getFileName().c_str();
			aMessage.dataCollection_seq[dataCollectionIndex].theFilePath =
				m_DataCollections[dataCollectionIndex]->getFilePath().c_str();
			aMessage.dataCollection_seq[dataCollectionIndex].theFileContent =
				m_DataCollections[dataCollectionIndex]->getData().c_str();
			dataCollectionIndex++;
		}

		// Add the attributes from m_Attributes
		unsigned int attrSize = m_Attributes.size();
		unsigned int attrIndex = 0;
		aMessage.subprobAttributes.nodeAttribute_seq.length(attrSize);
		while (attrIndex != attrSize)
		{
			aMessage.subprobAttributes.nodeAttribute_seq[attrIndex].attrName =
				(m_Attributes[attrIndex].first).c_str();
			aMessage.subprobAttributes.nodeAttribute_seq[attrIndex].attrValue =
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
		DDS::InstanceHandle_t instanceHandle = subprobDataWriter->register_instance(aMessage);
		DDS::ReturnCode_t error = subprobDataWriter->write(aMessage, instanceHandle);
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
		// TBD: Remove:
		std::cout << "ABOUT TO WAIT IN pf_Subprob_Module::publish()\n";
		if ((*dataWriter_ptr)->wait_for_acknowledgments(m_SamplesAcknowleged_Timeout) != DDS::RETCODE_OK)
		{
			ACE_ERROR_RETURN((LM_ERROR,
				ACE_TEXT("ERROR: %N:%l: pf_Subprob_Module::publish() -")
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