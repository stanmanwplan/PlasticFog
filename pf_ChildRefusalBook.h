//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include <deque>
#include <mutex>
#include <set>
#include <string>
#include <vector>

/** A child's setup refusal as the parent heard it on PF_SERVICE_STATUS. */
struct pfChildRefusal
{
	unsigned long long originServiceId = 0ULL;
	std::string correlationId;
	std::string code;
	std::string scope;
	std::string detail;
	std::string submission;   // a leaf's, from `submission=` at the end of its detail
};

/** The campaign a parent waits for: its correlation id, its submission token and its children. */
struct pfRefusalWatch
{
	std::string correlationId;
	std::string submission;
	std::set<unsigned long long> children;
};

// A LEAF'S REFUSAL CARRIES NO CORRELATION. A
// subproblem module has no CID (the builder routes master roles only), so a
// leaf's setup refusal names its module's submission token at the END of its
// detail instead -- the key the readiness table already waits on. A watched
// child's refusal belongs to the watched campaign by its correlation when it
// carries one, else by that token.
inline std::string pfRefusalSubmissionOf(const std::string& detail)
{
	const std::string key = "submission=";
	const std::string::size_type at = detail.rfind(key);
	if (at == std::string::npos || (at != 0U && (at < 2U || detail.compare(at - 2U, 2U, "; ") != 0))) return std::string();
	const std::string token = detail.substr(at + key.size(), detail.find(';', at) - (at + key.size()));
	return token == "-" ? std::string() : token;
}

inline bool pfRefusalBelongsTo(const pfChildRefusal& refusal, const pfRefusalWatch& watch)
{
	if (watch.children.count(refusal.originServiceId) == 0U) return false;
	if (!refusal.correlationId.empty()) return refusal.correlationId == watch.correlationId;
	return !refusal.submission.empty() && refusal.submission == watch.submission;
}

/**
 * THE REFUSAL BOOK OF ONE MASTER: what the RMP manager knows about setup
 * refusals, its own and its children's. No DDS, no service, so a unit drives
 * it (tests/unit/pf_ReadinessTable_Tests.cpp).
 *
 * THE SETUP FLAG. Whether this master already published the refusal of its
 * current setup attempt, so the setup guard publishes only when nothing is
 * published yet. Its own mutex.
 *
 * THE CHILDREN'S REFUSALS. A child's correlated (or token-carrying) refusal is
 * HELD as it arrives on the DDS thread, the newest 16 kept and the oldest
 * dropped, whether or not the campaign it belongs to is watched yet. The
 * service thread WATCHES the campaign it waits for; a held or arriving refusal
 * that belongs to the watched campaign (pfRefusalBelongsTo()) becomes the
 * campaign's PENDING REJECTION, which the service thread TAKES once to publish
 * it. All of it under a second mutex, held only inside these calls: the caller
 * releases its waits, and publishes, after the call returns.
 */
class pf_ChildRefusalBook
{
public:
	/** Records whether this setup attempt's refusal is published (false clears it). */
	void noteSetupPublished(bool published)
	{
		std::lock_guard<std::mutex> lock(m_SetupMutex);
		m_SetupPublished = published;
	}

	/** True when this setup attempt's refusal is already published. */
	bool setupPublished() const
	{
		std::lock_guard<std::mutex> lock(m_SetupMutex);
		return m_SetupPublished;
	}

	/**
	 * Holds a child's refusal. True when it is the watched campaign's pending
	 * rejection at this point (it belongs to the watch and none is pending): the caller
	 * releases the campaign's waits, and \p submissionOut is the watched token.
	 */
	bool hold(const pfChildRefusal& refusal, std::string& submissionOut)
	{
		std::lock_guard<std::mutex> lock(m_ChildMutex);
		std::deque<pfChildRefusal>& held = m_Held;
		held.push_back(refusal);
		while (held.size() > 16U) held.pop_front();
		if (m_Watched
			&& pfRefusalBelongsTo(refusal, m_Watch)
			&& !m_HasPending)
		{
			m_Pending = refusal;
			m_HasPending = true;
			submissionOut = m_Watch.submission;
			return true;
		}
		return false;
	}

	/**
	 * Watches the campaign the caller waits for, clearing the pending
	 * rejection and its published mark. True when a refusal already held
	 * belongs to it (the first such one is pending at this point): the caller releases
	 * the campaign's waits.
	 */
	bool watch(const std::string& correlationId,
		const std::string& submission,
		const std::vector<unsigned long long>& children)
	{
		std::lock_guard<std::mutex> lock(m_ChildMutex);
		m_Published = false;
		m_HasPending = false;
		m_Watched = true;
		pfRefusalWatch& watch = m_Watch;
		watch.correlationId = correlationId;
		watch.submission = submission;
		watch.children = std::set<unsigned long long>(children.begin(), children.end());
		const std::deque<pfChildRefusal>& held = m_Held;
		for (std::deque<pfChildRefusal>::const_iterator it = held.begin(); it != held.end(); it++)
		{
			if (!pfRefusalBelongsTo(*it, watch)) continue;   // by correlation, else a leaf's token
			m_Pending = *it;
			m_HasPending = true;
			return true;
		}
		return false;
	}

	/** The watched campaign's pending rejection, taken once; false: none, or already taken. */
	bool take(pfChildRefusal& refusalOut)
	{
		std::lock_guard<std::mutex> lock(m_ChildMutex);
		if (!m_HasPending || m_Published) return false;
		refusalOut = m_Pending;
		m_Published = true;
		return true;
	}

private:
	mutable std::mutex m_SetupMutex;
	bool m_SetupPublished = false;

	mutable std::mutex m_ChildMutex;
	std::deque<pfChildRefusal> m_Held;
	bool m_Watched = false;
	pfRefusalWatch m_Watch;
	bool m_HasPending = false;
	pfChildRefusal m_Pending;
	bool m_Published = false;
};
