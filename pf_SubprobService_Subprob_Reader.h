//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include "pf_Participant.h"
#include "pf_Topic.h"
#include "pf_Subscriber.h"
#include "pf_SubprobService_Subprob_Listener.h"
#include "MessengerTypeSupportImpl.h"
#include "pf_FilteredTopic.h"
#include "pf_Rmp_Writer.h"
#include "pf_Globals.h"

/**
 * Reads a pf_Suprob_Module by setting up a pf_SubprobService_Subprob_Listener instance
 * where the on_data_available() callback processes the pf_Subprob_Module content.
 */
class pf_SubprobService_Subprob_Reader
{
private:

	/**
	 * The DDS reader for the pf_Subprob_Module.
	 */
	pfMessenger::SUBPROB_MODULEDataReader_var m_Reader;

	pf_Participant* m_Participant_ptr = nullptr;
	pf_FilteredTopic* m_Topic_ptr = nullptr;
	pf_Subscriber* m_Subscriber_ptr = nullptr;
	DDS::DataReaderQos m_DrQos;
	DDS::DataReader_var m_DataReader;
	DDS::DataReaderListener_var m_Listener;

public:

	pf_SubprobService_Subprob_Reader();

	~pf_SubprobService_Subprob_Reader();

	[[nodiscard]] int setReader
	(
		pf_FilteredTopic* topic_ptr,
		DDS::DataReaderQos drQos,
		pf_Constructs_Courier* constructsCourier_ptr
	);

	pfMessenger::SUBPROB_MODULEDataReader_var getReader();


};