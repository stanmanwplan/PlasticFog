//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include "pf_Participant.h"
#include "MessengerTypeSupportImpl.h"
#include "pf_Globals.h"

class pf_Topic
{
public:
    enum pfTopicType
    {
        PF_COMMANDS,
        OVERALL_PROBLEM,
        OVERALL_RESULTS,
        RMP_MODULE,
        SUBPROB_MODULE,
        DATA_MODULE,
        REDUCED_COSTS,
        SUBPROB_SOLUTION,
        PF_SERVICE,

        // The resource-directed pair, last: the enum is compared by name
        // everywhere in the tree and no reader uses the numbers, but an
        // appended value costs nothing and a reordered one could cost a topic.
        RESOURCE_ALLOCATION,
        RESOURCE_RESPONSE
    };


private:
    pf_Participant* m_Participant_ptr = nullptr;
    DDS::Topic_var m_Topic_var;
    pfMessenger::OVERALL_PROBLEMTypeSupport_var   m_Ts_OverallProblem;
    pfMessenger::SUBPROB_SOLUTIONTypeSupport_var    m_Ts_SubprobSolution;
    pfMessenger::DATA_MODULETypeSupport_var       m_Ts_DataModule;
    pfMessenger::OVERALL_RESULTSTypeSupport_var   m_Ts_OverallResults;
    pfMessenger::PF_COMMANDSTypeSupport_var       m_Ts_Commands;
    pfMessenger::PF_SERVICETypeSupport_var        m_Ts_Services;
    pfMessenger::REDUCED_COSTSTypeSupport_var   m_Ts_ReducedCosts;
    pfMessenger::RESOURCE_ALLOCATIONTypeSupport_var m_Ts_ResourceAllocation;
    pfMessenger::RESOURCE_RESPONSETypeSupport_var   m_Ts_ResourceResponse;

    pfMessenger::RMP_MODULETypeSupport_var        m_Ts_RmpModule;
    pfMessenger::SUBPROB_MODULETypeSupport_var    m_Ts_SubprobModule;

public:
    pf_Topic();
    ~pf_Topic();

    int setTopic
    (
        pf_Participant* participant_ptr,
        pfTopicType topicType
    );

    DDS::Topic_var getTopic();
};

