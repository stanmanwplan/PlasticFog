//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// The threading argument is pf_ReplyTable's, unchanged, because the shape is
// the same: slots are created and armed by the single loop-driving thread in
// pf_BendersMaster, and filled by the OpenDDS listener thread. The table mutex
// guards the slot map and the service index; each slot carries its own mutex
// for its payload and status. No new threads are created anywhere.

#include "pf_Clock.h"
#include "pf_ResponseTable.h"

const char* pf_ResponseRouteReasonText(pf_ResponseRouteResult result)
{
    // The same four strings pf_ReplyTable logs, so a transport.stale_reply
    // record means the same thing on the resource path as on the price path.
    switch (result)
    {
    case pf_ResponseRouteResult::NoOutstandingRequest: return "no outstanding request";
    case pf_ResponseRouteResult::CorrelationMismatch:  return "correlation id mismatch";
    case pf_ResponseRouteResult::IterationMismatch:    return "iteration count mismatch";
    case pf_ResponseRouteResult::DuplicateResponse:    return "duplicate reply for an already-accepted request";
    case pf_ResponseRouteResult::ForeignSubmission:    return "foreign submission";
    case pf_ResponseRouteResult::Accepted:             break;
    }
    return "";
}

void pf_ResponseTable::clear()
{
    std::lock_guard<std::mutex> tableGuard(m_TableMutex);
    m_Slots.clear();
    m_ServiceToChild.clear();
}

bool pf_ResponseTable::arm(int child, const pf_ExpectedReply& expected)
{
    std::lock_guard<std::mutex> tableGuard(m_TableMutex);

    // ONE CHILD PER SUBPROBLEM SERVICE ID, checked rather than assumed.
    // Routing resolves through this index alone, so a second child bound to an
    // id another child already holds cannot be told apart from it. The write
    // below used to overwrite the entry with no test and no notice: both
    // children sat Armed, every response went to the later one, and the
    // earlier one would wait out the whole reply deadline and be resolved by the
    // missing-subproblem policy -- Abort at a resource child -- with the
    // operator told that a service which had answered did not.
    //
    // Two children CAN carry one id: a boundary's child_service_ids attribute
    // is a raw split with no de-duplication. Refusing here is what turns that
    // into a named refusal instead of a fabricated timeout. Re-arming the same
    // child each round is the ordinary case and is not a collision.
    const std::unordered_map<unsigned long long, int>::const_iterator bound_it =
        m_ServiceToChild.find(expected.subprobServiceId);
    if (bound_it != m_ServiceToChild.end() && bound_it->second != child)
    {
        return false;
    }

    std::unique_ptr<pf_ResponseSlot>& slot_ptr = m_Slots[child];
    if (!slot_ptr)
    {
        slot_ptr.reset(new pf_ResponseSlot);
    }

    bool wasArmed = false;
    unsigned long long serviceBefore = 0ULL;
    {
        std::lock_guard<std::mutex> slotGuard(slot_ptr->m);
        wasArmed = slot_ptr->expected.armed;
        serviceBefore = slot_ptr->expected.subprobServiceId;
        slot_ptr->expected = expected;
        slot_ptr->payload = pf_CutPayload();
        slot_ptr->subproblemFeasible = false;
        slot_ptr->qualityMetric = 0.0;
        slot_ptr->status = pf_ResponseSlotStatus::Armed;
        slot_ptr->failureReported = false;
        slot_ptr->retireCause = pf_ResponseRetireCause::None;
        slot_ptr->failureDetail.clear();
        slot_ptr->armedAt = pf_RawClock::now();
        slot_ptr->gate.reset();
    }

    // A child re-armed for another service: the previous service no longer answers for it, and a failure it
    // sends retires nothing here.
    if (wasArmed && serviceBefore != expected.subprobServiceId)
    {
        const std::unordered_map<unsigned long long, int>::iterator before_it = m_ServiceToChild.find(serviceBefore);
        if (before_it != m_ServiceToChild.end() && before_it->second == child)
        {
            m_ServiceToChild.erase(before_it);
        }
    }

    m_ServiceToChild[expected.subprobServiceId] = child;
    return true;
}

pf_ResponseSlot* pf_ResponseTable::findSlotByService(
    unsigned long long subprobServiceId,
    int& childOut) const
{
    // Caller holds m_TableMutex.
    const std::unordered_map<unsigned long long, int>::const_iterator index_it =
        m_ServiceToChild.find(subprobServiceId);
    if (index_it == m_ServiceToChild.end())
    {
        return nullptr;
    }

    const std::map<int, std::unique_ptr<pf_ResponseSlot> >::const_iterator slot_it =
        m_Slots.find(index_it->second);
    if (slot_it == m_Slots.end() || !slot_it->second)
    {
        return nullptr;
    }

    childOut = index_it->second;
    return slot_it->second.get();
}

pf_ResponseRouteResult pf_ResponseTable::routeResponse(
    unsigned long long rmpId,
    unsigned long long rmpServiceId,
    unsigned long long subprobId,
    unsigned long long subprobServiceId,
    unsigned long iterCount,
    unsigned long long searchNodeId,
    const pf_CutPayload& payload,
    bool subproblemFeasible,
    double qualityMetric,
    int& childOut,
    pf_ExpectedReply& expectedOut,
    bool& searchNodeEchoMismatchOut)
{
    std::lock_guard<std::mutex> tableGuard(m_TableMutex);

    int child = -1;
    pf_ResponseSlot* const slot_ptr = findSlotByService(subprobServiceId, child);
    if (slot_ptr == nullptr)
    {
        return pf_ResponseRouteResult::NoOutstandingRequest;
    }

    std::lock_guard<std::mutex> slotGuard(slot_ptr->m);

    childOut = child;
    expectedOut = slot_ptr->expected;

    // RESERVED-FIELD CHECK, DIAGNOSTIC ONLY -- never consulted below.
    searchNodeEchoMismatchOut = (searchNodeId != slot_ptr->expected.searchNodeId);

    if (!slot_ptr->expected.armed || slot_ptr->status == pf_ResponseSlotStatus::Empty)
    {
        return pf_ResponseRouteResult::NoOutstandingRequest;
    }

    if (rmpId != slot_ptr->expected.rmpId
        || rmpServiceId != slot_ptr->expected.rmpServiceId
        || subprobId != slot_ptr->expected.subprobId
        || subprobServiceId != slot_ptr->expected.subprobServiceId)
    {
        return pf_ResponseRouteResult::CorrelationMismatch;
    }

    // THE CAMPAIGN, as on the price path: a cut echoes the campaign of the allocation it answers, and one of another
    // campaign never fills the slot, whatever its round -- an empty token matches only an empty token.
    if (payload.campaign != slot_ptr->expected.submission)
    {
        ++m_ForeignSubmissions;
        return pf_ResponseRouteResult::ForeignSubmission;
    }

    // EXACT round. See the header: a cut belongs to the allocation that
    // produced it, so a response from another round is rejected rather than
    // absorbed. This is the one rule that differs from pf_ReplyTable.
    if (iterCount != slot_ptr->expected.iterCount)
    {
        return pf_ResponseRouteResult::IterationMismatch;
    }

    if (slot_ptr->status == pf_ResponseSlotStatus::Filled)
    {
        return pf_ResponseRouteResult::DuplicateResponse;
    }

    // A slot that already timed out rejects the late response as "no
    // outstanding request": the allocation it answered is no longer
    // outstanding, the round has been resolved by the failure policy, and
    // accepting the cut at that point would contradict the resolution already recorded.
    if (slot_ptr->status == pf_ResponseSlotStatus::TimedOut)
    {
        return pf_ResponseRouteResult::NoOutstandingRequest;
    }

    // Payload before the gate, so a waiter that sees the gate open can read
    // the payload; both are ordered by the slot mutex and the gate's own.
    slot_ptr->payload = payload;
    slot_ptr->subproblemFeasible = subproblemFeasible;
    slot_ptr->qualityMetric = qualityMetric;
    slot_ptr->status = pf_ResponseSlotStatus::Filled;
    slot_ptr->gate.open();

    return pf_ResponseRouteResult::Accepted;
}

pf_ResponseSlotStatus pf_ResponseTable::waitForChild(
    int child,
    std::chrono::seconds timeout,
    const std::atomic<int>* stopFlag_ptr)
{
    pf_ResponseSlot* slot_ptr = nullptr;
    {
        std::lock_guard<std::mutex> tableGuard(m_TableMutex);
        const std::map<int, std::unique_ptr<pf_ResponseSlot> >::const_iterator slot_it =
            m_Slots.find(child);
        if (slot_it == m_Slots.end() || !slot_it->second)
        {
            return pf_ResponseSlotStatus::Empty;
        }
        slot_ptr = slot_it->second.get();
    }

    // Waited on WITHOUT the table mutex: routeResponse() needs that mutex to
    // fill the slot, so holding it here would deadlock the very response this
    // call is waiting for. Slot lifetime is safe across the unlocked wait
    // because only the loop thread clears the table, and it is this thread.
    // In slices, the stop flag read between them.
    const pf_StopWaitResult ended = pfWaitGateOrStop(slot_ptr->gate, timeout, stopFlag_ptr);

    std::lock_guard<std::mutex> slotGuard(slot_ptr->m);

    if (ended != pf_StopWaitResult::Opened && slot_ptr->status == pf_ResponseSlotStatus::Armed)
    {
        slot_ptr->status = pf_ResponseSlotStatus::TimedOut;
        slot_ptr->retireCause = (ended == pf_StopWaitResult::Stopped)
            ? pf_ResponseRetireCause::Stopped
            : pf_ResponseRetireCause::Deadline;
    }

    return slot_ptr->status;
}

pf_ResponseSlotStatus pf_ResponseTable::waitForChild(
    int child,
    std::chrono::seconds timeout,
    const std::atomic<int>* stopFlag_ptr,
    const std::function<bool()>& peerLost)
{
    if (!peerLost)
    {
        return waitForChild(child, timeout, stopFlag_ptr);
    }

    pf_ResponseSlot* slot_ptr = nullptr;
    {
        std::lock_guard<std::mutex> tableGuard(m_TableMutex);
        const std::map<int, std::unique_ptr<pf_ResponseSlot> >::const_iterator slot_it =
            m_Slots.find(child);
        if (slot_it == m_Slots.end() || !slot_it->second)
        {
            return pf_ResponseSlotStatus::Empty;
        }
        slot_ptr = slot_it->second.get();
    }

    // pf_ReplyTable::waitForBlock()'s slices, with the set asked
    // between them -- the same statements, on this table's slot. The gate is
    // waited on without the table mutex, exactly as above; inside a slice: the
    // gate first (the cut is in hand), the stop flag second (a stop ends the
    // wait before the set does), the set third.
    const pf_RawClock::time_point deadline = pf_RawClock::now()
        + std::chrono::duration_cast<pf_RawClock::duration>(timeout);
    pf_ResponseRetireCause cause = pf_ResponseRetireCause::Deadline;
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
            cause = pf_ResponseRetireCause::Stopped;
            break;
        }
        if (peerLost())
        {
            cause = pf_ResponseRetireCause::PeerLost;
            break;
        }
        const pf_RawClock::time_point now = pf_RawClock::now();
        if (now >= deadline)
        {
            cause = pf_ResponseRetireCause::Deadline;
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

    if (!opened && slot_ptr->status == pf_ResponseSlotStatus::Armed)
    {
        slot_ptr->status = pf_ResponseSlotStatus::TimedOut;
        slot_ptr->retireCause = cause;
    }

    return slot_ptr->status;
}

void pf_ResponseTable::markTimedOut(int child, pf_ResponseRetireCause cause)
{
    std::lock_guard<std::mutex> tableGuard(m_TableMutex);

    const std::map<int, std::unique_ptr<pf_ResponseSlot> >::const_iterator slot_it =
        m_Slots.find(child);
    if (slot_it == m_Slots.end() || !slot_it->second)
    {
        return;
    }

    std::lock_guard<std::mutex> slotGuard(slot_it->second->m);
    if (slot_it->second->status != pf_ResponseSlotStatus::Filled)
    {
        slot_it->second->status = pf_ResponseSlotStatus::TimedOut;
        // One decision per slot: a reported failure is never
        // overwritten -- not by its own echo, not by a pause for the round.
        if (slot_it->second->retireCause != pf_ResponseRetireCause::ReportedFailure)
        {
            slot_it->second->retireCause = cause;
        }
        // Open the gate so a later waitForChild() returns at once rather than
        // burning the full timeout on an allocation that never went out.
        slot_it->second->gate.open();
    }
}

bool pf_ResponseTable::retireRound(int child, pf_ResponseRetireCause cause, unsigned long iterCount)
{
    // markTimedOut() for the one round the caller means: the same locks in the same order, and a slot that expects
    // another round -- re-armed since the caller looked -- is left as it stands.
    std::lock_guard<std::mutex> tableGuard(m_TableMutex);

    const std::map<int, std::unique_ptr<pf_ResponseSlot> >::const_iterator slot_it =
        m_Slots.find(child);
    if (slot_it == m_Slots.end() || !slot_it->second)
    {
        return false;
    }

    std::lock_guard<std::mutex> slotGuard(slot_it->second->m);
    if (iterCount != 0UL && iterCount != slot_it->second->expected.iterCount)
    {
        return false;
    }
    if (slot_it->second->status != pf_ResponseSlotStatus::Filled)
    {
        slot_it->second->status = pf_ResponseSlotStatus::TimedOut;
        if (slot_it->second->retireCause != pf_ResponseRetireCause::ReportedFailure)
        {
            slot_it->second->retireCause = cause;
        }
        slot_it->second->gate.open();
    }
    return true;
}

std::vector<unsigned long long> pf_ResponseTable::abandonAll()
{
    std::vector<unsigned long long> owed;
    std::lock_guard<std::mutex> tableGuard(m_TableMutex);
    for (auto slot_it = m_Slots.begin(); slot_it != m_Slots.end(); ++slot_it)
    {
        if (!slot_it->second) continue;
        std::lock_guard<std::mutex> slotGuard(slot_it->second->m);
        if (slot_it->second->status != pf_ResponseSlotStatus::Armed) continue;
        slot_it->second->status = pf_ResponseSlotStatus::TimedOut;
        slot_it->second->retireCause = pf_ResponseRetireCause::Deadline;
        owed.push_back(slot_it->second->expected.subprobServiceId);
        slot_it->second->gate.open();
    }
    return owed;
}

pf_ResponseRouteResult pf_ResponseTable::routeFailure(
    unsigned long long subprobServiceId,
    unsigned long iterCount,
    const std::string& detail,
    int& childOut,
    unsigned long& expectedIterCountOut)
{
    // Same coarse lock, same order, same reasons as routeResponse().
    std::lock_guard<std::mutex> tableGuard(m_TableMutex);

    int child = -1;
    pf_ResponseSlot* const slot_ptr = findSlotByService(subprobServiceId, child);
    if (slot_ptr == nullptr)
    {
        return pf_ResponseRouteResult::NoOutstandingRequest;
    }

    std::lock_guard<std::mutex> slotGuard(slot_ptr->m);

    childOut = child;
    expectedIterCountOut = slot_ptr->expected.iterCount;

    if (!slot_ptr->expected.armed || slot_ptr->status == pf_ResponseSlotStatus::Empty)
    {
        return pf_ResponseRouteResult::NoOutstandingRequest;
    }

    // EXACT ROUND -- the one rule this table differs on, applied
    // to a failure exactly as to a cut. The number compared is the
    // monotonic wire round, so a prior campaign's failure never equals a live
    // expectation and is rejected here, as a stale allocation is at the leaf.
    if (iterCount != slot_ptr->expected.iterCount)
    {
        return pf_ResponseRouteResult::IterationMismatch;
    }

    if (slot_ptr->status == pf_ResponseSlotStatus::Filled)
    {
        return pf_ResponseRouteResult::DuplicateResponse;
    }

    if (slot_ptr->status == pf_ResponseSlotStatus::TimedOut)
    {
        // Already retired (deadline first, or a second report). The report
        // still names THIS round's true cause, so it is kept if none is.
        if (!slot_ptr->failureReported)
        {
            slot_ptr->failureReported = true;
            slot_ptr->failureDetail = detail;
            slot_ptr->retireCause = pf_ResponseRetireCause::ReportedFailure;
        }
        return pf_ResponseRouteResult::Accepted;
    }

    // Armed: the child said it cannot answer this allocation. Retire the slot,
    // remember why, and wake the collector.
    slot_ptr->status = pf_ResponseSlotStatus::TimedOut;
    slot_ptr->failureReported = true;
    slot_ptr->failureDetail = detail;
    slot_ptr->retireCause = pf_ResponseRetireCause::ReportedFailure;
    slot_ptr->gate.open();

    return pf_ResponseRouteResult::Accepted;
}

bool pf_ResponseTable::matchesOutstanding(
    unsigned long long subprobServiceId,
    unsigned long iterCount,
    int& childOut) const
{
    std::lock_guard<std::mutex> tableGuard(m_TableMutex);

    int child = -1;
    pf_ResponseSlot* const slot_ptr = findSlotByService(subprobServiceId, child);
    if (slot_ptr == nullptr)
    {
        return false;
    }

    std::lock_guard<std::mutex> slotGuard(slot_ptr->m);

    childOut = child;

    if (!slot_ptr->expected.armed || slot_ptr->status == pf_ResponseSlotStatus::Empty)
    {
        return false;
    }
    if (iterCount != slot_ptr->expected.iterCount)
    {
        return false;
    }
    if (slot_ptr->status == pf_ResponseSlotStatus::Filled)
    {
        return false;
    }
    return true;
}

bool pf_ResponseTable::reportedFailure(
    int child,
    std::string& detailOut,
    long long& waitedMsOut) const
{
    std::lock_guard<std::mutex> tableGuard(m_TableMutex);

    const std::map<int, std::unique_ptr<pf_ResponseSlot> >::const_iterator slot_it =
        m_Slots.find(child);
    if (slot_it == m_Slots.end() || !slot_it->second)
    {
        return false;
    }

    std::lock_guard<std::mutex> slotGuard(slot_it->second->m);
    if (!slot_it->second->failureReported)
    {
        return false;
    }

    detailOut = slot_it->second->failureDetail;
    waitedMsOut = static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(
        pf_RawClock::now() - slot_it->second->armedAt).count());
    return true;
}

bool pf_ResponseTable::reportedPause(int child, long long& waitedMsOut) const
{
    std::lock_guard<std::mutex> tableGuard(m_TableMutex);

    const std::map<int, std::unique_ptr<pf_ResponseSlot> >::const_iterator slot_it =
        m_Slots.find(child);
    if (slot_it == m_Slots.end() || !slot_it->second)
    {
        return false;
    }

    std::lock_guard<std::mutex> slotGuard(slot_it->second->m);
    if (slot_it->second->retireCause != pf_ResponseRetireCause::Paused)
    {
        return false;
    }

    waitedMsOut = static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(
        pf_RawClock::now() - slot_it->second->armedAt).count());
    return true;
}

pf_ResponseRetireCause pf_ResponseTable::getRetireCause(int child) const
{
    std::lock_guard<std::mutex> tableGuard(m_TableMutex);

    const std::map<int, std::unique_ptr<pf_ResponseSlot> >::const_iterator slot_it =
        m_Slots.find(child);
    if (slot_it == m_Slots.end() || !slot_it->second)
    {
        return pf_ResponseRetireCause::None;
    }

    std::lock_guard<std::mutex> slotGuard(slot_it->second->m);
    return slot_it->second->retireCause;
}

bool pf_ResponseTable::getResponse(
    int child,
    pf_CutPayload& payloadOut,
    bool& feasibleOut,
    double& qualityOut) const
{
    std::lock_guard<std::mutex> tableGuard(m_TableMutex);

    const std::map<int, std::unique_ptr<pf_ResponseSlot> >::const_iterator slot_it =
        m_Slots.find(child);
    if (slot_it == m_Slots.end() || !slot_it->second)
    {
        return false;
    }

    std::lock_guard<std::mutex> slotGuard(slot_it->second->m);
    if (slot_it->second->status != pf_ResponseSlotStatus::Filled)
    {
        return false;
    }

    payloadOut = slot_it->second->payload;
    feasibleOut = slot_it->second->subproblemFeasible;
    qualityOut = slot_it->second->qualityMetric;
    return true;
}

pf_ResponseSlotStatus pf_ResponseTable::getStatus(int child) const
{
    std::lock_guard<std::mutex> tableGuard(m_TableMutex);

    const std::map<int, std::unique_ptr<pf_ResponseSlot> >::const_iterator slot_it =
        m_Slots.find(child);
    if (slot_it == m_Slots.end() || !slot_it->second)
    {
        return pf_ResponseSlotStatus::Empty;
    }

    std::lock_guard<std::mutex> slotGuard(slot_it->second->m);
    return slot_it->second->status;
}

bool pf_ResponseTable::isActive() const
{
    std::lock_guard<std::mutex> tableGuard(m_TableMutex);
    return !m_Slots.empty();
}

std::vector<int> pf_ResponseTable::armedChildren() const
{
    std::lock_guard<std::mutex> tableGuard(m_TableMutex);
    std::vector<int> children;
    for (std::map<int, std::unique_ptr<pf_ResponseSlot> >::const_iterator it = m_Slots.begin();
         it != m_Slots.end(); ++it)
    {
        if (it->second) children.push_back(it->first);
    }
    return children;
}
