//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include "pf_Topic.h"
#include "pf_Globals.h"

/**
* Encapsulates a DDS content filtered topic that is used to filter messages so that
* a particular service only receives the messages that it intends to receive. This
* dramatically reduces bandwidth usage, since messages are filtered out on the 
* publisher side. It also increases overall performance of the system, which is 
* required for realtime solutions.
*
* Sample code:
*
* \code
*       // Create a general pf_Commands topic, used for writing pf_Commands, and also
*       // used when creating the pfTopic_AppService_ReadCommands_ptr
*       pf_Topic* pfTopic_Commands_ptr = new pf_Topic;
*       pfTopic_Commands_ptr->setTopic
*       (
*           pfParticipant_ptr,
*           pf_Topic::pfTopicType::PF_COMMANDS
*       );
*
*       // Create a filtered topic, for reading pf_Commands which
*       // have recipient = my_App_Service_Id
*       pf_FilteredTopic* pfTopic_AppService_ReadCommands_ptr = new pf_FilteredTopic;
*       string contentFilteredExpression = "recipient=" + to_string(my_App_Service_Id);
*       string cftName = "AppService_ReadCommands";
*       pfTopic_AppService_ReadCommands_ptr->setContentFilteredTopic
*       (
*           pfParticipant_ptr,
*           pfTopic_Commands_ptr,
*           contentFilteredExpression.c_str(),
*           cftName.c_str()
*       );
*
*       // Create pfSubscriber_ptr (a pf_Subscriber*) and dr_qos (a DDS::DataReaderQos).
*       // ...
*
*       // Create a data reader for pf_Commands that are published to this service.
*       // The data reader, in turn, will set up a listener that handles those commands
*       pf_AppService_Commands_Reader* pf_Commands_Reader_ptr = new (pf_AppService_Commands_Reader);
*
*       pf_Commands_Reader_ptr->pf_AppService_Commands_Reader::setReader
*       (
*           pfParticipant_ptr,
*           pfTopic_AppService_ReadCommands_ptr,
*           pfSubscriber_ptr,
*           dr_qos
*       );
* \endcode
*/
class pf_FilteredTopic
{
private:

    pf_Participant* m_Participant_ptr = nullptr;
    pf_Topic* m_Topic_ptr = nullptr;
    string m_ContentFilteredExpression;
    DDS::ContentFilteredTopic_var m_ContentFilteredTopic_ptr = nullptr;

public:

    /**
     * Constructor for pf_FilteredTopic.
     */
    pf_FilteredTopic();

    /**
     * Destructor for pf_FilteredTopic.
     */
    ~pf_FilteredTopic();

    /**
     * Sets up a DDS content filtered topic for this pf_FilteredTopic.
     */
    int setContentFilteredTopic
    ( 
        pf_Participant* participant_ptr,
        pf_Topic* topic_ptr,
        string cft,
        string cftName
    );

    /**
     * Gets the low-level DDS content filtered topic that is encapsulated by this pf_Commands_Writer.
     */
    DDS::ContentFilteredTopic_var  getContentFilteredTopic();
};

