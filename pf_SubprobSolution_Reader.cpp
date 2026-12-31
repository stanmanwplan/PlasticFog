//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_SubprobSolution_Reader.h"

#include "pf_Error.h"
pf_SubprobSolution_Reader::pf_SubprobSolution_Reader()
{

}

pf_SubprobSolution_Reader::~pf_SubprobSolution_Reader()
{
	// The listener's creation reference is this wrapper's
	// (create_datareader() took its own). Released, not deleted: the DataReader
	// holds the other until the participant's teardown deletes it, and
	// whichever lets go last frees the listener. No DDS entity is touched.
	if (m_Listener != nullptr) m_Listener->_remove_ref();
}

int pf_SubprobSolution_Reader::setReader
(
	pf_Participant* participant_ptr,
	pf_FilteredTopic* topic_ptr,
	pf_Subscriber* subscriber_ptr,
	DDS::DataReaderQos drQos
)
{
	try
	{
		m_Participant_ptr = participant_ptr;
		m_Topic_ptr = topic_ptr;
		m_Subscriber_ptr = subscriber_ptr;
		m_DrQos = drQos;

		m_Listener = new pf_SubprobSolution_Listener();

		m_DataReader = m_Subscriber_ptr->getSubscriber()->create_datareader
		(
			m_Topic_ptr->getContentFilteredTopic(),
			m_DrQos,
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

		m_Reader = pfMessenger::SUBPROB_SOLUTIONDataReader::_narrow(m_DataReader);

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

pfMessenger::SUBPROB_SOLUTIONDataReader_var pf_SubprobSolution_Reader::getReader()
{
	return m_Reader;
}

void pf_SubprobSolution_Reader::setSolverManager(pf_RmpService_Solver_Manager* solverManager_ptr)
{
	if (m_Listener == nullptr)
	{
		PF_LOG_ERROR(
			pf_ErrorCategory::State,
			pf_ErrorCodes::InvalidState,
			"The costs reader has no listener yet, so the solver manager was not attached; "
			"call setReader() first.");
		return;
	}
	m_Listener->setSolverManager(solverManager_ptr);
}

