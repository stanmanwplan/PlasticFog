//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include "pf_Globals.h"
#include "pf_Participant.h"

class pf_Publisher
{
private:
    pf_Participant* m_Participant_ptr = nullptr;
    DDS::Publisher_var m_Publisher_var;

public:
    pf_Publisher();
    ~pf_Publisher();

    int setPublisher(pf_Participant* participant_ptr);

    DDS::Publisher_var getPublisher();
};

