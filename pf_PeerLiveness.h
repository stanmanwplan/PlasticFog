//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include "pf_Clock.h"
#include <chrono>
#include <cstddef>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include <unistd.h>

/**
 * THE PEER-LIVENESS
 * SET -- one object per MASTER process (the root's RMP service, a mid's
 * manager), DDS-free, written only from the DDS listeners' threads under its
 * own mutex and READ by the two waits' slices (awaitChildrenReady() and
 * pf_ReplyTable::waitForBlock()). What a lost id does to a wait is decided in
 * the waits, never here.
 *
 * THE SIGNAL. Every pair's listener receives on_liveliness_changed and
 * on_subscription_matched, and a DDS status carries a PUBLICATION HANDLE, not
 * a service id. So the listener LEARNS the handle's id
 * from the samples it receives -- SampleInfo::publication_handle paired with
 * the sample's service id (a reply's subprobServiceId, a status record's
 * originServiceId, a resource response's subprobServiceId) -- and MARKS the
 * id lost when the status names the handle: a dead process shows as an
 * UNMATCH (alive_count down, or current_count_change -1; measured 2.0 s after
 * a SIGKILL), a frozen or unplugged one as
 * NOT-ALIVE (not_alive_count up after the DataReader's requested lease, 12.6 s
 * measured). A handle with no learned id marks
 * NOTHING: a child that sent nothing yet is the readiness window's to name.
 *
 * ALIVE AGAIN. alive_count up for a known handle clears its id's mark (a
 * SIGCONT, a plug); a NEW handle learning an id already marked lost clears the
 * mark too (a restarted child is alive again under its new handle) and retires
 * the handles learned for the id before it, whose alive signal then clears
 * nothing (markAlive()). A child
 * has several writers the master reads (its reply writer, its status writer),
 * so one id may be learned under several handles; marking any of them lost
 * marks the id, and the alive signal of any of them clears it.
 *
 * Header-only and free of every DDS type (the handle is a widened integer), so
 * tests/unit/pf_PeerLiveness_Tests.cpp drives it directly.
 */

/**
 * The lease every child's writer OFFERS (AUTOMATIC liveliness, in seconds): the
 * price pair's and the status writer's;
 * a master's readers REQUEST three times it. The records' `lease_s=`.
 */
inline constexpr int pf_PeerLeaseSeconds = 5;

/**
 * This process's hostname as gethostname() reads it, for the
 * `host=` field of a child's state.module_adopted record; "unknown" when it
 * cannot be read.
 */
inline std::string pf_PeerHostName()
{
	char name[256] = {0};
	if (::gethostname(name, sizeof(name) - 1U) != 0 || name[0] == '\0')
	{
		return std::string("unknown");
	}
	return std::string(name);
}

/** How a peer is lost: the association went (a dead process) or the lease
 *  expired (a frozen process, an unplugged host). */
enum class pf_PeerTransition
{
	None,
	Unmatched,
	NotAlive,
	Departed   // the child said it is going (state.service_departed)
};

inline const char* pf_PeerTransitionWord(pf_PeerTransition transition)
{
	switch (transition)
	{
	case pf_PeerTransition::Unmatched: return "unmatched";
	case pf_PeerTransition::NotAlive:  return "not_alive";
	case pf_PeerTransition::Departed:  return "departed";
	case pf_PeerTransition::None:      break;
	}
	return "none";
}

/** One lost peer: its service id, how it is lost and when the mark is made. */
struct pf_PeerLost
{
	unsigned long long serviceId = 0ULL;
	pf_PeerTransition transition = pf_PeerTransition::None;
	pf_RawClock::time_point since{};
};

class pf_PeerLiveness
{
public:
	/** A DDS InstanceHandle_t (a 32-bit integer), widened so no DDS header is needed here. */
	typedef long long Handle;

	pf_PeerLiveness() = default;
	pf_PeerLiveness(const pf_PeerLiveness&) = delete;
	pf_PeerLiveness& operator=(const pf_PeerLiveness&) = delete;

	/**
	 * DDS thread: a sample from \p handle named \p serviceId. The first sample
	 * from a handle learns it; a NEW handle learning an id that is marked lost
	 * clears the mark (the child is back under a new publication). A handle
	 * already learned is left as it is (its id does not change).
	 */
	void learn(Handle handle, unsigned long long serviceId, bool statusWriter = false)
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		const std::map<Handle, unsigned long long>::const_iterator known = m_IdOfHandle.find(handle);
		if (known != m_IdOfHandle.end()) return;
		// a service's status writer is the publication its departure comes from: the newest one is the live process's
		if (statusWriter) m_NewestStatusHandleOf[serviceId] = handle;
		// A NEW HANDLE FOR A LOST ID IS A RESTARTED CHILD: every handle learned
		// for the id before it belongs to the publication it replaced, and is
		// retired -- its alive signal clears nothing from here on.
		if (m_Lost.count(serviceId) != 0U)
		{
			for (const std::pair<const Handle, unsigned long long>& learned : m_IdOfHandle)
			{
				if (learned.second == serviceId) m_Retired.insert(learned.first);
			}
		}
		m_IdOfHandle[handle] = serviceId;
		m_NewestHandleOf[serviceId] = handle;
		m_Lost.erase(serviceId);
	}

	/**
	 * DDS thread: the status named \p handle lost. Marks the handle's id with
	 * \p transition and the current time; a later mark of the same id keeps the first
	 * transition and time (the first loss is the one the record names). False,
	 * and nothing marked, for a handle no sample has learned.
	 */
	bool markLost(Handle handle, pf_PeerTransition transition)
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		const std::map<Handle, unsigned long long>::const_iterator known = m_IdOfHandle.find(handle);
		if (known == m_IdOfHandle.end()) return false;
		// AN OLDER PUBLICATION'S LOSS IS NOT ITS SERVICE'S: once a replacement's
		// handle is learned, the old handle's unmatch marks nothing
		const std::map<unsigned long long, Handle>::const_iterator newest = m_NewestHandleOf.find(known->second);
		if (newest != m_NewestHandleOf.end() && newest->second != handle) return true;
		const std::map<unsigned long long, pf_PeerLost>::const_iterator marked = m_Lost.find(known->second);
		if (marked != m_Lost.end()) return true;
		pf_PeerLost lost;
		lost.serviceId = known->second;
		lost.transition = transition;
		lost.since = pf_RawClock::now();
		m_Lost[known->second] = lost;
		return true;
	}

	/**
	 * DDS thread: the service \p serviceId wrote its departure (state.service_departed) through the publication
	 * \p handle. Marked lost at once, with the transition `departed`, as a lost child is, so no wait for it lasts out
	 * its lease. False, and nothing marked, for a handle no sample has learned for the id, and for the departure of a
	 * publication a replacement's status writer has followed (the service is alive under its replacement); a later
	 * mark keeps the first, as markLost() does. A new publication of the id (a restart) clears it at learn(). The
	 * caller marks only its own children.
	 */
	bool markDeparted(unsigned long long serviceId, Handle handle)
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		const std::map<Handle, unsigned long long>::const_iterator known = m_IdOfHandle.find(handle);
		if (known == m_IdOfHandle.end() || known->second != serviceId) return false;
		// AN OLDER PUBLICATION'S DEPARTURE IS NOT ITS SERVICE'S: once a replacement's status writer is learned, the
		// departure the replaced process wrote marks nothing, as its unmatch marks nothing (markLost())
		if (m_Retired.count(handle) != 0U) return false;
		const std::map<unsigned long long, Handle>::const_iterator newest = m_NewestStatusHandleOf.find(serviceId);
		if (newest != m_NewestStatusHandleOf.end() && newest->second != handle) return false;
		if (m_Lost.count(serviceId) != 0U) return true;
		pf_PeerLost lost;
		lost.serviceId = serviceId;
		lost.transition = pf_PeerTransition::Departed;
		lost.since = pf_RawClock::now();
		m_Lost[serviceId] = lost;
		return true;
	}

	/**
	 * DDS thread: a known handle asserted liveliness again (alive_count up).
	 * Clears its id's mark; true when a mark is cleared. Any writer of the
	 * live child clears it (its reply writer, its status writer); a handle
	 * retired at a restart (learn()) clears nothing: a replaced publication's
	 * liveliness says nothing of its replacement's loss.
	 */
	bool markAlive(Handle handle)
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		const std::map<Handle, unsigned long long>::const_iterator known = m_IdOfHandle.find(handle);
		if (known == m_IdOfHandle.end()) return false;
		if (m_Retired.count(handle) != 0U) return false;
		return m_Lost.erase(known->second) != 0U;
	}

	/** The wait's question: is this id marked lost? */
	bool lost(unsigned long long serviceId) const
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		return m_Lost.count(serviceId) != 0U;
	}

	/** The same, with the mark (transition, since) copied out. */
	bool lost(unsigned long long serviceId, pf_PeerLost& out) const
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		const std::map<unsigned long long, pf_PeerLost>::const_iterator marked = m_Lost.find(serviceId);
		if (marked == m_Lost.end()) return false;
		out = marked->second;
		return true;
	}

	/** The marked ids among \p ids, in the order given; empty when none is. */
	std::vector<pf_PeerLost> lostAmong(const std::vector<unsigned long long>& ids) const
	{
		std::vector<pf_PeerLost> found;
		std::lock_guard<std::mutex> lock(m_Mutex);
		for (const unsigned long long id : ids)
		{
			const std::map<unsigned long long, pf_PeerLost>::const_iterator marked = m_Lost.find(id);
			if (marked != m_Lost.end()) found.push_back(marked->second);
		}
		return found;
	}

	/** The id a handle learned, or 0 for a handle no sample has named. */
	unsigned long long idOfHandle(Handle handle) const
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		const std::map<Handle, unsigned long long>::const_iterator known = m_IdOfHandle.find(handle);
		return known == m_IdOfHandle.end() ? 0ULL : known->second;
	}

	/** True when some handle learned this id (the set can speak about it). */
	bool knows(unsigned long long serviceId) const
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		for (const std::pair<const Handle, unsigned long long>& entry : m_IdOfHandle)
		{
			if (entry.second == serviceId) return true;
		}
		return false;
	}

	/** Forgets every handle and every mark. */
	void clear()
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		m_IdOfHandle.clear();
		m_Lost.clear();
		m_Retired.clear();
		m_NewestHandleOf.clear();
		m_NewestStatusHandleOf.clear();
	}

	std::size_t learnedCount() const
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		return m_IdOfHandle.size();
	}

	std::size_t lostCount() const
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		return m_Lost.size();
	}

	/** Milliseconds since a mark is made; 0 for an unmarked id. */
	long long lostForMs(unsigned long long serviceId) const
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		const std::map<unsigned long long, pf_PeerLost>::const_iterator marked = m_Lost.find(serviceId);
		if (marked == m_Lost.end()) return 0;
		return std::chrono::duration_cast<std::chrono::milliseconds>(
			pf_RawClock::now() - marked->second.since).count();
	}

private:
	mutable std::mutex m_Mutex;
	std::map<unsigned long long, Handle> m_NewestHandleOf;   // the newest handle learned for each id
	std::map<unsigned long long, Handle> m_NewestStatusHandleOf;   // the newest STATUS writer's handle learned for each id
	std::set<Handle> m_Retired;   // handles a restart replaced (learn()); a subset of the learned handles, emptied by clear()
	std::map<Handle, unsigned long long> m_IdOfHandle;
	std::map<unsigned long long, pf_PeerLost> m_Lost;
};

/**
 * THE MISSED-WINDOW SET -- a
 * master's memory, per OUTER campaign, of the children that MISSED a closed
 * readiness window or were marked peer_lost in it. A mid runs one inner
 * campaign per request of its parent; without this set it would wait its whole
 * readiness window in EVERY one of them for a child that will never report.
 * awaitChildrenReady() asks this
 * set first and names such a child at once --
 * `outcome=not_ready; missing=<id>; waited_ms=0; reason=missed_earlier_window`
 * -- resolved by the policy (substitute at once; abort at the first
 * window). The set is keyed by the campaign's submission token
 * (pf.submission): a token the set does not hold is a new outer campaign, and the set
 * is cleared for it (the mid's adoption of its next module is where that token
 * changes). DDS-free and header-only; written and read on the campaign thread,
 * guarded all the same (tests/unit/pf_PeerLiveness_Tests.cpp drives it).
 */
class pf_MissedWindowSet
{
public:
	/** Forgets everything when \p submission is not the token held; returns true then. */
	bool enter(const std::string& submission)
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		if (submission == m_Submission) return false;
		m_Submission = submission;
		m_Missed.clear();
		m_LostHow.clear();
		return true;
	}

	/** The children that missed a window (or were lost in it) of the held campaign. */
	void noteMissed(const std::string& submission, const std::vector<unsigned long long>& children)
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		if (submission != m_Submission)
		{
			m_Submission = submission;
			m_Missed.clear();
			m_LostHow.clear();
		}
		m_Missed.insert(children.begin(), children.end());
	}

	/**
	 * \p child is LOST inside a window of \p submission's campaign (\p transition: how, in the record's word). It is
	 * missed as well, and the set keeps how it is lost: a later wait of the same outer campaign names it at once, from
	 * whichever of the master's applications asks, and says so.
	 */
	void noteLost(const std::string& submission, unsigned long long child, const std::string& transition)
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		if (submission != m_Submission)
		{
			m_Submission = submission;
			m_Missed.clear();
			m_LostHow.clear();
		}
		m_Missed.insert(child);
		m_LostHow.emplace(child, transition);   // the first loss is the one the campaign names
	}

	/** How \p child is lost in an earlier window of \p submission's campaign; empty for one that only missed it. */
	std::string lostHow(const std::string& submission, unsigned long long child) const
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		if (submission != m_Submission) return std::string();
		const std::map<unsigned long long, std::string>::const_iterator found = m_LostHow.find(child);
		return found == m_LostHow.end() ? std::string() : found->second;
	}

	/** True when \p child missed an earlier window of \p submission's campaign. */
	bool missed(const std::string& submission, unsigned long long child) const
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		return submission == m_Submission && m_Missed.count(child) != 0U;
	}

	/** The ids among \p children that missed an earlier window of \p submission's campaign, in order. */
	std::vector<unsigned long long> missedAmong(
		const std::string& submission, const std::vector<unsigned long long>& children) const
	{
		std::vector<unsigned long long> found;
		std::lock_guard<std::mutex> lock(m_Mutex);
		if (submission != m_Submission) return found;
		for (const unsigned long long child : children)
		{
			if (m_Missed.count(child) != 0U) found.push_back(child);
		}
		return found;
	}

	void clear()
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		m_Submission.clear();
		m_Missed.clear();
		m_LostHow.clear();
	}

	std::size_t size() const
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		return m_Missed.size();
	}

private:
	mutable std::mutex m_Mutex;
	std::string m_Submission;
	std::set<unsigned long long> m_Missed;
	std::map<unsigned long long, std::string> m_LostHow;   // the missed children that were lost, and how (the transition's word)
};

/**
 * Whether a not-ready child's detail says the child is LOST: inside this window (`reason=peer_lost`) or inside an
 * earlier window of the same outer campaign (`earlier_reason=peer_lost`, beside `reason=missed_earlier_window`). The
 * envelope's degraded reason (`peer_lost`, not `children_not_ready`) is read through it.
 */
inline bool pf_NotReadyDetailNamesLost(const std::string& detail)
{
	return detail.find("; reason=peer_lost") != std::string::npos
		|| detail.find("; earlier_reason=peer_lost") != std::string::npos;
}
