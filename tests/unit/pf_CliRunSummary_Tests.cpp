//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_CliRunSummary_Tests.cpp -- what the front end prints for a run, and what it says about the conductor it reaches.
// The front end's main() is compiled with a control client that answers each verb from a table, without I/O.
//
//   run_summary        `pf run` prints the proof word beside the status; a run whose pf_App exited 10 (an answer, no
//                      proof) is printed as that answer and pf exits 10, never `run_failed`; a run that failed is
//                      printed with the reason its exit stands for and its log's path, and pf exits 1.
//   passthrough        an option that sets up a conductor (--domain, --inforepo-port, --app-dir, --run-root,
//                      --catalog-db) given while a conductor already answers is not applied: pf warns on stderr,
//                      naming the running conductor's own setting, and the verb still runs; a setting the conductor
//                      already has draws no warning; with none of them given the conductor is not asked, and a stop
//                      is never warned.

#include "../../pf_Conductor_ControlApi.h"
#include "../../pf_Json.h"

#include <cstdint>
#include <filesystem>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

// The control client answers each verb from a table; every call is recorded.
namespace pf_CliTestControlApi
{
enum class Autostart { Connected, Spawn, Suppressed };
constexpr const char* kErrorAmbiguous = "ambiguous";
constexpr const char* kErrorRunFailed = "run_failed";

struct Reply
{
    enum class Kind { Ok, Error };
    Kind kind = Kind::Error;
    pf_JsonValue data;
    std::string errorCode;
    std::string errorMessage;
    pf_JsonValue errorDetail;
};

std::map<std::string, Reply> pf_Replies;
std::vector<std::string> pf_Calls;
Autostart pf_Decision = Autostart::Connected;

std::string socketPath() { return "pf-cli-run-summary-test"; }
bool ensureRuntimeDirectory(const std::string&, std::string&) { return true; }
Autostart autostartDecision(bool, bool) { return pf_Decision; }

class Client
{
public:
    static bool socketAnswers(const std::string&) { return pf_Decision == Autostart::Connected; }
    bool connect(const std::string&, std::string&) { return true; }
    bool call(const std::string& pf_Verb, const pf_JsonValue&, Reply& pf_Output,
              std::vector<pf_JsonValue>* pf_Events, std::string&)
    {
        pf_Calls.push_back(pf_Verb);
        const auto pf_Found = pf_Replies.find(pf_Verb);
        pf_Output = (pf_Found != pf_Replies.end()) ? pf_Found->second : Reply();
        if (pf_Events != nullptr) pf_Events->clear();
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
int pf_Failures = 0;

struct pf_Ran
{
    int exit = -1;
    std::string out;
    std::string err;
};

pf_Ran pf_Run(std::vector<std::string> pf_Words)
{
    pf_CliTestControlApi::pf_Calls.clear();
    std::vector<char*> pf_Argv;
    for (std::string& pf_Word : pf_Words) pf_Argv.push_back(pf_Word.data());
    pf_Argv.push_back(nullptr);
    std::ostringstream pf_Output;
    std::ostringstream pf_Error;
    std::streambuf* pf_OldOutput = std::cout.rdbuf(pf_Output.rdbuf());
    std::streambuf* pf_OldError = std::cerr.rdbuf(pf_Error.rdbuf());
    pf_Ran pf_Result;
    pf_Result.exit = pf_CliProgramMain(static_cast<int>(pf_Words.size()), pf_Argv.data());
    std::cout.rdbuf(pf_OldOutput);
    std::cerr.rdbuf(pf_OldError);
    pf_Result.out = pf_Output.str();
    pf_Result.err = pf_Error.str();
    return pf_Result;
}

void pf_Expect(bool pf_Holds, const std::string& pf_What, const pf_Ran& pf_Result)
{
    if (pf_Holds)
    {
        std::cout << "PASS  " << pf_What << "\n";
        return;
    }
    ++pf_Failures;
    std::cout << "FAIL  " << pf_What << "\n  exit=" << pf_Result.exit << "\n  stdout:\n" << pf_Result.out
              << "  stderr:\n" << pf_Result.err << "\n";
}

bool pf_Has(const std::string& pf_Text, const std::string& pf_Part) { return pf_Text.find(pf_Part) != std::string::npos; }

pf_JsonValue pf_RunRecord(const std::string& pf_Status, const std::string& pf_Proof, std::int64_t pf_Exit)
{
    pf_JsonValue::Object pf_Run;
    pf_Run["runId"] = pf_JsonValue(std::string("radio.spawn-r1-7.1"));
    pf_Run["status"] = pf_JsonValue(pf_Status);
    if (!pf_Proof.empty()) pf_Run["proofStatus"] = pf_JsonValue(pf_Proof);
    pf_Run["exitCode"] = pf_JsonValue(pf_Exit);
    pf_Run["resultsPath"] = pf_JsonValue(std::string("/runs/radio.spawn-r1-7.1/results.json"));
    pf_Run["logPath"] = pf_JsonValue(std::string("/runs/radio.spawn-r1-7.1/pf_App.log"));
    pf_Run["correlationId"] = pf_JsonValue(std::string("radio|1|abc|10001|f00d"));
    return pf_JsonValue(pf_Run);
}

std::vector<std::string> pf_RunWords(bool pf_Json)
{
    std::vector<std::string> pf_Words = {"pf", "run", "radio.spawn@1", "--socket", "pf-cli-run-summary-test"};
    if (pf_Json) pf_Words.push_back("--json");
    return pf_Words;
}

void pf_RunSummary()
{
    using pf_CliTestControlApi::Reply;
    pf_CliTestControlApi::pf_Decision = pf_CliTestControlApi::Autostart::Connected;

    // A proven answer: the proof word stands beside the status; pf exits 0; no reason and no log line.
    Reply pf_Ok;
    pf_Ok.kind = Reply::Kind::Ok;
    pf_JsonValue pf_Proven = pf_RunRecord("optimal", "proven", 0);
    pf_Proven.asObject()["objective"] = pf_JsonValue(7.0);
    pf_Ok.data = pf_Proven;
    pf_CliTestControlApi::pf_Replies = {{"run.submit", pf_Ok}};
    pf_Ran pf_Result = pf_Run(pf_RunWords(false));
    pf_Expect(pf_Result.exit == 0 && pf_Has(pf_Result.out, "  status       optimal / proven\n")
                  && !pf_Has(pf_Result.out, "  reason") && !pf_Has(pf_Result.out, "  log ") && pf_Result.err.empty(),
              "a proven answer prints `optimal / proven` and exits 0", pf_Result);

    // An answer and no proof (pf_App exit 10): the conductor's reply is run_failed with the run as its detail; the
    // front end prints the answer -- `feasible / unproven`, what exit 10 means, the log -- and exits 10, naming no
    // failure.
    Reply pf_Unproven;
    pf_Unproven.errorCode = "run_failed";
    pf_Unproven.errorMessage = "pf_App exited 10";
    pf_JsonValue pf_Feasible = pf_RunRecord("feasible", "unproven", 10);
    pf_Feasible.asObject()["objective"] = pf_JsonValue(7.0);
    pf_Unproven.errorDetail = pf_Feasible;
    pf_CliTestControlApi::pf_Replies = {{"run.submit", pf_Unproven}};
    pf_Result = pf_Run(pf_RunWords(false));
    pf_Expect(pf_Result.exit == 10 && pf_Has(pf_Result.out, "run radio.spawn-r1-7.1\n")
                  && pf_Has(pf_Result.out, "  status       feasible / unproven\n")
                  && pf_Has(pf_Result.out, "  objective    7.0\n") && pf_Has(pf_Result.out, "  exit         10\n")
                  && pf_Has(pf_Result.out, "  reason       the solve ended without a proof: feasible, or a limit")
                  && pf_Has(pf_Result.out, "  log          /runs/radio.spawn-r1-7.1/pf_App.log\n")
                  && !pf_Has(pf_Result.out + pf_Result.err, "run_failed"),
              "an answer without a proof (exit 10) is printed as `feasible / unproven`, never run_failed, and pf "
              "exits 10", pf_Result);
    pf_Result = pf_Run(pf_RunWords(true));
    pf_Expect(pf_Result.exit == 10 && pf_Has(pf_Result.out, "\"proofStatus\": \"unproven\""),
              "the same run under --json prints the reply and exits 10", pf_Result);

    // A failed run: the summary names the reason its exit stands for and the log's path; the failure line stays on
    // stderr; pf exits 1.
    Reply pf_Failed;
    pf_Failed.errorCode = "run_failed";
    pf_Failed.errorMessage = "pf_App exited 3";
    pf_Failed.errorDetail = pf_RunRecord("no_envelope", "", 3);
    pf_CliTestControlApi::pf_Replies = {{"run.submit", pf_Failed}};
    pf_Result = pf_Run(pf_RunWords(false));
    pf_Expect(pf_Result.exit == 1 && pf_Has(pf_Result.out, "  status       no_envelope\n")
                  && pf_Has(pf_Result.out, "  reason       no result arrived within the results window\n")
                  && pf_Has(pf_Result.out, "  log          /runs/radio.spawn-r1-7.1/pf_App.log\n")
                  && pf_Has(pf_Result.err, "pf: run_failed: pf_App exited 3\n"),
              "a failed run (exit 3) prints its reason and its log's path without --json, and pf exits 1", pf_Result);

    // A run the conductor ended itself: the reason is the conductor's own message, not the signal's number.
    Reply pf_Killed;
    pf_Killed.errorCode = "run_failed";
    pf_Killed.errorMessage = "pf_App exited 143 (the child exceeded the conductor's deadline of 65s and was terminated)";
    pf_JsonValue pf_Late = pf_RunRecord("deadline_exceeded", "", 143);
    pf_Late.asObject()["timedOut"] = pf_JsonValue(true);
    pf_Killed.errorDetail = pf_Late;
    pf_CliTestControlApi::pf_Replies = {{"run.submit", pf_Killed}};
    pf_Result = pf_Run(pf_RunWords(false));
    pf_Expect(pf_Result.exit == 1
                  && pf_Has(pf_Result.out, "  reason       pf_App exited 143 (the child exceeded the conductor's deadline")
                  && pf_Has(pf_Result.out, "  log          /runs/radio.spawn-r1-7.1/pf_App.log\n"),
              "a run past the conductor's deadline names the conductor's reason and the log", pf_Result);
}

pf_JsonValue pf_PingData(bool pf_WithRunRoot)
{
    pf_JsonValue::Object pf_Data;
    pf_Data["pong"] = pf_JsonValue(true);
    pf_Data["pid"] = pf_JsonValue(static_cast<std::int64_t>(4242));
    pf_Data["catalog"] = pf_JsonValue(std::string("/home/op/.plasticfog/catalog.sqlite"));
    pf_Data["appDir"] = pf_JsonValue((std::filesystem::current_path() / "stage" / "app").lexically_normal().string());
    if (pf_WithRunRoot) pf_Data["runRoot"] = pf_JsonValue(std::string("/home/op/.plasticfog/runs"));
    pf_Data["domain"] = pf_JsonValue(static_cast<std::int64_t>(440));
    pf_Data["inforepoPort"] = pf_JsonValue(static_cast<std::int64_t>(0));
    return pf_JsonValue(pf_Data);
}

std::vector<std::string> pf_StatusWords(const std::vector<std::string>& pf_Options)
{
    std::vector<std::string> pf_Words = {"pf", "status", "--socket", "pf-cli-run-summary-test"};
    pf_Words.insert(pf_Words.end(), pf_Options.begin(), pf_Options.end());
    return pf_Words;
}

void pf_PassThrough()
{
    using pf_CliTestControlApi::Reply;
    pf_CliTestControlApi::pf_Decision = pf_CliTestControlApi::Autostart::Connected;
    Reply pf_Ping;
    pf_Ping.kind = Reply::Kind::Ok;
    pf_Ping.data = pf_PingData(true);
    Reply pf_Status;
    pf_Status.kind = Reply::Kind::Ok;
    pf_JsonValue::Object pf_StatusData;
    pf_StatusData["runs"] = pf_JsonValue(pf_JsonValue::Array());
    pf_Status.data = pf_JsonValue(pf_StatusData);
    Reply pf_Stop;
    pf_Stop.kind = Reply::Kind::Ok;
    pf_JsonValue::Object pf_StopData;
    pf_StopData["stopping"] = pf_JsonValue(true);
    pf_Stop.data = pf_JsonValue(pf_StopData);
    pf_CliTestControlApi::pf_Replies = {{"ping", pf_Ping}, {"run.status", pf_Status}, {"conductor.stop", pf_Stop}};
    const std::vector<std::string> pf_PingThenStatus = {"ping", "run.status"};
    const std::vector<std::string> pf_StatusOnly = {"run.status"};

    // Two settings that differ: each is named with the running conductor's own, then how to start one with them;
    // the verb still runs and pf exits as the verb does.
    pf_Ran pf_Result = pf_Run(pf_StatusWords({"--domain", "41", "--run-root", "/srv/pf/runs"}));
    pf_Expect(pf_Result.exit == 0 && pf_CliTestControlApi::pf_Calls == pf_PingThenStatus
                  && pf_Has(pf_Result.err, "pf: warning: --domain 41 is not applied: the conductor already answering on "
                                           "pf-cli-run-summary-test has domain 440\n")
                  && pf_Has(pf_Result.err, "pf: warning: --run-root /srv/pf/runs is not applied: the conductor already "
                                           "answering on pf-cli-run-summary-test has run root /home/op/.plasticfog/runs\n")
                  && pf_Has(pf_Result.err, "act only when pf starts the conductor; 'pf conductor stop' ends the running one"),
              "--domain and --run-root that differ are each named with the running conductor's setting", pf_Result);

    // A setting the conductor does not state: named as such.
    pf_Result = pf_Run(pf_StatusWords({"--inforepo-port", "12540"}));
    pf_Expect(pf_Result.exit == 0
                  && pf_Has(pf_Result.err, "--inforepo-port 12540 is not applied: the conductor already answering on "
                                           "pf-cli-run-summary-test states no InfoRepo port\n"),
              "--inforepo-port given to a conductor that states none is named so", pf_Result);

    // Settings the conductor already has, in other spellings (a relative path, a leading zero): no warning.
    pf_Result = pf_Run(pf_StatusWords({"--domain", "0440", "--app-dir", "./stage/../stage/app",
                                       "--catalog-db", "/home/op/.plasticfog//catalog.sqlite"}));
    pf_Expect(pf_Result.exit == 0 && pf_Result.err.empty() && pf_CliTestControlApi::pf_Calls == pf_PingThenStatus,
              "settings the running conductor already has draw no warning", pf_Result);

    // A conductor that does not state a setting in its ping keeps its own: the option is still named.
    pf_CliTestControlApi::pf_Replies["ping"].data = pf_PingData(false);
    pf_Result = pf_Run(pf_StatusWords({"--run-root", "/srv/pf/runs"}));
    pf_Expect(pf_Result.exit == 0
                  && pf_Has(pf_Result.err, "--run-root /srv/pf/runs is not applied: the conductor already answering on "
                                           "pf-cli-run-summary-test keeps its own run root\n"),
              "a setting the conductor's ping does not state is named as kept", pf_Result);
    pf_CliTestControlApi::pf_Replies["ping"].data = pf_PingData(true);

    // None given: the conductor is not asked.
    pf_Result = pf_Run(pf_StatusWords({}));
    pf_Expect(pf_Result.exit == 0 && pf_Result.err.empty() && pf_CliTestControlApi::pf_Calls == pf_StatusOnly,
              "with no conductor option given, pf asks nothing more and warns of nothing", pf_Result);

    // A stop is never warned: it ends the conductor the options were for.
    pf_Result = pf_Run({"pf", "conductor", "stop", "--socket", "pf-cli-run-summary-test", "--domain", "41"});
    pf_Expect(pf_Result.exit == 0 && pf_Result.err.empty()
                  && pf_CliTestControlApi::pf_Calls == std::vector<std::string>{"conductor.stop"},
              "`pf conductor stop` given a conductor option warns of nothing", pf_Result);
}
}

int main(int argc, char** argv)
{
    const std::string pf_Case = (argc > 1) ? argv[1] : std::string();
    if (pf_Case == "run_summary") pf_RunSummary();
    else if (pf_Case == "passthrough") pf_PassThrough();
    else
    {
        std::cerr << "usage: pf_CliRunSummary_Tests run_summary|passthrough\n";
        return 2;
    }
    std::cout << (pf_Failures == 0 ? "ALL PASS" : "FAILURES") << "\n";
    return pf_Failures == 0 ? 0 : 1;
}
