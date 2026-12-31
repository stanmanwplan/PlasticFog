//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

// Adaptive Communication Environment (ACE) message logging
#include <ace/Log_Msg.h>
#include "pf_DdsWaits.h"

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

// Standard library
#include <atomic>

// PlasticFog includes
#include "pf_Globals.h"
#include "pf_Commands.h"
#include "pf_DataCollection_Module.h"
#include "pf_Module.h"

/**
* pf_Subprob_Module encapsulates the definition of a decomposed MILP subproblem.
*/
class pf_Subprob_Module : public pf_Module
{
private:

	friend class pf_SubprobService_Solver_Manager;

	/**
	* The states the that pf_SubprobService_Solver_Manager can be in.
	*
	* Written by the Subprob listener thread (cmd_SETUP/cmd_UPDATE) and read
	* by the service event loop, which is what runs symphonySolve(); the
	* reduced-cost listener does not call it. Two threads touch this, so the
	* std::atomic is correct and required; a plain enum here is a data race.
	* 
	*/
	std::atomic<pfSolver_ns::solverStates> m_SubprobSolverState{pfSolver_ns::st_NONE};

	/**
	* The SUBPROB_SOLUTION datawriter that will be used to publish costs to the RMP.
	*/
	pfMessenger::SUBPROB_SOLUTIONDataWriter_var m_SubprobSolution_DataWriter;

	/**
	* The ID of the recipient that should receive this pf_Subprob_Module
	* when it is published.
	*/
	unsigned long long m_Recipient = 0;

	/**
	* The ID of this pf_Subprob_Module.
	*/
	unsigned long long m_Id = 0;

	/**
	* The ID of the RMP for this pf_Subprob_Module.
	*/
	unsigned long long  m_RmpId = 0;

	/**
	* The ID of the RMP Service for this pf_Subprob_Module.
	*/
	unsigned long long  m_RmpServiceId = 0;

	/**
	* A set of prices when this pf_Subprob_Module is a message from a RMP Service providing prices.
	*/
	pfVar_ns::reducedCostVars m_ReducedCosts;

	/**
	* The RMP-to-subprob iteration counter. This is used to assure that
	* prices and costs are exchanged correctly between the RMP and each
	* of the subprobs.
	*/
	long m_IterCount;

	/**
	* The optional version of this pf_Subprob_Module.
	*/
	string m_Version = "none";

	/**
	* The optional collection of pf_Command's that are associated with this pf_Subprob_Module.
	* These commands typically attach user-defined actions that should be performed by
	* the Subprob Service when it receives this pf_Subprob_Module.
	*/
	pf_Commands m_Commands;

	/**
	* The Zimpl source code for the MILP subproblem that is encapsulated by this pf_Subprob_Module.
	*/
	string m_SubprobSourceCode = "";

	/**
	* The Zimpl source code file path/name for the MILP subproblem that is encapsulated by this pf_Subprob_Module.
	*/
	string m_SubprobSourceCode_File = "";

	/**
	* An optional flag that indicates whether or not this pf_Subprob_Module has been
	* processed. It is possible that an unprocessed pf_Subprob_Module could be
	* published to an Overall Problem Service or a Processor Service, and that it might be
	* necessary to differentiate it from a processed version that is later published to 
	* the PlasticFog service that will actually utilize the pf_Subprob_Module.
	*/
	bool m_IsProcessed = false;

	/**
	* The collection of attributes that are associated with this pf_Subprob_Module.
	*/
	vector<pair<string, string>> m_Attributes;

	/**
	* The collection of pf_DataCollection_Module instances that are associated with this pf_Subprob_Module.
	*/
	vector<pf_DataCollection_Module*> m_DataCollections;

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
	* DDS matches that indicate the Data Reader matches for this pf_Subprob_Module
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
	* The constructor for a pf_Subprob_Module instance.
	*/
	pf_Subprob_Module();

	/**
	* The destructor for a pf_Subprob_Module instance.
	*/
	~pf_Subprob_Module();

	/**
	* Return the pf_Module type (in this case a pf_Subprob_Module).
	*/
	pf_Module::modTypes getModuleType() override;

	/**
	* Resets all fields of the pf_Rmp_Module to their default values.
	*/
	void clear();

	/**
	* Sets the intended recipient of this pf_Subprob_Module instance. This is
	* a service -- typically a Subprob Service -- that will receive this 
	* pf_Subprob_Module instance when it is published.
	*
	* Arguments:
	*   - \p id - The ID of the recipient, which is typically a Subprob Service.
	*/
	void setRecipient(unsigned long long id);

	/**
	* Gets the intended recipient of this pf_Subprob_Module instance. This is
	* the service -- typically a Subprob Service -- that will receive this 
	* pf_Subprob_Module instance when it is published.
	*
	* Returns:
	*   - The ID of the intended recipient, which is typically a Subprob Service.
	*/
	unsigned long long getRecipient();

	/**
	* Sets the ID for this pf_Subprob_Module instance. This ID must be
	* unique among all entities of any type that are added to a pf_Graph instance.
	*
	* Arguments:
	*   - \p id - The ID to be assigned to this pf_Subprob_Module instance.
	*/
	void setId(unsigned long long id);

	/**
	* Gets the ID of this pf_Subprob_Module instance. This ID must be
	* unique among all entities of any type that are added to a pf_Graph instance.
	*
	* Returns:
	*   - The ID of this pf_Subprob_Module instance.
	*/
	unsigned long long getId();

	/**
	* Sets the ID of the RMP for this pf_Subprob_Module instance. This ID must be
	* unique among all entities of any type that are added to a pf_Graph instance.
	*
	* Arguments:
	*   - \p id - The ID of the RMP for this pf_Subprob_Module instance.
	*/
	void setRmpId(unsigned long long id);

	/**
	* Gets the ID of the RMP for this pf_Subprob_Module instance. This ID must be
	* unique among all entities of any type that are added to a pf_Graph instance.
	*
	* Returns:
	*   - The ID of the RMP for this pf_Subprob_Module instance.
	*/
	unsigned long long getRmpId();

	/**
	* Sets the ID of the RMP Service for this pf_Subprob_Module instance. This ID must be
	* unique among all entities of any type that are added to a pf_Graph instance.
	*
	* Arguments:
	*   - \p id - The ID of the RMP Service for this pf_Subprob_Module instance.
	*/
	void setRmpServiceId(unsigned long long id);

	/**
	* Gets the ID of the RMP Service for this pf_Subprob_Module instance. This ID must be
	* unique among all entities of any type that are added to a pf_Graph instance.
	*
	* Returns:
	*   - The ID of the RMP Service for this pf_Subprob_Module instance.
	*/
	unsigned long long getRmpServiceId();

	/**
	* Sets a pfMessenger::SUBPROB_SOLUTIONDataWriter_var.
	*/
	void setSubprobSolutionWriter(pfMessenger::SUBPROB_SOLUTIONDataWriter_var subprobSolutionDataWriter);

	/**
	* Gets the pfMessenger::SUBPROB_SOLUTIONDataWriter_var that will be used to publish costs to the RMP.
	*/
	pfMessenger::SUBPROB_SOLUTIONDataWriter_var getSubprobSolutionWriter();

	/**
	* Sets the iteration count for this solver iteration. While this is set by the RMP, the pf_Subprob_Module
	* needs to have the ability to set/get this value.
	*
	* Arguments:
	*   - \p iterCount - The 1-based count of RMP-subprob iteration cycles during this solve process.
	*/
	void setIterCount(unsigned int iterCount);

	/**
	* Gets the iteration count for this solver iteration. While this is set by the RMP, the pf_Subprob_Module
	* needs to have the ability to set/get this value.
	*
	* Returns:
	*   - The 1-based count of RMP-subprob iteration cycles during this solve process.
	*/
	unsigned int getIterCount();

	/**
	* Sets the optional version for this pf_Subprob_Module instance. The version can be any
	* application-specific string.
	*
	* Arguments:
	*   - \p version - The version to be assigned to this pf_Subprob_Module instance.
	*/
	void setVersion(string version);

	/**
	* Gets the version of this pf_Subprob_Module instance. The version can be any
	* application-specific string.
	*
	* Returns:
	*   - The version of this pf_Subprob_Module instance.
	*/
	string getVersion();

	/**
	* Sets the processed flag for this pf_Subprob_Module instance. If set this to false, it
	* indicates that the pf_Subprob_Module instance has not yet been processed by an
	* OverallProblem Service or a Processor Service.
	*
	* Currently, this flag is not used. It may be used
	* in the future when individual pf_Subprob_Module instances are transferred to Processor
	* Services, and it is necessary to distinguish between unprocessed instances (which
	* are subscribed to by Processor Services) and processed instances (which are subscribed
	* by other PlasticFog Services).
	*
	* Arguments:
	*   - \p processed - Specifies whether or not this pf_Subprob_Module has been processed by an
	*     OverallProblem Service or a Processor Service.
	*/
	void setProcessed(bool processed);

	/**
	* Gets the processed flag for this pf_Subprob_Module instance. If this flag is false, it
	* indicates that the pf_Subprob_Module instance has not yet been processed by an
	* OverallProblem Service of a Processor Service.
	*
	* Currently, this flag is not used. It may be used
	* in the future when individual pf_Subprob_Module instances are transferred to Processor
	* Services, and it is necessary to distinguish between unprocessed instances (which
	* are subscribed to by Processor Services) and processed instances (which are subscribed
	* by other PlasticFog Services).
	*
	* Returns:
	*   - A boolean value indicating whether or not this pf_Subprob_Module has been processed by an
	*     OverallProblem Service or a Processor Service.
	*/
	bool getProcessed();

	/**
	* Sets the pf_Commands instance for this pf_Subprob_Module instance. A pf_Commands instance
	* contains a collection of 0 or more pf_Command instances. These are optional commands
	* that can be used to perform actions at the destination node, potentially
	* user-defined actions that are executed by the user's app. For example, a command might instruct the
	* recipient to simply store a pf_Subprob_Module's content without running the solver at this time.
	*
	* Note: Typically, the app should add all desired pf_Command instances to the pf_Commands instance
	* prior to setting the pf_Commands instance for this pf_Subprob_Module instance.
	*
	* Arguments:
	*   - \p commands - The pf_Commands instance to be set as the collection of pf_Command instances for
	*     this pf_Subprob_Module instance.
	*/
	void setCommands(pf_Commands commands);

	/**
	* Gets the pf_Commands instance for this pf_Subprob_Module instance. A pf_Commands instance
	* contains a collection of 0 or more pf_Command instances. These are optional commands
	* that can be used to perform actions at the destination node, potentially
	* user-defined actions that are executed by the user's app. For example, a command might instruct the
	* recipient to simply store a pf_Subprob_Module's content without running the solver at this time.
	*
	* Returns:
	*   - The pf_Commands instance for this pf_Subprob_Module instance.
	*/
	pf_Commands getCommands();

	/**
	* Adds the specified attribute to this pf_Subprob_Module instance. Each attribute name
	* must be unique within a given pf_Subprob_Module instance.
	*
	* Arguments:
	*   - \p attrName - The name of the attribute to be added.
	*   - \p attrValue - The value of the attribute to be added.
	*
	* Returns:
	*   - \p ATTR_OK - The attribute is added successfully.
	*   - \p ATTR_EXISTS - The attribute could not be added because the attribute
	*     name already exists in this pf_Subprob_Module instance.
	*/
	int addAttribute(string attrName, string attrValue);

	/**
	* Retrieves the attribute value for the specified attribute name from the collection
	* of attributes that are associated with this pf_Subprob_Module instance. Each attribute name
	* must be unique within a given pf_Subprob_Module instance.
	*
	* The retrieved attribute value is placed in the \p attrValue variable, which is passed
	* by reference.
	*
	* Arbuments:
	*   - \p attrName - The name of the attribute for which the value is to be retrieved.
	*   - \p attrValue - The retrieved attribute value is placed in this variable, which is passed
	*     by reference. If the attribute name is not found, \p attrValue is not modified in the caller.
	*
	* Returns:
	*   - \p ATTR_OK - The attribute is successfully retrieved.
	*   - \p ATTR_NOT_FOUND - The attribute name is not found in the collection of attributes
	*     associated with this pf_Subprob_Module instance.
	*/
	int retrieveAttribute(string attrName, string& attrValue);

	/**
	* Removes the attribute, specified by \p attrName,
	* from the collection of attributes that are associated with this pf_Subprob_Module instance.
	*
	* Each attribute name must be unique within a given pf_Subprob_Module instance.
	*
	* Arbuments:
	*   - \p attrName - The name of the attribute to be removed.
	*
	* Returns:
	*   - \p ATTR_OK - The attribute is successfully removed.
	*   - \p ATTR_NOT_FOUND - The attribute name is not found in the collection of attributes
	*     associated with this pf_Subprob_Module instance.
	*/
	int removeAttribute(string attrName);

	/**
	* Sets the collection of attributes for this pf_Subprob_Module instance. Each attribute
	* in the collection must have a unique attribute name. TBD: It should check for this.
	*
	* If any attributes are already associated with this pf_Subprob_Module instance, those
	* attributes are removed before the new collection of attributes is assigned.
	*
	* Arguments:
	*   - \p attributes - A vector of attribute name/value pairs that is to be set as the
	*     collection of attributes for this pf_Subprob_Module instance.
	*/
	void setAttributes(vector<pair<string, string>> attributes);

	/**
	* Gets the collection of attributes that is associated with this pf_Subprob_Module instance.
	*
	* Returns:
	*   - A vector of pairs of strings, where the first string in a pair is an attribute name, and
	*     the second string in a pair is an attribute value.
	*/
	vector<pair<string, string>> getAttributes();

	/**
	* Clears the collection of attributes that is associated with this pf_Subprob_Module instance.
	* If no attributes are associated with this pf_Subprob_Module instance, this method has no effect.
	*/
	void clearAttributes();

	/**
	* Adds the specified pf_DataCollection_Module instance to this pf_Subprob_Module instance.
	* Each pf_DataCollection_Module instance must have a unique ID
	* within a given pf_Subprob_Module instance.
	*
	* Arguments:
	*   - \p dataCollection_ptr - A pointer to the pf_DataCollection_Module instance
	*     that is to be added to this pf_Subprob_Module instance.
	*
	* Returns:
	*   - \p DATA_OK - The pf_DataCollection_Module instance is added successfully.
	*   - \p DATA_EXISTS - The pf_DataCollection_Module instance could not be added because
	*     a pf_DataCollection_Module instance with the same ID already exists in the collection
	*     of pf_DataCollection_Module instances within this pf_Subprob_Module instance.
	*/
	int addDataCollection(pf_DataCollection_Module* dataCollection_ptr);

	/**
	* Retrieves the pf_DataCollection_Module instance that has the specified ID from
	* the collection of pf_DataCollection_Module instances associated with this pf_Subprob_Module instance.
	*
	* The retrieved pf_DataCollection_Module pointer is placed in the \p retrievedDataCollection_ptr
	* variable, which is passed by reference.
	*
	* Arguments:
	*   - \p id - The ID of the pf_DataCollection_Module instance that is to be retrieved.
	*   - \p retrievedDataCollection_ptr - A reference to a pointer to a pf_DataCollection_Module.
	*     That pointer is assigned the address of the retrieved pf_DataCollection_Module instance.
	*     Thus, after a call to this method, the referenced pointer in the caller is pointing to
	*     the retrieved pf_DataCollection_Module instance, if it is found. If the
	*     pf_DataCollection_Module instance is not found, this pointer is
	*     not modified in the caller.
	*
	* Returns:
	*   - \p DATA_OK - The pf_DataCollection_Module instance is successfully retrieved.
	*   - \p DATA_NOT_FOUND - The ID is not found in the collection of pf_DataCollection_Module instances
	*     associated with this pf_Subprob_Module instance.
	*/
	int retrieveDataCollection(unsigned long long id, pf_DataCollection_Module*& retrievedDataCollection_ptr);

	/**
	* Removes the pf_DataCollection_Module instance specified by \p id from the set of
	* pf_DataCollection_Module instances currently associated with this pf_Subprob_Module instance.
	*
	* Normally, there should be at most one pf_DataCollection_Module instance associated with this
	* pf_Subprob_Module instance that has the specified \p id. However, if multiple
	* such instances are found, they are all removed from this pf_Subprob_Module instance.
	*
	* Arguments:
	*   - \p id - The ID of the pf_DataCollection_Module instance to be removed.
	*   - \p deleteDataCollection - If true, this indicates to delete the actual
	*     pf_DataCollection_Module instance, in addition to removing its pointer from
	*     the collection of pointers (m_DataCollections) associated with this pf_Subprob_Module
	*     instance. If false, this indicates to simply remove the pf_DataCollection_Module pointer
	*     from the collection of pointers (m_DataCollections) associated with this pf_Subprob_Module
	*     instance.
	*
	* Returns:
	*   - \p DATA_OK - The specified ID is found in the collection of pf_DataCollection_Module 
	*      instances associated with this pf_Subprob_Module instance, and that
	*      instance is successfully removed.
	*   - \p DATA_NOT_FOUND - The specified ID is not found in the collection of pf_DataCollection_Module 
	*      instances associated with this pf_Subprob_Module instance. No action is taken.
	*/
	int removeDataCollection(unsigned long long id, bool deleteDataCollection);

	/**
	* Sets the collection of pf_DataCollection_Module instances for this pf_Subprob_Module instance to \p dataCollections.
	* Each pf_DataCollection_Module instance in \p dataCollections must have a unique ID. TBD: Code should verify this.
	*
	* Arguments:
	*   - \p dataCollections - A vector of pointers to pf_DataCollection_Module instances that will
	*     become the collection of pf_DataCollection_Module instances associated with this
	*     pf_Subprob_Module instance.
	*/
	void setDataCollections(vector<pf_DataCollection_Module*> dataCollections);

	/**
	* Gets the collection of pf_DataCollection_Module instances that is associated with this pf_Subprob_Module instance.
	*/
	vector<pf_DataCollection_Module*>  getDataCollections();

	/**
	* Clears the collection of pf_DataCollection_Module instances that is associated with this pf_Subprob_Module.
	*/
	void clearDataCollections();

	/**
	* Sets the Subproblem Zimpl source code for this pf_Subprob_Module instance to \p subprob.
	*
	* Arguments:
	*   - \p subprob - A string containing the Zimple source code that will be the MILP subproblem
	*     code for this pf_Subprob_Module instance.
	*
	*/
	void setSubprobSourceCode(string subprob);

	/**
	* Returns the Zimpl subproblem source code for this pf_Subprob_Module instance.
	*
	* Returns:
	*   - A string containing the Zimple subproblem source code for this pf_Subprob_Module instance.
	*/
	string getSubprobSourceCode();

	/**
	* Sets the Subproblem Zimpl source code file name (possibly including the file path)
	* for this pf_Subprob_Module instance to \p subprobFile.
	*
	* Arguments:
	*   - \p subprobFile - A string containing the Zimple source code file name (and optionally
	*     path) that contains the MILP subproblem source
	*     code for this pf_Subprob_Module instance.
	*
	*/
	void setSubprobSourceCodeFile(string subprobFile);

	/**
	* Returns the Zimpl subproblem source code file name (and optionally path) for this pf_Subprob_Module instance.
	*
	* Returns:
	*   - A string containing the Zimple subproblem source code file name (and optionally path) 
	*     for this pf_Subprob_Module instance.
	*/
	string getSubprobSourceCodeFile();


	/**
	* Adds a price variable to the collection of price variables encapsulated by this pf_Subprob_Module.
	* The price variable is associated with the RMP Service and RMP ID that published this pf_Subprob_Module.
	*
	* Arguments:
	*   - \p price - A price for the RMP Service and RMP ID that published this pf_Subprob_Module.
	*
	* Returns:
	*   - \p DATA_OK - The price is added successfully.
	*   - \p DATA_EXISTS - The price could not be added because the price ID
	*     already exists in the collection of prices for this pf_Subprob_Module instance.
	*/
	int addReducedCostVar(pfVar_ns::reducedCostVar price);

	/**
	* Sets the collection of price variables encapsulated by this pf_Subprob_Module instance.
	* The collection of price variables is associated with the RMP Service and RMP ID that published this pf_Subprob_Module.
	*
	* Arguments:
	*   - \p prices - The set of price variables for the RMP Service and RMP ID that published this pf_Subprob_Module.
	*/
	void setReducedCosts(pfVar_ns::reducedCostVars prices);

	/**
	* Gets the collection of price variables encapsulated by this pf_Subprob_Module instance.
	* The collection of price variables is associated with the RMP Service and RMP ID that published this pf_Subprob_Module.
	*
	* Returns:
	*   - \p prices - The collection of price variables for the RMP Service and RMP ID that published this pf_Subprob_Module.
	*/
	pfVar_ns::subprobSolutionVars getReducedCosts();

	/**
	* Clears the collection of cost variables that is encapsulated by this pf_Rmp_Module instance.
	*/
	void clearReducedCosts();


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
	* Publishes this pf_Subprob_Module. The published module is received by the Subprob
	* Service specified by the m_Recipient member.
	*
	* Arguments:
	*   - \p dataWriter_ptr - A pointer to a DDS Datawriter instance that has been
	*     narrowed to a Data Writer for a pf_Subprob_Module. This Data Writer pointer must
	*     be set up correctly. See the example code in the PlasticFog dev guide.
	*/
	int publish(pfMessenger::SUBPROB_MODULEDataWriter_var subprobDataWriter);

};

