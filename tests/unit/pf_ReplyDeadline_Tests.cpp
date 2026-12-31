//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_ReplyDeadline_Tests -- a master's wait for a child.
//
// THE CONTRACT UNDER TEST (pf_ReplyDeadline.h). A master's wait for a child
// takes min(the environment deadline, the remaining results window less a
// margin), floored at 1 s, where the margin is the larger of 5 s and a tenth
// of the window; a master that knows no window keeps the environment deadline
// alone. The window reaches a master as the module attribute
// pf.results.waitSeconds, and anything but a positive whole number there
// reads as no window.

#include "pf_ReplyDeadline.h"

#include <iostream>
#include <string>
#include <utility>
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

void bounds(long environment, long window, long long elapsedMs,
            long wantBound, long wantMargin, bool wantKnown, const std::string& what)
{
    const pf_ReplyDeadlineBound bound = pf_BoundReplyDeadline(environment, window, elapsedMs);
    check(bound.boundSeconds == wantBound, what + ": bound_seconds=" + std::to_string(bound.boundSeconds)
          + " (want " + std::to_string(wantBound) + ")");
    check(bound.marginSeconds == wantMargin, what + ": margin_seconds=" + std::to_string(bound.marginSeconds)
          + " (want " + std::to_string(wantMargin) + ")");
    check(bound.windowKnown == wantKnown, what + ": window " + (wantKnown ? "known" : "unknown"));
}

std::vector<std::pair<std::string, std::string>> attributes(const std::string& value)
{
    return {{"pf.problem_revision", "1"}, {"pf.results.waitSeconds", value}, {"pf.submission", "00ab"}};
}

} // namespace

int main()
{
    std::cout << "pf_ReplyDeadline_Tests\n";

    // Regime 1: no window. The environment deadline alone, whatever the clock.
    bounds(600, -1, 0, 600, 0, false, "window unknown (-1), clock 0");
    bounds(600, -1, 10000000, 600, 0, false, "window unknown (-1), clock far along");
    bounds(10, 0, 5000, 10, 0, false, "window 0 (an application that does not wait) reads as unknown");

    // Regime 2: the environment is shorter than what the window leaves.
    bounds(10, 300, 0, 10, 30, true, "environment 10 s under a 300 s window: the environment wins");
    bounds(10, 300, 200000, 10, 30, true, "environment 10 s, 200 s in: 70 s left, the environment still wins");

    // Regime 3: the remaining window is shorter (600 s against 300 s).
    bounds(600, 300, 0, 270, 30, true, "environment 600 s, window 300 s, clock 0: 300 - 30");
    bounds(600, 300, 5400, 264, 30, true, "the same, 5.4 s in: 264 (whole seconds, rounded down)");
    bounds(600, 300, 269999, 1, 30, true, "0.999 s left: the 1 s floor");

    // The margin: the larger of 5 s and a tenth of the window.
    bounds(600, 30, 0, 25, 5, true, "window 30 s: the margin is 5 s (a tenth is 3)");
    bounds(600, 50, 0, 45, 5, true, "window 50 s: a tenth is exactly 5");
    bounds(600, 1200, 0, 600, 120, true, "window 1200 s: margin 120 s, and the environment's 600 still wins");
    bounds(600, 1200, 600000, 480, 120, true, "window 1200 s, 600 s in: 1080 - 600 = 480 under the environment");

    // The floor: a window shorter than its margin, and a clock past the window.
    bounds(600, 3, 0, 1, 5, true, "window 3 s, shorter than the 5 s margin: the 1 s floor");
    bounds(600, 300, 301000, 1, 30, true, "a clock past the window: the 1 s floor, never zero");
    bounds(600, 300, -500, 270, 30, true, "a negative elapsed time reads as 0");

    // Never more than the environment, in every regime above (spot-checked).
    {
        bool never = true;
        for (long window : {-1L, 0L, 3L, 30L, 300L, 3000L, 86400L})
        {
            for (long long elapsed : {0LL, 1000LL, 290000LL, 5000000LL})
            {
                const pf_ReplyDeadlineBound bound = pf_BoundReplyDeadline(20, window, elapsed);
                if (bound.boundSeconds > 20 || bound.boundSeconds < 1) never = false;
            }
        }
        check(never, "the bound never exceeds the environment deadline and never drops below 1 s");
    }

    // The margin grows one step per level.
    check(pf_MarginStepsOf({{"pf.node_level", "0"}}) == 1, "a root (level 0) keeps one margin");
    check(pf_MarginStepsOf({{"pf.node_level", "1"}}) == 2, "a mid (level 1) keeps two margins");
    check(pf_MarginStepsOf({{"pf.node_level", "2"}}) == 3, "a level-2 master keeps three margins");
    check(pf_MarginStepsOf({{"pf.submission", "00ab"}}) == 1, "a module without a level reads as a root");
    check(pf_MarginStepsOf({{"pf.node_level", "x1"}}) == 1, "an unreadable level reads as a root");
    bounds(600, 300, 0, 270, 30, true, "margin steps default to 1");
    {
        const pf_ReplyDeadlineBound mid = pf_BoundReplyDeadline(600, 300, 0, 2);
        check(mid.marginSeconds == 60 && mid.boundSeconds == 240,
              "a mid's bound at adoption is 300 - 2 x 30 = 240 (margin 60)");
        const pf_ReplyDeadlineBound small = pf_BoundReplyDeadline(600, 15, 0, 2);
        check(small.marginSeconds == 10 && small.boundSeconds == 5,
              "a 15 s window at a mid: margin 2 x 5 = 10, bound 5");
    }

    // THE WAIT AT DEPTH ENDS FIRST. Absolute end times of
    // a root's wait for the mid and the mid's wait for its leaf, both started
    // at the same instant t, with the mid's clock started delta ms from the
    // root's -- earlier (negative), with it, or after it by the few
    // milliseconds adoption measured on pf003m. The mid's wait must end at
    // least one root margin before the root's.
    {
        bool ordered = true;
        std::string worst;
        for (long long deltaMs : {-2000LL, -5LL, 0LL, 2LL, 5LL, 900LL})
        {
            for (long long tMs : {1000LL, 60000LL, 200000LL, 230000LL})
            {
                const pf_ReplyDeadlineBound root = pf_BoundReplyDeadline(600, 300, tMs, 1);
                const pf_ReplyDeadlineBound mid = pf_BoundReplyDeadline(600, 300, tMs - deltaMs, 2);
                if (root.exhausted || mid.exhausted) continue;
                const long long rootEnd = tMs + root.boundSeconds * 1000LL;
                const long long midEnd = tMs + mid.boundSeconds * 1000LL;
                if (midEnd > rootEnd - root.marginSeconds * 1000LL + 1000LL)
                {
                    ordered = false;
                    worst = "delta_ms=" + std::to_string(deltaMs) + " t_ms=" + std::to_string(tMs);
                }
            }
        }
        check(ordered, "a mid's wait ends a root margin (to the whole second) before the root's wait for it" + (worst.empty() ? std::string() : " -- " + worst));
    }

    // AN EXHAUSTED WINDOW IS A TERMINAL, NEVER A 1 s WAIT.
    {
        const pf_ReplyDeadlineBound last = pf_BoundReplyDeadline(600, 300, 268999, 1);
        check(!last.exhausted && last.boundSeconds == 1 && last.remainingMs == 1001,
              "1.001 s left is one whole second -- not exhausted");
        const pf_ReplyDeadlineBound spent = pf_BoundReplyDeadline(600, 300, 269999, 1);
        check(spent.exhausted && spent.remainingMs == 1,
              "0.001 s left is exhausted (the caller ends the campaign)");
        check(spent.boundSeconds == 1,
              "the legacy 1 s floor is kept for callers that do not honour the terminal (the rider)");
        const pf_ReplyDeadlineBound past = pf_BoundReplyDeadline(600, 15, 20002, 1);
        check(past.exhausted && past.remainingMs == 0,
              "a clock (window 15 s, 20.002 s in) is exhausted with 0 ms left, never bound 1");
        const pf_ReplyDeadlineBound none = pf_BoundReplyDeadline(10, -1, 99999999, 1);
        check(!none.exhausted && none.remainingMs == -1 && none.boundSeconds == 10,
              "no window, never exhausted -- the knob alone");
    }

    // The readiness wait takes min(knob, remaining).
    {
        const pf_ReplyDeadlineBound r2 = pf_BoundReplyDeadline(600, 15, 3, 1);
        check(pf_BoundReadinessWaitMs(20, r2) == 9997,
              "the line (window 15, knob 20): the readiness wait is 15 - 5 - 0.003 = 9.997 s");
        check(pf_BoundReadinessWaitMs(5, r2) == 5000,
              "C2's line (knob 5 under the same window): the knob, 5 s, unchanged");
        check(pf_BoundReadinessWaitMs(60, pf_BoundReplyDeadline(600, 300, 0, 1)) == 60000,
              "the 60 s default under a 300 s window: 60 s, unchanged");
        check(pf_BoundReadinessWaitMs(60, pf_BoundReplyDeadline(600, -1, 0, 1)) == 60000,
              "no window: the knob");
        check(pf_BoundReadinessWaitMs(60, pf_BoundReplyDeadline(600, 15, 20000, 1)) == 0,
              "a spent window: 0 ms, never negative");
    }

    // A PAUSE STOPS THE CLOCK. The campaign clock is
    // driven with synthetic time points: adopted at t0, paused at the round
    // boundary 10 s in, held 280 s (longer than
    // window - margin = 270 s), resumed, and asked for its budget 10 s later.
    {
        using tp = pf_CampaignClock::clock::time_point;
        const tp t0 = pf_CampaignClock::clock::now();
        const auto at = [t0](long long ms) { return t0 + std::chrono::milliseconds(ms); };

        pf_CampaignClock clock;
        check(!clock.started && clock.elapsedMsAt(t0) == 0, "a clock never started reads 0 elapsed");
        clock.startAt(t0);
        clock.pauseAt(at(10000));
        check(clock.elapsedMsAt(at(150000)) == 10000 && clock.pausedMsAt(at(150000)) == 140000,
              "during the hold the clock stands at 10 s and the open pause counts 140 s");
        check(clock.resumeAt(at(290000)) == 280000, "resume reports the 280 s hold");
        check(clock.elapsedMsAt(at(300000)) == 20000, "300 s after adoption, a 280 s pause leaves 20 s elapsed");

        const pf_ReplyDeadlineBound after = pf_BoundReplyDeadline(600, 300, clock.elapsedMsAt(at(300000)), 1);
        check(!after.exhausted && after.boundSeconds == 250,
              "the waits after the resume take 270 - 20 = 250 s, the budget the campaign had when it paused");
        const pf_ReplyDeadlineBound before = pf_BoundReplyDeadline(600, 300, 300000, 1);
        check(before.exhausted,
              "the pause counted: 300 s elapsed is an exhausted window");

        check(clock.resumeAt(at(310000)) == 0, "a resume with no open pause changes nothing");
        clock.pauseAt(at(320000));
        clock.pauseAt(at(330000));
        check(clock.resumeAt(at(340000)) == 20000, "a second pause while paused does not restart the hold");
        clock.startAt(at(400000));
        check(clock.pausedMs == 0 && !clock.paused && clock.elapsedMsAt(at(401000)) == 1000,
              "a new adoption restarts the clock and forgets the pauses");
    }

    // THE RIDER READS ITS WAIT PER ATTEMPT. A 60 s
    // window at a root (margin 6 s), a document asking deadlineSeconds 200 and
    // retries 2 (three attempts), the environment ceiling 600: the rider
    // ceiling is 200. Each attempt takes min(200, the budget as it stands when
    // the attempt begins); a budget under one whole second begins none.
    {
        const long ceiling = 200;   // min(deadlineSeconds 200, PF_SUBPROB_REPLY_TIMEOUT_SECONDS 600)
        long long elapsedMs = 6000; // the rider round begins 6 s into the campaign
        const long attempt0 = pf_RiderAttemptSeconds(ceiling, pf_BoundReplyDeadline(600, 60, elapsedMs, 1));
        check(attempt0 == 48, "attempt 0 gets 60 - 6 - 6 = 48 s, not the 200 s ceiling ("
              + std::to_string(attempt0) + ")");
        elapsedMs += attempt0 * 1000LL;   // attempt 0 runs its wait out
        const long attempt1 = pf_RiderAttemptSeconds(ceiling, pf_BoundReplyDeadline(600, 60, elapsedMs, 1));
        check(attempt1 == 0, "attempt 1 would begin with nothing left: no attempt ("
              + std::to_string(attempt1) + ")");
        check(elapsedMs <= 54000, "the configured outcome fires at 54 s, before the 60 s window ("
              + std::to_string(elapsedMs) + " ms)");
        check(elapsedMs + static_cast<long long>(attempt0) * 1000LL * 2LL > 60000,
              "the one wait reused by three attempts is 144 s, past the window");

        // R1's measured line: the rider began 45 ms in; attempt 0 took the
        // 53 s bound; 0.955 s is left, so attempt 1 begins nothing.
        const long r1First = pf_RiderAttemptSeconds(ceiling, pf_BoundReplyDeadline(600, 60, 45, 1));
        const long r1Second = pf_RiderAttemptSeconds(ceiling, pf_BoundReplyDeadline(600, 60, 45 + 53000, 1));
        check(r1First == 53 && r1Second == 0, "R1's line -- 53 s, then no attempt");

        // A window the retries fit inside: every attempt takes the full ceiling.
        const long small = 5;   // pfe006-rider-fail's deadlineSeconds 5.0
        long long t = 1000;
        bool allFull = true;
        for (int attempt = 0; attempt < 3; ++attempt)
        {
            const long w = pf_RiderAttemptSeconds(small, pf_BoundReplyDeadline(600, 300, t, 1));
            allFull = allFull && (w == small);
            t += w * 1000LL;
        }
        check(allFull, "under a 300 s window the three 5 s attempts keep their 5 s (retries count attempts)");

        // A partial last attempt: the remainder, in whole seconds.
        check(pf_RiderAttemptSeconds(200, pf_BoundReplyDeadline(600, 60, 50500, 1)) == 3,
              "3.5 s left gives a 3 s attempt (whole seconds, rounded down)");
        check(pf_RiderAttemptSeconds(200, pf_BoundReplyDeadline(600, 60, 53001, 1)) == 0,
              "0.999 s left begins no attempt (the floor retired)");
        check(pf_RiderAttemptSeconds(7, pf_BoundReplyDeadline(600, -1, 99999999, 1)) == 7,
              "no window -- the ceiling alone");
    }

    // THE CLOCK ORIGIN IS THE MODULE'S ARRIVAL. A campaign
    // whose module is noted at t and adopted 52 s later, when the campaign
    // before it ended, starts its clock at t: under a 60 s window a root
    // (margin 6 s) has 2 s left, a mid (two margins, 12 s) none -- it ends at
    // once by the exhausted window instead of taking a fresh 54 s.
    {
        using tp = pf_CampaignClock::clock::time_point;
        const tp noted = pf_CampaignClock::clock::now();
        const tp adopted = noted + std::chrono::milliseconds(52000);

        pf_CampaignClock atArrival;
        atArrival.startAt(noted);
        const long long elapsed = atArrival.elapsedMsAt(adopted);
        check(elapsed == 52000, "the clock started at arrival reads 52 s at adoption");
        const pf_ReplyDeadlineBound root = pf_BoundReplyDeadline(600, 60, elapsed, 1);
        check(!root.exhausted && root.boundSeconds == 2 && root.remainingMs == 2000,
              "a root keeps the 2 s it has left, not a fresh 54 s");
        const pf_ReplyDeadlineBound mid = pf_BoundReplyDeadline(600, 60, elapsed, 2);
        check(mid.exhausted && mid.remainingMs == 0,
              "a mid (two margins) queued 52 s is exhausted at once");
        const pf_ReplyDeadlineBound late = pf_BoundReplyDeadline(600, 60, atArrival.elapsedMsAt(adopted + std::chrono::milliseconds(1500)), 1);
        check(late.exhausted,
              "a root queued 53.5 s is exhausted at its first wait");

        pf_CampaignClock atAdoption;   // the adoption as origin, the comparison
        atAdoption.startAt(adopted);
        check(pf_BoundReplyDeadline(600, 60, atAdoption.elapsedMsAt(adopted), 1).boundSeconds == 54,
              "the clock started at adoption hands the queued campaign a fresh 54 s");
    }

    // THE DECLARED LIMIT REPLACES THE KNOB, AND THE BUDGET
    // STILL BOUNDS IT. The attribute names are the builder's and the
    // readers' one spelling.
    {
        check(pf_ReplyLimitAttribute(20048ULL) == "pf.limits.20048.replyTimeoutSeconds",
              "the reply limit's attribute is pf.limits.<child service id>.replyTimeoutSeconds");
        check(std::string(pf_ReadinessLimitAttribute()) == "pf.limits.readinessSeconds",
              "the readiness limit's attribute is pf.limits.readinessSeconds");
        check(std::string(pf_InnerBoundLimitAttribute()) == "pf.limits.innerIterationBound",
              "the inner bound's attribute is pf.limits.innerIterationBound");
        check(std::string(pf_PricingCeilingAttribute()) == "pf.limits.pricingCallCeiling",
              "the pricing-call ceiling's attribute is pf.limits.pricingCallCeiling");
        check(std::string(pf_PricingCeilingSourceAttribute()) == "pf.limits.pricingCallCeilingSource",
              "its source word travels as pf.limits.pricingCallCeilingSource");

        const std::vector<std::pair<std::string, std::string>> declared = {
            {"pf.limits.20048.replyTimeoutSeconds", "3"}, {"pf.limits.20048.replyTimeoutSource", "binding"},
            {"pf.limits.20038.replyTimeoutSeconds", "900"}, {"pf.limits.20038.replyTimeoutSource", "model"},
            {"pf.limits.readinessSeconds", "5"}, {"pf.limits.readinessSource", "instance"}};
        const pf_WaitLimit a = pf_ComposeWaitLimit(
            declared, pf_ReplyLimitAttribute(20048ULL), pf_ReplyLimitSourceAttribute(20048ULL), 600);
        check(a.declared && a.seconds == 3 && a.source == "binding",
              "a declared 3 s replaces the 600 s knob, source binding");
        const pf_WaitLimit none = pf_ComposeWaitLimit(
            declared, pf_ReplyLimitAttribute(10058ULL), pf_ReplyLimitSourceAttribute(10058ULL), 600);
        check(!none.declared && none.seconds == 600 && none.source == "environment",
              "a child the module declares nothing for takes the knob, source environment");
        const pf_WaitLimit ready = pf_ComposeWaitLimit(
            declared, pf_ReadinessLimitAttribute(), pf_ReadinessLimitSourceAttribute(), 60);
        check(ready.declared && ready.seconds == 5 && ready.source == "instance",
              "the readiness limit 5 s replaces the 60 s knob, source instance");
        check(pf_CarriesReplyLimits(declared), "a module with a pf.limits.<id>.replyTimeoutSeconds carries reply limits");
        check(!pf_CarriesReplyLimits({{"pf.limits.readinessSeconds", "5"}, {"pf.results.waitSeconds", "60"}}),
              "a readiness limit alone is not a reply limit");
        check(!pf_CarriesReplyLimits({}), "a module declaring nothing carries no reply limit");
        check(pf_LimitAttributeOf({{"pf.limits.readinessSeconds", "0"}}, pf_ReadinessLimitAttribute()) == -1
                  && pf_LimitAttributeOf({{"pf.limits.readinessSeconds", "5s"}}, pf_ReadinessLimitAttribute()) == -1,
              "a value that is not a positive whole number reads as undeclared");

        // The composition: min(limit, remaining - margin), the budget unchanged.
        check(pf_BoundReplyDeadline(a.seconds, 120, 0, 1).boundSeconds == 3,
              "a 3 s limit inside a 120 s window waits 3 s");
        const pf_WaitLimit longer = pf_ComposeWaitLimit(
            declared, pf_ReplyLimitAttribute(20038ULL), pf_ReplyLimitSourceAttribute(20038ULL), 600);
        check(longer.seconds == 900 && pf_BoundReplyDeadline(longer.seconds, 0, 0, 1).boundSeconds == 900,
              "a declared 900 s may exceed the 600 s knob where no window is known");
        check(pf_BoundReplyDeadline(longer.seconds, 120, 0, 1).boundSeconds == 108,
              "the window still bounds a declared limit (900 s inside a 120 s window waits 108 s)");
        pf_ReplyDeadlineBound known;
        known.windowKnown = true;
        known.remainingMs = 200000;
        check(pf_BoundReadinessWaitMs(ready.seconds, known) == 5000,
              "the readiness wait takes the declared 5 s inside a 200 s budget");
        known.remainingMs = 3000;
        check(pf_BoundReadinessWaitMs(ready.seconds, known) == 3000,
              "the budget still bounds a declared readiness limit (3 s left)");
    }

    // The margin, the derived reply limit and
    // the mid's inner time cap -- the compositions the waits read.
    {
        check(pf_ReplyMarginSeconds(120) == 12 && pf_ReplyMarginSeconds(20) == 5 && pf_ReplyMarginSeconds(-1) == 5,
              "one margin is max(5, window / 10); 5 when no window is known");
        const std::vector<std::pair<std::string, std::string>> parent = {
            {"pf.results.waitSeconds", "120"},
            {"pf.limits.20048.childTimeLimitSeconds", "2"}, {"pf.limits.20048.childTimeLimitSource", "binding"},
            {"pf.limits.20038.replyTimeoutSeconds", "10"}, {"pf.limits.20038.replyTimeoutSource", "binding"},
            {"pf.limits.20038.childTimeLimitSeconds", "2"}};
        const pf_WaitLimit derived = pf_ComposeReplyLimit(parent, 20048ULL, 600);
        check(derived.declared && derived.seconds == 14 && derived.source == "derived",
              "a child's 2 s limit under a 120 s window derives a 14 s reply limit");
        const pf_WaitLimit declared = pf_ComposeReplyLimit(parent, 20038ULL, 600);
        check(declared.seconds == 10 && declared.source == "binding",
              "a declared reply limit beats the derived one");
        const pf_WaitLimit knob = pf_ComposeReplyLimit(parent, 20058ULL, 600);
        check(!knob.declared && knob.seconds == 600 && knob.source == "environment",
              "a child declaring neither keeps the knob");
        check(pf_ComposeReplyLimit({{"pf.limits.7.childTimeLimitSeconds", "3"}}, 7ULL, 600).seconds == 8,
              "no window known -- the 5 s margin");
        check(pf_CarriesReplyLimits({{"pf.limits.20048.childTimeLimitSeconds", "2"}}),
              "a mirrored child time limit is a reply limit the records name");
        check(pf_BoundReplyDeadline(derived.seconds, 120, 110000, 1).boundSeconds == 1,
              "the budget still bounds a derived limit (110 s of 120 spent)");

        pf_ReplyDeadlineBound wide;
        wide.windowKnown = true;
        wide.remainingMs = 90000;
        const std::vector<std::pair<std::string, std::string>> mid = {
            {"pf.limits.innerTimeLimitSeconds", "2"}, {"pf.limits.innerTimeLimitSource", "binding"}};
        const pf_InnerTimeCap two = pf_ComposeInnerTimeCap(mid, wide);
        check(two.capped && two.milliseconds == 2000 && two.source == "binding" && pf_InnerTimeCapText(2000) == "2",
              "a declared 2 s cap inside a 90 s budget is 2 s, source binding");
        const std::vector<std::pair<std::string, std::string>> sixty = {
            {"pf.limits.innerTimeLimitSeconds", "60"}, {"pf.limits.innerTimeLimitSource", "instance"}};
        pf_ReplyDeadlineBound narrow = wide;
        narrow.remainingMs = 7512;
        const pf_InnerTimeCap budget = pf_ComposeInnerTimeCap(sixty, narrow);
        check(budget.capped && budget.milliseconds == 7512 && budget.source == "budget"
                  && pf_InnerTimeCapText(7512) == "7.512",
              "the budget left (7.512 s) caps a declared 60 s, source budget");
        narrow.remainingMs = 0;
        check(pf_ComposeInnerTimeCap(sixty, narrow).milliseconds == 1,
              "a spent budget files a 1 ms cap, never DIP's unbounded default");
        pf_ReplyDeadlineBound unknown;
        check(pf_ComposeInnerTimeCap(sixty, unknown).milliseconds == 60000,
              "no window known -- the declared cap alone");
        check(!pf_ComposeInnerTimeCap({{"pf.results.waitSeconds", "120"}}, wide).capped,
              "a mid declaring no inner time limit is not capped (DIP's default stands)");

        // THE DOCUMENT'S CEILING, less the
        // campaign's elapsed time; the smallest ceiling names the source.
        check(pf_BoundReplyDeadline(600, 120, 2500, 1).elapsedMs == 2500
                  && pf_BoundReplyDeadline(600, -1, 2500, 1).elapsedMs == 2500,
              "the bound carries the elapsed time it was computed at, window or not");
        const std::vector<std::pair<std::string, std::string>> document = {
            {"pf.execution.time_limit_seconds", "2"}};
        pf_ReplyDeadlineBound early = wide;
        early.elapsedMs = 100;
        const pf_InnerTimeCap fromDocument = pf_ComposeInnerTimeCap(document, early);
        check(fromDocument.capped && fromDocument.milliseconds == 1900 && fromDocument.source == "document"
                  && pf_InnerTimeCapText(1900) == "1.900",
              "the document's 2 s less 100 ms elapsed caps an undeclared mid at 1.9 s, source document");
        std::vector<std::pair<std::string, std::string>> declaredSmaller = mid;
        declaredSmaller.push_back({"pf.execution.time_limit_seconds", "90"});
        const pf_InnerTimeCap smaller = pf_ComposeInnerTimeCap(declaredSmaller, early);
        check(smaller.milliseconds == 2000 && smaller.source == "binding",
              "a declared 2 s under the document's 90 s is 2 s, source binding");
        std::vector<std::pair<std::string, std::string>> documentSmaller = sixty;
        documentSmaller.push_back({"pf.execution.time_limit_seconds", "2"});
        pf_ReplyDeadlineBound later = wide;
        later.elapsedMs = 1500;
        const pf_InnerTimeCap lessElapsed = pf_ComposeInnerTimeCap(documentSmaller, later);
        check(lessElapsed.milliseconds == 500 && lessElapsed.source == "document",
              "a declared 60 s under the document's 2 s, 1.5 s elapsed: 0.5 s, source document");
        pf_ReplyDeadlineBound tight = wide;
        tight.remainingMs = 900;
        tight.elapsedMs = 100;
        const pf_InnerTimeCap tighter = pf_ComposeInnerTimeCap(document, tight);
        check(tighter.milliseconds == 900 && tighter.source == "budget",
              "the budget left (0.9 s) under the document's 1.9 s caps it, source budget");
        pf_ReplyDeadlineBound spent = wide;
        spent.elapsedMs = 5000;
        const pf_InnerTimeCap past = pf_ComposeInnerTimeCap(document, spent);
        check(past.capped && past.milliseconds == 1 && past.source == "document",
              "a document limit already spent files a 1 ms cap, never DIP's unbounded default");
        check(pf_ComposeInnerTimeCap({{"pf.execution.time_limit_seconds", "9.9999999999999995e-08"}}, unknown)
                      .milliseconds == 1,
              "a document limit below a millisecond files 1 ms");
        check(!pf_ComposeInnerTimeCap({{"pf.execution.time_limit_seconds", "0"}}, wide).capped,
              "a document limit of 0 (unlimited) caps nothing");
    }

    // THE OVERRIDE TABLE, THE OVERLAY AND THE TOKEN GATE.
    {
        const std::vector<std::pair<std::string, std::string>> stamped = {
            {"pf.results.waitSeconds", "120"},
            {"pf.limits.20048.childTimeLimitSeconds", "2"},
            {"pf.limits.20048.childTimeLimitSource", "binding"},
            {"pf.limits.readinessSeconds", "9"},
            {"pf.limits.readinessSource", "binding"},
            {"pf.limits.innerTimeLimitSeconds", "60"},
            {"pf.limits.innerTimeLimitSource", "binding"}};
        pf_LimitPatchTable table;
        check(pf_PatchedLimitAttributes(stamped, table, "tok") == stamped,
              "an empty table overlays nothing");
        table.campaign = "tok";
        table.values[std::make_pair(1048ULL, std::string("replyTimeoutSeconds"))] = "20";
        table.values[std::make_pair(20048ULL, std::string("childTimeLimitSeconds"))] = "1";
        table.values[std::make_pair(1038ULL, std::string("readinessSeconds"))] = "4";
        table.values[std::make_pair(1038ULL, std::string("innerTimeLimitSeconds"))] = "7";
        table.values[std::make_pair(20048ULL, std::string("engineTimeLimitSeconds"))] = "1";
        check(pf_PatchedLimitAttributes(stamped, table, "other") == stamped,
              "another campaign's token sees no patch (the table dies with its campaign)");
        check(pf_PatchedLimitAttributes(stamped, table, "") == stamped,
              "a node serving no campaign sees no patch");
        const std::vector<std::pair<std::string, std::string>> patched = pf_PatchedLimitAttributes(stamped, table, "tok");
        const pf_WaitLimit mid = pf_ComposeReplyLimit(patched, 1048ULL, 600L);
        check(mid.declared && mid.seconds == 20 && mid.source == "patch",
              "a patched reply limit composes as 20, limit_source=patch");
        const pf_WaitLimit other = pf_ComposeReplyLimit(patched, 10058ULL, 600L);
        check(!other.declared && other.seconds == 600 && other.source == "environment",
              "another child's wait keeps the knob");
        check(pf_CarriesReplyLimits(patched) && !pf_CarriesReplyLimits({{"pf.results.waitSeconds", "120"}}),
              "a patched reply limit makes the records name the limit");
        const pf_WaitLimit derivedBefore = pf_ComposeReplyLimit(stamped, 20048ULL, 600L);
        const pf_WaitLimit derivedAfter = pf_ComposeReplyLimit(patched, 20048ULL, 600L);
        check(derivedBefore.seconds == 14 && derivedAfter.seconds == 13 && derivedAfter.source == "derived",
              "the derived bound follows a child's patched time limit (2 + 12 = 14 -> 1 + 12 = 13, derived)");
        const pf_WaitLimit readiness = pf_ComposeWaitLimit(
            patched, pf_ReadinessLimitAttribute(), pf_ReadinessLimitSourceAttribute(), 60L);
        check(readiness.seconds == 4 && readiness.source == "patch",
              "a patched readiness window composes as 4, limit_source=patch");
        pf_ReplyDeadlineBound roomy;
        roomy.windowKnown = true;
        roomy.remainingMs = 100000;
        const pf_InnerTimeCap cap = pf_ComposeInnerTimeCap(patched, roomy);
        check(cap.capped && cap.milliseconds == 7000 && cap.source == "patch",
              "a patched inner time limit caps at 7 s, inner_time_limit_source=patch");
        roomy.remainingMs = 3000;
        check(pf_ComposeInnerTimeCap(patched, roomy).source == "budget",
              "the budget still bounds a patched cap (a patch never escapes the window)");
        const pf_WaitLimit engine = pf_ComposeWaitLimit(
            patched, pf_EngineTimeLimitAttribute(20048ULL), pf_EngineTimeLimitSourceAttribute(20048ULL), 0L);
        check(engine.declared && engine.seconds == 1 && engine.source == "patch",
              "a leaf's patched engine limit reads first, as its own id's stamp");
        std::size_t readinessStamps = 0U;
        for (const std::pair<std::string, std::string>& attribute : patched)
        {
            if (attribute.first == pf_ReadinessLimitAttribute()) readinessStamps++;
        }
        check(readinessStamps == 1U, "a patched stamp is replaced, never duplicated");
        check(pf_LimitPatchAdmitted("tok", "tok", false), "the served campaign's patch is admitted");
        check(!pf_LimitPatchAdmitted("old", "tok", false), "another campaign's patch is refused (the token gate)");
        check(!pf_LimitPatchAdmitted("tok", "tok", true), "a patch between campaigns is refused");
        check(!pf_LimitPatchAdmitted("", "", false), "a patch naming no campaign is refused");
    }

    // A patch record naming an unread key
    // is a structured failure, one without it a success.
    check(pf_PatchRecordUnread("phase=patch; targets=20048; keys=engineTimeLimitSeconds=1; applied=-; relayed=-; "
                               "acked=0; waited_ms=0; applies_from=next_wait; correlation_id=c; "
                               "unread=engineTimeLimitSeconds=1"),
          "a detail ending `; unread=engineTimeLimitSeconds=1` is a failure");
    check(!pf_PatchRecordUnread("phase=patch; targets=20048; keys=replyTimeoutSeconds=1; "
                                "applied=replyTimeoutSeconds=1; relayed=-; acked=0; waited_ms=0; "
                                "applies_from=next_wait; correlation_id=c"),
          "a detail without unread= is a success");
    check(!pf_PatchRecordUnread("phase=patch; unread="), "an empty unread= names nothing");

    // The attribute.
    check(std::string(pf_ResultsWindowAttribute()) == "pf.results.waitSeconds", "the attribute is pf.results.waitSeconds");
    check(pf_ResultsWindowOf(attributes("300")) == 300, "attribute 300 reads 300");
    check(pf_ResultsWindowOf({{"pf.submission", "00ab"}}) == -1, "a module without the attribute reads -1 (a leaf's)");
    check(pf_ResultsWindowOf(attributes("0")) == -1, "attribute 0 reads -1");
    check(pf_ResultsWindowOf(attributes("-5")) == -1, "attribute -5 reads -1");
    check(pf_ResultsWindowOf(attributes("30s")) == -1, "attribute 30s reads -1");
    check(pf_ResultsWindowOf(attributes("")) == -1, "an empty attribute reads -1");
    check(pf_ResultsWindowOf(attributes("99999999999")) == -1, "an attribute too long to be a window reads -1");

    // Held time is not the campaign's (pf_CampaignHold).
    {
        pf_CampaignHold hold;
        hold.start();
        hold.note(50000);
        hold.note(20000);
        check(hold.childHeldMs == 0, "what the children say is not held time before the fold");
        hold.fold();
        check(hold.childHeldMs == 50000, "children asked side by side: what they say between two folds counts once, at its longest");
        hold.note(1000);
        hold.fold();
        check(hold.childHeldMs == 51000, "one wait after another: the holds add");
        hold.own(3000);
        check(hold.takeForParent() == 54000, "a master's answer states its own hold and its children's");
        check(hold.takeForParent() == 0, "and the account to the parent starts again");
        hold.start();
        check(hold.childHeldMs == 0, "a campaign's held time starts at 0");
        check(std::string(pf_CampaignHold::replyOption()) == "HELD", "the reply option is HELD");
        check(pf_CampaignHold::workedSeconds(50.18, 50000) > 0.17 && pf_CampaignHold::workedSeconds(50.18, 50000) < 0.19,
              "a 50.18 s round with a 50 s hold in it is 0.18 s of work");
        check(pf_CampaignHold::workedSeconds(1.0, 5000) == 0.0, "worked time is never below 0");
        check(pf_CampaignHold::workedSeconds(2.5, 0) == 2.5 && pf_CampaignHold::workedSeconds(2.5, -7) == 2.5, "no hold, no change");
        check(pf_CampaignHold::slackSeconds(0.02, 60.0, 48.0) == 24.0, "W = 60: 48 s of budget left at the start, guard 60 -> the slack is half of it");
        check(pf_CampaignHold::slackSeconds(0.02, 60.0, 35.6) == 17.8,
              "admitted 60.4 s into a 96 s budget: the guard is half of the 35.6 s the campaign began with");
        check(pf_CampaignHold::slackSeconds(0.02, 60.0, 0.0) == 0.02 && pf_CampaignHold::slackSeconds(0.02, 60.0, -4.0) == 0.02,
              "nothing left at the start: the longest round alone");
        check(pf_CampaignHold::slackSeconds(0.02, 60.0, 120.0) == 60.0, "W = 150: budget 120 -> the guard stands whole");
        check(pf_CampaignHold::slackSeconds(0.02, 60.0, 480.0) == 60.0, "a long window: the guard stands whole");
        check(pf_CampaignHold::slackSeconds(30.0, 60.0, 48.0) == 30.0, "a longer round than the capped guard is the slack");
        check(pf_CampaignHold::slackSeconds(0.5, 0.0, 48.0) == 0.5, "no guard: the longest round alone");
    }

    std::cout << "\n" << (g_Checks - g_Failures) << "/" << g_Checks << " checks passed\n";
    return g_Failures == 0 ? 0 : 1;
}
