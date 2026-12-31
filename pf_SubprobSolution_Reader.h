//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include "pf_Participant.h"
#include "pf_Topic.h"
#include "pf_Subscriber.h"
#include "pf_SubprobSolution_Listener.h"
#include "MessengerTypeSupportImpl.h"
#include "pf_FilteredTopic.h"
#include "pf_Utilize_SubprobSolution.h"
#include "pf_Globals.h"

// Forward declaration only: pf_RmpService_Solver_Manager.h includes this
// header, so an include here would close a cycle.
class pf_RmpService_Solver_Manager;

/**
* This is a PlasticFog-specific container that encapsulates a DDS data reader. It receives
* pf_SubprobSolution objects that are sent to an RMP Service by Subprob Services. The pf_SubprobSolution objects are published
* by the Subprob Services as DDS messages that have the topic type SUBPROB_SOLUTION. The
* message content includes a serialized pf_SubprobSolution instance, which contains the costs
* formulated as pfVar_ns::subprobSolutionVars.
*
* See the example code provided in this distribution, and documented in the PlasticFog
* Developers Guide.
*/
class pf_SubprobSolution_Reader
{
private:

	/**
	 * The DDS reader for the costs.
	 */
	pfMessenger::SUBPROB_SOLUTIONDataReader_var m_Reader;

	pf_Participant* m_Participant_ptr = nullptr;
	pf_FilteredTopic* m_Topic_ptr = nullptr;
	pf_Subscriber* m_Subscriber_ptr = nullptr;
	DDS::DataReaderQos m_DrQos;
	DDS::DataReader_var m_DataReader;
	// Initialised so that setSolverManager() can safely test it before
	// setReader() has run.
	pf_SubprobSolution_Listener* m_Listener = nullptr;

public:

	/**
	* Constructor for pf_SubprobSolution_Reader.
	*/
	pf_SubprobSolution_Reader();

	/**
	* Destructor for pf_SubprobSolution_Reader.
	*/
	~pf_SubprobSolution_Reader();

	/**
	* Sets up and configures the pf_SubprobSolution_Reader, including setting up
	* a pf_SubprobSolution_Listener. This API must be called before the
	* pf_SubprobSolution_Reader can be used.
	*
	* Prerequisites:
	*
	* - Before calling this method, you must instantiate and setup the objects that are
	* referenced by the parameters. See the example code provided in this distribution,
	* and documented in the PlasticFog Developers Guide.
	*/
	[[nodiscard]] int setReader
	(
		pf_Participant* participant_ptr,
		pf_FilteredTopic* topic_ptr,
		pf_Subscriber* subscriber_ptr,
		DDS::DataReaderQos drQos
	);

	/**
	* Gets the low-level DDS data reader object associated with this
	* pf_SubprobSolution_Reader.
	*/
	pfMessenger::SUBPROB_SOLUTIONDataReader_var getReader();

	/**
	* Passes the solver manager on to the pf_SubprobSolution_Listener created by
	* setReader(), so a reply is routed into the batch reply table it owns.
	* Call after setReader(); the listener does not exist before it.
	*/
	void setSolverManager(pf_RmpService_Solver_Manager* solverManager_ptr);


};

