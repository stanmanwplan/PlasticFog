//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include <algorithm>
#include <cstddef>
#include <mutex>
#include "pf_Rmp_Module.h"
#include "pf_DdsWaits.h"

#include "pf_Error.h"
#include <thread>
#include <chrono>
pf_Rmp_Module::pf_Rmp_Module()
{
	pf_Module::m_ModuleType = pf_Module::modTypes::rmp_modtype;
}

pf_Rmp_Module::~pf_Rmp_Module()
{

}

pf_Module::modTypes pf_Rmp_Module::getModuleType()
{
	return m_ModuleType;
}

// A module a service RECEIVED is the only owner of the data-collection objects received with it: retiring the
// module frees them (all but any that keep_ptr, the module replacing it, holds too). Returns how many it freed.
std::size_t pf_DeleteReceivedRmpModule(pf_Rmp_Module* module_ptr, pf_Rmp_Module* keep_ptr)
{
	if (module_ptr == nullptr) return 0U;

	const vector<pf_DataCollection_Module*> kept = (keep_ptr != nullptr)
		? keep_ptr->getDataCollections()
		: vector<pf_DataCollection_Module*>();
	const vector<pf_DataCollection_Module*> collections = module_ptr->getDataCollections();
	std::size_t freed = 0U;
	for (pf_DataCollection_Module* collection_ptr : collections)
	{
		if (collection_ptr == nullptr) continue;
		if (std::find(kept.begin(), kept.end(), collection_ptr) != kept.end()) continue;
		delete collection_ptr;
		freed++;
	}
	module_ptr->clearDataCollections();
	delete module_ptr;
	return freed;
}
 
void pf_Rmp_Module::setRecipient(unsigned long long id)
{
	m_Recipient = id;
};

unsigned long long pf_Rmp_Module::getRecipient()
{
	return m_Recipient;
};

void pf_Rmp_Module::setId(unsigned long long id)
{
	m_Id = id;
};

unsigned long long pf_Rmp_Module::getId()
{
	return m_Id;
};

bool pf_Rmp_Module::genAssociatedBlocksSubprobs()
{
	m_AssociatedBlocksSubprobs.clear();
	for (
		auto associatedSubprobsBlocks_it = m_AssociatedSubprobsBlocks.begin();
		associatedSubprobsBlocks_it != m_AssociatedSubprobsBlocks.end();
		associatedSubprobsBlocks_it++
		)
	{
		bool foundSubprob = false;
		for (
			auto m_AssociatedSubprobs_it = m_AssociatedSubprobs.begin();
			m_AssociatedSubprobs_it != m_AssociatedSubprobs.end();
			m_AssociatedSubprobs_it++
			)
		{
			if (m_AssociatedSubprobs_it->second == associatedSubprobsBlocks_it->first)
			{
				m_AssociatedBlocksSubprobs.insert
				(
					std::make_pair
					(
						associatedSubprobsBlocks_it->second,     // Block number
						std::make_pair
						(
							m_AssociatedSubprobs_it->first,      // Subprob ID
							associatedSubprobsBlocks_it->first   // Subprob Service ID
						)
					)
				);
				foundSubprob = true;
				break;
			}
		}
		if (!foundSubprob)
		{
			PF_RETURN_ERROR_CONTEXT(
				false,
				pf_ErrorCategory::Data,
				pf_ErrorCodes::MappingFailed,
				PF_ERROR_CONTEXT()
					.detail("subproblem_service_id", associatedSubprobsBlocks_it->first)
					.detail("associated_service_count", m_AssociatedSubprobs.size())
					.detail("associated_block_count", m_AssociatedSubprobsBlocks.size()),
				"An RMP block association references a subproblem service that has no associated subproblem module.");
		}
	}

	return true;
}

void pf_Rmp_Module::setResultsDest(unsigned long long resultsDest)
{
	m_ResultsDest = resultsDest;
}

unsigned long long pf_Rmp_Module::getResultsDest()
{
	return m_ResultsDest;
}

void pf_Rmp_Module::setReducedCostsWriter(pfMessenger::REDUCED_COSTSDataWriter_var* reducedCostsDataWriter_ptr)
{
	m_ReducedCosts_DataWriter = *reducedCostsDataWriter_ptr;
}

pfMessenger::REDUCED_COSTSDataWriter_var pf_Rmp_Module::getReducedCostsWriter()
{
	return m_ReducedCosts_DataWriter;
}

// THE REPAIR BEFORE THE SUBMISSION (pf_Rmp_Module.h): the writer a pair repair re-created, for every later holder.
namespace
{
struct pfRecreatedWriter
{
	std::mutex lock;
	pfMessenger::REDUCED_COSTSDataWriter_var writer;
	unsigned long count = 0UL;
};
pfRecreatedWriter& pfRecreatedWriterRef()
{
	static pfRecreatedWriter* held = new pfRecreatedWriter();   // never freed: the DDS teardown owns the writer
	return *held;
}
}  // namespace

unsigned long pf_Rmp_Module::noteRecreatedReducedCostsWriter(pfMessenger::REDUCED_COSTSDataWriter_ptr fresh)
{
	pfRecreatedWriter& held = pfRecreatedWriterRef();
	const std::lock_guard<std::mutex> guard(held.lock);
	held.writer = pfMessenger::REDUCED_COSTSDataWriter::_duplicate(fresh);
	return ++held.count;
}

unsigned long pf_Rmp_Module::recreatedReducedCostsWriter(pfMessenger::REDUCED_COSTSDataWriter_var& out)
{
	pfRecreatedWriter& held = pfRecreatedWriterRef();
	const std::lock_guard<std::mutex> guard(held.lock);
	if (held.count > 0UL) out = pfMessenger::REDUCED_COSTSDataWriter::_duplicate(held.writer.in());
	return held.count;
}

void pf_Rmp_Module::setIterCount(unsigned int iterCount)
{
	m_IterCount = iterCount;
};

unsigned int pf_Rmp_Module::getIterCount()
{
	return m_IterCount;
};

void pf_Rmp_Module::setMaxIterCount(unsigned int maxIterCount)
{
	m_MaxIterCount = maxIterCount;
};

unsigned int pf_Rmp_Module::getMaxIterCount()
{
	return m_MaxIterCount;
};

bool pf_Rmp_Module::admitPricingRound()
{
	if (m_IterCount <= m_MaxIterCount) return true;
	m_PricingCeilingReached = true;
	return false;
}

bool pf_Rmp_Module::pricingCeilingReached() const
{
	return m_PricingCeilingReached;
}

std::string pf_Rmp_Module::pricingCeilingDetail() const
{
	return "ceiling=" + std::to_string(m_MaxIterCount) + "; iteration=" + std::to_string(m_IterCount);
}

void pf_Rmp_Module::snapshotAssociatedSubprobsBlocks()
{
	std::lock_guard<std::mutex> guard(m_AssociatedSnapshotMutex);
	m_AssociatedSubprobsBlocksSnapshot = m_AssociatedSubprobsBlocks;
}

std::unordered_map <unsigned long long, int>
pf_Rmp_Module::getAssociatedSubprobsBlocksSnapshot() const
{
	std::lock_guard<std::mutex> guard(m_AssociatedSnapshotMutex);
	return m_AssociatedSubprobsBlocksSnapshot;
}

void pf_Rmp_Module::setIsSubprob(bool isSubprob)
{
	m_IsSubprob = isSubprob;
};

bool pf_Rmp_Module::getIsSubprob()
{
	return m_IsSubprob;
};

void pf_Rmp_Module::setVersion(string version)
{
	m_Version = version;
};

string pf_Rmp_Module::getVersion()
{
	return m_Version;
};

void pf_Rmp_Module::setProcessed(bool processed)
{
	m_IsProcessed = processed;
}

bool pf_Rmp_Module::getProcessed()
{
	return m_IsProcessed;
}

void pf_Rmp_Module::setCommands(pf_Commands commands)
{
	m_Commands = commands;
};

pf_Commands pf_Rmp_Module::getCommands()
{
	return m_Commands;
};

void pf_Rmp_Module::setRmpSourceCode(string rmpSourceCode)
{
	m_RmpSourceCode = rmpSourceCode;
};

string pf_Rmp_Module::getRmpSourceCode()
{
	return m_RmpSourceCode;
};

void pf_Rmp_Module::setRmpSourceCodeFile(string rmpSourceCodeFile)
{
	m_RmpSourceCodeFile = rmpSourceCodeFile;
};

string pf_Rmp_Module::getRmpSourceCodeFile()
{
	return m_RmpSourceCodeFile;
};

void pf_Rmp_Module::setSubprobSourceCode(string subprob)
{
	m_SubprobSourceCode = subprob;
};

string pf_Rmp_Module::getSubprobSourceCode()
{
	return m_SubprobSourceCode;
};

int pf_Rmp_Module::addAttribute(string attrName, string attrValue)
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

int pf_Rmp_Module::retrieveAttribute(string attrName, string& attrValue)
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

int pf_Rmp_Module::removeAttribute(string attrName)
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

void pf_Rmp_Module::setAttributes(vector<pair<string, string>> attributes)
{
	m_Attributes.clear(); 
	m_Attributes = attributes;
}

vector<pair<string, string>> pf_Rmp_Module::getAttributes()
{
	return m_Attributes;
}

void pf_Rmp_Module::clearAttributes()
{
	m_Attributes.clear();
}

int pf_Rmp_Module::addDataCollection(pf_DataCollection_Module* dataCollection_ptr)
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

int pf_Rmp_Module::retrieveDataCollection(unsigned long long id, pf_DataCollection_Module*& retrievedDataCollection_ptr)
{
	for (auto it = m_DataCollections.begin(); it != m_DataCollections.end(); it++)
	{
		if ((*it)->getId() == id)
		{
			retrievedDataCollection_ptr = *it;
			return pfRet_ns::DATA_OK;
		}
	}
	return pfRet_ns::DATA_NOT_FOUND;
}

int pf_Rmp_Module::removeDataCollection(unsigned long long id, bool deleteDataCollection)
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

void pf_Rmp_Module::setDataCollections(vector<pf_DataCollection_Module*> dataCollections)
{
	m_DataCollections = dataCollections;
}

vector <pf_DataCollection_Module*> pf_Rmp_Module::getDataCollections()
{
	return m_DataCollections;
}

void pf_Rmp_Module::clearDataCollections()
{
	m_DataCollections.clear();
}

int pf_Rmp_Module::addAssociatedSubprobService
(
	unsigned long long subprobId, 
	unsigned long long serviceId
)
{
	for (auto it = m_AssociatedSubprobs.begin(); it != m_AssociatedSubprobs.end(); it++)
	{
		if ((*it).second == serviceId)
		{
			return pfRet_ns::SUBPROB_EXISTS;
		}
	}
	m_AssociatedSubprobs.push_back({ subprobId, serviceId });
	return pfRet_ns::SUBPROB_OK;
}

vector<unsigned long long>  pf_Rmp_Module::retrieveAssociatedSubprobServices(unsigned long long subprobId)
{
	vector<unsigned long long> result;
	result.clear();
	for (auto it = m_AssociatedSubprobs.begin(); it != m_AssociatedSubprobs.end(); it++)
	{
		if ((*it).first == subprobId)
		{
			result.push_back((*it).second);
		}
	}
	return result;
}

int pf_Rmp_Module::removeAssociatedSubprobService(unsigned long long subprobId)
{
	for (auto it = m_AssociatedSubprobs.begin(); it != m_AssociatedSubprobs.end(); it++)
	{
		if ((*it).first == subprobId)
		{
			m_AssociatedSubprobs.erase(it);
			return pfRet_ns::SUBPROB_OK;
		}
	}
	return pfRet_ns::SUBPROB_NOT_FOUND;
}

void pf_Rmp_Module::setAssociatedSubprobServices(vector<pair<unsigned long long, unsigned long long>> subprobs)
{
	m_AssociatedSubprobs.clear();
	m_AssociatedSubprobs = subprobs;
}

vector<pair<unsigned long long, unsigned long long>> pf_Rmp_Module::getAssociatedSubprobServices()
{
	return m_AssociatedSubprobs;
}

void pf_Rmp_Module::clearAssociatedSubprobServices()
{
	m_AssociatedSubprobs.clear();
}

int pf_Rmp_Module::addAssociatedSubprobFile(pf_Rmp_Module::assocSubprobFile file)
{
	/*
	for (auto it = m_AssocSubprobFiles.begin(); it != m_AssocSubprobFiles.end(); it++)
	{
		if ((*it).subprobId == file.subprobId)
		{
			return pfRet_ns::SUBPROB_EXISTS;
		}
	}
	*/
	m_AssocSubprobFiles.push_back(file);
	return pfRet_ns::SUBPROB_OK;
}

// TBD: These aren't right any more since there can be multiple assocSubprobFile's per subprobId.
vector<pf_Rmp_Module::assocSubprobFile> pf_Rmp_Module::retrieveAssociatedSubprobFile(unsigned long long subprobId)
{
	vector<pf_Rmp_Module::assocSubprobFile> result;
	result.clear();
	for (auto it = m_AssocSubprobFiles.begin(); it != m_AssocSubprobFiles.end(); it++)
	{
		if ((*it).subprobId == subprobId)
		{
			result.push_back((*it));
		}
	}
	return result;
}

int pf_Rmp_Module::removeAssociatedSubprobFile(unsigned long long subprobId)
{
	for (auto it = m_AssocSubprobFiles.begin(); it != m_AssocSubprobFiles.end(); it++)
	{
		if ((*it).subprobId == subprobId)
		{
			m_AssocSubprobFiles.erase(it);
			return pfRet_ns::SUBPROB_OK;
		}
	}
	return pfRet_ns::SUBPROB_NOT_FOUND;
}

void pf_Rmp_Module::setAssociatedSubprobFiles(vector<pf_Rmp_Module::assocSubprobFile> files)
{
	m_AssocSubprobFiles.clear();
	m_AssocSubprobFiles = files;
}

vector<pf_Rmp_Module::assocSubprobFile> pf_Rmp_Module::getAssociatedSubprobFiles()
{
	return m_AssocSubprobFiles;
}

void pf_Rmp_Module::clearAssociatedSubprobFiles()
{
	m_AssocSubprobFiles.clear();
}

int pf_Rmp_Module::addAssociatedRmpService(unsigned long long rmpServiceId)
{
	for (auto it = m_AssociatedRmpServices.begin(); it != m_AssociatedRmpServices.end(); it++)
	{
		if (*it == rmpServiceId)
		{
			return pfRet_ns::RMP_EXISTS;
		}
	}
	m_AssociatedRmpServices.push_back(rmpServiceId);
	return pfRet_ns::RMP_OK;
}

int pf_Rmp_Module::retrieveAssociatedRmpService(unsigned long long rmpServiceId_in, unsigned long long& rmpServiceId_out)
{
	for (auto it = m_AssociatedRmpServices.begin(); it != m_AssociatedRmpServices.end(); it++)
	{
		if (*it == rmpServiceId_in)
		{
			rmpServiceId_out = *it;
			return pfRet_ns::RMP_OK;
		}
	}
	return pfRet_ns::RMP_NOT_FOUND;
}

int pf_Rmp_Module::removeAssociatedRmpService(unsigned long long rmpServiceId)
{
	for (auto it = m_AssociatedRmpServices.begin(); it != m_AssociatedRmpServices.end(); it++)
	{
		if (*it == rmpServiceId)
		{
			m_AssociatedRmpServices.erase(it);
			return pfRet_ns::RMP_OK;
		}
	}
	return pfRet_ns::RMP_NOT_FOUND;
}

void pf_Rmp_Module::setAssociatedRmpServices(vector<unsigned long long> rmpServiceIds)
{
	m_AssociatedRmpServices.clear();
	m_AssociatedRmpServices = rmpServiceIds;
}

vector<unsigned long long> pf_Rmp_Module::getAssociatedRmpServices()
{
	return m_AssociatedRmpServices;
}

void pf_Rmp_Module::clearAssociatedRmpServices()
{
	m_AssociatedRmpServices.clear();
}

void pf_Rmp_Module::getSubscrAvailTimeout(long& sec, unsigned long& nsec)
{
	sec = m_SubscriberAvailable_Timeout.sec;
	nsec = m_SubscriberAvailable_Timeout.nanosec;
}

void pf_Rmp_Module::getSampleAckTimeout(long& sec, unsigned long& nsec)
{
	sec = m_SamplesAcknowleged_Timeout.sec;
	nsec = m_SamplesAcknowleged_Timeout.nanosec;
}

int pf_Rmp_Module::publish(pfMessenger::RMP_MODULEDataWriter_var* dataWriter_ptr)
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
		pfMessenger::RMP_MODULE aMessage;
		aMessage.recipient                 = m_Recipient;
		aMessage.id                        = m_Id;
		aMessage.version                   = m_Version.c_str();
		aMessage.isProcessed               = m_IsProcessed;
		aMessage.rmpSourceCode.fileContent = m_RmpSourceCode.c_str();
		aMessage.rmpSourceCode.fileName = m_RmpSourceCodeFile.c_str();

		// Add the data from m_DataCollections
		unsigned int dataCollectionSize    = m_DataCollections.size();
		unsigned int dataCollectionIndex   = 0;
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

		// Add the subproblem data files from m_AssocSubprobFiles
		unsigned int subprobFilesSize = m_AssocSubprobFiles.size();
		unsigned int subprobFilesIndex = 0;
		aMessage.subprobFiles_seq.length(subprobFilesSize);
		while (subprobFilesIndex != subprobFilesSize)
		{
			aMessage.subprobFiles_seq[subprobFilesIndex].subprobId =
				m_AssocSubprobFiles[subprobFilesIndex].subprobId;
			aMessage.subprobFiles_seq[subprobFilesIndex].fileContent =
				m_AssocSubprobFiles[subprobFilesIndex].fileContent.c_str();
			aMessage.subprobFiles_seq[subprobFilesIndex].fileName =
				m_AssocSubprobFiles[subprobFilesIndex].fileName.c_str();
			subprobFilesIndex++;
		}

		// Add the attributes from m_Attributes
		unsigned int attrSize  = m_Attributes.size();
		unsigned int attrIndex = 0;
		aMessage.rmpAttributes.nodeAttribute_seq.length(attrSize);
		while (attrIndex != attrSize)
		{
			aMessage.rmpAttributes.nodeAttribute_seq[attrIndex].attrName =
				(m_Attributes[attrIndex].first).c_str();
			aMessage.rmpAttributes.nodeAttribute_seq[attrIndex].attrValue =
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

		// Add the pf_Subprob_Module IDs from m_AssociatedSubprobs
		unsigned int subprobSize  = m_AssociatedSubprobs.size();
		unsigned int subprobIndex = 0;
		aMessage.assocSubprob_seq.length(subprobSize);
		while (subprobIndex != subprobSize)
		{
			aMessage.assocSubprob_seq[subprobIndex].assocSubprobId = m_AssociatedSubprobs[subprobIndex].first;
			aMessage.assocSubprob_seq[subprobIndex].assocSubprobServiceId = m_AssociatedSubprobs[subprobIndex].second;
			subprobIndex++;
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
		/*
		// Wait for samples to be acknowledged
		// TBD: Remove:
		std::cout << "ABOUT TO WAIT IN pf_Rmp_Module::publish()\n";
		if ((*dataWriter_ptr)->wait_for_acknowledgments(m_SamplesAcknowleged_Timeout) != DDS::RETCODE_OK)
		{
			ACE_ERROR_RETURN((LM_ERROR,
				ACE_TEXT("ERROR: %N:%l: pf_Rmp_Module::publish() -")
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
