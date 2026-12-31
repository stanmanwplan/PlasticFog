//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_CliArguments_Tests.cpp -- what the front end sends the conductor for its options. The front end's main() is
// compiled with a control client that keeps the verb and the arguments it is asked to send and answers ok.
//   pf_CliArguments_Tests profile_absolute   a relative --profile reaches the conductor as an absolute path
//   pf_CliArguments_Tests whole_numbers      a whole-number option that is not one is refused before anything is sent
#include "../../pf_Conductor_ControlApi.h"
#include "../../pf_Json.h"
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>
namespace pf_CliTestControlApi
{
enum class Autostart { Connected, Spawn, Suppressed };
constexpr const char* kErrorAmbiguous = "ambiguous";
constexpr const char* kErrorRunFailed = "run_failed";
struct Reply
{
    enum class Kind { Ok, Error };
    Kind kind = Kind::Ok;
    pf_JsonValue data;
    std::string errorCode;
    std::string errorMessage;
    pf_JsonValue errorDetail;
};
std::string pf_SentVerb;
pf_JsonValue pf_SentArgs;
int pf_Calls = 0;
std::string socketPath() { return "pf-cli-arguments-test"; }
bool ensureRuntimeDirectory(const std::string&, std::string&) { return true; }
Autostart autostartDecision(bool, bool) { return Autostart::Connected; }
class Client
{
public:
    static bool socketAnswers(const std::string&) { return true; }
    bool connect(const std::string&, std::string&) { return true; }
    bool call(const std::string& verb, const pf_JsonValue& args, Reply& out, std::vector<pf_JsonValue>* events, std::string&)
    {
        ++pf_Calls;
        pf_SentVerb = verb;
        pf_SentArgs = args;
        out = Reply();
        out.data = pf_JsonValue(pf_JsonValue::Object());
        if (events != nullptr) events->clear();
        return true;
    }
};
}
#define pf_ControlApi pf_CliTestControlApi
#define main pf_CliProgramMain
#include "../../pf_Cli.cpp"
#undef main
#undef pf_ControlApi
namespace
{
int g_Failures = 0;
void check(bool condition, const std::string& what)
{
    std::cout << (condition ? "  ok    " : "  FAIL  ") << what << "\n";
    if (!condition) ++g_Failures;
}
int run(std::vector<std::string> words, std::string& err)
{
    words.insert(words.begin(), "pf");
    words.push_back("--no-autostart");
    words.push_back("--socket");
    words.push_back("pf-cli-arguments-test");
    std::vector<char*> argv;
    for (std::string& w : words) argv.push_back(w.data());
    argv.push_back(nullptr);
    pf_CliTestControlApi::pf_Calls = 0;
    pf_CliTestControlApi::pf_SentArgs = pf_JsonValue(pf_JsonValue::Object());
    std::ostringstream out, error;
    std::streambuf* oldOut = std::cout.rdbuf(out.rdbuf());
    std::streambuf* oldErr = std::cerr.rdbuf(error.rdbuf());
    const int code = pf_CliProgramMain(static_cast<int>(words.size()), argv.data());
    std::cout.rdbuf(oldOut);
    std::cerr.rdbuf(oldErr);
    err = error.str();
    return code;
}
std::string sentString(const char* key)
{
    const pf_JsonValue* v = pf_CliTestControlApi::pf_SentArgs.find(key);
    std::string s;
    if (v != nullptr) (void)v->tryGetString(s);
    return s;
}
void caseProfileAbsolute()
{
    std::string err;
    const int code = run({"deploy", "plan", "radio_station@1", "--profile", "examples/radio_station/launcher.profile.json"}, err);
    const std::string sent = sentString("profile");
    std::cout << "      exit " << code << ", verb " << pf_CliTestControlApi::pf_SentVerb << ", profile " << sent << "\n";
    check(pf_CliTestControlApi::pf_Calls == 1, "the plan is asked of the conductor");
    check(sent == (std::filesystem::current_path() / "examples/radio_station/launcher.profile.json").string(),
          "the relative --profile reaches the conductor as the caller's absolute path");
}
void caseWholeNumbers()
{
    for (const char* bad : {"abc", "30s", "-5", "", "12x40"})
    {
        std::string err;
        const int code = run({"run", "radio_station@1", "--wait", bad}, err);
        check(code == 2 && pf_CliTestControlApi::pf_Calls == 0,
              std::string("--wait '") + bad + "' is refused as a usage error before anything is sent");
    }
    std::string err;
    int code = run({"campaign", "start", "radio_station@1", "--budget", "abc"}, err);
    check(code == 2 && pf_CliTestControlApi::pf_Calls == 0, "--budget 'abc' is refused before anything is sent");
    code = run({"run", "radio_station@1", "--wait", "30"}, err);
    const pf_JsonValue* wait = pf_CliTestControlApi::pf_SentArgs.find("wait");
    std::int64_t value = -1;
    check(code == 0 && wait != nullptr && wait->tryGetInt64(value) && value == 30, "--wait 30 reaches the conductor as 30");
}
}
int main(int argc, char** argv)
{
    const std::string which = (argc > 1) ? argv[1] : "";
    if (which == "profile_absolute") caseProfileAbsolute();
    else if (which == "whole_numbers") caseWholeNumbers();
    else
    {
        std::cout << "usage: pf_CliArguments_Tests profile_absolute|whole_numbers\n";
        return 2;
    }
    std::cout << (g_Failures == 0 ? "PASS" : "FAIL") << "\n";
    return g_Failures == 0 ? 0 : 1;
}
