//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include "pf_FilteredTopic.h"
#include "pf_Globals.h"
#include "pf_Participant.h"
#include "pf_Results_Gateway.h"
#include "pf_Results_Listener.h"
#include "pf_Subscriber.h"

#include "MessengerTypeSupportImpl.h"

/**
 * Reads OVERALL_RESULTS by setting up a pf_Results_Listener whose
 * on_data_available() callback decodes each envelope and forwards it to the
 * supplied collector.
 *
 * The submitting app subscribes through a content-filtered topic on
 * "recipient=<this app's service ID>", the same expression it uses for command
 * replies, so it sees only results addressed to it.
 */
class pf_Results_Reader
{
private:
    pf_Participant* m_Participant_ptr = nullptr;
    pf_FilteredTopic* m_Topic_ptr = nullptr;
    pf_Subscriber* m_Subscriber_ptr = nullptr;
    DDS::DataReaderQos m_DrQos;
    DDS::DataReader_var m_DataReader;
    pfMessenger::OVERALL_RESULTSDataReader_var m_Reader;
    pf_Results_Listener* m_Listener_ptr = nullptr;

public:

    pf_Results_Reader();

    ~pf_Results_Reader();

    [[nodiscard]] int setReader
    (
        pf_Participant* participant_ptr,
        pf_FilteredTopic* topic_ptr,
        pf_Subscriber* subscriber_ptr,
        pf_ResultsCollector* collector_ptr,
        DDS::DataReaderQos drQos
    );

    pfMessenger::OVERALL_RESULTSDataReader_var getReader();

};
