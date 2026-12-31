#include <sstream>
//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_Constructs_Courier.h"

pf_Constructs_Courier::pf_Constructs_Courier()
{

}

pf_Constructs_Courier::~pf_Constructs_Courier()
{

}

void pf_Constructs_Courier::setDomain(pf_Domain* domain_ptr)
{
	m_Domain_ptr = domain_ptr;
#if Debug_Output >= 1
	std::cout << "\npf_Constructs_Courier::setDomain()\n";
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "m_Domain_ptr = " << m_Domain_ptr << "\n";
	    std::cout << pf_record.str();
	}
#endif
}

pf_Domain* pf_Constructs_Courier::getDomain()
{
#if Debug_Output >= 1
	std::cout << "\npf_Constructs_Courier::getDomain()\n";
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "m_Domain_ptr = " << m_Domain_ptr << "\n";
	    std::cout << pf_record.str();
	}
#endif
	return m_Domain_ptr;
}

void pf_Constructs_Courier::setParticipant(pf_Participant* participant_ptr)
{
	m_Participant_ptr = participant_ptr;
#if Debug_Output >= 1
	std::cout << "\npf_Constructs_Courier::setParticipant()\n";
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "m_Participant_ptr = " << m_Participant_ptr << "\n";
	    std::cout << pf_record.str();
	}
#endif
}

pf_Participant* pf_Constructs_Courier::getParticipant()
{
#if Debug_Output >= 1
	std::cout << "\npf_Constructs_Courier::getParticipant()\n";
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "m_Participant_ptr = " << m_Participant_ptr << "\n";
	    std::cout << pf_record.str();
	}
#endif
	return m_Participant_ptr;
}

void pf_Constructs_Courier::setPublisher(pf_Publisher* publisher_ptr)
{
	m_Publisher_ptr = publisher_ptr;
#if Debug_Output >= 1
	std::cout << "\npf_Constructs_Courier::setPublisher()\n";
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "m_Publisher_ptr = " << m_Publisher_ptr << "\n";
	    std::cout << pf_record.str();
	}
#endif
}

pf_Publisher* pf_Constructs_Courier::getPublisher()
{
#if Debug_Output >= 1
	std::cout << "\npf_Constructs_Courier::getPublisher()\n";
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "m_Publisher_ptr = " << m_Publisher_ptr << "\n";
	    std::cout << pf_record.str();
	}
#endif
	return m_Publisher_ptr;
}

void pf_Constructs_Courier::setSubscriber(pf_Subscriber* subscriber_ptr)
{
	m_Subscriber_ptr = subscriber_ptr;
#if Debug_Output >= 1
	std::cout << "\npf_Constructs_Courier::setSubscriber()\n";
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "m_Subscriber_ptr = " << m_Subscriber_ptr << "\n";
	    std::cout << pf_record.str();
	}
#endif
}

pf_Subscriber* pf_Constructs_Courier::getSubscriber()
{
#if Debug_Output >= 1
	std::cout << "\npf_Constructs_Courier::getSubscriber()\n";
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "m_Subscriber_ptr = " << m_Subscriber_ptr << "\n";
	    std::cout << pf_record.str();
	}
#endif
	return m_Subscriber_ptr;
}

void pf_Constructs_Courier::setUtilizeReducedCosts(std::shared_ptr<pf_Utilize_ReducedCosts> utilizeReducedCosts_ptr)
{
#if Debug_Output >= 1
	std::cout << "\npf_Constructs_Courier::setUtilizeReducedCosts()\n";
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "m_UtilizeReducedCosts = " << utilizeReducedCosts_ptr.get() << "\n";
	    std::cout << pf_record.str();
	}
#endif
	m_UtilizeReducedCosts.store(std::move(utilizeReducedCosts_ptr));
}

std::shared_ptr<pf_Utilize_ReducedCosts> pf_Constructs_Courier::getUtilizeReducedCosts()
{
	return m_UtilizeReducedCosts.load();
}

void pf_Constructs_Courier::setUtilizeRmp(pf_Utilize_Rmp* utilizeRmp_ptr)
{
	m_UtilizeRmp_ptr = utilizeRmp_ptr;
}

pf_Utilize_Rmp* pf_Constructs_Courier::getUtilizeRmp()
{
	return m_UtilizeRmp_ptr;
}

void pf_Constructs_Courier::setUtilizeSubprob(pf_Utilize_Subprob* utilizeSubprob_ptr)
{
	m_UtilizeSubprob_ptr = utilizeSubprob_ptr;
}

pf_Utilize_Subprob* pf_Constructs_Courier::getUtilizeSubprob()
{
	return m_UtilizeSubprob_ptr;
}

void pf_Constructs_Courier::setSubprobEventQueue(pf_SubprobEventQueue* subprobEventQueue_ptr)
{
	m_SubprobEventQueue_ptr = subprobEventQueue_ptr;
}

pf_SubprobEventQueue* pf_Constructs_Courier::getSubprobEventQueue()
{
	return m_SubprobEventQueue_ptr;
}

void pf_Constructs_Courier::setRmpSolverManager(pf_RmpService_Solver_Manager* rmpSolverManager_ptr)
{
	m_RmpSolverManager_ptr = rmpSolverManager_ptr;
}

pf_RmpService_Solver_Manager* pf_Constructs_Courier::getRmpSolverManager()
{
	return m_RmpSolverManager_ptr;
}

void pf_Constructs_Courier::setSubprobSolverManager(pf_SubprobService_Solver_Manager* solverManager_ptr)
{
	m_SolverManager_ptr = solverManager_ptr;
}

pf_SubprobService_Solver_Manager* pf_Constructs_Courier::getSubprobSolverManager()
{
	return m_SolverManager_ptr;
}

void pf_Constructs_Courier::setReducedCostsWriter(pf_ReducedCosts_Writer* reducedCostsWriter_ptr)
{
	m_ReducedCostsWriter_ptr = reducedCostsWriter_ptr;
#if Debug_Output >= 1
	std::cout << "\npf_Constructs_Courier::setReducedCostsWriter()\n";
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "m_ReducedCostsWriter_ptr = " << m_ReducedCostsWriter_ptr << "\n";
	    std::cout << pf_record.str();
	}
#endif
}

pf_ReducedCosts_Writer* pf_Constructs_Courier::getReducedCostsWriter()
{
#if Debug_Output >= 1
	std::cout << "\npf_Constructs_Courier::getReducedCostsWriter()\n";
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "m_ReducedCostsWriter_ptr = " << m_ReducedCostsWriter_ptr << "\n";
	    std::cout << pf_record.str();
	}
#endif
	return m_ReducedCostsWriter_ptr;
}

void pf_Constructs_Courier::setSubprobSolutionWriter(pf_SubprobSolution_Writer* subprobSolutionWriter_ptr)
{
	m_SubprobSolutionWriter_ptr = subprobSolutionWriter_ptr;
#if Debug_Output >= 1
	std::cout << "\npf_Constructs_Courier::setSubprobSolutionWriter()\n";
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "m_SubprobSolutionWriter_ptr = " << m_SubprobSolutionWriter_ptr << "\n";
	    std::cout << pf_record.str();
	}
#endif
}

pf_SubprobSolution_Writer* pf_Constructs_Courier::getSubprobSolutionWriter()
{
#if Debug_Output >= 1
	std::cout << "\npf_Constructs_Courier::getSubprobSolutionWriter()\n";
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "m_SubprobSolutionWriter_ptr = " << m_SubprobSolutionWriter_ptr << "\n";
	    std::cout << pf_record.str();
	}
#endif
	return m_SubprobSolutionWriter_ptr;
}

void pf_Constructs_Courier::setTopicsByType(vector<pair<pf_Topic::pfTopicType, pf_Topic*>>* topicsByType_ptr)
{
	m_TopicsByType_ptr = topicsByType_ptr;
#if Debug_Output >= 1
	std::cout << "\npf_Constructs_Courier::setTopicsByType()\n";
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "m_TopicsByType_ptr = " << m_TopicsByType_ptr << "\n";
	    std::cout << pf_record.str();
	}
	std::cout << "Topics By Type:\n";
	for (
		auto topicsByType_it = m_TopicsByType_ptr->begin();
		topicsByType_it != m_TopicsByType_ptr->end();
		topicsByType_it++
		)
	{
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "Topic Type: " << topicsByType_it->first << "\n";
		    std::cout << pf_record.str();
		}
		CORBA::String_var theTopicName = topicsByType_it->second->getTopic()->get_name();
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "Topic Name: " << theTopicName.in() << "\n";
		    std::cout << pf_record.str();
		}
	}
#endif
}

vector<pair<pf_Topic::pfTopicType, pf_Topic*>>* pf_Constructs_Courier::getTopicsByType()
{
#if Debug_Output >= 1
	std::cout << "\npf_Constructs_Courier::getTopicsByType()\n";
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "m_TopicsByType_ptr = " << m_TopicsByType_ptr << "\n";
	    std::cout << pf_record.str();
	}
	std::cout << "Topics By Type:\n";
	for (
		auto topicsByType_it = m_TopicsByType_ptr->begin();
		topicsByType_it != m_TopicsByType_ptr->end();
		topicsByType_it++
		)
	{
		std::ostringstream line;
		line << "Topic Type: " << topicsByType_it->first << "\n";
		cout << line.str();
		CORBA::String_var theTopicName = topicsByType_it->second->getTopic()->get_name();
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "Topic Name: " << theTopicName.in() << "\n";
		    std::cout << pf_record.str();
		}
	}
#endif
	return m_TopicsByType_ptr;
}

void pf_Constructs_Courier::clearTopicsByType()
{
	m_TopicsByType_ptr->clear();

#if Debug_Output >= 1
	std::cout << "\npf_Constructs_Courier::clearTopicsByType()\n";
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "m_TopicsByType_ptr = " << m_TopicsByType_ptr << "\n";
	    std::cout << pf_record.str();
	}
	std::cout << "Topics By Type:\n";
	for (
		auto topicsByType_it = m_TopicsByType_ptr->begin();
		topicsByType_it != m_TopicsByType_ptr->end();
		topicsByType_it++
		)
	{
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "Topic Type: " << topicsByType_it->first << "\n";
		    std::cout << pf_record.str();
		}
		CORBA::String_var theTopicName = topicsByType_it->second->getTopic()->get_name();
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "Topic Name: " << theTopicName.in() << "\n";
		    std::cout << pf_record.str();
		}
	}
#endif
}

int pf_Constructs_Courier::addTopicByType(pair<pf_Topic::pfTopicType, pf_Topic*> topicByType)
{
	for (
		auto topicsByType_it = m_TopicsByType_ptr->begin();
		topicsByType_it != m_TopicsByType_ptr->end();
		topicsByType_it++
		)
	{
		if (topicsByType_it->first == topicByType.first)
		{
			// An existing topic already uses the specified type
			return 1;
		}
	}
	// We are good to add topicByType
	m_TopicsByType_ptr->push_back(topicByType);

#if Debug_Output >= 1
	std::cout << "\npf_Constructs_Courier::addTopicByType()\n";
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "m_TopicsByType_ptr = " << m_TopicsByType_ptr << "\n";
	    std::cout << pf_record.str();
	}
	std::cout << "Topics By Type:\n";
	for (
		auto topicsByType_it = m_TopicsByType_ptr->begin();
		topicsByType_it != m_TopicsByType_ptr->end();
		topicsByType_it++
		)
	{
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "Topic Type: " << topicsByType_it->first << "\n";
		    std::cout << pf_record.str();
		}
		CORBA::String_var theTopicName = topicsByType_it->second->getTopic()->get_name();
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "Topic Name: " << theTopicName.in() << "\n";
		    std::cout << pf_record.str();
		}
	}
#endif

	return 0;
}

int pf_Constructs_Courier::removeTopicByType(pf_Topic::pfTopicType topicType, bool deletePfTopic)
{
	for (
		auto topicsByType_it = m_TopicsByType_ptr->begin();
		topicsByType_it != m_TopicsByType_ptr->end();
		topicsByType_it++
		)
	{
		if (topicsByType_it->first == topicType)
		{
			// A topic of the specified type is found.
			if (deletePfTopic)
			{
				delete (topicsByType_it->second); // Delete the pf_Topic*
			}
			m_TopicsByType_ptr->erase(topicsByType_it); // Erase the entry in m_TopicsByType_ptr 
			

#if Debug_Output >= 1
			std::cout << "\npf_Constructs_Courier::removeTopicByType()\n";
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "m_TopicsByType_ptr = " << m_TopicsByType_ptr << "\n";
			    std::cout << pf_record.str();
			}
			std::cout << "Topics By Type:\n";
			for (
				auto topicsByType_it = m_TopicsByType_ptr->begin();
				topicsByType_it != m_TopicsByType_ptr->end();
				topicsByType_it++
				)
			{
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "Topic Type: " << topicsByType_it->first << "\n";
				    std::cout << pf_record.str();
				}
				CORBA::String_var theTopicName = topicsByType_it->second->getTopic()->get_name();
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "Topic Name: " << theTopicName.in() << "\n";
				    std::cout << pf_record.str();
				}
			}
#endif

			return 0;
		}
	}
	// Not found
	return 1;
}

int pf_Constructs_Courier::findTopicByType(pair<pf_Topic::pfTopicType, pf_Topic*>& topicByType)
{

#if Debug_Output >= 1
	std::cout << "\npf_Constructs_Courier::findTopicByType()\n";
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "m_TopicsByType_ptr = " << m_TopicsByType_ptr << "\n";
	    std::cout << pf_record.str();
	}
	std::cout << "Topics By Type:\n";
	for (
		auto topicsByType_it = m_TopicsByType_ptr->begin();
		topicsByType_it != m_TopicsByType_ptr->end();
		topicsByType_it++
		)
	{
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "Topic Type: " << topicsByType_it->first << "\n";
		    std::cout << pf_record.str();
		}
		CORBA::String_var theTopicName = topicsByType_it->second->getTopic()->get_name();
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "Topic Name: " << theTopicName.in() << "\n";
		    std::cout << pf_record.str();
		}
	}
#endif

	for (
		auto topicsByType_it = m_TopicsByType_ptr->begin();
		topicsByType_it != m_TopicsByType_ptr->end();
		topicsByType_it++
		)
	{
		if (topicsByType_it->first == topicByType.first)
		{
			// The topicType is found. Return it.
			topicByType = *topicsByType_it;

#if Debug_Output >= 1
			std::cout << "\npf_Constructs_Courier::findTopicByType()\n";
			std::cout << "Topic was found:";
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "Topic Type: " << topicsByType_it->first << "\n";
			    std::cout << pf_record.str();
			}
			CORBA::String_var theTopicName = topicsByType_it->second->getTopic()->get_name();
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "Topic Name: " << theTopicName.in() << "\n";
			    std::cout << pf_record.str();
			}
#endif
			return 0;
		}
	}
	// The topicType is not found
	return 1;
}

void pf_Constructs_Courier::setWriterQosStructsByType(vector<pair<pfQos_ns::qosType, DDS::DataWriterQos*>>* qosStructsByType_ptr)
{
	m_QosWritersByType_ptr = qosStructsByType_ptr;
}

vector<pair<pfQos_ns::qosType, DDS::DataWriterQos*>>* pf_Constructs_Courier::getWriterQosStructsByType()
{
	return m_QosWritersByType_ptr;
}

void pf_Constructs_Courier::clearWriterQosStructsByType()
{
	m_QosWritersByType_ptr->clear();
}

int pf_Constructs_Courier::addWriterQosStructByType(pair<pfQos_ns::qosType, DDS::DataWriterQos*> writerQosStructByType)
{
	for (
		auto qosByType_it = m_QosWritersByType_ptr->begin();
		qosByType_it != m_QosWritersByType_ptr->end();
		qosByType_it++
		)
	{
		if (qosByType_it->first == writerQosStructByType.first)
		{
			// An existing entry in m_QosWritersByType_ptr already uses the specified type
			return 1;
		}
	}
	// We are good to add
	m_QosWritersByType_ptr->push_back(writerQosStructByType);
	return 0;
}

int pf_Constructs_Courier::removeWriterQosStructByType(pfQos_ns::qosType qosType, bool deleteQosStruct)
{
	for (
		auto qosByType_it = m_QosWritersByType_ptr->begin();
		qosByType_it != m_QosWritersByType_ptr->end();
		qosByType_it++
		)
	{
		if (qosByType_it->first == qosType)
		{
			// A QoS struct of the specified type is found.
			if (deleteQosStruct)
			{
				delete (qosByType_it->second); // Delete the DDS::DataWriterQos*
			}
			m_QosWritersByType_ptr->erase(qosByType_it); // Erase the entry 
			return 0;
		}
	}
	// Not found
	return 1;
}

int pf_Constructs_Courier::findWriterQosStructByType(pair<pfQos_ns::qosType, DDS::DataWriterQos*>& writerQosStructByType)
{
	for (
		auto qosByType_it = m_QosWritersByType_ptr->begin();
		qosByType_it != m_QosWritersByType_ptr->end();
		qosByType_it++
		)
	{
		if (qosByType_it->first == writerQosStructByType.first)
		{
			// The entry is found. Return it.
			writerQosStructByType = *qosByType_it;
			return 0;
		}
	}
	// The entry is not found
	return 1;
}

void pf_Constructs_Courier::setReaderQosStructsByType(vector<pair<pfQos_ns::qosType, DDS::DataReaderQos*>>* qosStructsByType_ptr)
{
	m_QosReadersByType_ptr = qosStructsByType_ptr;
}

vector<pair<pfQos_ns::qosType, DDS::DataReaderQos*>>* pf_Constructs_Courier::getReaderQosStructsByType()
{
	return m_QosReadersByType_ptr;
}

void pf_Constructs_Courier::clearReaderQosStructsByType()
{
	m_QosReadersByType_ptr->clear();
}

int pf_Constructs_Courier::addReaderQosStructByType(pair<pfQos_ns::qosType, DDS::DataReaderQos*> readerQosStructByType)
{
	for (
		auto qosByType_it = m_QosReadersByType_ptr->begin();
		qosByType_it != m_QosReadersByType_ptr->end();
		qosByType_it++
		)
	{
		if (qosByType_it->first == readerQosStructByType.first)
		{
			// An existing entry in m_QosReadersByType_ptr already uses the specified type
			return 1;
		}
	}
	// We are good to add
	m_QosReadersByType_ptr->push_back(readerQosStructByType);
	return 0;
}

int pf_Constructs_Courier::removeReaderQosStructByType(pfQos_ns::qosType qosType, bool deleteQosStruct)
{
	for (
		auto qosByType_it = m_QosReadersByType_ptr->begin();
		qosByType_it != m_QosReadersByType_ptr->end();
		qosByType_it++
		)
	{
		if (qosByType_it->first == qosType)
		{
			// A QoS struct of the specified type is found.
			if (deleteQosStruct)
			{
				delete (qosByType_it->second); // Delete the DDS::DataWriterQos*
			}
			m_QosReadersByType_ptr->erase(qosByType_it); // Erase the entry 
			return 0;
		}
	}
	// Not found
	return 1;
}

int pf_Constructs_Courier::findReaderQosStructByType(pair<pfQos_ns::qosType, DDS::DataReaderQos*>& readerQosStructByType)
{
	for (
		auto qosByType_it = m_QosReadersByType_ptr->begin();
		qosByType_it != m_QosReadersByType_ptr->end();
		qosByType_it++
		)
	{
		if (qosByType_it->first == readerQosStructByType.first)
		{
			// The entry is found. Return it.
			readerQosStructByType = *qosByType_it;
			return 0;
		}
	}
	// The entry is not found
	return 1;
}
