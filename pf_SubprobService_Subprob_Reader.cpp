//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_SubprobService_Subprob_Reader.h"

#include "pf_Error.h"
pf_SubprobService_Subprob_Reader::pf_SubprobService_Subprob_Reader()
{

}

pf_SubprobService_Subprob_Reader::~pf_SubprobService_Subprob_Reader()
{

}

int pf_SubprobService_Subprob_Reader::setReader
(
	pf_FilteredTopic* topic_ptr,
	DDS::DataReaderQos drQos,
	pf_Constructs_Courier* constructsCourier_ptr
)
{
	try
	{
		m_Participant_ptr = constructsCourier_ptr->getParticipant();
		m_Topic_ptr = topic_ptr;
		m_Subscriber_ptr = constructsCourier_ptr->getSubscriber();
		m_DrQos = drQos;
		
		m_Listener = new pf_SubprobService_Subprob_Listener(constructsCourier_ptr);

		m_DataReader = m_Subscriber_ptr->getSubscriber()->create_datareader
		(
			m_Topic_ptr->getContentFilteredTopic(),
			drQos,
			m_Listener,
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

		m_Reader = pfMessenger::SUBPROB_MODULEDataReader::_narrow(m_DataReader);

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

pfMessenger::SUBPROB_MODULEDataReader_var pf_SubprobService_Subprob_Reader::getReader()
{
	return m_Reader;
}

