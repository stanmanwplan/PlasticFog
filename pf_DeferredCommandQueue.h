//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include <cstddef>
#include <deque>
#include <vector>

#include "pf_Globals.h"
#include "pf_SolverStateMachine.h"

/**
* A command received while the solver is busy, held until the state
* machine reaches a state that releases it.
*
* OWNERSHIP INOCULATION. The payload is a pfCmd_ns::pfCmd BY VALUE, which is a
* deep copy: pfCmd holds the command id plus a
* std::vector<std::pair<std::string,std::string>> of options, so copying it
* copies the strings too. A raw pf_Command* taken from a pf_Commands is NEVER
* retained here. pf_Commands owns those pointers; this queue must neither
* outlive them nor delete them, and by copying it does neither.
*/
struct pf_DeferredCommand
{
	pfCmd_ns::pfCmd payload;
	pf_DeferralTag releaseTag = pf_DeferralTag::until_completed_or_none;
};

/**
* The deferred-command queue behind the CSV's queue_* actions.
*
* Release rule, from the CSV action names:
*
*   - \p until_completed_or_none - released on st_COMPLETED or st_NONE
*   - \p until_waiting_costs     - released on st_WAITING_COSTS
*                                  (the CSV's st_WAITING_SUBPROB_SOLUTION)
*   - \p until_waiting_prices    - released on st_WAITING_PRICES
*                                  (the CSV's st_WAITING_REDUCED_COSTS)
*
* Ordering: FIFO within a tag. Tags are independent -- an entry whose tag is not
* released never blocks a later entry whose tag is, and the entries that are
* released come back in the order they were pushed.
*
* Not thread safe by itself. Both managers touch it only while holding the same
* mutex that serialises their state-machine dispatches.
*/
class pf_DeferredCommandQueue
{
public:

	/** Appends a deep copy of \p payload, to be released by \p releaseTag. */
	void push(const pfCmd_ns::pfCmd& payload, pf_DeferralTag releaseTag);

	/**
	* Removes and returns every entry released by \p currentState, oldest
	* first. Entries that are not released stay queued, in order.
	*/
	std::vector<pf_DeferredCommand> drainEligible(pfSolver_ns::solverStates currentState);

	/** True when \p releaseTag is released by \p currentState. */
	static bool isReleasedBy(pf_DeferralTag releaseTag, pfSolver_ns::solverStates currentState);

	std::size_t size() const;
	bool empty() const;
	void clear();

private:

	std::deque<pf_DeferredCommand> m_Entries;
};
