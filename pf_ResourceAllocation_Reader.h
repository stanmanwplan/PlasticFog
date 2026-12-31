//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  Creates the RESOURCE_ALLOCATION reader and attaches its listener.
//
//  Shape mirrors pf_ReducedCosts_Reader. The one difference is that the
//  listener is configured with a SINK and this subproblem's own service id rather
//  than with a pointer to a solver manager, so the class carries no dependency
//  on either manager's header -- see pf_ResourceAllocation_Listener.h.

#pragma once

#include "pf_Participant.h"
#include "pf_Topic.h"
#include "pf_Subscriber.h"
#include "pf_ResourceAllocation_Listener.h"
#include "pf_FilteredTopic.h"
#include "pf_Globals.h"
#include "MessengerTypeSupportImpl.h"

class pf_ResourceAllocation_Reader
{
private:

	pfMessenger::RESOURCE_ALLOCATIONDataReader_var m_Reader;

	pf_Participant* m_Participant_ptr = nullptr;
	pf_FilteredTopic* m_Topic_ptr = nullptr;
	pf_Subscriber* m_Subscriber_ptr = nullptr;
	DDS::DataReaderQos m_DrQos;
	DDS::DataReader_var m_DataReader;
	pf_ResourceAllocation_Listener* m_Listener_ptr = nullptr;

public:

	pf_ResourceAllocation_Reader();
	~pf_ResourceAllocation_Reader();

	[[nodiscard]] int setReader
	(
		pf_Participant* participant_ptr,
		pf_FilteredTopic* topic_ptr,
		pf_Subscriber* subscriber_ptr,
		pf_ResourceAllocation_Listener::Sink sink,
		unsigned long long subprobServiceId,
		DDS::DataReaderQos drQos
	);

	pfMessenger::RESOURCE_ALLOCATIONDataReader_var getReader();

	/** The listener, for the watermark/round controls it owns. */
	pf_ResourceAllocation_Listener* listener();
};
