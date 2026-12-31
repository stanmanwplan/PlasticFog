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
#include "pf_Rmp_Module.h"

#pragma once
class pf_ReducedCosts
{
private:

	/**
	* The ID of the RMP that has generated the prices.
	*/
	unsigned long long m_RmpId = 0;

	/**
	* The ID of the RMP Service where the prices were generated.
	*/
	unsigned long long m_RmpServiceId = 0;

	/**
	* The pf_Subprob_Module ID that will receive prices.
	*/
	unsigned long long m_SubprobId = 0;

	/**
	* The Subprob Service ID where the prices will be received.
	*/
	unsigned long long m_SubprobServiceId = 0;

	/**
	* The prices that have been generated.
	*/
	pfVar_ns::reducedCostVars m_ReducedCosts;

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
	* The optional collection of pf_Command's that are associated with this pf_ReducedCosts instance.
	* These commands typically attach user-defined actions that should be performed by
	* the Subprob Service when it receives the REDUCED_COSTS message.
	*/
	pf_Commands m_Commands;

	/**
	* The campaign's correlation id, published in the sample's
	* retCode.value (a string field nothing else on REDUCED_COSTS sets):
	* the child reads the campaign token from it (pf_Results_SubmissionOf) and
	* drops a sample of any campaign it did not adopt. Empty for a master
	* whose module carries no correlation id, which publishes an empty
	* retCode.
	*/
	std::string m_CorrelationId;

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
	* DDS matches that indicate the Data Reader matches the REDUCED_COSTS topic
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

	/**
	* Sets the prices for this pf_ReducedCosts instance.
	*/
	void setReducedCosts(pfVar_ns::reducedCostVars prices);

	/**
	* Gets the prices that were earlier set for this pf_ReducedCosts instance.
	*/
	pfVar_ns::reducedCostVars getReducedCosts();

	/**
	* Clears the prices for this pf_ReducedCosts instance.
	*/
	void clearReducedCosts();

	/**
	* Sets the pf_Rmp_Module ID for this pf_ReducedCosts instance.
	*/
	void setRmpId(unsigned long long rmpId);

	/**
	* Gets the pf_Rmp_Module ID for this pf_ReducedCosts instance.
	*/
	unsigned long long getRmpId();

	/**
	* Sets the RMP Service ID for this pf_ReducedCosts instance.
	*/
	void setRmpServiceId(unsigned long long rmpServiceId);

	/**
	* Gets the RMP Service ID for this pf_ReducedCosts instance.
	*/
	unsigned long long getRmpServiceId();

	/**
	* Sets the pf_Subprob_Module ID for this pf_ReducedCosts instance.
	*/
	void setSubprobId(unsigned long long subprobId);

	/**
	* Gets the pf_Subprob_Module ID for this pf_ReducedCosts instance.
	*/
	unsigned long long getSubprobId();

	/**
	* Sets the Subprob Service ID for this pf_ReducedCosts instance.
	*/
	void setSubprobServiceId(unsigned long long subprobServiceId);

	/**
	* Gets the Subprob Service ID for this pf_ReducedCosts instance.
	*/
	unsigned long long getSubprobServiceId();

	/**
	* Sets the current RMP-to-Subprob iteration count instance.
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
	* Sets the commands that optionally accompany these prices.
	*/
	void setCommands(pf_Commands commands);

	/**
	* Gets the commands that optionally accompany these prices.
	*/
	pf_Commands getCommands();

	/**
	* Sets / gets the campaign correlation id the sample carries.
	*/
	void setCorrelationId(const std::string& correlationId);
	const std::string& getCorrelationId() const;

	/**
	* Publishes this pf_ReducedCosts content.
	*/
	int publish(pfMessenger::REDUCED_COSTSDataWriter_var* reducedCostsDataWriter_ptr);

};

