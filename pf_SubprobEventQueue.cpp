//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_SubprobEventQueue.h"

#include <chrono>

void pf_SubprobEventQueue::postModuleArrived(pf_Subprob_Module* module_ptr)
{
	pf_SubprobEvent event;
	event.kind = pf_SubprobEventKind::ModuleArrived;
	event.module_ptr = module_ptr;

	{
		std::lock_guard<std::mutex> queueLock(m_Mutex);
		m_Events.push_back(event);
	}
	m_Condition.notify_one();
}

void pf_SubprobEventQueue::postReducedCostsArrived(const pf_ReducedCostsSnapshot& snapshot)
{
	pf_SubprobEvent event;
	event.kind = pf_SubprobEventKind::ReducedCostsArrived;
	event.reducedCosts = snapshot;

	{
		std::lock_guard<std::mutex> queueLock(m_Mutex);
		m_Events.push_back(event);
	}
	m_Condition.notify_one();
}

void pf_SubprobEventQueue::postAllocationArrived(const pf_AllocationEventSnapshot& snapshot)
{
	pf_SubprobEvent event;
	event.kind = pf_SubprobEventKind::AllocationArrived;
	event.allocation = snapshot;

	{
		std::lock_guard<std::mutex> queueLock(m_Mutex);
		m_Events.push_back(event);
	}
	m_Condition.notify_one();
}

void pf_SubprobEventQueue::requestStop()
{
	pf_SubprobEvent event;
	event.kind = pf_SubprobEventKind::Stop;

	{
		std::lock_guard<std::mutex> queueLock(m_Mutex);
		m_Events.push_back(event);
	}
	m_Condition.notify_all();
}

bool pf_SubprobEventQueue::waitForEvent(pf_SubprobEvent& event, int timeoutMilliseconds)
{
	std::unique_lock<std::mutex> queueLock(m_Mutex);

	// wait_for with a predicate absorbs spurious wakeups and returns false only
	// when the deadline passed with the queue still empty.
	const bool haveEvent = m_Condition.wait_for(
		queueLock,
		std::chrono::milliseconds(timeoutMilliseconds),
		[this]() { return !m_Events.empty(); });

	if (!haveEvent)
	{
		return false;
	}

	event = m_Events.front();
	m_Events.pop_front();
	return true;
}

std::size_t pf_SubprobEventQueue::size() const
{
	std::lock_guard<std::mutex> queueLock(m_Mutex);
	return m_Events.size();
}
