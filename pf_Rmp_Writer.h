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

class pf_Rmp_Writer
{
private:
    pf_Participant* m_Participant_ptr = nullptr;
    pf_Topic* m_Topic_ptr = nullptr;
    pf_Publisher* m_Publisher_ptr = nullptr;
    DDS::DataWriterQos m_DwQos;
    DDS::DataWriter_var m_DataWriter;
    pfMessenger::RMP_MODULEDataWriter_var m_DataWriter_Rmp;

public:

    pf_Rmp_Writer();

    ~pf_Rmp_Writer();

    int setWriter
    (
        pf_Participant* participant_ptr,
        pf_Topic* topic_ptr,
        pf_Publisher* publisher_ptr,
        DDS::DataWriterQos dwQos
    );

    pfMessenger::RMP_MODULEDataWriter_var getWriter();

};


