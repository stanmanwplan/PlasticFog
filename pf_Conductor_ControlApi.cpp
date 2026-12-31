//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_Conductor_ControlApi.h"

// The capability snapshot is READ from the two surfaces that decide it.
// pf_ProblemInput is the codec, already a PUBLIC dependency of this library.
// pf_SolverEngine.h is included READ-ONLY: this unit consumes
// the registry's describe surface and edits nothing behind it.
#include "pf_ProblemInput.h"
#include "pf_SolverEngine.h"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace pf_ControlApi
{

const char* const kErrorUnknownVerb = "unknown_verb";
const char* const kErrorVersionMismatch = "version_mismatch";
const char* const kErrorBadRequest = "bad_request";
const char* const kErrorNotFound = "not_found";
const char* const kErrorAmbiguous = "ambiguous";
const char* const kErrorInvalidDocument = "invalid_document";
const char* const kErrorRunFailed = "run_failed";
const char* const kErrorUnavailable = "unavailable";
const char* const kErrorInternal = "internal";

namespace
{

std::string compact(const pf_JsonValue& value)
{
    return value.dump(-1);
}

pf_JsonValue objectOrEmpty(const pf_JsonValue* value)
{
    if (value != nullptr && value->isObject()) return *value;
    return pf_JsonValue::object();
}

std::string environmentValue(const char* name)
{
    const char* raw = std::getenv(name);
    if (raw == nullptr) return std::string();
    return std::string(raw);
}

/**
 * A sockaddr_un path is a constant-size buffer, and silently truncating a path
 * into it produces a socket at a DIFFERENT path than the caller asked for --
 * which is worse than failing, because both endpoints truncate identically
 * only until one of them does not.
 */
bool fillSocketAddress(const std::string& path, sockaddr_un& address, std::string& error)
{
    std::memset(&address, 0, sizeof(address));
    address.sun_family = AF_UNIX;
    if (path.size() + 1U > sizeof(address.sun_path))
    {
        error = "socket path is too long for AF_UNIX (" + std::to_string(path.size()) +
                " bytes, limit " + std::to_string(sizeof(address.sun_path) - 1U) + "): " + path;
        return false;
    }
    std::memcpy(address.sun_path, path.c_str(), path.size());
    return true;
}

bool processIsAlive(long pid)
{
    if (pid <= 0) return false;
    if (::kill(static_cast<pid_t>(pid), 0) == 0) return true;
    return errno == EPERM;
}

} // namespace

//---------------------------------------------------------------------------
// Messages
//---------------------------------------------------------------------------

std::string encodeRequest(const Request& request)
{
    pf_JsonValue::Object object;
    object.emplace("v", pf_JsonValue(static_cast<std::int64_t>(request.version)));
    object.emplace("id", request.id);
    object.emplace("verb", pf_JsonValue(request.verb));
    object.emplace("args", request.args.isObject() ? request.args : pf_JsonValue::object());
    return compact(pf_JsonValue(std::move(object))) + "\n";
}

bool decodeRequest(
    const std::string& line,
    Request& request,
    std::string& errorCode,
    std::string& errorMessage)
{
    request = Request();

    pf_JsonValue parsed;
    const pf_Status status = pf_Json::parse(line, parsed);
    if (!status || !parsed.isObject())
    {
        errorCode = kErrorBadRequest;
        errorMessage = "a request line must be one JSON object";
        return false;
    }

    // The id is read FIRST and echoed even when everything else is wrong: a
    // client whose request is rejected still has to be able to match the
    // rejection to the request that caused it.
    if (const pf_JsonValue* id = parsed.find("id")) request.id = *id;

    const pf_JsonValue* version = parsed.find("v");
    std::int64_t versionNumber = 0;
    if (version == nullptr || !version->tryGetInt64(versionNumber))
    {
        errorCode = kErrorVersionMismatch;
        errorMessage = "a request must carry \"v\": " + std::to_string(kProtocolVersion);
        return false;
    }
    if (versionNumber != static_cast<std::int64_t>(kProtocolVersion))
    {
        errorCode = kErrorVersionMismatch;
        errorMessage = "this conductor speaks protocol version " +
                       std::to_string(kProtocolVersion) + "; the request said " +
                       std::to_string(versionNumber);
        return false;
    }
    request.version = static_cast<int>(versionNumber);

    const pf_JsonValue* verb = parsed.find("verb");
    if (verb == nullptr || !verb->isString() || verb->asString().empty())
    {
        errorCode = kErrorBadRequest;
        errorMessage = "a request must carry a non-empty \"verb\" string";
        return false;
    }
    request.verb = verb->asString();

    const pf_JsonValue* args = parsed.find("args");
    if (args != nullptr && !args->isObject())
    {
        errorCode = kErrorBadRequest;
        errorMessage = "\"args\" must be an object when present";
        return false;
    }
    request.args = objectOrEmpty(args);
    return true;
}

std::string encodeOk(const pf_JsonValue& id, const pf_JsonValue& data)
{
    pf_JsonValue::Object object;
    object.emplace("id", id);
    object.emplace("ok", pf_JsonValue(true));
    object.emplace("data", data.isObject() ? data : pf_JsonValue::object());
    return compact(pf_JsonValue(std::move(object))) + "\n";
}

std::string encodeDone(const pf_JsonValue& id)
{
    pf_JsonValue::Object object;
    object.emplace("id", id);
    object.emplace("ok", pf_JsonValue(true));
    object.emplace("done", pf_JsonValue(true));
    return compact(pf_JsonValue(std::move(object))) + "\n";
}

std::string encodeEvent(const pf_JsonValue& id, const pf_JsonValue& event)
{
    pf_JsonValue::Object object;
    object.emplace("id", id);
    object.emplace("event", event);
    return compact(pf_JsonValue(std::move(object))) + "\n";
}

std::string encodeError(
    const pf_JsonValue& id,
    const std::string& code,
    const std::string& message)
{
    return encodeError(id, code, message, pf_JsonValue::object());
}

std::string encodeError(
    const pf_JsonValue& id,
    const std::string& code,
    const std::string& message,
    const pf_JsonValue& detail)
{
    pf_JsonValue::Object error;
    error.emplace("code", pf_JsonValue(code));
    error.emplace("message", pf_JsonValue(message));
    if (detail.isObject())
    {
        for (const auto& entry : detail.asObject())
        {
            // "code" and "message" are the protocol's; a detail that tried to
            // overwrite them would make the reply lie about itself.
            if (entry.first == "code" || entry.first == "message") continue;
            error.emplace(entry.first, entry.second);
        }
    }

    pf_JsonValue::Object object;
    object.emplace("id", id);
    object.emplace("ok", pf_JsonValue(false));
    object.emplace("error", pf_JsonValue(std::move(error)));
    return compact(pf_JsonValue(std::move(object))) + "\n";
}

bool decodeReply(const std::string& line, Reply& reply, std::string& error)
{
    reply = Reply();

    pf_JsonValue parsed;
    const pf_Status status = pf_Json::parse(line, parsed);
    if (!status || !parsed.isObject())
    {
        error = "a reply line must be one JSON object";
        return false;
    }
    const pf_JsonValue* replyId = parsed.find("id");
    if (replyId == nullptr)
    {
        error = "a reply must carry an \"id\"";
        return false;
    }
    reply.id = *replyId;

    if (const pf_JsonValue* event = parsed.find("event"))
    {
        reply.kind = Reply::Kind::Event;
        reply.event = *event;
        return true;
    }

    const pf_JsonValue* ok = parsed.find("ok");
    bool okValue = false;
    if (ok == nullptr || !ok->tryGetBoolean(okValue))
    {
        error = "a terminal reply must carry a boolean \"ok\"";
        return false;
    }

    if (const pf_JsonValue* done = parsed.find("done")) done->tryGetBoolean(reply.done);

    if (okValue)
    {
        reply.kind = Reply::Kind::Ok;
        reply.data = objectOrEmpty(parsed.find("data"));
        return true;
    }

    reply.kind = Reply::Kind::Error;
    const pf_JsonValue* errorObject = parsed.find("error");
    if (errorObject == nullptr || !errorObject->isObject())
    {
        error = "a failed reply must carry an \"error\" object";
        return false;
    }
    if (const pf_JsonValue* code = errorObject->find("code")) code->tryGetString(reply.errorCode);
    if (const pf_JsonValue* message = errorObject->find("message"))
    {
        message->tryGetString(reply.errorMessage);
    }
    reply.errorDetail = *errorObject;
    return true;
}

//---------------------------------------------------------------------------
// Paths
//---------------------------------------------------------------------------

std::string socketPath()
{
    const std::string override = environmentValue("PF_CONDUCTOR_SOCK");
    if (!override.empty()) return override;

    const std::string home = environmentValue("HOME");
    if (home.empty()) return std::string();
    return home + "/.plasticfog/conductor.sock";
}

std::string lockPathFor(const std::string& socket)
{
    if (socket.empty()) return std::string();
    return socket + ".lock";
}

bool ensureRuntimeDirectory(const std::string& socket, std::string& error)
{
    if (socket.empty())
    {
        error = "no control socket path: neither PF_CONDUCTOR_SOCK nor HOME is set";
        return false;
    }

    const std::filesystem::path directory = std::filesystem::path(socket).parent_path();
    if (directory.empty()) return true;

    // A directory this call creates is made 0700; one that already exists keeps the mode its owner gave it (a
    // shared directory such as /tmp is not closed to its other users). The socket itself is 0600 either way (bind).
    std::error_code ec;
    const bool existed = std::filesystem::is_directory(directory, ec);
    std::filesystem::create_directories(directory, ec);
    if (ec && !std::filesystem::is_directory(directory))
    {
        error = "could not create " + directory.string() + ": " + ec.message();
        return false;
    }
    if (!existed && ::chmod(directory.c_str(), S_IRWXU) != 0)
    {
        error = "could not set mode 0700 on " + directory.string() + ": " + std::strerror(errno);
        return false;
    }
    return true;
}

//---------------------------------------------------------------------------
// The verb table
//---------------------------------------------------------------------------

const std::vector<std::string>& knownVerbs()
{
    static const std::vector<std::string> verbs = {
        "ping",
        "conductor.stop",
        "capabilities",
        "spec.import",
        "spec.show",
        "spec.search",
        "spec.validate",
        "spec.diff",
        "spec.export",
        "run.submit",
        "run.command",
        "run.status",
        // DEPLOYMENT.  The protocol version does NOT move: v1 gaining verbs it
        // named as coming is additive, and a client that never calls them
        // cannot tell the difference.
        "deploy.plan",
        "deploy.start",
        "deploy.status",
        "deploy.stop",
        // The operator's restart of ONE
        // instance of the live deployment.
        "deploy.restart",
        // REPEATED EXECUTION AND OBSERVATION.  results.* and logs.* are in the
        // table, and the deferred list below is empty. campaign.* is NEW rather
        // than deferred: v1 named no prefix for it.  The protocol version does
        // not move -- a v1 that gains verbs is additive, and a client that
        // never calls them cannot tell.
        "campaign.start",
        "campaign.status",
        "results.query",
        "results.follow",
        "logs.tail",
        // THE PROMPT PACK.  New rather than deferred: v1 named no
        // prefix for it.  The protocol version does not move; a v1 that gains
        // a verb is additive, and a client that never calls it cannot tell.
        "promptpack.build"};
    return verbs;
}

bool isKnownVerb(const std::string& verb)
{
    for (const std::string& known : knownVerbs())
    {
        if (known == verb) return true;
    }
    return false;
}

const std::vector<std::string>& deferredVerbPrefixes()
{
    // THE LIST IS EMPTY.  A prefix leaves it when its verbs are implemented,
    // rather than staying beside an implemented prefix, because a prefix that
    // is both deferred and answered is a document contradicting itself.
    // Empty is a real state and not a gap: it says this build defers no verb
    // it has named, which is a stronger statement than any non-empty list can
    // make.  The function stays because a verb named ahead of its
    // implementation needs somewhere honest to put it, and because the
    // capabilities document reports the list either way.
    static const std::vector<std::string> prefixes = {};
    return prefixes;
}

bool isDeferredVerb(const std::string& verb)
{
    for (const std::string& prefix : deferredVerbPrefixes())
    {
        if (verb.rfind(prefix, 0) == 0) return true;
    }
    return false;
}

//---------------------------------------------------------------------------
// Autostart
//---------------------------------------------------------------------------

Autostart autostartDecision(bool socketPresent, bool noAutostart)
{
    if (socketPresent) return Autostart::Connect;
    if (noAutostart) return Autostart::Suppressed;
    return Autostart::Spawn;
}

//---------------------------------------------------------------------------
// Capabilities
//---------------------------------------------------------------------------

namespace
{

//---------------------------------------------------------------------------
// THE ENGINE LIST IS SOURCED, NOT STATED.
//
// A hand-kept list has no way to notice that the thing it describes has
// moved: an engine the runtime executes would go on being reported as
// refused, the document would be wrong about the build it answers for, and
// nothing would fail.
//
// So no list is kept.  Every field below is READ, at the moment the
// verb is answered, from the two surfaces that already decide the answer:
//
//   THE CODEC (pf_ProblemInput, already linked by pf_conductor_api)
//     - the engine VOCABULARY is the pf_SolverEngine enum, so an engine a
//       document cannot name cannot appear here;
//     - `executable` is pf_ProblemInput::solverEngineIsExecutable(), the SAME
//       predicate pf_ProblemGraph_Builder consults to decide whether to attach
//       the runtime-compatibility note that refuses the submission.  The
//       document and the refusal cannot disagree, because there is one
//       predicate and no copy of it;
//     - `roles` is solverEngineAllowedForRole() asked once per service role.
//       Executable means "this build can run it somewhere"; roles says where.
//       highs is executable and still illegal at a priceMaster, and `roles`
//       is how the capabilities document says so.
//
//   THE BACKEND REGISTRY (pf_SolverEngineRegistry, Track 2's, included
//   READ-ONLY and linked as a library)
//     - `backend.registered` is the registry's own fact, deliberately
//       different from the codec's: an engine can be REGISTERED and NOT
//       executable, and collapsing the two would make that state unsayable.
//     - `backend.caps` is describeAll() CARRIED VERBATIM -- every key the
//       registry reports for that engine, copied through with no field list
//       here to keep in step.  That is what makes this forward-compatible:
//       a key describeAll gains (a probe outcome, with the reason a probe
//       failed) appears in this snapshot with no edit at this site.  A constant
//       list of caps keys would be the same drift in a smaller box.
//
// WHAT IS STILL STATED HERE, and why it cannot rot: `retiringPass`.  No
// runtime surface knows which pass retires a refusal -- that lives in the
// refusal inventory (docs/design/workbench_contract.md, pinned by
// tests/unit/pf_RefusalInventory_Tests.cpp).  It is emitted ONLY for an engine
// the codec reports as NOT executable, so the moment a pass retires the
// refusal the field disappears with the refusal it annotates.  A stale pass
// name cannot outlive the thing it names.
//
// `custom` is in the enum and is deliberately NOT emitted: it is the codec's
// sentinel for an engine outside the named vocabulary, not an engine anyone
// can ask for.  `dip` IS emitted and is deliberately NOT in the backend
// registry -- pf_SolverEngine.h records why at length (AlpsDecompModel::solve()
// is a COORDINATOR that selects its own IP solver, so registering it beside
// clp/cbc/symphony would put a thing that CALLS engines into the list of
// engines) -- which makes `dip` the case that proves the two sources are asked
// separately rather than one inferred from the other.
//---------------------------------------------------------------------------

/** `retiringPass`: the inventory entry that retires an engine's submit refusal. */
const char* retiringPassFor(pf_SolverEngine engine)
{
    switch (engine)
    {
        case pf_SolverEngine::CuOpt: return "E3";   // inventory entry 7
        default:                     return "";
    }
}

/**
 * One engine's entry in the capability snapshot.
 *
 * `backendRoot` is describeAll() parsed ONCE by the caller, so N engines cost
 * one parse rather than N.
 */
pf_JsonValue engineEntry(pf_SolverEngine engine, const pf_JsonValue& backendRoot)
{
    const std::string name = pf_ProblemInput::toString(engine);
    const bool executable = pf_ProblemInput::solverEngineIsExecutable(engine);

    pf_JsonValue::Object entry;
    entry.emplace("name", pf_JsonValue(name));
    entry.emplace("executable", pf_JsonValue(executable));

    // WHERE it may be selected, which is a different question from whether it
    // runs at all.  Asked once per role rather than restated, so the role table
    // keeps exactly one home.
    {
        const pf_ServiceRole roles[] = {
            pf_ServiceRole::PriceMaster,
            pf_ServiceRole::PriceSubproblem,
            pf_ServiceRole::ResourceMaster,
            pf_ServiceRole::ResourceSubproblem};
        pf_JsonValue::Array allowed;
        for (const pf_ServiceRole role : roles)
        {
            if (pf_ProblemInput::solverEngineAllowedForRole(engine, role))
            {
                allowed.emplace_back(pf_JsonValue(std::string(pf_ProblemInput::toString(role))));
            }
        }
        entry.emplace("roles", pf_JsonValue(std::move(allowed)));
    }

    // The backend half.  `registered: false` is a real state and not a gap: it
    // says the registry does not carry this name, which is different from
    // carrying it and declining to run it.
    {
        pf_JsonValue::Object backend;
        const pf_JsonValue* engines = backendRoot.find("engines");
        const pf_JsonValue* view =
            (engines != nullptr && engines->isObject()) ? engines->find(name) : nullptr;
        if (view != nullptr && !view->isObject()) view = nullptr;

        backend.emplace("registered", pf_JsonValue(view != nullptr));
        if (view != nullptr) backend.emplace("caps", *view);
        entry.emplace("backend", pf_JsonValue(std::move(backend)));
    }

    if (!executable)
    {
        entry.emplace("retiringPass", pf_JsonValue(std::string(retiringPassFor(engine))));
    }
    return pf_JsonValue(std::move(entry));
}

pf_JsonValue stringArray(const std::vector<std::string>& values)
{
    pf_JsonValue::Array array;
    array.reserve(values.size());
    for (const std::string& value : values) array.emplace_back(pf_JsonValue(value));
    return pf_JsonValue(std::move(array));
}

pf_JsonValue modeBlock(
    const std::vector<std::string>& executable,
    const std::vector<std::string>& refused)
{
    pf_JsonValue::Object block;
    block.emplace("executable", stringArray(executable));
    block.emplace("refused", stringArray(refused));
    return pf_JsonValue(std::move(block));
}

} // namespace

pf_JsonValue capabilitiesDocument()
{
    pf_JsonValue::Object document;

    document.emplace("schema", pf_JsonValue(std::string("pf.problem_definition.v1")));
    document.emplace("frontends", stringArray({"zimpl"}));
    document.emplace("coordinationMethods", stringArray({"dantzig_wolfe", "benders"}));

    // ENGINES: see THE ENGINE LIST IS SOURCED, NOT STATED, above.  Read from the codec and the backend
    // registry on every call; nothing about engines is stated in this file.
    //
    // The parse of describeAll() is checked rather than assumed.  A failure is
    // not fatal and is not hidden: the engines still report their codec facts,
    // and `engineBackendView` says the registry half could not be read.  A
    // capabilities verb that threw because a solver library moved would take
    // the whole front end down to report a field nobody asked for.
    {
        pf_JsonValue backendRoot;
        const pf_Status parsed =
            pf_Json::parse(pf_SolverEngineRegistry::describeAll(), backendRoot);
        document.emplace(
            "engineBackendView",
            pf_JsonValue(std::string(parsed ? "registry" : "unavailable")));

        const pf_SolverEngine ordered[] = {
            pf_SolverEngine::Symphony,
            pf_SolverEngine::Dip,
            pf_SolverEngine::Clp,
            pf_SolverEngine::Cbc,
            pf_SolverEngine::Highs,
            pf_SolverEngine::CuOpt};

        pf_JsonValue::Array engines;
        for (const pf_SolverEngine engine : ordered)
        {
            engines.emplace_back(engineEntry(engine, backendRoot));
        }
        document.emplace("engines", pf_JsonValue(std::move(engines)));
    }

    // spawn and auto are executable (refusal inventory entries W1 and W2,
    // retired): pf_Conductor_Supervisor spawns and owns
    // processes per a resolved plan, and an auto binding's arms are tried in
    // the document's own order.  The document reports the ratchet, so when the
    // ratchet moves the document moves with it or it starts lying.
    document.emplace("placementModes", modeBlock({"explicit", "query", "spawn", "auto"}, {}));

    // counted, continuous and interval are executable (refusal inventory
    // entries W3-W5, retired): pf_Conductor_RunScheduler
    // decides the tick, the overlap and the stop conditions, and pf_Conductor
    // drives one campaign per activation.  The document reports the ratchet, so
    // when the ratchet moves the document moves with it or it starts lying.
    //
    // 'cron' and 'event_triggered' are absent from BOTH lists and that is the
    // correct reading: they are not spellable in the schema at all, so they are
    // neither executable nor refused -- there is nothing to refuse.  Listing
    // them as refused would imply a document could ask for them.
    document.emplace("runSpecModes", modeBlock({"once", "counted", "continuous", "interval"}, {}));
    document.emplace("runSpecOverlap", modeBlock({"skip", "queue"}, {}));

    // The observability ratchet (refusal inventory entry W6, retired) is
    // reported too: a capabilities document that
    // reports one ratchet and not another reads as though the second does not
    // exist.
    document.emplace(
        "logDisplayModes", modeBlock({"none", "fanin", "per_service", "tmux"}, {}));

    // kind gpu is listed as a refusal (inventory entry 8), and a capabilities
    // document that
    // listed the engine ratchet but not the kind ratchet would read as though
    // the second did not exist.
    document.emplace("solverKinds", modeBlock({"cpu"}, {"gpu"}));

    document.emplace("updates", pf_JsonValue(true));
    document.emplace("commands", pf_JsonValue(true));

    // THE DEEP VALIDATOR.
    //
    // It is a TOP-LEVEL BOOLEAN because that is the shape this document already
    // uses for "this build has this facility": `updates` and `commands` are the
    // two above, and a reader who can already ask this document whether the
    // build takes commands should be able to ask it whether the build reviews a
    // document by COMPILING it.
    //
    // It is a CONSTANT rather than a probe, and the difference matters to a
    // reader: `--deep` is compiled into this binary (pf_DeepCheck.cpp, linked
    // into pf_App and reachable through `pf spec validate --deep`), so unlike
    // the engine entries beside it -- whose `executable` flags come from a
    // runtime probe of the backend registry, and whose cuOpt row is the one
    // field of this document that differs from machine to machine -- there is
    // nothing here for a probe to decide. A build either carries the reviewer
    // or does not, and this one does.
    document.emplace("deepValidator", pf_JsonValue(true));

    // THE DEPLOY PROVIDERS --
    // `local` (the conductor's own spawn), `launch` (pf_Launch on the conductor's host) and
    // `ssh` (pf_Launch over one ssh client on another host), the values a
    // deploy profile's hosts.<h>.provider takes (deployment_supervisor.md s11).
    // Constant, like deepValidator: a build either carries them or does not.
    document.emplace("deployProviders", stringArray({"local", "launch", "ssh"}));

    document.emplace("protocolVersion", pf_JsonValue(static_cast<std::int64_t>(kProtocolVersion)));
    document.emplace("verbs", stringArray(knownVerbs()));
    document.emplace("deferredVerbPrefixes", stringArray(deferredVerbPrefixes()));

    return pf_JsonValue(std::move(document));
}

//---------------------------------------------------------------------------
// Lock
//---------------------------------------------------------------------------

Lock::Lock() = default;

Lock::~Lock()
{
    release();
}

bool Lock::acquire(const std::string& lockPath, std::string& error)
{
    release();
    m_Path = lockPath;

    const int fd = ::open(lockPath.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, S_IRUSR | S_IWUSR);
    if (fd < 0)
    {
        error = "could not open the conductor lock " + lockPath + ": " + std::strerror(errno);
        return false;
    }

    // Read whatever the previous holder wrote BEFORE taking the lock, so a
    // takeover can name the process it replaced.
    long previousPid = 0;
    {
        char buffer[64] = {0};
        const ssize_t got = ::pread(fd, buffer, sizeof(buffer) - 1U, 0);
        if (got > 0) previousPid = std::strtol(buffer, nullptr, 10);
    }

    if (::flock(fd, LOCK_EX | LOCK_NB) != 0)
    {
        m_HeldByAnother = true;
        m_OtherPid = previousPid;
        ::close(fd);
        error = "another pf_Conductor already holds " + lockPath +
                (previousPid > 0 ? " (pid " + std::to_string(previousPid) + ")" : std::string());
        return false;
    }

    // The lock is ours.  If the file still named a pid, that conductor died
    // without releasing -- the kernel dropped its flock, the bytes stayed.
    if (previousPid > 0 && !processIsAlive(previousPid))
    {
        m_WasStale = true;
        m_StalePid = previousPid;
    }

    const std::string payload = std::to_string(static_cast<long>(::getpid())) + "\n";
    if (::ftruncate(fd, 0) != 0 || ::pwrite(fd, payload.data(), payload.size(), 0) < 0)
    {
        error = "could not record this conductor's pid in " + lockPath + ": " +
                std::strerror(errno);
        ::flock(fd, LOCK_UN);
        ::close(fd);
        return false;
    }

    m_Fd = fd;
    m_Held = true;
    return true;
}

bool Lock::recordOwner(std::string& error)
{
    if (!m_Held || m_Fd < 0)
    {
        error = "the conductor lock " + m_Path + " is not held, so it cannot be rewritten";
        return false;
    }
    const std::string payload = std::to_string(static_cast<long>(::getpid())) + "\n";
    if (::ftruncate(m_Fd, 0) != 0 || ::pwrite(m_Fd, payload.data(), payload.size(), 0) < 0)
    {
        error = "could not record this conductor's pid in " + m_Path + ": " + std::strerror(errno);
        return false;
    }
    return true;
}

bool Lock::held() const noexcept { return m_Held; }
bool Lock::heldByAnother() const noexcept { return m_HeldByAnother; }
long Lock::otherPid() const noexcept { return m_OtherPid; }
bool Lock::wasStale() const noexcept { return m_WasStale; }
long Lock::stalePid() const noexcept { return m_StalePid; }

void Lock::release()
{
    if (m_Fd >= 0)
    {
        ::flock(m_Fd, LOCK_UN);
        ::close(m_Fd);
        m_Fd = -1;
        if (!m_Path.empty()) ::unlink(m_Path.c_str());
    }
    m_Held = false;
    m_HeldByAnother = false;
    m_WasStale = false;
    m_OtherPid = 0;
    m_StalePid = 0;
}

//---------------------------------------------------------------------------
// Listener
//---------------------------------------------------------------------------

Listener::Listener() = default;

Listener::~Listener()
{
    close();
}

bool Listener::listen(const std::string& path, std::string& error)
{
    close();

    sockaddr_un address;
    if (!fillSocketAddress(path, address, error)) return false;

    // A LEFTOVER SOCKET IS REMOVED ONLY WHEN IT IS PROVED DEAD.  bind() fails
    // with EADDRINUSE on any existing file, live or not, so the file has to go
    // -- but unlinking a socket a live conductor is serving would silently
    // steal its clients.  A connect() that is refused is the proof.
    struct stat existing;
    if (::lstat(path.c_str(), &existing) == 0)
    {
        if (!S_ISSOCK(existing.st_mode))
        {
            error = path + " exists and is not a socket, so it is not removed; name another control socket";
            return false;
        }
        if (Client::socketAnswers(path))
        {
            error = "a pf_Conductor is already answering on " + path;
            return false;
        }
        // the proof: a connect() to it is REFUSED -- any other failure proves nothing
        {
            const int probe = ::socket(AF_UNIX, SOCK_STREAM, 0);
            const int refused = (probe < 0) ? 0
                : ((::connect(probe, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0
                    && errno == ECONNREFUSED) ? 1 : 0);
            const int probeErrno = errno;
            if (probe >= 0) ::close(probe);
            if (!refused)
            {
                error = "the control socket " + path + " could not be proved dead (" + std::strerror(probeErrno) +
                        "), so it is not removed";
                return false;
            }
        }
        if (::unlink(path.c_str()) != 0)
        {
            error = "could not remove the stale control socket " + path + ": " +
                    std::strerror(errno);
            return false;
        }
    }

    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
    {
        error = std::string("socket(AF_UNIX): ") + std::strerror(errno);
        return false;
    }

    // 0600 is set with fchmod-after-bind rather than by umask games: the
    // window between bind and chmod is this process's own, and the alternative
    // -- trusting the caller's umask -- is how a control socket becomes
    // world-writable on one machine and not another.
    if (::bind(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0)
    {
        error = "bind(" + path + "): " + std::strerror(errno);
        ::close(fd);
        return false;
    }
    if (::chmod(path.c_str(), S_IRUSR | S_IWUSR) != 0)
    {
        error = "could not set mode 0600 on " + path + ": " + std::strerror(errno);
        ::close(fd);
        ::unlink(path.c_str());
        return false;
    }
    if (::listen(fd, 16) != 0)
    {
        error = "listen(" + path + "): " + std::strerror(errno);
        ::close(fd);
        ::unlink(path.c_str());
        return false;
    }

    m_Fd = fd;
    m_Path = path;
    return true;
}

int Listener::acceptOne(int timeoutMs)
{
    if (m_Fd < 0) return -1;

    pollfd waiter;
    waiter.fd = m_Fd;
    waiter.events = POLLIN;
    waiter.revents = 0;

    const int ready = ::poll(&waiter, 1, timeoutMs);
    if (ready <= 0) return -1;

    const int connection = ::accept(m_Fd, nullptr, nullptr);
    return connection;
}

int Listener::fd() const noexcept { return m_Fd; }
const std::string& Listener::path() const noexcept { return m_Path; }

void Listener::close()
{
    if (m_Fd >= 0)
    {
        ::close(m_Fd);
        m_Fd = -1;
    }
    if (!m_Path.empty())
    {
        ::unlink(m_Path.c_str());
        m_Path.clear();
    }
}

//---------------------------------------------------------------------------
// Client
//---------------------------------------------------------------------------

Client::Client() = default;

Client::~Client()
{
    close();
}

bool Client::connect(const std::string& path, std::string& error)
{
    close();

    sockaddr_un address;
    if (!fillSocketAddress(path, address, error)) return false;

    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
    {
        error = std::string("socket(AF_UNIX): ") + std::strerror(errno);
        return false;
    }
    if (::connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0)
    {
        error = "connect(" + path + "): " + std::strerror(errno);
        ::close(fd);
        return false;
    }

    m_Fd = fd;
    m_Buffer.clear();
    return true;
}

void Client::close()
{
    if (m_Fd >= 0)
    {
        ::close(m_Fd);
        m_Fd = -1;
    }
    m_Buffer.clear();
}

bool Client::connected() const noexcept { return m_Fd >= 0; }

bool Client::call(
    const std::string& verb,
    const pf_JsonValue& args,
    Reply& reply,
    std::vector<pf_JsonValue>* events,
    std::string& error)
{
    if (m_Fd < 0)
    {
        error = "not connected to a conductor";
        return false;
    }

    Request request;
    request.version = kProtocolVersion;
    request.id = pf_JsonValue(static_cast<std::int64_t>(m_NextId++));
    request.verb = verb;
    request.args = args.isObject() ? args : pf_JsonValue::object();

    if (!writeAll(m_Fd, encodeRequest(request)))
    {
        error = std::string("could not send the request: ") + std::strerror(errno);
        return false;
    }

    for (;;)
    {
        std::string line;
        // No client-side deadline: run.submit legitimately blocks for as long
        // as the campaign runs, and a timeout here would abandon a submission
        // that is still working.  The conductor bounds the child, and the user
        // keeps SIGINT.
        const int got = readLine(m_Fd, m_Buffer, line, -1);
        if (got <= 0)
        {
            error = "the conductor closed the connection before answering";
            return false;
        }

        Reply decoded;
        std::string decodeError;
        if (!decodeReply(line, decoded, decodeError))
        {
            error = "unreadable reply from the conductor: " + decodeError;
            close();
            return false;
        }

        if (decoded.id != request.id)
        {
            error = "reply id does not match the outstanding request";
            close();
            return false;
        }

        if (decoded.kind == Reply::Kind::Event)
        {
            if (events != nullptr) events->push_back(decoded.event);
            continue;
        }

        reply = decoded;
        return true;
    }
}

bool Client::socketPresent(const std::string& path)
{
    if (path.empty()) return false;
    struct stat info;
    return ::stat(path.c_str(), &info) == 0;
}

bool Client::socketAnswers(const std::string& path)
{
    if (path.empty()) return false;

    sockaddr_un address;
    std::string ignored;
    if (!fillSocketAddress(path, address, ignored)) return false;

    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return false;
    const bool answered =
        ::connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0;
    ::close(fd);
    return answered;
}

//---------------------------------------------------------------------------
// Line I/O
//---------------------------------------------------------------------------

bool writeAll(int fd, const std::string& data)
{
    std::size_t sent = 0;
    while (sent < data.size())
    {
        const ssize_t wrote = ::write(fd, data.data() + sent, data.size() - sent);
        if (wrote < 0)
        {
            if (errno == EINTR) continue;
            return false;
        }
        if (wrote == 0) return false;
        sent += static_cast<std::size_t>(wrote);
    }
    return true;
}

int readLine(int fd, std::string& buffer, std::string& line, int timeoutMs)
{
    for (;;)
    {
        const std::string::size_type newline = buffer.find('\n');
        if (newline != std::string::npos)
        {
            line.assign(buffer, 0, newline);
            buffer.erase(0, newline + 1U);
            return 1;
        }

        pollfd waiter;
        waiter.fd = fd;
        waiter.events = POLLIN;
        waiter.revents = 0;

        const int ready = ::poll(&waiter, 1, timeoutMs);
        if (ready == 0) return 0;
        if (ready < 0)
        {
            if (errno == EINTR) continue;
            return -1;
        }

        char chunk[4096];
        const ssize_t got = ::read(fd, chunk, sizeof(chunk));
        if (got < 0)
        {
            if (errno == EINTR) continue;
            return -1;
        }
        if (got == 0) return -1;
        buffer.append(chunk, static_cast<std::size_t>(got));
    }
}

} // namespace pf_ControlApi
