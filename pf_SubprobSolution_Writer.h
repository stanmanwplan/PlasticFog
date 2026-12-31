//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include "pf_Globals.h"
#include "pf_Participant.h"
#include "pf_Topic.h"
#include "pf_Publisher.h"

#include "MessengerTypeSupportImpl.h"

/**
* Encapsulates a DDS data writer that is used to publish costs produced by
* pf_Subprob_Module's.
*
* To use pf_SubprobSolution_Writer:
*
*   1. Instantiate a pf_SubprobSolution_Writer.
*   2. Create the objects that are required when setting up the DDS
*      data writer. These are: Participant, Topic, Publisher, and QoS structure.
*   3. Call pf_SubprobSolution_Writer::setWriter() with those objects as arguments.
*   4. When publishing a pf_SubprobSolution, pass the DDS data writer that is encapsulated by the pf_SubprobSolution_Writer.
*
* Sample code:
*
* \code
*     pf_SubprobSolution_Writer* pfSubprobSolution_Writer_ptr = new pf_SubprobSolution_Writer;
*
*     // Create participant
*     pf_Participant* pfParticipant_ptr = new (pf_Participant);
*     pfParticipant_ptr->setParticipant(domain_ptr, argc, argv);
*
*     // Create QoS structure
*     DDS::DataWriterQos pf_SubprobSolution_Writer_qos;
*     pfPublisher_ptr->getPublisher()->get_default_datawriter_qos(pf_SubprobSolution_Writer_qos);
*     pf_SubprobSolution_Writer_qos.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;
*
*     // Create a topic for writing pf_SubprobSolution
*     pf_Topic* pfTopic_SubprobSolution_ptr = new pf_Topic;
*     pfTopic_SubprobSolution_ptr->setTopic
*     (
*         pfParticipant_ptr,
*         pf_Topic::pfTopicType::SUBPROB_SOLUTION
*     );
*
*     // Create a DDS publisher
*     pf_Publisher* pfPublisher_ptr = new pf_Publisher;
*     pfPublisher_ptr->setPublisher(pfParticipant_ptr);
*
*     // Setup the DDS data writer for the pf_SubprobSolution_Writer
*     pfSubprobSolution_Writer_ptr->setWriter
*     (
*         pfParticipant_ptr,
*         pfTopic_SubprobSolution_ptr,
*         pfPublisher_ptr,
*         pf_SubprobSolution_Writer_qos
*     );
*
*     // Create a pf_SubprobSolution and publish it by passing the DDS data writer within pf_SubprobSolution_Writer
*     pf_SubprobSolution* pf_SubprobSolution_Request_ptr = new pf_SubprobSolution;
*     // Add cost values to the pf_SubprobSolution
*     // ...
*     pf_SubprobSolution_Request_ptr->publish(pfSubprobSolution_Writer_ptr->getWriter());
* \endcode
*/
class pf_SubprobSolution_Writer
{
private:
    pf_Participant* m_Participant_ptr = nullptr;
    pf_Topic* m_Topic_ptr = nullptr;
    pf_Publisher* m_Publisher_ptr = nullptr;
    DDS::DataWriterQos m_DwQos;
    DDS::DataWriter_var m_DataWriter;
    pfMessenger::SUBPROB_SOLUTIONDataWriter_var m_DataWriter_SubprobSolution;

public:

    /**
     * Constructor for pf_SubprobSolution_Writer.
     */
    pf_SubprobSolution_Writer();

    /**
     * Destructor for pf_SubprobSolution_Writer.
     */
    ~pf_SubprobSolution_Writer();

    /**
     * Sets up a DDS data writer for this pf_SubprobSolution_Writer.
     */
    int setWriter
    (
        pf_Participant* participant_ptr,
        pf_Topic* topic_ptr,
        pf_Publisher* publisher_ptr,
        DDS::DataWriterQos dwQos
    );

    /**
     * Gets the low-level DDS data writer that is encapsulated by this pf_SubprobSolution_Writer.
     */
    pfMessenger::SUBPROB_SOLUTIONDataWriter_var getWriter();

};



