//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_Chaos_Tests -- the chaos mode's parser.
//
// THE CONTRACT UNDER TEST. PF_CHAOS absent means every field is zero; each
// fault this build defines sets its own field from its argument; anything
// else -- a fault the build does not define, a fault named twice, an empty
// token, an argument that is missing, not an unsigned integer, or zero, and
// any argument given to a fault that takes none -- is REFUSED with one line beginning `chaos.invalid_spec:` that names the token,
// and the target struct is left untouched. Nothing here reads the process
// environment except the last case, which reads PF_CHAOS exactly as a main
// does and runs only when the variable is absent.

#include "pf_Chaos.h"

#include <cstdlib>
#include <iostream>
#include <string>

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

bool allZero(const pf_Chaos& chaos)
{
    return chaos.delay_terminal_event_ms == 0UL && chaos.delay_match_ms == 0UL
        && chaos.hold_callback_ms == 0UL && chaos.delay_module_adoption_ms == 0UL
        && chaos.drop_first_price_samples == 0UL && !chaos.client_depart_after_campaign
        && !chaos.setup_fail
        && chaos.delay_results_reader_ms == 0UL
        && chaos.delay_price_reply_ms == 0UL
        && chaos.fail_reply_at_round == 0UL
        && !chaos.drop_rider_reply
        && !chaos.fail_rider_candidate
        && !chaos.fail_channel_setup
        && !chaos.lie_ready_without_reply;
}

void accepts(const char* spec, unsigned long terminal, unsigned long match, const std::string& what)
{
    pf_Chaos chaos;
    std::string refusal;
    const bool ok = pf_Chaos::parse(spec, chaos, refusal);
    check(ok && refusal.empty(), what + ": accepted");
    check(chaos.delay_terminal_event_ms == terminal, what + ": delay_terminal_event_ms="
          + std::to_string(chaos.delay_terminal_event_ms));
    check(chaos.delay_match_ms == match, what + ": delay_match_ms=" + std::to_string(chaos.delay_match_ms));
}

void refuses(const char* spec, const std::string& token, const std::string& reason, const std::string& what)
{
    pf_Chaos chaos;
    chaos.delay_match_ms = 7UL;   // a sentinel: a refusal must leave the target untouched
    std::string refusal;
    const bool ok = pf_Chaos::parse(spec, chaos, refusal);
    std::cout << "      " << refusal << "\n";
    check(!ok, what + ": refused");
    check(refusal.rfind("chaos.invalid_spec: ", 0) == 0, what + ": the line begins chaos.invalid_spec:");
    check(refusal.find("'" + token + "'") != std::string::npos, what + ": the line names the token '" + token + "'");
    check(refusal.find(reason) != std::string::npos, what + ": the line says why (" + reason + ")");
    check(chaos.delay_match_ms == 7UL && chaos.delay_terminal_event_ms == 0UL
          && chaos.hold_callback_ms == 0UL && chaos.delay_module_adoption_ms == 0UL
          && chaos.drop_first_price_samples == 0UL && !chaos.client_depart_after_campaign,
          what + ": the target struct is untouched");
    check(refusal.find("hold_callback_ms:<n>") != std::string::npos,
          what + ": the line lists hold_callback_ms among the faults this build defines");
    check(refusal.find("and client_depart_after_campaign)") != std::string::npos
          && refusal.find("client_depart_after_campaign:<n>") == std::string::npos,
          what + ": the line lists client_depart_after_campaign, without :<n>, among the faults this build defines");
    check(refusal.find(", setup_fail and") != std::string::npos
          && refusal.find("setup_fail:<n>") == std::string::npos,
          what + ": the line lists setup_fail, without :<n>, among the faults this build defines");
    check(refusal.find("delay_results_reader_ms:<n>") != std::string::npos,
          what + ": the line lists delay_results_reader_ms:<n> among the faults this build defines");
}

} // namespace

int main()
{
    std::cout << "pf_Chaos_Tests\n";

    // Absent: null and empty are the same thing, and both are all zero.
    {
        pf_Chaos chaos;
        chaos.delay_terminal_event_ms = 9UL;
        std::string refusal;
        check(pf_Chaos::parse(nullptr, chaos, refusal) && allZero(chaos), "absent (null): all zero");
        chaos.delay_match_ms = 9UL;
        check(pf_Chaos::parse("", chaos, refusal) && allZero(chaos), "absent (empty): all zero");
    }

    // One fault, then the other, then both in either order.
    accepts("delay_terminal_event_ms:1500", 1500UL, 0UL, "one fault (delay_terminal_event_ms:1500)");
    accepts("delay_match_ms:500", 0UL, 500UL, "one fault (delay_match_ms:500)");
    accepts("delay_terminal_event_ms:1500,delay_match_ms:500", 1500UL, 500UL, "two faults");
    accepts("delay_match_ms:1,delay_terminal_event_ms:4294967295", 4294967295UL, 1UL,
            "two faults, reversed, the argument at its widest");

    // hold_callback_ms is defined, alone and beside the others.
    {
        pf_Chaos chaos;
        std::string refusal;
        check(pf_Chaos::parse("hold_callback_ms:5", chaos, refusal) && refusal.empty()
              && chaos.hold_callback_ms == 5UL && chaos.delay_terminal_event_ms == 0UL
              && chaos.delay_match_ms == 0UL,
              "one fault (hold_callback_ms:5): accepted, hold_callback_ms=5, the others 0");
        pf_Chaos all;
        check(pf_Chaos::parse("delay_match_ms:2,hold_callback_ms:3000,delay_terminal_event_ms:1", all, refusal)
              && all.hold_callback_ms == 3000UL && all.delay_match_ms == 2UL
              && all.delay_terminal_event_ms == 1UL,
              "three faults: hold_callback_ms=3000 beside the other two");
    }

    // delay_module_adoption_ms is defined, alone and beside the others.
    {
        pf_Chaos chaos;
        std::string refusal;
        check(pf_Chaos::parse("delay_module_adoption_ms:2000", chaos, refusal) && refusal.empty()
              && chaos.delay_module_adoption_ms == 2000UL && chaos.hold_callback_ms == 0UL
              && chaos.delay_terminal_event_ms == 0UL && chaos.delay_match_ms == 0UL,
              "one fault (delay_module_adoption_ms:2000): accepted, the others 0");
        pf_Chaos all;
        check(pf_Chaos::parse("hold_callback_ms:3,delay_module_adoption_ms:8000", all, refusal)
              && all.delay_module_adoption_ms == 8000UL && all.hold_callback_ms == 3UL,
              "two faults: delay_module_adoption_ms=8000 beside hold_callback_ms");
    }

    // drop_first_price_samples is defined, alone and beside the others.
    {
        pf_Chaos chaos;
        std::string refusal;
        check(pf_Chaos::parse("drop_first_price_samples:1", chaos, refusal) && refusal.empty()
              && chaos.drop_first_price_samples == 1UL && chaos.delay_module_adoption_ms == 0UL,
              "one fault (drop_first_price_samples:1): accepted, the others 0");
        pf_Chaos all;
        check(pf_Chaos::parse("delay_module_adoption_ms:5,drop_first_price_samples:3", all, refusal)
              && all.drop_first_price_samples == 3UL && all.delay_module_adoption_ms == 5UL,
              "two faults: drop_first_price_samples=3 beside delay_module_adoption_ms");
    }

    // client_depart_after_campaign is defined, and it is a FLAG --
    // the first fault that takes no argument.
    {
        pf_Chaos chaos;
        std::string refusal;
        check(pf_Chaos::parse("client_depart_after_campaign", chaos, refusal) && refusal.empty()
              && chaos.client_depart_after_campaign && chaos.drop_first_price_samples == 0UL
              && chaos.delay_match_ms == 0UL,
              "one flag fault (client_depart_after_campaign): accepted, set, the others 0");
        pf_Chaos all;
        check(pf_Chaos::parse("delay_match_ms:3,client_depart_after_campaign,hold_callback_ms:4", all, refusal)
              && all.client_depart_after_campaign && all.delay_match_ms == 3UL && all.hold_callback_ms == 4UL,
              "a flag between two argument faults: all three set");
        pf_Chaos last;
        check(pf_Chaos::parse("drop_first_price_samples:2,client_depart_after_campaign", last, refusal)
              && last.client_depart_after_campaign && last.drop_first_price_samples == 2UL,
              "a flag last: both set");
    }

    // lie_ready_without_reply is defined, and it is a FLAG.
    {
        pf_Chaos chaos;
        std::string refusal;
        check(pf_Chaos::parse("lie_ready_without_reply", chaos, refusal) && refusal.empty() && chaos.lie_ready_without_reply
              && !chaos.setup_fail && chaos.delay_price_reply_ms == 0UL,
              "one flag fault (lie_ready_without_reply): accepted, set, the others 0");
        pf_Chaos both;
        check(pf_Chaos::parse("delay_price_reply_ms:5000,lie_ready_without_reply", both, refusal)
              && both.lie_ready_without_reply && both.delay_price_reply_ms == 5000UL,
              "the liar beside the reply delay: both set");
        pf_Chaos bad;
        check(!pf_Chaos::parse("lie_ready_without_reply:3", bad, refusal) && !bad.lie_ready_without_reply
              && refusal.find("lie_ready_without_reply") != std::string::npos,
              "a flag given an argument: refused by name, nothing set");
    }

    // setup_fail is defined, and it is a FLAG.
    {
        pf_Chaos chaos;
        std::string refusal;
        check(pf_Chaos::parse("setup_fail", chaos, refusal) && refusal.empty() && chaos.setup_fail
              && !chaos.client_depart_after_campaign && chaos.delay_match_ms == 0UL,
              "one flag fault (setup_fail): accepted, set, the others 0");
        pf_Chaos both;
        check(pf_Chaos::parse("delay_module_adoption_ms:5,setup_fail", both, refusal)
              && both.setup_fail && both.delay_module_adoption_ms == 5UL,
              "setup_fail beside an argument fault: both set");
    }
    refuses("setup_fail:1", "setup_fail:1", "takes no argument was given one",
            "setup_fail with an argument (it is a flag)");
    refuses("setup_fail,setup_fail", "setup_fail", "named twice", "setup_fail named twice");

    // delay_results_reader_ms is defined, and it takes a positive integer.
    {
        pf_Chaos chaos;
        std::string refusal;
        check(pf_Chaos::parse("delay_results_reader_ms:3000", chaos, refusal) && refusal.empty()
              && chaos.delay_results_reader_ms == 3000UL && chaos.delay_match_ms == 0UL && !chaos.setup_fail,
              "delay_results_reader_ms:3000: accepted, set, the others 0");
        pf_Chaos both;
        check(pf_Chaos::parse("delay_match_ms:5,delay_results_reader_ms:7", both, refusal)
              && both.delay_match_ms == 5UL && both.delay_results_reader_ms == 7UL,
              "delay_results_reader_ms beside delay_match_ms: both set, each its own field");
    }
    refuses("delay_results_reader_ms:0", "delay_results_reader_ms:0", "not a positive unsigned integer",
            "delay_results_reader_ms with a zero argument (it would read as off)");
    refuses("delay_results_reader_ms", "delay_results_reader_ms", "has none",
            "delay_results_reader_ms without its argument");

    // delay_price_reply_ms is defined, and it takes a positive integer.
    {
        pf_Chaos chaos;
        std::string refusal;
        check(pf_Chaos::parse("delay_price_reply_ms:2000", chaos, refusal) && refusal.empty()
              && chaos.delay_price_reply_ms == 2000UL && chaos.delay_module_adoption_ms == 0UL
              && chaos.delay_match_ms == 0UL && !chaos.setup_fail,
              "delay_price_reply_ms:2000: accepted, set, the others 0");
        pf_Chaos both;
        check(pf_Chaos::parse("delay_module_adoption_ms:40000,delay_price_reply_ms:5000", both, refusal)
              && both.delay_module_adoption_ms == 40000UL && both.delay_price_reply_ms == 5000UL,
              "delay_price_reply_ms beside delay_module_adoption_ms: both set, each its own field");
    }
    refuses("delay_price_reply_ms:0", "delay_price_reply_ms:0", "not a positive unsigned integer",
            "delay_price_reply_ms with a zero argument (it would read as off)");
    refuses("delay_price_reply_ms", "delay_price_reply_ms", "has none",
            "delay_price_reply_ms without its argument");

    // fail_reply_at_round is defined, and it
    // takes a positive integer (a round below 1 names no reply).
    {
        pf_Chaos chaos;
        std::string refusal;
        check(pf_Chaos::parse("fail_reply_at_round:7", chaos, refusal) && refusal.empty()
              && chaos.fail_reply_at_round == 7UL && chaos.delay_price_reply_ms == 0UL
              && !chaos.lie_ready_without_reply && !chaos.setup_fail,
              "fail_reply_at_round:7: accepted, set, the others 0");
        pf_Chaos both;
        check(pf_Chaos::parse("delay_price_reply_ms:2000,fail_reply_at_round:1", both, refusal)
              && both.delay_price_reply_ms == 2000UL && both.fail_reply_at_round == 1UL,
              "fail_reply_at_round beside delay_price_reply_ms: both set, each its own field");
        pf_Chaos listed;
        check(!pf_Chaos::parse("fail_reply_at_round:x", listed, refusal)
              && refusal.find("fail_reply_at_round:<r>") != std::string::npos,
              "the refusal line lists fail_reply_at_round:<r> among the faults this build defines");
    }
    refuses("fail_reply_at_round:0", "fail_reply_at_round:0", "not a positive unsigned integer",
            "fail_reply_at_round with a zero argument (a round below 1 names no reply)");
    refuses("fail_reply_at_round", "fail_reply_at_round", "has none",
            "fail_reply_at_round without its argument");

    // drop_rider_reply is defined, and it is a FLAG.
    {
        pf_Chaos chaos;
        std::string refusal;
        check(pf_Chaos::parse("drop_rider_reply", chaos, refusal) && refusal.empty() && chaos.drop_rider_reply
              && !chaos.lie_ready_without_reply && chaos.fail_reply_at_round == 0UL,
              "one flag fault (drop_rider_reply): accepted, set, the others 0");
        pf_Chaos both;
        check(pf_Chaos::parse("drop_rider_reply,delay_price_reply_ms:5000", both, refusal)
              && both.drop_rider_reply && both.delay_price_reply_ms == 5000UL,
              "the drop beside the reply delay: both set");
        pf_Chaos bad;
        check(!pf_Chaos::parse("drop_rider_reply:1", bad, refusal) && !bad.drop_rider_reply
              && refusal.find("drop_rider_reply") != std::string::npos,
              "a flag given an argument: refused by name, nothing set");
    }

    // fail_channel_setup is defined, and it is a FLAG.
    {
        pf_Chaos chaos;
        std::string refusal;
        check(pf_Chaos::parse("fail_channel_setup", chaos, refusal) && refusal.empty() && chaos.fail_channel_setup
              && !chaos.setup_fail && !chaos.fail_rider_candidate && chaos.fail_module_publish == 0UL,
              "one flag fault (fail_channel_setup): accepted, set, the others 0");
        pf_Chaos bad;
        check(!pf_Chaos::parse("fail_channel_setup:1", bad, refusal) && !bad.fail_channel_setup
              && refusal.find("fail_channel_setup") != std::string::npos,
              "the channel's failed setup given an argument: refused by name, nothing set");
    }

    // fail_rider_candidate is defined, and it is a FLAG.
    {
        pf_Chaos chaos;
        std::string refusal;
        check(pf_Chaos::parse("fail_rider_candidate", chaos, refusal) && refusal.empty() && chaos.fail_rider_candidate
              && !chaos.drop_rider_reply && chaos.fail_reply_at_round == 0UL,
              "one flag fault (fail_rider_candidate): accepted, set, the others 0");
        pf_Chaos bad;
        check(!pf_Chaos::parse("fail_rider_candidate:2", bad, refusal) && !bad.fail_rider_candidate
              && refusal.find("fail_rider_candidate") != std::string::npos,
              "the candidate's failure given an argument: refused by name, nothing set");
    }

    // Refusals, each naming its token.
    refuses("no_such_fault:1", "no_such_fault:1", "does not define", "an unknown name");
    refuses("delay_module_adoption_ms:0", "delay_module_adoption_ms:0", "not a positive unsigned integer",
            "delay_module_adoption_ms with a zero argument (it would read as off)");
    refuses("drop_first_price_samples:0", "drop_first_price_samples:0", "not a positive unsigned integer",
            "drop_first_price_samples with a zero argument (it would read as off)");
    refuses("client_depart_after_campaign:1", "client_depart_after_campaign:1", "takes no argument was given one",
            "the sixth fault with an argument (it is a flag)");
    refuses("client_depart_after_campaign:", "client_depart_after_campaign:", "takes no argument was given one",
            "the sixth fault with an empty argument after its colon");
    refuses("client_depart_after_campaign,client_depart_after_campaign", "client_depart_after_campaign",
            "named twice", "the flag named twice");
    refuses("drop_first_price_samples", "drop_first_price_samples", "has none",
            "an argument fault still requires its argument beside the flag");
    refuses("hold_callback_ms:0", "hold_callback_ms:0", "not a positive unsigned integer",
            "hold_callback_ms with a zero argument (it would read as off)");
    refuses("delay_match_ms:5,delay_match_ms:6", "delay_match_ms:6", "named twice", "a name twice");
    refuses("delay_match_ms:5ms", "delay_match_ms:5ms", "not a positive unsigned integer",
            "a malformed argument");
    refuses("delay_match_ms:-5", "delay_match_ms:-5", "not a positive unsigned integer", "a negative argument");
    refuses("delay_match_ms:0", "delay_match_ms:0", "not a positive unsigned integer",
            "a zero argument (it would read as off)");
    refuses("delay_match_ms:99999999999999999999999", "delay_match_ms:99999999999999999999999",
            "not a positive unsigned integer", "an argument that overflows");
    refuses("delay_match_ms", "delay_match_ms", "has none", "a missing argument");
    refuses("delay_match_ms:5,", "", "empty fault token", "a trailing comma");

    // The environment, read as a main reads it -- only when the variable is
    // absent, so the ctest line that runs this binary is the proof that the
    // default is off.
    if (std::getenv("PF_CHAOS") == nullptr)
    {
        check(pf_Chaos::readEnvironmentOnce(), "readEnvironmentOnce with PF_CHAOS absent: accepted");
        check(allZero(pf_Chaos::instance()), "readEnvironmentOnce with PF_CHAOS absent: instance() all zero");
        check(pf_Chaos::readEnvironmentOnce(), "readEnvironmentOnce a second time: the first verdict, not a re-read");
    }

    std::cout << "\n" << (g_Checks - g_Failures) << "/" << g_Checks << " checks passed\n";
    return g_Failures == 0 ? 0 : 1;
}
