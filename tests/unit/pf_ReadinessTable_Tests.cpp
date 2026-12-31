//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_ReadinessTable_Tests -- the readiness barrier's table, keyed exactly by
// the submission token.
//
// THE CONTRACT UNDER TEST. A child's `state.module_adopted` record is noted
// by child service id and kept however early it arrives; it answers a
// campaign when its submission token equals the master's, and a record of
// another submission never does; a module without a token falls back to
// the fallback key (correlation id when both sides have one, else revision);
// the master's adoption drops every entry of another submission and keeps
// an early record of its own; a mid's inner solves share one module and one
// token; the wait returns the children still missing when its window closes,
// returns as soon as the last one is noted from another thread, and leaves
// nothing behind -- a child missed in one campaign is ready in the next the
// moment it reports (the late-record chain). No
// DDS, no service.

#include "tests/unit/pf_TestSleep.h"
#include "pf_Clock.h"
#include "pf_ReadinessTable.h"
#include "pf_ChildRefusalBook.h"
#include "pf_ReplyDeadline.h"

#include <atomic>
#include <chrono>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace
{

int g_Checks = 0;
int g_Failures = 0;

// The children the cases below note. A table notes only a
// member (membership before the note), so each case's table admits them first,
// as the master does with every module's children before any record of theirs.
const std::vector<unsigned long long> kTestChildren = { 1048U, 10038U, 10048U, 10058U };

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

} // namespace

int main()
{
    std::cout << "pf_ReadinessTable_Tests\n";

    // The attribute, and the detail grammar both ways.
    {
        std::vector<std::pair<std::string, std::string>> attributes;
        attributes.emplace_back("pf.problem_revision", "1");
        check(pf_ReadinessTable::submissionOf(attributes).empty(), "attribute: a module without one reads empty");
        attributes.emplace_back("pf.submission", "00ab");
        check(pf_ReadinessTable::submissionOf(attributes) == "00ab", "attribute: pf.submission reads back");

        const std::string leaf = pf_ReadinessTable::formatDetail(6326647611679388812ULL, 1U, "", "s1");
        check(leaf == "module_id=6326647611679388812; revision=1; submission=s1",
              "detail: a leaf's (no correlation id) -- " + leaf);
        std::uint64_t revision = 99U;
        std::string cid = "stale";
        std::string submission = "stale";
        check(pf_ReadinessTable::parseDetail(leaf, revision, cid, submission)
                  && revision == 1U && cid.empty() && submission == "s1",
              "detail: a leaf's reads back revision 1, no correlation id, its submission");
        const std::string mid = pf_ReadinessTable::formatDetail(5443501296176464646ULL, 2U, "cid-2", "s2");
        check(pf_ReadinessTable::parseDetail(mid, revision, cid, submission)
                  && revision == 2U && cid == "cid-2" && submission == "s2",
              "detail: a mid's reads back revision 2, its correlation id and its submission -- " + mid);
        const std::string tokenless = pf_ReadinessTable::formatDetail(7U, 1U, "cid", "");
        check(tokenless == "module_id=7; revision=1; correlation_id=cid"
                  && pf_ReadinessTable::parseDetail(tokenless, revision, cid, submission) && submission.empty(),
              "detail: a tokenless module's record reads back no submission");
        check(!pf_ReadinessTable::parseDetail("module_id=1", revision, cid, submission), "detail: no revision is refused");
    }

    // The key.
    check(pf_ReadinessTable::matches("s1", 1U, "cid", "s1", 1U, "cid"), "key: equal tokens match");
    check(!pf_ReadinessTable::matches("s1", 1U, "cid", "s2", 1U, "cid"),
          "key: two tokens that differ never match, whatever the correlation id and revision");
    check(pf_ReadinessTable::matches("s1", 1U, "", "s1", 1U, "cid"), "key: a leaf's record (no CID) matches by token");
    check(pf_ReadinessTable::matches("", 1U, "cid-a", "", 1U, "cid-a"), "fallback: tokenless, equal correlation ids match");
    check(!pf_ReadinessTable::matches("", 1U, "cid-a", "s1", 1U, "cid-b"),
          "fallback: a tokenless record at another correlation id does not");
    check(pf_ReadinessTable::matches("", 1U, "", "s1", 1U, "cid"), "fallback: a tokenless leaf record matches by revision");
    check(!pf_ReadinessTable::matches("", 1U, "", "", 2U, ""), "fallback: at another revision it does not");
    check(pf_ReadinessTable::matches("", 0U, "", "", 5U, ""), "fallback: revision 0 (no revision stamped) matches any");

    // A record that arrives before the master adopted is not lost; a record
    // of another submission never counts, before or after the adoption.
    {
        pf_ReadinessTable table;
        table.admit(kTestChildren);
        table.note(1048U, "s1", 1U, "cid");      // campaign 1's mid
        table.note(10058U, "s1", 1U, "");        // campaign 1's leaf
        table.note(10058U, "s2", 1U, "");        // campaign 2's leaf, before the master adopts
        check(table.adopt("s2") == 2U, "adopt: the adoption drops campaign 1's two entries");
        check(table.ready(10058U, "s2", 1U, "cid"), "early: campaign 2's early leaf record survives the adoption");
        check(!table.ready(10048U, "s2", 1U, "cid"), "early: a leaf never noted is not ready");
        check(!table.ready(1048U, "s2", 1U, "cid"),
              "adopt: campaign 1's mid record is gone -- the root waits for the mid's campaign 2 record");
        table.note(1048U, "s1", 1U, "cid");      // campaign 1's record, late (a missed window)
        check(!table.ready(1048U, "s2", 1U, "cid"),
              "key: a record with another submission's token never counts (same CID, same revision)");
        table.note(1048U, "s2", 1U, "cid");
        check(table.ready(1048U, "s2", 1U, "cid"), "key: the mid's campaign 2 record answers");
        check(table.adopt("s3") == 3U && !table.ready(1048U, "s3", 1U, "cid") && !table.ready(10058U, "s3", 1U, ""),
              "adopt: the next adoption drops campaign 2's entries and the late one alike");
    }

    // A mid's inner solves share one module and one token: every inner solve
    // after the first finds its children ready at once.
    {
        pf_ReadinessTable table;
        table.admit(kTestChildren);
        const std::vector<unsigned long long> leaves(1, 10038U);
        long long waited = -1;
        table.note(10038U, "s1", 1U, "");
        table.adopt("s1");
        for (int inner = 1; inner <= 3; ++inner)
        {
            check(table.waitFor(leaves, "s1", 1U, "", std::chrono::milliseconds(5000), waited).empty() && waited < 1000,
                  "inner: inner solve " + std::to_string(inner) + " under one module finds the leaf ready at once");
        }
    }

    // The fallback: a tokenless module waits under the fallback key, and its
    // adoption drops the entries of every stamped submission.
    {
        pf_ReadinessTable table;
        table.admit(kTestChildren);
        table.note(1048U, "s1", 1U, "cid");
        table.note(1048U, "", 1U, "cid");
        check(table.adopt("") == 1U, "fallback: a tokenless adoption drops the stamped entry, keeps the tokenless one");
        check(table.ready(1048U, "", 1U, "cid"), "fallback: the tokenless record answers a tokenless campaign by CID");
        check(!table.ready(1048U, "", 1U, "cid-other"), "fallback: and not a campaign under another CID");
    }

    // The wait: at once, by timeout, and woken by another thread.
    {
        pf_ReadinessTable table;
        table.admit(kTestChildren);
        long long waited = -1;
        check(table.waitFor(std::vector<unsigned long long>(), "s1", 1U, "", std::chrono::milliseconds(5000), waited).empty()
              && waited < 1000, "wait: no children -- returns at once");

        table.note(10038U, "s1", 1U, "");
        std::vector<unsigned long long> children;
        children.push_back(10038U);
        check(table.waitFor(children, "s1", 1U, "", std::chrono::milliseconds(5000), waited).empty() && waited < 1000,
              "wait: every child already ready -- returns at once");

        children.push_back(10048U);
        const std::vector<unsigned long long> missing =
            table.waitFor(children, "s1", 1U, "", std::chrono::milliseconds(300), waited);
        check(missing.size() == 1U && missing[0] == 10048U, "wait: the window closes naming the one missing child");
        check(waited >= 300 && waited < 3000, "wait: it waited the window (" + std::to_string(waited) + " ms)");

        std::thread late([&table]()
        {
            pf_TestSleepFor(std::chrono::milliseconds(200));
            table.note(10048U, "s1", 1U, "");
        });
        const std::vector<unsigned long long> none =
            table.waitFor(children, "s1", 1U, "", std::chrono::milliseconds(10000), waited);
        late.join();
        check(none.empty(), "wait: a record noted on another thread completes the wait");
        check(waited >= 150 && waited < 5000,
              "wait: it returned when the record arrived, not at the window (" + std::to_string(waited) + " ms)");

        std::thread other([&table]()
        {
            pf_TestSleepFor(std::chrono::milliseconds(100));
            table.note(10058U, "s0", 1U, "");
        });
        const std::vector<unsigned long long> stillMissing =
            table.waitFor(std::vector<unsigned long long>(1, 10058U), "s1", 1U, "", std::chrono::milliseconds(400), waited);
        other.join();
        check(stillMissing.size() == 1U && waited >= 400,
              "wait: another submission's record wakes the wait and does not end it");
    }

    // THE CHAIN. Campaign 1: the mid sends nothing and the
    // wait closes with it missing. Campaigns 2 and 3 are submissions of the
    // same definition (V10's keys: one correlation id, revision 1, each its
    // own token); the mid adopts each and sends ONE record, in each arrival
    // order. Each wait must find it ready; keyed by arrival order and the
    // late-record rule alone, campaigns 2 and 3 fail in both orders (measured).
    for (int order = 0; order < 2; ++order)
    {
        const char* const name = (order == 0) ? "chain before-adoption" : "chain after-adoption";
        const std::vector<unsigned long long> mid(1, 1048U);
        long long waited = -1;
        pf_ReadinessTable table;
        table.admit(kTestChildren);
        table.adopt("s1");                                             // campaign 1 adopted
        check(table.waitFor(mid, "s1", 1U, "cid", std::chrono::milliseconds(50), waited).size() == 1U,
              std::string(name) + ": campaign 1 closes with the mid missing");
        for (int campaign = 2; campaign <= 3; ++campaign)
        {
            const std::string token = "s" + std::to_string(campaign);
            if (order == 0) table.note(1048U, token, 1U, "cid");       // the record, then the adoption
            table.adopt(token);
            if (order == 1) table.note(1048U, token, 1U, "cid");       // the adoption, then the record
            check(table.waitFor(mid, token, 1U, "cid", std::chrono::milliseconds(50), waited).empty(),
                  std::string(name) + ": campaign " + std::to_string(campaign) + " finds the mid ready");
        }
    }

    // THE RELEASE. A wait parked for campaign s1 returns the
    // moment the parent's terminal abandons s1 -- abandoned, with the child
    // still missing -- instead of at its 30 s window; an abandon of another
    // token does not end it; adopting another submission clears the release.
    {
        pf_ReadinessTable table;
        table.admit(kTestChildren);
        table.adopt("s1");
        long long waited = -1;
        bool abandoned = false;
        std::thread parent([&table]()
        {
            pf_TestSleepFor(std::chrono::milliseconds(50));
            table.abandon("s0");
            pf_TestSleepFor(std::chrono::milliseconds(100));
            table.abandon("s1");
        });
        const std::vector<unsigned long long> missing = table.waitFor(
            std::vector<unsigned long long>(1, 1048U), "s1", 1U, "", std::chrono::milliseconds(30000), waited, abandoned);
        parent.join();
        check(abandoned && missing.size() == 1U && waited >= 140 && waited < 5000,
              "an abandon of s1 releases the wait at once (" + std::to_string(waited) + " ms); s0's did not");
        table.adopt("s2");
        bool again = false;
        table.waitFor(std::vector<unsigned long long>(1, 1048U), "s2", 1U, "", std::chrono::milliseconds(50), waited, again);
        check(!again, "adopting s2 clears the release; s2's wait runs its window");
    }

    // THE WAIT BOUNDED BY A BUDGET BELOW ITS KNOB.
    // A 20 s knob under a 7 s window whose 5 s margin leaves 2 s: the wait
    // closes at the budget, not the knob, and names the missing child.
    {
        pf_ReadinessTable table;
        table.admit(kTestChildren);
        table.adopt("s1");
        const pf_ReplyDeadlineBound budget = pf_BoundReplyDeadline(600, 7, 0, 1);
        const long long windowMs = pf_BoundReadinessWaitMs(20, budget);
        long long waited = -1;
        const std::vector<unsigned long long> missing =
            table.waitFor(std::vector<unsigned long long>(1, 1048U), "s1", 1U, "", std::chrono::milliseconds(windowMs), waited);
        check(windowMs == 2000, "the readiness bound is the 2 s budget, not the 20 s knob");
        check(missing.size() == 1U && missing[0] == 1048U && waited >= 2000 && waited < 5000,
              "the wait closes at the budget (" + std::to_string(waited) + " ms) and names the missing child");
    }

    // THE STOP WAKE. A readiness wait parked for a
    // child that never adopts returns within ONE slice of the service's stop
    // flag -- stopped, the child still missing -- instead of at its 30 s
    // window; a record still wakes a flagged wait at once; a clear flag lets
    // the window run its course.
    {
        pf_ReadinessTable table;
        table.admit(kTestChildren);
        table.adopt("s1");
        std::atomic<int> stop{0};
        long long waited = -1;
        bool abandoned = false;
        bool stopped = false;
        pf_RawClock::time_point setAt;
        std::thread signaller([&stop, &setAt]()
        {
            pf_TestSleepFor(std::chrono::milliseconds(300));
            setAt = pf_RawClock::now();
            stop.store(1);
        });
        const std::vector<unsigned long long> missing = table.waitFor(
            std::vector<unsigned long long>(1, 1048U), "s1", 1U, "", std::chrono::milliseconds(30000), waited,
            abandoned, &stop, stopped);
        const pf_RawClock::time_point endedAt = pf_RawClock::now();
        signaller.join();
        const long long lateMs =
            std::chrono::duration_cast<std::chrono::milliseconds>(endedAt - setAt).count();
        check(stopped && !abandoned && missing.size() == 1U && missing[0] == 1048U,
              "the stopped readiness wait returns stopped, naming the child still missing");
        check(lateMs >= 0 && lateMs <= pfStopSlice().count() + 50,
              "it ends within one slice of the flag (late_ms=" + std::to_string(lateMs) + ")");

        std::atomic<int> clear{0};
        bool stoppedAgain = true;
        std::thread child([&table]()
        {
            pf_TestSleepFor(std::chrono::milliseconds(250));
            table.note(1048U, "s1", 1U, "");
        });
        const std::vector<unsigned long long> none = table.waitFor(
            std::vector<unsigned long long>(1, 1048U), "s1", 1U, "", std::chrono::milliseconds(30000), waited,
            abandoned, &clear, stoppedAgain);
        child.join();
        check(none.empty() && !stoppedAgain && waited >= 240 && waited < 1000,
              "a flagged wait still returns when the record arrives (" + std::to_string(waited) + " ms)");

        pf_ReadinessTable windowOnly;
        windowOnly.admit(kTestChildren);
        windowOnly.adopt("s3");
        bool stoppedWindow = true;
        const std::vector<unsigned long long> late = windowOnly.waitFor(
            std::vector<unsigned long long>(1, 1048U), "s3", 1U, "", std::chrono::milliseconds(450), waited,
            abandoned, &clear, stoppedWindow);
        check(late.size() == 1U && !stoppedWindow && waited >= 450 && waited < 1000,
              "a clear flag lets the window close at its bound (" + std::to_string(waited) + " ms)");
    }

    // THE HEARTBEAT'S MATCH WAIT (pf_StopWait.h's
    // pfPollUntilOrStop(), the loop pf_Heartbeat::run() waits for a
    // matched reader in). With no reader ever matched and a 60 s bound, a stop
    // ends it within one slice; a match already in hand wins; the bound
    // still ends it (here 350 ms) when nothing else does.
    {
        std::atomic<int> stop{0};
        pf_RawClock::time_point setAt;
        std::thread drain([&stop, &setAt]()
        {
            pf_TestSleepFor(std::chrono::milliseconds(300));
            setAt = pf_RawClock::now();
            stop.store(1);
        });
        const pf_StopWaitResult unmatched = pfPollUntilOrStop(
            []() { return false; }, [&stop]() { return pfStopRequested(&stop); }, std::chrono::seconds(60));
        const pf_RawClock::time_point endedAt = pf_RawClock::now();
        drain.join();
        const long long lateMs =
            std::chrono::duration_cast<std::chrono::milliseconds>(endedAt - setAt).count();
        check(unmatched == pf_StopWaitResult::Stopped && lateMs >= 0 && lateMs <= pfStopSlice().count() + 50,
              "the heartbeat's 60 s match wait ends within one slice of the stop (late_ms="
                  + std::to_string(lateMs) + "), not at 60 s");
        check(pfPollUntilOrStop([]() { return true; }, []() { return true; }, std::chrono::seconds(60))
                  == pf_StopWaitResult::Opened,
              "a reader already matched wins -- the heartbeat is published");
        const pf_RawClock::time_point start = pf_RawClock::now();
        const pf_StopWaitResult bounded = pfPollUntilOrStop(
            []() { return false; }, []() { return false; }, std::chrono::milliseconds(350));
        const long long tookMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            pf_RawClock::now() - start).count();
        check(bounded == pf_StopWaitResult::TimedOut && tookMs >= 350 && tookMs < 600,
              "with no match and no stop the bound ends it (" + std::to_string(tookMs) + " ms)");
        check(pfStopSlice().count() <= 250, "the slice is within the 250 ms the invariant allows");
    }

    // A SELECTIVE UPDATE. The mid held module "old" and
    // both children reported under it; the update republished the mid and 401
    // only, so 402 never re-reports. The mid's next inner solve waits under
    // the update's token and must find 402 ready under the token it had.
    {
        std::vector<unsigned long long> children;
        children.push_back(401U);
        children.push_back(402U);
        pf_ReadinessTable selective;
        selective.admit({ 401U, 402U });
        selective.note(401U, "old", 1U, "");
        selective.note(402U, "old", 1U, "");
        // The update's module names what it republished (pf_App --update's
        // pf.update.republished_children, read by republishedOf()).
        std::vector<std::pair<std::string, std::string>> updateModule;
        updateModule.emplace_back(pf_ReadinessTable::submissionAttribute(), "update");
        updateModule.emplace_back(pf_ReadinessTable::republishedAttribute(),
            pf_ReadinessTable::formatIds(std::vector<unsigned long long>(1, 401U)));
        updateModule.emplace_back(pf_ReadinessTable::childrenAttribute(), pf_ReadinessTable::formatIds(children));
        const pf_ReadinessRepublished republished = pf_ReadinessTable::republishedOf(updateModule);
        check(republished.selective && republished.children.size() == 1U && republished.children[0] == 401U
                  && republished.all == children,
              "republishedOf reads the update's republished children (401) of this master's (401, 402)");
        // A record this master heard from a service that is not its child
        // (a sibling master's leaf) is not retained by its adoption.
        selective.note(10058U, "old", 1U, "");
        selective.adopt(pf_ReadinessTable::submissionOf(updateModule), republished);
        check(!selective.ready(401U, "update", 2U, ""),
              "the republished child 401 is NOT ready on its old entry -- it is waited for under the new token");
        selective.note(401U, "update", 2U, "");
        long long waitedSelective = 0;
        const std::vector<unsigned long long> missing = selective.waitFor(
            children, "update", 2U, "", std::chrono::milliseconds(200), waitedSelective);
        std::ostringstream diagnostic;
        diagnostic << "selective_update missing_count=" << missing.size();
        for (const unsigned long long child : missing) diagnostic << " missing_child=" << child;
        check(missing.empty(),
              "after a selective update the unrepublished sibling 402 stays ready under its "
              "retained token, 401 under the new (" + diagnostic.str() + ")");
        check(!selective.ready(10058U, "update", 2U, ""),
              "a service that is not this master's child is not retained");
        // A submission's module carries no such attribute: every entry of
        // another submission goes, the retained one with them.
        std::vector<std::pair<std::string, std::string>> submissionModule;
        submissionModule.emplace_back(pf_ReadinessTable::submissionAttribute(), "next");
        check(!pf_ReadinessTable::republishedOf(submissionModule).selective,
              "a submission's module is not selective");
        selective.adopt("next", pf_ReadinessTable::republishedOf(submissionModule));
        check(!selective.ready(402U, "next", 3U, "") && !selective.ready(401U, "next", 3U, ""),
              "the next submission drops the retained entry with the rest");
        std::vector<std::pair<std::string, std::string>> noneModule;
        noneModule.emplace_back(pf_ReadinessTable::republishedAttribute(),
            pf_ReadinessTable::formatIds(std::vector<unsigned long long>()));
        noneModule.emplace_back(pf_ReadinessTable::childrenAttribute(), pf_ReadinessTable::formatIds(children));
        check(pf_ReadinessTable::republishedOf(noneModule).selective
                  && pf_ReadinessTable::republishedOf(noneModule).children.empty()
                  && pf_ReadinessTable::formatIds(std::vector<unsigned long long>()) == "-"
                  && pf_ReadinessTable::formatIds(children) == "401|402",
              "`-` is a selective update that republished none of this master's children");
    }

    // AN IDLE MASTER IS NOT GROWN BY ITS NEIGHBOURS.
    // 10,000 readiness records from a service that is not this master's
    // child (999), each under a distinct foreign token, as an idle master on
    // a shared domain hears them; then an adoption of a module whose token
    // none of them carries. The retained entries are counted through ready():
    // while idle (before any adoption) and after the adoption. The bound is 0
    // at both points: a non-child is never noted.
    {
        pf_ReadinessTable idle;
        const int floodCount = 10000;
        for (int i = 0; i < floodCount; i++)
        {
            idle.note(999U, "foreign-" + std::to_string(i), 1U, "foreign-cid");
        }
        int retainedIdle = 0;
        for (int i = 0; i < floodCount; i++)
        {
            if (idle.ready(999U, "foreign-" + std::to_string(i), 1U, "foreign-cid")) retainedIdle++;
        }
        idle.adopt("never-seen");
        int retainedAdopted = 0;
        for (int i = 0; i < floodCount; i++)
        {
            if (idle.ready(999U, "foreign-" + std::to_string(i), 1U, "foreign-cid")) retainedAdopted++;
        }
        std::ostringstream idleDiagnostic;
        idleDiagnostic << "idle_readiness distinct_retained=" << retainedIdle;
        std::ostringstream adoptedDiagnostic;
        adoptedDiagnostic << "idle_readiness distinct_retained=" << retainedAdopted;
        check(retainedIdle == 0,
              "10,000 foreign tokens from a non-child, an idle master: none retained ("
                  + idleDiagnostic.str() + ")");
        check(retainedAdopted == 0,
              "... and after adopt(\"never-seen\"): none retained ("
                  + adoptedDiagnostic.str() + ")");
    }

    // The membership itself. A member's record is noted; a
    // stranger's is refused, counted and never answers; admit() is a union
    // (a child of an earlier module stays one); and an adoption leaves no
    // entry of a non-member.
    {
        pf_ReadinessTable table;
        table.admit({ 401U });
        check(table.note(401U, "s1", 1U, "") && table.ready(401U, "s1", 1U, ""),
              "a member's record is noted and answers");
        check(!table.note(999U, "s1", 1U, "") && !table.ready(999U, "s1", 1U, "") && table.refusedForeign() == 1U,
              "a non-member's record is refused, counted (1) and never answers");
        table.admit({ 402U });
        check(table.isMember(401U) && table.isMember(402U) && !table.isMember(999U),
              "admit() is a union -- 401 stays a member after 402 is admitted");
        table.adopt("s1");
        check(table.ready(401U, "s1", 1U, "") && !table.ready(999U, "s1", 1U, ""),
              "the adoption keeps the member's entry and holds none of a non-member");
    }

    // A child's report of a LATER revision than the
    // master holds is what tells a completed root its subtree is updated.
    {
        pf_ReadinessTable table;
        table.admit({ 1048U, 10058U });
        table.note(1048U, "s1", 1U, "cid");
        table.note(10058U, "s1", 1U, "cid");
        table.adopt("s1");
        std::uint64_t reported = 7U;
        check(!table.reportedLaterRevision(1048U, 1U, reported) && reported == 0U,
              "no later revision while every child holds the campaign's");
        table.note(1048U, "update", 2U, "cid");   // the update republished the mid only
        check(table.reportedLaterRevision(1048U, 1U, reported) && reported == 2U
                  && !table.reportedLaterRevision(10058U, 1U, reported),
              "the mid's adoption of revision 2 is a later revision; the leaf's is not");
        table.adopt("s2");
        check(!table.reportedLaterRevision(1048U, 2U, reported),
              "after the resubmission's adoption, nothing is later than the held revision");
    }

    // THE REFUSAL BOOK (pf_ChildRefusalBook.h): a master's own setup flag and
    // its children's setup refusals -- held as they arrive, released by the
    // watch of the campaign they belong to, taken once.
    {
        pf_ChildRefusalBook book;
        pfChildRefusal early;
        early.originServiceId = 1048U;
        early.correlationId = "cid-1";
        early.code = "data.mapping_failed";
        std::string submission = "unset";
        check(!book.hold(early, submission) && submission == "unset",
              "book: a refusal held before any watch is armed is not pending");
        check(book.watch("cid-1", "s1", { 1048U, 10058U }),
              "book: watch() releases the refusal held before it was armed");
        pfChildRefusal taken;
        check(book.take(taken) && taken.originServiceId == 1048U && taken.code == "data.mapping_failed",
              "book: take() answers the pending rejection");
        check(!book.take(taken), "book: take() answers once");
        check(book.watch("cid-1", "s1", { 1048U, 10058U }) && book.take(taken),
              "book: watch() re-arms -- the held refusal is pending again and taken again");
    }
    {
        pf_ChildRefusalBook book;
        pfChildRefusal other;
        other.originServiceId = 1048U;
        other.correlationId = "cid-2";
        std::string submission;
        (void)book.hold(other, submission);
        pfChildRefusal taken;
        check(!book.watch("cid-1", "s1", { 1048U }) && !book.take(taken),
              "book: a refusal held under another correlation is not released by watch()");
        check(!book.hold(other, submission),
              "book: one arriving under another correlation is not pending");
        pfChildRefusal stranger;
        stranger.originServiceId = 999U;
        stranger.correlationId = "cid-1";
        check(!book.hold(stranger, submission),
              "book: one from a service the watch does not name is not pending");
        pfChildRefusal mine;
        mine.originServiceId = 1048U;
        mine.correlationId = "cid-1";
        mine.code = "compile.failed";
        submission.clear();
        check(book.hold(mine, submission) && submission == "s1",
              "book: one arriving under the watched correlation is pending, with the watched token");
        pfChildRefusal later = mine;
        later.code = "data.parse_failed";
        check(!book.hold(later, submission),
              "book: a second while one is pending is held, not pending");
        check(book.take(taken) && taken.code == "compile.failed",
              "book: take() answers the first pending one");
    }
    {
        pf_ChildRefusalBook book;
        pfChildRefusal leaf;
        leaf.originServiceId = 20048U;
        leaf.detail = "message=Subproblem setup failed; then=compile.failed; submission=s1";
        leaf.submission = pfRefusalSubmissionOf(leaf.detail);
        check(leaf.submission == "s1" && pfRefusalSubmissionOf("message=m; submission=-").empty(),
              "book: a leaf's token reads from the end of its detail, '-' as none");
        check(!book.watch("cid-1", "s1", { 20048U }),
              "book: a watch with nothing held releases nothing");
        std::string submission;
        check(book.hold(leaf, submission) && submission == "s1",
              "book: a leaf's uncorrelated refusal belongs by its token");
        pf_ChildRefusalBook other;
        pfChildRefusal foreign = leaf;
        foreign.submission = "s2";
        (void)other.watch("cid-1", "s1", { 20048U });
        check(!other.hold(foreign, submission),
              "book: a leaf's refusal under another token does not");
    }
    {
        pf_ChildRefusalBook book;
        std::string submission;
        for (unsigned long long id = 1U; id <= 17U; ++id)
        {
            pfChildRefusal refusal;
            refusal.originServiceId = id;
            refusal.correlationId = "cid";
            (void)book.hold(refusal, submission);
        }
        pfChildRefusal taken;
        check(!book.watch("cid", "s", { 1U }) && !book.take(taken),
              "book: the 17th held refusal drops the oldest");
        check(book.watch("cid", "s", { 2U }) && book.take(taken) && taken.originServiceId == 2U,
              "book: the 17th held refusal drops ONLY the oldest -- the second-oldest is released by watch()");
        bool everyOne = true;
        for (unsigned long long id = 3U; id <= 17U; ++id)
        {
            if (!book.watch("cid", "s", { id }) || !book.take(taken) || taken.originServiceId != id) everyOne = false;
        }
        check(everyOne, "book: exactly 16 held after the 17th -- the second-oldest to the newest");
    }
    {
        pf_ChildRefusalBook book;
        check(!book.setupPublished(), "book: the setup flag starts clear");
        book.noteSetupPublished(true);
        check(book.setupPublished(), "book: the setup flag set reads back set");
        book.noteSetupPublished(false);
        check(!book.setupPublished(), "book: the setup flag cleared reads back clear");
    }

    std::cout << "\n" << (g_Checks - g_Failures) << "/" << g_Checks << " checks passed\n";
    return g_Failures == 0 ? 0 : 1;
}
