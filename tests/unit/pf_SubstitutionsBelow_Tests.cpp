//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_SubstitutionsBelow_Tests -- the account a mid gives on its answer of the
// blocks it priced in place of its own children, and the parent's kept
// accounts.
//
// THE CONTRACT UNDER TEST. The option's value round-trips: entries joined by
// `,`, each `<path>:<cause>:<policy>:<mechanism>`, the path decimal ids joined
// by `/`; at most 16 entries and then `+<n>`; a value that does not parse
// keeps nothing. The parent keeps one entry for each path however often it is
// told, only an entry whose path begins with the replying service's id, and
// nothing for a reply that names no campaign; two campaigns are kept apart; a
// mid above a mid lengthens the path by its own id; the clear forgets all (a
// rerun's solve begins with none); the entries kept are bounded, the first
// kept and the rest counted. No DDS, no service.

#include "pf_SubstitutionsBelow.h"

#include <cstddef>
#include <iostream>
#include <string>
#include <vector>

namespace
{

int g_Checks = 0;
int g_Failures = 0;

void check(bool condition, const std::string& what)
{
    g_Checks++;
    if (!condition)
    {
        g_Failures++;
        std::cout << "FAIL  " << what << "\n";
    }
    else
    {
        std::cout << "ok    " << what << "\n";
    }
}

pf_SubstitutionBelow entry(const std::vector<unsigned long long>& path, const std::string& cause)
{
    pf_SubstitutionBelow made;
    made.path = path;
    made.cause = cause;
    made.policy = "substitute";
    made.mechanism = "dip_cbc_fallback";
    return made;
}

bool same(const pf_SubstitutionBelow& a, const pf_SubstitutionBelow& b)
{
    return a.path == b.path && a.cause == b.cause && a.policy == b.policy && a.mechanism == b.mechanism;
}

bool unparsed(const std::string& value)
{
    std::vector<pf_SubstitutionBelow> entries(1U);
    std::size_t leftOut = 7U;
    return !pf_SubstitutionsBelow::decode(value, entries, leftOut) && entries.empty() && leftOut == 0U;
}

} // namespace

int main()
{
    std::cout << "pf_SubstitutionsBelow_Tests\n";

    check(std::string(pf_SubstitutionsBelow::replyOption()) == "SUBSTITUTED", "the option is named SUBSTITUTED");

    // THE VALUE'S ROUND TRIP: V10's account, and two entries with a deeper path.
    {
        const std::vector<pf_SubstitutionBelow> one = { entry({ 1048U, 10048U }, "paused") };
        const std::string value = pf_SubstitutionsBelow::encode(one);
        check(value == "1048/10048:paused:substitute:dip_cbc_fallback", "round trip: V10's value reads " + value);
        std::vector<pf_SubstitutionBelow> back;
        std::size_t leftOut = 9U;
        check(pf_SubstitutionsBelow::decode(value, back, leftOut) && back.size() == 1U && same(back[0], one[0])
                  && leftOut == 0U,
              "round trip: it decodes to the one entry, nothing left out");
        const std::vector<pf_SubstitutionBelow> two = { entry({ 7U, 8U }, "reply_timeout"),
                                                        entry({ 7U, 9U, 10U }, "reported_failure") };
        const std::string value2 = pf_SubstitutionsBelow::encode(two);
        check(value2 == "7/8:reply_timeout:substitute:dip_cbc_fallback,7/9/10:reported_failure:substitute:dip_cbc_fallback",
              "round trip: two entries, one with a path of three ids -- " + value2);
        check(pf_SubstitutionsBelow::decode(value2, back, leftOut) && back.size() == 2U && same(back[0], two[0])
                  && same(back[1], two[1]),
              "round trip: both entries decode, in order");
        check(pf_SubstitutionsBelow::encode(std::vector<pf_SubstitutionBelow>()).empty(),
              "round trip: nothing to say encodes empty (no option)");
    }

    // THE BOUND OF 16 AND ITS +<n>.
    {
        std::vector<pf_SubstitutionBelow> many;
        for (unsigned long long child = 1U; child <= 20U; ++child) many.push_back(entry({ 5U, child }, "paused"));
        const std::string value = pf_SubstitutionsBelow::encode(many);
        std::vector<pf_SubstitutionBelow> back;
        std::size_t leftOut = 0U;
        check(pf_SubstitutionsBelow::decode(value, back, leftOut) && back.size() == 16U && leftOut == 4U
                  && value.substr(value.size() - 3U) == ",+4",
              "bound: 20 entries encode as the first 16 and +4");
        check(pf_SubstitutionsBelow::encode(std::vector<pf_SubstitutionBelow>(), 3U) == "+3",
              "bound: what the accounts below left out is carried on (+3 alone)");
        check(pf_SubstitutionsBelow::encode(many, 2U).substr(pf_SubstitutionsBelow::encode(many, 2U).size() - 3U) == ",+6",
              "bound: the rest and what was left out below add up (+6)");
    }

    // A VALUE THAT DOES NOT PARSE keeps nothing.
    {
        check(unparsed(""), "unparsed: an empty value");
        check(unparsed("1048/10048::substitute:dip_cbc_fallback"), "unparsed: an empty field");
        check(unparsed("1048/x10048:paused:substitute:dip_cbc_fallback"), "unparsed: a path that is not decimal ids");
        check(unparsed("1048//10048:paused:substitute:dip_cbc_fallback"), "unparsed: a path with an empty id");
        check(unparsed("10048:paused:substitute:dip_cbc_fallback"), "unparsed: a path of one id");
        check(unparsed("1048/10048:paused:substitute:dip_cbc_fallback:extra"), "unparsed: a field that holds a separator (:)");
        check(unparsed("1048/10048:pau/sed:substitute:dip_cbc_fallback"), "unparsed: a field that holds a separator (/)");
        check(unparsed("1048/10048:paused:substitute:dip_cbc_fallback,"), "unparsed: an empty item");
        check(unparsed("+2,1048/10048:paused:substitute:dip_cbc_fallback"), "unparsed: +<n> not last");
        check(unparsed("1048/10048:paused:substitute:dip_cbc_fallback,+0"), "unparsed: +0");
        pf_SubstitutionsBelow table;
        const pf_SubstitutionsBelow::NoteResult noted = table.note(1048U, "c1", "1048/10048::substitute:dip_cbc_fallback");
        check(!noted.parsed && noted.kept == 0U && table.entriesFor("c1").empty(),
              "unparsed: note() keeps nothing for it");
    }

    // ONE ENTRY FOR EACH PATH, however often it is told (four inner campaigns, V10).
    {
        pf_SubstitutionsBelow table;
        const std::string value = "1048/10048:paused:substitute:dip_cbc_fallback";
        const pf_SubstitutionsBelow::NoteResult first = table.note(1048U, "c1", value);
        std::size_t keptTotal = first.kept;
        for (int again = 0; again < 3; ++again) keptTotal += table.note(1048U, "c1", value).kept;
        const std::vector<pf_SubstitutionBelow> kept = table.entriesFor("c1");
        check(first.parsed && first.given == 1U && first.kept == 1U && keptTotal == 1U && kept.size() == 1U
                  && kept[0].path.back() == 10048U && kept[0].cause == "paused",
              "one path: told four times, kept once");
    }

    // AN ENTRY WHOSE PATH DOES NOT BEGIN WITH THE REPLYING SERVICE'S ID is not kept.
    {
        pf_SubstitutionsBelow table;
        const pf_SubstitutionsBelow::NoteResult noted =
            table.note(1048U, "c1", "2048/10048:paused:substitute:dip_cbc_fallback,1048/10058:reply_timeout:substitute:dip_cbc_fallback");
        const std::vector<pf_SubstitutionBelow> kept = table.entriesFor("c1");
        check(noted.given == 2U && noted.kept == 1U && kept.size() == 1U && kept[0].path.back() == 10058U,
              "foreign path: of two entries only the one that begins with 1048 is kept");
    }

    // A REPLY THAT NAMES NO CAMPAIGN keeps nothing.
    {
        pf_SubstitutionsBelow table;
        const pf_SubstitutionsBelow::NoteResult noted = table.note(1048U, "", "1048/10048:paused:substitute:dip_cbc_fallback");
        check(noted.parsed && noted.given == 1U && noted.kept == 0U && table.entriesFor("").empty(),
              "no campaign: the account parses and nothing is kept");
    }

    // TWO CAMPAIGNS KEPT APART.
    {
        pf_SubstitutionsBelow table;
        table.note(1048U, "c1", "1048/10048:paused:substitute:dip_cbc_fallback");
        table.note(1048U, "c2", "1048/10038:reply_timeout:substitute:dip_cbc_fallback");
        const std::vector<pf_SubstitutionBelow> one = table.entriesFor("c1");
        const std::vector<pf_SubstitutionBelow> two = table.entriesFor("c2");
        check(one.size() == 1U && one[0].path.back() == 10048U && two.size() == 1U && two[0].path.back() == 10038U
                  && table.entriesFor("c3").empty(),
              "two campaigns: each keeps its own; a third has none");
    }

    // A MID BELOW A MID: the upper mid passes up what it is told, its own id
    // put before the path, beside its own; the root keeps the longer path.
    {
        pf_SubstitutionsBelow upper;   // the upper mid (2000), told by the lower mid (1048)
        upper.note(1048U, "c1", "1048/10048:paused:substitute:dip_cbc_fallback");
        std::vector<pf_SubstitutionBelow> passed = { entry({ 2000U, 3000U }, "reply_timeout") };   // its own
        for (pf_SubstitutionBelow below : upper.entriesFor("c1"))
        {
            below.path.insert(below.path.begin(), 2000U);
            passed.push_back(below);
        }
        const std::string value = pf_SubstitutionsBelow::encode(passed);
        check(value == "2000/3000:reply_timeout:substitute:dip_cbc_fallback,2000/1048/10048:paused:substitute:dip_cbc_fallback",
              "depth: the upper mid's value -- " + value);
        pf_SubstitutionsBelow root;
        root.note(2000U, "c1", value);
        const std::vector<pf_SubstitutionBelow> kept = root.entriesFor("c1");
        check(kept.size() == 2U && kept[1].path.size() == 3U && kept[1].path.front() == 2000U
                  && kept[1].path.back() == 10048U,
              "depth: the root keeps the path 2000/1048/10048 (first id the mid that answered, last the child)");
    }

    // THE CLEAR: a rerun's solve (or the next inner campaign) begins with none.
    {
        pf_SubstitutionsBelow table;
        table.note(1048U, "c1", "1048/10048:paused:substitute:dip_cbc_fallback");
        table.clear();
        check(table.entriesFor("c1").empty(), "clear: nothing kept after it");
        const pf_SubstitutionsBelow::NoteResult again = table.note(1048U, "c1", "1048/10048:paused:substitute:dip_cbc_fallback");
        check(again.kept == 1U && table.entriesFor("c1").size() == 1U, "clear: the same path is kept again after it");
    }

    // THE BOUND ON WHAT IS KEPT: 64 entries a campaign (the first kept, the
    // rest counted), 16 campaigns (a 17th keeps nothing).
    {
        pf_SubstitutionsBelow table;
        for (unsigned long long round = 0U; round < 5U; ++round)
        {
            std::vector<pf_SubstitutionBelow> batch;
            for (unsigned long long child = 1U; child <= 14U; ++child) batch.push_back(entry({ 1048U, round * 100U + child }, "paused"));
            table.note(1048U, "c1", pf_SubstitutionsBelow::encode(batch));
        }
        std::size_t leftOut = 0U;
        const std::vector<pf_SubstitutionBelow> kept = table.entriesFor("c1", &leftOut);
        check(kept.size() == 64U && leftOut == 6U && kept.front().path.back() == 1U,
              "bound: 70 paths -> the first 64 kept, 6 counted");
        for (int campaign = 2; campaign <= 17; ++campaign)
        {
            table.note(1048U, "c" + std::to_string(campaign), "1048/10048:paused:substitute:dip_cbc_fallback");
        }
        check(table.entriesFor("c16").size() == 1U && table.entriesFor("c17").empty(),
              "bound: 16 campaigns kept, a 17th keeps nothing");
    }

    std::cout << "\n" << (g_Checks - g_Failures) << "/" << g_Checks << " checks passed\n";
    return g_Failures == 0 ? 0 : 1;
}
