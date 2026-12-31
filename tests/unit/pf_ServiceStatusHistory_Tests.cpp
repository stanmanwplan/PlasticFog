//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_ServiceStatusHistory_Tests -- two origins' statuses to ONE recipient both
//  reach that recipient's readers.
//
//  PF_SERVICE_STATUS is keyed by recipient alone, so the statuses every origin
//  sends one recipient share one instance. Two writers (origins 10048 and 10049)
//  each publish one status to recipient 7001 while the application's reader and
//  a master's reader are held (their listeners detached, nothing taken); each
//  write is acknowledged before the next. Then each reader takes what it holds:
//  both statuses, byte for byte (under a history of depth 1 the second replaces
//  the first). The neighbor: one more status after the drain is one sample. The
//  endpoints' history is KEEP_LAST at pf_ServiceStatusHistoryDepth, volatile.
//
//  A real DDS participant: run through tests/tools/mid_resource_face.sh, which
//  gives it a private DCPSInfoRepo on its own port.

#include "pf_Child_Status_Listener.h"
#include "pf_Clock.h"
#include "pf_Domain.h"
#include "pf_ServiceStatus_Listener.h"
#include "pf_ServiceStatus_Writer.h"
#include "tests/unit/pf_TestSleep.h"

#include <chrono>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>

namespace
{
int g_Failures = 0;

void check(bool condition, const std::string& what)
{
    if (!condition) g_Failures++;
    std::cout << (condition ? "ok    " : "FAIL  ") << what << "\n";
}

void require(bool condition, const char* what)
{
    if (!condition) throw std::runtime_error(what);
}

bool waitForMatches(DDS::DataWriter_ptr writer, int readers)
{
    const auto deadline = pf_RawClock::now() + std::chrono::seconds(10);
    while (pf_RawClock::now() < deadline)
    {
        DDS::PublicationMatchedStatus status;
        if (writer->get_publication_matched_status(status) != DDS::RETCODE_OK) return false;
        if (status.current_count >= readers) return true;
        pf_TestSleepFor(std::chrono::milliseconds(10));
    }
    return false;
}

std::string identity(const pfMessenger::PF_SERVICE_STATUS& sample)
{
    return std::to_string(sample.recipient) + "|" + std::to_string(sample.originServiceId) + "|"
        + sample.correlationId.in() + "|" + sample.category.in() + "|" + sample.code.in() + "|"
        + sample.scope.in() + "|" + std::to_string(sample.iterCount) + "|" + sample.detail.in();
}

// The DataReader the subscriber holds for the topic, its listener detached so nothing is taken until the test takes.
pfMessenger::PF_SERVICE_STATUSDataReader_var heldReader(pf_Subscriber& subscriber, DDS::DataReader_var& raw)
{
    raw = subscriber.getSubscriber()->lookup_datareader(PF_SERVICE_STATUS_TOPIC_NAME);
    require(!CORBA::is_nil(raw.in()), "look up the status reader");
    require(raw->set_listener(DDS::DataReaderListener::_nil(), 0) == DDS::RETCODE_OK, "hold the status reader");
    pfMessenger::PF_SERVICE_STATUSDataReader_var reader = pfMessenger::PF_SERVICE_STATUSDataReader::_narrow(raw.in());
    require(!CORBA::is_nil(reader.in()), "narrow the status reader");
    return reader;
}

std::set<std::string> takeAll(pfMessenger::PF_SERVICE_STATUSDataReader_ptr reader, unsigned& samples)
{
    std::set<std::string> got;
    samples = 0U;
    pfMessenger::PF_SERVICE_STATUS sample;
    DDS::SampleInfo info;
    while (reader->take_next_sample(sample, info) == DDS::RETCODE_OK)
    {
        if (!info.valid_data) continue;
        samples++;
        got.insert(identity(sample));
    }
    return got;
}

int run(int argc, ACE_TCHAR** argv)
{
    pf_Domain domain;
    domain.setDomain(412);
    pf_Participant participant;
    pf_Publisher publisher;
    pf_Subscriber applicationSubscriber;
    pf_Subscriber masterSubscriber;
    pf_ServiceStatus_Writer writerA;
    pf_ServiceStatus_Writer writerB;
    pf_ServiceStatus_Reader applicationReader;
    pf_Child_Status_Reader masterReader;
    require(participant.setParticipant(&domain, argc, argv) == 0, "participant");
    require(publisher.setPublisher(&participant) == 0, "publisher");
    require(applicationSubscriber.setSubscriber(&participant) == 0, "application subscriber");
    require(masterSubscriber.setSubscriber(&participant) == 0, "master subscriber");
    require(applicationReader.setReader(&participant, &applicationSubscriber, nullptr) == 0, "application reader");
    require(masterReader.setReader(7001ULL, &participant, &masterSubscriber) == 0, "master reader");
    DDS::DataReader_var applicationRaw, masterRaw;
    pfMessenger::PF_SERVICE_STATUSDataReader_var application = heldReader(applicationSubscriber, applicationRaw);
    pfMessenger::PF_SERVICE_STATUSDataReader_var master = heldReader(masterSubscriber, masterRaw);
    require(writerA.setWriter(&participant, &publisher) == 0, "writer of origin 10048");
    require(writerB.setWriter(&participant, &publisher) == 0, "writer of origin 10049");
    require(waitForMatches(writerA.dataWriter(), 2) && waitForMatches(writerB.dataWriter(), 2), "both writers match both readers");
    const DDS::Duration_t ackWait = {10, 0};

    require(writerA.publish(7001, 10048, "campaign-a", "solver", "solver.failure", "subproblem:10048", 3, "A:exact-bytes") == 0,
            "publish origin 10048");
    require(writerA.dataWriter()->wait_for_acknowledgments(ackWait) == DDS::RETCODE_OK, "origin 10048 acknowledged");
    require(writerB.publish(7001, 10049, "campaign-b", "state", "state.module_adopted", "subproblem:10049", 4, "B:exact-bytes") == 0,
            "publish origin 10049");
    require(writerB.dataWriter()->wait_for_acknowledgments(ackWait) == DDS::RETCODE_OK, "origin 10049 acknowledged");

    const std::set<std::string> both = {
        "7001|10048|campaign-a|solver|solver.failure|subproblem:10048|3|A:exact-bytes",
        "7001|10049|campaign-b|state|state.module_adopted|subproblem:10049|4|B:exact-bytes"};
    unsigned samples = 0U;
    const std::set<std::string> applicationGot = takeAll(application.in(), samples);
    std::cout << "      application reader: " << samples << " sample(s)\n";
    check(samples == 2U && applicationGot == both, "the application's reader holds both origins' statuses to one recipient");
    const std::set<std::string> masterGot = takeAll(master.in(), samples);
    std::cout << "      master reader: " << samples << " sample(s)\n";
    check(samples == 2U && masterGot == both, "a master's reader holds both origins' statuses to one recipient");

    // the endpoints' history
    DDS::DataWriterQos writerQos;
    DDS::DataReaderQos applicationQos, masterQos;
    require(writerA.dataWriter()->get_qos(writerQos) == DDS::RETCODE_OK, "writer qos");
    require(applicationRaw->get_qos(applicationQos) == DDS::RETCODE_OK, "application reader qos");
    require(masterRaw->get_qos(masterQos) == DDS::RETCODE_OK, "master reader qos");
    check(writerQos.history.kind == DDS::KEEP_LAST_HISTORY_QOS && writerQos.history.depth == pf_ServiceStatusHistoryDepth,
          "the writer keeps the last pf_ServiceStatusHistoryDepth samples of an instance (it never blocks)");
    check(applicationQos.history.kind == DDS::KEEP_LAST_HISTORY_QOS && applicationQos.history.depth == pf_ServiceStatusHistoryDepth
              && masterQos.history.kind == DDS::KEEP_LAST_HISTORY_QOS && masterQos.history.depth == pf_ServiceStatusHistoryDepth,
          "both readers keep the last pf_ServiceStatusHistoryDepth samples of an instance");
    check(writerQos.durability.kind == DDS::VOLATILE_DURABILITY_QOS && applicationQos.durability.kind == DDS::VOLATILE_DURABILITY_QOS
              && masterQos.durability.kind == DDS::VOLATILE_DURABILITY_QOS,
          "every endpoint stays volatile: a late reader is handed no earlier campaign's status");

    // the neighbor: one status after the drain is one sample
    require(writerA.publish(7001, 10048, "campaign-c", "state", "state.module_adopted", "subproblem:10048", 5, "C:exact-bytes") == 0,
            "publish one more");
    require(writerA.dataWriter()->wait_for_acknowledgments(ackWait) == DDS::RETCODE_OK, "acknowledged");
    const std::set<std::string> one = takeAll(application.in(), samples);
    check(samples == 1U && one.count("7001|10048|campaign-c|state|state.module_adopted|subproblem:10048|5|C:exact-bytes") == 1U,
          "one status after the drain is one sample");

    participant.deleteParticipant();
    return g_Failures == 0 ? 0 : 1;
}
}  // namespace

int ACE_TMAIN(int argc, ACE_TCHAR** argv)
{
    int rc = 1;
    try
    {
        rc = run(argc, argv);
    }
    catch (const std::exception& error)
    {
        std::cout << "FAIL  " << error.what() << "\n";
        rc = 1;
    }
    TheServiceParticipant->shutdown();
    return rc;
}
