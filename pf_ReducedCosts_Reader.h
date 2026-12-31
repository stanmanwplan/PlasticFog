//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include "pf_Participant.h"
#include "pf_Topic.h"
#include "pf_Subscriber.h"
#include "pf_ReducedCosts_Listener.h"
#include "pf_Constructs_Courier.h"
#include "MessengerTypeSupportImpl.h"
#include "pf_FilteredTopic.h"
#include "pf_Globals.h"

class pf_ReducedCosts_Listener;

/**
 * Reads a pf_ReducedCosts by setting up a pf_ReducedCosts_Listener instance
 * where the on_data_available() callback processes the pf_ReducedCosts content.
 */
class pf_ReducedCosts_Reader
{
private:

	/**
	 * The DDS reader for the prices.
	 */
	pfMessenger::REDUCED_COSTSDataReader_var m_Reader;

	pf_Participant* m_Participant_ptr = nullptr;
	pf_FilteredTopic* m_Topic_ptr = nullptr;
	pf_Subscriber* m_Subscriber_ptr = nullptr;
	pf_Constructs_Courier* m_ConstructsCourier_ptr = nullptr;
	DDS::DataReaderQos m_DrQos;
	DDS::DataReader_var m_DataReader;
	pf_ReducedCosts_Listener* m_Listener_ptr = nullptr;

public:

	pf_ReducedCosts_Reader();

	~pf_ReducedCosts_Reader();

	[[nodiscard]] int setReader
	(
		pf_Participant* participant_ptr,
		pf_FilteredTopic* topic_ptr,
		pf_Subscriber* subscriber_ptr,
		pf_Constructs_Courier* constructsCourier_ptr,
		DDS::DataReaderQos drQos
	);

	pfMessenger::REDUCED_COSTSDataReader_var getReader();

	/**
	* DELETE THIS READER AND CREATE IT AGAIN
	* from the participant, filtered topic, subscriber, courier and QoS it is
	* created from -- all of which it already keeps as members, which is what
	* makes the hook cheap. Returns setReader()'s code, 0 on success.
	*
	* WHY IT IS HERE AND WHY IT IS GATED AT THE CALL SITE. Every PERMANENT
	* unmatched pair a match trace reproduces is a mid-to-LEAF
	* edge, and that recreating the MASTER'S WRITER re-runs discovery and
	* reproduces the identical shortfall. The DataReader's side is what is left,
	* and this is the cheapest thing that can test it. Nothing calls it unless
	* PF_TEST_LEAF_REFRESH names a positive number of seconds.
	*
	* The previous reader's listener is released with it; a fresh one is
	* created by setReader(), pointed at the same courier slot, so the
	* subproblem's event queue is reached exactly as before.
	*/
	[[nodiscard]] int recreateReader();

	/** This reader's matched PUBLICATION count, or -1 when it cannot be read. */
	[[nodiscard]] int matchedPublications() const;


};



