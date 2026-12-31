//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include <ace/Global_Macros.h>

#include <dds/DdsDcpsSubscriptionC.h>
#include <dds/DCPS/LocalObject.h>
#include <dds/DCPS/Definitions.h>

#include "pf_Globals.h"
#include "pf_Command.h"
#include "pf_Commands.h"
#include "pf_SyncGate.h"
#include "pf_Utilize.h"
#include "pf_Shared.h"
#include <memory>

#include <iostream>
#include <vector>
using namespace std;


class pf_AppService_Commands_Listener
    : public virtual OpenDDS::DCPS::LocalObject<DDS::DataReaderListener>
{
private:
    // THE SLOT through which this listener reaches the
    // pf_Utilize its application owns (docs/design/shared_object_rule.md). The
    // application stores its shared_ptr before it asks the registry, and
    // on_data_available() loads it once per sample. The slot's reference goes
    // with this listener, which OpenDDS destroys when the DataReader is deleted at
    // the application's teardown. Null means no reply target is wired yet.
    pf_Shared<pf_Utilize> m_Utilize;

    // Optional condition-variable gate opened alongside setReady(true) when a
    // cmd_UTILIZE reply is stored. Null on the legacy spin-wait path, whose
    // behaviour is therefore unchanged.
    pf_SyncGate* m_UtilizeGate_ptr = nullptr;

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
    
    void setUtil(std::shared_ptr<pf_Utilize> utilize_ptr);

    /**
    * Supplies the gate that on_data_available() opens once a cmd_UTILIZE reply
    * has been stored in the pf_Utilize object. Optional: when no gate is set,
    * the listener behaves exactly as before.
    */
    void setUtilizeGate(pf_SyncGate* gate_ptr);

    pf_SyncGate* getUtilizeGate();

    std::shared_ptr<pf_Utilize> getUtil();

};

