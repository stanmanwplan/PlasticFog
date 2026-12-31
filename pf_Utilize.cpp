//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_Clock.h"
#include "pf_Utilize.h"
#include "pf_Submit_Flow.h"   // the exit codes pf_RegisterQueryExitCode() returns

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <random>
#include <sstream>

pf_Utilize::pf_Utilize()
{
	m_Ready = false;
	m_UtilizeMap.store(std::make_shared<const std::unordered_multimap<std::string, unsigned long long>>());
}

pf_Utilize::~pf_Utilize()
{

}

void pf_Utilize::setReady(bool readyFlag)
{
	m_Ready.store(readyFlag);
}

bool pf_Utilize::getReady()
{
	return m_Ready.load();
}

void pf_Utilize::setUtilizeMap(std::unordered_multimap<std::string, unsigned long long> utilizeMap)
{
	m_UtilizeMap.store(
		std::make_shared<const std::unordered_multimap<std::string, unsigned long long>>(std::move(utilizeMap)));
}

std::shared_ptr<const std::unordered_multimap<std::string, unsigned long long>> pf_Utilize::getUtilizeMap() const
{
	return m_UtilizeMap.load();
}

std::string pf_Utilize::makeRequestId()
{
	std::random_device device;
	std::uint64_t bits = (static_cast<std::uint64_t>(device()) << 32) ^ static_cast<std::uint64_t>(device());
	bits ^= static_cast<std::uint64_t>(pf_RawClock::now().time_since_epoch().count());
	std::ostringstream id;
	id << std::hex;
	id.width(16);
	id.fill('0');
	id << bits;
	return id.str();
}

void pf_Utilize::setExpectedRequest(const std::string& requestId)
{
	m_ExpectedRequest.store(std::make_shared<const std::string>(requestId));
}

std::string pf_Utilize::getExpectedRequest() const
{
	const std::shared_ptr<const std::string> expected_ptr = m_ExpectedRequest.load();
	return expected_ptr ? *expected_ptr : std::string();
}

std::vector<pf_LivenessExcludedRow> pf_Utilize::getLivenessExcludedRows() const
{
	std::lock_guard<std::mutex> lock(m_LivenessExcludedRowsMutex);
	return m_LivenessExcludedRows;
}

pf_UtilizeReplyOutcome pf_Utilize::acceptReply(
	const std::vector<std::pair<std::string, std::string>>& options,
	pf_SyncGate* gate_ptr)
{
	pf_UtilizeReplyOutcome outcome;
	for (const auto& option : options)
	{
		if (option.first == requestOption()) outcome.requestId = option.second;
	}
	outcome.expectedRequestId = getExpectedRequest();
	if (outcome.expectedRequestId.empty() || outcome.requestId != outcome.expectedRequestId)
	{
		return outcome;
	}

	if (getReady())
	{
		outcome.staleReadyReset = true;
		setReady(false);
	}

	std::unordered_multimap<std::string, unsigned long long> utilizeMap;
	std::string rangeName;
	for (const auto& option : options)
	{
		if (option.first == "N") // The (N)ame of the utilize category
		{
			rangeName = option.second;
		}
		if (option.first == "S") // The (S)ervice ID of the returned service instance
		{
			// Inserted under the range name (a non-unique key).
			utilizeMap.insert({rangeName, std::strtoull(option.second.c_str(), nullptr, 10)});
		}
	}
	setUtilizeMap(std::move(utilizeMap));

	// The Register's count of the stale services
	// its queries left out, LX=<type>=<n> per type (pf_RegistryQueryHandler::
	// LivenessExcludedOption); a reply that names none reads 0.
	unsigned long long livenessExcluded = 0ULL;
	for (const auto& option : options)
	{
		if (option.first != "LX") continue;
		const std::string::size_type equals = option.second.rfind('=');
		if (equals != std::string::npos)
		{
			livenessExcluded += std::strtoull(option.second.c_str() + equals + 1, nullptr, 10);
		}
	}
	// The rows behind the count, one
	// LXR=<id>@<host>:<age_ms> option per excluded service (the Register's
	// reportLivenessExclusions, at most 16), kept beside it for exit 8's report;
	// an option that does not parse is skipped, as the count's rule is.
	std::vector<pf_LivenessExcludedRow> excludedRows;
	for (const auto& option : options)
	{
		if (option.first != "LXR") continue;
		const std::string::size_type at = option.second.find('@');
		const std::string::size_type colon = option.second.rfind(':');
		if (at == std::string::npos || colon == std::string::npos || colon < at) continue;
		pf_LivenessExcludedRow row;
		row.serviceId = std::strtoull(option.second.c_str(), nullptr, 10);
		row.host = option.second.substr(at + 1, colon - at - 1);
		row.ageMs = std::strtoll(option.second.c_str() + colon + 1, nullptr, 10);
		excludedRows.push_back(row);
	}
	{
		std::lock_guard<std::mutex> lock(m_LivenessExcludedRowsMutex);
		m_LivenessExcludedRows.swap(excludedRows);
	}
	m_LivenessExcluded.store(livenessExcluded);
	setReady(true);

	// The payload is published before the gate opens: a waiter that observes
	// an open gate loads the reply from the slot.
	if (gate_ptr) gate_ptr->open();
	outcome.accepted = true;
	return outcome;
}

int pf_RegisterQueryExitCode(pf_RegisterQueryOutcome outcome)
{
	switch (outcome)
	{
	case pf_RegisterQueryOutcome::Resolved:
		return pf_Submit_Flow::exit_Ok;
	case pf_RegisterQueryOutcome::Shortfall:
		return pf_Submit_Flow::exit_ServicesUnavailable;
	case pf_RegisterQueryOutcome::TransportFailed:
		return pf_Submit_Flow::exit_Transport;
	case pf_RegisterQueryOutcome::Unanswered:
		// An unanswered Register request is a transport
		// error too (the contract's "transport or publish error"), exit 6.
		return pf_Submit_Flow::exit_Transport;
	}
	return pf_Submit_Flow::exit_PlacementUnresolved;
}
