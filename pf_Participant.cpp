//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_Clock.h"
#include "pf_Participant.h"

#include "pf_Error.h"

#include <sstream>
#include <chrono>
#include <cstdlib>
#include <cstring>

namespace
{
	/**
	 * THE PENDING TIMEOUT, read once per process. OpenDDS's
	 * Service_Participant pending_timeout bounds how long a writer's deletion
	 * waits for its pending samples to be transported (DataWriterImpl::
	 * wait_pending, through delete_datawriter and delete_contained_entities);
	 * its default is zero, which OpenDDS reads as NO timeout -- so a departure
	 * with a matched reader on a TCP link that is ESTABLISHED but dead would
	 * block until the link closes or the process is killed (300 s
	 * to the conductor's child deadline; 207 s until the cable is plugged back).
	 * PF_DDS_PENDING_TIMEOUT_SECONDS overrides the default of 5 s; parsed and
	 * clamped as the other knobs are (1..600), a bad value takes the default.
	 */
	long readPendingTimeoutSeconds()
	{
		constexpr long defaultSeconds = 5;
		constexpr long minSeconds = 1;
		constexpr long maxSeconds = 600;
		long effectiveSeconds = defaultSeconds;
		const char* const rawValue = std::getenv("PF_DDS_PENDING_TIMEOUT_SECONDS");
		if (rawValue != nullptr && rawValue[0] != '\0')
		{
			char* parseEnd = nullptr;
			const long parsed = std::strtol(rawValue, &parseEnd, 10);
			if (parseEnd == rawValue || *parseEnd != '\0')
			{
				PF_LOG_WARNING_NATIVE(
					pf_ErrorCategory::Configuration,
					pf_ErrorCodes::InvalidConfiguration,
					"variable=PF_DDS_PENDING_TIMEOUT_SECONDS; value=" << rawValue
						<< "; default_seconds=" << defaultSeconds,
					"The DDS pending timeout override is not a whole number of seconds; using the default.");
			}
			else
			{
				effectiveSeconds = parsed < minSeconds ? minSeconds : (parsed > maxSeconds ? maxSeconds : parsed);
				if (effectiveSeconds != parsed)
				{
					PF_LOG_WARNING_NATIVE(
						pf_ErrorCategory::Configuration,
						pf_ErrorCodes::InvalidConfiguration,
						"variable=PF_DDS_PENDING_TIMEOUT_SECONDS; requested_seconds=" << parsed
							<< "; minimum_seconds=" << minSeconds << "; maximum_seconds=" << maxSeconds
							<< "; clamped_seconds=" << effectiveSeconds,
						"The DDS pending timeout override was outside the permitted range and has been clamped.");
				}
			}
		}
		PF_LOG_INFO_NATIVE(
			pf_ErrorCategory::Configuration,
			pf_ErrorCodes::InvalidConfiguration,
			"variable=PF_DDS_PENDING_TIMEOUT_SECONDS; source="
				<< ((rawValue != nullptr && rawValue[0] != '\0') ? "environment" : "default")
				<< "; effective_seconds=" << effectiveSeconds,
			"Resolved the DDS pending timeout for this process: the bound on a writer's deletion draining its pending samples.");
		return effectiveSeconds;
	}
}

long pf_Participant::pendingTimeoutSeconds()
{
	static const long seconds = readPendingTimeoutSeconds();
	return seconds;
}

// THE TEARDOWN MODE -- the reading of PF_DDS_TEARDOWN, in
// readPendingTimeoutSeconds()'s shape but OUTSIDE the anonymous namespace: the
// submission (pf_Submit_Flow.cpp) consults it through teardownMode(). Unset or
// `auto` -> "auto" (the mask); `full` -> "full" (the full teardown
// even when a peer is lost, for measurement); any other value -> a WARNING
// record naming the variable and the value, then "auto" (as the pending reader
// takes its default). ONE INFO record per read; teardownMode() reads once.
const char* pf_Participant::readTeardownMode()
{
	const char* effective = "auto";
	const char* const rawValue = std::getenv("PF_DDS_TEARDOWN");
	const bool fromEnvironment = rawValue != nullptr && rawValue[0] != '\0';
	if (fromEnvironment)
	{
		if (std::strcmp(rawValue, "full") == 0)
		{
			effective = "full";
		}
		else if (std::strcmp(rawValue, "auto") != 0)
		{
			PF_LOG_WARNING_NATIVE(
				pf_ErrorCategory::Configuration,
				pf_ErrorCodes::InvalidConfiguration,
				"variable=PF_DDS_TEARDOWN; value=" << rawValue << "; default=auto",
				"The DDS teardown mode is neither auto nor full; using the default.");
		}
	}
	PF_LOG_INFO_NATIVE(
		pf_ErrorCategory::Configuration,
		pf_ErrorCodes::InvalidConfiguration,
		"variable=PF_DDS_TEARDOWN; source=" << (fromEnvironment ? "environment" : "default")
			<< "; effective=" << effective,
		"Resolved the DDS teardown mode for this process: auto keeps the lost-peer mask, full forces the full teardown for measurement.");
	return effective;
}

const char* pf_Participant::teardownMode()
{
	static const char* const mode = readTeardownMode();
	return mode;
}

pf_Participant::pf_Participant()
{

}

pf_Participant::~pf_Participant()
{
	
}

int pf_Participant::setParticipant(pf_Domain* domainPtr, int argc, ACE_TCHAR** argv)
{
	m_DomainPtr = domainPtr;

#if Debug_Output >= 1
	std::cout << "\npf_Participant::pf_Participant()\n";
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "argc = " << argc << "\n";
	    std::cout << pf_record.str();
	}
	for (int i = 0; i < argc; i++)
	{
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "argv[" << i << "] = ";
		    std::cout << pf_record.str();
		}
		for (unsigned int j = 0; int(argv[i][j]) != 0; j++)
		{
			std::cout << argv[i][j];
		}
		std::cout << "\n";
	}
#endif

	// Create the participant factory with the args that were
	// passed in from the app.
	m_Dpf = TheParticipantFactoryWithArgs(argc, argv);

	// The pending timeout, set once for this process after
	// the factory read its configuration -- every writer's deletion drains
	// for at most this long (the ack wait departOrderly() makes is bounded on
	// its own); a DCPSPendingTimeout the configuration already carries is
	// overridden, said by the record above.
	TheServiceParticipant->pending_timeout(
		OpenDDS::DCPS::TimeDuration(static_cast<time_t>(pendingTimeoutSeconds())));

	// Create DomainParticipant
	m_Participant_var =
		m_Dpf->create_participant
		(
			m_DomainPtr->getDomain(),
			PARTICIPANT_QOS_DEFAULT,
			0,
			OpenDDS::DCPS::DEFAULT_STATUS_MASK
		);

	if (!m_Participant_var)
	{
		PF_RETURN_ERROR_NATIVE(
			1,
			pf_ErrorCategory::Transport,
			pf_ErrorCodes::TransportInitializationFailed,
			"operation=create_participant",
			"Transport participant creation failed.");
	}

	return 0;
}

DDS::DomainParticipant_var pf_Participant::getDdsParticipant_var()
{
	return m_Participant_var;
}

void pf_Participant::deleteParticipant()
{
	// a participant that is never created has nothing to delete
	if (CORBA::is_nil(m_Participant_var.in()))
	{
		deleteFilteredTopics();
		return;
	}
	m_Participant_var->delete_contained_entities();
	deleteFilteredTopics();
	m_Dpf->delete_participant(m_Participant_var);
}

void pf_Participant::holdFilteredTopic(DDS::ContentFilteredTopic_ptr filteredTopic)
{
	if (CORBA::is_nil(filteredTopic)) return;
	m_FilteredTopics.push_back(DDS::ContentFilteredTopic::_duplicate(filteredTopic));
}

int pf_Participant::deleteFilteredTopics()
{
	int refused = 0;
	std::vector<DDS::ContentFilteredTopic_var> kept;
	for (DDS::ContentFilteredTopic_var& filteredTopic : m_FilteredTopics)
	{
		if (m_Participant_var->delete_contentfilteredtopic(filteredTopic.in()) != DDS::RETCODE_OK)
		{
			++refused;
			kept.push_back(filteredTopic);
		}
	}
	m_FilteredTopics.swap(kept);
	return refused;
}

pf_DepartureReport pf_Participant::departOrderly(
	const std::vector<DDS::DataWriter_ptr>& writers,
	const std::vector<DDS::Subscriber_ptr>& subscribers,
	long ackWaitMs,
	const char* teardown)
{
	pf_DepartureReport report;
	const pf_RawClock::time_point started = pf_RawClock::now();
	const auto elapsedMs = [&started]() -> long long
	{
		return std::chrono::duration_cast<std::chrono::milliseconds>(
			pf_RawClock::now() - started).count();
	};

	// 1. Every writer's samples acknowledged, inside one bounded budget; a budget of 0 asks for none (the caller knows
	//    a reader is lost: a wait on it can meet the transport clearing that peer's queue).
	bool timedOut = false;
	bool failed = false;
	for (DDS::DataWriter_ptr writer : writers)
	{
		if (CORBA::is_nil(writer)) continue;
		++report.writers;
		if (ackWaitMs <= 0L) continue;
		long long leftMs = static_cast<long long>(ackWaitMs) - elapsedMs();
		if (leftMs < 0) leftMs = 0;
		DDS::Duration_t wait;
		wait.sec = static_cast<CORBA::Long>(leftMs / 1000LL);
		wait.nanosec = static_cast<CORBA::ULong>((leftMs % 1000LL) * 1000000LL);
		const DDS::ReturnCode_t rc = writer->wait_for_acknowledgments(wait);
		if (rc == DDS::RETCODE_TIMEOUT) timedOut = true;
		else if (rc != DDS::RETCODE_OK) failed = true;
	}
	report.waitedMs = elapsedMs();
	report.acknowledged = (ackWaitMs <= 0L) ? "skipped" : failed ? "no" : (timedOut ? "timeout" : "yes");

	// 2. The writers, each from its publisher; then the publishers.
	std::vector<DDS::Publisher_var> publishers;
	for (DDS::DataWriter_ptr writer : writers)
	{
		if (CORBA::is_nil(writer)) continue;
		DDS::Publisher_var publisher = writer->get_publisher();
		if (CORBA::is_nil(publisher.in())) continue;
		publisher->delete_datawriter(writer);
		bool known = false;
		for (const DDS::Publisher_var& seen : publishers)
		{
			if (seen.in() == publisher.in()) known = true;
		}
		if (!known) publishers.push_back(publisher);
	}
	for (DDS::Publisher_var& publisher : publishers)
	{
		publisher->delete_contained_entities();
		m_Participant_var->delete_publisher(publisher.in());
	}

	// 3. The DataReaders and their subscribers.
	for (DDS::Subscriber_ptr subscriber : subscribers)
	{
		if (CORBA::is_nil(subscriber)) continue;
		subscriber->delete_contained_entities();
		m_Participant_var->delete_subscriber(subscriber);
	}

	// 4. What is left (the topics), the content-filtered topics
	// delete_contained_entities() leaves, then the
	// participant.
	m_Participant_var->delete_contained_entities();
	deleteFilteredTopics();
	m_Dpf->delete_participant(m_Participant_var);

	PF_LOG_INFO_NATIVE(
		pf_ErrorCategory::State,
		pf_ErrorCodes::StateClientDeparted,
		"phase=departure; order=orderly; writers=" << report.writers
			<< "; acknowledged=" << report.acknowledged
			<< "; waited_ms=" << report.waitedMs
			<< "; pending_timeout_s=" << pendingTimeoutSeconds()
			<< "; departure_ms=" << elapsedMs()
			<< "; teardown=" << (teardown != nullptr ? teardown : "full"),   // additive, at the end
		"This application departed in order: its writers acknowledged and deleted first, then its readers, then its participant.");
	return report;
}

