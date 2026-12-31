//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include <iostream>
#include <atomic>
#include <mutex>
using namespace std;

//#include "pf_Includes.h"
#include "pf_Globals.h"
#include "pf_Shared.h"
#include "pf_SyncGate.h"
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

/**
* What one UTILIZE reply did: accepted (stored, the ready flag
* set and the gate opened) or dropped as the reply to another request. The
* listener writes the records; pf_Utilize decides.
*/
struct pf_UtilizeReplyOutcome
{
	bool accepted = false;
	bool staleReadyReset = false;   // accepted while the prior result is still marked ready
	std::string requestId;          // the reply's REQ, empty when it carried none
	std::string expectedRequestId;  // the request outstanding, empty when none is
};

/**
* How one registry query ended, as pf_Submit_Flow's
* resolveQueries() reports it: resolved; a count shortfall (the registry
* answered with fewer services than asked); the request never reached the
* Register (its PF_COMMANDS write failed); or no reply inside the window. The
* write failure is kept apart from the unanswered request: the contract gives
* a transport failure 6, not 5 (pf_Submit_Flow.h).
*/
enum class pf_RegisterQueryOutcome
{
	Resolved,
	Shortfall,
	TransportFailed,
	Unanswered
};

/**
* The pf_App exit code for a query that did not resolve: 8 for a shortfall
* (exit_ServicesUnavailable), 6 for a transport failure (exit_Transport), 5 for
* an unanswered request (exit_PlacementUnresolved, as before); 0 for Resolved.
*/
int pf_RegisterQueryExitCode(pf_RegisterQueryOutcome outcome);

/**
* ONE registered service
* the Register left out of the last accepted reply for a heartbeat older than
* its liveness window, as the reply's LXR=<id>@<host>:<age_ms> option names it
* (pf_RegistryQueryHandler::LivenessExcludedRowOption, at most 16 per reply):
* the service id, the host it registered from (`unknown` when the Register
* holds none) and the age of its last heartbeat in milliseconds.
*/
struct pf_LivenessExcludedRow
{
	unsigned long long serviceId = 0ULL;
	std::string host;
	long long ageMs = 0LL;
};

class pf_Utilize
{
private:
	std::atomic<bool> m_Ready;

	/**
	* The UTILIZE reply, reached through the shared-object
	* slot. The commands listener builds each reply as a NEW map and stores it
	* here on its DDS thread; a reader on main loads it ONCE and reads the copy
	* it got, so a later reply replaces the slot's map and never the one being
	* read. A stored map is never mutated (docs/design/shared_object_rule.md).
	*/
	pf_Shared<const unordered_multimap<string, unsigned long long>> m_UtilizeMap;

	/**
	* The request id of the query this application has
	* outstanding (the REQ option of its cmd_REQUEST, echoed by the Register on
	* its cmd_UTILIZE). Set by main before the query is published, read by the
	* commands listener; empty until the first query, when no reply is this
	* application's.
	*/
	pf_Shared<const std::string> m_ExpectedRequest;

public:
	pf_Utilize();
	~pf_Utilize();

	void setReady(bool readyFlag);
	bool getReady();

	/** Publishes \p utilizeMap as the next reply (a new immutable map). */
	void setUtilizeMap(unordered_multimap<std::string, unsigned long long> utilizeMap);
	/** The current reply, loaded once; never null (empty before a reply). */
	std::shared_ptr<const unordered_multimap<std::string, unsigned long long>> getUtilizeMap() const;

	/** The option that carries the request id, both ways. */
	static const char* requestOption() { return "REQ"; }
	/** A fresh request id: 64 random bits in hex. */
	static std::string makeRequestId();

	/** The request this application waits on; a reply to any other is dropped. */
	void setExpectedRequest(const std::string& requestId);
	std::string getExpectedRequest() const;

	/**
	* THE UTILIZE RULE, for the commands listener. A reply is
	* this application's only when its REQ equals the request outstanding; any
	* other -- the Register's durable copy of a previous application's reply,
	* a reply to an earlier query of this one, a reply with no REQ -- changes
	* nothing and is returned not accepted. A matching reply is stored as a new
	* map (its N/S options), the ready flag set and \p gate_ptr (when not null)
	* opened, in that order (the payload before the gate).
	*/
	pf_UtilizeReplyOutcome acceptReply(
		const std::vector<std::pair<std::string, std::string>>& options,
		pf_SyncGate* gate_ptr);

	/**
	 * The stale services the Register says the
	 * queries of the last accepted reply left out -- the sum of its LX=<type>=<n>
	 * options; a reply that carries none reads 0.
	 */
	unsigned long long getLivenessExcluded() const { return m_LivenessExcluded.load(); }

	/**
	 * The rows behind that count -- one per LXR option of
	 * the last accepted reply, in the reply's order (at most 16, the Register's
	 * cap); empty when the reply named none. A copy, taken under the rows' own
	 * mutex: the commands listener stores them on its DDS thread before the
	 * gate opens, as it stores the count, and main reads them after.
	 */
	std::vector<pf_LivenessExcludedRow> getLivenessExcludedRows() const;

private:
	std::atomic<unsigned long long> m_LivenessExcluded{0ULL};
	mutable std::mutex m_LivenessExcludedRowsMutex;
	std::vector<pf_LivenessExcludedRow> m_LivenessExcludedRows;
};

