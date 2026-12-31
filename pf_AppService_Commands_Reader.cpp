//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_AppService_Commands_Reader.h"

#include "pf_Error.h"
pf_AppService_Commands_Reader::pf_AppService_Commands_Reader()
{

}

pf_AppService_Commands_Reader::~pf_AppService_Commands_Reader()
{

}

int pf_AppService_Commands_Reader::setReader
(
	pf_Participant* participant_ptr,
	pf_FilteredTopic* topic_ptr,
	pf_Subscriber* subscriber_ptr,
	DDS::DataReaderQos drQos
)
{
	try
	{
#if Debug_Output >= 1
		std::cout << "\npf_AppService_Commands_Reader::setReader()\n";
#endif

		m_Participant_ptr = participant_ptr;
		m_Topic_ptr = topic_ptr;
		m_Subscriber_ptr = subscriber_ptr;
		m_DrQos = drQos;

		m_Listener = new pf_AppService_Commands_Listener;

#if Debug_Output >= 1
		std::cout << "\npf_AppService_Commands_Reader::setReader()\n";
		std::cout << "About to call DDS::DataReaderListener_var listener(m_Listener);\n";
#endif

		DDS::DataReaderListener_var listener(m_Listener);

#if Debug_Output >= 1
		std::cout << "\npf_AppService_Commands_Reader::setReader()\n";
		std::cout << "About to call m_DataReader = m_Subscriber_ptr->getSubscriber()->create_datareader\n";
#endif

		m_DataReader = m_Subscriber_ptr->getSubscriber()->create_datareader
		(
			m_Topic_ptr->getContentFilteredTopic(),
			drQos,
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

#if Debug_Output >= 1
		std::cout << "\npf_AppService_Commands_Reader::setReader()\n";
		std::cout << "About to call m_Reader = pfMessenger::PF_COMMANDSDataReader::_narrow(m_DataReader);\n";
#endif

		m_Reader =
			pfMessenger::PF_COMMANDSDataReader::_narrow(m_DataReader);

		if (!m_Reader)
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
}

pfMessenger::PF_COMMANDSDataReader_var pf_AppService_Commands_Reader::getReader()
{
	return m_Reader;
}

void pf_AppService_Commands_Reader::setUtilize(std::shared_ptr<pf_Utilize> utilize_ptr)
{
	m_Listener->setUtil(std::move(utilize_ptr));
}

void pf_AppService_Commands_Reader::setUtilizeGate(pf_SyncGate* gate_ptr)
{
	m_Listener->setUtilizeGate(gate_ptr);
}

std::shared_ptr<pf_Utilize> pf_AppService_Commands_Reader::getUtilize()
{
	return m_Listener->getUtil();
}



