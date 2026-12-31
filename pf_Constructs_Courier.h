//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

class pf_RmpService_Solver_Manager;
class pf_SubprobService_Solver_Manager;


// PlasticFog includes
#include "pf_Globals.h"

#include "pf_SubprobSolution_Writer.h"
#include "pf_ReducedCosts_Writer.h"
#include "pf_Publisher.h"
#include "pf_RmpService_Solver_Manager.h"
#include "pf_SubprobService_Solver_Manager.h"
#include "pf_SubprobEventQueue.h"
#include "pf_Subscriber.h"
#include "pf_Topic.h"
#include "pf_Utilize_SubprobSolution.h"
#include "pf_Utilize_ReducedCosts.h"
#include "pf_Utilize_Rmp.h"
#include "pf_Utilize_Subprob.h"
#include "pf_Shared.h"
#include <memory>

/**
* A container used to transport object pointers, variables, and structs from
* the main app of a service to various class methods.
*
* Sample code:
*
* \code 
*     // Instantiate a pf_Constructs_Courier
*     pf_Constructs_Courier* constructsCourier_ptr = new pf_Constructs_Courier;
* 
*     // Add a Participant to the pf_Constructs_Courier
*     pf_Participant* participant_ptr = new (pf_Participant);
*     participant_ptr->setParticipant(domain_ptr, argc, argv);
*     constructsCourier_ptr->setParticipant(participant_ptr);
* 
*     // Add a Topic to the pf_Constructs_Courier
*     pf_Topic* topic_ReducedCosts_ptr = new (pf_Topic);
*     topic_ReducedCosts_ptr->setTopic
*     (
*         participant_ptr,
*         pf_Topic::pfTopicType::REDUCED_COSTS
*     );
*     constructsCourier_ptr->addTopicByType
*     (
*         std::make_pair
*         (
*             pf_Topic::pfTopicType::REDUCED_COSTS,
*             topic_ReducedCosts_ptr
*         )
*     );
*
*     // Add a Publisher to the pf_Constructs_Courier
*     pf_Publisher* publisher_ptr = new(pf_Publisher);
*     publisher_ptr->setPublisher(participant_ptr);
*     constructsCourier_ptr->setPublisher(publisher_ptr);
*
*     // Create a pf_RmpService_Rmp_Reader, while using the
*     // pf_Constructs_Courier as an argument to setReader()
*     pf_RmpService_Rmp_Reader* pf_Rmp_Reader_ptr 
*         = new(pf_RmpService_Rmp_Reader);
*     DDS::DataReaderListener_var pfRmp_Listener_ptr;
*     pfRmp_Listener_ptr = pf_Rmp_Reader_ptr->setReader
*     (
*         topic_Rmp_Filtered_ptr,
*         dr_qos_rmp,
*         constructsCourier_ptr
*     );
* \endcode
*/
class pf_Constructs_Courier
{
private:

	/**
	* Pointer to a pf_Domain to be transported across methods.
	*/
	pf_Domain* m_Domain_ptr = nullptr;

	/**
	* Pointer to a pf_Participant to be transported across methods.
	*/
	pf_Participant* m_Participant_ptr = nullptr;

	/**
	* Pointer to a pf_Publisher to be transported across methods.
	*/
	pf_Publisher* m_Publisher_ptr = nullptr;

	/**
	* Pointer to a pf_Subscriber to be transported across methods.
	*/
	pf_Subscriber* m_Subscriber_ptr = nullptr;

	/**
	* The pf_Utilize_ReducedCosts, through ONE slot
	* (docs/design/shared_object_rule.md). The service that owns it -- a
	* subproblem service's main, a mid's RMP manager -- stores its shared_ptr
	* here before the REDUCED_COSTS reader exists; pf_ReducedCosts_Listener
	* loads it once per callback. At a subproblem service's exit main stores
	* null after the participant (and so the DataReader) is deleted, and the slot
	* lets go of the last reference.
	*/
	pf_Shared<pf_Utilize_ReducedCosts> m_UtilizeReducedCosts;

	/**
	* Pointer to a pf_Utilize_Rmp to be transported across methods.
	*/
	pf_Utilize_Rmp* m_UtilizeRmp_ptr = nullptr;

	/**
	* Pointer to a pf_Utilize_Subprob to be transported across methods.
	*/
	pf_Utilize_Subprob* m_UtilizeSubprob_ptr = nullptr;

	/**
	* Pointer to the Subprob Service's event queue, through which both DDS
	* listeners hand work to the service's own event loop. Null in every other
	* service.
	*/
	pf_SubprobEventQueue* m_SubprobEventQueue_ptr = nullptr;

	/**
	* Pointer to a pf_RmpService_Solver_Manager to be transported across methods.
	*/
	pf_RmpService_Solver_Manager* m_RmpSolverManager_ptr = nullptr;

	/**
	* Pointer to a pf_SubprobService_Solver_Manager to be transported across methods.
	*/
	pf_SubprobService_Solver_Manager* m_SolverManager_ptr = nullptr;

	/**
	* Pointer to a pf_ReducedCosts_Writer to be transported across methods.
	*/
	pf_ReducedCosts_Writer* m_ReducedCostsWriter_ptr = nullptr;

	/**
	* Pointer to a pf_SubprobSolution_Writer to be transported across methods.
	*/
	pf_SubprobSolution_Writer* m_SubprobSolutionWriter_ptr = nullptr;

	/**
	* A collection of topics and associated topic types. Used for
	* dynamic construction of filtered topics, generally within
	* solver managers.
	*/
	vector<pair<pf_Topic::pfTopicType, pf_Topic*>>* m_TopicsByType_ptr 
		= new vector<pair<pf_Topic::pfTopicType, pf_Topic*>>;

	/**
	* A collection of data writer QoS structs and associated QoS types.
	* Used for dynamic construction of filtered topics, generally within
	* solver managers.
	*/
	vector<pair<pfQos_ns::qosType, DDS::DataWriterQos*>>* m_QosWritersByType_ptr = nullptr;

	/**
	* A collection of data reader QoS structs and associated QoS types.
	* Used for dynamic construction of filtered topics, generally within
	* solver managers.
	*/
	vector<pair<pfQos_ns::qosType, DDS::DataReaderQos*>>* m_QosReadersByType_ptr = nullptr;

public:

	/**
	* The constructor for a pf_Constructs_Courier.
	*/
	pf_Constructs_Courier();

	/**
	* The destructor for a pf_Constructs_Courier.
	*/
	~pf_Constructs_Courier();

	//================================================

	/**
	* Sets the pf_Domain* for this pf_Constructs_Courier.
	*/
	void setDomain(pf_Domain* domain_ptr);

	/**
	* Gets the pf_Domain* from this pf_Constructs_Courier.
	*/
	pf_Domain* getDomain();

	//================================================

	/**
	* Sets the pf_Participant* for this pf_Constructs_Courier.
	*/
	void setParticipant(pf_Participant* participant_ptr);

	/**
	* Gets the pf_Participant* from this pf_Constructs_Courier.
	*/
	pf_Participant* getParticipant();

	//================================================

	/**
	* Sets the pf_Publisher for this pf_Constructs_Courier.
	*/
	void setPublisher(pf_Publisher* publisher_ptr);

	/**
	* Gets the pf_Publisher from this pf_Constructs_Courier.
	*/
	pf_Publisher* getPublisher();

	//================================================

	/**
	* Sets the pf_Subscriber for this pf_Constructs_Courier.
	*/
	void setSubscriber(pf_Subscriber* subscriber_ptr);

	/**
	* Gets the pf_Subscriber from this pf_Constructs_Courier.
	*/
	pf_Subscriber* getSubscriber();

	//================================================

	/**
	* Stores the pf_Utilize_ReducedCosts in this courier's slot; null retires it.
	*/
	void setUtilizeReducedCosts(std::shared_ptr<pf_Utilize_ReducedCosts> utilizeReducedCosts_ptr);

	/**
	* One load of the slot: the current pf_Utilize_ReducedCosts, or null. The
	* copy keeps it alive for as long as the caller holds it.
	*/
	std::shared_ptr<pf_Utilize_ReducedCosts> getUtilizeReducedCosts();

	//================================================

	/**
	* Sets the pf_Utilize_Rmp for this pf_Constructs_Courier.
	*/
	void setUtilizeRmp(pf_Utilize_Rmp* utilizeRmp_ptr);

	/**
	* Gets the pf_Utilize_Rmp from this pf_Constructs_Courier.
	*/
	pf_Utilize_Rmp* getUtilizeRmp();

	//================================================

	/**
	* Sets the pf_Utilize_Subprob for this pf_Constructs_Courier.
	*/
	void setUtilizeSubprob(pf_Utilize_Subprob* utilizeSubprob_ptr);

	/**
	* Gets the pf_Utilize_Subprob from this pf_Constructs_Courier.
	*/
	pf_Utilize_Subprob* getUtilizeSubprob();

	//================================================

	/**
	* Sets the pf_SubprobEventQueue for this pf_Constructs_Courier.
	*/
	void setSubprobEventQueue(pf_SubprobEventQueue* subprobEventQueue_ptr);

	/**
	* Gets the pf_SubprobEventQueue from this pf_Constructs_Courier.
	*/
	pf_SubprobEventQueue* getSubprobEventQueue();

	//================================================

	/**
	* Sets the pf_RmpService_Solver_Manager for this pf_Constructs_Courier.
	*/
	void setRmpSolverManager(pf_RmpService_Solver_Manager* rmpSolverManager_ptr);

	/**
	* Gets the pf_RmpService_Solver_Manager from this pf_Constructs_Courier.
	*/
	pf_RmpService_Solver_Manager* getRmpSolverManager();

	//================================================

	/**
	* Sets the pf_SubprobService_Solver_Manager for this pf_Constructs_Courier.
	*/
	void setSubprobSolverManager(pf_SubprobService_Solver_Manager* solverManager_ptr);

	/**
	* Gets the pf_SubprobService_Solver_Manager from this pf_Constructs_Courier.
	*/
	pf_SubprobService_Solver_Manager* getSubprobSolverManager();

	//================================================

	/**
	* Sets the pf_ReducedCosts_Writer for this pf_Constructs_Courier.
	*/
	void setReducedCostsWriter(pf_ReducedCosts_Writer* reducedCostsWriter_ptr);

	/**
	* Gets the pf_ReducedCosts_Writer from this pf_Constructs_Courier.
	*/
	pf_ReducedCosts_Writer* getReducedCostsWriter();

	//================================================

	/**
	* Sets the pf_SubprobSolution_Writer for this pf_Constructs_Courier.
	*/
	void setSubprobSolutionWriter(pf_SubprobSolution_Writer* reducedCostsWriter_ptr);

	/**
	* Gets the pf_SubprobSolution_Writer from this pf_Constructs_Courier.
	*/
	pf_SubprobSolution_Writer* getSubprobSolutionWriter();

	//================================================

	/**
	* Sets the collection of topics by type for this pf_Constructs_Courier.
	*
	* Arguments:
	*   - \p topicsByType_ptr - The topics by type to be set.
	*/
	void setTopicsByType(vector<pair<pf_Topic::pfTopicType, pf_Topic*>>* topicsByType_ptr);

	/**
	* Gets the collection of topics by type from this pf_Constructs_Courier.
	*
	* Returns:
	*   - The collection of topics by type from this pf_Constructs_Courier.
	*/
	vector<pair<pf_Topic::pfTopicType, pf_Topic*>>* getTopicsByType();

	/**
	* Clears the collection of topics by type within this pf_Constructs_Courier.
	*/
	void clearTopicsByType();

	/**
	* Adds a topic by type to the collection of topics by type within this
	* pf_Constructs_Courier.
	*
	* Arguments:
	*   - \p topicByType - The topic by type to be added.
	*
	* Returns:
	*   - \p 0 - The topic by type is successfully added.
	*   - \p 1 - An existing topic already uses the specified type. No action is taken.
	*/
	int addTopicByType(pair<pf_Topic::pfTopicType, pf_Topic*> topicByType);

	/**
	* Removes a topic by type from the collection of topics by type within this
	* pf_Constructs_Courier.
	*
	* Arguments:
	*   - \p topicType - The topic of a typic by type entry to be removed.
	*   - \p deletePfTopic - If true, also delete the pf_Topic* in the entry
	*
	* Returns:
	*   - \p 0 - The topic of the specified type is successfully removed.
	*   - \p 1 - No existing topic of the specified type is found. No action is taken.
	*/
	int removeTopicByType(pf_Topic::pfTopicType topicType, bool deletePfTopic = false);

	/**
	* Finds a topic by type in the collection of topics by type within this
	* pf_Constructs_Courier.
	*
	* Arguments:
	*   - \p topicByType - The topic by type to find. The search is performed
	*     on the topicType only (the first element of the pair). The resulting
	*	  pf_Topic* is placed in the second element of the pair. (The topicByType
	*     argument is passed by reference.)
	*
	* Returns:
	*   - \p 0 - The topic by type is successfully found.
	*   - \p 1 - No existing topic of the specified type is found. No action is taken.
	*/
	int findTopicByType(pair<pf_Topic::pfTopicType, pf_Topic*>& topicByType);

	//================================================

	/**
	* Sets the collection of data writer QoS structs by type for this
	* pf_Constructs_Courier.
	*
	* Arguments:
	*   - \p qosStructsByType_ptr - The collection of data writer QoS structs by
	*     type to be set.
	*/
	void setWriterQosStructsByType(vector<pair<pfQos_ns::qosType, DDS::DataWriterQos*>>* qosStructsByType_ptr);

	/**
	* Gets the collection of data writer QoS structs by type from this
	* pf_Constructs_Courier.
	*
	* Returns:
	*   - The collection of data writer QoS structs by type type from this pf_Constructs_Courier.
	*/
	vector<pair<pfQos_ns::qosType, DDS::DataWriterQos*>>* getWriterQosStructsByType();

	/**
	* Clears the collection of data writer QoS structs by type in this
	* pf_Constructs_Courier.
	*/
	void clearWriterQosStructsByType();

	/**
	* Adds a data writer QoS struct by type to the collection of data writer
	* QoS structs by type within this pf_Constructs_Courier.
	*
	* Arguments:
	*   - \p writerQosStructByType - The QoS struct by type to be added.
	*
	* Returns:
	*   - \p 0 - The QoS struct by type is successfully added.
	*   - \p 1 - An existing QoS struct already uses the specified type. No action is taken.
	*/
	int addWriterQosStructByType(pair<pfQos_ns::qosType, DDS::DataWriterQos*> writerQosStructByType);

	/**
	* Removes a data writer QoS struct by type from the collection of data writer QoS structs by type
	* within this pf_Constructs_Courier.
	*
	* Arguments:
	*   - \p qosType - The QoS type of a QoS struct by type to be removed.
	*   - \p deleteQosStruct - If true, delete the DDS::DataWriterQos* in the entry.
	*
	* Returns:
	*   - \p 0 - The QoS struct of the specified type is successfully removed.
	*   - \p 1 - No existing QoS struct of the specified type is found. No action is taken.
	*/
	int removeWriterQosStructByType(pfQos_ns::qosType qosType, bool deleteQosStruct = false);

	/**
	* Finds a data writer QoS struct by type in the collection of data writer
	* QoS structs by type within this pf_Constructs_Courier.
	*
	* Arguments:
	*   - \p writerQosStructByType - The data writer QoS struct by type to find.
	*     The search is performed on the qosTypes only (the first element of the pair).
	*     The resulting DDS::DataWriterQos* is placed in the second element of the pair.
	*     (The writerQosStructByType argument is passed by reference.)
	*
	* Returns:
	*   - \p 0 - The data writer QoS struct by type is successfully found.
	*   - \p 1 - No existing data writer QoS struct of the specified type is found. No action is taken.
	*/
	int findWriterQosStructByType(pair<pfQos_ns::qosType, DDS::DataWriterQos*>& writerQosStructByType);

	//================================================

	/**
	* Sets the collection of data reader QoS structs by type for this
	* pf_Constructs_Courier.
	*
	* Arguments:
	*   - \p qosStructsByType_ptr - The collection of data reader QoS structs by
	*     type to be set.
	*/
	void setReaderQosStructsByType(vector<pair<pfQos_ns::qosType, DDS::DataReaderQos*>>* qosStructsByType_ptr);

	/**
	* Gets the collection of data reader QoS structs by type from this
	* pf_Constructs_Courier.
	*
	* Returns:
	*   - The collection of data reader QoS structs by type type from this pf_Constructs_Courier.
	*/
	vector<pair<pfQos_ns::qosType, DDS::DataReaderQos*>>* getReaderQosStructsByType();

	/**
	* Clears the collection of data reader QoS structs by type in this
	* pf_Constructs_Courier.
	*/
	void clearReaderQosStructsByType();

	/**
	* Adds a data reader QoS struct by type to the collection of data reader
	* QoS structs by type within this pf_Constructs_Courier.
	*
	* Arguments:
	*   - \p readerQosStructByType - The QoS struct by type to be added.
	*
	* Returns:
	*   - \p 0 - The QoS struct by type is successfully added.
	*   - \p 1 - An existing QoS struct already uses the specified type. No action is taken.
	*/
	int addReaderQosStructByType(pair<pfQos_ns::qosType, DDS::DataReaderQos*> readerQosStructByType);

	/**
	* Removes a data reader QoS struct by type from the collection of data reader
	* QoS structs by type within this pf_Constructs_Courier.
	*
	* Arguments:
	*   - \p qosType - The QoS type of a QoS struct by type to be removed.
	*   - \p deleteQosStruct - If true, delete the DDS::DataReaderQos* in the entry.
	*
	* Returns:
	*   - \p 0 - The QoS struct of the specified type is successfully removed.
	*   - \p 1 - No existing QoS struct of the specified type is found. No action is taken.
	*/
	int removeReaderQosStructByType(pfQos_ns::qosType qosType, bool deleteQosStruct = false);

	/**
	* Finds a data reader QoS struct by type in the collection of data reader
	* QoS structs by type within this pf_Constructs_Courier.
	*
	* Arguments:
	*   - \p readerQosStructByType - The data reader QoS struct by type to find.
	*     The search is performed on the qosTypes only (the first element of the pair).
	*     The resulting DDS::DataReaderQos* is placed in the second element of the pair.
	*     (The readerQosStructByType argument is passed by reference.)
	*
	* Returns:
	*   - \p 0 - The data reader QoS struct by type is successfully found.
	*   - \p 1 - No existing data reader QoS struct of the specified type is found. No action is taken.
	*/
	int findReaderQosStructByType(pair<pfQos_ns::qosType, DDS::DataReaderQos*>& readerQosStructByType);
};

