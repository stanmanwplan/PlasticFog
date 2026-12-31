//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include "pf_Clock.h"
#include "pf_Globals.h"
#include "pf_StopWait.h"
#include "pf_SyncGate.h"
#include "pf_Utilize_SubprobSolution.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <map>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

/**
* Per-block mailboxes for one round of batch pricing -- the one pricing path.
*
* pf_ReplyTable holds one slot per block, so every
* block of a round can be armed and published before any reply is collected.
* The subproblem services then solve concurrently and the round subprobSolution one
* round trip instead of N.
*
* Threading. Slots are created and armed by the single DIP-calling thread
* inside pf_DecompApp::solveRelaxedAll(), and filled by the OpenDDS listener
* thread inside pf_SubprobSolution_Listener::on_data_available(). The table's own mutex
* guards the slot map and the service-to-block index; each slot carries its
* own mutex for its payload and status. No new threads are created anywhere:
* the collector runs on the same DIP-calling thread that armed the slots.
*/

enum class pf_ReplySlotStatus
{
	Empty,      // never armed, or cleared
	Armed,      // request published, waiting for the reply
	Filled,     // a validated reply is in subprobSolution
	TimedOut    // gave up, or the request could not be published
};

/**
* Why a routed reply is rejected. The four reasons are the
* transport.stale_reply records' own, one spelling each.
*/
enum class pf_ReplyRouteResult
{
	Accepted,
	NoOutstandingRequest,
	CorrelationMismatch,
	IterationMismatch,
	DuplicateReply,
	// The reply or failure names another campaign than the one
	// the slot is armed for. Recorded as reply.foreign_submission, never as a
	// transport.stale_reply; the slot is left exactly as it is.
	ForeignSubmission
};

const char* pf_ReplyRouteReasonText(pf_ReplyRouteResult result);

/**
* WHY a slot is retired.
*
* waitForBlock() returns the single word TimedOut for a deadline that expired,
* for a child that reported a pause and for a child that reported a solver
* failure, so the caller cannot tell from it WHICH silence it observed. A certify
* rider left unanswered ends a candidate-terminal run with the cause NAMED
* (docs/design/rider_timeouts.md s12), and this is where the
* cause comes from: one field per slot, written by the same thread and under the
* same slot mutex as the status it accompanies, so the two can never disagree.
*
* NOT a routing input. Nothing in this file reads it to decide anything; it is
* recorded on the transition that retires a slot and read back afterwards.
*/
enum class pf_ReplyRetireCause
{
	None,             // never retired -- Empty, Armed, or Filled
	Deadline,         // the wait ran its timeout out
	WriteFailed,      // the request could not be published
	Paused,           // the child reported a pause for this round
	ReportedFailure,  // the child reported a solver failure for THIS iteration
	// The service's stop flag ended the wait. Not a
	// timeout: the child is not given its bound. The caller ends the
	// campaign with transport.service_stopping (pf_StopWait.h).
	Stopped,
	// The master's peer-liveness set marked the slot's
	// child lost (unmatched, not_alive) while the wait ran. Not a timeout: the
	// caller records transport.peer_lost, named by id and host, and a
	// reply-timeout outcome whose reason is peer_lost (pf_DecompApp.cpp).
	PeerLost
};

struct pf_ReplySlot
{
	pf_ExpectedReply expected;
	pf_SyncGate gate;
	pfVar_ns::subprobSolutionVars subprobSolution;
	/**
	* The reply's retCode.value, copied VERBATIM off the
	* sample and interpreted nowhere in this file. Empty on a reply that
	* carried no token.
	*/
	std::string proofToken;
	pf_ReplySlotStatus status = pf_ReplySlotStatus::Empty;
	/**
	* WHY this slot is retired, or None while it is not. Cleared by
	* arm() -- and clear() drops the slot entirely -- so a cause never outlives
	* the request it describes.
	*/
	pf_ReplyRetireCause retireCause = pf_ReplyRetireCause::None;
	/** When arm() last armed this slot; the base of millisecondsSinceArmed(). */
	pf_RawClock::time_point armedAt;
	/**
	* The request's OWN DEADLINE, where setDeadline() gave it one: a reply
	* that reaches the slot at or after it finds the request no longer
	* outstanding. Cleared by arm().
	*/
	bool hasDeadline = false;
	pf_RawClock::time_point deadline;
	mutable std::mutex m;
};

class pf_ReplyTable
{
public:

	pf_ReplyTable() = default;
	pf_ReplyTable(const pf_ReplyTable&) = delete;
	pf_ReplyTable& operator=(const pf_ReplyTable&) = delete;

	/**
	* Drops every slot and the service-to-block index. Called at the start and
	* the end of each batch round so a reply belonging to a finished round can
	* never be routed into the next one.
	*/
	void clear();

	/**
	* Creates (or resets) the slot for a block and arms it with the reply that
	* block's request must be answered by. The service-to-block index is
	* rebuilt from the expectation's subprobServiceId, which is where the
	* mapping taken from the RMP module's m_AssociatedSubprobsBlocks enters
	* the routing.
	*
	* Arming happens BEFORE the corresponding price message is published: a
	* reply can arrive at any instant and must be measured against the new
	* expectation.
	*
	* ONE BLOCK PER SERVICE. A block re-armed for another service drops the
	* lookup of its previous service: that service no longer
	* answers for it. A service another block is armed for keeps answering
	* for THAT block: the slot is armed, the lookup is left as it stands, and
	* false is returned (a module's block map holds one block a service, so
	* this is a refusal of what cannot be told apart, not a path a round
	* takes). True otherwise.
	*/
	bool arm(int block, const pf_ExpectedReply& expected);

	/**
	* Routes one validated-in-principle cost reply to its slot.
	*
	* The checks are the single-mailbox checks, applied per slot: the slot is
	* found by subprobServiceId, the four correlation ids must match, the
	* iteration count must match, and a slot that is already Filled rejects a
	* second reply as a duplicate. On acceptance the subprobSolution are copied in, the
	* status becomes Filled and the slot's gate opens.
	*
	* blockOut and expectedOut are filled whenever a slot is found, so the
	* caller can log the expected-versus-got detail even when the reply is
	* rejected.
	*
	* searchNodeEchoMismatchOut reports the RESERVED searchNodeId echo check.
	* It is diagnostic only: the field is constant 0 in this release, so a
	* mismatch means a peer is out of contract, and the right response is a
	* warning rather than a rejection. It NEVER affects the returned result.
	*/
	pf_ReplyRouteResult routeReply(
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
		// DEFAULTED, so a call site without a token compiles. Copied into the
		// slot on acceptance and never consulted by any routing decision: a
		// reply is accepted or rejected on the same four correlation checks
		// either way.
		const std::string& proofToken = std::string(),
		// The reply's campaign token (the replying child's
		// adopted campaign, on its cmd_UTILIZE). Checked against the slot's
		// epoch (expected.submission) right after the armed check and before
		// every correlation check: another campaign's reply is
		// ForeignSubmission and the slot is untouched. Defaulted to the empty
		// token, which matches only a slot armed without one.
		const std::string& submission = std::string(),
		// Called once for an ACCEPTED reply, after every identity check and
		// before the slot is Filled and its waiter released, under the table's
		// and the slot's locks: what must be kept before the campaign thread can
		// take the answer (the reply's account of substitutions below) and
		// nothing for a reply the table refuses. It must not call this table.
		const std::function<void()>& onAccepted = std::function<void()>());

	/**
	* Blocks until the block's slot leaves the Armed state or the timeout
	* expires. Returns the status the slot ended in. A slot that times out is
	* marked TimedOut here, so the caller cannot observe a slot that is still
	* Armed after the wait.
	*
	* \p stopFlag_ptr is the service's stop flag
	* (DEFAULTED to none: no flag, no slices). The
	* wait is cut into pfStopSlice() slices and the flag read between them; a
	* wait the flag ends retires its slot TimedOut with cause Stopped -- the
	* distinct outcome, never Deadline -- within one slice of the flag.
	*/
	pf_ReplySlotStatus waitForBlock(
		int block,
		std::chrono::seconds timeout,
		const std::atomic<int>* stopFlag_ptr = nullptr);

	/**
	* The same wait, which also asks \p peerLost before
	* each slice: true retires an Armed slot TimedOut with cause PeerLost and
	* returns at once. Inside a slice the order is the gate (an answer in hand
	* wins), the stop flag (a stop ends the wait before the set does), then
	* the predicate. An empty predicate is the wait above.
	*/
	pf_ReplySlotStatus waitForBlock(
		int block,
		std::chrono::seconds timeout,
		const std::atomic<int>* stopFlag_ptr,
		const std::function<bool()>& peerLost);

	/**
	* Marks a slot TimedOut without waiting; used when a publish fails.
	*
	* \p cause is DEFAULTED to Deadline: a publish failure is a retirement
	* with no reply at all, which is what Deadline means to every reader of
	* the status. A caller that knows better says so: pf_RmpService_Solver_Manager
	* passes Paused for a child that reported a pause, and the rider publish
	* sites in pf_DecompApp pass WriteFailed.
	*/
	void markTimedOut(int block, pf_ReplyRetireCause cause = pf_ReplyRetireCause::Deadline);

	/**
	* markTimedOut() INSIDE THE EPOCH: the slot is
	* retired only while it is armed for \p submission
	* (pf_ExpectedReply::submission, the token overload of
	* matchesOutstanding()'s key); a slot of another campaign is left exactly
	* as it stands and false is returned. The pause hook's retirement: a pause of
	* one campaign never retires a slot another campaign re-armed.
	*/
	bool markTimedOut(int block, pf_ReplyRetireCause cause, const std::string& submission);

	/**
	* markTimedOut() FOR ONE REQUEST: the slot is retired only while it
	* expects \p iterCount (and, in the campaign's form, is armed for
	* \p submission). The pause hook's retirement: the hook matches a pause
	* against the outstanding iteration in one call and retires in another,
	* on its own thread, and the collector may have taken the reply and
	* re-armed the slot for the next iteration between the two -- a pause
	* for one request never retires the next. False, the slot left exactly
	* as it stands, for another iteration, another campaign and a block with no
	* slot.
	*/
	bool retireRequest(int block, pf_ReplyRetireCause cause, unsigned long iterCount);
	bool retireRequest(int block, pf_ReplyRetireCause cause, unsigned long iterCount, const std::string& submission);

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
	* solver.invalid_result record) to its slot, LIKE A COLUMN: by service,
	* then by the iteration it answers. The record carries no rmpId /
	* subprobId, so the correlation check is the one this table can make; the
	* service->block index is the master's own (built from
	* m_AssociatedSubprobsBlocks by arm()), so a record from a service that is
	* not my child never finds a slot.
	*
	* Decision order is routeReply()'s, minus the keys the status topic does
	* not carry: no slot -> NoOutstandingRequest; !armed || Empty ->
	* NoOutstandingRequest; iterCount != expected -> IterationMismatch (THE
	* stale guard -- a prior round's failure, a prior campaign's, or an old
	* leaf still stamping 0, all fail closed here); Filled -> DuplicateReply
	* (a column already answered this request; the slot is NOT overwritten,
	* exactly as markTimedOut refuses to touch Filled); TimedOut -> Accepted
	* (idempotent: already retired, gate already open); Armed -> status
	* becomes TimedOut, the gate opens, Accepted.
	*
	* Called on the DDS thread by the master's child-status hook, under the
	* same m_TableMutex-then-slot lock order as routeReply(). blockOut and
	* expectedIterCountOut are filled whenever a slot is found, so the caller
	* can log the got/expected detail the column path logs on rejection.
	*/
	pf_ReplyRouteResult routeFailure(
		unsigned long long subprobServiceId,
		unsigned long iterCount,
		int& blockOut,
		unsigned long& expectedIterCountOut,
		// The failure's campaign token (the submission field of
		// the record's correlation id). Checked against the slot's epoch
		// after the armed check, as routeReply() checks a reply's:
		// ForeignSubmission, slot untouched. Defaulted as routeReply()'s is.
		const std::string& submission = std::string());

	/**
	* The SAME predicate routeFailure() decides on, with NO side effect:
	* true exactly when routeFailure(subprobServiceId, iterCount) would return
	* Accepted (an Armed or already-TimedOut slot expecting this iteration).
	* Called on the DIP thread by the drain, so the two threads cannot disagree
	* on whether a failure record is stale: they ask one predicate against one
	* slot under the same locks.
	*/
	bool matchesOutstanding(
		unsigned long long subprobServiceId,
		unsigned long iterCount,
		int& blockOut) const;

	/**
	* routeFailure()'s predicate INSIDE THE EPOCH: the above,
	* and the failure's campaign token must be the slot's. \p foreignOut is
	* true exactly when a live slot is found and the token is another
	* campaign's -- the drain uses it to stay silent about a record the hook
	* has already named reply.foreign_submission. The overload without a token
	* is a promoted pause ACKNOWLEDGEMENT's, which stays keyed on (service,
	* iteration): an acknowledgement answers the control command, and its
	* correlation id is the command's. A
	* REQUEST-ANSWERING pause takes this overload -- the leaf
	* stamps it with the correlation of the request it answers, not with the
	* command id it remembers (stamped with the command id, the token route
	* would leave the request's slots to their deadlines).
	*/
	bool matchesOutstanding(
		unsigned long long subprobServiceId,
		unsigned long iterCount,
		const std::string& submission,
		int& blockOut,
		bool& foreignOut) const;

	/**
	* True exactly when the block's slot holds a LIVE request --
	* armed and still Armed: the request went out and nothing has answered or
	* retired it -- and then \p iterCountOut is that request's iteration.
	* False, with \p iterCountOut untouched, for a slot already retired
	* (deadline, pause, reported failure, write failure), a Filled slot, an
	* unarmed or Empty slot, and a block with no slot at all.
	*
	* The question the master's hook asks of a pause command ACK (iterCount
	* 0): an ack is the answer to a request only if it released one, and only
	* an Armed slot can be released.
	*/
	bool outstandingIteration(int block, unsigned long& iterCountOut) const;

	/**
	* Milliseconds elapsed since the block's slot is last armed, or -1
	* when the block has no slot. Measured, never fabricated: it is the
	* waited_ms a reported failure carries into its outcome.
	*/
	long long millisecondsSinceArmed(int block) const;

	/** Copies out a Filled slot's subprobSolution. False if the slot is not Filled. */
	bool getSubprobSolution(int block, pfVar_ns::subprobSolutionVars& subprobSolutionOut) const;

	/**
	* Copies out a Filled slot's proof token, READ-ONLY.
	* False if the slot is not Filled, exactly as getSubprobSolution() is.
	* An empty token out of a Filled slot means the child said nothing.
	*/
	bool getProofToken(int block, std::string& proofTokenOut) const;

	pf_ReplySlotStatus getStatus(int block) const;

	/**
	* Gives an Armed slot A DEADLINE OF ITS OWN: for a request whose reply is
	* collected with others' by one thread and parked on by no wait
	* (pf_ConfirmTogether.h). A reply that would be accepted and reaches the
	* slot at or after \p deadline is not: the slot is retired there, TimedOut
	* with cause Deadline, and the reply is rejected as one for a request no
	* longer outstanding -- what a wait that ran its timeout out leaves
	* behind. Until a reply or statusAt() meets the deadline the slot reads
	* Armed. arm() clears the deadline; a slot that is not Armed, and a block
	* with no slot, are left as they are.
	*/
	void setDeadline(int block, const pf_RawClock::time_point& deadline);

	/**
	* getStatus() at \p when, the slot's own deadline applied first: an Armed
	* slot whose deadline (setDeadline()) is not after \p when is retired,
	* TimedOut with cause Deadline, and that is the status returned. A slot
	* with no deadline of its own is read as getStatus() reads it.
	*/
	pf_ReplySlotStatus statusAt(int block, const pf_RawClock::time_point& when);

	/**
	* The campaign token the block's slot is armed for (its
	* epoch), or empty when the block has no slot. For the record that names
	* a foreign failure; never a routing input.
	*/
	std::string getSubmission(int block) const;

	/**
	* WHY the block's slot is retired, or None when it is not (and when
	* the block has no slot at all). Read on the pricing thread after a wait has
	* already returned, so it never races the decision it explains.
	*/
	pf_ReplyRetireCause getRetireCause(int block) const;

	/**
	* True exactly when the block's slot is retired with cause
	* Paused -- a child answered its request with a pause -- and then
	* \p iterCountOut is the iteration the slot is armed for, the request the
	* pause answered. False, with \p iterCountOut untouched, for an Armed slot,
	* a Filled slot, a slot retired for any other cause, and a block with no
	* slot at all.
	*
	* The price collector's fallback: when the drain parked nothing for a
	* released block, the slot itself still says why it is released.
	*/
	bool pausedIteration(int block, unsigned long& iterCountOut) const;

	/** True when at least one slot is armed, i.e. a batch round is in flight. */
	bool isActive() const;

	//=====================================================================//
	// THE CHILD FARM'S INBOX (pf_ChildFarm.h).
	//
	// WHY A QUEUE BESIDE THE SLOTS AND NOT A SLOT. A slot is ONE outstanding
	// request and its ONE reply: arm() sets the expectation, routeReply()
	// accepts the first match and rejects a second as a DuplicateReply, and
	// nothing holds a reply that arrives for an expectation not armed YET.
	// A child-side farm sends K replies to ONE request in a BURST, so every
	// reply after the first would meet either a Filled slot or an expectation
	// the master has not armed yet, and the stale-price guard would drop
	// exactly the replies the child farm exists to collect. The inbox holds
	// them instead, keyed by the request they answer.
	//
	// THE STALE GUARD IS THE KEY, not a status: an entry is taken only by a
	// caller naming the (child, iteration) it answers, which is the master's
	// own k = 1 expectation for that block, and clear() empties the inbox at
	// both round boundaries -- so an extra reply of a finished round can no
	// more be read into the next round than a late column can.
	//
	// GATE-OFF, NOTHING REACHES IT. The deposit site (the master's
	// SUBPROB_SOLUTION listener) tests the gate and the reply's own k option
	// before it calls, and no child sends an extra reply with the gate off, so
	// on every inherited run this is a deque that is constructed, cleared
	// twice per round and never written.
	//
	// THREADING. depositFarmReply() runs on the OpenDDS listener thread and
	// takeFarmReply() on the DIP-calling thread, under ONE mutex of their
	// own -- never the table mutex and never a slot's -- so the inbox cannot
	// deadlock against the slot path or delay it.
	//=====================================================================//

	/** One extra (k >= 2) reply of a child-side farm, as it arrived. */
	struct pf_FarmReply
	{
		unsigned long long subprobServiceId = 0ULL;
		unsigned long      iterCount = 0UL;   // the request it answers
		unsigned long      k = 0UL;           // which perturbed copy
		pfVar_ns::subprobSolutionVars subprobSolution;
		std::string        proofToken;
	};

	/** Appends one extra reply to the inbox and wakes any waiter. */
	void depositFarmReply(const pf_FarmReply& reply);

	/**
	* Takes the OLDEST inbox entry answering (\p subprobServiceId,
	* \p iterCount), waiting up to \p timeout for one to arrive. False when the
	* timeout expired, the stop flag is raised, or the table is cleared with
	* nothing matching. Entries for other children and other iterations are
	* left where they are.
	*/
	bool takeFarmReply(
		unsigned long long subprobServiceId,
		unsigned long iterCount,
		std::chrono::milliseconds timeout,
		const std::atomic<int>* stopFlag_ptr,
		pf_FarmReply& replyOut);

	/** How many entries the inbox holds. Diagnostic. */
	std::size_t farmInboxSize() const;

private:

	pf_ReplySlot* findSlotByService(unsigned long long subprobServiceId, int& blockOut) const;

	mutable std::mutex m_TableMutex;
	std::map<int, std::unique_ptr<pf_ReplySlot>> m_Slots;
	std::unordered_map<unsigned long long, int> m_ServiceToBlock;

	// The inbox and its own lock.
	mutable std::mutex m_FarmMutex;
	std::condition_variable m_FarmSignal;
	std::deque<pf_FarmReply> m_FarmInbox;
};

/**
* THE ECHO GUARD -- one arrival per (child, iteration, cause, submission) reaches
* the failure hook, and every later arrival with the same four fields reaches nothing.
*
* WHY IT EXISTS. PF_SERVICE_STATUS is a broadcast channel and the master is on
* it twice: it reads it, and it WRITES to it. recordNoSolution() and
* recordAbortEscalation() republish a child's failure with originServiceId set
* to THE CHILD -- not to the publisher -- so the listener's own loop guard
* (pf_Child_Status_Listener.cpp, `originServiceId != m_MyServiceId`) does not
* catch them and they arrive back at the master's own arrival hook as if a
* second and a third child had failed. Without the drop below,
* tests/fixtures/lr/local_fail under abort measures ONE leaf failure as THREE
* `outcome=reported_failure_routed` lines, all carrying the identical
* (10058, iteration 2, solver.invalid_result).
*
* THE KEY NAMES THE REQUEST AND ITS CAMPAIGN. The submission is parsed from
* PF_SERVICE_STATUS::correlationId, beside the service, iteration and code.
* A delayed status retains its submission even after clear(), so it cannot
* suppress the same service's status at the same iteration in another campaign.
* No new wire field is needed; the DDS publication handle separately identifies
* the service's own writer in pf_Child_Status_Listener.
*
* THE DROP: THE ECHO DOES NOT ARRIVE. pf_Child_Status_Listener drops
* every sample this service's own writers published, keyed on the DDS
* publication handle, before the hook runs. The guard stays as belt and braces,
* and the hook also registers a promoted pause ack's (child, N, paused, the
* slot's submission) here.
*
* WHICH RECORDS ARE OFFERED TO IT is not this class's decision: admit() is
* code-agnostic, and the hook asks pf_StatusEchoScope::covers() first. A
* solver failure is offered; a pause that answers a request is offered
* (the leaf stamps it with the request's iterCount and the master's echo of it
* carries the same triple); a pause command ACK is not -- it carries 0, and
* pause, resume, pause from one child are two genuine pauses on one triple.
*
* BOUNDED, AND CLEARED AT THE CAMPAIGN BOUNDARY. kCapacity keys are held,
* oldest evicted first, so a long-lived service cannot grow this without
* bound; and retireDecompApp() calls clear(), because iteration numbers
* restart with each campaign (and, at a mid, with each inner campaign) and a
* key from a retired campaign must not silence a live one.
*
* THREADING. admit() is called on the OpenDDS listener thread and clear() on
* the service thread; one mutex covers both, held only for the lookup.
*/
/**
* THE ECHO GUARD'S SCOPE, as a pure predicate the hook calls.
*
* True for a solver failure. True for a pause record that answers a request
* (iterCount != 0: the leaf's request gates stamp the request's iteration, and
* recordNoSolution()'s republication carries the same triple, so the second
* arrival is an echo). False for a pause record with iterCount 0 -- a command
* ack answers no request, and two genuine acks of one child (pause, resume,
* pause) share the triple and must both reach the hook -- and for everything
* else.
*/
struct pf_StatusEchoScope
{
	static bool covers(bool isSolverFailure, bool isPause, unsigned long iterCount);
};

class pf_StatusEchoGuard
{
public:

	pf_StatusEchoGuard() = default;
	pf_StatusEchoGuard(const pf_StatusEchoGuard&) = delete;
	pf_StatusEchoGuard& operator=(const pf_StatusEchoGuard&) = delete;

	/** How many keys are remembered before the oldest is forgotten. */
	static const std::size_t kCapacity = 256U;

	/**
	* True the FIRST time these four fields are offered and false every time after,
	* until the key is evicted by kCapacity newer keys or cleared.
	*/
	bool admit(
		unsigned long long subprobServiceId,
		unsigned long iterCount,
		const std::string& code,
		const std::string& submission = std::string());

	/** Forgets every key. Called at the campaign boundary. */
	void clear();

	/** How many keys are held at this moment. Diagnostic; used by the unit test. */
	std::size_t size() const;

private:

	typedef std::tuple<unsigned long long, unsigned long, std::string, std::string> Key;

	mutable std::mutex m_Mutex;
	std::set<Key> m_Seen;
	std::deque<Key> m_Order;
};
