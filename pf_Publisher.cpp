//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_Publisher.h"

#include "pf_Error.h"
pf_Publisher::pf_Publisher()
{

}

pf_Publisher::~pf_Publisher()
{

}

int pf_Publisher::setPublisher(pf_Participant* participant_ptr)
{
	m_Participant_ptr = participant_ptr;
	m_Publisher_var = m_Participant_ptr->getDdsParticipant_var()->create_publisher
	(
		PUBLISHER_QOS_DEFAULT,
		0,
		OpenDDS::DCPS::DEFAULT_STATUS_MASK
	);

	if (!m_Publisher_var)
	{
		PF_RETURN_ERROR_NATIVE(
			1,
			pf_ErrorCategory::Transport,
			pf_ErrorCodes::TransportEntityCreationFailed,
			"operation=create_publisher",
			"Transport publisher creation failed.");
	}
	return 0;
}

DDS::Publisher_var pf_Publisher::getPublisher()
{
	return m_Publisher_var;
}

