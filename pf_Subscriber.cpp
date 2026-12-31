#include <sstream>
//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_Subscriber.h"

#include "pf_Error.h"
pf_Subscriber::pf_Subscriber()
{

}

pf_Subscriber::~pf_Subscriber()
{

}

int pf_Subscriber::setSubscriber(pf_Participant* participant_ptr)
{
	m_Participant_ptr = participant_ptr;
	m_Subscriber_var = m_Participant_ptr->getDdsParticipant_var()->create_subscriber
	(
		SUBSCRIBER_QOS_DEFAULT,
		0,
		OpenDDS::DCPS::DEFAULT_STATUS_MASK
	);

#if Debug_Output >= 1
	std::cout << "\npf_Subscriber::setSubscriber()\n";
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "m_Participant_ptr->getDdsParticipant_var()->get_domain_id() = " << m_Participant_ptr->getDdsParticipant_var()->get_domain_id() << "\n";
	    std::cout << pf_record.str();
	}
	{
		// get_participant() hands its caller a reference.
		// Held, and so released: a leaked participant reference (one per
		// subscriber at Debug_Output 1) would keep the participant from being
		// freed after its teardown.
		DDS::DomainParticipant_var subscriberParticipant = m_Subscriber_var->get_participant();
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "m_Subscriber_var->get_participant()->get_domain_id() = " << subscriberParticipant->get_domain_id() << "\n";
		    std::cout << pf_record.str();
		}
	}
#endif

	if (!m_Subscriber_var)
	{
		PF_RETURN_ERROR_NATIVE(
			1,
			pf_ErrorCategory::Transport,
			pf_ErrorCodes::TransportEntityCreationFailed,
			"operation=create_subscriber",
			"Transport subscriber creation failed.");
	}
	return 0;
}

DDS::Subscriber_var pf_Subscriber::getSubscriber()
{
	return m_Subscriber_var;
}
