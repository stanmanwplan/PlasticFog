#include <sstream>
//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_ReducedCosts_Reader.h"

#include "pf_Error.h"
pf_ReducedCosts_Reader::pf_ReducedCosts_Reader()
{

}

pf_ReducedCosts_Reader::~pf_ReducedCosts_Reader()
{
	// The listener's creation reference is this wrapper's
	// (create_datareader() took its own). Released, not deleted: the DataReader
	// holds the other until the participant's teardown deletes it, and
	// whichever lets go last frees the listener. No DDS entity is touched.
	if (m_Listener_ptr != nullptr) m_Listener_ptr->_remove_ref();
}

int pf_ReducedCosts_Reader::setReader
(
	pf_Participant* participant_ptr,
	pf_FilteredTopic* topic_ptr,
	pf_Subscriber* subscriber_ptr,
	pf_Constructs_Courier* constructsCourier_ptr,
	DDS::DataReaderQos drQos
)
{
	try
	{
		m_Participant_ptr = participant_ptr;
		m_Topic_ptr = topic_ptr;
		m_Subscriber_ptr = subscriber_ptr;
		m_DrQos = drQos;
		m_ConstructsCourier_ptr = constructsCourier_ptr;

#if Debug_Output >= 1
		std::cout << "\n\n * * * * * * * * * pf_ReducedCosts_Reader::setReader()\n";
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "m_DrQos's durability.kind = " << m_DrQos.durability.kind << "\n";
		    std::cout << pf_record.str();
		}
		CORBA::String_var theFilterExpression = m_Topic_ptr->getContentFilteredTopic()->get_filter_expression();
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "m_Topic_ptr->getContentFilteredTopic()->get_filter_expression() = " << theFilterExpression.in() << "\n";
		    std::cout << pf_record.str();
		}
#endif

		// The listener reaches the pf_Utilize_ReducedCosts
		// through the courier's slot, which the caller filled before this call.
		m_Listener_ptr = new pf_ReducedCosts_Listener();
		m_Listener_ptr->setConstructsCourier(constructsCourier_ptr);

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

		m_Reader = pfMessenger::REDUCED_COSTSDataReader::_narrow(m_DataReader);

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

int pf_ReducedCosts_Reader::recreateReader()
{
	if (m_Subscriber_ptr == nullptr || m_Subscriber_ptr->getSubscriber() == nullptr
		|| m_Topic_ptr == nullptr)
	{
		PF_RETURN_ERROR_NATIVE(
			1,
			pf_ErrorCategory::State,
			pf_ErrorCodes::InvalidState,
			"operation=recreateReader",
			"This reader cannot be recreated because it does not hold the subscriber and "
			"filtered topic it was created from.");
	}
	if (m_DataReader)
	{
		(void)m_Subscriber_ptr->getSubscriber()->delete_datareader(m_DataReader.in());
	}
	m_DataReader = DDS::DataReader::_nil();
	m_Reader = pfMessenger::REDUCED_COSTSDataReader::_nil();
	if (m_Listener_ptr != nullptr)
	{
		m_Listener_ptr->_remove_ref();
		m_Listener_ptr = nullptr;
	}
	return setReader(m_Participant_ptr, m_Topic_ptr, m_Subscriber_ptr,
	                 m_ConstructsCourier_ptr, m_DrQos);
}

int pf_ReducedCosts_Reader::matchedPublications() const
{
	if (!m_DataReader) return -1;
	DDS::SubscriptionMatchedStatus status;
	if (m_DataReader->get_subscription_matched_status(status) != DDS::RETCODE_OK) return -1;
	return static_cast<int>(status.current_count);
}

pfMessenger::REDUCED_COSTSDataReader_var pf_ReducedCosts_Reader::getReader()
{
	return m_Reader;
}


