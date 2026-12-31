//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_Service.h"

#include "pf_Error.h"
#include <sstream>
#include <thread>
#include <chrono>
pf_Service::pf_Service()
{
};

pf_Service::pf_Service(int argc, ACE_TCHAR* argv[])
{
	m_Argc = argc;
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "\nIn pf_Service::pf_Service. argc = " << argc << "************* \n\n";
	    std::cout << pf_record.str();
	}

	m_Argv = argv;
};

pf_Service::~pf_Service()
{
	if (m_DdsInitialized)
	{
		// Clean-up!
		m_Participant->delete_contained_entities();
		m_Dpf->delete_participant(m_Participant);
		TheServiceParticipant->shutdown();
	}
};

void pf_Service::setId(unsigned long long id)
{
	m_Id = id;
};

unsigned long long pf_Service::getId()
{
	return m_Id;
};

void pf_Service::setType(string type)
{
	m_Type = type;
};

string pf_Service::getType()
{
	return m_Type;
};

void pf_Service::setAvailability(bool available)
{
	m_Available = available;
}

bool pf_Service::getAvailability()
{
	return m_Available;
}

void pf_Service::addServiceOption(string option, string value)
{
	serviceOption newServiceOption;
	newServiceOption.option = option;
	newServiceOption.value = value;
	m_ServiceOptions.push_back(newServiceOption);
};

void pf_Service::clearServiceOptions()
{
	m_ServiceOptions.clear();
};

void pf_Service::setName(string name)
{
	m_Name = name;
}

string pf_Service::getName()
{
	return m_Name;
}

void pf_Service::setHost(string host)
{
	m_Host = host;
}

string pf_Service::getHost()
{
	return m_Host;
}

void pf_Service::setEndpoint(string endpoint)
{
	m_Endpoint = endpoint;
}

string pf_Service::getEndpoint()
{
	return m_Endpoint;
}

vector<pair<string, string>> pf_Service::getServiceOptions()
{
	vector<pair<string, string>> serviceOptions;
	serviceOptions.reserve(m_ServiceOptions.size());
	for (const serviceOption& option : m_ServiceOptions)
	{
		serviceOptions.push_back(make_pair(option.option, option.value));
	}
	return serviceOptions;
}

int pf_Service::publish(pfMessenger::PF_SERVICEDataWriter_var* dataWriter_ptr)
{
	try
	{
#if Debug_Output >= 1
		std::cout << "In pf_Service::publish\n";
		std::cout << "Block until subscriber is available\n";
		// get_topic() hands its caller a reference; held,
		// and so released.
		DDS::Topic_var publishTopic = (*dataWriter_ptr)->get_topic();
		CORBA::String_var theTopicName = publishTopic->get_name();
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "(*dataWriter_ptr)->get_topic()->get_name() = " << theTopicName.in() << "\n";
		    std::cout << pf_record.str();
		}
#endif
//*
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

#if Debug_Output >= 1
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "m_Matches.current_count = " << m_Matches.current_count << "\n";
			    std::cout << pf_record.str();
			}
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "m_Matches.current_count_change = " << m_Matches.current_count_change << "\n";
			    std::cout << pf_record.str();
			}
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "m_Matches.last_subscription_handle = " << m_Matches.last_subscription_handle << "\n";
			    std::cout << pf_record.str();
			}
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "m_Matches.total_count = " << m_Matches.total_count << "\n";
			    std::cout << pf_record.str();
			}
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "m_Matches.total_count_change = " << m_Matches.total_count_change << "\n";
			    std::cout << pf_record.str();
			}
#endif
			break;

			std::this_thread::sleep_for(std::chrono::microseconds(0));

		}

#if Debug_Output >= 1
		std::cout << "Finished blocking\n";
#endif

		m_Ws->detach_condition(m_Condition);
//*/
		// Publish the message
		pfMessenger::PF_SERVICE  aMessage;
		aMessage.id = m_Id;
#if Debug_Output >= 1
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "Publishing aMessage.id = " << aMessage.id << "\n";
		    std::cout << pf_record.str();
		}
#endif
		aMessage.type = m_Type.c_str();
#if Debug_Output >= 1
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "aMessage.type = " << aMessage.type << "\n";
		    std::cout << pf_record.str();
		}
#endif
		aMessage.serviceOption_seq.length(m_ServiceOptions.size());
		for (unsigned int i = 0; i < m_ServiceOptions.size(); i++)
		{
			aMessage.serviceOption_seq[i].option =
				m_ServiceOptions.at(i).option.c_str();
			aMessage.serviceOption_seq[i].value =
				m_ServiceOptions.at(i).value.c_str();
		}

		for (unsigned int i = 0; i < 1; ++i)
		{
			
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
		}

/*
		// Wait for samples to be acknowledged
		DDS::Duration_t m_SamplesAcknowleged_Timeout = { 30, 0 };
		if ((*dataWriter_ptr)->wait_for_acknowledgments(m_SamplesAcknowleged_Timeout) != DDS::RETCODE_OK)
		{
			ACE_ERROR_RETURN((LM_ERROR,
				ACE_TEXT("ERROR: %N:%l: pf_Service::publish() -")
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

int pf_Service::subscribe(pfMessenger::PF_SERVICEDataReader_var* dataReader_ptr)
{
#if Debug_Output >= 1
	std::cout << "pf_OverallProblem::subscribe, about to call set_enabled_statuses()\n";
#endif
	// Block until Publisher completes
	DDS::StatusCondition_var condition = (*dataReader_ptr)->get_statuscondition();
	condition->set_enabled_statuses(DDS::SUBSCRIPTION_MATCHED_STATUS);

	DDS::WaitSet_var ws = new DDS::WaitSet;
	ws->attach_condition(condition);

#if Debug_Output >= 1
	std::cout << "pf_OverallProblem::subscribe, about to enter while loop, checking for matched publishers\n";
#endif

	while (true)
	{
		DDS::SubscriptionMatchedStatus matches;
		if ((*dataReader_ptr)->get_subscription_matched_status(matches) != DDS::RETCODE_OK) 
		{
			PF_RETURN_ERROR_NATIVE(
				1,
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportDiscoveryFailed,
				"operation=get_subscription_matched_status",
				"Transport subscription-match status query failed.");
		}

		if (matches.current_count == 0 && matches.total_count > 0)
		{
			break;
		}

		DDS::ConditionSeq conditions;
		DDS::Duration_t timeout = { 10, 0 };
		if (ws->wait(conditions, timeout) != DDS::RETCODE_OK) {
			PF_RETURN_ERROR_NATIVE(
				1,
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportTimeout,
				"operation=wait",
				"Transport wait operation failed or timed out.");
		}

		std::this_thread::sleep_for(std::chrono::microseconds(0));

	}

	return 0;
};