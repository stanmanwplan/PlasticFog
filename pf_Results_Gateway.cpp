//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_Clock.h"
#include "pf_Results_Gateway.h"
#include "pf_Vocabulary.h"   // the words of the honest minimum

#include "pf_Command.h"
#include "pf_Commands.h"

#include "MessengerTypeSupportImpl.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <functional>
#include <random>
#include <sstream>
#include <thread>
#include <utility>

namespace
{

pf_Error makeGatewayError(
    pf_ErrorCategory category,
    const char* code,
    std::string message,
    std::string nativeDetail = std::string())
{
    pf_Error error;
    error.severity = pf_ErrorSeverity::Error;
    error.category = category;
    error.code = code ? code : pf_ErrorCodes::GeneralFailure;
    error.message = std::move(message);
    error.context.native_detail = std::move(nativeDetail);
    return error;
}

bool findCommandOption(pf_Commands& commands, const std::string& option, std::string& value)
{
    // Options ride on the cmd_SOLVE that the graph builder attaches to every
    // module, and the OverallProblem service forwards module commands intact.
    const std::vector<pf_Command*> theCommands = commands.getCommands();
    for (pf_Command* command_ptr : theCommands)
    {
        if (!command_ptr) continue;
        const pfCmd_ns::opts options = command_ptr->getCmdOptions();
        for (const auto& entry : options)
        {
            if (entry.first == option)
            {
                value = entry.second;
                return true;
            }
        }
    }
    return false;
}

// Locates the submission field of a minted id (pf_Results_MakeCorrelationId):
// the text after "-<appServiceId>." up to the next '.' or the end.
bool findSubmissionField(const std::string& id, std::size_t& begin, std::size_t& end)
{
    const std::size_t revision = id.find("@r");
    if (revision == std::string::npos) return false;
    const std::size_t dash = id.find('-', revision + 2U);
    if (dash == std::string::npos) return false;
    const std::size_t dot = id.find('.', dash + 1U);
    if (dot == std::string::npos || dot == dash + 1U) return false;
    for (std::size_t index = dash + 1U; index < dot; ++index)
    {
        if (!std::isdigit(static_cast<unsigned char>(id[index]))) return false;
    }
    begin = dot + 1U;
    end = id.find('.', begin);
    if (end == std::string::npos) end = id.size();
    return end > begin;
}

} // namespace

// ------------------------------------------------------------ the identity

std::string pf_Results_MakeCorrelationId(
    const std::string& problemId,
    unsigned long long revision,
    const std::string& contentHash,
    unsigned long long appServiceId,
    const std::string& submission)
{
    std::ostringstream id;
    id << problemId << "@r" << revision << ".";
    id << (contentHash.size() >= 12U ? contentHash.substr(0U, 12U) : contentHash);
    id << "-" << appServiceId << "." << submission;
    return id.str();
}

// Random rather than derived: an id plus a counter repeats
// across two processes that submit one definition, and a token that repeats
// is no key.
std::string pf_Results_MakeSubmissionToken()
{
    std::random_device device;
    std::uint64_t bits = (static_cast<std::uint64_t>(device()) << 32) ^ static_cast<std::uint64_t>(device());
    bits ^= static_cast<std::uint64_t>(pf_RawClock::now().time_since_epoch().count());
    std::ostringstream token;
    token << std::hex;
    token.width(16);
    token.fill('0');
    token << bits;
    return token.str();
}

std::string pf_Results_SubmissionOf(const std::string& correlationId)
{
    std::size_t begin = 0U;
    std::size_t end = 0U;
    if (!findSubmissionField(correlationId, begin, end)) return std::string();
    return correlationId.substr(begin, end - begin);
}

std::string pf_Results_CampaignOf(const std::string& correlationId)
{
    std::size_t begin = 0U;
    std::size_t end = 0U;
    if (!findSubmissionField(correlationId, begin, end)) return std::string();
    return correlationId.substr(0U, begin);
}

std::string pf_Results_AddressedCorrelationId(
    const std::string& recorded,
    const std::string& legacy)
{
    return recorded.empty() ? legacy : recorded;
}

// ------------------------------------------------- the command's enumeration

// Every envelope a campaign slot accumulated, for
// pf_App --command: the acknowledgement of request_results (matched by
// producer) and the nodeResults[] it appends. The collector files a final
// node:* envelope under nodeResults so a mid cannot satisfy the
// root's solve wait, and a request_results addressed to a mid is answered by
// exactly that envelope -- so the command reads nodeResults too. Only the
// command path reads this list; the campaign's own results document is
// written from the slot's own fields (pf_Submit_Flow.cpp) and never through
// it. Declared where it is used (pf_Submit_Flow.cpp, pf_ClientIdentity_Tests).
std::vector<pf_ResultsEnvelope> pf_Results_CommandEnvelopes(const pf_CampaignResults& results)
{
    std::vector<pf_ResultsEnvelope> all;
    if (results.haveFinal) all.push_back(results.overall);
    all.insert(all.end(), results.subproblemResults.begin(), results.subproblemResults.end());
    all.insert(all.end(), results.nodeResults.begin(), results.nodeResults.end());
    all.insert(all.end(), results.interim.begin(), results.interim.end());
    return all;
}

// One sample taken for a campaign, noted. Caller
// holds the collector's lock.
static void pfNoteHeard(pf_CampaignResults& results, const std::string& scope, bool record)
{
    if (record) results.heardRecords++;
    else results.heardEnvelopes++;
    if (std::find(results.heardScopes.begin(), results.heardScopes.end(), scope) == results.heardScopes.end())
    {
        results.heardScopes.push_back(scope);
    }
}

// The admission records, noted by state.
static void pfNoteAdmission(pf_CampaignResults& results, const pf_ResultsServiceError& record)
{
    if (record.code == pf_ErrorCodes::StateSubmissionStarted)
    {
        results.admission = "started";
    }
    else if (record.code == pf_ErrorCodes::StateSubmissionQueued && results.admission != "started")
    {
        results.admission = "queued";
        const std::string::size_type at = record.detail.find("position=");
        if (at != std::string::npos)
        {
            const std::string::size_type from = at + 9U;
            const std::string::size_type end = record.detail.find(';', from);
            results.admissionPosition =
                record.detail.substr(from, end == std::string::npos ? std::string::npos : end - from);
        }
    }
}

std::string pf_Results_HeardList(const pf_CampaignResults& results, std::size_t cap)
{
    if (results.heardScopes.empty()) return "-";
    std::ostringstream list;
    std::size_t shown = 0U;
    for (const std::string& scope : results.heardScopes)
    {
        if (shown == cap) break;
        list << (shown == 0U ? "" : ",") << scope;
        shown++;
    }
    if (results.heardScopes.size() > shown) list << ",+" << (results.heardScopes.size() - shown);
    return list.str();
}

std::string pf_Results_TimeoutDetail(
    const pf_CampaignResults& results,
    const std::string& correlationId,
    long windowSeconds,
    const std::string& windowSource,
    long long waitedMs)
{
    std::ostringstream detail;
    detail << "correlation_id=" << correlationId
           << "; window_seconds=" << windowSeconds
           << "; window_source=" << windowSource
           << "; waited_ms=" << waitedMs
           << "; submission=" << (results.admission.empty() ? std::string("unknown") : results.admission)
           << "; heard=" << pf_Results_HeardList(results)
           << "; records=" << results.heardRecords
           << "; envelopes=" << results.heardEnvelopes;
    if (results.admission == "queued")
    {
        detail << "; position=" << (results.admissionPosition.empty() ? std::string("-") : results.admissionPosition);
    }
    return detail.str();
}

// ---------------------------------------------------------------- collector

void pf_ResultsCollector::expect(const std::string& correlationId)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (m_Slots.find(correlationId) == m_Slots.end())
    {
        m_Slots.emplace(correlationId, std::unique_ptr<Slot>(new Slot()));
    }
}

pf_ResultsCollector::Slot* pf_ResultsCollector::find(const std::string& correlationId)
{
    // Caller holds m_Mutex.
    const auto found = m_Slots.find(correlationId);
    return found == m_Slots.end() ? nullptr : found->second.get();
}

void pf_ResultsCollector::onEnvelope(const pf_ResultsEnvelope& envelope)
{
    Slot* slot_ptr = nullptr;
    std::string foreignDetail;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        slot_ptr = find(envelope.correlationId);
        if (slot_ptr) pfNoteHeard(slot_ptr->results, envelope.scope, false);
        if (!slot_ptr)
        {
            // A result for a campaign this process is not waiting on. Expected
            // rather than exceptional: another app on the same domain, or a
            // sample left over from an earlier run.
            //
            // When it is ANOTHER SUBMISSION of the definition
            // a slot waits for, under this application id -- a campaign left
            // behind by a client that left, answering under its own id -- the
            // drop is recorded. It never completes this application.
            foreignDetail = noteForeignSubmission(envelope);
            if (foreignDetail.empty()) return;
        }
        else if (!envelope.isFinal)
        {
            slot_ptr->results.interim.push_back(envelope);
            return;
        }
        else if (envelope.scope == "overall")
        {
            slot_ptr->results.overall = envelope;
            slot_ptr->results.haveFinal = true;
        }
        else if (envelope.scope.rfind("subproblem:", 0U) == 0U)
        {
            // Subproblem finals accumulate but do not complete the campaign.
            slot_ptr->results.subproblemResults.push_back(envelope);
            return;
        }
        else if (pf_ScopeIsNodePath(envelope.scope))
        {
            // Ruling D4. A non-root master named by returnScopes. It
            // accumulates and does NOT complete the campaign: the caller asked
            // for the overall answer, and a mid that finished its own subtree
            // first has not produced it.
            //
            // LAST WRITER WINS PER SCOPE, deliberately. A mid completes an
            // inner campaign per pricing round of its parent, and each
            // completion reaches this collector. Appending would give one
            // entry per round, and the document would report a node's
            // intermediate rounds as though they were separate nodes. The
            // final round is the one that describes the node's own subtree at
            // the point the root's answer is formed.
            bool replaced = false;
            for (std::size_t index = 0U; index < slot_ptr->results.nodeResults.size(); ++index)
            {
                if (slot_ptr->results.nodeResults[index].scope == envelope.scope)
                {
                    slot_ptr->results.nodeResults[index] = envelope;
                    replaced = true;
                    break;
                }
            }
            if (!replaced) slot_ptr->results.nodeResults.push_back(envelope);
            return;
        }
        else
        {
            slot_ptr->results.interim.push_back(envelope);
            return;
        }
    }

    if (!foreignDetail.empty())
    {
        PF_LOG_WARNING_NATIVE(
            pf_ErrorCategory::State,
            pf_ErrorCodes::ResultsForeignSubmission,
            foreignDetail,
            "An envelope of another submission of this campaign's definition arrived and was "
            "dropped: this application completes only on its own submission's envelopes.");
        return;
    }

    // Opened outside the lock, and only after the payload above is stored, so a
    // waiter that observes the open gate is entitled to read the results.
    slot_ptr->gate.open();
}

std::string pf_ResultsCollector::noteForeignSubmission(const pf_ResultsEnvelope& envelope)
{
    // Caller holds m_Mutex.
    const std::string campaign = pf_Results_CampaignOf(envelope.correlationId);
    if (campaign.empty()) return std::string();
    const std::string submission = pf_Results_SubmissionOf(envelope.correlationId);
    for (const auto& entry : m_Slots)
    {
        if (pf_Results_CampaignOf(entry.first) != campaign) continue;
        const std::string expected = pf_Results_SubmissionOf(entry.first);
        if (expected == submission) continue;
        entry.second->results.foreignSubmissions++;
        std::ostringstream detail;
        detail << "correlation_id=" << envelope.correlationId
               << "; submission=" << submission
               << "; expected_correlation_id=" << entry.first
               << "; expected_submission=" << expected
               << "; scope=" << envelope.scope
               << "; final=" << (envelope.isFinal ? 1 : 0)
               << "; producer_service_id=" << envelope.producerServiceId;
        return detail.str();
    }
    return std::string();
}

void pf_ResultsCollector::onServiceStatus(
    const std::string& correlationId,
    const pf_ResultsServiceError& serviceError)
{
    // A status carrying scope "overall" in a validation or transport category
    // is the NACK: the submission is rejected, or could not be distributed, so
    // no result is coming and waiting the full timeout would only delay the
    // report of a failure that is already known.
    const bool isNack =
        serviceError.scope == "overall"
        && (serviceError.category == "validation" || serviceError.category == "transport");

    std::vector<Slot*> opened;
    std::string foreignDetail;

    {
        std::lock_guard<std::mutex> lock(m_Mutex);

        // A status WITHOUT a correlation id says nothing about WHICH campaign
        // it is about, and this collector may hold several -- a control slot
        // and a campaign slot at one submit, and the DataReader is listening for
        // broadcast status, so a rejection produced for another application's
        // malformed submission arrives here too.
        //
        // BOTH HALVES ARE KEPT, and they are different halves. The record is
        // still delivered to every slot: carrying it is what the broadcast is
        // for, and an application that can see the status can act on it. What
        // an uncorrelated status may NOT do is be recorded as a particular
        // campaign's OWN rejection, because nothing establishes that it is
        // about that campaign's submission -- and that record is what opens
        // the wait gate and makes waitForFinal() report "your submission is
        // rejected" to a solve that is proceeding normally.
        const bool correlated = !correlationId.empty();

        std::vector<Slot*> targets;
        if (!correlated)
        {
            // Broadcast: a producer that never saw a CID still has to be able
            // to reach the application that is waiting.
            for (const auto& entry : m_Slots)
            {
                targets.push_back(entry.second.get());
            }
        }
        else if (Slot* const slot_ptr = find(correlationId))
        {
            targets.push_back(slot_ptr);
        }
        else
        {
            // A status record of ANOTHER SUBMISSION of
            // the definition a slot waits for is dropped, and
            // said, as an envelope's drop is. A
            // service stamps a command's correlation on that command's
            // acknowledgement only; a record under a command id derived from
            // this submission's own id is not foreign and stays silent.
            pf_ResultsEnvelope asRecord;
            asRecord.correlationId = correlationId;
            asRecord.scope = serviceError.scope;
            asRecord.isFinal = false;
            asRecord.producerServiceId = serviceError.originServiceId;
            foreignDetail = noteForeignSubmission(asRecord);
            if (!foreignDetail.empty())
            {
                foreignDetail += "; record=status; code=" + serviceError.code;
            }
        }

        for (Slot* const slot_ptr : targets)
        {
            slot_ptr->results.serviceErrors.push_back(serviceError);
            pfNoteHeard(slot_ptr->results, serviceError.scope, true);
            pfNoteAdmission(slot_ptr->results, serviceError);

            // Only the FIRST nack is recorded, only when the status names the
            // campaign it rejects, and only when no result has already landed:
            // a status that follows a delivered result is diagnostic, not a
            // rejection of it.
            if (isNack && correlated &&
                !slot_ptr->results.haveFinal && !slot_ptr->results.nacked)
            {
                slot_ptr->results.nacked = true;
                slot_ptr->results.nack = serviceError;
                opened.push_back(slot_ptr);
            }
        }
    }

    if (!foreignDetail.empty())
    {
        PF_LOG_WARNING_NATIVE(
            pf_ErrorCategory::State,
            pf_ErrorCodes::ResultsForeignSubmission,
            foreignDetail,
            "A status record of another submission of this campaign's definition arrived and was "
            "dropped: this application records only its own submission's status.");
    }

    // Opened outside the lock, and only after the payload is stored, so a
    // waiter that observes the open gate is entitled to read the record.
    for (Slot* const slot_ptr : opened)
    {
        slot_ptr->gate.open();
    }
}

// THE ORIGINS AN ENVELOPE NAMES.
std::vector<std::string> pf_ResultsCollector::namedOrigins(const pf_ResultsEnvelope& envelope)
{
    std::vector<std::string> origins;
    const auto add = [&](const std::string& origin) {
        if (origin.empty() || origin == std::to_string(envelope.producerServiceId)) return;
        if (std::find(origins.begin(), origins.end(), origin) == origins.end()) origins.push_back(origin);
    };
    // A run of digits at \p at, or empty.
    const auto digitsAt = [](const std::string& text, std::size_t at) {
        std::size_t end = at;
        while (end < text.size() && std::isdigit(static_cast<unsigned char>(text[end]))) ++end;
        return text.substr(at, end - at);
    };
    // A scope as an origin: a subproblem scope (or path) is its last
    // component's service id; a node: scope is itself; anything else
    // (origin=arrival, overall, rmp) names no origin.
    const auto scopeOrigin = [&](const std::string& scope) {
        if (scope.rfind("node:", 0U) == 0U) return scope;
        const std::size_t last = scope.rfind("subproblem:");
        if (scope.rfind("subproblem:", 0U) != 0U || last == std::string::npos) return std::string();
        const std::string id = digitsAt(scope, last + std::string("subproblem:").size());
        return id;
    };
    // The value of `key` where it starts the text or follows "; " or a space,
    // so `child_service_id=` never matches inside `next_child_service_id=`.
    const auto eachValue = [](const std::string& text, const std::string& key,
                              const std::function<void(const std::string&)>& take) {
        for (std::size_t at = text.find(key); at != std::string::npos; at = text.find(key, at + 1U))
        {
            if (at != 0U && text[at - 1U] != ' ' && text[at - 1U] != ';') continue;
            const std::size_t from = at + key.size();
            std::size_t end = text.find_first_of("; ", from);
            if (end == std::string::npos) end = text.size();
            take(text.substr(from, end - from));
        }
    };
    for (const pf_ResultsServiceError& record : envelope.serviceErrors)
    {
        eachValue(record.detail, "origin=", [&](const std::string& value) { add(scopeOrigin(value)); });
        eachValue(record.detail, "child_service_id=", [&](const std::string& value) {
            add(digitsAt(value, 0U) == value ? value : std::string());
        });
    }
    for (const std::string& note : envelope.diagnostics)
    {
        for (std::size_t at = note.find("subproblem:"); at != std::string::npos;
             at = note.find("subproblem:", at + 1U))
        {
            add(digitsAt(note, at + std::string("subproblem:").size()));
        }
        const std::string service = "(subproblem service ";
        for (std::size_t at = note.find(service); at != std::string::npos; at = note.find(service, at + 1U))
        {
            add(digitsAt(note, at + service.size()));
        }
    }
    return origins;
}

bool pf_ResultsCollector::originHeard(
    const std::string& origin,
    const std::vector<pf_ResultsServiceError>& records)
{
    const bool byService = !origin.empty()
        && std::all_of(origin.begin(), origin.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); });
    for (const pf_ResultsServiceError& record : records)
    {
        if (byService ? std::to_string(record.originServiceId) == origin : record.scope == origin) return true;
    }
    return false;
}

bool pf_ResultsCollector::waitForFinal(
    const std::string& correlationId,
    std::chrono::seconds timeout,
    pf_CampaignResults& output,
    std::size_t expectedNodeScopes,
    std::chrono::milliseconds settleWindow)
{
    Slot* slot_ptr = nullptr;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        slot_ptr = find(correlationId);
    }
    if (!slot_ptr) return false;

    const bool arrived = slot_ptr->gate.waitFor(timeout);

    // The gate opens on a NACK as well as on a final envelope, so "arrived" is
    // not "a final result is in". Read the fact the settle window's own
    // contract below is stated in terms of.
    bool haveFinal = false;
    std::vector<std::string> named;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        haveFinal = slot_ptr->results.haveFinal;
        if (haveFinal) named = namedOrigins(slot_ptr->results.overall);
    }

    // THE BOUNDED SETTLE WINDOW.
    //
    // The gate opens on the ROOT's envelope, and a mid's envelope comes from a
    // different process over a different DDS sample. The root's arrival is
    // therefore not evidence that the mid's has landed -- only that the answer
    // the caller waited for has. Rather than widen the gate (which would make
    // the campaign's completion depend on a node that may legitimately never
    // answer), the wait polls for a bounded extra period AFTER the answer is
    // already in hand.
    //
    // Three properties make this safe rather than a race dressed up as a
    // policy: the window is entered ONLY after a successful final; it exits
    // EARLY the moment every expected scope has arrived, so the common case
    // costs one poll interval and not the whole window; and the RETURN VALUE
    // never depends on it. A campaign whose mid is silent returns its answer
    // carrying no entry for that node -- which is
    // the "ABSENT means not observed" rule holding at the collection site
    // rather than only in the documentation.
    //
    // GATED ON haveFinal, not on the gate. A NACK opens the gate too, and a
    // rejected campaign's mids will never answer, so `have >=
    // expectedNodeScopes` could never become true and the loop would poll out
    // the whole window before reporting a failure that is already known -- undoing
    // the short-circuit the NACK channel exists to provide. "Entered ONLY after
    // a successful final" is what the paragraph above says; this is that
    // sentence in code.
    //
    // THE DRAIN shares the window. The origins the root's
    // envelope names -- the leaf that proved its block unbounded, the child a
    // refusal came from -- published their own records on the status channel
    // in the same millisecond as the root's answer, from processes of their
    // own, and the application departs moments after the envelope. So the
    // same bounded wait also lasts until every named origin has a record of
    // its own (originHeard()), and ends early the moment both conditions
    // hold. An envelope that names no origin adds no condition.
    std::size_t drainHave = 0U;
    long long drainMs = -1;
    if (arrived && haveFinal && (expectedNodeScopes > 0U || !named.empty()) && settleWindow.count() > 0)
    {
        const pf_RawClock::time_point started = pf_RawClock::now();
        const pf_RawClock::time_point deadline = started + settleWindow;
        for (;;)
        {
            std::size_t have = 0U;
            {
                std::lock_guard<std::mutex> lock(m_Mutex);
                have = slot_ptr->results.nodeResults.size();
                drainHave = 0U;
                for (const std::string& origin : named)
                {
                    if (originHeard(origin, slot_ptr->results.serviceErrors)) drainHave++;
                }
            }
            if (have >= expectedNodeScopes && drainHave >= named.size()) break;
            if (pf_RawClock::now() >= deadline) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        if (!named.empty())
        {
            drainMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                pf_RawClock::now() - started).count();
        }
    }

    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        output = slot_ptr->results;
    }
    if (drainMs >= 0)
    {
        output.drainNamed = named.size();
        output.drainHave = drainHave;
        output.drainMs = drainMs;
    }
    return arrived && output.haveFinal;
}

// THE DECODER'S READ-BACK. The payload cap's count travels as
// the marker `substitutionsTruncated=<n>` in the diagnostics (the codec and the
// IDL are frozen); it is read back into the envelope's field here, so
// pricingDistributed() answers from a count. External linkage for the one unit
// that checks it (bh2u_ResultsGateway_Red_Tests declares it).
void pf_Results_ReadBackMarkers(pf_ResultsEnvelope& envelope)
{
    static const std::string kMarker = "substitutionsTruncated=";
    static const std::string kUnprovenMarker = "nodesUnproven=";   // the unproven nodes the cap shed
    for (const std::string& note : envelope.diagnostics)
    {
        const bool truncated = (note.compare(0U, kMarker.size(), kMarker) == 0);
        const bool unproven = !truncated && (note.compare(0U, kUnprovenMarker.size(), kUnprovenMarker) == 0);
        if (!truncated && !unproven) continue;
        const std::string digits = note.substr(truncated ? kMarker.size() : kUnprovenMarker.size());
        if (digits.empty() || digits.find_first_not_of("0123456789") != std::string::npos) continue;
        const std::size_t count = static_cast<std::size_t>(std::strtoull(digits.c_str(), nullptr, 10));
        if (truncated) envelope.substitutionsTruncated = count;
        else envelope.unprovenNodesShed = count;
    }
}

pf_Status pf_ResultsCollector::decode(
    const pfMessenger::OVERALL_RESULTS& message,
    pf_ResultsEnvelope& output)
{
    const char* const payload = message.payload.in();
    const pf_Status parsed = pf_ResultsEnvelope::parse(payload ? payload : "", output);
    if (!parsed) return parsed;
    pf_Results_ReadBackMarkers(output);

    // Routing lives in the typed fields; they win over payload duplicates so a
    // stale or hand-edited payload cannot misroute a result.
    output.overallProblemId = message.overallProblemId;
    output.isFinal = message.isFinal;
    if (const char* const correlationId = message.correlationId.in())
    {
        output.correlationId = correlationId;
    }
    if (const char* const scope = message.scope.in())
    {
        if (*scope != '\0') output.scope = scope;
    }
    return pf_Status::success();
}

// ---------------------------------------------------------------- publisher

void pf_ResultsPublisher::setWriter(pfMessenger::OVERALL_RESULTSDataWriter* writer_ptr)
{
    m_Writer_ptr = writer_ptr;
}

// THE HONEST MINIMUM. An envelope that does not fit under the payload cap even with every optional field shed --
// its word, its bound and their markers are what is left, and they do not fit -- is not published as it is (the
// writer would be handed a sample the cap exists to prevent) and is not withheld (a collector left waiting for it
// waits out its whole window). What is published is the least the vocabulary allows an answer to say: status
// `unknown`, no objective, no bound, no gap (marked absent), `why_unknown=payload_cap`, and the marker
// `payload_cap:` naming the cap, the size the envelope had and what is withheld. The routing fields and the
// constant-size ones stay; the pricing count stays, so a mixed result is not published as distributed; the service
// errors stay where they fit beside the rest, and are named as withheld where they do not.
//
// `withheld` arrives with what the cap shed before this point; this function adds what the minimum leaves out.
// External linkage for the unit that checks it.
pf_ResultsEnvelope pf_ResultsHonestMinimum(const pf_ResultsEnvelope& envelope, std::size_t payloadBytes,
                                           std::vector<std::string> withheld)
{
    std::vector<std::string> lost;
    if (envelope.status != pf_SolveStatus::Unknown) lost.push_back(std::string("status:") + pf_SolveStatusToString(envelope.status));
    for (const char* const field : {"objectiveValue", "bestBound", "gap"})
    {
        if (!envelope.marksAbsent(field)) lost.push_back(field);
    }
    for (const std::string& note : envelope.diagnostics)
    {
        if (note.compare(0U, 13U, "window_bound:") == 0) { lost.push_back("window_bound"); break; }
    }
    if (!envelope.primalValues.empty()) lost.push_back("primalValues:" + std::to_string(envelope.primalValues.size()));
    if (!envelope.perNode.empty()) lost.push_back("perNode:" + std::to_string(envelope.perNode.size()));
    if (!envelope.substitutedBlocks.empty()) lost.push_back("substitutedBlocks:" + std::to_string(envelope.substitutedBlocks.size()));
    if (!envelope.degradedBlocks.empty()) lost.push_back("degradedBlocks:" + std::to_string(envelope.degradedBlocks.size()));
    if (!envelope.localBlocks.empty()) lost.push_back("localBlocks:" + std::to_string(envelope.localBlocks.size()));
    if (!envelope.contract.empty()) lost.push_back("contract");
    withheld.insert(withheld.begin(), lost.begin(), lost.end());

    pf_ResultsEnvelope minimum = envelope;   // the routing and constant-size fields
    minimum.status = pf_SolveStatus::Unknown;
    minimum.objectiveValue = 0.0;
    minimum.bestBound = 0.0;
    minimum.gap = 0.0;
    minimum.primalValuesTruncated = envelope.primalValuesTruncated || !envelope.primalValues.empty();
    minimum.primalValues.clear();
    minimum.substitutionsTruncated = envelope.substitutionsTruncated + envelope.substitutedBlocks.size();
    minimum.substitutedBlocks.clear();
    minimum.degradedBlocks.clear();
    minimum.perNode.clear();
    minimum.localBlocks.clear();
    minimum.contract.clear();

    const auto markers = [&](const std::vector<std::string>& named) -> std::vector<std::string>
    {
        std::vector<std::string> notes;
        notes.push_back(std::string(PF_WORD_UNKNOWN_BOUND) + "none; source=none (the payload cap withheld the answer); "
                        PF_WORD_WHY_UNKNOWN "payload_cap");
        std::ostringstream cap;
        cap << PF_WORD_PAYLOAD_CAP << " cap_bytes=" << PF_RESULTS_MAX_PAYLOAD_BYTES << "; payload_bytes=" << payloadBytes
            << "; withheld=";
        for (std::size_t i = 0U; i < named.size(); ++i) cap << (i == 0U ? "" : ",") << named[i];
        notes.push_back(cap.str());
        if (minimum.substitutionsTruncated > 0U) notes.push_back("substitutionsTruncated=" + std::to_string(minimum.substitutionsTruncated));
        if (minimum.unprovenNodesShed > 0U) notes.push_back("nodesUnproven=" + std::to_string(minimum.unprovenNodesShed));
        notes.push_back("absent=objectiveValue,bestBound,gap");
        return notes;
    };
    minimum.diagnostics = markers(withheld);
    if (minimum.serialize().size() > PF_RESULTS_MAX_PAYLOAD_BYTES && !minimum.serviceErrors.empty())
    {
        withheld.push_back("serviceErrors:" + std::to_string(minimum.serviceErrors.size()));
        minimum.serviceErrors.clear();
        minimum.diagnostics = markers(withheld);
    }
    return minimum;
}

void pf_ResultsPublisher::applyPayloadCaps(pf_ResultsEnvelope& envelope)
{
    const std::size_t payloadBytes = envelope.serialize().size();
    std::vector<std::string> shed;   // what the steps below take out, named by the honest minimum if it is reached
    const std::size_t primalCount = envelope.primalValues.size();
    if (envelope.primalValues.size() > PF_RESULTS_MAX_PRIMAL_VALUES)
    {
        std::ostringstream note;
        note << "primal values truncated from " << envelope.primalValues.size()
             << " to " << PF_RESULTS_MAX_PRIMAL_VALUES
             << " entries to bound the results payload";
        envelope.primalValues.resize(PF_RESULTS_MAX_PRIMAL_VALUES);
        envelope.primalValuesTruncated = true;
        envelope.diagnostics.push_back(note.str());
    }

    // Long variable names can breach the byte bound well before the entry
    // bound, so halve until the serialized form fits.
    while (envelope.serialize().size() > PF_RESULTS_MAX_PAYLOAD_BYTES &&
           !envelope.primalValues.empty())
    {
        envelope.primalValues.resize(envelope.primalValues.size() / 2U);
        envelope.primalValuesTruncated = true;
    }
    if (envelope.primalValuesTruncated &&
        envelope.diagnostics.empty())
    {
        envelope.diagnostics.push_back(
            "primal values truncated to bound the results payload");
    }
    if (envelope.primalValues.size() < primalCount)
    {
        shed.push_back("primalValues:" + std::to_string(primalCount - envelope.primalValues.size()));
    }

    // EVERY VARIABLE-LENGTH FIELD, not only primalValues. The loop above stops
    // as soon as that one vector is empty, whatever the resulting size, so an
    // envelope made oversized by anything else -- a long diagnostic, the
    // per-node provenance of a wide fan-out, whose entries carry their own
    // substitution and degradation vectors -- is handed to the writer
    // unbounded, against this function's own contract. What that costs is
    // transport-dependent (a rejection, a fragmentation stall, a silent drop)
    // and none of it is what the cap is written to prevent.
    //
    // SHED IN ORDER OF WHAT IS LEAST LOAD-BEARING. The numeric outcome and the
    // correlation are never dropped: an envelope that arrives is worth more
    // than one that does not, and provenance that is ABSENT reads as "not
    // observed", which is the honest reading of a record that could not be
    // carried. Each step says so in a diagnostic, and the diagnostics
    // themselves are the last thing shed so that the note survives wherever it
    // can.
    if (envelope.serialize().size() > PF_RESULTS_MAX_PAYLOAD_BYTES &&
        !envelope.perNode.empty())
    {
        std::ostringstream note;
        note << "per-node provenance dropped (" << envelope.perNode.size()
             << " node(s)) to bound the results payload";
        // THE UNPROVEN WORD SURVIVES THE SHEDDING. The answer's proof word is read off these entries: one
        // node that says `unproven` withdraws the proof. A list emptied here would read as no such node, and
        // the word would become `proven` because a record could not be carried. Their count is the
        // envelope's own field, and the marker below is its wire carrier, kept through the shedding of
        // the diagnostics and read back by the decoder.
        std::size_t unproven = 0U;
        for (const pf_ResultsNodeProvenance& node : envelope.perNode)
        {
            if (node.proofStatus == "unproven") ++unproven;
        }
        shed.push_back("perNode:" + std::to_string(envelope.perNode.size()));
        envelope.perNode.clear();
        envelope.diagnostics.push_back(note.str());
        if (unproven > 0U)
        {
            envelope.unprovenNodesShed += unproven;
            std::ostringstream count;
            count << "nodesUnproven=" << envelope.unprovenNodesShed;
            envelope.diagnostics.push_back(count.str());
        }
    }
    if (envelope.serialize().size() > PF_RESULTS_MAX_PAYLOAD_BYTES &&
        (!envelope.substitutedBlocks.empty() || !envelope.degradedBlocks.empty()))
    {
        std::ostringstream note;
        note << "substitution and degradation records dropped ("
             << envelope.substitutedBlocks.size() << " and "
             << envelope.degradedBlocks.size()
             << ") to bound the results payload";
        // MIXED SURVIVES TRIMMING. provenance.pricing is
        // read off the list (pf_Results_Types.h, pricingDistributed() is
        // substitutedBlocks.empty()), so an emptied list would serialise a mixed
        // result as "distributed" -- absence published as an affirmative
        // claim. The FIRST substitution record is kept (one record is small and
        // bounded) and the count of the rest is stamped, `substitutionsTruncated=<n>`,
        // at the end of the diagnostics, where the shedding below keeps it.
        //
        // The count is the envelope's own field
        // (pf_Results_Types.h), set here; the marker below is its wire
        // carrier, read back by the decoder (pf_Results_ReadBackMarkers()).
        std::size_t substitutionsTruncated = 0U;
        if (!envelope.substitutedBlocks.empty())
        {
            substitutionsTruncated = envelope.substitutedBlocks.size() - 1U;
            envelope.substitutedBlocks.resize(1U);
        }
        envelope.substitutionsTruncated += substitutionsTruncated;
        if (!envelope.degradedBlocks.empty()) shed.push_back("degradedBlocks:" + std::to_string(envelope.degradedBlocks.size()));
        envelope.degradedBlocks.clear();
        envelope.diagnostics.push_back(note.str());
        if (!envelope.substitutedBlocks.empty())
        {
            std::ostringstream count;
            count << "substitutionsTruncated=" << envelope.substitutionsTruncated;
            envelope.diagnostics.push_back(count.str());
        }
    }
    if (envelope.serialize().size() > PF_RESULTS_MAX_PAYLOAD_BYTES &&
        !envelope.diagnostics.empty())
    {
        // NEVER A MARKER. The absent marker is not prose, it is what makes the
        // envelope's 0.0 readable as "no value" (pf_RmpService_Solver_Manager.cpp,
        // pfApplyAbsentRule()). It is short and bounded, so it survives the
        // shedding and goes back at the END, where the client looks for it --
        // and so do the substitutionsTruncated and nodesUnproven counts, and the
        // `window_bound:` note, which says what a limit's bound is derived from
        // and the condition it is valid under: a bound that arrived without it
        // would read as an unconditional one. The same for every note that
        // qualifies the outcome: where an unknown answer's bound came from and
        // why it is unknown, the proof's assumptions and the contract it is
        // given under, an engine's fallback, the reason a solve stopped. The
        // word, the bound and their markers travel together or not at all.
        std::vector<std::string> kept;
        for (const std::string& note : envelope.diagnostics)
        {
            const bool countMarker = (note.compare(0U, 7U, "absent=") == 0
                                      || note.compare(0U, 23U, "substitutionsTruncated=") == 0
                                      || note.compare(0U, 14U, "nodesUnproven=") == 0)
                                     && note.size() < 64U;
            bool outcomeMarker = false;
            for (const char* const marker : {
                     PF_WORD_UNKNOWN_BOUND, PF_WORD_WHY_UNKNOWN, PF_WORD_BOUND_LAGRANGIAN,
                     PF_WORD_BOUND_SOURCE_NONE, PF_WORD_REFUTED_BY_BOUND, PF_WORD_STATUS_BY_GAP,
                     PF_WORD_STAND_IN, PF_WORD_WINDOW_CUT, PF_WORD_PAYLOAD_CAP,
                     "proof=", "trust=", "contract=", "valid_if=", "valid_by=", "point_contract=",
                     "engine_fallback=", "halted:", "unsettled=", "solver.pricing_ceiling:"})
            {
                if (note.find(marker) != std::string::npos)
                {
                    outcomeMarker = true;
                    break;
                }
            }
            if (countMarker || note.compare(0U, 13U, "window_bound:") == 0 || outcomeMarker) kept.push_back(note);
        }
        const std::size_t dropped = envelope.diagnostics.size() - kept.size();
        if (dropped > 0U) shed.push_back("diagnostics:" + std::to_string(dropped));
        envelope.diagnostics.clear();
        std::ostringstream note;
        note << dropped << " diagnostic(s) dropped to bound the results payload";
        envelope.diagnostics.push_back(note.str());
        envelope.diagnostics.insert(envelope.diagnostics.end(), kept.begin(), kept.end());

        // The replacement note is bounded by construction, so one more pass is
        // all this needs: the note itself goes, and the kept markers stay.
        if (envelope.serialize().size() > PF_RESULTS_MAX_PAYLOAD_BYTES)
        {
            envelope.diagnostics = kept;
        }
    }

    // What is left is the word, the bound, their markers and the fields this
    // function is not entitled to alter. Where that still does not fit, the
    // honest minimum is published in its place (pf_ResultsHonestMinimum()). If
    // even that is over the bound the overflow is in the routing fields (the
    // correlation id, the scope), the envelope cannot be addressed, and
    // publish() refuses rather than writes.
    if (envelope.serialize().size() > PF_RESULTS_MAX_PAYLOAD_BYTES)
    {
        envelope = pf_ResultsHonestMinimum(envelope, payloadBytes, shed);
    }
}

pf_Status pf_ResultsPublisher::publish(
    std::uint64_t recipient,
    const pf_ResultsEnvelope& envelope)
{
    if (!m_Writer_ptr)
    {
        return pf_Status::failure(makeGatewayError(
            pf_ErrorCategory::State,
            pf_ErrorCodes::InvalidState,
            "The results writer has not been created, so no result can be published."));
    }
    if (recipient == 0ULL)
    {
        return pf_Status::failure(makeGatewayError(
            pf_ErrorCategory::Validation,
            pf_ErrorCodes::InvalidArgument,
            "No return-to service was supplied with this solve, so there is nowhere "
            "to publish its result.",
            "correlation_id=" + envelope.correlationId));
    }

    pf_ResultsEnvelope bounded = envelope;
    applyPayloadCaps(bounded);
    const std::string payload = bounded.serialize();
    if (payload.size() > PF_RESULTS_MAX_PAYLOAD_BYTES)
    {
        // The caps above shed every field they are entitled to shed, so an
        // envelope still over the bound is over it in the correlation id or
        // the scope, and there is nothing left to trim. Refused rather than
        // written, which is what the sibling publisher on the resource wire
        // already does with an oversized allocation
        // (pf_RmpService_Solver_Manager.cpp, "An allocation payload exceeded
        // the publishable size bound."). Handing the writer a sample the cap
        // exists to prevent, and reporting success, is the one outcome neither
        // wire should have.
        std::ostringstream detail;
        detail << "correlation_id=" << bounded.correlationId
               << "; payload_bytes=" << payload.size()
               << "; bound=" << PF_RESULTS_MAX_PAYLOAD_BYTES;
        return pf_Status::failure(makeGatewayError(
            pf_ErrorCategory::Validation,
            pf_ErrorCodes::InvalidData,
            "A results envelope exceeded the publishable size bound.",
            detail.str()));
    }

    pfMessenger::OVERALL_RESULTS message;
    message.recipient = recipient;
    message.overallProblemId = bounded.overallProblemId;
    message.correlationId = bounded.correlationId.c_str();
    message.scope = bounded.scope.c_str();
    message.isFinal = bounded.isFinal;
    message.payload = payload.c_str();

    const DDS::InstanceHandle_t handle = m_Writer_ptr->register_instance(message);
    const DDS::ReturnCode_t returnCode = m_Writer_ptr->write(message, handle);
    if (returnCode != DDS::RETCODE_OK)
    {
        std::ostringstream detail;
        detail << "recipient=" << recipient
               << "; correlation_id=" << bounded.correlationId
               << "; payload_bytes=" << payload.size()
               << "; return_code=" << returnCode;
        return pf_Status::failure(makeGatewayError(
            pf_ErrorCategory::Transport,
            pf_ErrorCodes::TransportWriteFailed,
            "The results envelope could not be published.",
            detail.str()));
    }
    return pf_Status::success();
}

// ------------------------------------------------------------ option lookup

bool pf_Results_FindReturnTo(pf_Commands& commands, std::uint64_t& returnToServiceId)
{
    std::string value;
    if (!findCommandOption(commands, "RT", value)) return false;
    char* end = nullptr;
    const unsigned long long parsed = std::strtoull(value.c_str(), &end, 10);
    if (end == value.c_str() || parsed == 0ULL) return false;
    returnToServiceId = parsed;
    return true;
}

bool pf_Results_FindCorrelationId(pf_Commands& commands, std::string& correlationId)
{
    std::string value;
    if (!findCommandOption(commands, "CID", value) || value.empty()) return false;
    correlationId = value;
    return true;
}
