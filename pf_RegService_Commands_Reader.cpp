//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_RegService_Commands_Reader.h"

#include "pf_Error.h"
pf_RegService_Commands_Reader::pf_RegService_Commands_Reader()
{

}

pf_RegService_Commands_Reader::~pf_RegService_Commands_Reader()
{

}

int pf_RegService_Commands_Reader::setReader
(
	pf_Participant* participant_ptr,
	pf_FilteredTopic* topic_ptr,
	pf_Subscriber* subscriber_ptr,
	pf_UtilizeReplyQueue* replyQueue_ptr,
	DDS::DataReaderQos drQos
)
{
	try
	{
#if Debug_Output >= 1
		std::cout << "\npf_RegService_Commands_Reader::setReader()\n";
#endif
		m_Participant_ptr = participant_ptr;
		m_Topic_ptr = topic_ptr;
		m_Subscriber_ptr = subscriber_ptr;
		m_ReplyQueue_ptr = replyQueue_ptr;
		m_DrQos = drQos;

		pf_RegService_Commands_Listener* pf_RegService_Commands_Listener_ptr = new pf_RegService_Commands_Listener;
		pf_RegService_Commands_Listener_ptr->set_ReplyQueue(m_ReplyQueue_ptr);

#if Debug_Output >= 1
		std::cout << "\npf_AppService_Commands_Reader::setReader()\n";
		std::cout << "About to call DDS::DataReaderListener_var listener(pf_RegService_Commands_Listener_ptr);\n";
#endif

		DDS::DataReaderListener_var listener(pf_RegService_Commands_Listener_ptr);

		// A REGISTER SERVES ITS OWN DATABASE OR NONE. The listener's repository deletes the file an earlier
		// instance left and creates a new one; where that failed, the file by that name holds the rows of services
		// that may be gone, and no reader is created to serve them: the service does not start.
		if (!pf_RegService_Commands_Listener_ptr->repositoryReady())
		{
			PF_RETURN_ERROR_NATIVE(
				1,
				pf_ErrorCategory::Persistence,
				pf_ErrorCodes::PersistenceOpenFailed,
				"operation=repository_ready",
				"The Register has no new database of its own (an old one could not be deleted, or the new one could not be created); it does not start.");
		}

#if Debug_Output >= 1
		std::cout << "\npf_AppService_Commands_Reader::setReader()\n";
		std::cout << "About to call DDS::DataReaderListener_var listener(pf_RegService_Commands_Listener_ptr);\n";
#endif

		m_DataReader = m_Subscriber_ptr->getSubscriber()->create_datareader
		(
			m_Topic_ptr->getContentFilteredTopic(),
			m_DrQos,
			listener,
			OpenDDS::DCPS::DEFAULT_STATUS_MASK
		);

		if (!m_DataReader)
		{
			PF_RETURN_ERROR_NATIVE(
				1,
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportEntityCreationFailed,
				"operation=create_datareader",
				"Transport reader creation failed.");
		}
		m_pfCommands_DataReader =
			pfMessenger::PF_COMMANDSDataReader::_narrow(m_DataReader);

		if (!m_pfCommands_DataReader)
		{
			PF_RETURN_ERROR_NATIVE(
				1,
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportTypeMismatch,
				"operation=_narrow",
				"Transport entity did not match the expected message type.");
		}
		return 0;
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
}

pfMessenger::PF_COMMANDSDataReader_var pf_RegService_Commands_Reader::getReader()
{
	return m_pfCommands_DataReader;
}

