//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include <iostream>
#include <utility>
#include <vector>
using namespace std;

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

#include "MessengerTypeSupportImpl.h"

// Generated type support for PlasticFog, e.g. RMP and subproblems
#include "MessengerTypeSupportImpl.h"

#include "pf_Commands.h"
#include "pf_Graph.h"
#include "pf_Rmp_Module.h"
#include "pf_Subprob_Module.h"
#include "pf_DataCollection_Module.h"

#include "pf_Globals.h"

class pf_Service
{

private:

	/**
	* OverallProblem members that are published as part of the OVERALL_PROBLEM IDL topic.
	*
	* Note that the Pf modules must be attached to the graph pointed to by m_pf_GraphPtr.
	* During the publishing process, the modules are extracted from the graph and published
	* individually.
	*/


	unsigned long long m_Id;
	string m_Type;
	bool m_Processed = 0; // Indicates whether the OverallProblem components (e.g. subprobs) have been processed
	bool m_Available = true;
	string m_Name;
	string m_Host;
	string m_Endpoint;
	struct serviceOption
	{
		string option;
		string value;
	};
	vector<serviceOption> m_ServiceOptions;
	pf_Graph* m_pf_GraphPtr = nullptr;
	pfMessenger::PF_SERVICE m_Message;

	/**
	* DDS members
	*/
	bool m_DdsInitialized = false;
	DDS::DomainParticipantFactory_var m_Dpf;
	DDS::DomainParticipant_var m_Participant;
	pfMessenger::PF_SERVICETypeSupport_var m_Ts;
	CORBA::String_var m_TypeName;
	DDS::Topic_var m_Topic;
	DDS::Publisher_var m_Publisher;
	DDS::DataWriterQos m_DwQos;
	DDS::DataWriter_var m_Writer;
	pfMessenger::PF_SERVICEDataWriter_var m_MessageWriter;
	DDS::StatusCondition_var m_Condition;
	DDS::WaitSet_var m_Ws = new DDS::WaitSet;
	DDS::PublicationMatchedStatus m_Matches;
	DDS::ConditionSeq m_Conditions;
	// TBD: These should be setable/getable with Pf Messages.
	DDS::Duration_t m_SubscriberAvailable_Timeout = { PF_DDS_MATCH_WAIT_SECONDS, 0 };
	DDS::Duration_t m_SamplesAcknowleged_Timeout = { 30, 0 };

public:
	int m_Argc = 0;
	ACE_TCHAR** m_Argv = 0;

	pf_Service();
	pf_Service(int argc, ACE_TCHAR* argv[]);
	~pf_Service();

	/**
	* Setters and Getters for the OverallProblem.
	*/
	void setId(unsigned long long id);
	unsigned long long getId();
	void setType(string type);
	string getType();
	void setAvailability(bool available = true);
	bool getAvailability();
	void addServiceOption(string option, string value);
	void clearServiceOptions();
	void setName(string name);
	string getName();
	void setHost(string host);
	string getHost();
	void setEndpoint(string endpoint);
	string getEndpoint();
	vector<pair<string, string>> getServiceOptions();

	/**
	* Publishes the OverallProblem. It is received by any
	* subscribers that have subscribed to this OverallProblem's ID.
	*
	* Note that the Pf modules must be attached to the m_pf_Graph.
	* During the publishing process, the modules are extracted from
	* the graph and published individually. (The modules are replaced
	* by stubs in the graph before the OverallProblem is published.)
	* In this way, when subscribers already have copies of any of the
	* module samples, those samples are not actually re-sent over the IoT
	* network to those subscribers.
	*/
	int publish(pfMessenger::PF_SERVICEDataWriter_var* dataWriter_ptr);

	int subscribe(pfMessenger::PF_SERVICEDataReader_var* dataReader_ptr);

};


