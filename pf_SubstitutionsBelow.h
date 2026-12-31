//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include <cstddef>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

/**
 * ONE BLOCK A
 * MASTER BELOW THE ROOT PRICED IN PLACE OF ITS OWN CHILD'S SERVICE, as the
 * account on a mid's reply names it: the path of service ids from the mid that
 * answered down to the child it priced in place of (the mid first, the child
 * last; a mid above a mid puts its own id before the path it is told), and
 * the cause, policy and mechanism as that mid's recordSubstitution() recorded
 * them.
 */
struct pf_SubstitutionBelow
{
    std::vector<unsigned long long> path;
    std::string cause;
    std::string policy;
    std::string mechanism;
};

/**
 * WHAT A MID DID FOR ITS CHILD, ON ITS
 * ANSWER. A block below the root
 * reaches the application's exit through the ROOT envelope, the one message
 * the application waits for, and never through the status channel; and the
 * one message a parent waits for from a mid is the mid's answer. So the mid
 * says it there: ONE option of the reply's existing cmd_UTILIZE, beside the
 * campaign's `SUBMISSION` (pf_PriceWatermark::replyOption()), present only
 * where the mid has something to say. No IDL field, no sample type of its own; a
 * reader that does not know the option passes over it (options are read by
 * name).
 *
 * THE VALUE, plain text: entries joined by `,`, each
 * `<path>:<cause>:<policy>:<mechanism>`, the path's ids decimal and joined by
 * `/` (at least two: the mid and its child), the three words of
 * [A-Za-z0-9_.-] only; at most kMaxEntriesPerAnswer entries, then one last item
 * `+<n>` for the n left out (for example
 * `1048/10048:paused:substitute:dip_cbc_fallback`). A value that does not
 * parse keeps nothing.
 *
 * THE KEPT ACCOUNTS. The parent's SUBPROB_SOLUTION listener hands each account
 * to its manager BEFORE it routes the reply (note()), so the campaign thread
 * can never take an answer whose account is not yet kept. They are kept by
 * the campaign token the reply names, one entry for each path however often
 * it is told, and only an entry whose path begins with the replying service's
 * id; a reply that names no campaign keeps nothing. They are part of the
 * solve's failure state: the manager clears them where it clears its own
 * substitutions (resetFailureState()) -- at a root at the head of every solve,
 * a rerun included; at a mid at the head of every inner campaign -- so what a
 * mid passes up is what it is told during the inner campaign that produced
 * its answer. Bounded: kMaxKeptPerCampaign entries for each campaign (the
 * first are kept, the rest counted as left out) and kMaxCampaigns campaigns
 * (an account for a campaign beyond them keeps nothing).
 *
 * THREADS. note() runs on the listener's DDS thread; entriesFor() and clear()
 * on the service thread. ONE mutex of its own, held only around the map: never
 * across a DDS call and never while another mutex is taken.
 * No DDS, no service: tests/unit/pf_SubstitutionsBelow_Tests.cpp holds it.
 */
class pf_SubstitutionsBelow
{
public:
    /** The reply option that carries the account, spelled once. */
    static const char* replyOption() { return "SUBSTITUTED"; }

    static constexpr std::size_t kMaxEntriesPerAnswer = 16U;
    static constexpr std::size_t kMaxKeptPerCampaign = 64U;
    static constexpr std::size_t kMaxCampaigns = 16U;

    /** What one note() did: parsed, the entries given, newly kept, and left out. */
    struct NoteResult
    {
        bool parsed = false;
        std::size_t given = 0U;
        std::size_t kept = 0U;
        std::size_t leftOut = 0U;
    };

    /**
     * The value for \p entries: at most kMaxEntriesPerAnswer, then `+<n>` for
     * the rest plus \p leftOutBefore (what the accounts below already left out).
     * Empty when there is nothing to say.
     */
    static std::string encode(const std::vector<pf_SubstitutionBelow>& entries, std::size_t leftOutBefore = 0U)
    {
        std::string value;
        std::size_t written = 0U;
        for (const pf_SubstitutionBelow& entry : entries)
        {
            if (written == kMaxEntriesPerAnswer) break;
            if (!value.empty()) value += ",";
            for (std::size_t index = 0U; index < entry.path.size(); ++index)
            {
                if (index != 0U) value += "/";
                value += std::to_string(entry.path[index]);
            }
            value += ":" + entry.cause + ":" + entry.policy + ":" + entry.mechanism;
            ++written;
        }
        const std::size_t leftOut = (entries.size() - written) + leftOutBefore;
        if (leftOut != 0U)
        {
            if (!value.empty()) value += ",";
            value += "+" + std::to_string(leftOut);
        }
        return value;
    }

    /** Parses \p value; false (and nothing in the outputs) when it does not parse. */
    static bool decode(const std::string& value, std::vector<pf_SubstitutionBelow>& entriesOut, std::size_t& leftOutOut)
    {
        entriesOut.clear();
        leftOutOut = 0U;
        if (value.empty()) return false;
        std::vector<pf_SubstitutionBelow> entries;
        std::size_t leftOut = 0U;
        const std::vector<std::string> items = split(value, ',');
        for (std::size_t index = 0U; index < items.size(); ++index)
        {
            const std::string& item = items[index];
            if (!item.empty() && item[0] == '+')
            {
                // The count of the rest: the last item only, a decimal above 0.
                if (index + 1U != items.size() || !decimal(item.substr(1U), leftOut) || leftOut == 0U) return false;
                continue;
            }
            const std::vector<std::string> fields = split(item, ':');
            if (fields.size() != 4U) return false;
            pf_SubstitutionBelow entry;
            for (const std::string& id : split(fields[0], '/'))
            {
                unsigned long long parsed = 0ULL;
                if (!decimal(id, parsed)) return false;
                entry.path.push_back(parsed);
            }
            if (entry.path.size() < 2U) return false;
            if (!word(fields[1]) || !word(fields[2]) || !word(fields[3])) return false;
            entry.cause = fields[1];
            entry.policy = fields[2];
            entry.mechanism = fields[3];
            entries.push_back(entry);
        }
        if (entries.empty() && leftOut == 0U) return false;
        entriesOut.swap(entries);
        leftOutOut = leftOut;
        return true;
    }

    /**
     * Keeps what \p value says, told by \p replyingService for \p campaign:
     * each entry whose path begins with \p replyingService, once for each path.
     */
    NoteResult note(unsigned long long replyingService, const std::string& campaign, const std::string& value)
    {
        NoteResult result;
        std::vector<pf_SubstitutionBelow> entries;
        std::size_t leftOut = 0U;
        if (!decode(value, entries, leftOut)) return result;
        result.parsed = true;
        result.given = entries.size();
        result.leftOut = leftOut;
        if (campaign.empty()) return result;

        std::lock_guard<std::mutex> lock(m_Mutex);
        std::map<std::string, Campaign>::iterator found = m_Kept.find(campaign);
        if (found == m_Kept.end())
        {
            if (m_Kept.size() >= kMaxCampaigns) return result;
            found = m_Kept.emplace(campaign, Campaign()).first;
        }
        Campaign& kept = found->second;
        kept.leftOut += leftOut;
        for (const pf_SubstitutionBelow& entry : entries)
        {
            if (entry.path.front() != replyingService) continue;
            if (kept.paths.count(entry.path) != 0U) continue;
            if (kept.entries.size() >= kMaxKeptPerCampaign)
            {
                ++kept.leftOut;
                continue;
            }
            kept.paths.insert(entry.path);
            kept.entries.push_back(entry);
            ++result.kept;
        }
        return result;
    }

    /** The entries kept for \p campaign, in the order kept; \p leftOutOut what they left out. */
    std::vector<pf_SubstitutionBelow> entriesFor(const std::string& campaign, std::size_t* leftOutOut = nullptr) const
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        const std::map<std::string, Campaign>::const_iterator found = m_Kept.find(campaign);
        if (leftOutOut != nullptr) *leftOutOut = (found == m_Kept.end()) ? 0U : found->second.leftOut;
        return (found == m_Kept.end()) ? std::vector<pf_SubstitutionBelow>() : found->second.entries;
    }

    /** Forgets every account: the solve's failure state is reset. */
    void clear()
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_Kept.clear();
    }

private:
    struct Campaign
    {
        std::vector<pf_SubstitutionBelow> entries;
        std::set<std::vector<unsigned long long>> paths;
        std::size_t leftOut = 0U;
    };

    static std::vector<std::string> split(const std::string& text, char separator)
    {
        std::vector<std::string> parts;
        std::string::size_type begin = 0U;
        for (;;)
        {
            const std::string::size_type end = text.find(separator, begin);
            parts.push_back(text.substr(begin, end == std::string::npos ? std::string::npos : end - begin));
            if (end == std::string::npos) return parts;
            begin = end + 1U;
        }
    }

    static bool decimal(const std::string& text, unsigned long long& out)
    {
        if (text.empty() || text.size() > 19U) return false;
        unsigned long long value = 0ULL;
        for (const char c : text)
        {
            if (c < '0' || c > '9') return false;
            value = value * 10ULL + static_cast<unsigned long long>(c - '0');
        }
        out = value;
        return true;
    }

    static bool decimal(const std::string& text, std::size_t& out)
    {
        unsigned long long value = 0ULL;
        if (!decimal(text, value)) return false;
        out = static_cast<std::size_t>(value);
        return true;
    }

    static bool word(const std::string& text)
    {
        if (text.empty()) return false;
        for (const char c : text)
        {
            const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
            if (!letter && c != '_' && c != '.' && c != '-') return false;
        }
        return true;
    }

    mutable std::mutex m_Mutex;
    std::map<std::string, Campaign> m_Kept;
};
