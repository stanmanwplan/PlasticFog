#include <sstream>
//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_FilteredTopic.h"

#include "pf_Error.h"
pf_FilteredTopic::pf_FilteredTopic()
{

}

pf_FilteredTopic::~pf_FilteredTopic()
{

}

int pf_FilteredTopic::setContentFilteredTopic
(
    pf_Participant* participant_ptr,
    pf_Topic* topic_ptr,
    string contentFilteredExpression,
    string cftName
)
{
#if Debug_Output >= 1
    std::cout << "\npf_FilteredTopic::setContentFilteredTopic()\n";
#endif

    m_Participant_ptr = participant_ptr;
    m_Topic_ptr = topic_ptr;
    m_ContentFilteredExpression = contentFilteredExpression;

#if Debug_Output >= 1
    {
        std::ostringstream pf_record;
        pf_record.copyfmt(std::cout);
        pf_record << "m_ContentFilteredExpression = " << m_ContentFilteredExpression << "\n";
        std::cout << pf_record.str();
    }
    CORBA::String_var theTopicName = m_Topic_ptr->getTopic()->get_name();
    {
        std::ostringstream pf_record;
        pf_record.copyfmt(std::cout);
        pf_record << "m_Topic_ptr->getTopic()->get_name() = " << theTopicName.in() << "\n";
        std::cout << pf_record.str();
    }
    #endif

    m_ContentFilteredTopic_ptr =
        m_Participant_ptr->getDdsParticipant_var()->create_contentfilteredtopic
        (
            cftName.c_str(),
            m_Topic_ptr->getTopic(),
            m_ContentFilteredExpression.c_str(),
            DDS::StringSeq()
        );

    if (!m_ContentFilteredTopic_ptr)
    {
        PF_RETURN_ERROR_NATIVE(
            1,
            pf_ErrorCategory::Transport,
            pf_ErrorCodes::TransportFilterFailed,
            "operation=create_content_filtered_topic",
            "Transport content-filtered topic creation failed.");
    }

    // The participant's teardown deletes it (see
    // pf_Participant::holdFilteredTopic); this wrapper only releases its _var.
    m_Participant_ptr->holdFilteredTopic(m_ContentFilteredTopic_ptr.in());

#if Debug_Output >= 1
     CORBA::String_var theFilteredTopicName = m_ContentFilteredTopic_ptr->get_name();
     {
         std::ostringstream pf_record;
         pf_record.copyfmt(std::cout);
         pf_record << "m_ContentFilteredTopic_ptr->get_name() = " << theFilteredTopicName.in() << "\n";
         std::cout << pf_record.str();
     }
#endif

    return 0;
}

DDS::ContentFilteredTopic_var pf_FilteredTopic::getContentFilteredTopic()
{
    return m_ContentFilteredTopic_ptr;
}
