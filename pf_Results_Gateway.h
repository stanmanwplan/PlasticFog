//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include "pf_Error.h"
#include "pf_Results_Types.h"
#include "pf_SyncGate.h"

#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

// Forward declarations of the generated IDL types. Only the .cpp includes the
// generated headers, so every other translation unit stays independent of the
// OVERALL_RESULTS field layout.
namespace pfMessenger
{
    struct OVERALL_RESULTS;
    class OVERALL_RESULTSDataWriter;
}

/** Everything that arrived for one campaign correlation ID. */
struct pf_CampaignResults
{
    bool haveFinal = false;
    pf_ResultsEnvelope overall;                        // valid when haveFinal
    std::vector<pf_ResultsEnvelope> subproblemResults;
    std::vector<pf_ResultsEnvelope> interim;

    /**
     * Ruling D4. Final envelopes from the NON-ROOT masters that
     * execution.results.returnScopes named -- each with scope "node:<id>".
     *
     * They accumulate exactly as subproblemResults do and, like them, do NOT
     * complete the campaign: the root's "overall" envelope is what the caller
     * waited for, and a mid that answered first must not open the gate on an
     * answer that is only part of the picture. What they DO need is a bounded
     * settle window after the root's envelope, because a mid publishes from a
     * different process and its sample can legitimately arrive a few
     * milliseconds after the root's. See waitForFinal().
     */
    std::vector<pf_ResultsEnvelope> nodeResults;

    /**
     * PF_SERVICE_STATUS records that arrived for this campaign. Populated
     * whether or not a result ever arrives, which
     * is the point: the case this channel exists for is the one where no
     * result is coming.
     */
    std::vector<pf_ResultsServiceError> serviceErrors;

    /**
     * True when a status with scope "overall" and a validation or transport
     * category arrived BEFORE any result. That is a NACK -- the submission is
     * rejected or cannot be distributed -- and it short-circuits the wait
     * instead of letting the application sit out its full results timeout for
     * an answer that is never going to come.
     */
    bool nacked = false;
    pf_ResultsServiceError nack;

    /**
     * Envelopes of ANOTHER submission of this campaign's
     * definition, under this application id, that the collector dropped with
     * a results.foreign_submission record: a campaign left behind by a client
     * that left answers under its own id, and this application never completes
     * on it. Counted here so the drop is observable without the stream.
     */
    std::size_t foreignSubmissions = 0U;

    /**
     * THE DRAIN after the root's envelope: how many
     * origins the envelope's own records name (pf_ResultsCollector::
     * namedOrigins()), how many of them had a status record of their own in
     * serviceErrors when the wait returned, and how long the drain waited, in
     * ms. drainMs is -1 when no drain ran: no final envelope, or an envelope
     * that names no origin (a clean campaign).
     */
    std::size_t drainNamed = 0U;
    std::size_t drainHave = 0U;
    long long drainMs = -1;

    /**
     * WHAT THE COLLECTOR HEARD for this campaign,
     * for the client's own window expiry (client.results_timeout): the
     * distinct scopes of the status records and envelopes it took, in arrival
     * order, how many of each it took, and the admission records:
     * "started" once a state.submission_started arrived, else "queued" with
     * the last position a state.submission_queued named. Noted as each sample
     * is taken; nothing here gates a wait or changes what is kept above.
     */
    std::vector<std::string> heardScopes;
    std::size_t heardRecords = 0U;
    std::size_t heardEnvelopes = 0U;
    std::string admission;
    std::string admissionPosition;
};

/**
 * The heard scopes as the record prints them: comma
 * separated in arrival order, at most \p cap, then `+<n>` for the rest; `-`
 * when nothing is heard.
 */
std::string pf_Results_HeardList(const pf_CampaignResults& results, std::size_t cap = 16U);

/**
 * The detail of client.results_timeout:
 * `correlation_id=<cid>; window_seconds=<n>; window_source=<argument|document>;
 * waited_ms=<n>; submission=<queued|started|unknown>; heard=<list>;
 * records=<n>; envelopes=<n>`, and `; position=<n>` at the END after a queued
 * submission.
 */
std::string pf_Results_TimeoutDetail(
    const pf_CampaignResults& results,
    const std::string& correlationId,
    long windowSeconds,
    const std::string& windowSource,
    long long waitedMs);

/**
 * App-side collector. Fed by the OVERALL_RESULTS listener, it demultiplexes
 * envelopes by correlation ID and completes a waitable gate when the final
 * "overall" envelope for a campaign arrives.
 *
 * Every member is thread-safe: envelopes arrive on a DDS listener thread while
 * the submitting thread waits.
 */
class pf_ResultsCollector
{
public:
    /** Registers interest in a correlation ID before publishing the problem. */
    void expect(const std::string& correlationId);

    /** Accepts one decoded envelope. Unknown correlation IDs are ignored. */
    void onEnvelope(const pf_ResultsEnvelope& envelope);

    /**
     * Accepts one PF_SERVICE_STATUS record. Unknown correlation IDs are
     * ignored, with ONE deliberate exception: a record whose correlationId is
     * empty is delivered to every waiting campaign. Producers on paths that
     * never received a CID -- the OverallProblem service rejecting a submission
     * before it has parsed one, for instance -- have no other way to reach the
     * only application that is waiting, and dropping those records would
     * silently re-create the very silence this channel removes.
     *
     * A scope-"overall" record in a validation or transport category opens the
     * gate: see pf_CampaignResults::nacked.
     */
    void onServiceStatus(
        const std::string& correlationId,
        const pf_ResultsServiceError& serviceError);

    /**
     * Blocks until the final "overall" envelope for correlationId arrives or
     * the timeout expires. Returns true only when a final envelope is
     * received; output is filled either way with whatever accumulated.
     *
     * When the root's envelope arrives and at least one non-root scope is
     * EXPECTED, the wait continues for a bounded settle window rather than
     * returning immediately. A mid publishes from its own process on its own
     * schedule; the root's answer is not evidence that the mid's has landed.
     * The window is bounded and the return value does NOT depend on it -- a
     * campaign whose mid never answers still returns true with the root's
     * result and simply carries no entry for that node, which is exactly what
     * "ABSENT means not observed" requires.
     *
     * expectedNodeScopes is the count the caller derived from the definition's
     * returnScopes; zero (the default) returns on the root's envelope with no
     * settle window.
     *
     * THE DRAIN, inside the same settle window. When the
     * root's envelope names an origin -- namedOrigins() -- the wait also
     * continues until every named origin has a status record of its own in
     * serviceErrors, or the window ends: a leaf's record and the root's
     * envelope leave two processes in the same millisecond, and the root's
     * arrival is no evidence that the leaf's has landed. An envelope that
     * names no origin adds no drain. The drain runs only when
     * settleWindow is positive; its outcome is in output.drainNamed,
     * drainHave and drainMs, and the return value never depends on it.
     */
    bool waitForFinal(
        const std::string& correlationId,
        std::chrono::seconds timeout,
        pf_CampaignResults& output,
        std::size_t expectedNodeScopes = 0U,
        std::chrono::milliseconds settleWindow = std::chrono::milliseconds(0));

    /**
     * Decodes a wire message into an envelope. The wire's routing fields
     * override any duplicates inside the payload. Returns a failed pf_Status on
     * malformed payloads; callers must log and continue, never terminate.
     */
    static pf_Status decode(
        const pfMessenger::OVERALL_RESULTS& message,
        pf_ResultsEnvelope& output);

    /**
     * The origins a final envelope's own records name,
     * each once: the `origin=<scope>` (a subproblem: or node: scope) and the
     * `child_service_id=<id>` of its serviceErrors' details, and the
     * `subproblem:<id>` and `(subproblem service <id>)` its diagnostics name.
     * A subproblem scope and a service id are one origin, written as the
     * decimal service id; a node: scope is written as the scope. The
     * envelope's producer is never named. A clean envelope names none.
     */
    static std::vector<std::string> namedOrigins(const pf_ResultsEnvelope& envelope);

    /** True when \p records hold a record of the origin's own --
     *  a service id matched on originServiceId, a scope on scope. */
    static bool originHeard(
        const std::string& origin,
        const std::vector<pf_ResultsServiceError>& records);

private:
    struct Slot
    {
        pf_CampaignResults results;
        pf_SyncGate gate;
    };

    // Returns nullptr for a correlation ID that is never expected, so a stale
    // sample replayed to a late-joining app cannot allocate unbounded state.
    Slot* find(const std::string& correlationId);

    // For an envelope no slot expects: when a slot waits for
    // another submission of the same definition under the same application id,
    // counts the drop on that slot and returns the record's detail; empty
    // otherwise. Caller holds m_Mutex.
    std::string noteForeignSubmission(const pf_ResultsEnvelope& envelope);

    std::mutex m_Mutex;
    std::map<std::string, std::unique_ptr<Slot>> m_Slots;
};

/**
 * Node-side publisher. Solver managers call this at a terminal solve state.
 * A failed results write is reported and swallowed: losing a result must not
 * kill a solve service that has already done the work.
 */
class pf_ResultsPublisher
{
public:
    void setWriter(pfMessenger::OVERALL_RESULTSDataWriter* writer_ptr);

    /**
     * Encodes and publishes. 'recipient' is the return-to service ID from the
     * RT command option. Applies the payload caps in pf_Results_Types.h before
     * writing.
     */
    pf_Status publish(std::uint64_t recipient, const pf_ResultsEnvelope& envelope);

    /**
     * Applies PF_RESULTS_MAX_PRIMAL_VALUES and PF_RESULTS_MAX_PAYLOAD_BYTES,
     * setting primalValuesTruncated and appending a diagnostic when either
     * bound binds. Exposed for testing.
     */
    static void applyPayloadCaps(pf_ResultsEnvelope& envelope);

private:
    pfMessenger::OVERALL_RESULTSDataWriter* m_Writer_ptr = nullptr;
};

/**
 * Reads the RT and CID command options that the submitting app minted and the
 * OverallProblem service forwarded into this module's commands. Returns false
 * when the option is absent, which is the normal case for the legacy demo path
 * that mints neither.
 */
class pf_Commands;
bool pf_Results_FindReturnTo(pf_Commands& commands, std::uint64_t& returnToServiceId);
bool pf_Results_FindCorrelationId(pf_Commands& commands, std::string& correlationId);

/**
 * THE CORRELATION ID NAMES ONE SUBMISSION:
 *
 *     <problemId>@r<revision>.<contentHash[0:12]>-<appServiceId>.<submission>
 *
 * where <submission> is the submission token (pf_Results_MakeSubmissionToken,
 * the token every module carries as pf.submission). A per-process counter in
 * that field would be 1 in every process, so two processes that submitted one
 * definition under one application id would mint one id, and the second would
 * complete on the first one's campaign. A control command
 * appends ".cmd-<commandId>" to the id it addresses.
 */
std::string pf_Results_MakeCorrelationId(
    const std::string& problemId,
    unsigned long long revision,
    const std::string& contentHash,
    unsigned long long appServiceId,
    const std::string& submission);

/** 64 random bits in hex: one per submission and one per update. */
std::string pf_Results_MakeSubmissionToken();

/**
 * The id's submission field (the text after "-<appServiceId>." up to the next
 * '.'), or empty for a string that is not a minted id.
 */
std::string pf_Results_SubmissionOf(const std::string& correlationId);

/**
 * The id less its submission: "<problemId>@r<revision>.<hash12>-<appServiceId>.",
 * the same for every submission of one definition by one application id; empty
 * for a string that is not a minted id.
 */
std::string pf_Results_CampaignOf(const std::string& correlationId);

/**
 * What an update and a command address: the id the submission RECORDED in its
 * topology snapshot, never one recomputed from the definition. `legacy` (the
 * pre-ident1 recomputation) answers only for a snapshot that records none.
 */
std::string pf_Results_AddressedCorrelationId(
    const std::string& recorded,
    const std::string& legacy);
