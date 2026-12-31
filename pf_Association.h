//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#ifndef PF_ASSOCIATION_H
#define PF_ASSOCIATION_H

/*
* THE ASSOCIATION GATES, THEIR RECORDS, AND RTPS DISCOVERY.
* (Every behaviour here is a rule or a key of pf_Config.h, its old switch
* retired. With every switch unset each accessor below is one
* static comparison, no QoS changes by one byte, and no launch argument or
* submission step changes.)
*
* pf.hosting.module_match_wait_s=<s>. Without it the OverallProblem service distributes a
*   subproblem module after waiting only for ANY matched subscription on its
*   SUBPROB_MODULE writer (pf_Subprob_Module::publish(), current_count >= 1).
*   With it, before the module is written, the service waits up to s
*   seconds until the module's TARGET DataReader is among the writer's matched
*   subscriptions -- named by the USER_DATA text "recipient=<id>" the leaf sets
*   on its SUBPROB_MODULE DataReader under this key or the association record (the
*   same device the match trace uses for the REDUCED_COSTS DataReaders: OpenDDS 3.33's
*   SubscriptionBuiltinTopicData carries no content-filter property). On expiry:
*   transport.module_unmatched with the service id and the elapsed time, and the
*   distribution is abandoned exactly as a failed write abandons it -- never the
*   blind write, never a silent wait. One record per module.
*
* pf.hosting.pair_repair=on (the key's default; the match trace's walk with it). Before a
*   master's first request of a campaign every child's REDUCED_COSTS DataReader must
*   be named among the master's writer's matched subscriptions. A miss that
*   persists pf.hosting.pair_wait_s seconds (default 30) is repaired in this order,
*   each step recorded with its outcome: (i) the master's writer is re-created
*   (cheap, and alone it does not complete the match); (ii) the HARNESS is asked, once per
*   child per submission, to RESTART the child's service (a new process: a new
*   participant and new entity ids) and the master waits pf.hosting.pair_wait_s
*   again for the pair AND for the child to be alive again in its peer-liveness
*   set; (iii) transport.pair_unrepairable naming the pair and the steps taken,
*   through the existing missing-subproblem vehicle (built-in default Abort).
*   When set it takes the place of pf.hosting.match_gate_s's plain bound. In the
*   product the conductor, not a harness, would own the restart.
*
* THE ASSOCIATION RECORD (a rule): (a) The MATCH TIMELINES: a bounded poller per
*   watched writer (a master's REDUCED_COSTS writer, the ovr's SUBPROB_MODULE
*   writer) records every change of the set of children its matched
*   subscriptions name, with the time; (b) the REDUCED_COSTS COUNTERS: every
*   DataReader counts the samples it takes by the id they are addressed to
*   (PF_RC_COUNT lines), the delivered half of the filtering measurement.
*
* THE TRANSPORT PRIORITY is not a setting: every
*   TRANSPORT_PRIORITY QoS PlasticFog sets is 0 (pf_Config.h,
*   pf_TransportPriority()). WHY: OpenDDS 3.33's RTPS discovery advertises
*   every remote publication at transport priority 0 (RTPS/Sedp.cpp:1039,
*   create_association_data_proto) while its TCP transport keys a link by
*   priority (transport/tcp/TcpTransport.cpp, PriorityKey), so under RTPS
*   discovery with the TCP data transport a priority-63 writer never completes
*   an association (0 of 8 SUBPROB_MODULE and 0 of 1
*   RMP_MODULE associations completed on a 9-service tree; every priority-0
*   writer completed).
*
* PF_TEST_FAULT_PAIR=<child>[:always] (a test hook for A2 only): the walk
*   does not see that child's name until the harness has restarted it (or
*   never, with :always), so the repair path can be driven on a healthy tree.
*/

#include "pf_Clock.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <sys/stat.h>
#include <unistd.h>

#include <dds/DdsDcpsPublicationC.h>
#include <dds/DdsDcpsInfrastructureC.h>
#include <dds/DdsDcpsSubscriptionC.h>
#include <dds/DdsDcpsTopicC.h>
#include <dds/DdsDcpsDomainC.h>
#include <iostream>

#include "pf_Config.h"   // the association gates are keys of pf.hosting.*; the association record is a rule
#include "pf_Error.h"

#include <atomic>
#include <unistd.h>

// ---------------------------------------------------------------- switches --

/** A leaf names its SUBPROB_MODULE reader (USER_DATA) under A1 or A3. */
inline bool pf_ModuleNamingEnabled()
{
    return pf_ModuleMatchWaitSeconds() > 0L || pf_AssocRecord();
}

/** The test hook's child (0 = off); \p always set for the ":always" form. */
inline unsigned long long pf_PairRepairTestChild(bool& always)
{
    static bool alw = false;
    static const unsigned long long child = []() -> unsigned long long
    {
        const char* const raw = std::getenv("PF_TEST_FAULT_PAIR");   // a TEST HOOK: inert unless set
        if (raw == nullptr || *raw == '\0') return 0ULL;
        const std::string text(raw);
        alw = (text.find(":always") != std::string::npos);
        return std::strtoull(raw, nullptr, 10);
    }();
    always = alw;
    return child;
}

// ----------------------------------------------------------------- naming --

/** The id in "recipient=<id>" (the leaf's SUBPROB_MODULE filter text), else 0. */
inline unsigned long long pf_RecipientFromText(const std::string& text)
{
    static const std::string token = "recipient=";
    const std::string::size_type at = text.find(token);
    if (at == std::string::npos) return 0ULL;
    const char* p = text.c_str() + at + token.size();
    while (*p == ' ' || *p == '\'') ++p;
    if (*p < '0' || *p > '9') return 0ULL;
    return std::strtoull(p, nullptr, 10);
}

/** The id in "subprobServiceId=<id>" (a REDUCED_COSTS reader's filter text), else 0. */
inline unsigned long long pf_SubprobFromText(const std::string& text)
{
    static const std::string token = "subprobServiceId=";
    const std::string::size_type at = text.find(token);
    if (at == std::string::npos) return 0ULL;
    const char* p = text.c_str() + at + token.size();
    while (*p == ' ' || *p == '\'') ++p;
    if (*p < '0' || *p > '9') return 0ULL;
    return std::strtoull(p, nullptr, 10);
}

inline std::string pf_OctetsText(const DDS::OctetSeq& value)
{
    std::string text;
    text.reserve(value.length());
    for (CORBA::ULong b = 0; b < value.length(); ++b) text.push_back(static_cast<char>(value[b]));
    return text;
}

/** USER_DATA set to \p text (the DataReader's own filter text) on \p qos. */
inline void pf_SetUserData(DDS::DataReaderQos& qos, const std::string& text)
{
    qos.user_data.value.length(static_cast<CORBA::ULong>(text.size()));
    for (CORBA::ULong i = 0; i < qos.user_data.value.length(); ++i)
    {
        qos.user_data.value[i] = static_cast<CORBA::Octet>(text[i]);
    }
}

/** The participant \p writer is created in (nil when it cannot be read). */
inline DDS::DomainParticipant_var pf_OwnParticipant(DDS::DataWriter_ptr writer)
{
    if (writer == nullptr) return DDS::DomainParticipant::_nil();
    DDS::Publisher_var pub = writer->get_publisher();
    if (CORBA::is_nil(pub.in())) return DDS::DomainParticipant::_nil();
    return pub->get_participant();
}

/** One walk of \p writer's matched subscriptions: the ids their USER_DATA names
 *  (\p recipientNames: "recipient=<id>", else "subprobServiceId=<id>"). */
struct pf_NamedWalk
{
    bool ok = false;
    long handles = -1;
    long unnamed = 0;
    std::set<unsigned long long> named;
};

inline pf_NamedWalk pf_WalkNamed(DDS::DataWriter_ptr writer, bool recipientNames)
{
    pf_NamedWalk out;
    if (writer == nullptr) return out;
    DDS::InstanceHandleSeq handles;
    if (writer->get_matched_subscriptions(handles) != DDS::RETCODE_OK) return out;
    out.ok = true;
    out.handles = static_cast<long>(handles.length());
    DDS::DomainParticipant_var own = pf_OwnParticipant(writer);
    for (CORBA::ULong i = 0; i < handles.length(); ++i)
    {
        // A reader of the writer's OWN participant (a mid's upward face) has no
        // built-in-topic entry under RTPS discovery, so its lookup would wait
        // out DCPSBitLookupDurationMsec (2 s) and fail on every walk: skipped,
        // counted unnamed (it is never a child).
        if (!CORBA::is_nil(own.in()) && own->contains_entity(handles[i])) { out.unnamed++; continue; }
        DDS::SubscriptionBuiltinTopicData data;
        if (writer->get_matched_subscription_data(data, handles[i]) != DDS::RETCODE_OK) continue;
        const std::string text = pf_OctetsText(data.user_data.value);
        const unsigned long long id =
            recipientNames ? pf_RecipientFromText(text) : pf_SubprobFromText(text);
        if (id != 0ULL) out.named.insert(id);
        else out.unnamed++;
    }
    return out;
}

inline std::string pf_IdText(const std::set<unsigned long long>& ids)
{
    std::ostringstream text;
    for (std::set<unsigned long long>::const_iterator it = ids.begin(); it != ids.end(); ++it)
    {
        if (it != ids.begin()) text << ",";
        text << *it;
    }
    return text.str().empty() ? std::string("-") : text.str();
}

// ------------------------------------------------------- A2's restart path --

/**
 * THE REPAIR BEFORE THE SUBMISSION: a restart may be asked ONCE PER CHILD PER SUBMISSION. Once per child per
 * PROCESS (and once per run at the launcher) would leave a submission that comes after a repaired one unable to have a child
 * restarted again. The claims are this submission's; a new module arriving at the master (a new submission, or an
 * update) begins a new one.
 */
struct pf_RestartClaims
{
    std::mutex lock;
    std::set<unsigned long long> claimed;
    unsigned long submission = 0UL;   // the first module to arrive begins submission 1
};
inline pf_RestartClaims& pf_RestartClaimsRef()
{
    static pf_RestartClaims* claims = new pf_RestartClaims();   // never freed: read at teardown
    return *claims;
}
/** A new submission begins: its restart claims are its own. Returns the submission's number in this process. */
inline unsigned long pf_RestartNewSubmission()
{
    pf_RestartClaims& c = pf_RestartClaimsRef();
    const std::lock_guard<std::mutex> guard(c.lock);
    c.claimed.clear();
    return ++c.submission;
}
inline unsigned long pf_RestartSubmission()
{
    pf_RestartClaims& c = pf_RestartClaimsRef();
    const std::lock_guard<std::mutex> guard(c.lock);
    return c.submission;
}
/** True the first time this process claims a restart for \p child IN THIS SUBMISSION. */
inline bool pf_RestartClaim(unsigned long long child)
{
    pf_RestartClaims& c = pf_RestartClaimsRef();
    const std::lock_guard<std::mutex> guard(c.lock);
    return c.claimed.insert(child).second;
}

/** The children whose restart the harness has acknowledged (done.<id>). */
inline bool pf_RestartFile(const char* kind, unsigned long long child)
{
    const std::string& dir = pf_RestartDir();
    if (dir.empty()) return false;
    struct stat st;
    const std::string path = dir + "/" + kind + "." + std::to_string(child);
    return ::stat(path.c_str(), &st) == 0;
}

/** Writes the request atomically (write a temporary name, then rename). */
inline bool pf_WriteRestartRequest(unsigned long long child, unsigned long long master, std::string& why)
{
    const std::string& dir = pf_RestartDir();
    if (dir.empty()) { why = "no_restart_dir"; return false; }
    // Once per submission: an answer left by an EARLIER submission's request for this child is not this request's
    // answer. It is removed before the request is written, so that the launcher grants this one and the wait below reads
    // this one's own done | refused | failed.
    for (const char* kind : {"done", "refused", "failed"})
    {
        const std::string stale = dir + "/" + kind + "." + std::to_string(child);
        (void)::unlink(stale.c_str());
    }
    const std::string tmp = dir + "/.tmp.req." + std::to_string(child) + "." + std::to_string(::getpid());
    const std::string fin = dir + "/req." + std::to_string(child);
    std::FILE* f = std::fopen(tmp.c_str(), "w");
    if (f == nullptr) { why = "open_failed"; return false; }
    std::fprintf(f, "child=%llu master=%llu pid=%d submission=%lu\n", child, master, static_cast<int>(::getpid()), pf_RestartSubmission());
    std::fclose(f);
    if (std::rename(tmp.c_str(), fin.c_str()) != 0) { why = "rename_failed"; return false; }
    why = "requested";
    return true;
}

// --------------------------------------------------- A3's match timelines --

/**
* One watched writer's timeline: a poller (100 ms steps for the first 120 s,
* then 1 s) that records every change of the named matched set, and ends once
* the set has been unchanged for 30 s after its first non-empty reading, or
* after 900 s. Bounded on purpose: a poller that outlived the run would race
* the process's own DDS teardown.
*/
struct pf_TimelineState
{
    std::mutex lock;
    DDS::DataWriter_var writer;
    std::string role;
    unsigned long long owner = 0ULL;
    bool recipientNames = false;
};

inline std::map<std::string, std::shared_ptr<pf_TimelineState>>& pf_Timelines()
{
    static std::map<std::string, std::shared_ptr<pf_TimelineState>>* m =
        new std::map<std::string, std::shared_ptr<pf_TimelineState>>();  // never freed: see above
    return *m;
}

inline std::mutex& pf_TimelinesLock()
{
    static std::mutex* m = new std::mutex();
    return *m;
}

/**
 * THE TEARDOWN. A timeline poller reads its writer's matched subscriptions; once the process has emptied its
 * participant (delete_contained_entities()) that read dereferences the participant's built-in subscriber, which is
 * gone, and OpenDDS asserts (`RcHandle<BitSubscriber>`: the process ends with status 134 after its work is done). So
 * a service STOPS its pollers and waits for each to leave its loop BEFORE it deletes its participant
 * (pf_TimelineStopAll()). The pollers were detached and bounded only by their own quiet period (30 s) -- longer
 * than a short run.
 */
inline std::atomic<bool>& pf_TimelineStopFlag()
{
    static std::atomic<bool>* stop = new std::atomic<bool>(false);
    return *stop;
}
inline std::atomic<int>& pf_TimelineLive()
{
    static std::atomic<int>* live = new std::atomic<int>(0);
    return *live;
}
/** Stops every timeline poller and waits (up to \p boundMs) until none is inside its loop. Returns how many were live. */
inline int pf_TimelineStopAll(long boundMs = 3000L)
{
    const int liveBefore = pf_TimelineLive().load();
    pf_TimelineStopFlag().store(true);
    const pf_RawClock::time_point t0 = pf_RawClock::now();
    long waited = 0L;
    while (pf_TimelineLive().load() > 0 && waited < boundMs)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        waited = static_cast<long>(std::chrono::duration_cast<std::chrono::milliseconds>(pf_RawClock::now() - t0).count());
    }
    {
        std::ostringstream pf_record;
        pf_record.copyfmt(std::cout);
        pf_record << "PF_TEARDOWN event=pollers_stopped live_before=" << liveBefore << " live_after=" << pf_TimelineLive().load()
                  << " waited_ms=" << waited << "\n";
        std::cout << pf_record.str();
    }
    std::cout.flush();
    return liveBefore;
}

/** A2's recreate hands the poller the fresh writer. */
inline void pf_TimelineReplace(const std::string& role, DDS::DataWriter_ptr writer)
{
    if (!pf_AssocRecord()) return;
    std::shared_ptr<pf_TimelineState> st;
    {
        const std::lock_guard<std::mutex> g(pf_TimelinesLock());
        std::map<std::string, std::shared_ptr<pf_TimelineState>>::iterator it = pf_Timelines().find(role);
        if (it == pf_Timelines().end()) return;
        st = it->second;
    }
    const std::lock_guard<std::mutex> g(st->lock);
    st->writer = DDS::DataWriter::_duplicate(writer);
}

inline void pf_TimelineStart(const std::string& role, unsigned long long owner,
                                DDS::DataWriter_ptr writer, bool recipientNames)
{
    if (!pf_AssocRecord() || writer == nullptr) return;
    std::shared_ptr<pf_TimelineState> st = std::make_shared<pf_TimelineState>();
    st->writer = DDS::DataWriter::_duplicate(writer);
    st->role = role;
    st->owner = owner;
    st->recipientNames = recipientNames;
    {
        const std::lock_guard<std::mutex> g(pf_TimelinesLock());
        if (pf_Timelines().count(role) != 0U) return;
        pf_Timelines()[role] = st;
    }
    pf_TimelineLive().fetch_add(1);
    std::thread([st]()
    {
        // The teardown: counted while it may touch DDS, so that pf_TimelineStopAll() can wait for it
        struct pfLive { ~pfLive() { pf_TimelineLive().fetch_sub(1); } } pfLiveGuard;
        const pf_RawClock::time_point t0 = pf_RawClock::now();
        std::set<unsigned long long> last;
        long lastHandles = -2;
        bool seen = false;
        pf_RawClock::time_point lastChange = t0;
        for (;;)
        {
            if (pf_TimelineStopFlag().load()) return;   // the service is tearing down; nothing of DDS is read after this
            const long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                pf_RawClock::now() - t0).count();
            DDS::DataWriter_var w;
            {
                const std::lock_guard<std::mutex> g(st->lock);
                w = DDS::DataWriter::_duplicate(st->writer.in());
            }
            const pf_NamedWalk now = pf_WalkNamed(w.in(), st->recipientNames);
            if (now.ok && (now.named != last || now.handles != lastHandles))
            {
                std::set<unsigned long long> added, removed;
                for (unsigned long long id : now.named) if (last.count(id) == 0U) added.insert(id);
                for (unsigned long long id : last) if (now.named.count(id) == 0U) removed.insert(id);
                PF_LOG_INFO_NATIVE(
                    pf_ErrorCategory::Transport,
                    pf_ErrorCodes::TransportNoMatch,
                    "phase=matchtimeline; gate=the association record; role=" << st->role
                        << "; owner_service_id=" << st->owner
                        << "; since_writer_ms=" << ms
                        << "; handles=" << now.handles
                        << "; unnamed=" << now.unnamed
                        << "; named_total=" << now.named.size()
                        << "; added=" << pf_IdText(added)
                        << "; removed=" << pf_IdText(removed),
                    "This writer's match timeline: its matched subscriptions changed, in their number or in "
                    "the readers they name (handles=, added=, removed=).");
                if (now.named != last) lastChange = pf_RawClock::now();
                last = now.named;
                lastHandles = now.handles;
                if (!last.empty()) seen = true;
            }
            const long long sinceChange = std::chrono::duration_cast<std::chrono::milliseconds>(
                pf_RawClock::now() - lastChange).count();
            if ((seen && sinceChange >= 30000LL) || ms >= 900000LL)
            {
                PF_LOG_INFO_NATIVE(
                    pf_ErrorCategory::Transport,
                    pf_ErrorCodes::TransportNoMatch,
                    "phase=matchtimeline; gate=the association record; role=" << st->role
                        << "; owner_service_id=" << st->owner
                        << "; since_writer_ms=" << ms
                        << "; outcome=poller_ends; named_total=" << last.size()
                        << "; named=" << pf_IdText(last),
                    "This writer's match timeline ends here: the readers it names stood unchanged for 30 s, or 900 s have passed.");
                return;
            }
            // the long step is slept in short ones, so that a teardown is noticed within 100 ms
            for (int pfStep = 0; pfStep < (ms < 120000LL ? 1 : 10) && !pf_TimelineStopFlag().load(); pfStep++)
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }).detach();
}

// ------------------------------------------------ A3's REDUCED_COSTS counters --

/**
* What a REDUCED_COSTS reader DELIVERED to this process, by the id each sample
* is addressed to: \p own are samples whose subprobServiceId is the DataReader's
* own filter id, \p other any other (a content filter working end to end gives
* other = 0 under every transport). One PF_RC_COUNT line on the 1st, 2nd,
* 4th, 8th and every 16th sample. The ADDRESSED half is the masters' own
* phase=publish records.
*/
inline void pf_RcCount(DDS::DataReader_ptr reader, unsigned long long addressed)
{
    struct Count { unsigned long long filterId = 0ULL; unsigned long long taken = 0ULL;
                   unsigned long long own = 0ULL; unsigned long long other = 0ULL; };
    static std::mutex* lock = new std::mutex();
    static std::map<const void*, Count>* counts = new std::map<const void*, Count>();
    Count snapshot;
    {
        const std::lock_guard<std::mutex> g(*lock);
        std::map<const void*, Count>::iterator it = counts->find(reader);
        if (it == counts->end())
        {
            Count fresh;
            DDS::TopicDescription_var td = reader->get_topicdescription();
            DDS::ContentFilteredTopic_var cft = DDS::ContentFilteredTopic::_narrow(td.in());
            if (!CORBA::is_nil(cft.in()))
            {
                CORBA::String_var expr = cft->get_filter_expression();
                fresh.filterId = pf_SubprobFromText(std::string(expr.in()));
            }
            it = counts->insert(std::make_pair(static_cast<const void*>(reader), fresh)).first;
        }
        it->second.taken++;
        if (addressed == it->second.filterId) it->second.own++;
        else it->second.other++;
        snapshot = it->second;
    }
    const unsigned long long n = snapshot.taken;
    if (n == 1ULL || n == 2ULL || n == 4ULL || n == 8ULL || (n % 16ULL) == 0ULL || snapshot.other == 1ULL)
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cout);
            pf_record << "PF_RC_COUNT reader_filter_id=" << snapshot.filterId
                      << " pid=" << ::getpid()
                      << " taken=" << snapshot.taken << " own=" << snapshot.own
                      << " other=" << snapshot.other << " last_addressed=" << addressed << "\n";
            std::cout << pf_record.str();
        }
        std::cout.flush();
    }
}

#endif // PF_ASSOCIATION_H
