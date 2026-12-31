//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

// Adaptive Communication Environment (ACE) message logging
#include <ace/Log_Msg.h>

// The ACE ORB (TAO) infrasturcture support for DCPS 
#include <dds/DdsDcpsInfrastructureC.h>
#include <dds/DdsDcpsPublicationC.h>
#include <dds/DdsDcpsSubscriptionC.h>

// OpenDDS support for setting QoS policies, with defaults
#include <dds/DCPS/Marked_Default_Qos.h>
#include <dds/DCPS/Service_Participant.h>
#include <dds/DCPS/WaitSet.h>

// OpenDDS support for discovery
#include <dds/DCPS/StaticIncludes.h>
#ifdef ACE_AS_STATIC_LIBS
#  include <dds/DCPS/RTPS/RtpsDiscovery.h>
#  include <dds/DCPS/transport/rtps_udp/RtpsUdp.h>
#endif

// PlasticFog includes
#include "pf_Globals.h"
#include "pf_Commands.h"
#include "pf_DataCollection_Module.h"
#include "pf_Module.h"
#include "pf_Subprob_Module.h"

#pragma once
/**
* The subproblem solution returned to an RMP from a subproblem.
*
* Despite the legacy "costs" spelling this payload carried before the wire
* rename, its contents are the DECISION-VARIABLE VALUES of the subproblem's
* local solve -- a column proposal. The origCost/redCost that a column needs
* are computed RMP-side in solveRelaxed(), not here.
*/
class pf_SubprobSolution
{
private:

	/**
	* The ID of the RMP that will receive the costs.
	*/
	unsigned long long m_RmpId = 0;

	/**
	* The ID of the RMP Service where the costs will be received.
	*/
	unsigned long long m_RmpServiceId = 0;

	/**
	* The pf_Subprob_Module ID that generated the costs.
	*/
	unsigned long long m_SubprobId = 0;

	/**
	* The Subprob Service ID where the costs were generated.
	*/
	unsigned long long m_SubprobServiceId = 0;

	/**
	* The subproblem solution that has been generated: the decision-variable
	* values of the local solve, not a cost vector.
	*/
	pfVar_ns::subprobSolutionVars m_SubprobSolution;

	/**
	* The RMP-to-subprob iteration counter. This is used to assure that
	* prices and costs are exchanged correctly between the RMP and each
	* of the subprobs.
	*/
	long m_IterCount;

	/**
	* Reserved: the ALPS search-tree node id for future parallel
	* branch-and-price. Always 0 in this release; a reply echoes the
	* value carried by the request it answers.
	*/
	unsigned long long m_SearchNodeId = 0ULL;

	/**
	* The optional collection of pf_Command's that are associated with this pf_SubprobSolution instance.
	* These commands typically attach user-defined actions that should be performed by
	* the RMP Service when it receives the SUBPROB_SOLUTION message.
	*/
	pf_Commands m_Commands;

	/**
	* The proof token published on the reply's existing
	* retCode.value. The leaf and the mid set it on every reply they
	* publish (see setRetCodeValue).
	*/
	std::string m_RetCodeValue;

	/**
	* DDS condition that is used to specify the conditions for WaitSet's.
	*/
	DDS::StatusCondition_var m_Condition;

	/**
	* A set of DDS conditions that are used to specify the conditions for WaitSet's.
	*/
	DDS::ConditionSeq m_Conditions;

	/**
	* DDS WaitSet.
	*/
	DDS::WaitSet_var m_Ws = new DDS::WaitSet;

	/**
	* DDS matches that indicate the Data Reader matches the SUBPROB_SOLUTION topic
	* prior to it being written by a Data Writer.
	*/
	DDS::PublicationMatchedStatus m_Matches;

	/**
	* DDS timeout value when waiting for an available subscriber before writing a message.
	*/
	DDS::Duration_t m_SubscriberAvailable_Timeout = { PF_DDS_MATCH_WAIT_SECONDS, 0 };

	/**
	* DDS timeout value when waiting for a published sample to be acknowledged by the subscriber.
	*/
	DDS::Duration_t m_SamplesAcknowleged_Timeout = { PF_DDS_ACK_WAIT_SECONDS, 0 };

public:

	// TBD: Should have constructor/destructor

	/**
	* Sets the costs for this pf_SubprobSolution instance.
	*/
	void setSubprobSolution(pfVar_ns::subprobSolutionVars costs);

	/**
	* Gets the costs that were earlier set for this pf_SubprobSolution instance.
	*/
	pfVar_ns::subprobSolutionVars getSubprobSolution();

	/**
	* Clears the costs for this pf_SubprobSolution instance.
	*/
	void clearSubprobSolution();

	/**
	* Sets the pf_Rmp_Module ID for this pf_SubprobSolution instance.
	*/
	void setRmpId(unsigned long long rmpId);

	/**
	* Gets the pf_Rmp_Module ID for this pf_SubprobSolution instance.
	*/
	unsigned long long getRmpId();

	/**
	* Sets the RMP Service ID for this pf_SubprobSolution instance.
	*/
	void setRmpServiceId(unsigned long long rmpServiceId);

	/**
	* Gets the RMP Service ID for this pf_SubprobSolution instance.
	*/
	unsigned long long getRmpServiceId();

	/**
	* Sets the pf_Subprob_Module ID for this pf_SubprobSolution instance.
	*/
	void setSubprobId(unsigned long long subprobId);

	/**
	* Gets the pf_Subprob_Module ID for this pf_SubprobSolution instance.
	*/
	unsigned long long getSubprobId();

	/**
	* Sets the Subprob Service ID for this pf_SubprobSolution instance.
	*/
	void setSubprobServiceId(unsigned long long subprobServiceId);

	/**
	* Gets the Subprob Service ID for this pf_SubprobSolution instance.
	*/
	unsigned long long getSubprobServiceId();

	/**
	* Sets the current RMP-to-Subprob iteration count.
	*/
	void setIterCount(int iterCount);

	/**
	* Gets the current RMP-to-Subprob iteration count.
	*/
	unsigned long long getIterCount();

	/**
	* Sets the reserved ALPS search-tree node id. Producers write 0 in this
	* release; a reply echoes the request it answers.
	*/
	void setSearchNodeId(unsigned long long searchNodeId);

	/**
	* Gets the reserved ALPS search-tree node id.
	*/
	unsigned long long getSearchNodeId();

	/**
	* Sets the commands that optionally accompany these costs.
	*/
	/**
	* THE PROOF TOKEN, on the reply's retCode field (Messenger.idl's
	* SUBPROB_SOLUTION). A value in an existing string field is PAYLOAD, not a
	* wire change -- no struct grows and no type support is regenerated.
	*/
	void setRetCodeValue(const std::string& retCodeValue);

	void setCommands(pf_Commands commands);

	/**
	* Gets the commands that optionally accompany these costs.
	*/
	pf_Commands getCommands();

	/**
	* Publishes this pf_SubprobSolution content.
	*/
	int publish(pfMessenger::SUBPROB_SOLUTIONDataWriter_var* subprobSolutionDataWriter_ptr);

};

