//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include <ace/Global_Macros.h>

#include <ace/Log_Msg.h>
#include <ace/OS_NS_stdlib.h>

#include "MessengerTypeSupportC.h"
#include "MessengerTypeSupportImpl.h"

#include <dds/DdsDcpsSubscriptionC.h>
#include <dds/DCPS/LocalObject.h>
#include <dds/DCPS/Definitions.h>

#include "pf_Globals.h"
#include <sstream>

#include "pf_Constructs_Courier.h"
#include "pf_Rmp_Writer.h"
#include "pf_Rmp_Module.h"
#include "pf_Subprob_Module.h"
#include "pf_SubprobService_Solver_Manager.h"

class pf_SubprobService_Subprob_Listener
    : public virtual OpenDDS::DCPS::LocalObject<DDS::DataReaderListener>
{
private:

    pf_SubprobService_Solver_Manager* m_SubprobSolver_Manager_ptr = new pf_SubprobService_Solver_Manager;
    pfMessenger::SUBPROB_SOLUTIONDataWriter_var m_SubprobSolutionWriter;
    pf_Constructs_Courier* m_Constructs_Courier_ptr = nullptr;

public:


    pf_SubprobService_Subprob_Listener();

    pf_SubprobService_Subprob_Listener(pf_Constructs_Courier* constructsCourier_ptr);

    ~pf_SubprobService_Subprob_Listener();

    virtual void on_requested_deadline_missed
    (
        DDS::DataReader_ptr reader,
        const DDS::RequestedDeadlineMissedStatus& status
    );

    virtual void on_requested_incompatible_qos
    (
        DDS::DataReader_ptr reader,
        const DDS::RequestedIncompatibleQosStatus& status
    );

    virtual void on_sample_rejected
    (
        DDS::DataReader_ptr reader,
        const DDS::SampleRejectedStatus& status
    );

    virtual void on_liveliness_changed
    (
        DDS::DataReader_ptr reader,
        const DDS::LivelinessChangedStatus& status
    );

    virtual void on_data_available
    (
        DDS::DataReader_ptr reader
    );

    virtual void on_subscription_matched
    (
        DDS::DataReader_ptr reader,
        const DDS::SubscriptionMatchedStatus& status
    );

    virtual void on_sample_lost
    (
        DDS::DataReader_ptr reader,
        const DDS::SampleLostStatus& status
    );

    void setSubprobSolutionWriter(pfMessenger::SUBPROB_SOLUTIONDataWriter_var rmpWriter);

    pfMessenger::SUBPROB_SOLUTIONDataWriter_var getSubprobSolutionWriter();

};




