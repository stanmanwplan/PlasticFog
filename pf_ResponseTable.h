//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_ResponseTable -- per-child mailboxes for one ROUND of the Benders loop.
//
//  A SIBLING of pf_ReplyTable rather than a templated generalization of it,
//  a choice justified here:
//
//    A template would have to carry BOTH the payload type and the routing
//    checks, which means relocating pf_ReplyTable's entire implementation into
//    a header -- a template's definition has to be visible. That is a large
//    edit to the one class the price path's batch-pricing concurrency
//    correctness rests on, in exchange for sharing about sixty lines of map
//    bookkeeping. The diff would not stay small, and the risk would land on
//    the proven path rather than on the new one. So: a sibling, with the same
//    five route results and the same rejection records, and pf_ExpectedReply
//    reused verbatim because the correlation tuple is genuinely identical.
//
//  ONE RULE DIFFERS, deliberately: matching is by EXACT round, never by
//  high-water mark. A price master may use a column that arrives late -- it is
//  still a valid proposal for the master LP. A resource master may not use a
//  late CUT the same way: a cut is derived from one specific allocation, and
//  crediting it to the round in flight would attribute a bound to an
//  allocation that is never sent this round. IterationMismatch is therefore a
//  real rejection here and not a tolerated one.

#pragma once

#include "pf_Clock.h"
#include "pf_Globals.h"
#include "pf_ResourceEnvelope_Types.h"
#include "pf_StopWait.h"
#include "pf_SyncGate.h"
#include "pf_Utilize_SubprobSolution.h"

#include <atomic>
#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

enum class pf_ResponseSlotStatus
{
    Empty,      // never armed, or cleared
    Armed,      // allocation published, waiting for the cut
    Filled,     // a validated response is in payload
    TimedOut    // gave up, or the allocation could not be published
};

/**
 * Why a routed response is rejected. The SAME five as pf_ReplyTable, spelled
 * the same way, so the transport.stale_reply records a resource run emits read
 * exactly like the ones a price run emits.
 */
enum class pf_ResponseRouteResult
{
    Accepted,
    NoOutstandingRequest,
    CorrelationMismatch,
    IterationMismatch,
    DuplicateResponse,
    // The cut names another campaign than the one the slot is armed for (pf_ExpectedReply::submission against the
    // payload's campaign): an answer to an earlier campaign's request at the same round, which a master restarted at
    // that round could otherwise take. Counted (foreignSubmissions()); the slot is left exactly as it stands.
    ForeignSubmission
};

const char* pf_ResponseRouteReasonText(pf_ResponseRouteResult result);

/**
 * WHY a slot is retired -- pf_ReplyRetireCause's vocabulary on
 * the resource path. Recorded on the transition that retires the slot, under
 * the slot mutex, and read back by the collector, which decides a missing
 * response off the slot: a reported failure, else a reported pause, else the
 * deadline. NOT a routing input.
 *
 * One decision per slot: a slot retired for a REPORTED FAILURE keeps that
 * cause whatever arrives after it (the failure's echo, or a pause for the
 * same round), so one routed failure is one outcome.
 */
enum class pf_ResponseRetireCause
{
    None,             // never retired -- Empty, Armed, or Filled
    Deadline,         // the wait ran its timeout out, or the caller named no cause
    Paused,           // the child reported a pause for this round
    ReportedFailure,  // the child reported a solver failure for THIS round
    // The service's stop flag ended the wait -- not a
    // timeout; the collector ends the campaign with transport.service_stopping.
    Stopped,
    // The CHILD reported state.subproblem_stopped for
    // this round -- a stop (cmd_HALT) ended its campaign, and it answers each
    // allocation of it with that record. Not Stopped, which is THIS service's
    // own stop flag and keeps that meaning. Process-local; never on the wire.
    ChildStopped,
    // The master's peer-liveness
    // set marked the slot's child lost (unmatched, not_alive) while the wait
    // ran -- pf_ReplyTable's PeerLost on the resource path. Not a timeout: the
    // collector records transport.peer_lost, named by id and host, and a
    // reply-timeout outcome whose reason is peer_lost.
    PeerLost
};

struct pf_ResponseSlot
{
    pf_ExpectedReply expected;
    pf_SyncGate gate;

    pf_CutPayload payload;
    bool subproblemFeasible = false;
    double qualityMetric = 0.0;

    pf_ResponseSlotStatus status = pf_ResponseSlotStatus::Empty;

    /**
     * Set by routeFailure() when the child REPORTED that it could not
     * answer this round's allocation (PF_SERVICE_STATUS solver.invalid_result
     * matched to this slot by exact round). Read by the collector so the
     * outcome carries cause=reported_failure rather than a fabricated timeout.
     */
    bool failureReported = false;
    std::string failureDetail;
    /** When arm() last armed this slot; the base of the measured wait. */
    pf_RawClock::time_point armedAt;
    /** Why the slot is retired; None until it is. Cleared by arm(). */
    pf_ResponseRetireCause retireCause = pf_ResponseRetireCause::None;

    mutable std::mutex m;
};

class pf_ResponseTable
{
public:

    pf_ResponseTable() = default;
    pf_ResponseTable(const pf_ResponseTable&) = delete;
    pf_ResponseTable& operator=(const pf_ResponseTable&) = delete;

    /**
     * Drops every slot and the service index. Called at the start and the end
     * of each round so a cut belonging to a finished round can never be routed
     * into the next one.
     */
    void clear();

    /**
     * Creates (or resets) the slot for a child and arms it with the response
     * that child's allocation must be answered by.
     *
     * Arming happens BEFORE the allocation is published, for the same reason
     * it does on the price path: a response can arrive at any instant and must
     * be measured against the new expectation.
     *
     * RETURNS FALSE when the subproblem service id is already bound to a
     * DIFFERENT child, and arms nothing in that case. Responses are routed by
     * service id and one id names one slot, so a second child on the same id
     * has no distinguishable route: the binding used to be overwritten in
     * silence, which stranded the first child Armed with nothing able to reach
     * it, burned the full reply deadline, and told the operator that a live,
     * answering child had timed out. The caller refuses the round instead.
     * Re-arming the SAME child for a later round is not a collision and
     * returns true.
     */
    bool arm(int child, const pf_ExpectedReply& expected);

    /**
     * Routes one decoded response to its slot.
     *
     * The slot is found by subprobServiceId; the four correlation ids must
     * match; the iteration count must match EXACTLY (see the header note); and
     * a slot that is already Filled rejects a second response as a duplicate.
     *
     * searchNodeEchoMismatchOut reports the RESERVED echo check. It is
     * diagnostic only and NEVER affects the returned result -- a reserved
     * field that is constant must not be able to invent a new failure mode.
     */
    pf_ResponseRouteResult routeResponse(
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
        bool& searchNodeEchoMismatchOut);

    /**
     * Blocks until the child's slot leaves Armed or the timeout expires. A
     * slot that times out is marked TimedOut here, so the caller cannot
     * observe a slot that is still Armed after the wait.
     *
     * pf_ReplyTable::waitForBlock()'s stop flag, the
     * same slices; a wait the flag ends retires the slot TimedOut with cause
     * Stopped. Defaulted to none.
     */
    pf_ResponseSlotStatus waitForChild(
        int child,
        std::chrono::seconds timeout,
        const std::atomic<int>* stopFlag_ptr = nullptr);

    /**
     * The same wait, which also
     * asks \p peerLost before each slice -- pf_ReplyTable::waitForBlock()'s
     * predicate, shape for shape: true retires an Armed slot TimedOut with
     * cause PeerLost and returns at once. Inside a slice the order is the gate
     * (an answer in hand wins), the stop flag (a stop ends the wait before the
     * set does), then the predicate. An empty predicate is the wait above.
     */
    pf_ResponseSlotStatus waitForChild(
        int child,
        std::chrono::seconds timeout,
        const std::atomic<int>* stopFlag_ptr,
        const std::function<bool()>& peerLost);

    /**
     * Marks a slot TimedOut without waiting and opens its gate; used when a
     * publish fails (cause Deadline, the default) and when the
     * child reports a pause for the round (cause Paused). A Filled slot is
     * left alone, and a slot already retired for a reported failure keeps
     * that cause.
     */
    void markTimedOut(int child, pf_ResponseRetireCause cause = pf_ResponseRetireCause::Deadline);

    /**
     * markTimedOut() FOR ONE ROUND: the slot is retired only while it expects \p iterCount. The pause and stop
     * hooks match a child's record against the outstanding round in one call and retire in another, on the
     * listener's thread, and the collector may have taken the response and re-armed the slot for the next round
     * between the two -- a pause for one round never retires the next. An \p iterCount of 0 is an
     * acknowledgement, which names no round: it retires what is outstanding, as markTimedOut() does. False,
     * the slot left as it stands, for another round and for a child with no slot.
     */
    bool retireRound(int child, pf_ResponseRetireCause cause, unsigned long iterCount);

    /**
    * THE RELEASE: the campaign this table serves is abandoned
    * by the parent's terminal. Every Armed slot is retired (Deadline, the
    * word every waiter already handles) and its gate opened, so a wait parked
    * on it returns at once; returns the child service ids those slots were
    * still owed an answer by -- the children the release is relayed to.
    * Filled and already-retired slots are untouched. Called on the DDS thread
    * by the master's control hook, under the table-then-slot lock order.
    */
    std::vector<unsigned long long> abandonAll();

    /**
     * Routes one child-reported SOLVER FAILURE (a PF_SERVICE_STATUS
     * solver.invalid_result record) to its slot LIKE A CUT: by service, then
     * by the EXACT round it answers -- the same equality routeResponse()
     * applies, against the same expected.iterCount, which is the
     * monotonic wire round the allocation is stamped with. A failure carrying
     * a prior campaign's round is therefore rejected exactly as a stale
     * allocation or a stale cut is: IterationMismatch, slot untouched.
     *
     * Decision order is routeResponse()'s minus the keys the status topic does
     * not carry: no slot -> NoOutstandingRequest; !armed || Empty ->
     * NoOutstandingRequest; round != expected -> IterationMismatch; Filled ->
     * DuplicateResponse (a cut already answered; kept); TimedOut -> Accepted
     * (idempotent; the failure is still recorded on the slot if it is not
     * yet, so a late-but-current report names the true cause); Armed ->
     * TimedOut, failureReported, gate open, Accepted.
     *
     * Called on the DDS thread by the master's child-status hook, under the
     * same table-then-slot lock order as routeResponse().
     */
    pf_ResponseRouteResult routeFailure(
        unsigned long long subprobServiceId,
        unsigned long iterCount,
        const std::string& detail,
        int& childOut,
        unsigned long& expectedIterCountOut);

    /**
     * routeFailure()'s predicate with NO side effect: true exactly when
     * routeFailure(subprobServiceId, iterCount) would return Accepted.
     */
    bool matchesOutstanding(
        unsigned long long subprobServiceId,
        unsigned long iterCount,
        int& childOut) const;

    /**
     * True when the child's slot carries a reported failure for the round
     * it is armed for; then detailOut is the child's detail and waitedMsOut the
     * measured milliseconds from arm to this call (never fabricated). False for an
     * Empty, Armed-and-silent, plainly TimedOut, or Filled slot.
     */
    bool reportedFailure(int child, std::string& detailOut, long long& waitedMsOut) const;

    /**
     * True when the child's slot is retired because the child
     * reported a PAUSE for the round it is armed for; then waitedMsOut is the
     * measured milliseconds from arm to this call (never the deadline). False for an
     * Empty, Armed, Filled, deadline-retired or failure-retired slot.
     */
    bool reportedPause(int child, long long& waitedMsOut) const;

    /**
     * reportedPause()'s twin for a child that reported
     * it is STOPPED (retire cause ChildStopped): true for such a slot, with
     * waitedMsOut the measured milliseconds from arm to this call (never the
     * deadline). False for every other slot.
     */
    bool reportedStop(int child, long long& waitedMsOut) const
    {
        std::lock_guard<std::mutex> tableGuard(m_TableMutex);
        const std::map<int, std::unique_ptr<pf_ResponseSlot> >::const_iterator slot_it =
            m_Slots.find(child);
        if (slot_it == m_Slots.end() || !slot_it->second)
        {
            return false;
        }
        std::lock_guard<std::mutex> slotGuard(slot_it->second->m);
        if (slot_it->second->retireCause != pf_ResponseRetireCause::ChildStopped)
        {
            return false;
        }
        waitedMsOut = static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(
            pf_RawClock::now() - slot_it->second->armedAt).count());
        return true;
    }

    /** The slot's retire cause; None for a missing slot. */
    pf_ResponseRetireCause getRetireCause(int child) const;

    /** Copies out a Filled slot. False if the slot is not Filled. */
    bool getResponse(
        int child,
        pf_CutPayload& payloadOut,
        bool& feasibleOut,
        double& qualityOut) const;

    pf_ResponseSlotStatus getStatus(int child) const;

    /** True when at least one slot is armed, i.e. a round is in flight. */
    bool isActive() const;

    /** Every armed child index, in order. */
    std::vector<int> armedChildren() const;

    /** How many cuts of another campaign than their slot's were refused over the table's life. */
    unsigned long long foreignSubmissions() const
    {
        std::lock_guard<std::mutex> tableGuard(m_TableMutex);
        return m_ForeignSubmissions;
    }

private:

    pf_ResponseSlot* findSlotByService(unsigned long long subprobServiceId, int& childOut) const;

    unsigned long long m_ForeignSubmissions = 0ULL;   // under m_TableMutex
    mutable std::mutex m_TableMutex;
    std::map<int, std::unique_ptr<pf_ResponseSlot> > m_Slots;
    std::unordered_map<unsigned long long, int> m_ServiceToChild;
};
