//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include "MessengerTypeSupportImpl.h"

#include "pf_Globals.h"

#include "pf_Participant.h"
#include "pf_Publisher.h"
#include "pf_Topic.h"


/**
* Encapsulates a DDS data writer that is used to publish PlasticFog commands. 
* 
* To use pf_Commands_Writer:
*
*   1. Instantiate a pf_Commands_Writer.
*   2. Create the objects that are required when setting up the DDS
*      data writer. These are: Participant, Topic, Publisher, and QoS structure.
*   3. Call pf_Commands_Writer::setWriter() with those objects as arguments.
*   4. When publishing a pf_Commands, pass the DDS data writer that is encapsulated by the pf_Commands_Writer.
*
* Sample code:
*
* \code 
*     pf_Commands_Writer* pfCommands_Writer_ptr = new pf_Commands_Writer;
* 
*     // Create participant
*     pf_Participant* pfParticipant_ptr = new (pf_Participant);
*     pfParticipant_ptr->setParticipant(domain_ptr, argc, argv);
* 
*     // Create QoS structure
*     DDS::DataWriterQos pf_Commands_Writer_qos;
*     pfPublisher_ptr->getPublisher()->get_default_datawriter_qos(pf_Commands_Writer_qos);
*     pf_Commands_Writer_qos.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;
* 
*     // Create a topic for writing pf_Commands
*     pf_Topic* pfTopic_Commands_ptr = new pf_Topic;
*     pfTopic_Commands_ptr->setTopic
*     (
*         pfParticipant_ptr,
*         pf_Topic::pfTopicType::PF_COMMANDS
*     );
* 
*     // Create a DDS publisher
*     pf_Publisher* pfPublisher_ptr = new pf_Publisher;
*     pfPublisher_ptr->setPublisher(pfParticipant_ptr);
* 
*     // Setup the DDS data writer for the pf_Commands_Writer
*     pfCommands_Writer_ptr->setWriter
*     (
*         pfParticipant_ptr,
*         pfTopic_Commands_ptr,
*         pfPublisher_ptr,
*         pf_Commands_Writer_qos
*     );
* 
*     // Create a pf_Commands and publish it by passing the DDS data writer within pf_Commands_Writer
*     pf_Commands* pf_Commands_Request_ptr = new pf_Commands;
*     // Add constructs to the pf_Commands
*     // ...
*     pf_Commands_Request_ptr->publish(pfCommands_Writer_ptr->getWriter());
* \endcode
*/

class pf_Commands_Writer
{
private:
    pf_Participant* m_Participant_ptr = nullptr;
    pf_Topic* m_Topic_ptr = nullptr;
    pf_Publisher* m_Publisher_ptr = nullptr;
    DDS::DataWriterQos m_DwQos;
    DDS::DataWriter_var m_DataWriter;
    pfMessenger::PF_COMMANDSDataWriter_var m_DataWriter_Commands;

public:

    /**
     * Constructor for pf_Commands_Writer.
     */
    pf_Commands_Writer();

    /**
     * Destructor for pf_Commands_Writer.
     */
    ~pf_Commands_Writer();

    /**
     * Sets up a DDS data writer for this pf_Commands_Writer.
     */
    int setWriter
    (
        pf_Participant* participant_ptr,
        pf_Topic* topic_ptr,
        pf_Publisher* publisher_ptr,
        DDS::DataWriterQos dwQos
    );

    /**
     * Gets the low-level DDS data writer that is encapsulated by this pf_Commands_Writer.
     */
    pfMessenger::PF_COMMANDSDataWriter_var* getWriter();

};

