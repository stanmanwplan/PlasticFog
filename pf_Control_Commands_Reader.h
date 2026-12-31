//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// Encapsulates the DDS data reader for PF_COMMANDS addressed to this RMP
// service, and owns the pf_Control_Commands_Listener it creates.
//
// It mirrors pf_AppService_Commands_Reader / pf_RegService_Commands_Reader --
// the two PF_COMMANDS reader pairs that are actually compiled into services --
// rather than the subproblem pair, which is orphaned in the tree (its two .cpp
// files have no headers and appear in no CMake target).

#pragma once

#include "pf_Globals.h"

#include "pf_Control_Commands_Listener.h"
#include "pf_FilteredTopic.h"
#include "pf_Participant.h"
#include "pf_Subscriber.h"

class pf_Control_Commands_Reader
{
public:

    pf_Control_Commands_Reader();
    ~pf_Control_Commands_Reader();

    /**
    * Creates the listener and the data reader against \p topic_ptr, which the
    * caller has already pinned to "recipient=<myServiceId>".
    *
    * \p myServiceId is handed to the listener so that it can validate the
    * recipient key on every sample rather than trusting the filter alone.
    * Returns 0 on success; each failure is reported through the structured
    * error macros first.
    */
    [[nodiscard]] int setReader(
        unsigned long long myServiceId,
        pf_Participant* participant_ptr,
        pf_FilteredTopic* topic_ptr,
        pf_Subscriber* subscriber_ptr,
        DDS::DataReaderQos drQos);

    pfMessenger::PF_COMMANDSDataReader_var getReader();

    /**
    * The listener, so the service main loop can drain queued commands on its
    * own thread. Null before setReader() succeeds.
    */
    pf_Control_Commands_Listener* getListener();

private:

    unsigned long long m_Id = 0ULL;
    pf_Participant* m_Participant_ptr = nullptr;
    pf_FilteredTopic* m_Topic_ptr = nullptr;
    pf_Subscriber* m_Subscriber_ptr = nullptr;
    DDS::DataReaderQos m_DrQos;
    DDS::DataReader_var m_DataReader;
    pfMessenger::PF_COMMANDSDataReader_var m_Reader;
    pf_Control_Commands_Listener* m_Listener = nullptr;
};
