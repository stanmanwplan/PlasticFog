//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_OverallProblem_Writer.h"

#include "pf_Error.h"
pf_OverallProblem_Writer::pf_OverallProblem_Writer()
{

}

pf_OverallProblem_Writer::~pf_OverallProblem_Writer()
{

}

int pf_OverallProblem_Writer::setWriter
(
	pf_Participant* participant_ptr,
	pf_Topic* topic_ptr,
	pf_Publisher* publisher_ptr,
	DDS::DataWriterQos dwQos
)
{
	try
	{
		m_Participant_ptr = participant_ptr;
		m_Topic_ptr = topic_ptr;
		m_Publisher_ptr = publisher_ptr;
		m_DwQos = dwQos;

		m_DataWriter = m_Publisher_ptr->getPublisher()->create_datawriter
		(
			m_Topic_ptr->getTopic(),
			m_DwQos,
			0,
			OpenDDS::DCPS::DEFAULT_STATUS_MASK
		);

		if (!m_DataWriter)
		{
			PF_RETURN_ERROR_NATIVE(
				1,
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportEntityCreationFailed,
				"operation=create_datawriter",
				"Transport writer creation failed.");
		}

		string theTypeName = "pfMessenger::OVERALL_PROBLEM";
		CORBA::String_var theTopicTypeName = m_Topic_ptr->getTopic()->get_type_name();
		if (theTopicTypeName.in() == theTypeName)
		{
			m_DataWriter_OverallProblem =
				pfMessenger::OVERALL_PROBLEMDataWriter::_narrow(m_DataWriter);

			if (!m_DataWriter_OverallProblem)
			{
				PF_RETURN_ERROR_NATIVE(
					1,
					pf_ErrorCategory::Transport,
					pf_ErrorCodes::TransportTypeMismatch,
					"operation=_narrow",
					"Transport entity did not match the expected message type.");
			}
		}
		else
		{
			PF_RETURN_ERROR(
				1,
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportUnsupportedType,
				"Transport writer was configured with an unsupported message type.");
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

/*
DDS::DataWriter_var* pf_DataWriter::getDataWriter()
{
	return &m_DataWriter;
}
*/

pfMessenger::OVERALL_PROBLEMDataWriter_var* pf_OverallProblem_Writer::getWriter()
{
	return &m_DataWriter_OverallProblem;
}

