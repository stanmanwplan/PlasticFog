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

/**
* pf_DataCollection_Module encapsulates a collection of data sets.
* The data may represent anything that the app requires. For example, it
* may be state data or configuration data. 
* 
* When a data set is serialized, the format of the resulting data file is
* up to the application designer. However, if
* the data files are intended to be used as input to Zimpl apps, it is 
* required that they following the formatting requirements imposed by Zimpl.
* For more information about Zimpl data files, see the following section in 
* the PlasticFog Developers Guide:
* 
* - Using Data Files to Initialize Sets and Parameters
* 
* There are a number of other standard data file formats used by the PlasticFog
* framework. See the chapter:
* 
* - PlasticFog Files 
* 
* Service IDs Modules:
* 
* There is a special type of data file called a Service IDs Module. This type
* of data file must contain a list of Subprob Service IDs, separated by
* linefeeds. Note that each Subprob Service must be assigned an ID, and that ID must
* be contained in pf_Subprob_Service_Id.ini in the directory where the Suprob
* Service is located. (The Subprob Service executable is typically called 
* pf_Subprob_Service.)
*
* One or more Service IDs Modules can be added to one or more 
* pf_DataCollection_Module(s). Those pf_DataCollection_Module(s) can then be 
* added to a PlasticFog graph. Then the pf_DataCollection_Module(s) can be 
* connected to one or more pf_Subprob_Module(s). This is done by calling the 
* appropriate overloaded version of the pf_Graph::connect() method.
* The PlasticFog framework will then target the pf_Subprob_Module at all
* associated Subprob Service nodes.
* 
* Importantly, when a Service IDs Module arrives at the destination node
* (where the Subprob Service is installed), it will only contain a single 
* Subprob Service ID, namely the ID for that particular Subprob Service. 
* This makes it possible to write generic Zimpl code for subproblems which can 
* be tested in aggregate, and then deployed out to the field where the identical 
* Zimpl code will run correctly while only referencing variables that apply to 
* that particular instance of the subproblem. For more information, see the 
* Theory of Operation chapter in the PlasticFog Developers Guide.
* 
* Sample code:
* 
* \code
* 		pf_DataCollection_Module* dataModule_ptr = new pf_DataCollection_Module;
* 		dataModule_ptr->setServiceIdsModule(true);
* 		dataModule_ptr->setId(2468);
* 		dataModule_ptr->setFileName("My_DataFile_1");
* 		string data_str = "";
* 		for (auto subServices_it = subprobServices_tmp.begin(); subServices_it != subprobServices_tmp.end(); subServices_it++)
* 		{
* 		    if (subServices_it != subprobServices_tmp.begin())
* 		    {
* 		        data_str += "\n";
* 		    }
* 		    data_str += to_string((*subServices_it)->getId());
* 		}
* 		dataModule_ptr->setData(data_str);
* 		if (pfGraph_ptr->add(dataModule_ptr) == 1)
* 		{
* 		    cerr << "ERROR: Could not add dataModule_ptr to the graph! The ID " << dataModule_ptr->getId() << " already exists!\n";
* 		    exit(1);
* 		}
* \endcode
*/
class pf_DataCollection_Module : public pf_Module
{

private:

	/**
	* The ID of the recipient that should receive this pf_DataCollection_Module
	* when it is published.
	*/
	unsigned long long m_Recipient = 0;

	/**
	* The ID of this pf_DataCollection_Module.
	*/
	unsigned long long m_Id = 0;

	/**
	* The optional version of this pf_DataCollection_Module.
	*/
	string m_Version = "none";

	/**
	* The optional collection of pf_Command's that are associated with this pf_DataCollection_Module.
	* These commands typically attach user-defined actions that should be performed by
	* the subscribing Service when it receives this pf_DataCollection_Module.
	*/
	pf_Commands m_Commands;

	/**
	* The actual data in serialized form for this pf_DataCollection_Module.
	*/
	string m_Data = "";

	/**
	* The file path that should be used when the content of this pf_DataCollection_Module
	* is persisted at the destination node.
	*/
	string m_FilePath = "";

	/**
	* The file name that should be used when the content of this pf_DataCollection_Module
	* is persisted at the destination node.
	*/
	string m_FileName = "";

	/**
	* An optional flag that indicates whether or not this pf_DataCollection_Module has been
	* processed. It is possible that an unprocessed pf_DataCollection_Module could be
	* published to an Overall Problem Service or a Processor Service, and that it might be
	* necessary to differentiate it from a processed version that is later published to 
	* the PlasticFog service that will actually utilize the pf_DataCollection_Module
	*/
	bool m_Processed = false;

	/**
	* The collection of attributes that are associated with this pf_DataCollection_Module.
	*/
	vector<pair<string, string>> m_Attributes;

	/**
	* A boolean value that indicates whether or not this pf_DataCollection_Module
	* contains service IDs.
	*/
	bool m_ServiceIdsModule;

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
	* DDS matches that indicate the Data Reader matches for this pf_DataCollection_Module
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
	* The constructor for a pf_DataCollection_Module.
	*/
	pf_DataCollection_Module();

	/**
	* The destructor for a pf_DataCollection_Module.
	*/
	~pf_DataCollection_Module();

	/**
	* Returns the pf_Module type (in this case a pf_DataCollection_Module).
	*/
	pf_Module::modTypes getModuleType() override;

	/**
	* Sets the intended recipient of this pf_DataCollection_Module instance. This is
	* the service that will receive this pf_DataCollection_Module instance when it is published.
	*
	* Arguments:
	*   - \p id - The ID of the recipient, which is a PlasicFog service.
	*/
	void setRecipient(unsigned long long id);

	/**
	* Gets the intended recipient of this pf_DataCollection_Module instance. This is
	* the service that will receive this pf_DataCollection_Module instance when it is published.
	*
	* Returns:
	*   - The ID of the intended recipient, which is a PlasticFog service.
	*/
	unsigned long long getRecipient();

	/**
	* Sets the ID for this pf_DataCollection_Module instance. This ID must be
	* unique among all entities of any type that are added to a pf_Graph instance.
	*
	* Arguments:
	*   - \p id - The ID to be assigned to this pf_DataCollection_Module instance.
	*/
	void setId(unsigned long long id);

	/**
	* Gets the ID of this pf_DataCollection_Module instance. This ID must be
	* unique among all entities of any type that are added to a pf_Graph instance.
	*
	* Returns:
	*   - The ID of this pf_DataCollection_Module instance.
	*/
	unsigned long long getId();

	/**
	* Sets the version for this pf_DataCollection_Module instance. The version can be any
	* application-specific string.
	*
	* Arguments:
	*   - \p version - The version to be assigned to this pf_DataCollection_Module. instance
	*/
	void setVersion(string version);

	/**
	* Gets the version of this pf_DataCollection_Module instance. The version can be any
	* application-specific string.
	*
	* Returns:
	*   - The version of this pf_DataCollection_Module instance.
	*/
	string getVersion();

	/**
	* Sets the processed flag for this pf_DataCollection_Module instance. If set this to false, it
	* indicates that the pf_DataCollection_Module instance has not yet been processed by an
	* OverallProblem Service.
	*
	* Currently, this flag is not used. It may be used
	* in the future.
	*
	* Arguments:
	*   - \p processed - Specifies whether or not this pf_DataCollection_Module has been processed by an
	*     OverallProblem Service.
	*/
	void setProcessed(bool processed);

	/**
	* Gets the processed flag for this pf_DataCollection_Module instance. If this flag is false, it
	* indicates that the pf_DataCollection_Module instance has not yet been processed by an
	* OverallProblem Service.
	*
	* Currently, this flag is not used. It may be used
	* in the future.
	*
	* Returns:
	*   - A boolean value indicating whether or not this pf_DataCollection_Module has been processed by an
	*     OverallProblem Service.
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
	* Sets the data (in serialized form) for this pf_DataCollection_Module instance to \p data.
	*
	* Arguments:
	*   - \p data - A string containing the data for this pf_DataCollection_Module instance.
	*
	*/
	void setData(string data);

	/**
	* Returns the data (in serialized form) for this pf_DataCollection_Module instance.
	*
	* Returns:
	*   - A string containing the data (in serialized form) for this pf_DataCollection_Module instance.
	*/
	string getData();

	/**
	* A utility function that trims off the final LF in the data, after it is read from a file.
	* This is necessary because the method that reads the file initially places an extra LF in the content.
	*/
	void trimData();

	/**
	* Sets the file path that should be used when persisting the content of this 
	* pf_DataCollection_Module at the destination node.
	*
	* Arguments:
	*   - \p filePath - The file path that should be used when persisting the content of this 
	*     pf_DataCollection_Module at the destination node.
	*
	*/
	void setFilePath(string filePath);

	/**
	* Gets the file path that should be used when persisting the content of this
	* pf_DataCollection_Module at the destination node.
	*
	* Returns:
	*   - The file path that should be used when persisting the content of this
	*     pf_DataCollection_Module at the destination node.
	*
	*/
	string getFilePath();

	/**
	* Sets the file name that should be used when persisting the content of this
	* pf_DataCollection_Module at the destination node.
	*
	* Arguments:
	*   - \p fileName - The file name that should be used when persisting the content of this
	*     pf_DataCollection_Module at the destination node.
	*
	*/
	void setFileName(string fileName);

	/**
	* Gets the file name that should be used when persisting the content of this
	* pf_DataCollection_Module at the destination node.
	*
	* Returns:
	*   - \p fileName - The file name that should be used when persisting the content of this
	*     pf_DataCollection_Module at the destination node.
	*
	*/
	string getFileName();

	/**
	* Specifies whether or not this pf_DataCollection_Module contains service IDs.
	* 
	* With PlasticFog, all subproblem variables must be formulated as indexed
	* Zimpl variables, where the index is the Subproblem Service ID. So, in the
	* Overall Problem there will always be one or more data files that contain this type of
	* data. These files must be treated in a special way by the PlasticFog framework,
	* so it is important to be able to tag data files with a bool that indicates
	* whether or not they are this type of data file.
	*
	* Arguments:
	*   - \p serviceIdsModule - A boolean value. If true, it indicates that this
	*     pf_DataCollection_Module contains a properly formatted list of Service IDs for use
	*     by the PlasticFog framework. If false, this pf_DataCollection_Module
	*     contains some other type of data that does not represent a list of Service IDs for
	*     use by the PlasticFog framework.
	*/
	void setServiceIdsModule(bool serviceIdsModule);

	/**
	* Returns a bool that indicates whether or not this pf_DataCollection_Module contains
	* service IDs.
	* 
	* With PlasticFog, all subproblem variables must be formulated as indexed
	* Zimpl variables, where the index is the Subproblem Service ID. So, in the
	* Overall Problem there will always be one or more data files that contain this type of
	* data. These files must be treated in a special way by the PlasticFog framework,
	* so it is important to be able to tag data files with a bool that indicates
	* whether or not they are this type of data file.
	*
	* Returns:
	*   - A boolean value. If true, it indicates that this
	*     pf_DataCollection_Module contains a properly formatted list of Service IDs for use
	*     by the PlasticFog framework. If false, this pf_DataCollection_Module
	*     contains some other type of data that does not represent a list of Service IDs for
	*     use by the PlasticFog framework.
	*
	*/
	bool getServiceIdsModule();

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
	* Publishes this pf_DataCollection_Module. The published module is received by the PlasticFog
	* service specified by the m_Recipient member.
	*
	* Arguments:
	*   - \p dataWriter_ptr - A pointer to a DDS Datawriter instance that has been
	*     narrowed to a Datawriter for a pf_DataCollection_Module. This Datawriter pointer must
	*     be set up correctly. See the example code in the PlasticFog dev guide.
	*/
	int publish(pfMessenger::DATA_MODULEDataWriter_var* dataWriter_ptr);

};

