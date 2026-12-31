//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include "pf_Participant.h"
#include "pf_Topic.h"
#include "pf_Subscriber.h"
#include "pf_RegService_Commands_Listener.h"
#include "MessengerTypeSupportImpl.h"
#include "pf_Globals.h"
#include "pf_FilteredTopic.h"
#include "pf_Commands_Writer.h"

class pf_RegService_Commands_Reader
{
private:
    unsigned long long m_Id;
    pf_Participant* m_Participant_ptr = nullptr;
    pf_FilteredTopic* m_Topic_ptr = nullptr;
    pf_Subscriber* m_Subscriber_ptr = nullptr;
    pf_UtilizeReplyQueue* m_ReplyQueue_ptr = nullptr;
    DDS::DataReaderQos m_DrQos;
    DDS::DataReader_var m_DataReader;
    pfMessenger::PF_COMMANDSDataReader_var m_pfCommands_DataReader;
    DDS::ContentFilteredTopic_var m_ContentFilteredTopic_ptr = nullptr;

public:
    pf_RegService_Commands_Reader();

    ~pf_RegService_Commands_Reader();

    [[nodiscard]] int setReader
    (
        pf_Participant* participant_ptr,
        pf_FilteredTopic* topic_ptr,
        pf_Subscriber* subscriber_ptr,
        pf_UtilizeReplyQueue* replyQueue_ptr,
        DDS::DataReaderQos drQos
    );

    pfMessenger::PF_COMMANDSDataReader_var getReader();

};

