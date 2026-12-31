//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include <iostream>
#include <atomic>
#include <functional>
using namespace std;

#include "pf_Globals.h"
#include "pf_Rmp_Module.h"
#include "pf_SampleHandoffQueue.h"
#include <string>
#include <unordered_map>

/**
* WHAT THE LISTENER OFFERED THE QUEUE, read off
* the module before the offer (once queued, the module is main's) and handed
* to the admission observer after it: the module's identity, its campaign as
* the submitting application knows it (CID and RT), whether it is a ROOT's
* SUBMISSION (no pf.mid.is_subprob, carries cmd_SETUP, no update's
* attribute), the depth after the offer, and whether the bound refused it.
*/
struct pf_RmpAdmission
{
	unsigned long long rmpId = 0ULL;
	unsigned long long recipient = 0ULL;
	unsigned long long returnTo = 0ULL;
	std::string correlationId;
	std::string submission;
	bool rootSubmission = false;
	bool refused = false;
	std::size_t depth = 0U;
};

/**
* THE RMP MODULE HANDOFF IS A QUEUE OWNED BY MAIN.
*
* The RMP listener push()es every module it builds and returns at once; the
* service main takes them, oldest first and one per turn of its loop
* (App_Rmp_Service.cpp), and manages each. A plain pointer and a ready flag
* would make a module arriving while the previous one still waits spin the
* RMP's ONE inbound DDS thread for up to 60 s -- no SUBPROB_SOLUTION, status
* or command sample reaching the service meanwhile -- and then discard it,
* and main's reset of the flag would race the listener's next store of the
* pointer. A module that must wait (main is in a
* campaign, a mid is inside a pricing request, a module waits for quiescence)
* waits here, not in a listener thread.
*
* BOUNDED: at most kModuleCapacity modules wait. push() refuses one more, and
* the listener names it (its id, the depth and the bound) and frees it, so a
* master that stops collecting cannot grow without limit and no module is
* ever dropped silently.
*
* OWNERSHIP: a queued module is the queue's until main takes it, and the
* solver manager's from manage() on (docs/design/pf_commands_ownership.md
* section 6).
*/
class pf_Utilize_Rmp
{
public:

	/** The bound: modules that may wait for main at once. */
	static constexpr std::size_t kModuleCapacity = 16U;

	pf_Utilize_Rmp();
	~pf_Utilize_Rmp();

	/** The listener's push. False, and nothing queued, when kModuleCapacity
	 *  modules already wait; \p depthOut receives the number waiting after
	 *  the call either way. */
	bool push(pf_Rmp_Module* rmpModule_ptr, std::size_t& depthOut)
	{
		// The observer sees the module BEFORE it is queued,
		// while the listener still owns it; once queued, main may manage it.
		if (m_OnArrival && rmpModule_ptr != nullptr)
		{
			m_OnArrival(*rmpModule_ptr);
		}
		return m_Modules.tryPush(rmpModule_ptr, kModuleCapacity, depthOut);
	}

	/** THE ARRIVAL OBSERVER, called on the listener's
	 *  thread with every module before it is queued, so a master learns its
	 *  children the moment their module arrives (membership before any note).
	 *  Set once, before the RMP reader exists. */
	void setOnArrival(std::function<void(pf_Rmp_Module&)> observer)
	{
		m_OnArrival = observer;
	}

	/** THE ADMISSION OBSERVER, called on the listener's
	 *  thread after every offer to the queue, accepted or refused, with what
	 *  the listener read off the module before the offer. Set once, before
	 *  the RMP reader exists. */
	void setOnAdmission(std::function<void(const pf_RmpAdmission&)> observer)
	{
		m_OnAdmission = observer;
	}

	/** The listener's report of one offer. */
	void noteAdmission(const pf_RmpAdmission& admission)
	{
		if (m_OnAdmission)
		{
			m_OnAdmission(admission);
		}
	}

	/** True when no module waits. */
	bool empty() const
	{
		return m_Modules.size() == 0U;
	}

	/** Main's take: the oldest waiting module, or null when none waits. */
	pf_Rmp_Module* takeOldest()
	{
		pf_Rmp_Module* rmpModule_ptr = nullptr;
		return m_Modules.tryTakeOne(rmpModule_ptr) ? rmpModule_ptr : nullptr;
	}

private:

	pf_SampleHandoffQueue<pf_Rmp_Module*> m_Modules;
	std::function<void(pf_Rmp_Module&)> m_OnArrival;
	std::function<void(const pf_RmpAdmission&)> m_OnAdmission;

};




