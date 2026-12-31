//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_RmpService_Rmp_Reader.h"

#include "pf_Error.h"
pf_RmpService_Rmp_Reader::pf_RmpService_Rmp_Reader()
{

}

pf_RmpService_Rmp_Reader::~pf_RmpService_Rmp_Reader()
{

}

DDS::DataReaderListener_var pf_RmpService_Rmp_Reader::setReader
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
		// TBD: Handle persistence of the pointer to the listener

		DDS::DataReaderListener_var pfListener = new pf_RmpService_Rmp_Listener(constructsCourier_ptr);

		m_DataReader = m_Subscriber_ptr->getSubscriber()->create_datareader
		(
			m_Topic_ptr->getContentFilteredTopic(),
			m_DrQos,
			pfListener,
			OpenDDS::DCPS::DEFAULT_STATUS_MASK
		);

		if (!m_DataReader)
		{
			PF_LOG_ERROR_NATIVE(
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportEntityCreationFailed,
				"operation=create_datareader",
				"Transport reader creation failed.");
			return DDS::DataReaderListener::_nil();
		}

		m_Reader = pfMessenger::RMP_MODULEDataReader::_narrow(m_DataReader);

		if (!m_Reader)
		{
			PF_LOG_ERROR_NATIVE(
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportTypeMismatch,
				"operation=_narrow",
				"Transport entity did not match the expected message type.");
			return DDS::DataReaderListener::_nil();
		}
		return pfListener;
	}
	catch (const CORBA::Exception&)
	{
		PF_LOG_ERROR(
			pf_ErrorCategory::Transport,
			pf_ErrorCodes::TransportExternalException,
			"Transport middleware raised an exception while creating a reader.");
		return DDS::DataReaderListener::_nil();
	}
}

pfMessenger::RMP_MODULEDataReader_var pf_RmpService_Rmp_Reader::getReader()
{
	return m_Reader;
}

int pf_RmpService_Rmp_Reader::setSubprobWriter(
	pf_Participant* /*participant_ptr*/,
	pf_Topic* topic_ptr,
	pf_Publisher* publisher_ptr,
	DDS::DataWriterQos dwQos)
{
	try
	{
		//m_Participant_ptr = participant_ptr;
		//m_Topic_ptr = topic_ptr;
		//m_Publisher_ptr = publisher_ptr;
		//m_DwQos = dwQos;

		m_DataWriter = publisher_ptr->getPublisher()->create_datawriter(
			topic_ptr->getTopic(),
			dwQos,
			0,
			OpenDDS::DCPS::DEFAULT_STATUS_MASK);

		if (!m_DataWriter)
		{
			PF_RETURN_ERROR_NATIVE(
				1,
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportEntityCreationFailed,
				"operation=create_datawriter",
				"Transport writer creation failed.");
		}

		m_DataWriter_Subprob =
			pfMessenger::SUBPROB_MODULEDataWriter::_narrow(m_DataWriter);

		if (!m_DataWriter_Subprob)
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

