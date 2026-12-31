//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_Control_Commands_Reader.h"

#include "pf_Error.h"

pf_Control_Commands_Reader::pf_Control_Commands_Reader()
{
}

pf_Control_Commands_Reader::~pf_Control_Commands_Reader()
{
}

int pf_Control_Commands_Reader::setReader(
    unsigned long long myServiceId,
    pf_Participant* participant_ptr,
    pf_FilteredTopic* topic_ptr,
    pf_Subscriber* subscriber_ptr,
    DDS::DataReaderQos drQos)
{
    try
    {
        if (participant_ptr == nullptr
            || topic_ptr == nullptr
            || subscriber_ptr == nullptr)
        {
            PF_RETURN_ERROR(
                1,
                pf_ErrorCategory::Validation,
                pf_ErrorCodes::InvalidArgument,
                "An RMP commands reader requires a participant, a filtered topic and a subscriber.");
        }

        m_Id = myServiceId;
        m_Participant_ptr = participant_ptr;
        m_Topic_ptr = topic_ptr;
        m_Subscriber_ptr = subscriber_ptr;
        m_DrQos = drQos;

        m_Listener = new pf_Control_Commands_Listener;
        m_Listener->set_MyServiceId(myServiceId);

        // Reference handling is copied from pf_AppService_Commands_Reader
        // verbatim: the _var assumes the reference `new` created, and
        // create_datareader takes its own, so m_Listener stays valid for the
        // reader's lifetime -- the process lifetime here -- while the local
        // _var releases only its own reference on the way out. Adding an
        // explicit _add_ref() here would leak exactly one reference.
        DDS::DataReaderListener_var listener(m_Listener);

        m_DataReader = m_Subscriber_ptr->getSubscriber()->create_datareader(
            m_Topic_ptr->getContentFilteredTopic(),
            drQos,
            listener,
            OpenDDS::DCPS::DEFAULT_STATUS_MASK);

        if (!m_DataReader)
        {
            PF_RETURN_ERROR_NATIVE(
                1,
                pf_ErrorCategory::Transport,
                pf_ErrorCodes::TransportEntityCreationFailed,
                "operation=create_datareader",
                "Transport reader creation failed.");
        }

        m_Reader = pfMessenger::PF_COMMANDSDataReader::_narrow(m_DataReader);

        if (!m_Reader)
        {
            PF_RETURN_ERROR_NATIVE(
                1,
                pf_ErrorCategory::Transport,
                pf_ErrorCodes::TransportTypeMismatch,
                "operation=_narrow",
                "Transport entity did not match the expected message type.");
        }

        return 0;
    }
    catch (const CORBA::Exception&)
    {
        PF_RETURN_ERROR(
            1,
            pf_ErrorCategory::Transport,
            pf_ErrorCodes::TransportExternalException,
            "Transport middleware raised an exception.");
    }
}

pfMessenger::PF_COMMANDSDataReader_var pf_Control_Commands_Reader::getReader()
{
    return m_Reader;
}

pf_Control_Commands_Listener* pf_Control_Commands_Reader::getListener()
{
    return m_Listener;
}
