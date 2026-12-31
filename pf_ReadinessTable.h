//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include "pf_Clock.h"
#include "pf_StopWait.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <algorithm>
#include <iostream>
#include <iterator>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

/**
 * What an adopted module says about the update that
 * carried it: `selective` when the module carries the attribute
 * pf.update.republished_children (pf_App --update stamps it on every master it
 * republishes), and then `children` are the service ids of this master's
 * children the same update republished and `all` every child of this master.
 * A submission's module carries no such attribute and republishes every child.
 * The OverallProblem service also stamps it, with the empty
 * list `-`, on every subproblem module it publishes for an update (a
 * distribution that carries a scope), so a leaf's module says that an update
 * carries it too; a submission's leaf module carries none. A resource leaf
 * reads it: a module of another submission at a later revision
 * that carries it is an update's and is adopted on arrival; one that carries
 * none is held to its parent's release.
 */
struct pf_ReadinessRepublished
{
    bool selective = false;
    std::vector<unsigned long long> children;
    std::vector<unsigned long long> all;
};

/**
 * THE READINESS BARRIER'S TABLE.
 *
 * THE RULE. A master does not publish a campaign's first prices (or its first
 * allocation) until every child of the campaign has said it adopted the
 * campaign's module. The child says so with one PF_SERVICE_STATUS record,
 * code `state.module_adopted`, published where it adopts; the master's
 * child-status hook notes it here on the DDS thread; the master's campaign
 * thread waits here, bounded by the readiness window, before its first
 * publication. A child still missing when the window closes is named
 * (`transport.children_not_ready`) by the caller.
 *
 * THE KEY IS THE SUBMISSION. pf_App mints one token per submission (and
 * per update) and pf_ProblemGraph_Builder stamps it on every module it makes
 * as the attribute `pf.submission` (submissionAttribute()), beside
 * pf.problem_revision. A child's record carries the token of the module it
 * adopted; the master waits for the token of its own module. An entry answers
 * the campaign when the two tokens are equal, and on nothing else: two
 * submissions of one definition share their correlation id, their revision
 * and every module id (V10), and never their token.
 *
 * THE FALLBACK. A module no builder stamped carries no token. When either
 * side has none, the key falls back to the correlation ids when
 * both carry one, else the revisions (0 on either side matches any). The
 * caller logs that it waited under the fallback. No producer in this tree
 * publishes a tokenless module to a master's child; the fallback exists so a
 * module from an older builder is still waited for rather than refused.
 *
 * A RECORD THAT ARRIVES EARLY IS NOT LOST. Modules go out deepest-first, so a
 * leaf can adopt and report before its master has adopted its own module.
 * Entries are therefore kept by child service id, independent of the
 * master's block map (which does not know a child before the master adopts).
 * When the master adopts, adopt() drops every entry whose token is not the
 * new module's: an early record carries the new token and stays; a record of
 * any other submission goes, whenever it arrives. A mid runs one inner solve
 * per parent request under ONE module and one token, so every inner solve
 * after the first finds its children ready at once. Nothing is owed and
 * nothing is counted by arrival order (docs/design/readiness_barrier.md s4).
 *
 * THREADS. note() runs on the DDS thread (the child-status hook); waitFor()
 * on the campaign thread; adopt() on the service's own thread. The table is a
 * state object both sides mutate, so it keeps its own mutex and condition
 * variable (the shared-object rule's other case,
 * docs/design/shared_object_rule.md) and is never read through a raw pointer
 * into anything main may retire. The mutex is never held while calling out.
 *
 * A SELECTIVE UPDATE KEEPS THE SIBLINGS. An update
 * republishes some of a master's children and not the rest, and a child the
 * update did not republish never re-reports: it still holds, and still
 * serves, the module it adopted. adopt() with the update's republished set
 * therefore RETAINS every other child's entries under the token they had and
 * counts that child ready under the new token (readiness_barrier.md s4: a
 * module the update does not republish keeps the token it had); a republished
 * child is waited for under the new token. The next adoption
 * without the attribute (a submission) drops the retained entries with the
 * rest.
 *
 * MEMBERSHIP BEFORE THE NOTE. note() keeps an entry
 * only for a member: a service id admit() is given, which the master does
 * with the children of every module it receives, as the module arrives and
 * before it is queued (pf_Utilize_Rmp's arrival observer). A record of any
 * other service -- another constellation's child on a shared domain, a
 * grandchild -- is refused and counted, so a foreign token is never retained,
 * and adopt() leaves no entry of a non-member. Membership only grows: a child
 * of an earlier module stays one. Noting every record would leave an idle
 * master sharing a domain with one entry per foreign token (10,000
 * measured natively).
 *
 * docs/design/readiness_barrier.md is the record.
 */
class pf_ReadinessTable
{
public:
    /** The module attribute that carries the submission token, spelled once. */
    static const char* submissionAttribute() { return "pf.submission"; }

    /** Reads the submission token off a module's attributes; empty when absent. */
    static std::string submissionOf(const std::vector<std::pair<std::string, std::string>>& attributes)
    {
        for (const std::pair<std::string, std::string>& attribute : attributes)
        {
            if (attribute.first == submissionAttribute()) return attribute.second;
        }
        return std::string();
    }

    /** The two attributes pf_App --update stamps on a
     *  republished master, spelled once: the service ids of this master's
     *  children the update republished, and of every child of this master.
     *  Each value is a `|`-separated list, `-` when empty (the graph map
     *  carries digits and `|`, as pf.children.mids does). The
     *  first is also stamped, with `-`, by the OverallProblem service on every
     *  subproblem module it publishes for an update (never the second). */
    static const char* republishedAttribute() { return "pf.update.republished_children"; }
    static const char* childrenAttribute() { return "pf.update.children"; }

    /** One attribute value: \p ids `|`-separated, or `-`. */
    static std::string formatIds(const std::vector<unsigned long long>& ids)
    {
        return joinIds(ids);
    }

    /** Reads republishedAttribute() off a module's attributes. */
    static pf_ReadinessRepublished republishedOf(
        const std::vector<std::pair<std::string, std::string>>& attributes)
    {
        pf_ReadinessRepublished republished;
        for (const std::pair<std::string, std::string>& attribute : attributes)
        {
            if (attribute.first == republishedAttribute())
            {
                republished.selective = true;
                republished.children = splitIds(attribute.second);
            }
            else if (attribute.first == childrenAttribute())
            {
                republished.all = splitIds(attribute.second);
            }
        }
        return republished;
    }

    /** The detail grammar of a `state.module_adopted` record, spelled once. */
    static std::string formatDetail(
        unsigned long long moduleId,
        std::uint64_t revision,
        const std::string& correlationId,
        const std::string& submission)
    {
        std::ostringstream detail;
        detail << "module_id=" << moduleId << "; revision=" << revision;
        if (!correlationId.empty())
        {
            detail << "; correlation_id=" << correlationId;
        }
        if (!submission.empty())
        {
            detail << "; submission=" << submission;
        }
        return detail.str();
    }

    /** Reads formatDetail()'s fields back; false when the revision is absent. */
    static bool parseDetail(
        const std::string& detail,
        std::uint64_t& revision,
        std::string& correlationId,
        std::string& submission)
    {
        revision = 0U;
        correlationId.clear();
        submission.clear();
        const std::string revisionKey = "revision=";
        const std::string::size_type at = detail.find(revisionKey);
        if (at == std::string::npos)
        {
            return false;
        }
        // a revision is digits: a field with none (cut short, or anything else) is no revision -- read as 0 it
        // would match every revision
        const char* const digits = detail.c_str() + at + revisionKey.size();
        if (*digits < '0' || *digits > '9')
        {
            return false;
        }
        revision = std::strtoull(digits, nullptr, 10);
        correlationId = field(detail, "correlation_id=");
        submission = field(detail, "submission=");
        return true;
    }

    /** True when an entry answers the campaign: equal tokens when both
     *  carry one; else the fallback (correlation id, else revision). */
    static bool matches(
        const std::string& entrySubmission,
        std::uint64_t entryRevision,
        const std::string& entryCorrelationId,
        const std::string& submission,
        std::uint64_t revision,
        const std::string& correlationId)
    {
        if (!entrySubmission.empty() && !submission.empty())
        {
            return entrySubmission == submission;
        }
        if (!entryCorrelationId.empty() && !correlationId.empty())
        {
            return entryCorrelationId == correlationId;
        }
        return entryRevision == 0U || revision == 0U || entryRevision == revision;
    }

    /** \p children are this master's children (a union). */
    void admit(const std::vector<unsigned long long>& children)
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_Members.insert(children.begin(), children.end());
    }

    /** True when \p childServiceId is admitted. */
    bool isMember(unsigned long long childServiceId) const
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        return m_Members.count(childServiceId) != 0U;
    }

    /** How many records of a non-member note() refused. */
    std::size_t refusedForeign() const
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        return m_RefusedForeign;
    }

    /** DDS thread: a child reported that it adopted a module. Returns false,
     *  and keeps nothing, when \p childServiceId is not a member. */
    bool note(
        unsigned long long childServiceId,
        const std::string& submission,
        std::uint64_t revision,
        const std::string& correlationId)
    {
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            // Membership before the note.
            if (m_Members.count(childServiceId) == 0U)
            {
                m_RefusedForeign++;
                return false;
            }
            Entry entry;
            entry.submission = submission;
            entry.revision = revision;
            entry.correlationId = correlationId;
            std::vector<Entry>& entries = m_Entries[childServiceId];
            // One entry per distinct key: a module delivered twice is one
            // adoption, and the list stays bounded between adoptions.
            if (std::find(entries.begin(), entries.end(), entry) == entries.end())
            {
                entries.push_back(entry);
            }
        }
        m_Arrived.notify_all();
        return true;
    }

    /**
     * THE RELEASE, on the DDS thread: the parent's terminal
     * abandoned the campaign of \p submission, so a wait for that token
     * returns at once (abandoned) instead of running its window out. An empty
     * token releases nothing. Cleared by adopt() of any other submission.
     */
    void abandon(const std::string& submission)
    {
        if (submission.empty()) return;
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            m_Abandoned = submission;
        }
        m_Arrived.notify_all();
    }

    /** The master adopted a module carrying \p submission: every entry of
     *  any other submission goes, and an early record of this one stays.
     *  Returns how many entries were dropped. */
    std::size_t adopt(const std::string& submission)
    {
        return adopt(submission, pf_ReadinessRepublished());
    }

    /**
     * The master adopted a module carrying \p submission
     * and \p republished. Not selective: adopt() above, and every child
     * holds this submission's module. Selective: the republished children
     * hold this submission's module; every other child of this master still
     * holds the module an earlier adoption published to it, keeps its record
     * of THAT module's token and is counted ready on it (retained, one
     * `PF_READINESS_RETAINED` line each) -- a record of any other token
     * (a late one of an older submission) retains nothing. A child no
     * adoption of this master has published to (a master started after its
     * campaign's submission) is retained on the record it holds. Every other
     * entry of another submission goes.
     */
    std::size_t adopt(const std::string& submission, const pf_ReadinessRepublished& republished)
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (m_Abandoned != submission) m_Abandoned.clear();
        if (republished.selective)
        {
            for (const unsigned long long child : republished.children) m_Holds[child] = submission;
        }
        else
        {
            for (const unsigned long long child : m_Members) m_Holds[child] = submission;
        }
        std::vector<unsigned long long> retained;
        if (republished.selective)
        {
            for (const unsigned long long child : republished.all)
            {
                if (std::find(republished.children.begin(), republished.children.end(), child)
                    != republished.children.end())
                {
                    continue;
                }
                const std::map<unsigned long long, std::vector<Entry>>::const_iterator entries_it =
                    m_Entries.find(child);
                if (entries_it == m_Entries.end()) continue;
                for (const Entry& entry : entries_it->second)
                {
                    if (holdsRecordOf(child, entry))
                    {
                        retained.push_back(child);
                        break;
                    }
                }
            }
        }
        m_Retained = retained;
        for (const unsigned long long child : m_Retained)
        {
            const std::map<unsigned long long, std::string>::const_iterator holds_it = m_Holds.find(child);
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cout);
                pf_record << "PF_READINESS_RETAINED submission=" << submission
                          << " retained_child=" << child
                          << " token=" << (holds_it != m_Holds.end() ? holds_it->second
                                             : (m_Entries[child].empty() ? std::string("-")
                                                                         : m_Entries[child].front().submission))
                          << "\n";
                std::cout << pf_record.str();
            }
        }
        std::size_t dropped = 0U;
        for (std::map<unsigned long long, std::vector<Entry>>::iterator child_it = m_Entries.begin();
             child_it != m_Entries.end();)
        {
            const bool keepAll = std::find(m_Retained.begin(), m_Retained.end(), child_it->first)
                != m_Retained.end();
            // No entry of a non-member outlives an adoption.
            const bool member = m_Members.count(child_it->first) != 0U;
            std::vector<Entry> kept;
            for (const Entry& entry : child_it->second)
            {
                // an early record of this submission stays; so does a retained child's record of the module it
                // holds -- and a record without a token, which the fallback (matches()) judges at the wait
                if (member
                    && (entry.submission == submission || entry.submission.empty()
                        || (keepAll && holdsRecordOf(child_it->first, entry))))
                {
                    kept.push_back(entry);
                }
                else dropped++;
            }
            child_it->second.swap(kept);
            child_it = child_it->second.empty() ? m_Entries.erase(child_it) : std::next(child_it);
        }
        return dropped;
    }

    /**
     * True when \p childServiceId has reported
     * adopting a module of a revision ABOVE \p revision -- an update
     * republished that child after this master's campaign, whether or not it
     * republished this master; \p reportedOut receives the highest such
     * revision (0 when none). A master reads it before it reruns a campaign.
     */
    bool reportedLaterRevision(
        unsigned long long childServiceId,
        std::uint64_t revision,
        std::uint64_t& reportedOut) const
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        reportedOut = 0U;
        const std::map<unsigned long long, std::vector<Entry>>::const_iterator found =
            m_Entries.find(childServiceId);
        if (found == m_Entries.end()) return false;
        for (const Entry& entry : found->second)
        {
            if (entry.revision > revision && entry.revision > reportedOut) reportedOut = entry.revision;
        }
        return reportedOut != 0U;
    }

    /** True when \p childServiceId has an entry that answers the campaign. */
    bool ready(
        unsigned long long childServiceId,
        const std::string& submission,
        std::uint64_t revision,
        const std::string& correlationId) const
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        return readyLocked(childServiceId, submission, revision, correlationId);
    }

    /**
     * The campaign thread's wait. Blocks until every child in \p children is
     * ready or \p window has passed, and returns the children still missing
     * (empty: all ready). \p waitedMs receives the wait's length. An empty
     * list returns at once. The wait leaves nothing behind: a child missing
     * here is waited for afresh by the next campaign, under its own token.
     */
    std::vector<unsigned long long> waitFor(
        const std::vector<unsigned long long>& children,
        const std::string& submission,
        std::uint64_t revision,
        const std::string& correlationId,
        std::chrono::milliseconds window,
        long long& waitedMs)
    {
        bool abandoned = false;
        return waitFor(children, submission, revision, correlationId, window, waitedMs, abandoned);
    }

    /**
     * The same wait, which also returns -- with \p abandoned
     * true and the children still missing -- the moment abandon() names this
     * wait's token.
     */
    std::vector<unsigned long long> waitFor(
        const std::vector<unsigned long long>& children,
        const std::string& submission,
        std::uint64_t revision,
        const std::string& correlationId,
        std::chrono::milliseconds window,
        long long& waitedMs,
        bool& abandoned)
    {
        bool stopped = false;
        return waitFor(children, submission, revision, correlationId, window, waitedMs, abandoned,
                       nullptr, stopped);
    }

    /**
     * The same wait, cut into pfStopSlice() slices with
     * the service's stop flag read between them: the moment it is set the
     * wait returns, with \p stopped true and the children still missing.
     * A null flag is the wait above.
     */
    std::vector<unsigned long long> waitFor(
        const std::vector<unsigned long long>& children,
        const std::string& submission,
        std::uint64_t revision,
        const std::string& correlationId,
        std::chrono::milliseconds window,
        long long& waitedMs,
        bool& abandoned,
        const std::atomic<int>* stopFlag_ptr,
        bool& stopped)
    {
        abandoned = false;
        stopped = false;
        const pf_RawClock::time_point start = pf_RawClock::now();
        const pf_RawClock::time_point deadline = start + window;
        std::vector<unsigned long long> missing;
        {
            std::unique_lock<std::mutex> lock(m_Mutex);
            for (;;)
            {
                missing.clear();
                for (const unsigned long long child : children)
                {
                    if (!readyLocked(child, submission, revision, correlationId)) missing.push_back(child);
                }
                if (missing.empty()) break;
                if (!submission.empty() && m_Abandoned == submission)
                {
                    abandoned = true;
                    break;
                }
                if (pfStopRequested(stopFlag_ptr))
                {
                    stopped = true;
                    break;
                }
                // One slice at a time when a flag is given, so
                // the flag is read at least once per slice; a record still
                // wakes the wait at once.
                const pf_RawClock::time_point sliceEnd = pf_RawClock::now()
                    + std::chrono::duration_cast<pf_RawClock::duration>(pfStopSlice());
                const bool sliced = (stopFlag_ptr != nullptr) && (sliceEnd < deadline);
                if (m_Arrived.wait_until(lock, sliced ? sliceEnd : deadline) == std::cv_status::timeout
                    && !sliced)
                {
                    missing.clear();
                    for (const unsigned long long child : children)
                    {
                        if (!readyLocked(child, submission, revision, correlationId)) missing.push_back(child);
                    }
                    break;
                }
            }
        }
        waitedMs = static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(
            pf_RawClock::now() - start).count());
        return missing;
    }

private:
    struct Entry
    {
        std::string submission;
        std::uint64_t revision = 0U;
        std::string correlationId;

        bool operator==(const Entry& other) const
        {
            return submission == other.submission && revision == other.revision
                && correlationId == other.correlationId;
        }
    };

    static std::string joinIds(const std::vector<unsigned long long>& ids)
    {
        if (ids.empty()) return "-";
        std::ostringstream text;
        for (std::size_t index = 0U; index < ids.size(); ++index)
        {
            if (index != 0U) text << "|";
            text << ids[index];
        }
        return text.str();
    }

    static std::vector<unsigned long long> splitIds(const std::string& text)
    {
        std::vector<unsigned long long> ids;
        std::string::size_type from = 0U;
        while (from <= text.size())
        {
            const std::string::size_type bar = text.find('|', from);
            const std::string token = text.substr(from, bar == std::string::npos ? std::string::npos : bar - from);
            if (!token.empty() && token != "-") ids.push_back(std::strtoull(token.c_str(), nullptr, 10));
            if (bar == std::string::npos) break;
            from = bar + 1U;
        }
        return ids;
    }

    static std::string field(const std::string& detail, const std::string& key)
    {
        const std::string::size_type at = detail.find(key);
        if (at == std::string::npos) return std::string();
        const std::string::size_type from = at + key.size();
        const std::string::size_type end = detail.find(';', from);
        return detail.substr(from, end == std::string::npos ? std::string::npos : end - from);
    }

    bool readyLocked(
        unsigned long long childServiceId,
        const std::string& submission,
        std::uint64_t revision,
        const std::string& correlationId) const
    {
        const std::map<unsigned long long, std::vector<Entry>>::const_iterator found =
            m_Entries.find(childServiceId);
        if (found == m_Entries.end()) return false;
        // A child the adopted update did not republish is
        // ready on the entry it kept, under the token it had.
        if (!found->second.empty()
            && std::find(m_Retained.begin(), m_Retained.end(), childServiceId) != m_Retained.end())
        {
            return true;
        }
        for (const Entry& entry : found->second)
        {
            if (matches(entry.submission, entry.revision, entry.correlationId, submission, revision, correlationId))
            {
                return true;
            }
        }
        return false;
    }

    /** True when \p entry is a record of the module \p child holds: of the token
     *  the adoption that last published to it carried; any record when no
     *  adoption of this master has published to it. Under the lock. */
    bool holdsRecordOf(unsigned long long child, const Entry& entry) const
    {
        const std::map<unsigned long long, std::string>::const_iterator holds_it = m_Holds.find(child);
        return holds_it == m_Holds.end() || entry.submission == holds_it->second;
    }

    mutable std::mutex m_Mutex;
    std::condition_variable m_Arrived;
    std::map<unsigned long long, std::vector<Entry>> m_Entries;
    // The token a parent's terminal abandoned; empty: none.
    std::string m_Abandoned;
    // The token of the module each child holds: the adoption that last
    // published to it (every member at an adoption that is not selective,
    // the republished children at a selective one).
    std::map<unsigned long long, std::string> m_Holds;
    // The children the last adoption retained (a selective
    // update's unrepublished children); empty after any other adoption.
    std::vector<unsigned long long> m_Retained;
    // This master's children, and the records of any other
    // service note() refused.
    std::set<unsigned long long> m_Members;
    std::size_t m_RefusedForeign = 0U;
};
