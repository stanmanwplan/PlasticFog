//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_CliErrorOutput_Tests.cpp -- a failed control reply printed for a JSON client (pf ... --json) carries the reply's
// error code and message beside its detail, the reply's own code and message over any the detail carries; the exit
// code is unchanged and a success prints exactly its data. The front end's main() is compiled with a control client
// that supplies the replies.

#include "../../pf_Conductor_ControlApi.h"
#include "../../pf_Json.h"

#include <cstdint>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

// The control client supplies replies to the compiled front end without I/O.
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

Reply pf_Reply;

std::string socketPath() { return "pf-cli-output-test"; }
bool ensureRuntimeDirectory(const std::string&, std::string&) { return true; }
Autostart autostartDecision(bool, bool) { return Autostart::Connected; }

class Client
{
public:
    static bool socketAnswers(const std::string&) { return true; }
    bool connect(const std::string&, std::string&) { return true; }
    bool call(const std::string&, const pf_JsonValue&, Reply& pf_Output,
              std::vector<pf_JsonValue>* pf_Events, std::string&)
    {
        pf_Output = pf_Reply;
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

void pf_CheckReply(const char* pf_Name, const pf_CliTestControlApi::Reply& pf_Reply,
                   const pf_JsonValue& pf_Wanted, int pf_WantedExit)
{
    pf_CliTestControlApi::pf_Reply = pf_Reply;
    std::vector<std::string> pf_Words = {
        "pf", "run", "example", "--json", "--no-autostart", "--socket", "pf-cli-output-test"
    };
    std::vector<char*> pf_Argv;
    for (std::string& pf_Word : pf_Words) pf_Argv.push_back(pf_Word.data());
    pf_Argv.push_back(nullptr);

    std::ostringstream pf_Output;
    std::ostringstream pf_Error;
    std::streambuf* pf_OldOutput = std::cout.rdbuf(pf_Output.rdbuf());
    std::streambuf* pf_OldError = std::cerr.rdbuf(pf_Error.rdbuf());
    const int pf_Exit = pf_CliProgramMain(static_cast<int>(pf_Words.size()), pf_Argv.data());
    std::cout.rdbuf(pf_OldOutput);
    std::cerr.rdbuf(pf_OldError);

    const std::string pf_WantedText = pf_Wanted.dump(2) + "\n";
    if (pf_Exit != pf_WantedExit || pf_Output.str() != pf_WantedText
        || !pf_Error.str().empty())
    {
        ++pf_Failures;
        std::cerr << pf_Name << ": exit=" << pf_Exit
                  << " expected_exit=" << pf_WantedExit
                  << "\nactual=" << pf_Output.str()
                  << "expected=" << pf_WantedText
                  << "stderr=" << pf_Error.str() << "\n";
    }
}
}

int main()
{
    pf_CliTestControlApi::Reply pf_Reply;
    pf_Reply.errorCode = "run.failed";
    pf_Reply.errorMessage = "root campaign halted";
    pf_JsonValue::Object pf_Detail;
    pf_Detail["runId"] = pf_JsonValue(std::string("run-17"));
    pf_Detail["status"] = pf_JsonValue(std::string("halted"));
    pf_Detail["proofStatus"] = pf_JsonValue(std::string("none"));
    pf_Detail["exitCode"] = pf_JsonValue(static_cast<std::int64_t>(12));
    pf_Detail["final"] = pf_JsonValue(true);
    pf_Reply.errorDetail = pf_JsonValue(pf_Detail);
    pf_JsonValue::Object pf_Wanted = pf_Detail;
    pf_Wanted["errorCode"] = pf_JsonValue(pf_Reply.errorCode);
    pf_Wanted["errorMessage"] = pf_JsonValue(pf_Reply.errorMessage);
    pf_CheckReply("cancelled", pf_Reply, pf_JsonValue(pf_Wanted), 1);

    pf_Reply.errorCode = "results.unavailable";
    pf_Reply.errorMessage = "no final envelope";
    pf_Reply.errorDetail = pf_JsonValue(std::string("partial record retained"));
    pf_Wanted.clear();
    pf_Wanted["detail"] = pf_Reply.errorDetail;
    pf_Wanted["errorCode"] = pf_JsonValue(pf_Reply.errorCode);
    pf_Wanted["errorMessage"] = pf_JsonValue(pf_Reply.errorMessage);
    pf_CheckReply("primitive_detail", pf_Reply, pf_JsonValue(pf_Wanted), 1);

    pf_Reply.errorCode = pf_CliTestControlApi::kErrorAmbiguous;
    pf_Reply.errorMessage = "several revisions match";
    pf_Detail.clear();
    pf_Detail["candidateCount"] = pf_JsonValue(static_cast<std::int64_t>(2));
    pf_Reply.errorDetail = pf_JsonValue(pf_Detail);
    pf_Wanted = pf_Detail;
    pf_Wanted["errorCode"] = pf_JsonValue(pf_Reply.errorCode);
    pf_Wanted["errorMessage"] = pf_JsonValue(pf_Reply.errorMessage);
    pf_CheckReply("ambiguous", pf_Reply, pf_JsonValue(pf_Wanted), 4);

    pf_Detail["errorCode"] = pf_JsonValue(std::string("stale_code"));
    pf_Detail["errorMessage"] = pf_JsonValue(std::string("stale_message"));
    pf_Reply.errorDetail = pf_JsonValue(pf_Detail);
    pf_CheckReply("authoritative_error", pf_Reply, pf_JsonValue(pf_Wanted), 4);

    pf_Reply.kind = pf_CliTestControlApi::Reply::Kind::Ok;
    pf_Detail.clear();
    pf_Detail["status"] = pf_JsonValue(std::string("optimal"));
    pf_Detail["objective"] = pf_JsonValue(static_cast<std::int64_t>(0));
    pf_Detail["proofStatus"] = pf_JsonValue(std::string("proven"));
    pf_Detail["exitCode"] = pf_JsonValue(static_cast<std::int64_t>(0));
    pf_Reply.data = pf_JsonValue(pf_Detail);
    pf_CheckReply("success_unchanged", pf_Reply, pf_Reply.data, 0);

    return pf_Failures == 0 ? 0 : 1;
}
