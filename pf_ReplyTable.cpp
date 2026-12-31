//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_Clock.h"
#include "pf_ReplyTable.h"

const char* pf_ReplyRouteReasonText(pf_ReplyRouteResult result)
{
	// The strings are the ones the single-mailbox path logged, unchanged, so a
	// transport.stale_reply record means the same thing before and after the
	// move to per-block slots.
	switch (result)
	{
	case pf_ReplyRouteResult::NoOutstandingRequest: return "no outstanding request";
	case pf_ReplyRouteResult::CorrelationMismatch:  return "correlation id mismatch";
	case pf_ReplyRouteResult::IterationMismatch:    return "iteration count mismatch";
	case pf_ReplyRouteResult::DuplicateReply:       return "duplicate reply for an already-accepted request";
	case pf_ReplyRouteResult::ForeignSubmission:    return "foreign submission";
	case pf_ReplyRouteResult::Accepted:             break;
	}
	return "";
}

void pf_ReplyTable::clear()
{
	{
		// THE CHILD FARM'S INBOX, emptied with the slots and under its own
		// lock: the round is over (or has not begun), so an extra farmed reply
		// still sitting here answers a request nothing is waiting for. Taken
		// FIRST and released before the table lock, so the two locks are never
		// held together and no order between them can exist to violate.
		std::lock_guard<std::mutex> farmGuard(m_FarmMutex);
		m_FarmInbox.clear();
	}
	m_FarmSignal.notify_all();

	std::lock_guard<std::mutex> tableGuard(m_TableMutex);
	m_Slots.clear();
	m_ServiceToBlock.clear();
}

void pf_ReplyTable::depositFarmReply(const pf_FarmReply& reply)
{
	{
		std::lock_guard<std::mutex> farmGuard(m_FarmMutex);
		m_FarmInbox.push_back(reply);
	}
	m_FarmSignal.notify_all();
}

bool pf_ReplyTable::takeFarmReply(
	unsigned long long subprobServiceId,
	unsigned long iterCount,
	std::chrono::milliseconds timeout,
	const std::atomic<int>* stopFlag_ptr,
	pf_FarmReply& replyOut)
{
	const pf_RawClock::time_point deadline =
		pf_RawClock::now() + timeout;

	std::unique_lock<std::mutex> farmGuard(m_FarmMutex);
	for (;;)
	{
		for (std::deque<pf_FarmReply>::iterator entry_it = m_FarmInbox.begin();
			entry_it != m_FarmInbox.end();
			entry_it++)
		{
			if (entry_it->subprobServiceId != subprobServiceId) continue;
			if (entry_it->iterCount != iterCount) continue;
			replyOut = *entry_it;
			m_FarmInbox.erase(entry_it);
			return true;
		}

		// The stop flag is read between slices, pf_StopWait.h's rule, so a
		// stopping service leaves this wait within one slice.
		if (pfStopRequested(stopFlag_ptr)) return false;

		const pf_RawClock::time_point now = pf_RawClock::now();
		if (now >= deadline) return false;

		std::chrono::milliseconds slice = pfStopSlice();
		const std::chrono::milliseconds remaining =
			std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now);
		if (remaining < slice) slice = remaining;
		m_FarmSignal.wait_for(farmGuard, slice);
	}
}

std::size_t pf_ReplyTable::farmInboxSize() const
{
	std::lock_guard<std::mutex> farmGuard(m_FarmMutex);
	return m_FarmInbox.size();
}

namespace
{
// Caller holds the slot's mutex. THE CAUSE IS WRITTEN ON THE TRANSITION THAT RETIRES THE SLOT: a slot already
// retired keeps the cause it is retired with -- a pause that follows a reported failure of the same request
// does not turn the failure into a pause -- and a Filled slot is never retired. The gate is opened so that a
// later wait on the slot returns at once rather than burning its timeout on a request that never went out.
void pfRetireSlot(pf_ReplySlot& slot, pf_ReplyRetireCause cause)
{
	if (slot.status == pf_ReplySlotStatus::Filled || slot.status == pf_ReplySlotStatus::TimedOut)
	{
		return;
	}
	slot.status = pf_ReplySlotStatus::TimedOut;
	slot.retireCause = cause;
	slot.gate.open();
}
}   // namespace

bool pf_ReplyTable::arm(int block, const pf_ExpectedReply& expected)
{
	std::lock_guard<std::mutex> tableGuard(m_TableMutex);

	std::unique_ptr<pf_ReplySlot>& slot_ptr = m_Slots[block];
	if (!slot_ptr)
	{
		slot_ptr.reset(new pf_ReplySlot);
	}

	bool wasArmed = false;
	unsigned long long serviceBefore = 0ULL;
	{
		std::lock_guard<std::mutex> slotGuard(slot_ptr->m);
		wasArmed = slot_ptr->expected.armed;
		serviceBefore = slot_ptr->expected.subprobServiceId;
		slot_ptr->expected = expected;
		slot_ptr->subprobSolution.varValues.clear();
		slot_ptr->status = pf_ReplySlotStatus::Armed;
		slot_ptr->retireCause = pf_ReplyRetireCause::None;
		slot_ptr->armedAt = pf_RawClock::now();
		slot_ptr->hasDeadline = false;
		slot_ptr->gate.reset();
	}

	// A block re-armed for another service: the previous service no longer answers for it.
	if (wasArmed && serviceBefore != expected.subprobServiceId)
	{
		const std::unordered_map<unsigned long long, int>::iterator before_it = m_ServiceToBlock.find(serviceBefore);
		if (before_it != m_ServiceToBlock.end() && before_it->second == block)
		{
			m_ServiceToBlock.erase(before_it);
		}
	}

	// One block per service: a service another block is armed for keeps answering for that block.
	const std::unordered_map<unsigned long long, int>::const_iterator held_it =
		m_ServiceToBlock.find(expected.subprobServiceId);
	if (held_it != m_ServiceToBlock.end() && held_it->second != block)
	{
		return false;
	}

	m_ServiceToBlock[expected.subprobServiceId] = block;
	return true;
}

pf_ReplySlot* pf_ReplyTable::findSlotByService(
	unsigned long long subprobServiceId,
	int& blockOut) const
{
	// Caller holds m_TableMutex.
	const std::unordered_map<unsigned long long, int>::const_iterator index_it =
		m_ServiceToBlock.find(subprobServiceId);
	if (index_it == m_ServiceToBlock.end())
	{
		return nullptr;
	}

	const std::map<int, std::unique_ptr<pf_ReplySlot>>::const_iterator slot_it =
		m_Slots.find(index_it->second);
	if (slot_it == m_Slots.end() || !slot_it->second)
	{
		return nullptr;
	}

	blockOut = index_it->second;
	return slot_it->second.get();
}

pf_ReplyRouteResult pf_ReplyTable::routeReply(
	unsigned long long rmpId,
	unsigned long long rmpServiceId,
	unsigned long long subprobId,
	unsigned long long subprobServiceId,
	unsigned long iterCount,
	unsigned long long searchNodeId,
	const pfVar_ns::subprobSolutionVars& subprobSolution,
	int& blockOut,
	pf_ExpectedReply& expectedOut,
	bool& searchNodeEchoMismatchOut,
	const std::string& proofToken,
	const std::string& submission,
	const std::function<void()>& onAccepted)
{
	// The table mutex is held across the whole routing decision. A round has a
	// handful of slots and the work here is a map lookup and a vector copy, so
	// the coarse lock subprobSolution nothing and removes every ordering question between
	// a listener thread routing a reply and the pricing thread arming the next
	// round.
	std::lock_guard<std::mutex> tableGuard(m_TableMutex);

	int block = -1;
	pf_ReplySlot* const slot_ptr = findSlotByService(subprobServiceId, block);
	if (slot_ptr == nullptr)
	{
		return pf_ReplyRouteResult::NoOutstandingRequest;
	}

	std::lock_guard<std::mutex> slotGuard(slot_ptr->m);

	blockOut = block;
	expectedOut = slot_ptr->expected;

	// RESERVED-FIELD CHECK, DIAGNOSTIC ONLY.
	//
	// searchNodeId is reserved for parallel branch-and-price and is constant
	// 0 in this release, so this can only fire if a peer is out of contract.
	// It is reported to the caller and never consulted below: a reserved
	// field that is constant must not be able to invent a new failure mode.
	searchNodeEchoMismatchOut = (searchNodeId != slot_ptr->expected.searchNodeId);

	if (!slot_ptr->expected.armed
		|| slot_ptr->status == pf_ReplySlotStatus::Empty)
	{
		return pf_ReplyRouteResult::NoOutstandingRequest;
	}

	// THE EPOCH, ahead of every other check: a reply of another
	// campaign answers nothing this slot is waiting for, whatever its ids and
	// iteration say -- they repeat from campaign to campaign.
	if (submission != slot_ptr->expected.submission)
	{
		return pf_ReplyRouteResult::ForeignSubmission;
	}

	if (rmpId != slot_ptr->expected.rmpId
		|| rmpServiceId != slot_ptr->expected.rmpServiceId
		|| subprobId != slot_ptr->expected.subprobId
		|| subprobServiceId != slot_ptr->expected.subprobServiceId)
	{
		return pf_ReplyRouteResult::CorrelationMismatch;
	}

	if (iterCount != slot_ptr->expected.iterCount)
	{
		return pf_ReplyRouteResult::IterationMismatch;
	}

	if (slot_ptr->status == pf_ReplySlotStatus::Filled)
	{
		return pf_ReplyRouteResult::DuplicateReply;
	}

	// A request with a deadline of its own (setDeadline()) that its reply
	// reaches at or after it: the slot is retired here, by that deadline, and
	// the reply meets the retired slot below. Only a reply that passed every
	// check above retires it: a reply the table rejects leaves a slot as it is.
	if (slot_ptr->status == pf_ReplySlotStatus::Armed && slot_ptr->hasDeadline
		&& pf_RawClock::now() >= slot_ptr->deadline)
	{
		pfRetireSlot(*slot_ptr, pf_ReplyRetireCause::Deadline);
	}

	// A slot that already timed out still rejects the late reply, and rejects
	// it as "no outstanding request": the request it answered is no longer
	// outstanding, the block has been handed to DIP's local fallback, and
	// accepting the reply at this point would contradict the degradation already
	// recorded for it.
	if (slot_ptr->status == pf_ReplySlotStatus::TimedOut)
	{
		return pf_ReplyRouteResult::NoOutstandingRequest;
	}

	// Payload before the gate: the waiter may read subprobSolution only once waitFor()
	// has returned true, and both are ordered by the slot mutex and the gate's
	// own mutex.
	slot_ptr->subprobSolution = subprobSolution;
	// Copied beside the payload, under the same slot mutex
	// and the same before-the-gate ordering, so a waiter that may read
	// subprobSolution may read this too. Verbatim: this file does not parse it.
	slot_ptr->proofToken = proofToken;
	if (onAccepted) onAccepted();
	slot_ptr->status = pf_ReplySlotStatus::Filled;
	slot_ptr->gate.open();

	return pf_ReplyRouteResult::Accepted;
}

pf_ReplySlotStatus pf_ReplyTable::waitForBlock(
	int block,
	std::chrono::seconds timeout,
	const std::atomic<int>* stopFlag_ptr)
{
	pf_ReplySlot* slot_ptr = nullptr;
	{
		std::lock_guard<std::mutex> tableGuard(m_TableMutex);
		const std::map<int, std::unique_ptr<pf_ReplySlot>>::const_iterator slot_it =
			m_Slots.find(block);
		if (slot_it == m_Slots.end() || !slot_it->second)
		{
			return pf_ReplySlotStatus::Empty;
		}
		slot_ptr = slot_it->second.get();
	}

	// The gate is waited on WITHOUT the table mutex held: routeReply() needs
	// that mutex to fill the slot, so holding it here would deadlock the very
	// reply this call is waiting for.
	//
	// Slot lifetime is safe across the unlocked wait because only the pricing
	// thread clears the table, and it is this thread, parked here.
	//
	// In slices, so the stop flag is read at least once per
	// slice; a reply still opens the gate and wakes the wait at once.
	const pf_StopWaitResult ended = pfWaitGateOrStop(slot_ptr->gate, timeout, stopFlag_ptr);

	std::lock_guard<std::mutex> slotGuard(slot_ptr->m);

	if (ended != pf_StopWaitResult::Opened && slot_ptr->status == pf_ReplySlotStatus::Armed)
	{
		slot_ptr->status = pf_ReplySlotStatus::TimedOut;
		// The deadline -- or the stop flag -- is the cause, recorded on the
		// transition that retires the slot and nowhere else.
		slot_ptr->retireCause = (ended == pf_StopWaitResult::Stopped)
			? pf_ReplyRetireCause::Stopped
			: pf_ReplyRetireCause::Deadline;
	}

	return slot_ptr->status;
}

pf_ReplySlotStatus pf_ReplyTable::waitForBlock(
	int block,
	std::chrono::seconds timeout,
	const std::atomic<int>* stopFlag_ptr,
	const std::function<bool()>& peerLost)
{
	if (!peerLost)
	{
		return waitForBlock(block, timeout, stopFlag_ptr);
	}

	pf_ReplySlot* slot_ptr = nullptr;
	{
		std::lock_guard<std::mutex> tableGuard(m_TableMutex);
		const std::map<int, std::unique_ptr<pf_ReplySlot>>::const_iterator slot_it =
			m_Slots.find(block);
		if (slot_it == m_Slots.end() || !slot_it->second)
		{
			return pf_ReplySlotStatus::Empty;
		}
		slot_ptr = slot_it->second.get();
	}

	// pfWaitGateOrStop()'s slices, with the set asked
	// between them. The gate is waited on without the table mutex, exactly as
	// above; inside a slice: the gate first (the reply is in hand), the stop
	// flag second (a stop ends the wait before the set does), the set third.
	const pf_RawClock::time_point deadline = pf_RawClock::now()
		+ std::chrono::duration_cast<pf_RawClock::duration>(timeout);
	pf_ReplyRetireCause cause = pf_ReplyRetireCause::Deadline;
	bool opened = false;
	for (;;)
	{
		if (slot_ptr->gate.isOpen())
		{
			opened = true;
			break;
		}
		if (pfStopRequested(stopFlag_ptr))
		{
			cause = pf_ReplyRetireCause::Stopped;
			break;
		}
		if (peerLost())
		{
			cause = pf_ReplyRetireCause::PeerLost;
			break;
		}
		const pf_RawClock::time_point now = pf_RawClock::now();
		if (now >= deadline)
		{
			cause = pf_ReplyRetireCause::Deadline;
			break;
		}
		const pf_RawClock::duration left = deadline - now;
		const pf_RawClock::duration slice =
			std::chrono::duration_cast<pf_RawClock::duration>(pfStopSlice());
		if (slot_ptr->gate.waitFor(left < slice ? left : slice))
		{
			opened = true;
			break;
		}
	}

	std::lock_guard<std::mutex> slotGuard(slot_ptr->m);

	if (!opened && slot_ptr->status == pf_ReplySlotStatus::Armed)
	{
		slot_ptr->status = pf_ReplySlotStatus::TimedOut;
		slot_ptr->retireCause = cause;
	}

	return slot_ptr->status;
}

void pf_ReplyTable::markTimedOut(int block, pf_ReplyRetireCause cause)
{
	std::lock_guard<std::mutex> tableGuard(m_TableMutex);

	const std::map<int, std::unique_ptr<pf_ReplySlot>>::const_iterator slot_it =
		m_Slots.find(block);
	if (slot_it == m_Slots.end() || !slot_it->second)
	{
		return;
	}

	std::lock_guard<std::mutex> slotGuard(slot_it->second->m);
	pfRetireSlot(*slot_it->second, cause);
}

bool pf_ReplyTable::markTimedOut(int block, pf_ReplyRetireCause cause, const std::string& submission)
{
	// markTimedOut() above, inside the epoch: the same locks
	// in the same order, and a slot armed for another campaign is left as it
	// is. An unknown block retires nothing.
	std::lock_guard<std::mutex> tableGuard(m_TableMutex);

	const std::map<int, std::unique_ptr<pf_ReplySlot>>::const_iterator slot_it =
		m_Slots.find(block);
	if (slot_it == m_Slots.end() || !slot_it->second)
	{
		return false;
	}

	std::lock_guard<std::mutex> slotGuard(slot_it->second->m);
	if (submission != slot_it->second->expected.submission)
	{
		return false;
	}
	pfRetireSlot(*slot_it->second, cause);
	return true;
}

bool pf_ReplyTable::retireRequest(int block, pf_ReplyRetireCause cause, unsigned long iterCount)
{
	// markTimedOut() for the one request the caller means: the same locks in the same order, and a slot that
	// expects another iteration -- re-armed since the caller looked -- is left as it stands.
	std::lock_guard<std::mutex> tableGuard(m_TableMutex);

	const std::map<int, std::unique_ptr<pf_ReplySlot>>::const_iterator slot_it =
		m_Slots.find(block);
	if (slot_it == m_Slots.end() || !slot_it->second)
	{
		return false;
	}

	std::lock_guard<std::mutex> slotGuard(slot_it->second->m);
	if (iterCount != slot_it->second->expected.iterCount)
	{
		return false;
	}
	pfRetireSlot(*slot_it->second, cause);
	return true;
}

bool pf_ReplyTable::retireRequest(int block, pf_ReplyRetireCause cause, unsigned long iterCount, const std::string& submission)
{
	std::lock_guard<std::mutex> tableGuard(m_TableMutex);

	const std::map<int, std::unique_ptr<pf_ReplySlot>>::const_iterator slot_it =
		m_Slots.find(block);
	if (slot_it == m_Slots.end() || !slot_it->second)
	{
		return false;
	}

	std::lock_guard<std::mutex> slotGuard(slot_it->second->m);
	if (submission != slot_it->second->expected.submission || iterCount != slot_it->second->expected.iterCount)
	{
		return false;
	}
	pfRetireSlot(*slot_it->second, cause);
	return true;
}

std::vector<unsigned long long> pf_ReplyTable::abandonAll()
{
	std::vector<unsigned long long> owed;
	std::lock_guard<std::mutex> tableGuard(m_TableMutex);
	for (auto slot_it = m_Slots.begin(); slot_it != m_Slots.end(); ++slot_it)
	{
		if (!slot_it->second) continue;
		std::lock_guard<std::mutex> slotGuard(slot_it->second->m);
		if (slot_it->second->status != pf_ReplySlotStatus::Armed) continue;
		slot_it->second->status = pf_ReplySlotStatus::TimedOut;
		slot_it->second->retireCause = pf_ReplyRetireCause::Deadline;
		owed.push_back(slot_it->second->expected.subprobServiceId);
		slot_it->second->gate.open();
	}
	return owed;
}

pf_ReplyRouteResult pf_ReplyTable::routeFailure(
	unsigned long long subprobServiceId,
	unsigned long iterCount,
	int& blockOut,
	unsigned long& expectedIterCountOut,
	const std::string& submission)
{
	// Same coarse lock, same order, same reasons as routeReply(): the
	// table mutex across the whole decision, then the slot mutex.
	std::lock_guard<std::mutex> tableGuard(m_TableMutex);

	int block = -1;
	pf_ReplySlot* const slot_ptr = findSlotByService(subprobServiceId, block);
	if (slot_ptr == nullptr)
	{
		return pf_ReplyRouteResult::NoOutstandingRequest;
	}

	std::lock_guard<std::mutex> slotGuard(slot_ptr->m);

	blockOut = block;
	expectedIterCountOut = slot_ptr->expected.iterCount;

	if (!slot_ptr->expected.armed
		|| slot_ptr->status == pf_ReplySlotStatus::Empty)
	{
		return pf_ReplyRouteResult::NoOutstandingRequest;
	}

	// THE EPOCH, as routeReply() checks it: another campaign's
	// failure with this slot's (service, iteration) is not routed.
	if (submission != slot_ptr->expected.submission)
	{
		return pf_ReplyRouteResult::ForeignSubmission;
	}

	// THE STALE GUARD. Equality, not ordering, exactly as a column is judged:
	// a failure that answers any iteration but the one this slot is armed for
	// -- a prior round's, a prior campaign's, or an old leaf's constant 0 --
	// is rejected and the slot is left exactly as it stands.
	if (iterCount != slot_ptr->expected.iterCount)
	{
		return pf_ReplyRouteResult::IterationMismatch;
	}

	// A column already answered this request. The failure is the duplicate,
	// and the Filled slot is kept, as markTimedOut() keeps it.
	if (slot_ptr->status == pf_ReplySlotStatus::Filled)
	{
		return pf_ReplyRouteResult::DuplicateReply;
	}

	// Already retired (the deadline fired first, or a second failure record
	// for the same iteration). Nothing to change; the gate is already open.
	// Accepted, because the record DOES answer this request -- the drain
	// decides through matchesOutstanding() whether an outcome is still owed.
	if (slot_ptr->status == pf_ReplySlotStatus::TimedOut)
	{
		return pf_ReplyRouteResult::Accepted;
	}

	// Armed: the child said it cannot answer this request. Retire the slot
	// and wake the collector, which is what the Paused precedent does too.
	//
	// The cause is recorded HERE and not in the TimedOut branch above:
	// that branch is the idempotent already-retired case, and overwriting the
	// cause there would relabel a deadline that had already expired as a
	// reported failure -- the wrong word for the silence the caller observed.
	slot_ptr->status = pf_ReplySlotStatus::TimedOut;
	slot_ptr->retireCause = pf_ReplyRetireCause::ReportedFailure;
	slot_ptr->gate.open();

	return pf_ReplyRouteResult::Accepted;
}

bool pf_ReplyTable::matchesOutstanding(
	unsigned long long subprobServiceId,
	unsigned long iterCount,
	int& blockOut) const
{
	// routeFailure()'s decision, read-only. Kept as one predicate in one
	// place so the DDS-thread hook and the DIP-thread drain cannot diverge.
	std::lock_guard<std::mutex> tableGuard(m_TableMutex);

	int block = -1;
	pf_ReplySlot* const slot_ptr = findSlotByService(subprobServiceId, block);
	if (slot_ptr == nullptr)
	{
		return false;
	}

	std::lock_guard<std::mutex> slotGuard(slot_ptr->m);

	blockOut = block;

	if (!slot_ptr->expected.armed
		|| slot_ptr->status == pf_ReplySlotStatus::Empty)
	{
		return false;
	}
	if (iterCount != slot_ptr->expected.iterCount)
	{
		return false;
	}
	if (slot_ptr->status == pf_ReplySlotStatus::Filled)
	{
		return false;
	}
	return true;
}

bool pf_ReplyTable::matchesOutstanding(
	unsigned long long subprobServiceId,
	unsigned long iterCount,
	const std::string& submission,
	int& blockOut,
	bool& foreignOut) const
{
	// routeFailure()'s decision inside the epoch, read-only, in
	// routeFailure()'s order: no live slot -> false; another campaign ->
	// false with foreignOut; then the iteration and Filled, as above.
	foreignOut = false;
	std::lock_guard<std::mutex> tableGuard(m_TableMutex);

	int block = -1;
	pf_ReplySlot* const slot_ptr = findSlotByService(subprobServiceId, block);
	if (slot_ptr == nullptr)
	{
		return false;
	}

	std::lock_guard<std::mutex> slotGuard(slot_ptr->m);

	blockOut = block;

	if (!slot_ptr->expected.armed
		|| slot_ptr->status == pf_ReplySlotStatus::Empty)
	{
		return false;
	}
	if (submission != slot_ptr->expected.submission)
	{
		foreignOut = true;
		return false;
	}
	if (iterCount != slot_ptr->expected.iterCount)
	{
		return false;
	}
	if (slot_ptr->status == pf_ReplySlotStatus::Filled)
	{
		return false;
	}
	return true;
}

std::string pf_ReplyTable::getSubmission(int block) const
{
	std::lock_guard<std::mutex> tableGuard(m_TableMutex);

	const std::map<int, std::unique_ptr<pf_ReplySlot>>::const_iterator slot_it =
		m_Slots.find(block);
	if (slot_it == m_Slots.end() || !slot_it->second)
	{
		return std::string();
	}

	std::lock_guard<std::mutex> slotGuard(slot_it->second->m);
	return slot_it->second->expected.submission;
}

bool pf_ReplyTable::outstandingIteration(int block, unsigned long& iterCountOut) const
{
	// Same lock order as every reader here: table, then slot.
	std::lock_guard<std::mutex> tableGuard(m_TableMutex);

	const std::map<int, std::unique_ptr<pf_ReplySlot>>::const_iterator slot_it =
		m_Slots.find(block);
	if (slot_it == m_Slots.end() || !slot_it->second)
	{
		return false;
	}

	std::lock_guard<std::mutex> slotGuard(slot_it->second->m);
	if (!slot_it->second->expected.armed
		|| slot_it->second->status != pf_ReplySlotStatus::Armed)
	{
		return false;
	}
	iterCountOut = slot_it->second->expected.iterCount;
	return true;
}

long long pf_ReplyTable::millisecondsSinceArmed(int block) const
{
	std::lock_guard<std::mutex> tableGuard(m_TableMutex);

	const std::map<int, std::unique_ptr<pf_ReplySlot>>::const_iterator slot_it =
		m_Slots.find(block);
	if (slot_it == m_Slots.end() || !slot_it->second)
	{
		return -1LL;
	}

	std::lock_guard<std::mutex> slotGuard(slot_it->second->m);
	if (slot_it->second->status == pf_ReplySlotStatus::Empty)
	{
		return -1LL;
	}
	return static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(
		pf_RawClock::now() - slot_it->second->armedAt).count());
}

bool pf_ReplyTable::getSubprobSolution(int block, pfVar_ns::subprobSolutionVars& subprobSolutionOut) const
{
	std::lock_guard<std::mutex> tableGuard(m_TableMutex);

	const std::map<int, std::unique_ptr<pf_ReplySlot>>::const_iterator slot_it =
		m_Slots.find(block);
	if (slot_it == m_Slots.end() || !slot_it->second)
	{
		return false;
	}

	std::lock_guard<std::mutex> slotGuard(slot_it->second->m);
	if (slot_it->second->status != pf_ReplySlotStatus::Filled)
	{
		return false;
	}

	subprobSolutionOut = slot_it->second->subprobSolution;
	return true;
}

// The proof-token twin of getSubprobSolution() above, with the
// identical locking and the identical Filled precondition.
bool pf_ReplyTable::getProofToken(int block, std::string& proofTokenOut) const
{
	std::lock_guard<std::mutex> tableGuard(m_TableMutex);

	const std::map<int, std::unique_ptr<pf_ReplySlot>>::const_iterator slot_it =
		m_Slots.find(block);
	if (slot_it == m_Slots.end() || !slot_it->second)
	{
		return false;
	}

	std::lock_guard<std::mutex> slotGuard(slot_it->second->m);
	if (slot_it->second->status != pf_ReplySlotStatus::Filled)
	{
		return false;
	}

	proofTokenOut = slot_it->second->proofToken;
	return true;
}

pf_ReplyRetireCause pf_ReplyTable::getRetireCause(int block) const
{
	std::lock_guard<std::mutex> tableGuard(m_TableMutex);

	const std::map<int, std::unique_ptr<pf_ReplySlot>>::const_iterator slot_it =
		m_Slots.find(block);
	if (slot_it == m_Slots.end() || !slot_it->second)
	{
		return pf_ReplyRetireCause::None;
	}

	std::lock_guard<std::mutex> slotGuard(slot_it->second->m);
	return slot_it->second->retireCause;
}

bool pf_ReplyTable::pausedIteration(int block, unsigned long& iterCountOut) const
{
	// The same lock order: table, then slot.
	std::lock_guard<std::mutex> tableGuard(m_TableMutex);

	const std::map<int, std::unique_ptr<pf_ReplySlot>>::const_iterator slot_it =
		m_Slots.find(block);
	if (slot_it == m_Slots.end() || !slot_it->second)
	{
		return false;
	}

	std::lock_guard<std::mutex> slotGuard(slot_it->second->m);
	if (slot_it->second->status != pf_ReplySlotStatus::TimedOut
		|| slot_it->second->retireCause != pf_ReplyRetireCause::Paused)
	{
		return false;
	}
	iterCountOut = slot_it->second->expected.iterCount;
	return true;
}

pf_ReplySlotStatus pf_ReplyTable::getStatus(int block) const
{
	std::lock_guard<std::mutex> tableGuard(m_TableMutex);

	const std::map<int, std::unique_ptr<pf_ReplySlot>>::const_iterator slot_it =
		m_Slots.find(block);
	if (slot_it == m_Slots.end() || !slot_it->second)
	{
		return pf_ReplySlotStatus::Empty;
	}

	std::lock_guard<std::mutex> slotGuard(slot_it->second->m);
	return slot_it->second->status;
}

void pf_ReplyTable::setDeadline(int block, const pf_RawClock::time_point& deadline)
{
	std::lock_guard<std::mutex> tableGuard(m_TableMutex);

	const std::map<int, std::unique_ptr<pf_ReplySlot>>::const_iterator slot_it =
		m_Slots.find(block);
	if (slot_it == m_Slots.end() || !slot_it->second)
	{
		return;
	}

	std::lock_guard<std::mutex> slotGuard(slot_it->second->m);
	if (slot_it->second->status != pf_ReplySlotStatus::Armed)
	{
		return;
	}
	slot_it->second->hasDeadline = true;
	slot_it->second->deadline = deadline;
}

pf_ReplySlotStatus pf_ReplyTable::statusAt(int block, const pf_RawClock::time_point& when)
{
	std::lock_guard<std::mutex> tableGuard(m_TableMutex);

	const std::map<int, std::unique_ptr<pf_ReplySlot>>::const_iterator slot_it =
		m_Slots.find(block);
	if (slot_it == m_Slots.end() || !slot_it->second)
	{
		return pf_ReplySlotStatus::Empty;
	}

	std::lock_guard<std::mutex> slotGuard(slot_it->second->m);
	if (slot_it->second->status == pf_ReplySlotStatus::Armed && slot_it->second->hasDeadline
		&& when >= slot_it->second->deadline)
	{
		pfRetireSlot(*slot_it->second, pf_ReplyRetireCause::Deadline);
	}
	return slot_it->second->status;
}

bool pf_ReplyTable::isActive() const
{
	std::lock_guard<std::mutex> tableGuard(m_TableMutex);
	return !m_Slots.empty();
}

//===========================================================================//
// pf_StatusEchoGuard
//===========================================================================//

bool pf_StatusEchoScope::covers(bool isSolverFailure, bool isPause, unsigned long iterCount)
{
	if (isSolverFailure)
	{
		return true;
	}
	return isPause && iterCount != 0UL;
}

bool pf_StatusEchoGuard::admit(
	unsigned long long subprobServiceId,
	unsigned long iterCount,
	const std::string& code,
	const std::string& submission)
{
	const Key key(subprobServiceId, iterCount, code, submission);

	std::lock_guard<std::mutex> guard(m_Mutex);

	if (!m_Seen.insert(key).second)
	{
		// Already decided. The caller returns without routing and without
		// logging: a line per echo is the noise this exists to remove, and a
		// WARNING would be worse still -- nothing is stale, nothing is wrong,
		// the record simply says again what has already been acted on.
		return false;
	}

	m_Order.push_back(key);
	if (m_Order.size() > kCapacity)
	{
		m_Seen.erase(m_Order.front());
		m_Order.pop_front();
	}

	return true;
}

void pf_StatusEchoGuard::clear()
{
	std::lock_guard<std::mutex> guard(m_Mutex);
	m_Seen.clear();
	m_Order.clear();
}

std::size_t pf_StatusEchoGuard::size() const
{
	std::lock_guard<std::mutex> guard(m_Mutex);
	return m_Order.size();
}
