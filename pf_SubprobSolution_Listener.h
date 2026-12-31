//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include <ace/Global_Macros.h>
#include <ace/Log_Msg.h>
#include <ace/OS_NS_stdlib.h>

#include <dds/DdsDcpsSubscriptionC.h>
#include <dds/DCPS/LocalObject.h>
#include <dds/DCPS/Definitions.h>

#include "MessengerTypeSupportC.h"
#include "MessengerTypeSupportImpl.h"

#include "pf_Globals.h"
#include "pf_Command.h"
#include "pf_Commands.h"
#include "pf_Utilize_SubprobSolution.h"

#include <atomic>
#include <iostream>
#include <vector>
using namespace std;

#if !defined(_WIN32)
#include <unistd.h>
#endif

#if defined(_WIN32)
#include <windows.h>
#endif


// Forward declaration rather than an include: pf_RmpService_Solver_Manager.h
// reaches this header through pf_SubprobSolution_Reader.h, so including it here would
// close a cycle. The definition is included in the .cpp.
class pf_RmpService_Solver_Manager;

class pf_SubprobSolution_Listener
    : public virtual OpenDDS::DCPS::LocalObject<DDS::DataReaderListener>
{
private:
    /**
     * The solver manager whose batch reply table a subproblem solution is
     * routed into. Optional: a listener with no manager attached rejects
     * every reply as answering no outstanding request.
     */
    std::atomic<pf_RmpService_Solver_Manager*> m_SolverManager_ptr{nullptr};

public:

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

    /**
     * Supplies the solver manager that owns the batch reply table, so that a
     * reply is routed into its block's slot.
     */
    void setSolverManager(pf_RmpService_Solver_Manager* solverManager_ptr);

};



