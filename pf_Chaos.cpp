//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_Chaos.h"

#include <cerrno>
#include <cstdlib>
#include <iostream>
#include <set>
#include <sstream>

namespace
{

pf_Chaos g_Chaos;
bool g_Read = false;
bool g_ReadOk = true;

/** One row of the fault table: the field an ARGUMENT fault sets from its
 *  required positive integer, the field a FLAG fault sets, or the field a
 *  WORD fault sets from one of its named words, only one of them.
 *  \p once is the flag an integer fault's optional `:once` suffix sets, and
 *  a word fault's. */
struct FaultField
{
    unsigned long* value = nullptr;
    bool* flag = nullptr;
    std::string* word = nullptr;
    const std::set<std::string>* words = nullptr;
    bool* once = nullptr;
};

/** The branches reject_graph can force. */
/** unmatched_begin: the UnmatchedBegin branch of the distribution. */
const std::set<std::string> kRejectGraphBranches = { "missing_mid_master", "unmatched_begin" };

/** The table of faults this build defines: name -> the field it sets, and so
 *  whether it takes a required positive integer argument (value) or none
 *  (flag). */
FaultField fieldFor(pf_Chaos& chaos, const std::string& name)
{
    FaultField field;
    if (name == "delay_terminal_event_ms") field.value = &chaos.delay_terminal_event_ms;
    else if (name == "delay_match_ms") field.value = &chaos.delay_match_ms;
    else if (name == "hold_callback_ms") field.value = &chaos.hold_callback_ms;
    else if (name == "delay_module_adoption_ms") field.value = &chaos.delay_module_adoption_ms;
    else if (name == "drop_first_price_samples") field.value = &chaos.drop_first_price_samples;
    else if (name == "client_depart_after_campaign") field.flag = &chaos.client_depart_after_campaign;
    else if (name == "setup_fail") field.flag = &chaos.setup_fail;
    else if (name == "delay_results_reader_ms") field.value = &chaos.delay_results_reader_ms;
    else if (name == "delay_price_reply_ms") field.value = &chaos.delay_price_reply_ms;
    else if (name == "exit_on_price") field.flag = &chaos.exit_on_price;
    else if (name == "lie_ready_without_reply") field.flag = &chaos.lie_ready_without_reply;
    else if (name == "exit_on_confirm") field.flag = &chaos.exit_on_confirm;
    else if (name == "fail_reply_at_round") field.value = &chaos.fail_reply_at_round;
    else if (name == "drop_rider_reply") field.flag = &chaos.drop_rider_reply;
    else if (name == "fail_rider_candidate") field.flag = &chaos.fail_rider_candidate;
    else if (name == "fail_channel_setup") field.flag = &chaos.fail_channel_setup;
    else if (name == "reject_graph")
    {
        field.word = &chaos.reject_graph;
        field.words = &kRejectGraphBranches;
        field.once = &chaos.reject_graph_once;
    }
    else if (name == "fail_module_publish") field.value = &chaos.fail_module_publish;
    else if (name == "corrupt_map")
    {
        field.value = &chaos.corrupt_map;
        field.once = &chaos.corrupt_map_once;
    }
    return field;
}

std::string refusalLine(const std::string& reason, const std::string& token, const std::string& spec)
{
    std::ostringstream line;
    line << "chaos.invalid_spec: " << reason << ": '" << token << "' in PF_CHAOS='" << spec
         << "' (this build defines delay_terminal_event_ms:<n>, delay_match_ms:<n>, hold_callback_ms:<n>,"
         << " delay_module_adoption_ms:<n>, drop_first_price_samples:<n>, reject_graph:missing_mid_master|unmatched_begin[:once],"
         << " fail_module_publish:<n>, corrupt_map:<n>[:once], delay_results_reader_ms:<n>, delay_price_reply_ms:<n>, exit_on_price,"
         << " fail_reply_at_round:<r>, drop_rider_reply, fail_rider_candidate, fail_channel_setup, lie_ready_without_reply,"
         << " exit_on_confirm,"
         << " setup_fail and"
         << " client_depart_after_campaign)";
    return line.str();
}

} // namespace

const pf_Chaos& pf_Chaos::instance()
{
    return g_Chaos;
}

bool pf_Chaos::parse(const char* spec, pf_Chaos& out, std::string& refusal)
{
    pf_Chaos parsed;
    const std::string text = (spec == nullptr) ? std::string() : std::string(spec);
    if (text.empty())
    {
        out = parsed;
        return true;
    }

    std::set<std::string> seen;
    std::size_t start = 0U;
    while (true)
    {
        const std::size_t comma = text.find(',', start);
        const std::string token =
            text.substr(start, comma == std::string::npos ? std::string::npos : comma - start);

        if (token.empty())
        {
            refusal = refusalLine("an empty fault token", token, text);
            return false;
        }

        const std::size_t colon = token.find(':');
        const std::string name = token.substr(0U, colon);
        const FaultField field = fieldFor(parsed, name);
        if (field.value == nullptr && field.flag == nullptr && field.word == nullptr)
        {
            refusal = refusalLine("a fault this build does not define", token, text);
            return false;
        }
        if (!seen.insert(name).second)
        {
            refusal = refusalLine("a fault named twice", token, text);
            return false;
        }
        if (field.flag != nullptr)
        {
            // A flag takes no argument, and one given to it -- even
            // an empty one after the colon -- is refused, never ignored.
            if (colon != std::string::npos)
            {
                refusal = refusalLine("a fault that takes no argument was given one", token, text);
                return false;
            }
            *field.flag = true;
            if (comma == std::string::npos) break;
            start = comma + 1U;
            continue;
        }
        if (colon == std::string::npos)
        {
            refusal = refusalLine("a fault that requires a positive integer argument has none", token, text);
            return false;
        }

        if (field.word != nullptr)
        {
            // A word fault takes exactly one of its named words.
            std::string word = token.substr(colon + 1U);
            // reject_graph:<word>:once -- the suffix is
            // stripped before the set lookup, as corrupt_map's is before its
            // digits test, and sets the once flag only for a word in the set.
            static const std::string kWordOnce = ":once";
            bool wordOnce = false;
            if (field.once != nullptr && word.size() > kWordOnce.size()
                && word.compare(word.size() - kWordOnce.size(), kWordOnce.size(), kWordOnce) == 0)
            {
                word.erase(word.size() - kWordOnce.size());
                wordOnce = true;
            }
            if (field.words->count(word) == 0U)
            {
                refusal = refusalLine("an argument that is not one of the fault's named words", token, text);
                return false;
            }
            *field.word = word;
            if (wordOnce) *field.once = true;
            if (comma == std::string::npos) break;
            start = comma + 1U;
            continue;
        }

        std::string argument = token.substr(colon + 1U);
        // corrupt_map:<n>:once -- the one suffix, on the one fault
        // that takes it; anywhere else the colon makes the digits test fail.
        static const std::string kOnce = ":once";
        if (field.once != nullptr && argument.size() > kOnce.size()
            && argument.compare(argument.size() - kOnce.size(), kOnce.size(), kOnce) == 0)
        {
            argument.erase(argument.size() - kOnce.size());
            *field.once = true;
        }
        bool digitsOnly = !argument.empty();
        for (const char c : argument)
        {
            if (c < '0' || c > '9') digitsOnly = false;
        }
        errno = 0;
        const unsigned long value = digitsOnly ? std::strtoul(argument.c_str(), nullptr, 10) : 0UL;
        if (!digitsOnly || errno == ERANGE || value == 0UL)
        {
            refusal = refusalLine("an argument that is not a positive unsigned integer", token, text);
            return false;
        }
        *field.value = value;

        if (comma == std::string::npos) break;
        start = comma + 1U;
    }

    out = parsed;
    return true;
}

bool pf_Chaos::readEnvironmentOnce()
{
    if (g_Read) return g_ReadOk;
    g_Read = true;

    std::string refusal;
    g_ReadOk = parse(std::getenv("PF_CHAOS"), g_Chaos, refusal);
    if (!g_ReadOk)
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << refusal << std::endl;
            std::cerr << pf_record.str();
        }
    }
    return g_ReadOk;
}

void pf_Chaos::applied(const char* fault, unsigned long argument)
{
    {
        std::ostringstream pf_record;
        pf_record.copyfmt(std::cerr);
        pf_record << "chaos=" << fault << " applied arg=" << argument << std::endl;
        std::cerr << pf_record.str();
    }
}

void pf_Chaos::applied(const char* fault, const std::string& argument)
{
    {
        std::ostringstream pf_record;
        pf_record.copyfmt(std::cerr);
        pf_record << "chaos=" << fault << " applied arg=" << argument << std::endl;
        std::cerr << pf_record.str();
    }
}

bool pf_Chaos::applyUnmatchedBegin(std::string& completeGraph)
{
    if (instance().reject_graph != "unmatched_begin") return false;
    static const std::string kEnd = "#@end_constraints";
    std::string::size_type lineStart = 0U;
    while (lineStart < completeGraph.size())
    {
        const std::string::size_type newline = completeGraph.find('\n', lineStart);
        const std::string::size_type lineEnd = (newline == std::string::npos) ? completeGraph.size() : newline;
        if (completeGraph.compare(lineStart, lineEnd - lineStart, kEnd) == 0)
        {
            completeGraph.erase(lineStart, (newline == std::string::npos ? lineEnd : newline + 1U) - lineStart);
            applied("reject_graph", instance().reject_graph);
            return true;
        }
        lineStart = (newline == std::string::npos) ? completeGraph.size() : newline + 1U;
    }
    {
        std::ostringstream pf_record;
        pf_record.copyfmt(std::cerr);
        pf_record << "chaos=reject_graph NOT applied: the map has no #@end_constraints line" << std::endl;
        std::cerr << pf_record.str();
    }
    return false;
}
