//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_OpService_OverallProblem_Reader.h"

#include "pf_Error.h"
pf_OpService_OverallProblem_Reader::pf_OpService_OverallProblem_Reader()
{

}

pf_OpService_OverallProblem_Reader::~pf_OpService_OverallProblem_Reader()
{

}

int pf_OpService_OverallProblem_Reader::setReader
(
	pf_Participant* participant_ptr,
	pf_FilteredTopic* topic_ptr,
	pf_Subscriber* subscriber_ptr,
	pf_Rmp_Writer* rmpWriter_ptr,
	pf_Subprob_Writer* subprobWriter_ptr,
	DDS::DataReaderQos drQos
)
{
	try
	{
		m_Participant_ptr = participant_ptr;
		m_Topic_ptr = topic_ptr;
		m_Subscriber_ptr = subscriber_ptr;
		m_DrQos = drQos;

		DDS::DataReaderListener_var listener = new pf_OpService_OverallProblem_Listener(rmpWriter_ptr, subprobWriter_ptr);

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

		m_Reader = pfMessenger::OVERALL_PROBLEMDataReader::_narrow(m_DataReader);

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

pfMessenger::OVERALL_PROBLEMDataReader_var pf_OpService_OverallProblem_Reader::getReader()
{
	return m_Reader;
}

