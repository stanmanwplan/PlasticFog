//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  The RESOURCE_ALLOCATION writer -- master -> subproblem, downward.
//
//  Shape mirrors pf_ReducedCosts_Writer exactly, because the entity setup is
//  the same problem: create a datawriter on a topic, narrow it to the generated
//  type, and report a mismatch as a structured transport error rather than as a
//  crash. Only the type name differs.

#pragma once

#include "pf_Globals.h"
#include "pf_Participant.h"
#include "pf_Topic.h"
#include "pf_Publisher.h"

#include "MessengerTypeSupportImpl.h"

class pf_ResourceAllocation_Writer
{
private:
    pf_Participant* m_Participant_ptr = nullptr;
    pf_Topic* m_Topic_ptr = nullptr;
    pf_Publisher* m_Publisher_ptr = nullptr;
    DDS::DataWriterQos m_DwQos;
    DDS::DataWriter_var m_DataWriter;
    pfMessenger::RESOURCE_ALLOCATIONDataWriter_var m_DataWriter_Allocation;

public:

    pf_ResourceAllocation_Writer();
    ~pf_ResourceAllocation_Writer();

    int setWriter
    (
        pf_Participant* participant_ptr,
        pf_Topic* topic_ptr,
        pf_Publisher* publisher_ptr,
        DDS::DataWriterQos dwQos
    );

    pfMessenger::RESOURCE_ALLOCATIONDataWriter_var getWriter();
};
