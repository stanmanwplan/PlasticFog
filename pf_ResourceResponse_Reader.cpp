//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_ResourceResponse_Reader.h"

#include "pf_Error.h"

pf_ResourceResponse_Reader::pf_ResourceResponse_Reader()
{
}

pf_ResourceResponse_Reader::~pf_ResourceResponse_Reader()
{
	// The listener's creation reference is this wrapper's
	// (create_datareader() took its own). Released, not deleted: the DataReader
	// holds the other until the participant's teardown deletes it, and
	// whichever lets go last frees the listener. No DDS entity is touched.
	if (m_Listener_ptr != nullptr) m_Listener_ptr->_remove_ref();
}

int pf_ResourceResponse_Reader::setReader
(
	pf_Participant* participant_ptr,
	pf_FilteredTopic* topic_ptr,
	pf_Subscriber* subscriber_ptr,
	pf_ResourceResponse_Listener::Sink sink,
	unsigned long long rmpServiceId,
	DDS::DataReaderQos drQos
)
{
	try
	{
		m_Participant_ptr = participant_ptr;
		m_Topic_ptr = topic_ptr;
		m_Subscriber_ptr = subscriber_ptr;
		m_DrQos = drQos;

		m_Listener_ptr = new pf_ResourceResponse_Listener();
		m_Listener_ptr->setSink(sink);
		m_Listener_ptr->setRmpServiceId(rmpServiceId);

		m_DataReader = m_Subscriber_ptr->getSubscriber()->create_datareader
		(
			m_Topic_ptr->getContentFilteredTopic(),
			drQos,
			m_Listener_ptr,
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

		m_Reader = pfMessenger::RESOURCE_RESPONSEDataReader::_narrow(m_DataReader);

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

pfMessenger::RESOURCE_RESPONSEDataReader_var pf_ResourceResponse_Reader::getReader()
{
	return m_Reader;
}

pf_ResourceResponse_Listener* pf_ResourceResponse_Reader::listener()
{
	return m_Listener_ptr;
}
