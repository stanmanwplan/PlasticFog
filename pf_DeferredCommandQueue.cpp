//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_DeferredCommandQueue.h"

void pf_DeferredCommandQueue::push(const pfCmd_ns::pfCmd& payload, pf_DeferralTag releaseTag)
{
	pf_DeferredCommand entry;

	// Deep copy. pfCmd's options vector owns its strings, so this detaches the
	// entry from whatever pf_Commands the command arrived on.
	entry.payload = payload;
	entry.releaseTag = releaseTag;

	m_Entries.push_back(entry);
}

bool pf_DeferredCommandQueue::isReleasedBy(
	pf_DeferralTag releaseTag,
	pfSolver_ns::solverStates currentState)
{
	switch (releaseTag)
	{
	case pf_DeferralTag::until_completed_or_none:
		return currentState == pfSolver_ns::st_COMPLETED
			|| currentState == pfSolver_ns::st_NONE;

	case pf_DeferralTag::until_waiting_costs:
		return currentState == pfSolver_ns::st_WAITING_COSTS;

	case pf_DeferralTag::until_waiting_prices:
		return currentState == pfSolver_ns::st_WAITING_PRICES;
	}

	return false;
}

std::vector<pf_DeferredCommand> pf_DeferredCommandQueue::drainEligible(
	pfSolver_ns::solverStates currentState)
{
	std::vector<pf_DeferredCommand> released;
	std::deque<pf_DeferredCommand> retained;

	// One pass, front to back, so both the released and the retained entries
	// keep their original relative order.
	for (std::deque<pf_DeferredCommand>::iterator entry_it = m_Entries.begin();
		entry_it != m_Entries.end();
		entry_it++)
	{
		if (isReleasedBy(entry_it->releaseTag, currentState))
		{
			released.push_back(*entry_it);
		}
		else
		{
			retained.push_back(*entry_it);
		}
	}

	m_Entries.swap(retained);
	return released;
}

std::size_t pf_DeferredCommandQueue::size() const
{
	return m_Entries.size();
}

bool pf_DeferredCommandQueue::empty() const
{
	return m_Entries.empty();
}

void pf_DeferredCommandQueue::clear()
{
	m_Entries.clear();
}
