//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include "pf_Participant.h"
#include "pf_Topic.h"
#include "pf_Publisher.h"

#include "MessengerTypeSupportImpl.h"

#include "pf_Globals.h"

/**
* Encapsulates a DDS data writer that is used to publish pf_OverallProblem's.
*
* To use pf_OverallProblem_Writer:
*
*   1. Instantiate a pf_OverallProblem_Writer.
*   2. Create the objects that are required when setting up the DDS
*      data writer. These are: Participant, Topic, Publisher, and QoS structure.
*   3. Call pf_OverallProblem_Writer::setWriter() with those objects as arguments.
*   4. When publishing a pf_OverallProblem, pass the DDS data writer that is encapsulated by the pf_OverallProblem_Writer.
*
* Sample code:
*
* \code
* pf_OverallProblem_Writer* pfOverallProblem_Writer_ptr = new pf_OverallProblem_Writer;
*
* // Create a topic for publishing a pf_OverallProblem
* pf_Topic* pfTopic_Ovr_ptr = new pf_Topic;
* pfTopic_Ovr_ptr->setTopic
* (
*     pfParticipant_ptr,
*     pf_Topic::pfTopicType::OVERALL_PROBLEM
* );
*
* // Create a QoS structure for publishing a pf_OverallProblem
* DDS::DataWriterQos pf_Ovr_Writer_qos;
* pfPublisher_ptr->getPublisher()->get_default_datawriter_qos(pf_Ovr_Writer_qos);
* pf_Ovr_Writer_qos.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;
*
* // Setup the DDS data writer for this pf_OverallProblem_Writer
* pfOverallProblem_Writer_ptr->setWriter
* (
*     pfParticipant_ptr,
*     pfTopic_Ovr_ptr,
*     pfPublisher_ptr,
*     pf_Ovr_Writer_qos
* );
*
* // Publish a pf_OverallProblem (that is assumed to have been earlier setup)
* // by using this pf_OverallProblem_Writer
* pfOverallProblem_ptr->publish(pfOverallProblem_Writer_ptr->getWriter());
* \endcode
*/
class pf_OverallProblem_Writer
{
private:
    pf_Participant* m_Participant_ptr = nullptr;
    pf_Topic* m_Topic_ptr = nullptr;
    pf_Publisher* m_Publisher_ptr = nullptr;
    DDS::DataWriterQos m_DwQos;
    DDS::DataWriter_var m_DataWriter;
    pfMessenger::OVERALL_PROBLEMDataWriter_var m_DataWriter_OverallProblem;

public:

    /**
     * Constructor for pf_OverallProblem_Writer.
     */
    pf_OverallProblem_Writer();

    /**
     * Destructor for pf_OverallProblem_Writer.
     */
    ~pf_OverallProblem_Writer();

    /**
     * Sets up a DDS data writer for this pf_OverallProblem_Writer.
     */
    int setWriter
    (
        pf_Participant* participant_ptr,
        pf_Topic* topic_ptr,
        pf_Publisher* publisher_ptr,
        DDS::DataWriterQos dwQos
    );

    /**
     * Gets the low-level DDS data writer that is encapsulated by this pf_OverallProblem_Writer.
     */
    pfMessenger::OVERALL_PROBLEMDataWriter_var* getWriter();

};

