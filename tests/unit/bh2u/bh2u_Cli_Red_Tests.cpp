//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// A single-dash option.
//
// parse() in pf_Cli.cpp refuses a single-dash spelling such as `-deep`,
// `-json` or `-follow` with "unknown option ...; options take two dashes".
// Nothing downstream would notice one that reached the positional word list
// -- positional(index) returns "" past the end and no verb counts its words --
// so `pf spec validate --file model.problem.json -deep` would exit 0 having
// run only the shallow codec checks, every rule behind --deep skipped.
//
// WHAT THIS FILE CHECKS. Each single-dash spelling either fails to parse or
// sets its flag, and the two-dash spellings still parse and set theirs (the
// control). Every check passes on today's code.
//
// HOW IT IS REACHED. parse() lives in pf_Cli.cpp's anonymous namespace beside
// main(), so there is nothing to link against. The translation unit is INCLUDED
// here with its main() renamed, which is the standard way to test a static
// function and edits no product source. If that ever stops compiling, the
// alternative is a subprocess test against the built `pf` binary; it is not
// used here because `spec validate` reaches the conductor and a unit lane
// should not need one.

#define main pf_cli_main_under_test
#include "../../../pf_Cli.cpp"
#undef main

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

// parse() takes char* argv[], so the literals are copied into modifiable
// storage exactly as a real argv is.
bool parseArgv(const std::vector<std::string>& arguments,
               Invocation& invocation,
               std::string& error)
{
    std::vector<std::vector<char> > storage;
    std::vector<char*> argv;
    for (std::size_t i = 0U; i < arguments.size(); ++i)
    {
        storage.push_back(std::vector<char>(arguments[i].begin(), arguments[i].end()));
        storage.back().push_back('\0');
    }
    for (std::size_t i = 0U; i < storage.size(); ++i)
    {
        argv.push_back(&storage[i][0]);
    }
    return parse(static_cast<int>(argv.size()), &argv[0], invocation, error);
}

void reportInvocation(const Invocation& invocation, const std::string& error)
{
    std::cout << "      deep=" << (invocation.deep ? 1 : 0)
              << " json=" << (invocation.json ? 1 : 0)
              << " follow=" << (invocation.follow ? 1 : 0)
              << " file=\"" << invocation.file << "\""
              << " words=[";
    for (std::size_t i = 0U; i < invocation.words.size(); ++i)
    {
        if (i != 0U) std::cout << ", ";
        std::cout << invocation.words[i];
    }
    std::cout << "] error=\"" << error << "\"\n";
}

//---------------------------------------------------------------------------
// A single-dash option must not be silently swallowed as a positional
// word. Either it is accepted as the flag it obviously names, or it is
// refused -- what it may not do is leave the flag unset and say nothing.
//---------------------------------------------------------------------------
void testASingleDashOptionIsNotSilentlyIgnored()
{
    Invocation invocation;
    std::string error;
    const bool parsed = parseArgv(
        { "pf", "spec", "validate", "--file", "model.problem.json", "-deep" },
        invocation, error);
    reportInvocation(invocation, error);

    check(!parsed || invocation.deep,
          "`pf spec validate --file model.problem.json -deep` either "
          "runs the deep review or is REFUSED -- it must not parse successfully "
          "with deep unset, which reports a validation that never ran as a pass");
}

//---------------------------------------------------------------------------
// The same shape on the two flags whose loss is silent in a different way:
// -json makes a script parse human output, and -follow makes a wait return at
// once.
//---------------------------------------------------------------------------
void testTheOtherSingleDashSpellingsAreNotSilentlyIgnored()
{
    {
        Invocation invocation;
        std::string error;
        const bool parsed = parseArgv({ "pf", "run", "status", "-json" },
                                      invocation, error);
        reportInvocation(invocation, error);
        check(!parsed || invocation.json,
              "`-json` is either honoured or refused, never dropped");
    }
    {
        Invocation invocation;
        std::string error;
        const bool parsed = parseArgv({ "pf", "logs", "-follow" },
                                      invocation, error);
        reportInvocation(invocation, error);
        check(!parsed || invocation.follow,
              "`-follow` is either honoured or refused, never dropped");
    }
}

//---------------------------------------------------------------------------
// The controls, so a repair that rejected every leading dash -- or every extra
// positional word -- would fail here.
//---------------------------------------------------------------------------
void testTheTwoDashSpellingsStillWork()
{
    Invocation invocation;
    std::string error;
    const bool parsed = parseArgv(
        { "pf", "spec", "validate", "--file", "model.problem.json", "--deep" },
        invocation, error);
    reportInvocation(invocation, error);
    check(parsed, "control: the --deep spelling parses");
    check(invocation.deep, "control: and sets the deep flag");
    check(invocation.file == "model.problem.json", "control: and keeps --file");
}

void testAnUnknownTwoDashOptionIsStillRefused()
{
    Invocation invocation;
    std::string error;
    const bool parsed = parseArgv({ "pf", "spec", "validate", "--nosuchthing" },
                                  invocation, error);
    reportInvocation(invocation, error);
    check(!parsed, "control: an unknown --option is still refused");
    check(error.find("unknown option") != std::string::npos,
          "control: and says so");
}

void testOrdinaryPositionalWordsStillReachTheVerb()
{
    Invocation invocation;
    std::string error;
    const bool parsed = parseArgv({ "pf", "spec", "validate", "my_model" },
                                  invocation, error);
    reportInvocation(invocation, error);
    check(parsed, "control: ordinary positional words still parse");
    check(invocation.words.size() == 3U,
          "control: and all three reach the verb");
}

// The single-dash short options the CLI really does define must keep working.
void testDefinedShortOptionsStillWork()
{
    Invocation invocation;
    std::string error;
    const bool parsed = parseArgv({ "pf", "-h" }, invocation, error);
    reportInvocation(invocation, error);
    check(parsed && invocation.help, "control: -h still asks for help");
}

} // namespace

int main()
{
    std::cout << "bh2u_Cli_Red test: a single-dash option either fails to parse "
                 "or sets its flag, and is never silently ignored\n";

    testASingleDashOptionIsNotSilentlyIgnored();
    testTheOtherSingleDashSpellingsAreNotSilentlyIgnored();
    testTheTwoDashSpellingsStillWork();
    testAnUnknownTwoDashOptionIsStillRefused();
    testOrdinaryPositionalWordsStillReachTheVerb();
    testDefinedShortOptionsStillWork();

    std::cout << g_Checks << " checks, " << g_Failures << " failures\n";
    if (g_Failures != 0)
    {
        std::cout << "bh2u_Cli_Red: RED (the finding reproduces)\n";
        return 1;
    }
    std::cout << "bh2u_Cli_Red: GREEN (the finding does not reproduce)\n";
    return 0;
}
