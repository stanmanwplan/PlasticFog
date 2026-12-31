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
#include "pf_Module.h"

/**
* Represents an individual physical node, such as a fog server, traffic signal, or headlight.
*/
class pf_PhysicalNode_Module : public pf_Module
{

private:

	/**
	* The ID of the recipient that should receive this pf_PhysicalNode_Module
	* when it is published.
	*/
	unsigned long long m_Recipient = 0;

	/**
	* The ID of this pf_PhysicalNode_Module.
	*/
	unsigned long long m_Id = 0;

	/**
	* The optional version of this pf_PhysicalNode_Module.
	*/
	string m_Version = "none";

	/**
	* An optional flag that indicates whether or not this pf_PhysicalNode_Module has been
	* processed. It is possible that an unprocessed pf_PhysicalNode_Module could be
	* published to an Overall Problem Service or a Processor Service, and that it might be
	* necessary to differentiate it from a processed version that is later published to 
	* the PlasticFog service that will actually utilize the pf_PhysicalNode_Module.
	*/
	bool m_Processed = false;

	/**
	* The optional collection of pf_Command's that are associated with this pf_PhysicalNode_Module.
	* These commands typically attach user-defined actions that should be performed by
	* the subscribing Service when it receives this pf_PhysicalNode_Module.
	*/
	pf_Commands m_Commands;

	/**
	* The collection of attributes that are associated with this pf_PhysicalNode_Module.
	*/
	vector<pair<string, string>> m_Attributes;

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
	* DDS matches that indicate the Data Reader matches for this pf_PhysicalNode_Module
	* prior to it being written by a Data Writer.
	*/
	DDS::PublicationMatchedStatus m_Matches;

	/**pf_PhysicalNode_Module
	* DDS timeout value when waiting for an available subscriber before writing a message.
	*/
	DDS::Duration_t m_SubscriberAvailable_Timeout = { PF_DDS_MATCH_WAIT_SECONDS, 0 };

	/**
	* DDS timeout value when waiting for a published sample to be acknowledged by the subscriber.
	*/
	DDS::Duration_t m_SamplesAcknowleged_Timeout = { PF_DDS_ACK_WAIT_SECONDS, 0 };

public:

	/**
	* The constructor for a pf_PhysicalNode_Module.
	*/
	pf_PhysicalNode_Module();

	/**
	* The destructor for a pf_PhysicalNode_Module.
	*/
	~pf_PhysicalNode_Module();

	/**
	* Return the pf_Module type (in this case a pf_PhysicalNode_Module).
	*/
	pf_Module::modTypes getModuleType() override;

	/**
	* Sets the intended recipient of this pf_PhysicalNode_Module instance. This is
	* the service that will receive this pf_PhysicalNode_Module instance when it is published.
	*
	* Arguments:
	*   - \p id - The ID of the recipient, which is typically a PlasicFog Service.
	*/
	void setRecipient(unsigned long long id);

	/**
	* Gets the intended recipient of this pf_PhysicalNode_Module instance. This is
	* the service that will receive this pf_PhysicalNode_Module instance when it is published.
	*
	* Returns:
	*   - The ID of the intended recipient, which is typically a PlasticFog Service.
	*/
	unsigned long long getRecipient();

	/**
	* Sets the ID for this pf_PhysicalNode_Module instance. This ID must be
	* unique among all entities of any type that are added to a pf_Graph instance.
	*
	* Arguments:
	*   - \p id - The ID to be assigned to this pf_PhysicalNode_Module instance.
	*/
	void setId(unsigned long long id);

	/**
	* Gets the ID of this pf_PhysicalNode_Module instance. This ID must be
	* unique among all entities of any type that are added to a pf_Graph instance.
	*
	* Returns:
	*   - The ID of this pf_PhysicalNode_Module instance.
	*/
	unsigned long long getId();

	/**
	* Sets the version for this pf_PhysicalNode_Module instance. The version can be any
	* application-specific string.
	*
	* Arguments:
	*   - \p version - The version to be assigned to this pf_PhysicalNode_Module. instance
	*/
	void setVersion(string version);

	/**
	* Gets the version of this pf_PhysicalNode_Module instance. The version can be any
	* application-specific string.
	*
	* Returns:
	*   - The version of this pf_PhysicalNode_Module instance.
	*/
	string getVersion();

	/**
	* Sets the processed flag for this pf_PhysicalNode_Module instance. If set this to false, it
	* indicates that the pf_PhysicalNode_Module instance has not yet been processed by an
	* OverallProblem Service or a Processor Service.
	*
	* Currently, this flag is not used. It may be used
	* in the future when individual pf_PhysicalNode_Module instances are transferred to Processor
	* Services, and it is necessary to distinguish between unprocessed instances (which
	* are subscribed to by Processor Services) and processed instances (which are subscribed
	* by other PlasticFog Services).
	*
	* Arguments:
	*   - \p processed - Specifies whether or not this pf_DataCollection_Module has been processed by an
	*     OverallProblem Service or a Processor Service.
	*/
	void setProcessed(bool processed);

	/**
	* Gets the processed flag for this pf_DataCollection_Module instance. If this flag is false, it
	* indicates that the pf_DataCollection_Module instance has not yet been processed by an
	* OverallProblem Service of a Processor Service.
	*
	* Currently, this flag is not used. It may be used
	* in the future when individual pf_DataCollection_Module instances are transferred to Processor
	* Services, and it is necessary to distinguish between unprocessed instances (which
	* are subscribed to by Processor Services) and processed instances (which are subscribed
	* by other PlasticFog Services).
	*
	* Returns:
	*   - A boolean value indicating whether or not this pf_DataCollection_Module has been processed by an
	*     OverallProblem Service or a Processor Service.
	*/
	bool getProcessed();

	/**
	* Sets the pf_Commands instance for this pf_DataCollection_Module instance. A pf_Commands instance
	* contains a collection of 0 or more pf_Command instances. These are optional commands
	* that can be used to perform actions at the destination node, potentially
	* user-defined actions that are executed by the user's app. For example, a command might instruct the
	* recipient to simply store a pf_DataCollection_Module's content without running the solver at this time.
	*
	* Note: Typically, the app should add all desired pf_Command instances to the pf_Commands instance
	* prior to setting the pf_Commands instance for this pf_DataCollection_Module instance.
	*
	* Arguments:
	*   - \p commands - The pf_Commands instance to be set as the collection of pf_Command instances for
	*     this pf_DataCollection_Module instance.
	*/
	void setCommands(pf_Commands commands);

	/**
	* Gets the pf_Commands instance for this pf_DataCollection_Module instance. A pf_Commands instance
	* contains a collection of 0 or more pf_Command instances. These are optional commands
	* that can be used to perform actions at the destination node, potentially
	* user-defined actions that are executed by the user's app. For example, a command might instruct the
	* recipient to simply store a pf_DataCollection_Module's content without running the solver at this time.
	*
	* Returns:
	*   - The pf_Commands instance for this pf_DataCollection_Module instance.
	*/
	pf_Commands getCommands();

	/**
	* Adds the specified attribute to this pf_DataCollection_Module instance. Each attribute name
	* must be unique within a given pf_DataCollection_Module instance.
	*
	* Arguments:
	*   - \p attrName - The name of the attribute to be added.
	*   - \p attrValue - The value of the attribute to be added.
	*
	* Returns:
	*   - \p ATTR_OK - The attribute is added successfully.
	*   - \p ATTR_EXISTS - The attribute could not be added because the attribute
	*     name already exists in this pf_DataCollection_Module instance.
	*/
	int addAttribute(string attrName, string attrValue);

	/**
	* Retrieves the attribute value for the specified attribute name from the collection
	* of attributes that are associated with this pf_DataCollection_Module instance. Each attribute name
	* must be unique within a given pf_DataCollection_Module instance.
	*
	* The retrieved attribute value is placed in the \p attrValue variable, which is passed
	* by reference.
	*
	* Arbuments:
	*   - \p attrName - The name of the attribute for which the value is to be retrieved.
	*   - \p attrValue - The retrieved attribute value is placed in this variable, which is passed
	*     by reference.
	*
	* Returns:
	*   - \p ATTR_OK - The attribute is successfully retrieved.
	*   - \p ATTR_NOT_FOUND - The attribute name is not found in the collection of attributes
	*     associated with this pf_DataCollection_Module instance.
	*/
	int retrieveAttribute(string attrName, string& attrValue);

	/**
	* Removes the attribute, specified by \p attrName,
	* from the collection of attributes that are associated with this pf_DataCollection_Module instance.
	*
	* Each attribute name must be unique within a given pf_DataCollection_Module instance.
	*
	* Arbuments:
	*   - \p attrName - The name of the attribute to be removed.
	*
	* Returns:
	*   - \p ATTR_OK - The attribute is successfully removed.
	*   - \p ATTR_NOT_FOUND - The attribute name is not found in the collection of attributes
	*     associated with this pf_DataCollection_Module instance.
	*/
	int removeAttribute(string attrName);

	/**
	* Sets the collection of attributes for this pf_DataCollection_Module instance. Each attribute
	* in the collection must have a unique attribute name, although this method does not verify that
	* this is the case. TBD: It should check for this.
	*
	* If any attributes are already associated with this pf_DataCollection_Module instance, those
	* attributes are removed before the new collection of attributes is assigned.
	*
	* Arguments:
	*   - \p attributes - A vector of attribute name/value pairs that is to be set as the
	*     collection of attributes for this pf_DataCollection_Module instance.
	*/
	void setAttributes(vector<pair<string, string>> attributes);

	/**
	* Gets the collection of attributes that is associated with this pf_DataCollection_Module instance.
	*
	* Returns:
	*   - A vector of pairs of strings, where the first string in a pair is an attribute name, and
	*     the second string in a pair is an attribute value.
	*/
	vector<pair<string, string>> getAttributes();

	/**
	* Clears the collection of attributes that is associated with this pf_DataCollection_Module instance.
	* If no attributes are associated with this pf_DataCollection_Module instance, this method has no effect.
	*/
	void clearAttributes();

	/**
	* Gets the timeout when waiting before publishing until a subscriber is available.
	*
	* Arguments:
	*   - \p sec - The number of seconds to wait. This variable is passed by reference and is modified in the caller.
	*   - \p nsec - The number of nanoseconds to wait. This variable is passed by reference and is modified in the caller.
	*/
	void getSubscrAvailTimeout(long& sec, unsigned long& nsec);

	/**
	* Gets the timeout when waiting after publishing until an acknowledgement is received from the subscriber.
	*
	* Arguments:
	*   - \p sec - The number of seconds to wait. This variable is passed by reference and is modified in the caller.
	*   - \p nsec - The number of nanoseconds to wait. This variable is passed by reference and is modified in the caller.
	*/
	void getSampleAckTimeout(long& sec, unsigned long& nsec);

	/**
	* Publishes this pf_PhysicalNode_Module. The published module is received by the PlasticFog
	* service specified by the m_Recipient member.
	*
	* Arguments:
	*   - \p dataWriter_ptr - A pointer to a DDS Datawriter instance that has been
	*     narrowed to a Datawriter for a pf_PhysicalNode_Module. This Datawriter pointer must
	*     be set up correctly. See the example code in the PlasticFog dev guide.
	*/
	int publish(pfMessenger::NODE_MODULEDataWriter_var* dataWriter_ptr);

};