//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include "pf_Globals.h"
#include "pf_Participant.h"
#include "pf_Publisher.h"
#include "pf_Topic.h"

#include "MessengerTypeSupportImpl.h"

/**
 * Writes OVERALL_RESULTS samples. Created next to the REDUCED_COSTS writer in
 * the RMP service, and used by pf_ResultsPublisher to return a solve outcome to
 * the service named by the submitting app's RT command option.
 */
class pf_Results_Writer
{
private:
    pf_Participant* m_Participant_ptr = nullptr;
    pf_Topic* m_Topic_ptr = nullptr;
    pf_Publisher* m_Publisher_ptr = nullptr;
    DDS::DataWriterQos m_DwQos;
    DDS::DataWriter_var m_DataWriter;
    pfMessenger::OVERALL_RESULTSDataWriter_var m_DataWriter_Results;

public:

    pf_Results_Writer();

    ~pf_Results_Writer();

    int setWriter
    (
        pf_Participant* participant_ptr,
        pf_Topic* topic_ptr,
        pf_Publisher* publisher_ptr,
        DDS::DataWriterQos dwQos
    );

    pfMessenger::OVERALL_RESULTSDataWriter_var getWriter();

};
