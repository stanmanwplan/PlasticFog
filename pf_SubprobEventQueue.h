//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include "pf_Globals.h"

class pf_Subprob_Module;

/**
* A snapshot of one REDUCED_COSTS sample, taken by pf_ReducedCosts_Listener and
* handed to the subproblem service's event loop.
*
* Terminology: the payload is the RMP's reduced-cost vector.
* The wire type is called REDUCED_COSTS and the in-memory holder is
* pf_ReducedCosts.
*
* Everything here is held BY VALUE. The listener returns as soon as it has
* enqueued, so nothing may point back into a DDS sample, into the DataReader's
* buffers, or into a pf_Commands the listener owns.
*/
struct pf_ReducedCostsSnapshot
{
	unsigned long long rmpId = 0ULL;
	unsigned long long rmpServiceId = 0ULL;
	unsigned long long subprobId = 0ULL;
	unsigned long long subprobServiceId = 0ULL;
	unsigned long iterCount = 0UL;

	/**
	* Reserved ALPS search-tree node id carried by the request. The reply
	* echoes it unchanged. Always 0 in this release.
	*/
	unsigned long long searchNodeId = 0ULL;

	/**
	* The request's own correlation id and the campaign it names (the id's
	* submission field; namesCampaign is false for an id that names none).
	* The reply and every record about THIS request are stamped from here:
	* by the time a queued request is answered the listener's thread may
	* have accepted a sample of another campaign and adopted it.
	*/
	std::string correlationId;
	std::string campaign;
	bool namesCampaign = false;

	/**
	* True when the listener took THIS request as its campaign's boundary
	* (pf_PriceWatermark::judgeRequest(), decided where the sample is
	* accepted): the event loop adopts the held module of this request's
	* campaign before it answers this request, and for no other.
	*/
	bool campaignBoundary = false;

	/** The reduced-cost vector itself. */
	pfVar_ns::DecompVarList reducedCosts;

	/**
	* The commands that rode along with the sample, copied by value.
	* R6 ownership inoculation: no raw pf_Command* is ever retained.
	*/
	std::vector<pfCmd_ns::pfCmd> commands;
};

/**
* A snapshot of one RESOURCE_ALLOCATION sample.
*
* Spelled out here rather than reusing pf_AllocationSnapshot from the listener
* header for the reason this file already embodies: the queue is the boundary
* between a DDS receive thread and the service's own thread, and it stays free
* of the generated wire types so that nothing on it can point back into a
* sample the DataReader is about to reclaim. Everything is BY VALUE, exactly as
* pf_ReducedCostsSnapshot is.
*/
struct pf_AllocationEventSnapshot
{
	unsigned long long rmpId = 0ULL;
	unsigned long long rmpServiceId = 0ULL;
	unsigned long long subprobId = 0ULL;
	unsigned long long subprobServiceId = 0ULL;
	unsigned long iterCount = 0UL;

	/** Reserved; the response echoes it unchanged. Always 0 in this release. */
	unsigned long long searchNodeId = 0ULL;

	std::string payloadKind;
	std::string payloadJson;

	std::vector<pfCmd_ns::pfCmd> commands;
};

/** What woke the subproblem service's event loop. */
enum class pf_SubprobEventKind
{
	ModuleArrived,
	ReducedCostsArrived,
	AllocationArrived,
	Stop
};

/**
* One event on the subproblem service's queue.
*
* ModuleArrived carries a pf_Subprob_Module that the SUBPROB_MODULE listener
* allocated on the heap and has handed over; the event loop owns it from then
* on, exactly as the listener's direct manage() call used to.
*/
struct pf_SubprobEvent
{
	pf_SubprobEventKind kind = pf_SubprobEventKind::Stop;
	pf_Subprob_Module* module_ptr = nullptr;
	pf_ReducedCostsSnapshot reducedCosts;
	pf_AllocationEventSnapshot allocation;
};

/**
* The subproblem service's event queue.
*
* Both listeners parse, snapshot, enqueue and return, and every solve runs on
* the service's own thread -- never inside a DDS callback, on an OpenDDS
* receive thread, and with no main loop spinning on a ready flag.
*
* The queue is also the wakeup, so no main loop spins: this is
* the pf_SyncGate intent satisfied with a queue rather than a gate.
*
* Thread safety: a mutex plus a condition variable. Producers are the two DDS
* receive threads and the signal-driven shutdown path; the single consumer is
* the service main.
*/
class pf_SubprobEventQueue
{
public:

	/** Enqueues a pf_Subprob_Module handoff and wakes the event loop. */
	void postModuleArrived(pf_Subprob_Module* module_ptr);

	/** Enqueues a reduced-cost vector snapshot and wakes the event loop. */
	void postReducedCostsArrived(const pf_ReducedCostsSnapshot& snapshot);

	/** Enqueues a resource allocation snapshot and wakes the event loop. */
	void postAllocationArrived(const pf_AllocationEventSnapshot& snapshot);

	/**
	* Enqueues a Stop and wakes the event loop. Idempotent: a second Stop is
	* harmless, because the loop leaves on the first one it sees.
	*/
	void requestStop();

	/**
	* Waits up to \p timeoutMilliseconds for an event.
	*
	* Returns true when \p event is filled, false on timeout. The bounded wait
	* is what lets the loop re-check g_StopRequested, which a signal handler
	* can set without touching this queue.
	*/
	bool waitForEvent(pf_SubprobEvent& event, int timeoutMilliseconds);

	std::size_t size() const;

private:

	mutable std::mutex m_Mutex;
	std::condition_variable m_Condition;
	std::deque<pf_SubprobEvent> m_Events;
};
