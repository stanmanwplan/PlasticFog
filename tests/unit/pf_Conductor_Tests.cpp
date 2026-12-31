//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// THE CONDUCTOR'S UNIT SUITE.
//
// What is asserted here is the CONTROL PLANE, not the runtime: framing, the
// verb table, the error vocabulary, single-instance locking with stale
// detection, the autostart rule, and the capabilities document.  None of it
// needs DDS, a constellation, or a catalog in $HOME.
//
// Three disciplines, each of them deliberate:
//
//   NOTHING TOUCHES $HOME.  Every path used here is under
//   temp_directory_path()/pf_conductor_tests_<pid>, and PF_CONDUCTOR_SOCK and
//   PF_CATALOG_DB are OVERWRITTEN at the top of main -- not merely read --
//   so a mistaken pathless call could not land in a real installation.
//
//   THE SOCKET TESTS USE A REAL SOCKET.  A protocol tested only through
//   in-process function calls is a protocol whose framing has never been
//   exercised.  A forked child serves; the parent is an ordinary client.
//
//   THE LOCK IS TESTED AGAINST A DEAD PROCESS, not against a mocked one.  A
//   child acquires the lock and is SIGKILLed, which is exactly the state that
//   leaves a lock file naming a pid that is gone.

#include "tests/unit/pf_TestKill.h"
#include "pf_Clock.h"
#include "pf_Conductor.h"
#include "pf_Conductor_ControlApi.h"
#include "pf_Conductor_Child.h"
#include "pf_Json.h"
#include "pf_ProblemInput.h"
#include "tests/unit/pf_TestSleep.h"

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

namespace
{

int g_Checks = 0;
int g_Failures = 0;

void check(bool condition, const std::string& what)
{
    ++g_Checks;
    if (condition)
    {
        std::cout << "ok    " << what << "\n";
        return;
    }
    ++g_Failures;
    std::cout << "FAIL  " << what << "\n";
}

void checkEqual(const std::string& actual, const std::string& expected, const std::string& what)
{
    ++g_Checks;
    if (actual == expected)
    {
        std::cout << "ok    " << what << "\n";
        return;
    }
    ++g_Failures;
    std::cout << "FAIL  " << what << "\n"
              << "        expected: " << expected << "\n"
              << "        actual  : " << actual << "\n";
}

std::filesystem::path g_Scratch;

std::filesystem::path scratch(const std::string& relative)
{
    const std::filesystem::path path = g_Scratch / relative;
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    return path;
}

std::string requestLine(const std::string& verb, const std::string& argsJson, int version = 1)
{
    return "{\"v\":" + std::to_string(version) + ",\"id\":7,\"verb\":\"" + verb +
           "\",\"args\":" + argsJson + "}";
}

pf_JsonValue parseOne(const std::string& line)
{
    pf_JsonValue value;
    pf_Json::parse(line, value);
    return value;
}

std::string stringAt(const pf_JsonValue& value, const std::string& pointer)
{
    const pf_JsonValue* found = value.findPointer(pointer);
    if (found == nullptr) return std::string();
    if (found->isString()) return found->asString();
    return found->dump(-1);
}

//==========================================================================
// 1 -- Framing
//==========================================================================

void testFraming()
{
    std::cout << "\n-- framing --\n";

    // ONE OBJECT PER LINE, and the line ends with exactly one newline.  Both
    // halves matter: a reader that splits on '\n' has to be able to trust it.
    const std::string ok = pf_ControlApi::encodeOk(pf_JsonValue(std::int64_t(7)), pf_JsonValue::object());
    check(!ok.empty() && ok.back() == '\n', "framing: a reply ends with a newline");
    check(ok.find('\n') == ok.size() - 1U, "framing: a reply carries exactly one newline");
    check(ok.find("\"ok\":true") != std::string::npos, "framing: an ok reply says ok:true");

    pf_ControlApi::Request request;
    std::string code;
    std::string message;

    check(
        pf_ControlApi::decodeRequest(requestLine("ping", "{}"), request, code, message),
        "framing: a well-formed request decodes");
    checkEqual(request.verb, "ping", "framing: the verb survives the round trip");
    check(request.version == 1, "framing: the version survives the round trip");
    check(request.args.isObject(), "framing: absent args decode as an empty object");

    // THE ID IS ECHOED BYTE FOR BYTE, whatever type it had.  A server that
    // normalised a client's correlation token would break the client's ability
    // to match a reply to its request.
    check(
        pf_ControlApi::decodeRequest(
            "{\"v\":1,\"id\":\"abc-123\",\"verb\":\"ping\"}", request, code, message),
        "framing: a string id decodes");
    const std::string echoed =
        pf_ControlApi::encodeError(request.id, "x", "y");
    check(
        echoed.find("\"id\":\"abc-123\"") != std::string::npos,
        "framing: a string id is echoed as a string");

    check(
        !pf_ControlApi::decodeRequest("not json", request, code, message),
        "framing: a non-JSON line is refused");
    checkEqual(code, pf_ControlApi::kErrorBadRequest, "framing: a non-JSON line is bad_request");

    check(
        !pf_ControlApi::decodeRequest("{\"v\":1,\"id\":1}", request, code, message),
        "framing: a request with no verb is refused");
    checkEqual(code, pf_ControlApi::kErrorBadRequest, "framing: a verbless request is bad_request");

    check(
        !pf_ControlApi::decodeRequest(requestLine("ping", "{}", 2), request, code, message),
        "framing: protocol version 2 is refused");
    checkEqual(
        code, pf_ControlApi::kErrorVersionMismatch, "framing: a wrong version is version_mismatch");

    check(
        !pf_ControlApi::decodeRequest("{\"id\":1,\"verb\":\"ping\"}", request, code, message),
        "framing: an absent version is refused");
    checkEqual(
        code, pf_ControlApi::kErrorVersionMismatch, "framing: an absent version is version_mismatch");

    // The id is recovered even from a request that is otherwise rejected --
    // a client whose request failed still has to match the failure to it.
    check(
        request.id.isSignedInteger() || request.id.isUnsignedInteger(),
        "framing: the id is recovered from a rejected request");

    check(
        !pf_ControlApi::decodeRequest(
            "{\"v\":1,\"id\":1,\"verb\":\"ping\",\"args\":3}", request, code, message),
        "framing: non-object args are refused");

    // Replies decode too, which is what the CLI does with them.
    pf_ControlApi::Reply reply;
    std::string error;
    check(
        pf_ControlApi::decodeReply(
            pf_ControlApi::encodeEvent(pf_JsonValue(std::int64_t(1)), pf_JsonValue::object()),
            reply,
            error),
        "framing: an event line decodes");
    check(reply.kind == pf_ControlApi::Reply::Kind::Event, "framing: an event decodes as an event");

    check(
        pf_ControlApi::decodeReply(
            pf_ControlApi::encodeDone(pf_JsonValue(std::int64_t(1))), reply, error),
        "framing: a done line decodes");
    check(reply.done, "framing: a done line sets done");

    check(
        pf_ControlApi::decodeReply(
            pf_ControlApi::encodeError(pf_JsonValue(std::int64_t(1)), "not_found", "nope"),
            reply,
            error),
        "framing: an error line decodes");
    check(reply.kind == pf_ControlApi::Reply::Kind::Error, "framing: an error decodes as an error");
    checkEqual(reply.errorCode, "not_found", "framing: the error code survives");

    // An error detail may add fields but may never rewrite the two the
    // protocol owns.
    pf_JsonValue::Object detail;
    detail.emplace("code", pf_JsonValue(std::string("hijacked")));
    detail.emplace("candidates", pf_JsonValue(pf_JsonValue::Array{}));
    const std::string guarded = pf_ControlApi::encodeError(
        pf_JsonValue(std::int64_t(1)), "ambiguous", "two", pf_JsonValue(std::move(detail)));
    check(
        guarded.find("\"code\":\"ambiguous\"") != std::string::npos &&
            guarded.find("hijacked") == std::string::npos,
        "framing: an error detail cannot overwrite code or message");
    check(
        guarded.find("\"candidates\"") != std::string::npos,
        "framing: an error detail adds its own fields");
}

//==========================================================================
// 2 -- The verb table, driven through the dispatcher
//==========================================================================

void testVerbTable()
{
    std::cout << "\n-- the verb table --\n";

    check(pf_ControlApi::isKnownVerb("ping"), "verbs: ping is known");
    check(pf_ControlApi::isKnownVerb("run.submit"), "verbs: run.submit is known");
    // deploy.* IS IMPLEMENTED: the cases below assert its four verbs are known
    // and the prefix is not deferred -- the retirement is proved rather
    // than merely no longer contradicted, which is the rule
    // workbench_contract.md states for every entry of the ratchet.
    // deploy.apply stays here as the TYPO control: a verb inside an
    // implemented prefix that is still not a verb.
    check(!pf_ControlApi::isKnownVerb("deploy.apply"), "verbs: deploy.apply is not known");
    check(pf_ControlApi::isKnownVerb("deploy.plan"), "verbs: deploy.plan IS known");
    check(pf_ControlApi::isKnownVerb("deploy.start"), "verbs: deploy.start IS known");
    check(pf_ControlApi::isKnownVerb("deploy.status"), "verbs: deploy.status IS known");
    check(pf_ControlApi::isKnownVerb("deploy.stop"), "verbs: deploy.stop IS known");
    check(!pf_ControlApi::isDeferredVerb("deploy.apply"),
          "verbs: deploy.* is not deferred: the prefix is implemented");
    // results.* and logs.* are implemented, so they are off the deferred list
    // as deploy.* is, and the assertion is STRICTLY SHARP: it asserts the
    // verbs are KNOWN as well as that the prefixes are not deferred, not the
    // deferred predicate alone.
    check(pf_ControlApi::isKnownVerb("results.query"), "verbs: results.query IS known");
    check(pf_ControlApi::isKnownVerb("results.follow"), "verbs: results.follow IS known");
    check(pf_ControlApi::isKnownVerb("logs.tail"), "verbs: logs.tail IS known");
    check(pf_ControlApi::isKnownVerb("campaign.start"), "verbs: campaign.start IS known");
    check(pf_ControlApi::isKnownVerb("campaign.status"), "verbs: campaign.status IS known");
    check(!pf_ControlApi::isDeferredVerb("results.stream"),
          "verbs: results.* is not deferred: the prefix is implemented");
    check(!pf_ControlApi::isDeferredVerb("logs.tail"),
          "verbs: logs.* is not deferred: the prefix is implemented");
    check(!pf_ControlApi::isDeferredVerb("spec.import"), "verbs: spec.* is not deferred");

    // AND THE LIST IS EMPTY, which is a stronger statement than any
    // non-empty list can make: this build defers no verb it has named.
    check(
        pf_ControlApi::deferredVerbPrefixes().empty(),
        "verbs: the deferred-prefix list is EMPTY -- nothing is named and unimplemented");
    check(pf_ControlApi::isKnownVerb("promptpack.build"),
          "verbs: promptpack.build IS known");
    check(!pf_ControlApi::isDeferredVerb("promptpack.build"),
          "verbs: promptpack.* is not a deferred prefix -- it is named and implemented "
          "together");
    check(pf_ControlApi::isKnownVerb("deploy.restart"), "verbs: deploy.restart IS known");
    checkEqual(
        std::to_string(pf_ControlApi::knownVerbs().size()),
        "23",
        "verbs: v1 answers twenty-three verbs (twelve core verbs, four deploy.*, five "
        "campaign.*/results.*/logs.*, promptpack.build and deploy.restart)");

    pf_Conductor conductor;

    // UNKNOWN VERB.  A typo and a deferred verb get the SAME code; only the
    // message differs.  A verb not yet implemented is not a verb this build
    // half-implements.
    {
        const pf_JsonValue reply = parseOne(conductor.answer(requestLine("nonsense", "{}")));
        checkEqual(stringAt(reply, "/error/code"), "unknown_verb", "dispatch: a typo is unknown_verb");
        check(stringAt(reply, "/ok") == "false", "dispatch: an unknown verb is not ok");
        check(
            reply.findPointer("/error/verbs") != nullptr,
            "dispatch: an unknown verb is answered with the verb table");
    }
    {
        const pf_JsonValue reply = parseOne(conductor.answer(requestLine("deploy.apply", "{}")));
        checkEqual(
            stringAt(reply, "/error/code"),
            "unknown_verb",
            "dispatch: deploy.apply is unknown_verb, exactly as a typo is");
        // deploy.apply is an ordinary typo inside an implemented prefix, so
        // its message is the plain typo message and names no pass that would
        // add the verb.
        check(
            stringAt(reply, "/error/message").find("W3") == std::string::npos,
            "dispatch: the message does not name W3: deploy.* is implemented");
        check(
            stringAt(reply, "/error/message").find("not one this conductor answers") !=
                std::string::npos,
            "dispatch: deploy.apply now gets the PLAIN typo message, not a deferral");
    }
    {
        // 'results.stream' is a TYPO -- the implemented verbs are
        // results.query and results.follow -- so it gets the plain typo
        // message, as deploy.apply does: the code is unknown_verb and the
        // message names no pass.
        const pf_JsonValue reply = parseOne(conductor.answer(requestLine("results.stream", "{}")));
        checkEqual(
            stringAt(reply, "/error/code"), "unknown_verb", "dispatch: a results.* typo is unknown_verb");
        check(
            stringAt(reply, "/error/message").find("W4") == std::string::npos,
            "dispatch: the message does not name W4: results.* is implemented");
        check(
            stringAt(reply, "/error/message").find("not one this conductor answers") !=
                std::string::npos,
            "dispatch: results.stream now gets the PLAIN typo message, not a deferral");
    }
    {
        // logs.tail is IMPLEMENTED, so it no longer answers unknown_verb at
        // all.  With no deployment there are no captured streams, and the
        // conductor says exactly that rather than answering with nothing.
        const pf_JsonValue reply = parseOne(conductor.answer(requestLine("logs.tail", "{}")));
        checkEqual(
            stringAt(reply, "/error/code"),
            "not_found",
            "dispatch: logs.tail is IMPLEMENTED -- with no deployment it answers not_found, "
            "never unknown_verb");
        check(
            stringAt(reply, "/error/message").find("captured no service streams") !=
                std::string::npos,
            "dispatch: and it SAYS there are no captured streams rather than returning an "
            "empty log");
    }

    // Version mismatch never reaches the verb at all.
    {
        const pf_JsonValue reply = parseOne(conductor.answer(requestLine("ping", "{}", 9)));
        checkEqual(
            stringAt(reply, "/error/code"),
            "version_mismatch",
            "dispatch: a wrong version is decided before the verb");
    }

    // ping answers without a catalog and without a constellation.
    {
        const pf_JsonValue reply = parseOne(conductor.answer(requestLine("ping", "{}")));
        checkEqual(stringAt(reply, "/ok"), "true", "dispatch: ping answers ok");
        checkEqual(stringAt(reply, "/data/pong"), "true", "dispatch: ping answers pong");
        checkEqual(stringAt(reply, "/id"), "7", "dispatch: the id is echoed");
    }

    // The run verbs REFUSE rather than misbehave when no constellation is
    // configured.  "unavailable" is a different fact from "it failed".
    {
        const pf_JsonValue reply =
            parseOne(conductor.answer(requestLine("run.submit", "{\"ref\":\"x@1\"}")));
        checkEqual(
            stringAt(reply, "/error/code"),
            "unavailable",
            "dispatch: run.submit without --app-dir is unavailable");
    }
    {
        const pf_JsonValue reply =
            parseOne(conductor.answer(requestLine("run.command", "{\"verb\":\"stop\"}")));
        checkEqual(
            stringAt(reply, "/error/code"),
            "unavailable",
            "dispatch: run.command without --app-dir is unavailable");
    }
    {
        const pf_JsonValue reply =
            parseOne(conductor.answer(requestLine("run.command", "{\"verb\":\"explode\"}")));
        check(
            stringAt(reply, "/error/code") == "unavailable" ||
                stringAt(reply, "/error/code") == "bad_request",
            "dispatch: an unsupported command verb is refused");
    }

    // run.status is answerable with nothing configured: zero runs is an answer.
    {
        const pf_JsonValue reply = parseOne(conductor.answer(requestLine("run.status", "{}")));
        checkEqual(stringAt(reply, "/data/runCount"), "0", "dispatch: run.status reports zero runs");
        checkEqual(
            stringAt(reply, "/data/persistent"),
            "false",
            "dispatch: run.status states that records are not persisted (the store's pf_run rows are a separate record)");
    }
}

//==========================================================================
// 3 -- Capabilities
//==========================================================================

void testCapabilities()
{
    std::cout << "\n-- capabilities --\n";

    const pf_JsonValue first = pf_ControlApi::capabilitiesDocument();
    const pf_JsonValue second = pf_ControlApi::capabilitiesDocument();

    // BYTE STABILITY ACROSS TWO INVOCATIONS is asserted on the bytes, not on
    // the value: equality of two pf_JsonValues would pass even if the
    // serializer were non-deterministic.
    checkEqual(first.dump(2), second.dump(2), "capabilities: two invocations are byte-identical");

    checkEqual(
        stringAt(first, "/schema"),
        "pf.problem_definition.v1",
        "capabilities: the schema is pf.problem_definition.v1");
    checkEqual(stringAt(first, "/frontends/0"), "zimpl", "capabilities: the frontend is zimpl");
    checkEqual(
        stringAt(first, "/coordinationMethods/0"),
        "dantzig_wolfe",
        "capabilities: dantzig_wolfe is a coordination method");
    checkEqual(
        stringAt(first, "/coordinationMethods/1"),
        "benders",
        "capabilities: benders is a coordination method");
    checkEqual(stringAt(first, "/updates"), "true", "capabilities: updates execute");
    checkEqual(stringAt(first, "/commands"), "true", "capabilities: commands execute");

    // THE RATCHET, AS THE DOCUMENT REPORTS IT.  Each of these is pinned
    // against docs/design/workbench_contract.md section 3, so a document that
    // started claiming a refused capability fails here rather than in a lane.
    //
    // The expectations below are derived from the same two sources the document
    // is derived from, never kept by hand: a hand-kept expectation compared
    // with a hand-kept document agrees with it forever, stale or not. They
    // assert three facts: the role constraint (highs is executable and still illegal at a
    // priceMaster), the codec/registry split (dip executable with no backend
    // entry), and that `retiringPass` appears on refused engines and nowhere
    // else.
    checkEqual(
        stringAt(first, "/engineBackendView"),
        "registry",
        "capabilities: the engine list was SOURCED -- engineBackendView is 'registry'");

    const pf_JsonValue* engines = first.find("engines");
    check(engines != nullptr && engines->isArray(), "capabilities: engines is a list");
    int executableCount = 0;
    int refusedCount = 0;
    int strayRetiringPass = 0;
    int registeredBackends = 0;
    bool cuoptExecutable = false;
    if (engines != nullptr && engines->isArray())
    {
        for (const pf_JsonValue& engine : engines->asArray())
        {
            const bool executable = engine.find("executable")->asBoolean();
            if (executable) ++executableCount;
            else ++refusedCount;

            // A retiringPass on an EXECUTABLE engine is exactly the state this
            // pass exists to make impossible: a pass name annotating a refusal
            // that no longer exists.
            if (executable && engine.find("retiringPass") != nullptr) ++strayRetiringPass;

            const std::string name = engine.find("name")->asString();
            const pf_JsonValue* backend = engine.find("backend");
            const bool registered =
                backend != nullptr && backend->find("registered") != nullptr &&
                backend->find("registered")->asBoolean();
            if (registered) ++registeredBackends;

            if (name == "highs")
            {
                check(executable, "capabilities: highs IS executable");
                checkEqual(
                    stringAt(engine, "/roles/0"),
                    "priceSubproblem",
                    "capabilities: highs's first legal role is priceSubproblem");
                check(
                    stringAt(engine, "/roles/0") != "priceMaster" &&
                        stringAt(engine, "/roles/1") != "priceMaster" &&
                        stringAt(engine, "/roles/2") != "priceMaster",
                    "capabilities: highs is NOT legal at a priceMaster -- dip is pinned "
                    "there, and executable is a different fact from legal-at-a-role");
                check(registered, "capabilities: highs has a backend registry entry");
            }
            if (name == "cuopt")
            {
                // cuopt is REGISTERED and its executability
                // PROBE-CONDITIONAL.  This block asserts the
                // machine-independent invariants and records the probe's
                // answer for the count checks below, so the suite is green on
                // a machine without cuOpt and stays green after the
                // supervised smoke installs it.
                cuoptExecutable = executable;
                check(registered,
                      "capabilities: cuopt HAS a backend registry entry");
                const pf_JsonValue* caps = engine.find("backend")->find("caps");
                const pf_JsonValue* dualRays =
                    caps != nullptr ? caps->find("dualRays") : nullptr;
                const pf_JsonValue* mip =
                    caps != nullptr ? caps->find("mip") : nullptr;
                check(dualRays != nullptr && !dualRays->asBoolean(),
                      "capabilities: cuopt caps say dualRays false -- the "
                      "ray rule's input");
                check(mip != nullptr && !mip->asBoolean(),
                      "capabilities: cuopt caps say mip false -- the MIP-beta "
                      "refusal's input");
                if (!executable)
                    checkEqual(
                        stringAt(engine, "/retiringPass"),
                        "E3",
                        "capabilities: a probe-refused cuopt carries its "
                        "retiringPass annotation");
            }
            if (name == "dip")
            {
                check(executable, "capabilities: dip is executable");
                check(
                    !registered,
                    "capabilities: dip has NO backend registry entry -- it is a "
                    "decomposition COORDINATOR, not an engine, and the two sources were "
                    "therefore read separately rather than one inferred from the other");
                checkEqual(
                    stringAt(engine, "/roles/0"),
                    "priceMaster",
                    "capabilities: dip is legal at priceMaster");
            }
            if (name == "cbc" || name == "clp" || name == "symphony")
            {
                check(executable, "capabilities: " + name + " is executable");
                check(registered, "capabilities: " + name + " has a backend registry entry");
            }
        }
    }
    // cuopt's executability is PROBE-CONDITIONAL, so the two counts that depend on it
    // are derived from cuopt's own answer above.
    checkEqual(std::to_string(executableCount), cuoptExecutable ? "6" : "5",
               "capabilities: every engine executes except a probe-refused cuopt");
    checkEqual(std::to_string(refusedCount), cuoptExecutable ? "0" : "1",
               "capabilities: cuopt is the only engine the probe may refuse");
    checkEqual(std::to_string(strayRetiringPass), "0",
               "capabilities: NO executable engine carries a retiringPass");
    checkEqual(std::to_string(registeredBackends), "5",
               "capabilities: five engines have a backend entry -- dip is the "
               "one that does not, by design (a COORDINATOR, not an engine)");
    checkEqual(
        stringAt(first, "/placementModes/executable/0"),
        "explicit",
        "capabilities: explicit placement executes");
    // These two pin the RETIREMENT of the spawn and auto refusals, which the
    // lanes wb-spawn, wb-discover and wb-auto run.  The document REPORTS the ratchet, so when the
    // ratchet moves the document moves with it or it starts lying -- and the
    // pair below is what makes that a test failure rather than a review.
    checkEqual(
        stringAt(first, "/placementModes/executable/2"),
        "spawn",
        "capabilities: spawn placement EXECUTES");
    checkEqual(
        stringAt(first, "/placementModes/executable/3"),
        "auto",
        "capabilities: auto placement EXECUTES");
    checkEqual(
        stringAt(first, "/placementModes/refused/0"),
        "",
        "capabilities: NO placement mode is refused any more");
    checkEqual(
        stringAt(first, "/runSpecModes/executable/0"), "once", "capabilities: runSpec once executes");
    // counted, continuous and interval are executable: the check is on the
    // EXECUTABLE list and on the refused list being EMPTY, not on a first
    // refused entry, which any refusal at all would satisfy.
    checkEqual(
        stringAt(first, "/runSpecModes/executable/1"),
        "counted",
        "capabilities: runSpec counted EXECUTES");
    checkEqual(
        stringAt(first, "/runSpecModes/executable/2"),
        "continuous",
        "capabilities: runSpec continuous EXECUTES");
    checkEqual(
        stringAt(first, "/runSpecModes/executable/3"),
        "interval",
        "capabilities: runSpec interval EXECUTES");
    check(
        first.findPointer("/runSpecModes/refused/0") == nullptr,
        "capabilities: NO runSpec mode is refused any more");
    check(
        first.findPointer("/runSpecModes/executable/4") == nullptr,
        "capabilities: and the executable list is exactly those four -- cron and "
        "event_triggered are not spellable, so they are neither");

    // The observability ratchet, as the document reports it.
    checkEqual(
        stringAt(first, "/logDisplayModes/executable/0"),
        "none",
        "capabilities: log display 'none' executes and is the default");
    check(
        first.findPointer("/logDisplayModes/refused/0") == nullptr,
        "capabilities: NO log display mode is refused");
    checkEqual(
        stringAt(first, "/solverKinds/refused/0"), "gpu", "capabilities: kind gpu is refused");

    // Through the dispatcher, the answer is the same document.
    pf_Conductor conductor;
    const pf_JsonValue reply = parseOne(conductor.answer(requestLine("capabilities", "{}")));
    checkEqual(
        reply.findPointer("/data")->dump(2),
        first.dump(2),
        "capabilities: the verb answers exactly the document");
}

//==========================================================================
// 4 -- Autostart
//==========================================================================

void testAutostart()
{
    std::cout << "\n-- autostart --\n";

    check(
        pf_ControlApi::autostartDecision(true, false) == pf_ControlApi::Autostart::Connect,
        "autostart: a live socket is connected to");
    check(
        pf_ControlApi::autostartDecision(true, true) == pf_ControlApi::Autostart::Connect,
        "autostart: --no-autostart does not stop a connection to a LIVE conductor");
    check(
        pf_ControlApi::autostartDecision(false, false) == pf_ControlApi::Autostart::Spawn,
        "autostart: an absent socket spawns a conductor");
    check(
        pf_ControlApi::autostartDecision(false, true) == pf_ControlApi::Autostart::Suppressed,
        "autostart: --no-autostart with no socket is SUPPRESSED, not a silent no-op");
}

//==========================================================================
// 5 -- Socket paths
//==========================================================================

void testSocketPath()
{
    std::cout << "\n-- socket paths --\n";

    const std::string overridden = scratch("paths/custom.sock").string();
    ::setenv("PF_CONDUCTOR_SOCK", overridden.c_str(), 1);
    checkEqual(pf_ControlApi::socketPath(), overridden, "paths: PF_CONDUCTOR_SOCK wins");
    checkEqual(
        pf_ControlApi::lockPathFor(overridden),
        overridden + ".lock",
        "paths: the lock sits beside the socket");

    // The default path is READ AS A STRING AND NEVER OPENED, and $HOME is
    // pointed somewhere that does not exist while it is read, so no run of
    // this suite can create anything under a real home directory.
    const char* realHome = std::getenv("HOME");
    const std::string savedHome = realHome == nullptr ? std::string() : std::string(realHome);
    ::unsetenv("PF_CONDUCTOR_SOCK");
    ::setenv("HOME", "/nowhere-in-particular", 1);
    checkEqual(
        pf_ControlApi::socketPath(),
        "/nowhere-in-particular/.plasticfog/conductor.sock",
        "paths: with no override the socket is under $HOME/.plasticfog");
    if (savedHome.empty()) ::unsetenv("HOME");
    else ::setenv("HOME", savedHome.c_str(), 1);
    ::setenv("PF_CONDUCTOR_SOCK", overridden.c_str(), 1);

    // a runtime directory the call makes (the scratch helper made the override's parent already, and an existing
    // directory keeps its own mode)
    const std::string fresh = (g_Scratch / "paths_made" / "runtime" / "custom.sock").string();
    std::string error;
    check(
        pf_ControlApi::ensureRuntimeDirectory(fresh, error),
        "paths: the runtime directory is created (" + error + ")");
    std::error_code ec;
    const std::filesystem::perms mode =
        std::filesystem::status(std::filesystem::path(fresh).parent_path(), ec).permissions();
    check(
        (mode & std::filesystem::perms::group_all) == std::filesystem::perms::none &&
            (mode & std::filesystem::perms::others_all) == std::filesystem::perms::none,
        "paths: the runtime directory is 0700 -- set with chmod, not left to the umask");
}

//==========================================================================
// 6 -- Single instance, and the stale lock
//==========================================================================

void testLock()
{
    std::cout << "\n-- single instance --\n";

    const std::string lockPath = scratch("lock/conductor.sock.lock").string();

    {
        pf_ControlApi::Lock first;
        std::string error;
        check(first.acquire(lockPath, error), "lock: the first acquire succeeds (" + error + ")");
        check(first.held(), "lock: the first holder reports held");
        check(!first.wasStale(), "lock: a fresh lock is not stale");

        // A SECOND HOLDER IN THIS PROCESS.  flock is per open file
        // description, so a second open() genuinely contends -- this is not a
        // mock, it is the same call a second conductor would make.
        pf_ControlApi::Lock second;
        std::string secondError;
        check(
            !second.acquire(lockPath, secondError),
            "lock: a second acquire is refused while the first is held");
        check(
            second.heldByAnother(),
            "lock: the refusal says the lock is held by another");
        check(
            secondError.find("already holds") != std::string::npos,
            "lock: the refusal names the file (" + secondError + ")");
    }

    // Released by the destructor above, so a third acquire succeeds.
    {
        pf_ControlApi::Lock third;
        std::string error;
        check(third.acquire(lockPath, error), "lock: acquire succeeds again after release");
    }

    //----------------------------------------------------------------------
    // THE STALE CASE, PRODUCED RATHER THAN SIMULATED.  A child takes the lock
    // and is SIGKILLed.  The kernel drops the flock; the pid in the file
    // stays.  That is exactly what a crashed conductor leaves behind.
    //----------------------------------------------------------------------
    const std::string stalePath = scratch("lock/stale.sock.lock").string();

    int pipeFds[2] = {-1, -1};
    check(::pipe(pipeFds) == 0, "lock: the stale-case pipe opens");

    const pid_t child = ::fork();
    if (child == 0)
    {
        ::close(pipeFds[0]);
        pf_ControlApi::Lock held;
        std::string error;
        const char ready = held.acquire(stalePath, error) ? 'y' : 'n';
        const ssize_t ignored = ::write(pipeFds[1], &ready, 1);
        (void)ignored;
        for (;;) ::pause();
    }

    ::close(pipeFds[1]);
    char ready = 'n';
    const ssize_t got = ::read(pipeFds[0], &ready, 1);
    ::close(pipeFds[0]);
    check(got == 1 && ready == 'y', "lock: the child acquired the lock");

    pf_TestKillChild(child, SIGKILL);
    int status = 0;
    ::waitpid(child, &status, 0);

    {
        pf_ControlApi::Lock takeover;
        std::string error;
        check(
            takeover.acquire(stalePath, error),
            "lock: a dead holder's lock is acquirable (" + error + ")");
        check(takeover.wasStale(), "lock: the takeover REPORTS that the lock was stale");
        checkEqual(
            std::to_string(takeover.stalePid()),
            std::to_string(static_cast<long>(child)),
            "lock: the takeover names the pid that died");
    }

    //----------------------------------------------------------------------
    // THE LOCK NAMES THE DAEMON, NOT THE PROCESS THAT FORKED
    // IT.  The conductor's own sequence, in miniature: take the lock, fork,
    // setsid, fork again, and let the first two generations _exit without
    // releasing (as detachFromTerminal() does).  The flock survives in the
    // grandchild; recordOwner() is what makes the BYTES name it.  Without it
    // the file names the first child, which is gone at once -- the pid pair
    // the conformance runner measured (lock 1151928, ping 1151930).
    //----------------------------------------------------------------------
    const std::string daemonPath = scratch("lock/daemon.sock.lock").string();

    int daemonPipe[2] = {-1, -1};
    check(::pipe(daemonPipe) == 0, "lock: the daemon-case pipe opens");

    const pid_t starter = ::fork();
    if (starter == 0)
    {
        ::close(daemonPipe[0]);
        pf_ControlApi::Lock* const held = new pf_ControlApi::Lock();
        std::string error;
        if (!held->acquire(daemonPath, error)) ::_exit(3);
        const pid_t first = ::fork();
        if (first != 0) ::_exit(first > 0 ? 0 : 4);
        if (::setsid() < 0) ::_exit(5);
        const pid_t second = ::fork();
        if (second != 0) ::_exit(second > 0 ? 0 : 6);

        const long self = static_cast<long>(::getpid());
        const long answer = held->recordOwner(error) ? self : -self;
        const ssize_t ignored = ::write(daemonPipe[1], &answer, sizeof(answer));
        (void)ignored;
        for (;;) ::pause();
    }

    ::close(daemonPipe[1]);
    int starterStatus = 0;
    ::waitpid(starter, &starterStatus, 0);
    long daemonAnswer = 0;
    const ssize_t daemonGot = ::read(daemonPipe[0], &daemonAnswer, sizeof(daemonAnswer));
    ::close(daemonPipe[0]);
    check(daemonGot == static_cast<ssize_t>(sizeof(daemonAnswer)) && daemonAnswer > 0,
          "lock: the detached grandchild rewrote the lock it inherited");
    const long daemonPid = daemonAnswer > 0 ? daemonAnswer : -daemonAnswer;

    std::string lockBytes;
    {
        std::ifstream in(daemonPath);
        std::getline(in, lockBytes);
    }
    checkEqual(lockBytes, std::to_string(daemonPid),
               "lock: after the detach the file names the DAEMON (the grandchild), not the pid that forked it");

    {
        pf_ControlApi::Lock contender;
        std::string error;
        check(!contender.acquire(daemonPath, error),
              "lock: the flock survived both forks -- the detached daemon still holds it");
    }

    if (daemonPid > 0) pf_TestKillChild(static_cast<pid_t>(daemonPid), SIGKILL);
    for (int attempt = 0; attempt < 100 && daemonPid > 0 && ::kill(static_cast<pid_t>(daemonPid), 0) == 0;
         ++attempt)
    {
        pf_TestSleepFor(std::chrono::microseconds(20000));
    }

    {
        pf_ControlApi::Lock takeover;
        std::string error;
        check(takeover.acquire(daemonPath, error),
              "lock: a killed daemon's lock is acquirable (" + error + ")");
        check(takeover.wasStale(), "lock: the takeover reports the killed daemon's lock as stale");
        checkEqual(std::to_string(takeover.stalePid()), std::to_string(daemonPid),
                   "lock: the takeover names the DAEMON that died");
    }
}

//==========================================================================
// 7 -- A real socket, end to end
//==========================================================================

void testSocketRoundTrip()
{
    std::cout << "\n-- a real socket --\n";

    const std::string socketPath = scratch("live/conductor.sock").string();

    const pid_t child = ::fork();
    if (child == 0)
    {
        pf_ConductorOptions options;
        options.socketPath = socketPath;
        options.catalogDatabase = scratch("live/catalog.sqlite").string();
        pf_Conductor conductor;
        std::string error;
        if (!conductor.start(options, error)) ::_exit(1);
        ::_exit(conductor.serve());
    }

    bool answered = false;
    for (int attempt = 0; attempt < 200 && !answered; ++attempt)
    {
        answered = pf_ControlApi::Client::socketAnswers(socketPath);
        if (!answered) pf_TestSleepFor(std::chrono::microseconds(50000));
    }
    check(answered, "socket: the conductor is answering");

    if (answered)
    {
        pf_ControlApi::Client client;
        std::string error;
        check(client.connect(socketPath, error), "socket: a client connects (" + error + ")");

        pf_ControlApi::Reply reply;
        check(
            client.call("ping", pf_JsonValue::object(), reply, nullptr, error),
            "socket: ping round trips (" + error + ")");
        check(reply.kind == pf_ControlApi::Reply::Kind::Ok, "socket: ping answers ok");
        checkEqual(stringAt(reply.data, "/pong"), "true", "socket: ping answers pong");

        // TWO REQUESTS ON ONE CONNECTION.  The framing has to survive a second
        // message on the same stream; a protocol that only ever gets one is a
        // protocol whose buffering has never been tested.
        check(
            client.call("capabilities", pf_JsonValue::object(), reply, nullptr, error),
            "socket: a second request on the same connection round trips");
        checkEqual(
            stringAt(reply.data, "/schema"),
            "pf.problem_definition.v1",
            "socket: the second reply is the capabilities document");

        check(
            client.call("nonsense", pf_JsonValue::object(), reply, nullptr, error),
            "socket: an unknown verb still produces a reply, not a dropped connection");
        checkEqual(reply.errorCode, "unknown_verb", "socket: the unknown verb is unknown_verb");

        // A SECOND CONDUCTOR ON THE SAME SOCKET MUST REFUSE, and must not
        // unlink the live one's socket on its way out.
        {
            pf_ConductorOptions options;
            options.socketPath = socketPath;
            options.catalogDatabase = scratch("live/second.sqlite").string();
            pf_Conductor second;
            std::string secondError;
            check(
                !second.start(options, secondError),
                "socket: a second conductor on the same socket refuses to start");
        }
        check(
            pf_ControlApi::Client::socketAnswers(socketPath),
            "socket: the live conductor is STILL answering after the refusal");

        check(
            client.call("conductor.stop", pf_JsonValue::object(), reply, nullptr, error),
            "socket: conductor.stop is acknowledged before the daemon goes");
        checkEqual(stringAt(reply.data, "/stopping"), "true", "socket: the stop reply says stopping");
    }

    int status = 0;
    for (int attempt = 0; attempt < 100; ++attempt)
    {
        if (::waitpid(child, &status, WNOHANG) == child) break;
        pf_TestSleepFor(std::chrono::microseconds(50000));
    }
    if (::waitpid(child, &status, WNOHANG) == 0)
    {
        pf_TestKillChild(child, SIGKILL);
        ::waitpid(child, &status, 0);
        check(false, "socket: the conductor exited on conductor.stop");
    }
    else
    {
        check(true, "socket: the conductor exited on conductor.stop");
    }

    // conductor.stop LEAVES NOTHING BEHIND.  This is the same property the
    // wb-basic lane asserts from the outside; asserting it here as well means
    // a regression is caught without a constellation.
    std::error_code ec;
    check(
        !std::filesystem::exists(socketPath, ec),
        "socket: the socket file is gone after conductor.stop");
    check(
        !std::filesystem::exists(pf_ControlApi::lockPathFor(socketPath), ec),
        "socket: the lock file is gone after conductor.stop");
}

} // namespace

// THE CONDUCTOR PASSES --wait ONLY WHEN
// GIVEN. run.submit against a staged application whose pf_App is a script
// that prints the arguments it is launched with: the child's log is the
// launch line, and the "submitting" event says what the child's deadline is.
std::string readText(const std::filesystem::path& path)
{
    std::ifstream in(path);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

std::string launchLineOf(const pf_JsonValue& reply)
{
    const std::string logPath = stringAt(reply, "/data/logPath");
    const std::string log = logPath.empty() ? std::string() : readText(logPath);
    const std::size_t at = log.find("PF_FAKE_ARGV ");
    if (at == std::string::npos) return std::string();
    const std::size_t end = log.find('\n', at);
    return log.substr(at, end == std::string::npos ? std::string::npos : end - at);
}

std::string submittingEventField(const std::string& answerText, const std::string& field)
{
    std::size_t start = 0U;
    while (start < answerText.size())
    {
        std::size_t end = answerText.find('\n', start);
        if (end == std::string::npos) end = answerText.size();
        const pf_JsonValue line = parseOne(answerText.substr(start, end - start));
        if (stringAt(line, "/event/phase") == "submitting") return stringAt(line, "/event/" + field);
        start = end + 1U;
    }
    return std::string();
}

void testRunSubmitWait()
{
    std::cout << "\n-- run.submit's --wait --\n";

    const std::filesystem::path app = scratch("waitapp/app/pf_App");
    {
        std::ofstream script(app);
        script << "#!/bin/sh\necho \"PF_FAKE_ARGV $*\"\nexit 0\n";
    }
    std::filesystem::permissions(app, std::filesystem::perms::owner_all);

    const std::filesystem::path document = scratch("waitapp/doc/wait45.problem.json");
    {
        std::ofstream out(document);
        out << "{\"schemaVersion\":\"pf.problem_definition.v1\","
               "\"problem\":{\"id\":\"wait45\",\"version\":\"1.0.0\"},"
               "\"topology\":{\"rootNodeId\":\"root\"},"
               "\"execution\":{\"results\":{\"waitSeconds\":45}}}\n";
    }
    const std::filesystem::path defaulted = scratch("waitapp/doc/default.problem.json");
    {
        std::ofstream out(defaulted);
        out << "{\"schemaVersion\":\"pf.problem_definition.v1\","
               "\"problem\":{\"id\":\"defaulted\",\"version\":\"1.0.0\"},"
               "\"topology\":{\"rootNodeId\":\"root\"}}\n";
    }

    pf_ConductorOptions options;
    options.socketPath = scratch("waitapp/conductor.sock").string();
    options.catalogDatabase = scratch("waitapp/catalog.sqlite").string();
    options.applicationDirectory = app.parent_path().string();
    options.runRoot = scratch("waitapp/runs/.keep").parent_path().string();
    pf_Conductor conductor;
    std::string error;
    if (!conductor.start(options, error))
    {
        check(false, "wait: the conductor starts on a scratch application (" + error + ")");
        return;
    }

    // No --wait given: the definition's window applies, so none is passed.
    {
        const std::string text = conductor.answer(
            requestLine("run.submit", "{\"file\":\"" + document.string() + "\"}"));
        const std::string line = launchLineOf(parseOne(text.substr(text.rfind('\n', text.size() - 2U) + 1U)));
        std::cout << "      launch: " << line << "\n";
        check(!line.empty(), "wait: the fake pf_App was launched and printed its arguments");
        check(line.find("--wait ") == std::string::npos,
              "wait: without --wait the launch line carries NO --wait (the definition's 45 s applies)");
        checkEqual(submittingEventField(text, "deadlineSeconds"), "105",
                   "wait: the child's deadline is the definition's window plus the grace (45 + 60)");
    }
    // No --wait, no window in the document: the codec's default (600) bounds the child.
    {
        const std::string text = conductor.answer(
            requestLine("run.submit", "{\"file\":\"" + defaulted.string() + "\"}"));
        const std::string line = launchLineOf(parseOne(text.substr(text.rfind('\n', text.size() - 2U) + 1U)));
        std::cout << "      launch: " << line << "\n";
        check(line.find("--wait ") == std::string::npos,
              "wait: a definition without a window launches with NO --wait either");
        checkEqual(submittingEventField(text, "deadlineSeconds"), "660",
                   "wait: and its deadline is the default window plus the grace (600 + 60)");
    }
    // --wait given: passed through exactly as before.
    {
        const std::string text = conductor.answer(
            requestLine("run.submit", "{\"file\":\"" + document.string() + "\",\"wait\":20}"));
        const std::string line = launchLineOf(parseOne(text.substr(text.rfind('\n', text.size() - 2U) + 1U)));
        std::cout << "      launch: " << line << "\n";
        check(line.find("--wait 20 ") != std::string::npos,
              "wait: run.submit with wait=20 launches with --wait 20, as before");
        checkEqual(submittingEventField(text, "deadlineSeconds"), "80",
                   "wait: and its deadline is 20 + 60, as before");
    }
    conductor.shutdown();
}

//==========================================================================
// `pf command patch`'s document
//==========================================================================

void testPatchDocument()
{
    std::cout << "\n-- pf command patch's document --\n";

    pf_JsonValue limits = pf_JsonValue::object();
    limits["replyTimeoutSeconds"] = pf_JsonValue(static_cast<std::int64_t>(20));
    const std::vector<std::string> nodes = {"plant", "line_m", "leaf_l"};

    const pf_JsonValue byNode =
        pf_Conductor::patchCommandDocument("pf_003_nested_patch_1", "pf_003_nested", "line_m", limits, nodes);
    check(stringAt(byNode, "/command/verb") == "patch", "patch: the verb is patch");
    check(stringAt(byNode, "/command/targets/nodeIds/0") == "line_m", "patch: a node the snapshot declares is a nodeIds target");
    check(stringAt(byNode, "/command/limits/replyTimeoutSeconds") == "20", "patch: the limit is carried as given");
    check(byNode.findPointer("/command/applyToChildren") == nullptr, "patch: no applyToChildren (a patch names its targets)");
    pf_ProblemCommand parsed;
    pf_ProblemInput_Report report;
    check(static_cast<bool>(pf_ProblemInput::parseCommandValue(byNode, parsed, report))
              && parsed.verb == pf_ProblemCommandVerb::Patch && parsed.limits.hasReplyTimeoutSeconds
              && parsed.limits.replyTimeoutSeconds == 20U,
          "patch: the codec accepts the document the conductor writes");

    const pf_JsonValue byService =
        pf_Conductor::patchCommandDocument("c2", "pf_003_nested", "1048", limits, nodes);
    check(stringAt(byService, "/command/targets/serviceIds/0") == "1048", "patch: an all-digit target is a serviceIds target");
    const pf_JsonValue byModel =
        pf_Conductor::patchCommandDocument("c3", "limits_engine_highs", "tmpl_l0", limits, nodes);
    check(stringAt(byModel, "/command/targets/modelRefs/0") == "tmpl_l0", "patch: any other target is a template (modelRefs)");
    check(static_cast<bool>(pf_ProblemInput::parseCommandValue(byModel, parsed, report))
              && parsed.targets.modelRefs.size() == 1U,
          "patch: the codec accepts a template target");
}

// What the conductor reads in a child's exit.
void testExitReadings()
{
    std::cout << "\n-- the readings of a child's exit\n";
    for (const int code : {2, 3, 4, 5, 6, 7, 8, 9, 10, 12, 128 + 15, 137})
    {
        const pf_ConductorRunExitReading reading = pf_ConductorReadRunExit(code);
        check(!reading.succeeded && !reading.degraded,
              "run.submit reads exit " + std::to_string(code) + " as a failed run");
    }
    check(pf_ConductorReadRunExit(0).succeeded && !pf_ConductorReadRunExit(0).degraded
              && pf_ConductorReadRunExit(0).meaning.empty(),
          "run.submit reads 0 as a success");
    check(pf_ConductorReadRunExit(11).succeeded && pf_ConductorReadRunExit(11).degraded,
          "run.submit reads 11 as a success with a warning (completed degraded)");
    check(pf_ConductorReadRunExit(12).meaning == "halted" && !pf_ConductorReadRunExit(12).succeeded,
          "run.submit reads 12 as a failed run named halted");

    for (const bool acknowledging : {true, false})
    {
        const pf_ConductorCommandExitReading zero = pf_ConductorReadCommandExit(0, acknowledging);
        check(zero.succeeded && zero.published && zero.acknowledged == acknowledging,
              "run.command reads 0 as published (acknowledged where the verb acknowledges)");
    }
    const pf_ConductorCommandExitReading three = pf_ConductorReadCommandExit(3, true);
    check(!three.succeeded && three.published && !three.acknowledged && three.meaning == "published, not acknowledged",
          "run.command reads 3 as published and not acknowledged");
    const pf_ConductorCommandExitReading nine = pf_ConductorReadCommandExit(9, true);
    check(!nine.succeeded && nine.published && !nine.acknowledged,
          "run.command reads 9 as published, answered with a structured failure");
    for (const int code : {2, 4, 6, 7, 8, 10, 11, 12, 128 + 15, 137})
    {
        const pf_ConductorCommandExitReading reading = pf_ConductorReadCommandExit(code, true);
        check(!reading.succeeded && !reading.published && !reading.acknowledged,
              "run.command reads exit " + std::to_string(code) + " as not published");
    }
}

// THE CHILD'S DEADLINE IS THE SUM of its
// wait, its services window and the grace.  A deadline of the wait and the
// grace alone would kill --wait 5 --wait-services 120 at 65 s
// (deadline_exceeded), inside its own 120 s window.
void testChildDeadline()
{
    std::cout << "\n-- the child's deadline --\n";
    checkEqual(std::to_string(pfChildDeadlineSeconds(5, 120, 60)), "185",
               "deadline: wait 5 + services 120 + grace 60 = 185 (M3 (b)'s run was killed at 65)");
    checkEqual(std::to_string(pfChildDeadlineSeconds(20, 0, 60)), "80",
               "deadline: no services window -> wait + grace, exactly as before");
    checkEqual(std::to_string(pfChildDeadlineSeconds(45, 0, 60)), "105",
               "deadline: the definition's window + grace, as the --wait case reads it");
    checkEqual(std::to_string(pfChildDeadlineSeconds(10, 0, 30)), "40",
               "deadline: run.command's grace of 30 through the same function");
    checkEqual(std::to_string(pfChildDeadlineSeconds(5, 120, 0)), "125",
               "deadline: a zero grace adds nothing");
    checkEqual(std::to_string(pfChildDeadlineSeconds(-1, -1, 60)), "60",
               "deadline: a negative term counts as 0");
}

// THE IDLE BOUND, with a real socket.  A
// client that connects and sends nothing would hold every other client for its
// whole life (a silent `nc -U` blocks a ping for the 10 s of its
// timeout), so the conductor closes a connection with no complete request line after
// idleConnectionSeconds -- 1 s here, 5 by default -- with one stderr line and
// no reply, and the next client is served.
void testIdleConnection()
{
    std::cout << "\n-- the idle bound --\n";

    const std::string socketPath = scratch("idle/conductor.sock").string();
    const std::string stderrPath = scratch("idle/conductor.err").string();

    const pid_t child = ::fork();
    if (child == 0)
    {
        const int err = ::open(stderrPath.c_str(), O_WRONLY | O_CREAT | O_TRUNC, S_IRUSR | S_IWUSR);
        if (err >= 0)
        {
            ::dup2(err, STDERR_FILENO);
            ::close(err);
        }
        pf_ConductorOptions options;
        options.socketPath = socketPath;
        options.catalogDatabase = scratch("idle/catalog.sqlite").string();
        options.idleConnectionSeconds = 1;
        pf_Conductor conductor;
        std::string error;
        if (!conductor.start(options, error)) ::_exit(1);
        ::_exit(conductor.serve());
    }

    bool answered = false;
    for (int attempt = 0; attempt < 200 && !answered; ++attempt)
    {
        answered = pf_ControlApi::Client::socketAnswers(socketPath);
        if (!answered) pf_TestSleepFor(std::chrono::microseconds(50000));
    }
    check(answered, "idle: the conductor is answering");

    if (answered)
    {
        // THE SILENT CLIENT: a raw connection that is accepted and never sends
        // a byte.  Raw, so the test can see the conductor close it (EOF).
        const int silentFd = ::socket(AF_UNIX, SOCK_STREAM, 0);
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        std::strncpy(address.sun_path, socketPath.c_str(), sizeof(address.sun_path) - 1U);
        const bool silentConnected =
            silentFd >= 0 &&
            ::connect(silentFd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0;
        check(silentConnected, "idle: a silent client connects and sends nothing");
        pf_TestSleepFor(std::chrono::microseconds(200000));

        // THE SECOND CLIENT pings while the silent one holds the conductor.
        const auto started = pf_RawClock::now();
        pf_ControlApi::Client client;
        std::string error;
        check(client.connect(socketPath, error), "idle: a second client connects (" + error + ")");
        pf_ControlApi::Reply reply;
        const bool called = client.call("ping", pf_JsonValue::object(), reply, nullptr, error);
        const long long waitedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                       pf_RawClock::now() - started)
                                       .count();
        std::cout << "      pong after " << waitedMs << " ms beside a silent client (bound 1 s)\n";
        check(called && reply.kind == pf_ControlApi::Reply::Kind::Ok,
              "idle: the second client's ping IS answered (" + error + ")");
        check(waitedMs < 6000,
              "idle: ... within 6 s -- the silent client no longer holds the conductor for its life");
        check(waitedMs >= 500, "idle: ... and not before the bound ran out (the silent client was served first)");

        // The silent connection is CLOSED with no reply: a read sees EOF.
        char byte = 0;
        const ssize_t got = ::recv(silentFd, &byte, 1, MSG_DONTWAIT);
        check(got == 0, "idle: the silent connection was closed by the conductor (EOF, no reply)");
        if (silentFd >= 0) ::close(silentFd);

        // A second request on the SAME connection within the bound is still served.
        check(client.call("ping", pf_JsonValue::object(), reply, nullptr, error) &&
                  reply.kind == pf_ControlApi::Reply::Kind::Ok,
              "idle: a second request on the live connection is served as before");

        check(client.call("conductor.stop", pf_JsonValue::object(), reply, nullptr, error),
              "idle: conductor.stop is acknowledged");
    }

    int status = 0;
    for (int attempt = 0; attempt < 100; ++attempt)
    {
        if (::waitpid(child, &status, WNOHANG) == child) break;
        pf_TestSleepFor(std::chrono::microseconds(50000));
    }
    if (::waitpid(child, &status, WNOHANG) == 0)
    {
        pf_TestKillChild(child, SIGKILL);
        ::waitpid(child, &status, 0);
        check(false, "idle: the conductor exited on conductor.stop");
    }
    else
    {
        check(true, "idle: the conductor exited on conductor.stop");
    }

    // THE ONE STDERR LINE, exactly as the operator sees it.
    const std::string errText = readText(stderrPath);
    check(errText.find("pf_Conductor: closed an idle connection after 1 s with no request") !=
              std::string::npos,
          "idle: the conductor's stderr says 'closed an idle connection after 1 s with no request'");
}

//==========================================================================
// The serving loop under a run
//==========================================================================

/**
 * A forked client: ONE call on its own connection, its outcome written to a
 * file for the parent to read -- the parent meanwhile pings the conductor,
 * which is the whole point: a run.submit whose child is in flight no longer
 * holds the serving loop.
 */
pid_t forkClientCall(
    const std::string& socketPath,
    const std::string& verb,
    const std::string& argsJson,
    const std::filesystem::path& resultPath)
{
    const pid_t child = ::fork();
    if (child != 0) return child;

    const auto started = pf_RawClock::now();
    pf_ControlApi::Client client;
    std::string error;
    pf_ControlApi::Reply reply;
    std::string kind = "transport";
    std::string exitCode;
    std::string status;
    std::string stopped;
    std::string timedOut;
    if (client.connect(socketPath, error))
    {
        pf_JsonValue args;
        pf_Json::parse(argsJson, args);
        if (client.call(verb, args, reply, nullptr, error))
        {
            kind = reply.kind == pf_ControlApi::Reply::Kind::Ok ? "ok" : "error";
            const pf_JsonValue& data =
                reply.kind == pf_ControlApi::Reply::Kind::Ok ? reply.data : reply.errorDetail;
            exitCode = stringAt(data, "/exitCode");
            status = stringAt(data, "/status");
            stopped = stringAt(data, "/stopped");
            timedOut = stringAt(data, "/timedOut");
        }
    }
    const long long elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                    pf_RawClock::now() - started)
                                    .count();
    {
        std::ofstream out(resultPath);
        out << "kind=" << kind << " exitCode=" << exitCode << " status=" << status
            << " timedOut=" << timedOut << " stopped=" << stopped << " elapsed_ms=" << elapsedMs
            << " error=" << error << "\n";
    }
    ::_exit(0);
}

long long elapsedOf(const std::string& result)
{
    const std::size_t at = result.find("elapsed_ms=");
    if (at == std::string::npos) return -1;
    return std::atoll(result.c_str() + at + std::strlen("elapsed_ms="));
}

//==========================================================================
// deploy.restart's refusals through the verb, and the
// capabilities document's deployProviders
//==========================================================================

void testDeployRestartVerb()
{
    std::cout << "\n-- deploy.restart --\n";
    pf_Conductor conductor;
    {
        const pf_JsonValue reply = parseOne(conductor.answer(requestLine("deploy.restart", "{}")));
        checkEqual(stringAt(reply, "/error/code"), "bad_request", "restart: without args.instance -> bad_request");
    }
    {
        const pf_JsonValue reply = parseOne(conductor.answer(requestLine("deploy.restart", "{\"instance\":\"sub3\"}")));
        checkEqual(stringAt(reply, "/error/code"), "not_found", "restart: with no deployment -> not_found");
        check(stringAt(reply, "/error/message").find("no deployment") != std::string::npos,
              "restart: ... and the message says so");
    }
    {
        const pf_JsonValue reply = parseOne(conductor.answer(requestLine("capabilities", "{}")));
        const pf_JsonValue* providers = reply.findPointer("/data/deployProviders");
        check(providers != nullptr && providers->isArray() && providers->asArray().size() == 3U,
              "capabilities: deployProviders names three providers");
        checkEqual(providers != nullptr ? providers->dump(-1) : std::string("-"), "[\"local\",\"launch\",\"ssh\"]",
                   "capabilities: ... local, launch, ssh");
        const pf_JsonValue* verbs = reply.findPointer("/data/verbs");
        check(verbs != nullptr && verbs->dump(-1).find("deploy.restart") != std::string::npos,
              "capabilities: the verbs list carries deploy.restart");
    }
}

void testServingLoopUnderRun()
{
    std::cout << "\n-- the serving loop under a run --\n";

    // THE STUB CHILD sleeps the seconds the file beside it says (3 by default),
    // through exec, so the conductor's TERM reaches the sleep itself.
    const std::filesystem::path appDir = scratch("loop/app/.keep").parent_path();
    const std::filesystem::path app = appDir / "pf_App";
    {
        std::ofstream script(app);
        script << "#!/bin/sh\n"
                  "S=$(cat \"$(dirname \"$0\")/sleep_seconds\" 2>/dev/null || echo 3)\n"
                  "exec sleep \"$S\"\n";
    }
    std::filesystem::permissions(app, std::filesystem::perms::owner_all);
    const auto setSleep = [&appDir](const std::string& seconds)
    {
        std::ofstream out(appDir / "sleep_seconds");
        out << seconds << "\n";
    };
    setSleep("3");

    const std::filesystem::path document = scratch("loop/doc/loop.problem.json");
    {
        std::ofstream out(document);
        out << "{\"schemaVersion\":\"pf.problem_definition.v1\","
               "\"problem\":{\"id\":\"loop\",\"version\":\"1.0.0\"},"
               "\"topology\":{\"rootNodeId\":\"root\"}}\n";
    }
    const std::string documentArg = "\"file\":\"" + document.string() + "\"";
    const std::string socketPath = scratch("loop/conductor.sock").string();
    const std::string stderrPath = scratch("loop/conductor.err").string();

    const pid_t conductorPid = ::fork();
    if (conductorPid == 0)
    {
        const int err = ::open(stderrPath.c_str(), O_WRONLY | O_CREAT | O_TRUNC, S_IRUSR | S_IWUSR);
        if (err >= 0)
        {
            ::dup2(err, STDERR_FILENO);
            ::close(err);
        }
        pf_ConductorOptions options;
        options.socketPath = socketPath;
        options.catalogDatabase = scratch("loop/catalog.sqlite").string();
        options.applicationDirectory = appDir.string();
        options.runRoot = scratch("loop/runs/.keep").parent_path().string();
        // wait 1 + grace 1: the deadline case below fires at 2 s.
        options.childGraceSeconds = 1;
        pf_Conductor conductor;
        std::string error;
        if (!conductor.start(options, error)) ::_exit(1);
        ::_exit(conductor.serve());
    }

    bool answered = false;
    for (int attempt = 0; attempt < 200 && !answered; ++attempt)
    {
        answered = pf_ControlApi::Client::socketAnswers(socketPath);
        if (!answered) pf_TestSleepFor(std::chrono::microseconds(50000));
    }
    check(answered, "loop: the conductor is answering");
    int status = 0;
    if (!answered)
    {
        pf_TestKillChild(conductorPid, SIGKILL);
        ::waitpid(conductorPid, &status, 0);
        return;
    }

    // 1. THE SLOW CHILD (sleep 3) AND THE PING DURING IT.
    const std::filesystem::path resultA = scratch("loop/a.txt");
    const pid_t clientA = forkClientCall(socketPath, "run.submit", "{" + documentArg + ",\"wait\":20}", resultA);
    pf_TestSleepFor(std::chrono::microseconds(500000));
    {
        const auto started = pf_RawClock::now();
        pf_ControlApi::Client client;
        std::string error;
        pf_ControlApi::Reply reply;
        const bool called = client.connect(socketPath, error) &&
                            client.call("ping", pf_JsonValue::object(), reply, nullptr, error);
        const long long waitedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                       pf_RawClock::now() - started)
                                       .count();
        std::cout << "      pong after " << waitedMs << " ms while a run.submit's child sleeps\n";
        check(called && reply.kind == pf_ControlApi::Reply::Kind::Ok,
              "loop: ping IS answered while a run is in flight (" + error + ")");
        check(waitedMs < 100, "loop: ... within 100 ms (the loop is not held by the child)");
    }
    // A RUN IN FLIGHT IS ADDRESSABLE: run.status lists it, marked; run.command finds it by its id.
    {
        pf_ControlApi::Client client;
        std::string error;
        pf_ControlApi::Reply reply;
        const bool called = client.connect(socketPath, error) &&
                            client.call("run.status", pf_JsonValue::object(), reply, nullptr, error);
        std::string inFlightId;
        if (called && reply.kind == pf_ControlApi::Reply::Kind::Ok)
        {
            const pf_JsonValue* runs = reply.data.find("runs");
            if (runs != nullptr && runs->isArray())
            {
                for (const pf_JsonValue& run : runs->asArray())
                {
                    if (stringAt(run, "/inFlight") == "true") inFlightId = stringAt(run, "/runId");
                }
            }
        }
        check(!inFlightId.empty(), "loop: run.status lists the run in flight, marked inFlight");
        pf_ControlApi::Client second;
        pf_ControlApi::Reply commanded;
        pf_JsonValue commandArgs;
        pf_Json::parse("{\"runId\":\"" + inFlightId + "\",\"verb\":\"status\"}", commandArgs);
        const bool sent = !inFlightId.empty() && second.connect(socketPath, error) &&
                          second.call("run.command", commandArgs, commanded, nullptr, error);
        check(sent && commanded.errorMessage.find("no run named") == std::string::npos,
              "loop: run.command finds the run in flight by its id (" + commanded.errorMessage + ")");
    }
    ::waitpid(clientA, &status, 0);
    const std::string a = readText(resultA);
    std::cout << "      run.submit: " << a;
    check(a.find("kind=ok") != std::string::npos, "loop: the run's reply arrived when its child ended (ok)");
    check(a.find("exitCode=0") != std::string::npos, "loop: ... with the child's exit 0");
    const long long elapsedA = elapsedOf(a);
    check(elapsedA >= 2500 && elapsedA < 8000,
          "loop: ... after the child's 3 s (" + std::to_string(elapsedA) + " ms)");

    // 2. THE DEADLINE, STILL ENFORCED: a child sleeping 30 s under wait 1 + grace 1
    //    is terminated at 2 s and the reply says so, as the synchronous one did.
    setSleep("30");
    const std::filesystem::path resultB = scratch("loop/b.txt");
    const pid_t clientB = forkClientCall(socketPath, "run.submit", "{" + documentArg + ",\"wait\":1}", resultB);
    ::waitpid(clientB, &status, 0);
    const std::string b = readText(resultB);
    std::cout << "      deadline:   " << b;
    check(b.find("kind=error") != std::string::npos && b.find("exitCode=143") != std::string::npos,
          "loop: the deadline still fires on a waiting reply: an error reply with exit 143 (terminated)");
    check(b.find("status=deadline_exceeded") != std::string::npos && b.find("timedOut=true") != std::string::npos,
          "loop: ... status deadline_exceeded, timedOut true, as before");
    const long long elapsedB = elapsedOf(b);
    check(elapsedB >= 1500 && elapsedB < 7000,
          "loop: ... about 2 s after the submit (" + std::to_string(elapsedB) + " ms)");

    // 3. conductor.stop WITH A CHILD IN FLIGHT: the child ended by the ladder and
    //    the waiting reply written before the socket closes.
    const std::filesystem::path resultC = scratch("loop/c.txt");
    const pid_t clientC = forkClientCall(socketPath, "run.submit", "{" + documentArg + ",\"wait\":60}", resultC);
    pf_TestSleepFor(std::chrono::microseconds(500000));
    {
        pf_ControlApi::Client client;
        std::string error;
        pf_ControlApi::Reply reply;
        check(client.connect(socketPath, error) &&
                  client.call("conductor.stop", pf_JsonValue::object(), reply, nullptr, error) &&
                  reply.kind == pf_ControlApi::Reply::Kind::Ok,
              "loop: conductor.stop is acknowledged while a run is in flight (" + error + ")");
    }
    ::waitpid(clientC, &status, 0);
    const std::string c = readText(resultC);
    std::cout << "      stop:       " << c;
    check(c.find("kind=error") != std::string::npos && c.find("status=conductor_stopped") != std::string::npos &&
              c.find("stopped=true") != std::string::npos,
          "loop: the waiting reply was written before the socket closed: status conductor_stopped, exit "
          + std::string(c.find("exitCode=143") != std::string::npos ? "143 (terminated)" : "(see line)"));

    bool exited = false;
    for (int attempt = 0; attempt < 200 && !exited; ++attempt)
    {
        if (::waitpid(conductorPid, &status, WNOHANG) == conductorPid) exited = true;
        else pf_TestSleepFor(std::chrono::microseconds(50000));
    }
    if (!exited)
    {
        pf_TestKillChild(conductorPid, SIGKILL);
        ::waitpid(conductorPid, &status, 0);
    }
    check(exited, "loop: the conductor exited on conductor.stop with its waiting reply written");
}

//==========================================================================
// run.submit under a deployment that OWNS document-named children
//==========================================================================

/**
 * THE SUBMIT CASE. A four-child document whose children name their service ids
 * outright, deployed under a profile whose subproblem placement says spawn, so
 * the plan converts each child into a spawn of its own document id; then
 * run.submit by reference. The exported run copy's converted bindings each
 * name the id their spawned service registered (the document's own id, an
 * explicit placement, never a query another service of the role could
 * answer), the root keeps its explicit id, and the SOURCE document and the
 * stored revision keep their bytes.
 */
void testSubmitConvertedChildren(const std::string& which)
{
    std::cout << "\n-- run.submit: a converted child is submitted with the id its spawned service registered --\n";

    const std::filesystem::path app = scratch("namedapp/app/pf_App");
    {
        std::ofstream script(app);
        script << "#!/bin/sh\necho \"PF_FAKE_ARGV $*\"\nexit 0\n";
    }
    std::filesystem::permissions(app, std::filesystem::perms::owner_all);

    // The subproblem template the plan stages each child from: a stub service
    // that prints the banner the supervisor waits for and then keeps argv[0],
    // so the drain's identity check finds the pid it spawned.
    const std::filesystem::path stub = scratch("namedapp/stage/sub1/pf_SubService");
    {
        std::ofstream script(stub);
        script << "#!/bin/bash\necho '" << pf_Conductor_Supervisor::bannerFor("pf_SubService")
               << "'\nexec -a \"$0\" sleep 120\n";
    }
    std::filesystem::permissions(stub, std::filesystem::perms::owner_all);
    std::ofstream(scratch("namedapp/stage/sub1/pf_Subprob_Service_Id.ini")) << "10058\n";

    // The document: a root over four children, each naming its own id.
    const std::vector<int> ids = {10028, 10038, 10048, 10058};
    std::string nodes = "\"root\":{\"level\":0,\"role\":\"master\",\"services\":{\"priceMaster\":{"
                        "\"modelRef\":\"rmp_master\",\"dataRefs\":[],\"placement\":{\"explicit\":{\"serviceIds\":[1038]}},"
                        "\"solver\":{\"engine\":\"dip\",\"kind\":\"cpu\",\"options\":{}}}}}";
    std::string boundaries;
    for (const int id : ids)
    {
        const std::string child = "child_" + std::to_string(id);
        nodes += ",\"" + child + "\":{\"level\":1,\"role\":\"subproblem\",\"services\":{\"priceSubproblem\":{"
                 "\"modelRef\":\"subproblem_model\",\"dataRefs\":[\"subprobs\"],"
                 "\"placement\":{\"explicit\":{\"serviceIds\":[" + std::to_string(id) + "]}},"
                 "\"solver\":{\"engine\":\"highs\",\"kind\":\"cpu\",\"options\":{}}}}}";
        boundaries += std::string(boundaries.empty() ? "" : ",") + "\"root_to_" + child +
                      "\":{\"parentNodeId\":\"root\",\"childNodeId\":\"" + child +
                      "\",\"paradigm\":\"price_directed\",\"binding\":\"dantzig_wolfe\"}";
    }
    const std::filesystem::path document = scratch("namedapp/doc/named_four.problem.json");
    {
        std::ofstream out(document);
        out << "{\"schemaVersion\":\"pf.problem_definition.v1\","
               "\"problem\":{\"id\":\"named_four\",\"version\":\"1.0.0\"},"
               "\"resources\":{\"models\":{"
               "\"rmp_master\":{\"language\":\"zimpl\",\"source\":{\"file\":\"Pf.zpl\"}},"
               "\"subproblem_model\":{\"language\":\"zimpl\",\"source\":{\"file\":\"Sub_01.zpl\"}}},"
               "\"data\":{\"subprobs\":{\"format\":\"zimpl_data\",\"distribution\":\"per_service_id\","
               "\"source\":{\"file\":\"subprobs.data\"}}}},"
               "\"topology\":{\"rootNodeId\":\"root\",\"nodes\":{" << nodes << "},\"boundaries\":{" << boundaries
            << "}},\"execution\":{\"results\":{\"waitSeconds\":30}}}\n";
    }
    std::ofstream(scratch("namedapp/doc/Pf.zpl")) << "# the master model\n";
    std::ofstream(scratch("namedapp/doc/Sub_01.zpl")) << "# the subproblem model\n";
    std::ofstream(scratch("namedapp/doc/subprobs.data")) << "# per service id\n";

    // The InfoRepo endpoint the root's attach waits for: a listener the case holds.
    const int listener = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    socklen_t length = sizeof(address);
    const bool listening = listener >= 0 &&
                           ::bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0 &&
                           ::listen(listener, 8) == 0 &&
                           ::getsockname(listener, reinterpret_cast<sockaddr*>(&address), &length) == 0;
    check(listening, "submit: a listener stands in for the InfoRepo's endpoint");
    const int port = listening ? static_cast<int>(ntohs(address.sin_port)) : 0;

    const std::filesystem::path profile = scratch("namedapp/profile_named.json");
    {
        std::ofstream out(profile);
        out << "{ \"schemaVersion\": \"pf.deploy_profile.v1\", \"name\": \"named\", \"conductorHost\": \"here\","
               " \"hosts\": { \"here\": { \"address\": \"127.0.0.1\", \"provider\": \"local\" } },"
               " \"placements\": { \"priceSubproblem\": { \"host\": \"here\", \"spawn\": true } } }\n";
    }

    pf_ConductorOptions options;
    options.socketPath = scratch("namedapp/conductor.sock").string();
    options.catalogDatabase = scratch("namedapp/catalog.sqlite").string();
    options.applicationDirectory = app.parent_path().string();
    options.stagingRoot = scratch("namedapp/stage/.keep").parent_path().string();
    options.runRoot = scratch("namedapp/runs/.keep").parent_path().string();
    options.inforepoPort = port;
    pf_Conductor conductor;
    std::string error;
    if (!listening || !conductor.start(options, error))
    {
        check(false, "submit: the conductor starts on a scratch application (" + error + ")");
        if (listener >= 0) ::close(listener);
        return;
    }

    const std::string sourceBefore = readText(document);
    const pf_JsonValue imported = parseOne(conductor.answer(
        requestLine("spec.import", "{\"file\":\"" + document.string() + "\"}")));
    check(imported.find("error") == nullptr, "submit: the four-child document imports (" +
                                                 stringAt(imported, "/error/message") + ")");
    const std::string exportedBefore = scratch("namedapp/export_before/.keep").parent_path().string();
    conductor.answer(requestLine("spec.export", "{\"ref\":\"named_four@1\",\"outDir\":\"" + exportedBefore + "\"}"));

    const std::string started = conductor.answer(
        requestLine("deploy.start", "{\"ref\":\"named_four@1\",\"profile\":\"" + profile.string() + "\"}"));
    const pf_JsonValue startReply = parseOne(started.substr(started.rfind('\n', started.size() - 2U) + 1U));
    check(startReply.find("error") == nullptr,
          "submit: deploy.start spawns the four converted children (" + stringAt(startReply, "/error/message") + ")");
    checkEqual(stringAt(startReply, "/data/ownedCount"), "4", "submit: the deployment owns four processes");

    const std::string text = conductor.answer(requestLine("run.submit", "{\"ref\":\"named_four@1\"}"));
    const pf_JsonValue runReply = parseOne(text.substr(text.rfind('\n', text.size() - 2U) + 1U));
    const std::string specDirectory = stringAt(runReply, "/data/specDirectory");
    check(!specDirectory.empty() && specDirectory.find("/runs/") != std::string::npos,
          "submit: the run exported the revision into its run directory (" + specDirectory + ")");

    pf_JsonValue exported;
    pf_Json::readFile(specDirectory + "/named_four.problem.json", exported);
    int named = 0;
    for (const int id : ids)
    {
        const std::string at = "/topology/nodes/child_" + std::to_string(id) + "/services/priceSubproblem/placement";
        if (stringAt(exported, at + "/explicit/serviceIds") == "[" + std::to_string(id) + "]" &&
            exported.findPointer(at + "/query") == nullptr)
        {
            ++named;
        }
    }
    checkEqual(std::to_string(named), "4",
               "submit: each converted child's exported placement is the id its spawned service registered (explicit, no query)");
    checkEqual(stringAt(exported, "/topology/nodes/root/services/priceMaster/placement/explicit/serviceIds"),
               "[1038]", "submit: the root keeps its explicit id");

    check(readText(document) == sourceBefore, "submit: the SOURCE document's bytes are unchanged by the run");
    const std::string exportedAfter = scratch("namedapp/export_after/.keep").parent_path().string();
    conductor.answer(requestLine("spec.export", "{\"ref\":\"named_four@1\",\"outDir\":\"" + exportedAfter + "\"}"));
    const std::string storedBefore = readText(exportedBefore + "/named_four.problem.json");
    check(!storedBefore.empty() && readText(exportedAfter + "/named_four.problem.json") == storedBefore,
          "submit: the stored revision's bytes are unchanged by the run");

    if (which == "all" || which == "file_copy")
    {
        // A FILE SUBMISSION UNDER THE DEPLOYMENT RUNS ITS OWN COPY: the
        // author's file is read, never written.
        const std::string authored = readText(document);
        const std::string fileText = conductor.answer(
            requestLine("run.submit", "{\"file\":\"" + document.string() + "\"}"));
        const pf_JsonValue fileReply = parseOne(fileText.substr(fileText.rfind('\n', fileText.size() - 2U) + 1U));
        check(fileReply.find("error") == nullptr, "submit: a file submission under the deployment runs (" +
                                                      stringAt(fileReply, "/error/message") + ")");
        check(readText(document) == authored, "submit: the author's document is unchanged by a file submission");
        const std::string ran = submittingEventField(fileText, "document");
        check(ran.find("/runs/") != std::string::npos, "submit: what ran is the run's own copy (" + ran + ")");
    }
    if (which == "all" || which == "other_application")
    {
        // ANOTHER APPLICATION KEEPS ITS OWN PLACEMENTS: the deployment's are
        // written only into a submission of its own definition. Its children
        // carry the deployment's node ids and service ids of their own, each
        // 10000 above the deployment's, so a placement the deployment wrote
        // into its run would show as the deployment's id.
        std::string other = readText(document);
        const std::string fromId = "\"id\":\"named_four\"";
        if (other.find(fromId) != std::string::npos) other.replace(other.find(fromId), fromId.size(), "\"id\":\"named_other\"");
        for (const int id : ids)
        {
            const std::string authored = "\"serviceIds\":[" + std::to_string(id) + "]";
            const std::size_t at = other.find(authored);
            if (at != std::string::npos)
            {
                other.replace(at, authored.size(), "\"serviceIds\":[" + std::to_string(id + 10000) + "]");
            }
        }
        const std::filesystem::path otherDocument = scratch("namedapp/doc/named_other.problem.json");
        std::ofstream(otherDocument) << other;
        const pf_JsonValue importedOther = parseOne(conductor.answer(
            requestLine("spec.import", "{\"file\":\"" + otherDocument.string() + "\"}")));
        check(importedOther.find("error") == nullptr, "submit: another application imports (" +
                                                          stringAt(importedOther, "/error/message") + ")");
        const std::string otherText = conductor.answer(requestLine("run.submit", "{\"ref\":\"named_other@1\"}"));
        const pf_JsonValue otherReply = parseOne(otherText.substr(otherText.rfind('\n', otherText.size() - 2U) + 1U));
        pf_JsonValue otherExport;
        pf_Json::readFile(stringAt(otherReply, "/data/specDirectory") + "/named_other.problem.json", otherExport);
        int keptOwn = 0;
        for (const int id : ids)
        {
            const std::string at = "/topology/nodes/child_" + std::to_string(id) + "/services/priceSubproblem/placement";
            if (stringAt(otherExport, at + "/explicit/serviceIds") == "[" + std::to_string(id + 10000) + "]" &&
                otherExport.findPointer(at + "/query") == nullptr)
            {
                ++keptOwn;
            }
        }
        checkEqual(std::to_string(keptOwn), "4",
                   "submit: another application's children keep their own explicit ids under this deployment");
    }

    conductor.answer(requestLine("deploy.stop", "{}"));
    conductor.shutdown();
    ::close(listener);
}

// A RUN NEVER READS AN EARLIER RUN'S RESULT: a run directory an earlier
// conductor left under the id this run would take holds a results.json; this
// run's child writes none, and its reply must not carry that result.
void testEarlierRunsResult()
{
    std::cout << "\n-- run.submit: an earlier run's results.json is never this run's --\n";
    const std::filesystem::path app = scratch("earlier/app/pf_App");
    {
        std::ofstream script(app);
        script << "#!/bin/sh\nexit 0\n";
    }
    std::filesystem::permissions(app, std::filesystem::perms::owner_all);
    const std::filesystem::path document = scratch("earlier/doc/earlier.problem.json");
    std::ofstream(document) << "{\"schemaVersion\":\"pf.problem_definition.v1\","
                               "\"problem\":{\"id\":\"earlier\",\"version\":\"1.0.0\"},"
                               "\"topology\":{\"rootNodeId\":\"root\"}}\n";
    const std::filesystem::path runRoot = scratch("earlier/runs/.keep").parent_path();
    // the id this conductor's first run takes: inline-r0-<pid>.1
    const std::filesystem::path stale = runRoot / ("inline-r0-" + std::to_string(static_cast<long>(::getpid())) + ".1");
    std::filesystem::create_directories(stale);
    std::ofstream(stale / "results.json") << "{\"correlationId\":\"earlier-run\","
                                             "\"overall\":{\"status\":\"optimal\",\"objectiveValue\":42}}\n";
    pf_ConductorOptions options;
    options.socketPath = scratch("earlier/conductor.sock").string();
    options.catalogDatabase = scratch("earlier/catalog.sqlite").string();
    options.applicationDirectory = app.parent_path().string();
    options.runRoot = runRoot.string();
    pf_Conductor conductor;
    std::string error;
    if (!conductor.start(options, error))
    {
        check(false, "earlier: the conductor starts (" + error + ")");
        return;
    }
    const std::string text = conductor.answer(requestLine("run.submit", "{\"file\":\"" + document.string() + "\"}"));
    const pf_JsonValue reply = parseOne(text.substr(text.rfind('\n', text.size() - 2U) + 1U));
    const std::string where = "/data";
    check(stringAt(reply, where + "/status") != "optimal" && stringAt(reply, where + "/correlationId") != "earlier-run",
          "earlier: the run's reply does not carry the earlier run's result (status '" +
              stringAt(reply, where + "/status") + "')");
    check(stringAt(reply, where + "/runId") != stale.filename().string(),
          "earlier: the run took a directory of its own (" + stringAt(reply, where + "/runId") + ")");
    conductor.shutdown();
}

// A RUN KEEPS ITS ENVELOPES: the application writes its terminal envelope and ends 0; the run's reply says the
// catalog kept it beside the run (ingestedEnvelopes 1).
void testRunKeepsItsEnvelopes()
{
    std::cout << "\n-- run.submit: the catalog keeps the run's envelopes --\n";
    const std::filesystem::path app = scratch("envelopes/app/pf_App");
    {
        std::ofstream script(app);
        script << "#!/bin/sh\n"
                  "out=results.json\n"
                  "while [ $# -gt 0 ]; do [ \"$1\" = --out ] && out=\"$2\"; shift; done\n"
                  "printf '{\"correlationId\":\"kept-run\",\"overall\":{\"status\":\"optimal\","
                  "\"objectiveValue\":7}}\\n' > \"$out\"\n"
                  "exit 0\n";
    }
    std::filesystem::permissions(app, std::filesystem::perms::owner_all);
    const std::filesystem::path document = scratch("envelopes/doc/kept.problem.json");
    std::ofstream(document) << "{\"schemaVersion\":\"pf.problem_definition.v1\","
                               "\"problem\":{\"id\":\"kept\",\"version\":\"1.0.0\"},"
                               "\"topology\":{\"rootNodeId\":\"root\"}}\n";
    pf_ConductorOptions options;
    options.socketPath = scratch("envelopes/conductor.sock").string();
    options.catalogDatabase = scratch("envelopes/catalog.sqlite").string();
    options.applicationDirectory = app.parent_path().string();
    options.runRoot = scratch("envelopes/runs/.keep").parent_path().string();
    pf_Conductor conductor;
    std::string error;
    if (!conductor.start(options, error))
    {
        check(false, "envelopes: the conductor starts (" + error + ")");
        return;
    }
    // a stored revision's run (the catalog keeps the runs of stored revisions, and their envelopes beside them)
    const std::string imported = conductor.answer(requestLine("spec.import", "{\"file\":\"" + document.string() + "\"}"));
    check(imported.find("\"ok\":true") != std::string::npos, "envelopes: the document is imported");
    const std::string text = conductor.answer(requestLine("run.submit", "{\"ref\":\"kept@1\"}"));
    const pf_JsonValue reply = parseOne(text.substr(text.rfind('\n', text.size() - 2U) + 1U));
    std::cout << "      " << text.substr(text.rfind('\n', text.size() - 2U) + 1U).substr(0, 300) << "\n";
    check(stringAt(reply, "/ok") == "true" && stringAt(reply, "/data/status") == "optimal",
          "envelopes: the run is optimal (ok " + stringAt(reply, "/ok") + ")");
    check(stringAt(reply, "/data/ingestedEnvelopes") == "1",
          "envelopes: the catalog kept the run's one envelope (ingestedEnvelopes " +
              stringAt(reply, "/data/ingestedEnvelopes") + ")");
    conductor.shutdown();
}

// RESULTS OF WHAT DOES NOT EXIST ARE not_found: results.query and results.follow for a run or an application neither the
// conductor nor its catalog knows answer not_found, naming it, as run.status does; an application stored with no run yet,
// and a run that ran, answer ok.
void testResultsOfNothingAreNotFound()
{
    std::cout << "\n-- results.query / results.follow: a run or an application that does not exist is not_found --\n";
    const std::filesystem::path app = scratch("results_nf/app/pf_App");
    {
        std::ofstream script(app);
        script << "#!/bin/sh\n"
                  "out=results.json\n"
                  "while [ $# -gt 0 ]; do [ \"$1\" = --out ] && out=\"$2\"; shift; done\n"
                  "printf '{\"correlationId\":\"nf-run\",\"final\":true,\"overall\":{\"status\":\"optimal\","
                  "\"objectiveValue\":7}}\\n' > \"$out\"\n"
                  "exit 0\n";
    }
    std::filesystem::permissions(app, std::filesystem::perms::owner_all);
    const std::filesystem::path stored = scratch("results_nf/doc/stored.problem.json");
    std::ofstream(stored) << "{\"schemaVersion\":\"pf.problem_definition.v1\","
                             "\"problem\":{\"id\":\"stored\",\"version\":\"1.0.0\"},"
                             "\"topology\":{\"rootNodeId\":\"root\"}}\n";
    const std::filesystem::path ran = scratch("results_nf/doc/ran.problem.json");
    std::ofstream(ran) << "{\"schemaVersion\":\"pf.problem_definition.v1\","
                          "\"problem\":{\"id\":\"ran\",\"version\":\"1.0.0\"},"
                          "\"topology\":{\"rootNodeId\":\"root\"}}\n";
    pf_ConductorOptions options;
    options.socketPath = scratch("results_nf/conductor.sock").string();
    options.catalogDatabase = scratch("results_nf/catalog.sqlite").string();
    options.applicationDirectory = app.parent_path().string();
    options.runRoot = scratch("results_nf/runs/.keep").parent_path().string();
    pf_Conductor conductor;
    std::string error;
    if (!conductor.start(options, error))
    {
        check(false, "results_nf: the conductor starts (" + error + ")");
        return;
    }
    const auto lastReply = [&](const std::string& verb, const std::string& args) {
        const std::string text = conductor.answer(requestLine(verb, args));
        return parseOne(text.substr(text.rfind('\n', text.size() - 2U) + 1U));
    };
    for (const char* verb : { "results.query", "results.follow" })
    {
        const pf_JsonValue noRun = lastReply(verb, "{\"runId\":\"no-such-run\"}");
        check(stringAt(noRun, "/ok") == "false" && stringAt(noRun, "/error/code") == "not_found" &&
                  stringAt(noRun, "/error/message") == "no run named 'no-such-run'",
              std::string(verb) + " --run no-such-run: not_found, naming the run (" + stringAt(noRun, "/error/code") + ")");
        const pf_JsonValue noApp = lastReply(verb, "{\"app\":\"no-such-app\"}");
        check(stringAt(noApp, "/ok") == "false" && stringAt(noApp, "/error/code") == "not_found" &&
                  stringAt(noApp, "/error/message") == "no application named 'no-such-app'",
              std::string(verb) + " no-such-app: not_found, naming the application (" +
                  stringAt(noApp, "/error/code") + ")");
    }
    // an application stored with no run yet: ok, nothing to show
    check(stringAt(lastReply("spec.import", "{\"file\":\"" + stored.string() + "\"}"), "/ok") == "true",
          "results_nf: the stored application is imported");
    const pf_JsonValue storedReply = lastReply("results.query", "{\"app\":\"stored\"}");
    check(stringAt(storedReply, "/ok") == "true" && stringAt(storedReply, "/data/runs") == "[]",
          "results.query of a stored application with no run: ok, no runs (" + stringAt(storedReply, "/ok") + ")");
    // a run that ran: ok, by its id and by its application
    check(stringAt(lastReply("spec.import", "{\"file\":\"" + ran.string() + "\"}"), "/ok") == "true",
          "results_nf: the application that runs is imported");
    const pf_JsonValue submitted = lastReply("run.submit", "{\"ref\":\"ran@1\"}");
    const std::string runId = stringAt(submitted, "/data/runId");
    const pf_JsonValue byRun = lastReply("results.query", "{\"runId\":\"" + runId + "\"}");
    check(!runId.empty() && stringAt(byRun, "/ok") == "true",
          "results.query of the run that ran (" + runId + "): ok (" + stringAt(byRun, "/ok") + ")");
    const pf_JsonValue byApp = lastReply("results.follow", "{\"app\":\"ran\"}");
    check(stringAt(byApp, "/ok") == "true", "results.follow of the application that ran: ok (" + stringAt(byApp, "/ok") + ")");
    conductor.shutdown();
}

// THE PING STATES THE CONDUCTOR'S SETTINGS: its catalog, application directory and run root, as the conductor uses
// them, so that a front end can name a setting on its command line that this conductor does not have.
void testPingStatesItsSettings()
{
    std::cout << "\n-- ping: the conductor states its catalog, application directory and run root --\n";
    const std::filesystem::path appDirectory = scratch("ping/app/.keep").parent_path();
    const std::filesystem::path runRoot = scratch("ping/runs/.keep").parent_path();
    pf_ConductorOptions options;
    options.socketPath = scratch("ping/conductor.sock").string();
    options.catalogDatabase = scratch("ping/catalog.sqlite").string();
    options.applicationDirectory = appDirectory.string();
    options.runRoot = runRoot.string();
    pf_Conductor conductor;
    std::string error;
    if (!conductor.start(options, error))
    {
        check(false, "ping: the conductor starts (" + error + ")");
        return;
    }
    const std::string text = conductor.answer(requestLine("ping", "{}"));
    const pf_JsonValue reply = parseOne(text.substr(text.rfind('\n', text.size() - 2U) + 1U));
    std::cout << "      " << text.substr(0, 400) << "\n";
    checkEqual(stringAt(reply, "/data/catalog"), options.catalogDatabase, "ping: the catalog it opened");
    checkEqual(stringAt(reply, "/data/appDir"), options.applicationDirectory, "ping: its application directory");
    checkEqual(stringAt(reply, "/data/runRoot"), options.runRoot, "ping: its run root");
    conductor.shutdown();
}

// A RUN CARRIES ITS PROOF WORD: the run's reply holds the results document's proofStatus beside its status -- a proven
// answer's (exit 0, an ok reply) and an answer's without a proof (exit 10, the run as the failure's detail).
void testRunCarriesItsProofWord()
{
    std::cout << "\n-- run.submit: the run carries its results document's proof word --\n";
    struct Case { const char* tag; const char* status; const char* proof; int exit; };
    const Case cases[] = { { "proof_proven", "optimal", "proven", 0 }, { "proof_unproven", "feasible", "unproven", 10 } };
    for (const Case& one : cases)
    {
        const std::string tag = one.tag;
        const std::filesystem::path app = scratch(tag + "/app/pf_App");
        {
            std::ofstream script(app);
            script << "#!/bin/sh\n"
                      "out=results.json\n"
                      "while [ $# -gt 0 ]; do [ \"$1\" = --out ] && out=\"$2\"; shift; done\n"
                      "printf '{\"correlationId\":\"proof-run\",\"final\":true,\"proofStatus\":\"" << one.proof
                   << "\",\"overall\":{\"status\":\"" << one.status << "\",\"objectiveValue\":7}}\\n' > \"$out\"\n"
                      "exit " << one.exit << "\n";
        }
        std::filesystem::permissions(app, std::filesystem::perms::owner_all);
        const std::filesystem::path document = scratch(tag + "/doc/proof.problem.json");
        std::ofstream(document) << "{\"schemaVersion\":\"pf.problem_definition.v1\","
                                   "\"problem\":{\"id\":\"proof\",\"version\":\"1.0.0\"},"
                                   "\"topology\":{\"rootNodeId\":\"root\"}}\n";
        pf_ConductorOptions options;
        options.socketPath = scratch(tag + "/conductor.sock").string();
        options.catalogDatabase = scratch(tag + "/catalog.sqlite").string();
        options.applicationDirectory = app.parent_path().string();
        options.runRoot = scratch(tag + "/runs/.keep").parent_path().string();
        pf_Conductor conductor;
        std::string error;
        if (!conductor.start(options, error))
        {
            check(false, tag + ": the conductor starts (" + error + ")");
            continue;
        }
        const std::string text = conductor.answer(requestLine("run.submit", "{\"file\":\"" + document.string() + "\"}"));
        const std::string last = text.substr(text.rfind('\n', text.size() - 2U) + 1U);
        const pf_JsonValue reply = parseOne(last);
        std::cout << "      " << tag << ": " << last.substr(0, 400) << "\n";
        const std::string where = (one.exit == 0) ? "/data" : "/error";
        check(stringAt(reply, where + "/status") == one.status && stringAt(reply, where + "/proofStatus") == one.proof,
              tag + ": the run's reply carries status " + one.status + " and proof word " + one.proof + " (got '" +
                  stringAt(reply, where + "/status") + "' / '" + stringAt(reply, where + "/proofStatus") + "')");
        conductor.shutdown();
    }
}

// AN ANSWER ON DISK BESIDE A CRASH: the application writes its terminal envelope and then ends on SIGSEGV; the run
// is read as the envelope says (optimal, 7) with its real exit 139 and the signal named. And one that ends on the
// signal before writing anything is a failed run, as before.
void testAnswerBesideACrash()
{
    std::cout << "\n-- run.submit: an answer on disk beside a crash --\n";
    for (const bool writes : { true, false })
    {
        const std::string tag = writes ? "crash_after" : "crash_before";
        const std::filesystem::path app = scratch(tag + "/app/pf_App");
        {
            std::ofstream script(app);
            script << "#!/bin/sh\n"
                      "out=results.json\n"
                      "while [ $# -gt 0 ]; do [ \"$1\" = --out ] && out=\"$2\"; shift; done\n";
            if (writes)
            {
                script << "printf '{\"correlationId\":\"crash-run\",\"overall\":{\"status\":\"optimal\","
                          "\"objectiveValue\":7}}\\n' > \"$out\"\n";
            }
            script << "kill -SEGV $$\n";
        }
        std::filesystem::permissions(app, std::filesystem::perms::owner_all);
        const std::filesystem::path document = scratch(tag + "/doc/crash.problem.json");
        std::ofstream(document) << "{\"schemaVersion\":\"pf.problem_definition.v1\","
                                   "\"problem\":{\"id\":\"crash\",\"version\":\"1.0.0\"},"
                                   "\"topology\":{\"rootNodeId\":\"root\"}}\n";
        pf_ConductorOptions options;
        options.socketPath = scratch(tag + "/conductor.sock").string();
        options.catalogDatabase = scratch(tag + "/catalog.sqlite").string();
        options.applicationDirectory = app.parent_path().string();
        options.runRoot = scratch(tag + "/runs/.keep").parent_path().string();
        pf_Conductor conductor;
        std::string error;
        if (!conductor.start(options, error))
        {
            check(false, tag + ": the conductor starts (" + error + ")");
            continue;
        }
        const std::string text = conductor.answer(requestLine("run.submit", "{\"file\":\"" + document.string() + "\"}"));
        const pf_JsonValue reply = parseOne(text.substr(text.rfind('\n', text.size() - 2U) + 1U));
        std::cout << "      " << tag << ": " << text.substr(text.rfind('\n', text.size() - 2U) + 1U).substr(0, 300) << "\n";
        if (writes)
        {
            check(stringAt(reply, "/ok") == "true" && stringAt(reply, "/data/status") == "optimal",
                  tag + ": the run reads as its envelope says, optimal (ok " + stringAt(reply, "/ok") + ")");
            check(stringAt(reply, "/data/exitCode") == "139", tag + ": its real exit 139 is kept");
            check(stringAt(reply, "/data/crashedWhileLeaving").find("signal 11") != std::string::npos,
                  tag + ": the reply names the signal it ended on");
        }
        else
        {
            check(stringAt(reply, "/ok") == "false", tag + ": with no answer written, the run failed");
        }
        conductor.shutdown();
    }
}

// A CRASHED RUN IS READ BY THE APPLICATION'S OWN EXIT RULES: the application writes a results document and then ends
// on SIGSEGV. An optimal final envelope that names a service error reads as pf_App would have exited on it, 9, a
// failed run; a document of a submission rejected before any result, 9; one with no final envelope, 3. Each run keeps
// its real exit 139 and names the exit it is read as.
void testCrashedRunReadsByTheApplicationsRules()
{
    std::cout << "\n-- run.submit: a crashed run is read by the application's exit rules --\n";
    struct Case { const char* tag; const char* json; const char* exit; };
    const Case cases[] = {
        { "errors", "{\\\"correlationId\\\":\\\"crash-run\\\",\\\"final\\\":true,\\\"overall\\\":{\\\"status\\\":\\\"optimal\\\","
                    "\\\"objectiveValue\\\":7,\\\"serviceErrors\\\":[{\\\"code\\\":\\\"transport.peer_lost\\\","
                    "\\\"scope\\\":\\\"subproblem:20048\\\"}]}}", "9" },
        { "rejected", "{\\\"correlationId\\\":\\\"crash-run\\\",\\\"final\\\":false,\\\"rejected\\\":true}", "9" },
        { "no_final", "{\\\"correlationId\\\":\\\"crash-run\\\",\\\"final\\\":false}", "3" },
    };
    for (const Case& one : cases)
    {
        const std::string tag = std::string("rules_") + one.tag;
        const std::filesystem::path app = scratch(tag + "/app/pf_App");
        {
            std::ofstream script(app);
            script << "#!/bin/sh\n"
                      "out=results.json\n"
                      "while [ $# -gt 0 ]; do [ \"$1\" = --out ] && out=\"$2\"; shift; done\n"
                      "printf '%s\\n' \"" << one.json << "\" > \"$out\"\n"
                      "kill -SEGV $$\n";
        }
        std::filesystem::permissions(app, std::filesystem::perms::owner_all);
        const std::filesystem::path document = scratch(tag + "/doc/crash.problem.json");
        std::ofstream(document) << "{\"schemaVersion\":\"pf.problem_definition.v1\","
                                   "\"problem\":{\"id\":\"crash\",\"version\":\"1.0.0\"},"
                                   "\"topology\":{\"rootNodeId\":\"root\"}}\n";
        pf_ConductorOptions options;
        options.socketPath = scratch(tag + "/conductor.sock").string();
        options.catalogDatabase = scratch(tag + "/catalog.sqlite").string();
        options.applicationDirectory = app.parent_path().string();
        options.runRoot = scratch(tag + "/runs/.keep").parent_path().string();
        pf_Conductor conductor;
        std::string error;
        if (!conductor.start(options, error))
        {
            check(false, tag + ": the conductor starts (" + error + ")");
            continue;
        }
        const std::string text = conductor.answer(requestLine("run.submit", "{\"file\":\"" + document.string() + "\"}"));
        const std::string last = text.substr(text.rfind('\n', text.size() - 2U) + 1U);
        const pf_JsonValue reply = parseOne(last);
        std::cout << "      " << tag << ": " << last.substr(0, 400) << "\n";
        check(stringAt(reply, "/ok") == "false", tag + ": the run failed, as pf_App's exit " + one.exit + " is a failure");
        check(text.find("\"exitCode\":139") != std::string::npos, tag + ": its real exit 139 is kept");
        check(text.find(std::string("(exit ") + one.exit + ")") != std::string::npos,
              tag + ": it is read as pf_App's exit for its document, " + one.exit);
        conductor.shutdown();
    }
}

// THE CONTROL SOCKET'S PATH IS NEVER A USER'S FILE: a regular file there is
// refused, and stays.
void testSocketPathIsARegularFile()
{
    std::cout << "\n-- start: a regular file at the socket path is not removed --\n";
    const std::filesystem::path path = scratch("regular/conductor.sock");
    std::ofstream(path) << "the user's file\n";
    pf_ConductorOptions options;
    options.socketPath = path.string();
    options.catalogDatabase = scratch("regular/catalog.sqlite").string();
    options.runRoot = scratch("regular/runs/.keep").parent_path().string();
    pf_Conductor conductor;
    std::string error;
    const bool started = conductor.start(options, error);
    check(!started, "regular: the conductor does not start on a regular file's path (" + error + ")");
    check(readText(path) == "the user's file\n", "regular: and the file is still there, whole");
    if (started) conductor.shutdown();
}

// A CAMPAIGN ENDS ON A STOP: an interval campaign waiting a minute for its
// next tick ends within seconds of the conductor's stop, saying why.
void testCampaignStops()
{
    std::cout << "\n-- campaign.start: a stop ends the campaign's wait --\n";
    const std::filesystem::path app = scratch("campaign/app/pf_App");
    {
        std::ofstream script(app);
        script << "#!/bin/sh\nexit 0\n";
    }
    std::filesystem::permissions(app, std::filesystem::perms::owner_all);
    const std::filesystem::path document = scratch("campaign/doc/every_minute.problem.json");
    std::ofstream(document) << "{\"schemaVersion\":\"pf.problem_definition.v1\","
                               "\"problem\":{\"id\":\"every_minute\",\"version\":\"1.0.0\"},"
                               "\"topology\":{\"rootNodeId\":\"root\"},"
                               "\"runSpec\":{\"mode\":\"interval\",\"intervalSeconds\":60,\"overlap\":\"skip\","
                               "\"stop\":{\"maxRuns\":3}}}\n";
    pf_ConductorOptions options;
    options.socketPath = scratch("campaign/conductor.sock").string();
    options.catalogDatabase = scratch("campaign/catalog.sqlite").string();
    options.applicationDirectory = app.parent_path().string();
    options.runRoot = scratch("campaign/runs/.keep").parent_path().string();
    pf_Conductor conductor;
    std::string error;
    if (!conductor.start(options, error))
    {
        check(false, "campaign: the conductor starts (" + error + ")");
        return;
    }
    const pf_JsonValue imported = parseOne(conductor.answer(
        requestLine("spec.import", "{\"file\":\"" + document.string() + "\"}")));
    check(imported.find("error") == nullptr, "campaign: the document imports (" + stringAt(imported, "/error/message") + ")");
    std::thread stopper([&conductor]() {
        pf_TestSleepFor(std::chrono::milliseconds(1500));
        conductor.requestStop();
    });
    const auto started = pf_RawClock::now();
    const std::string text = conductor.answer(requestLine("campaign.start", "{\"ref\":\"every_minute@1\",\"budgetSeconds\":120}"));
    const long long tookMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(pf_RawClock::now() - started).count();
    stopper.join();
    check(tookMs < 15000, "campaign: the campaign ended within seconds of the stop (" + std::to_string(tookMs) + " ms)");
    check(text.find("conductor_stopping") != std::string::npos, "campaign: and its stop reason says the conductor stopped");
    conductor.shutdown();
}

// Two run.submit at the same moment on one serving conductor: the second's child starts after the first's has ended
// (the application writes its start and its end, in milliseconds, to one log).
void testOneSubmissionAtATime()
{
    std::cout << "\n-- one submission at a time --\n";
    const std::filesystem::path appDir = scratch("one/app/.keep").parent_path();
    const std::filesystem::path log = scratch("one/app.log");
    {
        std::ofstream script(appDir / "pf_App");
        script << "#!/bin/sh\n"
                  "echo \"start $(date +%s%3N)\" >> \"" << log.string() << "\"\n"
                  "sleep 2\n"
                  "echo \"end $(date +%s%3N)\" >> \"" << log.string() << "\"\n";
    }
    std::filesystem::permissions(appDir / "pf_App", std::filesystem::perms::owner_all);
    const std::filesystem::path document = scratch("one/doc/one.problem.json");
    {
        std::ofstream out(document);
        out << "{\"schemaVersion\":\"pf.problem_definition.v1\","
               "\"problem\":{\"id\":\"one\",\"version\":\"1.0.0\"},"
               "\"topology\":{\"rootNodeId\":\"root\"}}\n";
    }
    const std::string socketPath = scratch("one/conductor.sock").string();
    const pid_t conductorPid = ::fork();
    if (conductorPid == 0)
    {
        pf_ConductorOptions options;
        options.socketPath = socketPath;
        options.catalogDatabase = scratch("one/catalog.sqlite").string();
        options.applicationDirectory = appDir.string();
        options.runRoot = scratch("one/runs/.keep").parent_path().string();
        options.childGraceSeconds = 1;
        pf_Conductor conductor;
        std::string error;
        if (!conductor.start(options, error)) ::_exit(1);
        ::_exit(conductor.serve());
    }
    bool answered = false;
    for (int attempt = 0; attempt < 200 && !answered; ++attempt)
    {
        answered = pf_ControlApi::Client::socketAnswers(socketPath);
        if (!answered) pf_TestSleepFor(std::chrono::microseconds(50000));
    }
    check(answered, "one: the conductor is answering");
    int status = 0;
    if (answered)
    {
        const std::string args = "{\"file\":\"" + document.string() + "\",\"wait\":30}";
        const pid_t first = forkClientCall(socketPath, "run.submit", args, scratch("one/first.txt"));
        const pid_t second = forkClientCall(socketPath, "run.submit", args, scratch("one/second.txt"));
        ::waitpid(first, &status, 0);
        ::waitpid(second, &status, 0);
        const std::string text = readText(log);
        std::cout << "      application log: " << text;
        std::vector<long long> starts, ends;
        std::istringstream lines(text);
        std::string word;
        long long ms = 0;
        while (lines >> word >> ms) (word == "start" ? starts : ends).push_back(ms);
        check(starts.size() == 2U && ends.size() == 2U, "one: both submissions ran");
        if (starts.size() == 2U && ends.size() == 2U)
        {
            check(starts[1] >= ends[0], "one: the second started after the first had ended");
        }
        check(readText(scratch("one/second.txt")).find("kind=ok") != std::string::npos, "one: the second's reply is ok");
    }
    pf_TestKillChild(conductorPid, SIGTERM);
    ::waitpid(conductorPid, &status, 0);
}

// A campaign.start that arrives while a run.submit's child is in flight is held behind it: the campaign's run starts
// after the first run has ended (the application writes each submission's start and end, in milliseconds, to one log;
// a dry run, the import's, writes nothing).
void testCampaignWaitsForARunInFlight()
{
    std::cout << "\n-- a campaign waits for a run in flight --\n";
    const std::filesystem::path appDir = scratch("held/app/.keep").parent_path();
    const std::filesystem::path log = scratch("held/app.log");
    {
        std::ofstream script(appDir / "pf_App");
        script << "#!/bin/sh\n"
                  "case \" $* \" in *\" --dry-run \"*) exit 0 ;; esac\n"
                  "echo \"start $(date +%s%3N)\" >> \"" << log.string() << "\"\n"
                  "sleep 2\n"
                  "echo \"end $(date +%s%3N)\" >> \"" << log.string() << "\"\n";
    }
    std::filesystem::permissions(appDir / "pf_App", std::filesystem::perms::owner_all);
    const std::filesystem::path document = scratch("held/doc/held.problem.json");
    {
        std::ofstream out(document);
        out << "{\"schemaVersion\":\"pf.problem_definition.v1\","
               "\"problem\":{\"id\":\"held\",\"version\":\"1.0.0\"},"
               "\"topology\":{\"rootNodeId\":\"root\"}}\n";
    }
    const std::string socketPath = scratch("held/conductor.sock").string();
    const pid_t conductorPid = ::fork();
    if (conductorPid == 0)
    {
        pf_ConductorOptions options;
        options.socketPath = socketPath;
        options.catalogDatabase = scratch("held/catalog.sqlite").string();
        options.applicationDirectory = appDir.string();
        options.runRoot = scratch("held/runs/.keep").parent_path().string();
        options.childGraceSeconds = 1;
        pf_Conductor conductor;
        std::string error;
        if (!conductor.start(options, error)) ::_exit(1);
        const std::string imported = conductor.answer(requestLine("spec.import", "{\"file\":\"" + document.string() + "\"}"));
        if (imported.find("\"error\"") != std::string::npos) ::_exit(2);
        ::_exit(conductor.serve());
    }
    bool answered = false;
    for (int attempt = 0; attempt < 200 && !answered; ++attempt)
    {
        answered = pf_ControlApi::Client::socketAnswers(socketPath);
        if (!answered) pf_TestSleepFor(std::chrono::microseconds(50000));
    }
    check(answered, "held: the conductor is answering");
    int status = 0;
    if (answered)
    {
        const pid_t run = forkClientCall(socketPath, "run.submit",
                                         "{\"file\":\"" + document.string() + "\",\"wait\":30}", scratch("held/run.txt"));
        pf_TestSleepFor(std::chrono::milliseconds(500));
        const pid_t campaign = forkClientCall(socketPath, "campaign.start", "{\"ref\":\"held@1\",\"budgetSeconds\":60}",
                                              scratch("held/campaign.txt"));
        ::waitpid(run, &status, 0);
        ::waitpid(campaign, &status, 0);
        const std::string text = readText(log);
        std::cout << "      application log: " << text;
        std::vector<long long> starts, ends;
        std::istringstream lines(text);
        std::string word;
        long long ms = 0;
        while (lines >> word >> ms) (word == "start" ? starts : ends).push_back(ms);
        check(starts.size() == 2U && ends.size() == 2U, "held: the run and the campaign's run both ran");
        if (starts.size() == 2U && ends.size() == 2U)
        {
            check(starts[1] >= ends[0], "held: the campaign's run started after the run in flight had ended");
        }
        check(readText(scratch("held/campaign.txt")).find("kind=ok") != std::string::npos, "held: the campaign's reply is ok");
    }
    pf_TestKillChild(conductorPid, SIGTERM);
    ::waitpid(conductorPid, &status, 0);
}

// spec.validate lifts the validation's error and warning lines into its refusals: a fake pf_App prints one of each in
// pf_App's own form and exits 4; and one that outlives the validation's deadline is reported as ended there.
void testValidateShowsItsReasons()
{
    std::cout << "\n-- spec.validate shows its reasons --\n";
    const std::filesystem::path document = scratch("validate/doc/refused.problem.json");
    {
        std::ofstream out(document);
        out << "{\"schemaVersion\":\"pf.problem_definition.v1\","
               "\"problem\":{\"id\":\"refused\",\"version\":\"1.0.0\"},"
               "\"topology\":{\"rootNodeId\":\"root\"}}\n";
    }
    for (int slow = 0; slow < 2; ++slow)
    {
        const std::string tag = slow ? "slow" : "findings";
        const std::filesystem::path app = scratch("validate/" + tag + "/app/pf_App");
        {
            std::ofstream script(app);
            if (slow)
                script << "#!/bin/sh\nsleep 30\nexit 0\n";
            else
                script << "#!/bin/sh\n"
                          "echo \"error [schema.engine_unknown] /topology/nodes/a/services/s/solver/engine: the engine 'nope' is not registered\"\n"
                          "echo \"warning [authoring.advisory] /topology: a plain advisory\" >&2\n"
                          "exit 4\n";
        }
        std::filesystem::permissions(app, std::filesystem::perms::owner_all);
        pf_ConductorOptions options;
        options.socketPath = scratch("validate/" + tag + "/conductor.sock").string();
        options.catalogDatabase = scratch("validate/" + tag + "/catalog.sqlite").string();
        options.applicationDirectory = app.parent_path().string();
        options.runRoot = scratch("validate/" + tag + "/runs/.keep").parent_path().string();
        options.validateSeconds = 2;
        pf_Conductor conductor;
        std::string error;
        if (!conductor.start(options, error))
        {
            check(false, "validate: the conductor starts on a scratch application (" + error + ")");
            continue;
        }
        const std::string text = conductor.answer(requestLine(
            "spec.validate", "{\"file\":\"" + document.string() + "\",\"sourceRoot\":\"" +
                                 document.parent_path().string() + "\"}"));
        std::cout << "      reply: " << text.substr(0, 600) << "\n";
        if (slow)
        {
            check(text.find("the validation did not finish: the child exceeded the conductor's deadline of 2s") != std::string::npos,
                  "validate: a validation its deadline ended says so, with the child's message");
        }
        else
        {
            check(text.find("error [schema.engine_unknown]") != std::string::npos,
                  "validate: the finding pf_App wrote as an error line is among the refusals");
            check(text.find("warning [authoring.advisory]") != std::string::npos,
                  "validate: the finding pf_App wrote as a warning line is among the refusals");
        }
    }
}

// A relative --app-dir, --pf-app, --run-root, --catalog-db or --socket is made absolute against the directory the
// conductor is started from: a child that changes into the application directory still finds the binary.
void testRelativePathsAreMadeAbsolute()
{
    std::cout << "\n-- relative path options are made absolute --\n";
    const std::string cwd = std::filesystem::current_path().string();
    const char* argv[] = {"pf_Conductor", "--app-dir", "pf-first/app", "--run-root", "./runs/../runs",
                          "--catalog-db", "cat/catalog.sqlite", "--pf-app", "pf-first/app/pf_App",
                          "--socket", "sock/conductor.sock"};
    pf_ConductorOptions options;
    bool usage = false, foreground = false;
    std::string error;
    check(pf_Conductor::parseOptions(static_cast<int>(sizeof(argv) / sizeof(argv[0])), const_cast<char**>(argv), options,
                                     usage, foreground, error),
          "relative: the options parse (" + error + ")");
    checkEqual(options.applicationDirectory, cwd + "/pf-first/app", "relative: --app-dir is absolute");
    checkEqual(options.runRoot, cwd + "/runs", "relative: --run-root is absolute and normal");
    checkEqual(options.catalogDatabase, cwd + "/cat/catalog.sqlite", "relative: --catalog-db is absolute");
    checkEqual(options.applicationBinary, cwd + "/pf-first/app/pf_App", "relative: --pf-app is absolute");
    checkEqual(options.socketPath, cwd + "/sock/conductor.sock", "relative: --socket is absolute");
}

// A directory that already exists keeps its mode: the socket's directory (here 2775, as a shared group directory)
// and the catalog's database directory (0755); a directory the call creates is 0700.
void testExistingDirectoryKeepsItsMode()
{
    std::cout << "\n-- an existing directory keeps its mode --\n";
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path shared = g_Scratch / "shared_group_dir";
    fs::create_directories(shared, ec);
    ::chmod(shared.c_str(), 02775);
    struct stat st;
    ::stat(shared.c_str(), &st);
    const mode_t sharedBefore = st.st_mode & 07777;
    std::string error;
    check(pf_ControlApi::ensureRuntimeDirectory((shared / "conductor.sock").string(), error),
          "existing: the socket's existing directory is accepted (" + error + ")");
    ::stat(shared.c_str(), &st);
    check((st.st_mode & 07777) == sharedBefore, "existing: the socket's existing directory keeps its mode (2775)");

    const fs::path made = g_Scratch / "made_here" / "run";
    check(pf_ControlApi::ensureRuntimeDirectory((made / "conductor.sock").string(), error),
          "existing: a directory the call creates is made (" + error + ")");
    ::stat(made.c_str(), &st);
    check((st.st_mode & 07777) == 0700, "existing: a directory the call creates is 0700");

    const fs::path catalogDir = g_Scratch / "catalog_dir";
    fs::create_directories(catalogDir, ec);
    ::chmod(catalogDir.c_str(), 0755);
    {
        pf_Catalog catalog;
        error.clear();
        check(catalog.open((catalogDir / "catalog.sqlite").string(), error),
              "existing: the catalog opens in an existing directory (" + error + ")");
    }
    ::stat(catalogDir.c_str(), &st);
    check((st.st_mode & 07777) == 0755, "existing: the catalog's existing directory keeps its mode (0755)");
}

// A document imported under a name without .problem.json (document.json) is validated by its catalog reference: the
// conductor exports the revision and hands pf_App the stored document, whatever its name.
void testStoredDocumentWhateverItsName()
{
    std::cout << "\n-- a stored document whatever its name --\n";
    const std::filesystem::path app = scratch("stored/app/pf_App");
    {
        std::ofstream script(app);
        script << "#!/bin/sh\necho \"PF_FAKE_ARGV $*\"\nexit 0\n";
    }
    std::filesystem::permissions(app, std::filesystem::perms::owner_all);
    const std::filesystem::path document = scratch("stored/doc/document.json");
    {
        std::ofstream out(document);
        out << "{\"schemaVersion\":\"pf.problem_definition.v1\","
               "\"catalog\":{\"applicationId\":\"stored_name\"},"
               "\"problem\":{\"id\":\"stored_name\",\"version\":\"1.0.0\"},"
               "\"topology\":{\"rootNodeId\":\"root\"}}\n";
    }
    pf_ConductorOptions options;
    options.socketPath = scratch("stored/conductor.sock").string();
    options.catalogDatabase = scratch("stored/catalog.sqlite").string();
    options.applicationDirectory = app.parent_path().string();
    options.runRoot = scratch("stored/runs/.keep").parent_path().string();
    pf_Conductor conductor;
    std::string error;
    if (!conductor.start(options, error))
    {
        check(false, "stored: the conductor starts on a scratch application (" + error + ")");
        return;
    }
    const std::string imported = conductor.answer(requestLine("spec.import", "{\"file\":\"" + document.string() + "\"}"));
    std::cout << "      import: " << imported.substr(0, 300) << "\n";
    const std::string text = conductor.answer(requestLine("spec.validate", "{\"ref\":\"stored_name@1\"}"));
    std::cout << "      validate: " << text.substr(0, 400) << "\n";
    check(text.find("produced no *.problem.json") == std::string::npos && text.find("holds no stored document") == std::string::npos,
          "stored: the export of the revision holds its document");
    check(text.find("\"valid\":true") != std::string::npos, "stored: pf_App ran on the stored document and the validation answers");
}

// A stop of a child whose standard input is closed: the stop's token meets a pipe with no reader, and the stopping
// process -- this one, at SIGPIPE's default disposition -- lives on.
void testStopOfAChildWithClosedStdin()
{
    std::cout << "\n-- a stop of a child whose stdin is closed --\n";
    const auto before = ::signal(SIGPIPE, SIG_DFL);
    int fds[2];
    check(::pipe(fds) == 0, "stop: a pipe is made");
    ::close(fds[0]);   // no reader is left on the pipe, before the child exists: the stop's write meets none, every time
    const pid_t child = ::fork();
    if (child == 0)
    {
        ::close(fds[1]);
        ::execl("/bin/sleep", "sleep", "30", static_cast<char*>(nullptr));
        ::_exit(127);
    }
    pf_Child::signalTerm(child, fds[1]);
    check(true, "stop: the stopping process lives on after the token met a pipe with no reader");
    int status = 0;
    ::waitpid(child, &status, 0);
    check(WIFSIGNALED(status) && WTERMSIG(status) == SIGTERM, "stop: the child ended by the stop's SIGTERM");
    ::close(fds[1]);
    ::signal(SIGPIPE, before);
}

int main(int argc, char* argv[])
{
    // NOTHING IN THIS SUITE MAY REACH A REAL INSTALLATION.  Both environment
    // variables that could point at one are overwritten before any code that
    // reads them runs.
    g_Scratch = std::filesystem::temp_directory_path() /
                ("pf_conductor_tests_" + std::to_string(static_cast<long>(::getpid())));
    std::error_code ec;
    std::filesystem::remove_all(g_Scratch, ec);
    std::filesystem::create_directories(g_Scratch, ec);

    ::setenv("PF_CONDUCTOR_SOCK", (g_Scratch / "default.sock").c_str(), 1);
    ::setenv("PF_CATALOG_DB", (g_Scratch / "default.sqlite").c_str(), 1);

    std::cout << "pf_Conductor_Tests -- scratch " << g_Scratch << "\n";

    if (argc <= 1)
    {
    testFraming();
    testVerbTable();
    testCapabilities();
    testAutostart();
    testSocketPath();
    testLock();
    testSocketRoundTrip();
    testRunSubmitWait();
    testPatchDocument();
    testExitReadings();
    testChildDeadline();
    testIdleConnection();
    testServingLoopUnderRun();
    }
    // ONE NAMED CASE when given one; every case otherwise
    const std::string which = (argc > 1) ? argv[1] : "all";
    if (which == "serving_loop") { testServingLoopUnderRun(); }
    else if (which == "earlier_result") { testEarlierRunsResult(); }
    else if (which == "regular_socket_path") { testSocketPathIsARegularFile(); }
    else if (which == "campaign_stop") { testCampaignStops(); }
    else if (which == "file_copy" || which == "other_application") { testSubmitConvertedChildren(which); }
    else if (which == "stop_closed_stdin") { testStopOfAChildWithClosedStdin(); }
    else if (which == "stored_document") { testStoredDocumentWhateverItsName(); }
    else if (which == "existing_directory") { testExistingDirectoryKeepsItsMode(); }
    else if (which == "relative_paths") { testRelativePathsAreMadeAbsolute(); }
    else if (which == "validate_reasons") { testValidateShowsItsReasons(); }
    else if (which == "one_submission") { testOneSubmissionAtATime(); }
    else if (which == "answer_beside_crash") { testAnswerBesideACrash(); }
    else if (which == "crash_by_app_rules") { testCrashedRunReadsByTheApplicationsRules(); }
    else if (which == "campaign_held") { testCampaignWaitsForARunInFlight(); }
    else if (which == "run_envelopes") { testRunKeepsItsEnvelopes(); }
    else if (which == "run_proof_word") { testRunCarriesItsProofWord(); }
    else if (which == "ping_settings") { testPingStatesItsSettings(); }
    else if (which == "results_not_found") { testResultsOfNothingAreNotFound(); }
    else if (which != "all")
    {
        std::cout << "unknown case '" << which << "'\n";
        return 2;
    }
    else
    {
    testDeployRestartVerb();
    testSubmitConvertedChildren("all");
    testEarlierRunsResult();
    testSocketPathIsARegularFile();
    testCampaignStops();
    testStopOfAChildWithClosedStdin();
    testStoredDocumentWhateverItsName();
    testExistingDirectoryKeepsItsMode();
    testRelativePathsAreMadeAbsolute();
    testValidateShowsItsReasons();
    testOneSubmissionAtATime();
    testAnswerBesideACrash();
    testRunKeepsItsEnvelopes();
    testRunCarriesItsProofWord();
    testPingStatesItsSettings();
    testResultsOfNothingAreNotFound();
    }

    std::filesystem::remove_all(g_Scratch, ec);

    std::cout << "\nchecks=" << g_Checks << " failures=" << g_Failures << "\n";
    return g_Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
