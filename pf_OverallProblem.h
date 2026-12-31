//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include <iostream>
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

/**
* Encapsulates the definition of a complete widely-distributable mathematical
* problem, including:
*
*   - PlasticFog graph containing PlasticFog modules (e.g. pf_Rmp_Module, pf_Subprob_Module, etc.)
*   - Housekeeping info such as the ID and Version of the pf_OverallProblem
*   - Optional pf_Commands
*   - The ID of the recipient that will receive this pf_OverallProblem when it is published 
*
* Sample code:
*
* \code
*     pf_OverallProblem* pfOverallProblem_ptr = new pf_OverallProblem;
* 
*     // Set the OverallProblem service ID (that is retrieved from the Reg service)
*     // as the recipient when this OverallProblem is published
*     auto nameRange = pfUtilize_ptr->getUtilizeMap()->equal_range("My OverallProblem Service");
*     if (nameRange.first == nameRange.second)
*     {
*         // No OverallProblem services were returned. Handle this situation.
*         exit(0)
*     }
*     for (auto it = nameRange.first; it != nameRange.second; it++)
*     {
*         // In this example, obtain the last pf_OverallProblem_Module ID in the name range.
*         pfOverallProblem_ptr->setRecipient(it->second);
*     }
*
*     // Set the OverallProblem ID
*     pfOverallProblem_ptr->setId(1234);
*
*     // Create a PlasticFog graph, and define the structure of the Overall Problem
*     pf_Graph* pfGraph_ptr = new pf_Graph;
*     // Add PlasticFog modules to the graph
*     // ...
* 
*     // Serialize the graph, and place it in a string
*     pfGraph_ptr->newGraphFile("MyGraph", true);
*     pfGraph_ptr->flushGraph();
*     pfGraph_ptr->closeGraphFile();
*     string completeGraph = pfGraph_ptr->getGraphStr("MyGraph");
*
*     // Add the graph to the Overall Problem
*     pfOverallProblem_ptr->setGraph(completeGraph);
* 
*     // Publish the Overall Problem
*     pf_OverallProblem_Writer* pfOverallProblem_Writer_ptr = new pf_OverallProblem_Writer;
*     pf_Topic* pfTopic_Ovr_ptr = new pf_Topic;
*     pfTopic_Ovr_ptr->setTopic
*     (
*         pfParticipant_ptr,
*         pf_Topic::pfTopicType::OVERALL_PROBLEM
*     );
*     DDS::DataWriterQos pf_Ovr_Writer_qos;
*     pfPublisher_ptr->getPublisher()->get_default_datawriter_qos(pf_Ovr_Writer_qos);
*     pf_Ovr_Writer_qos.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;
*     pfOverallProblem_Writer_ptr->setWriter
*     (
*         pfParticipant_ptr,
*         pfTopic_Ovr_ptr,
*         pfPublisher_ptr,
*         pf_Ovr_Writer_qos
*     );
*     pfOverallProblem_ptr->publish(pfOverallProblem_Writer_ptr->getWriter());
* \endcode
*/
class pf_OverallProblem
{

private:

	/**
	* OverallProblem members that are published as part of the OVERALL_PROBLEM IDL topic.
	* 
	* Note that the Pf modules must be attached to the graph pointed to by m_pf_GraphPtr. 
	* During the publishing process, the modules are extracted from the graph and published 
	* individually.
	*/


	unsigned long long m_Recipient = 0;
	unsigned long long m_Id = 0;
	string m_Version = "none";
	bool m_Processed = 0; // Indicates whether the OverallProblem components (e.g. subprobs) have been processed
	pf_Commands m_Commands;
	string m_Graph = "";
	pfMessenger::OVERALL_PROBLEM  m_Message;

	/**
	* DDS members
	*/
	bool m_DdsInitialized = false;
	DDS::DomainParticipantFactory_var m_Dpf;
	DDS::DomainParticipant_var m_Participant;
	pfMessenger::OVERALL_PROBLEMTypeSupport_var m_Ts;
	CORBA::String_var m_TypeName;
	DDS::Topic_var m_Topic;
	DDS::Publisher_var m_Publisher;
	DDS::DataWriterQos m_DwQos;
	DDS::DataWriter_var m_Writer;
	pfMessenger::OVERALL_PROBLEMDataWriter_var m_MessageWriter;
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

	/**
	 * Constructor for pf_OverallProblem.
	 */
	pf_OverallProblem();

	/**
	 * Constructor for pf_OverallProblem, with commandline arguments.
	 */
	pf_OverallProblem(int argc, ACE_TCHAR* argv[]);

	/**
	 * Destructor for pf_OverallProblem.
	 */
	~pf_OverallProblem();

	/**
	* Sets the user-defined ID of the this pf_OverallProblem.
	*/
	void setId(unsigned long long id);

	/**
	* Gets the user-defined ID of the this pf_OverallProblem.
	*/
	unsigned long long getId();

	/**
	* Sets the ID of the PlasticFog service that will receive this pf_OverallProblem
	* when it is published. This ID should reference an OverallProblem Service.
	*/
	void setRecipient(unsigned long long recipient);

	/**
	* Gets the ID of the PlasticFog service that will receive this pf_OverallProblem
	* when it is published. This ID should reference an OverallProblem Service.
	*/
	unsigned long long getRecipient();

	/**
	* Sets the user-defined Version of the this pf_OverallProblem.
	*/
	void setVersion(string version);

	/**
	* Gets the user-defined Version of the this pf_OverallProblem.
	*/
	string getVersion();

	/**
	* Currently Unused: Sets the processed flag for this pf_OverallProblem,
	* which may be used in the future to indicate whether or not this
	* pf_OverallProblem has been processed by an OverallProblem Service.
	*/
	void setProcessed(bool processed);

	/**
	* Currently Unused: Gets the processed flag for this pf_OverallProblem.
	*/
	bool getProcessed();

	/**
	* Sets the optional set of commands that will be handled by the OverallProblem
	* Service when it processes this pf_OverallProblem.
	*/
	void setCommands(pf_Commands pf_Commands);

	/**
	* Gets the optional set of commands that will be handled by the OverallProblem
	* Service when it processes this pf_OverallProblem.
	*/
	pf_Commands getCommands();

	/**
	* Sets the PlasticFog Graph, which defines the structure and content of
	* the widely-distributed mathematical program, including the related physical
	* constructs.
	*/
	void setGraph(string pfGraph);

	/**
	* Gets the PlasticFog Graph, which defines the structure and content of
	* the widely-distributed mathematical program, including the related physical
	* constructs.
	*/
	string getGraph();

	/**
	* Publishes the pf_OverallProblem. It will be received by the 
	* OverallProblem Service with the ID that is specified by calling setRecipient().
	*/
	int publish(pfMessenger::OVERALL_PROBLEMDataWriter_var* dataWriter_ptr);

};

