//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include "pf_Participant.h"
#include "pf_Topic.h"
#include "pf_Subscriber.h"
#include "pf_RmpService_Rmp_Listener.h"
#include "MessengerTypeSupportImpl.h"
#include "pf_FilteredTopic.h"
#include "pf_Subprob_Writer.h"
#include "pf_ReducedCosts_Writer.h"
#include "pf_SubprobSolution_Reader.h"
#include "pf_Globals.h"
#include "pf_Constructs_Courier.h"

/**
 * Reads a pf_Rmp_Module by setting up a pf_RmpService_Rmp_Listener instance
 * where the on_data_available() callback processes the pf_Rmp_Module content.
 */
class pf_RmpService_Rmp_Reader
{
private:
	DDS::DataWriter_var m_DataWriter;
	pfMessenger::SUBPROB_MODULEDataWriter_var m_DataWriter_Subprob;
	/**
	 * The DDS reader for the pf_Rmp_Module.
	 */
	pfMessenger::RMP_MODULEDataReader_var m_Reader;

	pf_Participant* m_Participant_ptr = nullptr;
	pf_FilteredTopic* m_Topic_ptr = nullptr;
	pf_Subscriber* m_Subscriber_ptr = nullptr;
	DDS::DataReaderQos m_DrQos;
	DDS::DataReader_var m_DataReader;

public:

	pf_RmpService_Rmp_Reader();

	~pf_RmpService_Rmp_Reader();

	[[nodiscard]] DDS::DataReaderListener_var setReader
	(
		pf_FilteredTopic* topic_ptr,
		DDS::DataReaderQos drQos,
		pf_Constructs_Courier* constructsCourier_ptr
	);

	pfMessenger::RMP_MODULEDataReader_var getReader();

	int setSubprobWriter
	(
		pf_Participant* participant_ptr,
		pf_Topic* topic_ptr,
		pf_Publisher* publisher_ptr,
		DDS::DataWriterQos dwQos
	);
};