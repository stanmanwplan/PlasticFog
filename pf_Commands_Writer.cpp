#include <sstream>
//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_Commands_Writer.h"

#include "pf_Error.h"
pf_Commands_Writer::pf_Commands_Writer()
{

}

pf_Commands_Writer::~pf_Commands_Writer()
{

}

int pf_Commands_Writer::setWriter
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

#if Debug_Output >= 1 
		std::cout << "\npf_Commands_Writer::setWriter()\n";
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "m_Participant_ptr->getDdsParticipant_var()->get_domain_id() = " << m_Participant_ptr->getDdsParticipant_var()->get_domain_id() << "\n";
		    std::cout << pf_record.str();
		}
		CORBA::String_var theTopicName = m_Topic_ptr->getTopic()->get_name();
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "m_Topic_ptr->getTopic()->get_name() = " << theTopicName.in() << "\n";
		    std::cout << pf_record.str();
		}
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "m_DwQos.reliability.kind = " << m_DwQos.reliability.kind << "\n";
		    std::cout << pf_record.str();
		}
#endif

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
		
		string theTypeName = "pfMessenger::PF_COMMANDS";
#if Debug_Output >= 1
		CORBA::String_var theDebugTypeName = m_Topic_ptr->getTopic()->get_type_name();
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "m_Topic_ptr->getTopic()->get_type_name() = " << theDebugTypeName.in() << "\n";
		    std::cout << pf_record.str();
		}
#endif
		CORBA::String_var theTopicTypeName = m_Topic_ptr->getTopic()->get_type_name();
		if (theTopicTypeName.in() == theTypeName)
		{
			m_DataWriter_Commands =
				pfMessenger::PF_COMMANDSDataWriter::_narrow(m_DataWriter);

			if (!m_DataWriter_Commands)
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

pfMessenger::PF_COMMANDSDataWriter_var* pf_Commands_Writer::getWriter()
{
	return &m_DataWriter_Commands;
}


