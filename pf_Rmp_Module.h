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

// PlasticFog includes
#include <mutex>

#include "pf_Globals.h"
#include "pf_Graph.h"
#include "pf_Commands.h"
#include "pf_DataCollection_Module.h"
#include "pf_Module.h"
#include "pf_Subprob_Writer.h"

class pf_Graph;

/**
* pf_Rmp_Module encapsulates the definition of a restricted master problem (RMP). 
* 
* pf_RmpService_Solver_Manager is a friend class. This is because a pf_RmpService_Solver_Manager
* treats a pf_Rmp_Module instance as a data struct that holds the state of a solve operation,
* even though other classes treat a pf_Rmp_Module as a normal object that hides its private data.
* A pf_RmpService_Solver_Manager can manage a set of pf_Rmp_Module instances which represent solve
* operations in various states: solved, ready to be solved, paused, etc. And the pf_RmpService_Solver_Manager
* can switch between these solver states as it is directed to do so by the app.
*/
class pf_Rmp_Module : public pf_Module
{
public:

	/**
	* A structure that includes the source code for a subproblem (or other
	* data file), along with the file name, and the ID of the subproblem.
	*/
	struct assocSubprobFile
	{
		unsigned long long subprobId;
		string fileContent;
		string fileName;
	};

private:

	friend class pf_RmpService_Solver_Manager;
	friend class pf_RmpService_Rmp_Listener;
	friend class pf_ReducedCosts;
	friend class pf_DecompApp;

	/**
	* The Subprob datawriter that will be used to publish prices to the subproblems.
	*/
	pfMessenger::REDUCED_COSTSDataWriter_var m_ReducedCosts_DataWriter;

	/**
	* The ID of the recipient that should receive this pf_Rmp_Module
	* when it is published.
	*/
	unsigned long long m_Recipient = 0;

	/**
	* The ID of the service that should receive the results after this RMP
	* is solved.
	*/
	unsigned long long m_ResultsDest = 0;

	/**
	* The ID of this pf_Rmp_Module.
	*/
	unsigned long long m_Id = 0;

	/**
	* The RMP-to-subprob iteration counter. This is used to assure that
	* prices and costs are exchanged correctly between the RMP and each
	* of the subprobs.
	*/
	unsigned int m_IterCount = 0;

	/**
	* The maximum allowed RMP-to-subprob iteration counter before halting
	* the solve, and accepting the current decision variables as the result.
	* 
	* A document sets it per master binding as solver.limits.pricingCallCeiling
	* (perServiceId, else the binding, else the model's limits). The builder
	* stamps the resolved value on the master's module as the attribute
	* pf.limits.pricingCallCeiling, the listener ingests it with the module's
	* other attributes (pf_RmpService_Rmp_Listener), and the solver manager
	* applies it through setMaxIterCount() when it adopts the module, before any
	* solve. A module that carries no such attribute keeps this default.
	*/
	unsigned int m_MaxIterCount = 10000;

	/**
	* Latched by admitPricingRound() the first time a round
	* is refused at the ceiling above. Read by the solver manager, which then
	* ends the campaign at a named terminal (a limit at a root, a named failure
	* at a mid) instead of letting DIP price on without its children.
	*/
	bool m_PricingCeilingReached = false;

	/**
	* The states the that pf_RmpService_Solver_Manager can be in.
	*/
	pfSolver_ns::solverStates m_RmpSolverState = pfSolver_ns::st_NONE;

	/**
	* The sources for each of the subproblems associated with this RMP, along with
	* the file names for those sources, and the IDs of the related subproblems.
	*/
	vector <assocSubprobFile> m_AssocSubprobFiles;

	/**
	* For each subproblem associated with this RMP (the first entry), the second entry indicates:
	*
	*  -  1: The subproblem has returned costs for the current iteration of the RMP-subprob cycle.
	*  -  0: The subproblem has NOT yet returned costs for the current iteration of the RMP-subprob cycle.
	*  - -1: The subproblem should be ignored if/when it returns costs for the current iteration of the RMP-subprob cycle.
	*/
	std::vector <pair<unsigned long long, int>> m_AssocSubprobsResponse;

	/**
	* The number of associated subprobs that have not yet responded after the RMP
	* published prices. Initially, there are no subprobs that have not yet responded,
	* since the subprobs have not yet even been invoked.
	*/
	unsigned int m_NumAssocSubprobsLeft = 0;

	/**
	* The optional version of this pf_Rmp_Module.
	*/
	string m_Version = "none";

	/**
	* Specifies whether or not this RMP is also the subproblem of a higher
	* level RMP.
	* 
	* TBD: When implementing multi-level hierarchy, this should be passed
	* on as an attribute in the IDL and then handled in the solver mgr.
	*/
	bool m_IsSubprob = false;

	/**
	* An optional flag that indicates whether or not this pf_Rmp_Module has been
	* processed. It is possible that an unprocessed pf_Rmp_Module could be
	* published to an Overall Problem Service or a Processor Service, and that it might be
	* necessary to differentiate it from a processed version that is later published to
	* the PlasticFog service that will actually utilize the pf_Rmp_Module.
	*/
	bool m_IsProcessed = false;

	/**
	* The optional collection of pf_Command's that are associated with this pf_Rmp_Module.
	* These commands typically attach user-defined actions that should be performed by
	* the RMP Service when it receives this pf_Rmp_Module.
	*/
	pf_Commands m_Commands;

	/**
	* The Zimpl source code for the RMP that is encapsulated by this pf_Rmp_Module.
	*/
	string m_RmpSourceCode = "";

	/**
	* The Zimpl source code file (optionally including path) for the RMP that is 
	* encapsulated by this pf_Rmp_Module.
	*/
	string m_RmpSourceCodeFile = "";

	/**
	* In the case where this RMP is also a subproblem of a higher-level RMP (m_IsSubprob=true),
	* this is the Zimpl source code for the MILP subproblem that is encapsulated by this pf_Rmp_Module instance.
	*/
	string m_SubprobSourceCode = "";

	/**
	* In the case where this RMP is also a subproblem of a higher-level RMP (m_IsSubprob=true),
	* this is the collection of RMP Service IDs where the parent RMPs associated with this pf_Rmp_Module instance
	* are hosted. Typically there will only be one RMP associated with a pf_Rmp_Module instance if 
	* m_IsSubprob=true, but it is possible there could be more. And if m_IsSubprob=false, there will
	* be no RMPs associated with a pf_Rmp_Module instance.
	*/
	vector<unsigned long long> m_AssociatedRmpServices;

	/**
	* The collection of attributes that are associated with this pf_Rmp_Module.
	*/
	vector<pair<string, string>> m_Attributes;

	/**
	* The collection of pf_DataCollection_Module instances that are associated with this pf_Rmp_Module.
	*/
	vector<pf_DataCollection_Module*> m_DataCollections;

	/**
	* The collection of pairs of pf_Subprob_Module IDs and Subprob Service IDs (in that order) which specify the 
	* subproblems associated with this pf_Rmp_Module instance.
	*/
	vector<pair<unsigned long long, unsigned long long>> m_AssociatedSubprobs;

	/**
	* The collection of pairs of Subprob Service IDs and block numbers (in that order) for the
	* subproblems associated with this pf_Rmp_Module instance. This complements
	* m_AssociatedBlocksSubprobs, and allows optimized search on Subprob Service IDs
	* in order to find block numbers.
	*/
	std::unordered_map <unsigned long long, int> m_AssociatedSubprobsBlocks;

	/**
	* The collection of block numbers and 
	* pairs of pf_Subprob_Module IDs and Subprob Service IDs (in that order) for the
	* subproblems associated with this pf_Rmp_Module instance. This complements
	* m_AssociatedSubprobsBlocks, and allows optimized search on block numbers
	* in order to find Subprob Service IDs.
	*/
	std::unordered_map <int, pair<unsigned long long, unsigned long long>> m_AssociatedBlocksSubprobs;

	/**
	* A copy of m_AssociatedSubprobsBlocks taken once, at the start of a solve.
	*
	* Batch pricing routes an arriving cost reply to a per-block slot, and that
	* routing runs on an OpenDDS listener thread while the pricing thread is
	* inside DIP. The two association maps above are rebuilt by the RMP
	* listener when a new module arrives, so reading them from the listener
	* thread mid-solve would be a race. The snapshot is written once, under
	* m_AssociatedSnapshotMutex, before any pricing request goes out, and only
	* ever read afterwards.
	*/
	std::unordered_map <unsigned long long, int> m_AssociatedSubprobsBlocksSnapshot;
	mutable std::mutex m_AssociatedSnapshotMutex;

	/**
	* An alternative method of accessing the collection of pf_Subprob_Module IDs, Subprob Services IDs, and subprobVars structures,
	* indexed by the subprob service ID.
	* 
	* 	Using m_AssocSubprobsVars and m_AssocSubprobServicesVars:
	*
	*	subprobVars* aVar_ptr;
	*
	*	// Add m_AssocSubprobsVars entries
	*	m_AssocSubprobsVars.emplace(123, aVar_ptr);
	*
	*	// Add related m_AssocSubprobServicesVars entries
	*	for (auto sub_it = m_AssocSubprobsVars.begin(); sub_it != m_AssocSubprobsVars.end(); sub_it++)
	*	{
	*		m_AssocSubprobServicesVars.emplace(sub_it->second->subprobServiceId, sub_it->second);
	*	}
	*/
	pfVar_ns::assocSubprobServicesVars  m_AssocSubprobServicesVars;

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
	* DDS matches that indicate the Data Reader matches for this pf_Rmp_Module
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
	* The constructor for a pf_Rmp_Module.
	*/
	pf_Rmp_Module();

	/**
	* The destructor for a pf_Rmp_Module.
	*/
	~pf_Rmp_Module();

	/**
	* Return the pf_Module type (in this case a pf_Rmp_Module).
	*/
	pf_Module::modTypes getModuleType() override;


	/**
	* Sets the intended recipient of this pf_Rmp_Module instance. This is
	* the service that will receive this pf_Rmp_Module instance when it is published.
	*
	* Arguments:
	*   - \p id - The ID of the recipient, which is typically an RMP Service.
	*/
	void setRecipient(unsigned long long id);

	/**
	* Gets the intended recipient of this pf_Rmp_Module instance. This is
	* the service that will receive this pf_Rmp_Module instance when it is published.
	*
	* Returns:
	*   - The ID of the intended recipient, which is typically an RMP Service.
	*/
	unsigned long long getRecipient();

	/**
	* Sets the ID for this pf_Rmp_Module instance. This ID must be
	* unique among all entities of any type that are added to a pf_Graph instance.
	*
	* Arguments:
	*   - \p id - The ID to be assigned to this pf_Rmp_Module instance.
	*/
	void setId(unsigned long long id);

	/**
	* Gets the ID of this pf_Rmp_Module instance. This ID must be
	* unique among all entities of any type that are added to a pf_Graph instance.
	*
	* Returns:
	*   - The ID of this pf_Rmp_Module instance.
	*/
	unsigned long long getId();

	/**
	* Sets the current subprob service ID, if this message is from a subprob.
	*
	* Arguments:
	*   - \p id - The current subprob service ID, if this message is from a subprob.
	*/
	void setCurSubprobServiceId(unsigned long long id);

	/**
	* Gets the current subprob service ID, if this message is from a subprob.
	*
	* Returns:
	*   - The current subprob service ID, if this message is from a subprob.
	*/
	unsigned long long getCurSubprobServiceId();

	/**
	* Fills in m_AssociatedBlocksSubprobs based on m_AssociatedSubprobsBlocks.
	*
	* Returns:
	*   - true when every block association is resolved; otherwise false.
	*/
	bool genAssociatedBlocksSubprobs();

	/**
	* Sets the current subprob ID, if this message is from a subprob.
	*
	* Arguments:
	*   - \p id - The current subprob ID, if this message is from a subprob.
	*/
	void setCurSubprobId(unsigned long long id);

	/**
	* Gets the current subprob ID, if this message is from a subprob.
	*
	* Returns:
	*   - The current subprob ID, if this message is from a subprob.
	*/
	unsigned long long getCurSubprobId();

	/**
	* Sets the ID of the service that should receive the results after this RMP
	* is solved
	*
	* Arguments:
	*   - \p id - The ID of the service that should receive the results after this RMP
	*     is solved.
	*/
	void setResultsDest(unsigned long long id);

	/**
	* Gets the ID of the service that should receive the results after this RMP
	* is solved
	*
	* Returns:
	*   - The ID of the service that should receive the results after this RMP
	*     is solved.
	*/
	unsigned long long getResultsDest();
	
	/**
	* Sets a SUBPROB_MODULEDataWriter_var*.
	*/
	void setReducedCostsWriter(pfMessenger::REDUCED_COSTSDataWriter_var* reducedCostsDataWriter_ptr);

	/**
	* Gets a SUBPROB_MODULEDataWriter_var*.
	*/
	pfMessenger::REDUCED_COSTSDataWriter_var getReducedCostsWriter();

	/**
	* THE REPAIR BEFORE THE SUBMISSION. A pair repair deletes this service's REDUCED_COSTS writer and creates it again
	* (pf_DecompApp's recreate()), and the fresh one would be stored in the module of the campaign that repaired -- nowhere
	* else. The module listener hands ITS copy, made when the service started, to every later module, so the next
	* submission's module would carry the DELETED writer: nothing would match, the re-creation would be refused, the submission
	* would end in error. The fresh writer is filed here, and every holder that outlives a campaign asks here first:
	* the listener before it hands a module its writer, the writer's own wrapper.
	*   noteRecreatedReducedCostsWriter()  files the fresh writer; returns how many re-creations this process has made
	*   recreatedReducedCostsWriter(out)   the latest one into `out` and that count; 0 (and `out` untouched) when none
	*/
	static unsigned long noteRecreatedReducedCostsWriter(pfMessenger::REDUCED_COSTSDataWriter_ptr fresh);
	static unsigned long recreatedReducedCostsWriter(pfMessenger::REDUCED_COSTSDataWriter_var& out);

	/**
	* Sets the iteration count for this solver iteration.
	*
	* Arguments:
	*   - \p iterCount - The 1-based count of RMP-subprob iteration cycles during this solve process.
	*/
	void setIterCount(unsigned int iterCount);

	/**
	* Gets the iteration count for this solver iteration.
	*
	* Returns:
	*   - The 1-based count of RMP-subprob iteration cycles during this solve process.
	*/
	unsigned int getIterCount();

	/**
	* Sets the maximum iteration count for this solve operation.
	*
	* Arguments:
	*   - \p iterCount - The 1-based maximum allowed number of RMP-subprob iteration cycles during this solve operation.
	*/
	void setMaxIterCount(unsigned int maxIterCount);

	/**
	* Gets the maximum iteration count for this solve operation.
	*
	* Returns:
	*   - The 1-based maximum allowed number of RMP-subprob iteration cycles during this solve operation.
	*/
	unsigned int getMaxIterCount();

	/**
	* THE CEILING'S GUARD: true while getIterCount() <=
	* getMaxIterCount() (the manager's max_iters_not_reached); the
	* first refusal latches pricingCeilingReached().
	*/
	bool admitPricingRound();
	bool pricingCeilingReached() const;

	/** "ceiling=<max>; iteration=<count>" -- the named terminal's detail. */
	std::string pricingCeilingDetail() const;

	/**
	* Takes the solve-start snapshot of m_AssociatedSubprobsBlocks. Call once,
	* before the first pricing request of a solve.
	*/
	void snapshotAssociatedSubprobsBlocks();

	/**
	* Returns a copy of the solve-start snapshot. Safe from any thread.
	*/
	std::unordered_map <unsigned long long, int> getAssociatedSubprobsBlocksSnapshot() const;

	/**
	* Sets the flag that indicates whether or not this RMP is also serving as a subproblem
	* for a higher-level RMP. 
	*
	* Arguments:
	*   - \p isSubprob - Specifies whether or not this RMP is also serving as a subproblem
	*     for a higher-level RMP.
	*/
	void setIsSubprob(bool isSubprob);

	/**
	* Gets the flag that indicates whether or not this RMP is also serving as a subproblem
	* for a higher-level RMP.
	*
	* Returns:
	*   - The flag that indicates whether or not this RMP is also serving as a subproblem
	*     for a higher-level RMP.
	*/
	bool getIsSubprob();

	/**
	* Sets the version for this pf_Rmp_Module instance. The version can be any
	* application-specific string.
	*
	* Arguments:
	*   - \p version - The version to be assigned to this pf_Rmp_Module. instance
	*/
	void setVersion(string version);

	/**
	* Gets the version of this pf_Rmp_Module instance. The version can be any
	* application-specific string.
	*
	* Returns:
	*   - The version of this pf_Rmp_Module instance.
	*/
	string getVersion();

	/**
	* Sets the processed flag for this pf_Rmp_Module instance. If set this to false, it
	* indicates that the pf_Rmp_Module instance has not yet been processed by an
	* OverallProblem Service or a Processor Service.
	*
	* Currently, this flag is not used. It may be used
	* in the future when individual pf_Rmp_Module instances are transferred to Processor
	* Services, and it is necessary to distinguish between unprocessed instances (which
	* are subscribed to by Processor Services) and processed instances (which are subscribed
	* by other PlasticFog Services).
	* 
	* Arguments:
	*   - \p processed - Specifies whether or not this pf_Rmp_Module has been processed by an
	*     OverallProblem Service or a Processor Service.
	*/
	void setProcessed(bool processed);

	/**
	* Gets the processed flag for this pf_Rmp_Module instance. If this flag is false, it
	* indicates that the pf_Rmp_Module instance has not yet been processed by an
	* OverallProblem Service of a Processor Service.
	*
	* Currently, this flag is not used. It may be used
	* in the future when individual pf_Rmp_Module instances are transferred to Processor
	* Services, and it is necessary to distinguish between unprocessed instances (which
	* are subscribed to by Processor Services) and processed instances (which are subscribed
	* by other PlasticFog Services).
	* 
	* Returns:
	*   - A boolean value indicating whether or not this pf_Rmp_Module has been processed by an
	*     OverallProblem Service or a Processor Service.
	*/
	bool getProcessed();

	/**
	* Sets the pf_Commands instance for this pf_Rmp_Module instance. A pf_Commands instance
	* contains a collection of 0 or more pf_Command instances. These are optional commands
	* that can be used to perform actions at the destination node, potentially 
	* user-defined actions that are executed by the user's app. For example, a command might instruct the
	* recipient to simply store a pf_Rmp_Module's content without running the solver at this time.
	* 
	* Note: Typically, the app should add all desired pf_Command instances to the pf_Commands instance 
	* prior to setting the pf_Commands instance for this pf_Rmp_Module instance. 
	* 
	* Arguments:
	*   - \p commands - The pf_Commands instance to be set as the collection of pf_Command instances for 
	*     this pf_Rmp_Module instance.
	*/
	void setCommands(pf_Commands commands);

	/**
	* Gets the pf_Commands instance for this pf_Rmp_Module instance. A pf_Commands instance
	* contains a collection of 0 or more pf_Command instances. These are optional commands
	* that can be used to perform actions at the destination node, potentially
	* user-defined actions that are executed by the user's app. For example, a command might instruct the
	* recipient to simply store a pf_Rmp_Module's content without running the solver at this time.
	* 
	* Returns:
	*   - The pf_Commands instance for this pf_Rmp_Module instance.
	*/
	pf_Commands getCommands();

	/**
	* Adds the specified attribute to this pf_Rmp_Module instance. Each attribute name
	* must be unique within a given pf_Rmp_Module instance. 
	* 
	* Arguments:
	*   - \p attrName - The name of the attribute to be added.
	*   - \p attrValue - The value of the attribute to be added.
	*
	* Returns:
	*   - \p ATTR_OK - The attribute is added successfully.
	*   - \p ATTR_EXISTS - The attribute could not be added because the attribute
	*     name already exists in this pf_Rmp_Module instance.
	*/
	int addAttribute(string attrName, string attrValue);

	/**
	* Retrieves the attribute value for the specified attribute name from the collection
	* of attributes that are associated with this pf_Rmp_Module instance. Each attribute name
	* must be unique within a given pf_Rmp_Module instance.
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
	*     associated with this pf_Rmp_Module instance.
	*/
	int retrieveAttribute(string attrName, string& attrValue);

	/**
	* Removes the attribute, specified by \p attrName,
	* from the collection of attributes that are associated with this pf_Rmp_Module instance.
	*
    * Each attribute name must be unique within a given pf_Rmp_Module instance.
	*
	* Arbuments:
	*   - \p attrName - The name of the attribute to be removed.
	*
	* Returns:
	*   - \p ATTR_OK - The attribute is successfully removed.
	*   - \p ATTR_NOT_FOUND - The attribute name is not found in the collection of attributes
	*     associated with this pf_Rmp_Module instance.
	*/
	int removeAttribute(string attrName);

	/**
	* Sets the collection of attributes for this pf_Rmp_Module instance. Each attribute
	* in the collection must have a unique attribute name, although this method does not verify that
	* this is the case. TBD: It should check for this.
	*
	* If any attributes are already associated with this pf_Rmp_Module instance, those 
	* attributes are removed before the new collection of attributes is assigned.
	* 
	* Arguments:
	*   - \p attributes - A vector of attribute name/value pairs that is to be set as the 
	*     collection of attributes for this pf_Rmp_Module instance.
	*/
	void setAttributes(vector<pair<string, string>> attributes);

	/**
	* Gets the collection of attributes that is associated with this pf_Rmp_Module instance.
	* 
	* Returns:
	*   - A vector of pairs of strings, where the first string in a pair is an attribute name, and
	*     the second string in a pair is an attribute value.
	*/
	vector<pair<string, string>> getAttributes();

	/**
	* Clears the collection of attributes that is associated with this pf_Rmp_Module instance.
	* If no attributes are associated with this pf_Rmp_Module instance, this method has no effect.
	*/
	void clearAttributes();

	/**
	* Adds the specified pf_DataCollection_Module instance to this pf_Rmp_Module instance.
	* Each pf_DataCollection_Module instance must have a unique ID
	* within a given pf_Rmp_Module instance. 
	* 
	* Arguments:
	*   - \p dataCollection_ptr - A pointer to the pf_DataCollection_Module instance
	*     that is to be added to this pf_Rmp_Module instance.
	*
	* Returns:
	*   - \p DATA_OK - The pf_DataCollection_Module instance is added successfully.
	*   - \p DATA_EXISTS - The pf_DataCollection_Module instance could not be added because 
	*     a pf_DataCollection_Module instance with the same ID already exists in the collection
	*     of pf_DataCollection_Module instances within this pf_Rmp_Module instance.
	*/
	int addDataCollection(pf_DataCollection_Module* dataCollection_ptr);

	/**
	* Retrieves the pf_DataCollection_Module instance that has the specified ID from
	* the collection of pf_DataCollection_Module instances associated with this pf_Rmp_Module instance.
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
	*     pf_DataCollection_Module instance is not found, this referenced pointer is 
	*     not modified in the caller.
	* 
	* Returns:
	*   - \p DATA_OK - The pf_DataCollection_Module instance is successfully retrieved.
	*   - \p DATA_NOT_FOUND - The ID is not found in the collection of pf_DataCollection_Module instances
	*     associated with this pf_Rmp_Module instance.
	*/
	int retrieveDataCollection(unsigned long long id, pf_DataCollection_Module*& retrievedDataCollection_ptr);

	/**
	* Removes the pf_DataCollection_Module instance specified by \p id from the set of
	* pf_DataCollection_Module instances currently associated with this pf_Rmp_Module instance.
	*
	* Normally, there should be at most one pf_DataCollection_Module instance associated with this
	* pf_Rmp_Module instance that has the specified \p id. However, if multiple
	* such instances are found, they are all removed from this pf_Rmp_Module instance.
	*
	* Arguments:
	*   - \p id - The ID of the pf_DataCollection_Module to be removed.
	*   - \p deleteDataCollection - If true, this indicates to delete the actual
	*     pf_DataCollection_Module instance, in addition to removing its pointer from 
	*     the collection of pointers (m_DataCollections) associated with this pf_Rmp_Module
	*     instance. If false, this indicates to simply remove the pf_DataCollection_Module pointer from
	*     this pf_Rmp_Module instance.
	* 
	* Returns:
	*   - \p DATA_OK - The specified data collection is found in the set of data collections associated with this subproblem module, and it is successfully removed.
	*   - \p DATA_NOT_FOUND - The specified data collection is not found in the set of data collections associated with this subproblem module. No action is taken.
	*/
	int removeDataCollection(unsigned long long id, bool deleteDataCollection = false);

	/**
	* Sets the collection of pf_DataCollection_Module instances for this pf_Rmp_Module instance to \p dataCollections.
	* Each pf_DataCollection_Module instance in \p dataCollections must have a unique ID. TBD: Code should verify this.
	* 
	* Arguments:
	*   - \p dataCollections - A vector of pointers to pf_DataCollection_Module instances that will
	*     become the collection of pf_DataCollection_Module instances associated with this
	*     pf_Rmp_Module instance.
	*/
	void setDataCollections(vector<pf_DataCollection_Module*> dataCollections);

	/**
	* Gets the collection of pf_DataCollection_Module instances that is associated with this pf_Rmp_Module instance.
	*/
	vector<pf_DataCollection_Module*>  getDataCollections();

	/**
	* Clears the collection of pf_DataCollection_Module instances that is associated with this pf_Rmp_Module.
	*/
	void clearDataCollections();

	/**
	* Sets the RMP Zimpl source code for this pf_Rmp_Module instance to \p rmpSourceCode.
	* 
	* Arguments:
	*   - \p rmpSourceCode - A string containing the Zimple source code that will become the RMP
	*     for this pf_Rmp_Module instance.
	*
	*/
	void setRmpSourceCode(string rmpSourceCode);

	/**
	* Gets the Zimpl subproblem source code for this pf_Rmp_Module instance.
	* 
	* Returns:
	*   - A string containing the Zimple source code for this pf_Rmp_Module instance.
	*/
	string getRmpSourceCode();

	/**
	* Sets the RMP Zimpl source code file (optionally including the file path)
	* for this pf_Rmp_Module instance to \p rmpSourceCodeFile.
	*
	* Arguments:
	*   - \p rmpSourceCodeFile - A string containing the Zimple source code file name 
	*     (optionally including the path) that will become the RMP
	*     for this pf_Rmp_Module instance.
	*
	*/
	void setRmpSourceCodeFile(string rmpSourceCodeFile);

	/**
	* Gets the Zimpl subproblem source code for this pf_Rmp_Module instance.
	*
	* Returns:
	*   - A string containing the Zimple source code for this pf_Rmp_Module instance.
	*/
	string getRmpSourceCodeFile();

	/**
	* In the case where this RMP is also a subproblem of a higher-level RMP (m_IsSubprob=true),
	* this method sets the Subproblem Zimpl source code for this pf_Rmp_Module instance to \p subprob.
	*
	* Arguments:
	*   - \p subprob - A string containing the Zimple source code that will be the MILP subproblem
	*     code for this pf_Rmp_Module instance, when it is acting as a subproblem for a higher-level RMP.
	*/
	void setSubprobSourceCode(string subprob);

	/**
	* In the case where this RMP is also a subproblem of a higher-level RMP (m_IsSubprob=true),
	* this method returns the Zimpl subproblem source code for this pf_Rmp_Module instance.
	*
	* Returns:
	*   - A string containing the Zimple subproblem source code for this pf_Rmp_Module instance,
	*     when it is acting as a subproblem for a higher-level RMP.
	*/
	string getSubprobSourceCode();

	/**
	* Adds the specified pf_Subprob_Module ID and Subprob Service ID pair to the collection of 
	* subproblems associated with this pf_Rmp_Module instance. Each Subprob Service ID must be
	* unique among all entities of any type that are added to the pf_Graph instance
	*
	* Arguments:
	*   - \p subprobId - The ID of a pf_Subprob_Module instance that will be added (if possible)
	*     to the collection of pf_Subprob_Module - Subprob Service pairs that are associated 
	*     with this pf_Rmp_Module.
	*   - \p serviceId - The ID of a Subprob Service that will host the pf_Subprob_Module 
	*     instance specified by \p subprobId.
	*
	* Returns:
	*   - \p SUBPROB_OK - The Subprob Service ID, and associated pf_Subprob_Module instance,
	*     were added successfully.
	*   - \p SUBPROB_EXISTS - The Subprob Service ID could not be added because it
	*     already exists. Nothing is added to the collection of subproblems that are associated 
	*     with this pf_Rmp_Module.
	*/
	int addAssociatedSubprobService
	(
		unsigned long long subprobId,
		unsigned long long serviceId
	);

	/**
	* Retrieves the Subprob Service IDs that are associated with the passed pf_Subprob_Module ID.
	* These are all the hosts that are currently setup in this pf_Rmp_Module to host that
	* pf_Subprob_Module.
	* 
	* Arguments:
	*   - \p subprobId - The ID of a pf_Subprob_Module for which the Subprob Service IDs are to be retrieved. 
	*
	* Returns:
	*   - The collection of Subprob Service IDs that are associated with the passed pf_Subprob_Module ID.
	*/
	vector< unsigned long long > retrieveAssociatedSubprobServices(unsigned long long subprobId);

	/**
	* Removes the pf_Subprob_Module ID, specified by \p subprobId,
	* from the collection of pf_Subprob_Module IDs that are associated with this pf_Rmp_Module instance.
	*
	* There should be at most one pf_Subprob_Module ID with the value specified by \p subprobId within the collection
	* of pf_Subprob_Module ID in this pf_Rmp_Module instance. After a single ID is removed, this method completes.
	* 
	* Arguments:
	*   - \p subprobId - The ID of a Subprob Service to be removed.
	*
	* Returns:
	*   - \p SUBPROB_OK - The pf_Subprob_Module ID is successfully removed.
	*   - \p SUBPROB_NOT_FOUND - The pf_Subprob_Module ID is not found in the collection of pf_Subprob_Module IDs
	*     associated with this pf_Rmp_Module instance.
	*/
	int removeAssociatedSubprobService(unsigned long long subprobId);

	/**
	* Sets the collection of Subprob Service IDs for this pf_Rmp_Module instance. Each Subprob Service ID
	* in the collection must be unique among all entities added to a pf_Graph.
	*
	* If any Subprob Service IDs are already associated with this pf_Rmp_Module instance, 
	* those Subprob Service IDs are removed before the new collection of
	* Subprob Service IDs is assigned.
	* 
	* Arguments:
	*   - \p subprobIds - A vector of Subprob Service IDs that will become the collection of
	*     Subprob Service IDs for this pf_Rmp_Module.
	*/
	void setAssociatedSubprobServices(vector<pair<unsigned long long, unsigned long long>> subprobs);

	/**
	* Gets the collection of Subprob Service IDs associated with this pf_Rmp_Module instance.
	* 
	* Returns:
	*   - The collection of Subprob Service IDs that are associated with this pf_Rmp_Module instance.
	*/
	vector<pair<unsigned long long, unsigned long long>> getAssociatedSubprobServices();

	/**
	* Clears the collection of Subprob Service IDs that are associated with this pf_Rmp_Module instance.
	* If no Subprob Service IDs are associated with this pf_Rmp_Module instance, this method has no effect.
	*/
	void clearAssociatedSubprobServices();

	/**
	* Adds the specified assocSubprobFile to the collection m_AssocSubprobFiles
	* in this pf_Rmp_Module instance. m_AssocSubprobFiles specifies the subproblem
	* files (including the Zimpl source code file and any .data files) for each
	* subproblem associated with this RMP. The Subprob Service ID within each assocSubprobFile
	* must be unique within m_AssocSubprobFiles. 
	*
	* Arguments:
	*   - \p assocSubprobFile - The struct that defines one file associated with
	*     a specified subproblem ID.
	*
	* Returns:
	*   - \p SUBPROB_OK - The assocSubprobFile is added successfully.
	*   - \p SUBPROB_EXISTS - The assocSubprobFile could not be added because the
	*     subproblem ID that it contains already exists within m_AssocSubprobFiles. 
	*     Nothing is added to m_AssocSubprobFiles.
	*/
	int addAssociatedSubprobFile(assocSubprobFile file);

	/**
	* Retrieves the assocSubprobFile within m_AssocSubprobFiles that specifies the 
	* pf_Subprob_Module ID that matches the argument.
	*
	* Arguments:
	*   - \p subprobId - The ID of a pf_Subprob_Module for which the assocSubprobFile is to be retrieved.
	*
	* Returns:
	*   - The collection of assocSubprobFile's that are associated with the passed pf_Subprob_Module ID.
	*     There should be at most one assocSubprobFile in this collection.
	*/
	vector<assocSubprobFile> retrieveAssociatedSubprobFile(unsigned long long subprobId);

	/**
	* Removes the assocSubprobFile specified by \p subprobId
	* from m_AssocSubprobFiles.
	*
	* There should be at most one assocSubprobFile which specifies the \p subprobId within m_AssocSubprobFiles.
	* After the first such instance of an assocSubprobFile removed, this method completes.
	*
	* Arguments:
	*   - \p subprobId - The ID of the assocSubprobFile to be removed from m_AssocSubprobFiles.
	*
	* Returns:
	*   - \p SUBPROB_OK - The assocSubprobFile is successfully removed.
	*   - \p SUBPROB_NOT_FOUND - The assocSubprobFile is not found.
	*/
	int removeAssociatedSubprobFile(unsigned long long subprobId);

	/**
	* Sets the collection of assocSubprobFile's within m_AssocSubprobFiles. 
	*
	* If any assocSubprobFile's are already associated with this pf_Rmp_Module instance
	* (within m_AssocSubprobFiles),
	* those assocSubprobFile's are removed before the new collection of
	* assocSubprobFile's is assigned.
	*
	* Arguments:
	*   - \p files - A vector of assocSubprobFile's that will become the collection of
	*     assocSubprobFile's for this pf_Rmp_Module (stored in m_AssocSubprobFiles).
	*/
	void setAssociatedSubprobFiles(vector<assocSubprobFile> files);

	/**
	* Gets the collection of assocSubprobFile's associated with this pf_Rmp_Module instance
	* (which is stored in m_AssocSubprobFiles).
	*
	* Returns:
	*   - The collection of assocSubprobFile's that are associated with this pf_Rmp_Module instance.
	*/
	vector<assocSubprobFile> getAssociatedSubprobFiles();

	/**
	* Clears the collection of assocSubprobFile's that are associated with this pf_Rmp_Module instance.
	* If no assocSubprobFile's are associated with this pf_Rmp_Module instance, this method has no effect.
	*/
	void clearAssociatedSubprobFiles();

	/**
	* In the case where this RMP is also a subproblem of a higher-level RMP (m_IsSubprob=true),
	* this method adds the specified RMP Service ID to the collection of RMP Service IDs associated
	* with this pf_Rmp_Module instance. Each ID must be unique within a given pf_Rmp_Module instance.
	*
	* Arguments:
	*   - \p rmpServiceId - The ID of an RMP Service that will host a pf_Rmp_Module
	*     instance associated with this pf_Subprob_Module instance. This ID will be added
	*     (if possible) to the collection of RMP Service IDs associated with this pf_Subprob_Module.
	*
	* Returns:
	*   - \p RMP_OK - The pf_Rmp_Module ID is added successfully.
	*   - \p RMP_EXISTS - The pf_Rmp_Module ID could not be added because it
	*     already exists.
	*/
	int addAssociatedRmpService(unsigned long long rmpServiceId);

	/**
	* In the case where this RMP is also a subproblem of a higher-level RMP (m_IsSubprob=true),
	* this method retrieves an RMP Service ID from the collection of RMP Service IDs that
	* are associated with this pf_Rmp_Module instance. Each RMP Service ID
	* must be unique within a given pf_Rmp_Module instance.
	*
	* NOTE: Since the returned ID is the same as the passed ID, the value of \p rmpServiceId_out
	* will be the same as \p rmpServiceId_in if the retrieve operation is successful. So essentially
	* what this method does is determine whether or not \p rmpServiceId_in currently exists in the collection
	* of RMP Service IDs that are associated with this pf_Rmp_Module instance.
	*
	* Arguments:
	*   - \p rmpServiceId_in - The ID of an RMP Service that is to be retrieved.
	*   - \p rmpServiceId_out - A reference to the ID of the RMP Service that is retrieved, if it is found.
	*     If the RMP Service ID is not found, \p rmpServiceId_out is not modified in the caller.
	*
	* Returns:
	*   - \p RMP_OK - The pf_Rmp_Module ID is successfully retrieved.
	*   - \p RMP_NOT_FOUND - The pf_Rmp_Module ID is not found in the collection of pf_Rmp_Module IDs
	*     associated with this pf_Rmp_Module instance.
	*/
	int retrieveAssociatedRmpService(unsigned long long rmpServiceId_in, unsigned long long& rmpServiceId_out);

	/**
	* In the case where this RMP is also a subproblem of a higher-level RMP (m_IsSubprob=true),
	* this method removes the RMP Service ID, specified by \p rmpServiceId,
	* from the collection of RMP Service IDs that are associated with this pf_Rmp_Module instance.
	*
	* There should be at most one RMP Service ID with the value specified by \p rmpServiceId within the collection
	* of RMP Service IDs in this pf_Rmp_Module instance. After a single ID is removed, this method completes.
	*
	* Arguments:
	*   - \p rmpServiceId - The ID of an RMP Service to be removed.
	*
	* Returns:
	*   - \p RMP_OK - The RMP Service ID is successfully removed.
	*   - \p RMP_NOT_FOUND - The RMP Service ID is not found in the collection of RMP Service IDs
	*     associated with this pf_Rmp_Module instance.
	*/
	int removeAssociatedRmpService(unsigned long long rmpServiceId);

	/**
	* In the case where this RMP is also a subproblem of a higher-level RMP (m_IsSubprob=true),
	* this method sets the collection of RMP Service IDs for this pf_Rmp_Module instance. Each RMP Service ID
	* in the collection must be unique among all entities added to a pf_Graph.
	*
	* If any RMP Service IDs are already associated with this pf_Rmp_Module instance,
	* those RMP Service IDs are removed before the new collection of
	* RMP Service IDs is assigned.
	*
	* Arguments:
	*   - \p rmpServiceIds - A vector of RMP Service IDs that will become the collection of
	*     RMP Service IDs for this pf_Rmp_Module instance.
	*/
	void setAssociatedRmpServices(vector<unsigned long long> rmpServiceIds);

	/**
	* In the case where this RMP is also a subproblem of a higher-level RMP (m_IsSubprob=true),
	* this method gets the collection of RMP Service IDs associated with this pf_Rmp_Module instance.
	*
	* Returns:
	*   - The collection of RMP Service IDs that is associated with this pf_Rmp_Module instance.
	*/
	vector<unsigned long long> getAssociatedRmpServices();

	/**
	* In the case where this RMP is also a subproblem of a higher-level RMP (m_IsSubprob=true),
	* this method clears the collection of RMP Service IDs that is associated with this pf_Rmp_Module instance.
	* If no RMP Service IDs are associated with this pf_Rmp_Module instance, this method has no effect.
	*/
	void clearAssociatedRmpServices();

	/** 
	* Adds a cost variable to the collection of cost variables encapsulated by this pf_Rmp_Module. 
	* The cost variable is associated with the subproblem that published this pf_Rmp_Module.
	*
	* Arguments:
	*   - \p cost - A cost for the pf_Subprob_Module that published this pf_Rmp_Module.
	*
	* Returns:
	*   - \p DATA_OK - The cost is added successfully.
	*   - \p DATA_EXISTS - The cost could not be added because the cost ID
	*     already exists in the collection of costs for this pf_Rmp_Module instance.
	*/
	int addSubprobSolutionVar(pfVar_ns::subprobSolutionVar cost);

	/**
	* Sets the collection of cost variables encapsulated by this pf_Rmp_Module instance.
	* The collection of cost variables is associated with the pf_Subprob_Module that published this pf_Rmp_Module.
	*
	* Arguments:
	*   - \p costs - The vector of cost variables for the pf_Subprob_Module that published this pf_Rmp_Module.
	*/
	void setSubprobSolution(pfVar_ns::subprobSolutionVars costs);

	/**
	* Gets the collection of cost variables encapsulated by this pf_Rmp_Module instance.
	* The collection of cost variables is associated with the pf_Subprob_Module that published this pf_Rmp_Module.
	*
	* Returns:
	*   - \p costs - The vector of cost variables for the pf_Subprob_Module that published this pf_Rmp_Module.
	*/
	pfVar_ns::subprobSolutionVars getSubprobSolution();

	/**
	* Clears the collection of cost variables that is encapsulated by this pf_Rmp_Module instance.
	*/
	void clearSubprobSolution();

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
	* Publishes this pf_Rmp_Module. The published module is received by the RMP
	* Service specified by the m_Recipient member.
	* 
	* Arguments:
	*   - \p dataWriter_ptr - A pointer to a DDS Datawriter instance that has been
	*     narrowed to a Datawriter for a pf_Rmp_Module. This Datawriter pointer must
	*     be set up correctly. See the example code in the PlasticFog dev guide.
	*/
	int publish(pfMessenger::RMP_MODULEDataWriter_var* dataWriter_ptr);
};

/**
* Frees a module a service RECEIVED together with the data-collection objects received with it -- the module is
* their only owner -- except any that \p keep_ptr, the module replacing it, holds too. Returns how many
* collections it freed.
*/
std::size_t pf_DeleteReceivedRmpModule(pf_Rmp_Module* module_ptr, pf_Rmp_Module* keep_ptr);
