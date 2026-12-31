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


class pf_ReducedCosts_Writer
{
private:
    pf_Participant* m_Participant_ptr = nullptr;
    pf_Topic* m_Topic_ptr = nullptr;
    pf_Publisher* m_Publisher_ptr = nullptr;
    DDS::DataWriterQos m_DwQos;
    DDS::DataWriter_var m_DataWriter;
    pfMessenger::REDUCED_COSTSDataWriter_var m_DataWriter_ReducedCosts;

public:


    pf_ReducedCosts_Writer();

    ~pf_ReducedCosts_Writer();

    int setWriter
    (
        pf_Participant* participant_ptr,
        pf_Topic* topic_ptr,
        pf_Publisher* publisher_ptr,
        DDS::DataWriterQos dwQos
    );

    pfMessenger::REDUCED_COSTSDataWriter_var getWriter();

};



