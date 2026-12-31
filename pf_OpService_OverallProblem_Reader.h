//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include "pf_Participant.h"
#include "pf_Topic.h"
#include "pf_Subscriber.h"
#include "pf_OpService_OverallProblem_Listener.h"
#include "MessengerTypeSupportImpl.h"
#include "pf_FilteredTopic.h"
#include "pf_Subprob_Writer.h"
#include "pf_Globals.h"

/**
 * Reads a pf_OverallProblem by setting up a pf_OpService_OverallProblem_Listener instance
 * where the on_data_available() callback processes the pf_OverallProblem content, e.g.
 * by processing the pf_Rmp_Module's and pf_Subprob_Module's in the graph attribute of
 * the pf_OverallProblem.
 */
class pf_OpService_OverallProblem_Reader
{
private:

	/**
	 * The DDS reader for the Overall Problem.
	 */
	pfMessenger::OVERALL_PROBLEMDataReader_var m_Reader;

	/**
	 * The DDS participant for the Overall Problem.
	 */
	pf_Participant* m_Participant_ptr = nullptr;
	pf_FilteredTopic* m_Topic_ptr = nullptr;
	pf_Subscriber* m_Subscriber_ptr = nullptr;
	DDS::DataReaderQos m_DrQos;
	DDS::DataReader_var m_DataReader;

public:

	pf_OpService_OverallProblem_Reader();

	~pf_OpService_OverallProblem_Reader();

	[[nodiscard]] int setReader
	(
		pf_Participant* participant_ptr,
		pf_FilteredTopic* topic_ptr,
		pf_Subscriber* subscriber_ptr,
		pf_Rmp_Writer* rmpWriter_ptr,
		pf_Subprob_Writer* subprobWriter_ptr,
		DDS::DataReaderQos drQos
	);

	pfMessenger::OVERALL_PROBLEMDataReader_var getReader();


};

