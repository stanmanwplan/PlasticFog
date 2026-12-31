//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include "pf_Participant.h"
#include "pf_Globals.h"

class pf_Subscriber
{
private:
    pf_Participant* m_Participant_ptr = nullptr;
    DDS::Subscriber_var m_Subscriber_var = nullptr;

public:
    pf_Subscriber();

    ~pf_Subscriber();

    int setSubscriber(pf_Participant* participant_ptr);

    DDS::Subscriber_var getSubscriber();
};

