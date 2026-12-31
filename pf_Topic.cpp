#include <sstream>
//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_Topic.h"

#include "pf_Error.h"
pf_Topic::pf_Topic()
{

}

pf_Topic::~pf_Topic()
{

}

int pf_Topic::setTopic
(
	pf_Participant* participant_ptr,
	pfTopicType topicType
)
{

#if Debug_Output >= 1
	std::cout << "\npf_Topic::setTopic\n";
#endif

	m_Participant_ptr = participant_ptr;

	if (topicType == OVERALL_PROBLEM)
	{

#if Debug_Output >= 1
		std::cout << "topicType == OVERALL_PROBLEM\n";
#endif

		m_Ts_OverallProblem = new pfMessenger::OVERALL_PROBLEMTypeSupportImpl;
		if (m_Ts_OverallProblem->register_type(m_Participant_ptr->getDdsParticipant_var(), "") != DDS::RETCODE_OK)
		{
			PF_RETURN_ERROR_NATIVE(
				1,
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportTypeRegistrationFailed,
				"operation=register_type",
				"Transport message type registration failed.");
		}
		CORBA::String_var typeName = m_Ts_OverallProblem->get_type_name();

#if Debug_Output >= 1
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "typeName == " << typeName << "\n";
		    std::cout << pf_record.str();
		}
#endif

		m_Topic_var = m_Participant_ptr->getDdsParticipant_var()->create_topic
		(
			"OVERALL_PROBLEM",
			typeName,
			TOPIC_QOS_DEFAULT,
			0,
			OpenDDS::DCPS::DEFAULT_STATUS_MASK
		);
		if (!m_Topic_var)
		{
			PF_RETURN_ERROR_NATIVE(
				1,
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportEntityCreationFailed,
				"operation=create_topic",
				"Transport topic creation failed.");
		}
		return 0;
	}
	else if (topicType == SUBPROB_SOLUTION)
	{

#if Debug_Output >= 1
		std::cout << "topicType == SUBPROB_SOLUTION\n";
#endif

		m_Ts_SubprobSolution = new pfMessenger::SUBPROB_SOLUTIONTypeSupportImpl;
		if (m_Ts_SubprobSolution->register_type(m_Participant_ptr->getDdsParticipant_var(), "") != DDS::RETCODE_OK)
		{
			PF_RETURN_ERROR_NATIVE(
				1,
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportTypeRegistrationFailed,
				"operation=register_type",
				"Transport message type registration failed.");
		}
		CORBA::String_var typeName = m_Ts_SubprobSolution->get_type_name();

#if Debug_Output >= 1
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "typeName == " << typeName << "\n";
		    std::cout << pf_record.str();
		}
#endif

		m_Topic_var = m_Participant_ptr->getDdsParticipant_var()->create_topic
		(
			"SUBPROB_SOLUTION",
			typeName,
			TOPIC_QOS_DEFAULT,
			0,
			OpenDDS::DCPS::DEFAULT_STATUS_MASK
		);
		if (!m_Topic_var)
		{
			PF_RETURN_ERROR_NATIVE(
				1,
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportEntityCreationFailed,
				"operation=create_topic",
				"Transport topic creation failed.");
		}
		return 0;
	}
	else if (topicType == DATA_MODULE)
	{

#if Debug_Output >= 1
		std::cout << "topicType == DATA_MODULE\n";
#endif

		m_Ts_DataModule = new pfMessenger::DATA_MODULETypeSupportImpl;
		if (m_Ts_DataModule->register_type(m_Participant_ptr->getDdsParticipant_var(), "") != DDS::RETCODE_OK)
		{
			PF_RETURN_ERROR_NATIVE(
				1,
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportTypeRegistrationFailed,
				"operation=register_type",
				"Transport message type registration failed.");
		}
		CORBA::String_var typeName = m_Ts_DataModule->get_type_name();

#if Debug_Output >= 1
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "typeName == " << typeName << "\n";
		    std::cout << pf_record.str();
		}
#endif

		m_Topic_var = m_Participant_ptr->getDdsParticipant_var()->create_topic
		(
			"DATA_MODULE",
			typeName,
			TOPIC_QOS_DEFAULT,
			0,
			OpenDDS::DCPS::DEFAULT_STATUS_MASK
		);
		if (!m_Topic_var)
		{
			PF_RETURN_ERROR_NATIVE(
				1,
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportEntityCreationFailed,
				"operation=create_topic",
				"Transport topic creation failed.");
		}
		return 0;
	}
	else if (topicType == OVERALL_RESULTS)
	{

#if Debug_Output >= 1
	std::cout << "topicType == OVERALL_RESULTS\n";
#endif

		m_Ts_OverallResults = new pfMessenger::OVERALL_RESULTSTypeSupportImpl;
		if (m_Ts_OverallResults->register_type(m_Participant_ptr->getDdsParticipant_var(), "") != DDS::RETCODE_OK)
		{
			PF_RETURN_ERROR_NATIVE(
				1,
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportTypeRegistrationFailed,
				"operation=register_type",
				"Transport message type registration failed.");
		}
		CORBA::String_var typeName = m_Ts_OverallResults->get_type_name();

#if Debug_Output >= 1
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "typeName == " << typeName << "\n";
		    std::cout << pf_record.str();
		}
#endif

		m_Topic_var = m_Participant_ptr->getDdsParticipant_var()->create_topic
		(
			"OVERALL_RESULTS",
			typeName,
			TOPIC_QOS_DEFAULT,
			0,
			OpenDDS::DCPS::DEFAULT_STATUS_MASK
		);
		if (!m_Topic_var)
		{
			PF_RETURN_ERROR_NATIVE(
				1,
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportEntityCreationFailed,
				"operation=create_topic",
				"Transport topic creation failed.");
		}
		return 0;
	}
	else if (topicType == PF_COMMANDS)
	{

#if Debug_Output >= 1
	std::cout << "topicType == PF_COMMANDS\n";
#endif

		m_Ts_Commands = new pfMessenger::PF_COMMANDSTypeSupportImpl;
		if (m_Ts_Commands->register_type(m_Participant_ptr->getDdsParticipant_var(), "") != DDS::RETCODE_OK)
		{
			PF_RETURN_ERROR_NATIVE(
				1,
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportTypeRegistrationFailed,
				"operation=register_type",
				"Transport message type registration failed.");
		}
		CORBA::String_var typeName = m_Ts_Commands->get_type_name();

#if Debug_Output >= 1
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "typeName == " << typeName << "\n";
		    std::cout << pf_record.str();
		}
#endif

		m_Topic_var = m_Participant_ptr->getDdsParticipant_var()->create_topic
		(
			"PF_COMMANDS",
			typeName,
			TOPIC_QOS_DEFAULT,
			0,
			OpenDDS::DCPS::DEFAULT_STATUS_MASK
		);
		if (!m_Topic_var)
		{
			PF_RETURN_ERROR_NATIVE(
				1,
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportEntityCreationFailed,
				"operation=create_topic",
				"Transport topic creation failed.");
		}
		return 0;
	}
	else if (topicType == PF_SERVICE)
	{

#if Debug_Output >= 1
	std::cout << "topicType == PF_SERVICE\n";
#endif

		m_Ts_Services = new pfMessenger::PF_SERVICETypeSupportImpl;
		if (m_Ts_Services->register_type(m_Participant_ptr->getDdsParticipant_var(), "") != DDS::RETCODE_OK)
		{
			PF_RETURN_ERROR_NATIVE(
				1,
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportTypeRegistrationFailed,
				"operation=register_type",
				"Transport message type registration failed.");
		}
		CORBA::String_var typeName = m_Ts_Services->get_type_name();

#if Debug_Output >= 1
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "typeName == " << typeName << "\n";
		    std::cout << pf_record.str();
		}
#endif

		m_Topic_var = m_Participant_ptr->getDdsParticipant_var()->create_topic
		(
			"PF_SERVICE",
			typeName,
			TOPIC_QOS_DEFAULT,
			0,
			OpenDDS::DCPS::DEFAULT_STATUS_MASK
		);
		if (!m_Topic_var)
		{
			PF_RETURN_ERROR_NATIVE(
				1,
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportEntityCreationFailed,
				"operation=create_topic",
				"Transport topic creation failed.");
		}
		return 0;
	}
	else if (topicType == REDUCED_COSTS)
	{

#if Debug_Output >= 1
	std::cout << "topicType == REDUCED_COSTS\n";
#endif

		m_Ts_ReducedCosts = new pfMessenger::REDUCED_COSTSTypeSupportImpl;
		if (m_Ts_ReducedCosts->register_type(m_Participant_ptr->getDdsParticipant_var(), "") != DDS::RETCODE_OK)
		{
			PF_RETURN_ERROR_NATIVE(
				1,
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportTypeRegistrationFailed,
				"operation=register_type",
				"Transport message type registration failed.");
		}
		CORBA::String_var typeName = m_Ts_ReducedCosts->get_type_name();

#if Debug_Output >= 1
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "typeName == " << typeName << "\n";
		    std::cout << pf_record.str();
		}
#endif

		m_Topic_var = m_Participant_ptr->getDdsParticipant_var()->create_topic
		(
			"REDUCED_COSTS",
			typeName,
			TOPIC_QOS_DEFAULT,
			0,
			OpenDDS::DCPS::DEFAULT_STATUS_MASK
		);
		if (!m_Topic_var)
		{
			PF_RETURN_ERROR_NATIVE(
				1,
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportEntityCreationFailed,
				"operation=create_topic",
				"Transport topic creation failed.");
		}
		return 0;
	}
	// The resource-directed pair. Registered and created exactly as
	// REDUCED_COSTS above -- same type-support call, same error categories,
	// same default topic QoS -- because the entity setup genuinely is the
	// same and a second discipline here would be a second thing to get wrong.
	else if (topicType == RESOURCE_ALLOCATION)
	{
		m_Ts_ResourceAllocation = new pfMessenger::RESOURCE_ALLOCATIONTypeSupportImpl;
		if (m_Ts_ResourceAllocation->register_type(m_Participant_ptr->getDdsParticipant_var(), "") != DDS::RETCODE_OK)
		{
			PF_RETURN_ERROR_NATIVE(
				1,
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportTypeRegistrationFailed,
				"operation=register_type",
				"Transport message type registration failed.");
		}
		CORBA::String_var typeName = m_Ts_ResourceAllocation->get_type_name();

		m_Topic_var = m_Participant_ptr->getDdsParticipant_var()->create_topic
		(
			"RESOURCE_ALLOCATION",
			typeName,
			TOPIC_QOS_DEFAULT,
			0,
			OpenDDS::DCPS::DEFAULT_STATUS_MASK
		);
		if (!m_Topic_var)
		{
			PF_RETURN_ERROR_NATIVE(
				1,
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportEntityCreationFailed,
				"operation=create_topic",
				"Transport topic creation failed.");
		}
		return 0;
	}
	else if (topicType == RESOURCE_RESPONSE)
	{
		m_Ts_ResourceResponse = new pfMessenger::RESOURCE_RESPONSETypeSupportImpl;
		if (m_Ts_ResourceResponse->register_type(m_Participant_ptr->getDdsParticipant_var(), "") != DDS::RETCODE_OK)
		{
			PF_RETURN_ERROR_NATIVE(
				1,
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportTypeRegistrationFailed,
				"operation=register_type",
				"Transport message type registration failed.");
		}
		CORBA::String_var typeName = m_Ts_ResourceResponse->get_type_name();

		m_Topic_var = m_Participant_ptr->getDdsParticipant_var()->create_topic
		(
			"RESOURCE_RESPONSE",
			typeName,
			TOPIC_QOS_DEFAULT,
			0,
			OpenDDS::DCPS::DEFAULT_STATUS_MASK
		);
		if (!m_Topic_var)
		{
			PF_RETURN_ERROR_NATIVE(
				1,
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportEntityCreationFailed,
				"operation=create_topic",
				"Transport topic creation failed.");
		}
		return 0;
	}
	else if (topicType == RMP_MODULE)

	{

#if Debug_Output >= 1
	std::cout << "topicType == RMP_MODULE\n";
#endif

		m_Ts_RmpModule = new pfMessenger::RMP_MODULETypeSupportImpl;
		if (m_Ts_RmpModule->register_type(m_Participant_ptr->getDdsParticipant_var(), "") != DDS::RETCODE_OK)
		{
			PF_RETURN_ERROR_NATIVE(
				1,
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportTypeRegistrationFailed,
				"operation=register_type",
				"Transport message type registration failed.");
		}
		CORBA::String_var typeName = m_Ts_RmpModule->get_type_name();

#if Debug_Output >= 1
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "typeName == " << typeName << "\n";
		    std::cout << pf_record.str();
		}
#endif

		m_Topic_var = m_Participant_ptr->getDdsParticipant_var()->create_topic
		(
			"RMP_MODULE",
			typeName,
			TOPIC_QOS_DEFAULT,
			0,
			OpenDDS::DCPS::DEFAULT_STATUS_MASK
		);
		if (!m_Topic_var)
		{
			PF_RETURN_ERROR_NATIVE(
				1,
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportEntityCreationFailed,
				"operation=create_topic",
				"Transport topic creation failed.");
		}
		return 0;
	}
	else if (topicType == SUBPROB_MODULE)
	{

#if Debug_Output >= 1
	std::cout << "topicType == SUBPROB_MODULE\n";
#endif

		m_Ts_SubprobModule = new pfMessenger::SUBPROB_MODULETypeSupportImpl;
		if (m_Ts_SubprobModule->register_type(m_Participant_ptr->getDdsParticipant_var(), "") != DDS::RETCODE_OK)
		{
			PF_RETURN_ERROR_NATIVE(
				1,
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportTypeRegistrationFailed,
				"operation=register_type",
				"Transport message type registration failed.");
		}
		CORBA::String_var typeName = m_Ts_SubprobModule->get_type_name();

#if Debug_Output >= 1
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "typeName == " << typeName << "\n";
		    std::cout << pf_record.str();
		}
#endif

		m_Topic_var = m_Participant_ptr->getDdsParticipant_var()->create_topic
		(
			"SUBPROB_MODULE",
			typeName,
			TOPIC_QOS_DEFAULT,
			0,
			OpenDDS::DCPS::DEFAULT_STATUS_MASK
		);
		if (!m_Topic_var)
		{
			PF_RETURN_ERROR_NATIVE(
				1,
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportEntityCreationFailed,
				"operation=create_topic",
				"Transport topic creation failed.");
		}
		return 0;
	}
	else
	{
		PF_RETURN_ERROR(
			1,
			pf_ErrorCategory::Transport,
			pf_ErrorCodes::TransportUnsupportedType,
			"Transport topic type is not recognized by the framework.");
	}
	return 1;
}

DDS::Topic_var pf_Topic::getTopic()
{
	return m_Topic_var;
}