//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// The RMP service's PF_COMMANDS listener -- the control-plane entry point that
// App, Reg and Subprob services have had and the RMP has not.
//
// WHY IT EXISTS. App_Rmp_Service.cpp creates the filtered
// PF_COMMANDS topic; without this listener nothing reads it (the comment there,
// "Future extension to support RMP commands, e.g. update, reboot, ping, etc.",
// says so), and every command the RMP executes would ride in on an
// RMP_MODULE instead, which means a command could only reach it by re-submitting
// a module. pf.problem_command.v1 needs to address a LIVE master, so this is the
// missing half.
//
// THE SHAPE IS DELIBERATELY THIN, and that is the whole design. A DDS receive
// thread must not solve, must not publish, and must not touch the solver state
// machine: OpenDDS serializes callbacks per listener, so any work done here
// stalls every subsequent sample on the same reader. So on_data_available()
// snapshots, validates and enqueues, and returns. The RMP service main loop
// drains the queue on its own thread (pf_RmpService_Solver_Manager::
// pumpControlCommands), exactly as it already drains mid-pricing events.
//
// WRONG-STATE ARRIVALS ARE NOT THIS CLASS'S PROBLEM. A cmd_HALT that lands while
// the machine is in a state with no halt row, or a cmd_SOLVE during a solve, is
// owned by the existing queueHandlers/deferral rules in the solver manager and
// the frozen transition table. This listener has no idea what state the machine
// is in and never asks -- it validates the ENVELOPE (is this addressed to me?)
// and hands the payload on.

#pragma once

#include <ace/Global_Macros.h>

#include <dds/DdsDcpsSubscriptionC.h>
#include <dds/DCPS/LocalObject.h>
#include <dds/DCPS/Definitions.h>

#include "pf_Globals.h"

#include <functional>
#include <mutex>
#include <vector>

class pf_Control_Commands_Listener
    : public virtual OpenDDS::DCPS::LocalObject<DDS::DataReaderListener>
{
public:

    /**
    * The service id this listener answers for. Samples whose recipient is
    * anything else are dropped with a structured record rather than silently:
    * the content filter should already have excluded them, so one arriving is
    * evidence about the filter, not routine traffic.
    */
    void set_MyServiceId(unsigned long long myServiceId);

    /**
    * Moves every queued command payload into \p out and empties the queue.
    * Called from the service main loop; returns the number drained. Safe to
    * call when nothing is queued.
    */
    std::size_t drainCommands(std::vector<pfCmd_ns::pfCmd>& out);

    /**
    * An optional hook called on the DDS thread with every
    * command this listener accepts, BEFORE it is queued. It exists for one
    * job: a service thread parked in a wait cannot drain the queue, so the
    * abandon verb's RELEASE (waking that wait) has to happen here. The hook
    * must be as thin as this listener -- set flags, open gates, return; it
    * must not solve, publish or touch the solver state machine. The command
    * is still queued and applied on the service thread.
    */
    using ArrivalHook = std::function<void(const pfCmd_ns::pfCmd&)>;
    void setArrivalHook(ArrivalHook hook);

    virtual void on_requested_deadline_missed(
        DDS::DataReader_ptr reader,
        const DDS::RequestedDeadlineMissedStatus& status);

    virtual void on_requested_incompatible_qos(
        DDS::DataReader_ptr reader,
        const DDS::RequestedIncompatibleQosStatus& status);

    virtual void on_sample_rejected(
        DDS::DataReader_ptr reader,
        const DDS::SampleRejectedStatus& status);

    virtual void on_liveliness_changed(
        DDS::DataReader_ptr reader,
        const DDS::LivelinessChangedStatus& status);

    virtual void on_data_available(DDS::DataReader_ptr reader);

    virtual void on_subscription_matched(
        DDS::DataReader_ptr reader,
        const DDS::SubscriptionMatchedStatus& status);

    virtual void on_sample_lost(
        DDS::DataReader_ptr reader,
        const DDS::SampleLostStatus& status);

private:

    unsigned long long m_MyServiceId = 0ULL;

    // Guards m_Pending only. Held for the push and the drain and for nothing
    // else -- never across a DDS call and never while the solver manager runs.
    std::mutex m_Mutex;
    std::vector<pfCmd_ns::pfCmd> m_Pending;
    // Guarded by m_Mutex; copied out and called with no lock held.
    ArrivalHook m_ArrivalHook;
};
