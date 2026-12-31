//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// `pf` -- THE FRONT END.
//
// A thin client.  Every decision this program makes is about PRESENTATION and
// about which conductor to talk to; nothing about the catalog, the runtime or
// the problem schema is duplicated here.  If a question needs the store or the
// constellation to answer it, this program asks the conductor.
//
// TWO THINGS IT DOES DECIDE, AND WHY THEY BELONG HERE.
//
//   AUTOSTART.  A missing socket is not an error: `pf` starts a conductor and
//   connects to it.  The conductor's lifetime is then its OWN -- it detaches,
//   and this process exiting never takes it down -- because a resident daemon
//   whose life is tied to whichever CLI happened to start it is not resident.
//   --no-autostart suppresses this, and the suppression is a stated failure
//   rather than a silent one.
//
//   AMBIGUITY.  pf_Catalog::search returns a RANKED LIST, always, and its header
//   states plainly that choosing among candidates belongs to its caller.  This
//   is that caller.  A unique identity match is used directly; anything else
//   is either PROMPTED for (interactively) or FAILED with exit 4 and the list
//   printed (non-interactively).  A script that silently got whichever
//   revision ranked highest is a script that will one day run the wrong model.
//
// EXIT STATUS
//   0  the verb succeeded
//   1  the conductor answered with an error, or could not be reached
//   2  usage
//   4  ambiguous selection in a non-interactive invocation
//  10  `pf run`: the run ended with an answer and no proof (pf_App's own exit 10)

#include "pf_BuildStamp.h"
#include "pf_Conductor_ControlApi.h"
#include "pf_Json.h"
#include "pf_SubmissionExit.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

namespace
{

constexpr int kExitOk = 0;
constexpr int kExitError = 1;
constexpr int kExitUsage = 2;
constexpr int kExitAmbiguous = 4;
constexpr int kExitUnproven = 10;   // a run ended with an answer and no proof: pf_App's own exit 10

struct Invocation
{
    std::vector<std::string> words;   // the verb path plus its positional words
    bool json = false;
    bool noAutostart = false;
    bool help = false;

    std::string socketPath;
    std::string conductorBinary;

    // Passed through to an autostarted conductor, and to nothing else.
    std::string catalogDatabase;
    std::string applicationDirectory;
    std::string runRoot;
    std::string domain;
    std::string inforepoPort;

    // Verb options
    std::string view;
    std::string outDir;
    std::string sourceRoot;
    std::string file;
    std::string target;
    // `pf command patch --limit KEY=VALUE`, repeatable.
    std::vector<std::string> limits;
    std::string runId;
    std::string author;
    std::string note;
    std::string wait;
    std::string waitServices;
    std::string profile;

    // `spec validate --deep` also COMPILES every staged unit and
    // reports each failure as a stable code and a JSON pointer. It is passed
    // through to pf_App --dry-run --deep by the conductor; absent, the argv the
    // conductor builds carries no deep flag.
    bool deep = false;

    // `spec validate --deep --no-advisories` suppresses the
    // coverage.* INFORMATIONAL items from the report. It follows `deep`'s own
    // pattern exactly, for the same reason: emplaced ONLY when given, so the
    // args object a conductor sees without it carries no such flag. It changes
    // what is PRINTED and never an exit status, and it cannot
    // suppress an error.
    bool noAdvisories = false;

    // Campaign, results and logs options.
    bool follow = false;
    std::string exportPath;
    std::string services;
    std::string level;
    std::string terminal;
    std::string campaignId;
    std::string budget;
    std::string failTick;

    // The prompt pack.
    std::string mode;
    std::string packRoot;
};

void printUsage()
{
    std::cerr
        << "Usage: pf <command> [options]\n"
        << "\n"
        << "  pf ping\n"
        << "  pf conductor stop\n"
        << "  pf capabilities [--json]\n"
        << "  pf promptpack build --mode <m> [--pack-root DIR] [--out FILE|-]\n"
        << "  pf spec import <file> [--author A] [--note N]\n"
        << "  pf spec show <app[@rev]> [--view canonical|summary]\n"
        << "  pf spec search <text>\n"
        << "  pf spec validate <app[@rev]> | --file <f> [--source-root D] [--deep]\n"
        << "                 [--no-advisories]   suppress coverage.* informational items\n"
        << "  pf spec diff <a@r1> <a@r2>\n"
        << "  pf spec export <a@r> --out <dir>\n"
        << "  pf run <app[@rev]> [--wait SEC] [--wait-services SEC]\n"
        << "                 (--wait defaults to the definition's execution.results.waitSeconds)\n"
        << "  pf command <pause|resume|stop> [--target NODE] [--run ID] [--wait SEC]\n"
        << "  pf command patch --target <NODE|SERVICE_ID|MODEL> --limit KEY=VALUE [--limit ...]\n"
        << "                 [--run ID] [--wait SEC]   (from the next wait; this campaign only)\n"
        << "  pf status [--run ID]\n"
        << "  pf deploy plan <app[@rev]> [--profile NAME|FILE]\n"
        << "  pf deploy start <app[@rev]> [--profile NAME|FILE]\n"
        << "                 (local is built in; NAME reads $HOME/.plasticfog/profiles/NAME.json)\n"
        << "  pf deploy status\n"
        << "  pf deploy stop\n"
        << "  pf deploy restart <instance>     (the drain ladder on the row, then its action again)\n"
        << "  pf campaign start <app[@rev]> [--wait SEC] [--budget SEC]\n"
        << "  pf campaign status [--campaign ID]\n"
        << "  pf results <app> | --run ID [--follow] [--export FILE.jsonl]\n"
        << "  pf logs [--service a,b] [--follow] [--level debug|info|warning|error|fatal]\n"
        << "          [--terminal tmux]\n"
        << "\n"
        << "Global options:\n"
        << "  --json               Stable machine output. Available on every command.\n"
        << "  --no-autostart       Fail instead of starting a conductor.\n"
        << "  --socket PATH        Control socket. Default $PF_CONDUCTOR_SOCK, else\n"
        << "                       $HOME/.plasticfog/conductor.sock.\n"
        << "  --conductor PATH     The pf_Conductor binary to autostart.\n"
        << "                       Default $PF_CONDUCTOR_BIN, else the one beside pf.\n"
        << "\n"
        << "Passed through to an autostarted conductor only (a conductor already answering\n"
        << "keeps its own settings, and pf names each one given that differs):\n"
        << "  --catalog-db PATH    --app-dir DIR    --run-root DIR\n"
        << "  --domain N           --inforepo-port P\n";
}

std::string environmentValue(const char* name)
{
    const char* raw = std::getenv(name);
    return raw == nullptr ? std::string() : std::string(raw);
}

/** The directory this binary lives in, so an autostart finds its sibling conductor. */
std::string ownDirectory()
{
    char buffer[4096] = {0};
    const ssize_t got = ::readlink("/proc/self/exe", buffer, sizeof(buffer) - 1U);
    if (got <= 0) return std::string();
    return std::filesystem::path(std::string(buffer, static_cast<std::size_t>(got)))
        .parent_path()
        .string();
}

bool parse(int argc, char* argv[], Invocation& invocation, std::string& error)
{
    for (int i = 1; i < argc; ++i)
    {
        const std::string argument = argv[i];
        const auto next = [&](std::string& target) -> bool {
            if (i + 1 >= argc)
            {
                error = argument + " needs a value";
                return false;
            }
            target = argv[++i];
            return true;
        };
        // A WHOLE-NUMBER OPTION is one: digits only (at most 18), refused otherwise, so that it never reaches the
        // conductor as 0 or as the number its text begins with.
        const auto nextWhole = [&](std::string& target) -> bool {
            if (!next(target)) return false;
            if (target.empty() || target.size() > 18U || target.find_first_not_of("0123456789") != std::string::npos)
            {
                error = argument + " wants a whole number, got '" + target + "'";
                return false;
            }
            return true;
        };

        if (argument == "--help" || argument == "-h") { invocation.help = true; }
        else if (argument == "--json") { invocation.json = true; }
        else if (argument == "--no-autostart") { invocation.noAutostart = true; }
        else if (argument == "--socket") { if (!next(invocation.socketPath)) return false; }
        else if (argument == "--conductor") { if (!next(invocation.conductorBinary)) return false; }
        else if (argument == "--catalog-db") { if (!next(invocation.catalogDatabase)) return false; }
        else if (argument == "--app-dir")
        {
            if (!next(invocation.applicationDirectory)) return false;
        }
        else if (argument == "--run-root") { if (!next(invocation.runRoot)) return false; }
        else if (argument == "--domain") { if (!next(invocation.domain)) return false; }
        else if (argument == "--inforepo-port")
        {
            if (!next(invocation.inforepoPort)) return false;
        }
        else if (argument == "--view") { if (!next(invocation.view)) return false; }
        else if (argument == "--out") { if (!next(invocation.outDir)) return false; }
        else if (argument == "--file") { if (!next(invocation.file)) return false; }
        else if (argument == "--source-root") { if (!next(invocation.sourceRoot)) return false; }
        else if (argument == "--target") { if (!next(invocation.target)) return false; }
        else if (argument == "--limit")
        {
            std::string limit;
            if (!next(limit)) return false;
            invocation.limits.push_back(limit);
        }
        else if (argument == "--run") { if (!next(invocation.runId)) return false; }
        else if (argument == "--author") { if (!next(invocation.author)) return false; }
        else if (argument == "--note") { if (!next(invocation.note)) return false; }
        else if (argument == "--wait") { if (!nextWhole(invocation.wait)) return false; }
        else if (argument == "--wait-services")
        {
            if (!nextWhole(invocation.waitServices)) return false;
        }
        else if (argument == "--profile") { if (!next(invocation.profile)) return false; }
        else if (argument == "--follow") { invocation.follow = true; }
        else if (argument == "--deep") { invocation.deep = true; }
        else if (argument == "--no-advisories") { invocation.noAdvisories = true; }
        else if (argument == "--export") { if (!next(invocation.exportPath)) return false; }
        else if (argument == "--service") { if (!next(invocation.services)) return false; }
        else if (argument == "--level") { if (!next(invocation.level)) return false; }
        else if (argument == "--terminal") { if (!next(invocation.terminal)) return false; }
        else if (argument == "--campaign") { if (!next(invocation.campaignId)) return false; }
        else if (argument == "--budget") { if (!nextWhole(invocation.budget)) return false; }
        else if (argument == "--fail-tick") { if (!nextWhole(invocation.failTick)) return false; }
        else if (argument == "--mode") { if (!next(invocation.mode)) return false; }
        else if (argument == "--pack-root") { if (!next(invocation.packRoot)) return false; }
        else if (argument.rfind("--", 0) == 0)
        {
            error = "unknown option '" + argument + "'";
            return false;
        }
        else if (argument.size() > 1U && argument[0] == '-')
        {
            // A SINGLE-DASH spelling is refused here rather than falling
            // through to the positional list. Nothing downstream would have
            // noticed it: positional(index) simply returns "" past the end and
            // no verb counts its words, so `-deep` would sit in `words` with the
            // deep flag unset and a shallow validation be reported as a pass.
            // The same silence dropped `-json` (a script then parses human
            // output) and `-follow`. Every option this CLI defines takes two
            // dashes; the only one-dash spelling is -h, matched above.
            error = "unknown option '" + argument + "'; options take two dashes"
                " (did you mean '-" + argument + "'?)";
            return false;
        }
        else
        {
            invocation.words.push_back(argument);
        }
    }
    return true;
}

//---------------------------------------------------------------------------
// Autostart
//---------------------------------------------------------------------------

std::string conductorBinaryFor(const Invocation& invocation)
{
    if (!invocation.conductorBinary.empty()) return invocation.conductorBinary;
    const std::string fromEnvironment = environmentValue("PF_CONDUCTOR_BIN");
    if (!fromEnvironment.empty()) return fromEnvironment;
    const std::string directory = ownDirectory();
    if (directory.empty()) return std::string("pf_Conductor");
    return (std::filesystem::path(directory) / "pf_Conductor").string();
}

/**
 * Start a conductor and wait for it to answer.
 *
 * The child is spawned WITHOUT --foreground, so it detaches: the intermediate
 * process exits as soon as the daemon exists, this waitpid returns, and the
 * daemon outlives this CLI.  Its stdout and stderr go to a log beside the
 * socket rather than to this terminal, because a background daemon writing
 * onto a foreground command's output is how a machine-readable stream stops
 * being machine-readable.
 */
bool autostart(const Invocation& invocation, const std::string& socketPath, std::string& error)
{
    const std::string binary = conductorBinaryFor(invocation);
    std::error_code ec;
    if (!std::filesystem::exists(binary, ec))
    {
        error = "no pf_Conductor to start at " + binary;
        return false;
    }

    std::vector<std::string> arguments = {"--socket", socketPath};
    const auto pass = [&](const char* flag, const std::string& value) {
        if (value.empty()) return;
        arguments.push_back(flag);
        arguments.push_back(value);
    };
    pass("--catalog-db", invocation.catalogDatabase);
    pass("--app-dir", invocation.applicationDirectory);
    pass("--run-root", invocation.runRoot);
    pass("--domain", invocation.domain);
    pass("--inforepo-port", invocation.inforepoPort);

    const std::string logPath = socketPath + ".log";

    const pid_t pid = ::fork();
    if (pid < 0)
    {
        error = std::string("fork failed: ") + std::strerror(errno);
        return false;
    }
    if (pid == 0)
    {
        // THE CONDUCTOR NEVER HOLDS THE CALLER'S OUTPUT. Its log is beside the socket, in a directory made here before
        // the log is opened; where the log still cannot be opened its output goes to /dev/null, never to the stdout
        // and stderr of the command that started it (a pipe it held would never end).
        const int devNull = ::open("/dev/null", O_RDWR);
        std::string directoryError;
        (void)pf_ControlApi::ensureRuntimeDirectory(socketPath, directoryError);
        int log = ::open(logPath.c_str(), O_WRONLY | O_CREAT | O_APPEND, S_IRUSR | S_IWUSR);
        if (log < 0) log = devNull;
        if (devNull >= 0) ::dup2(devNull, STDIN_FILENO);
        if (log >= 0)
        {
            ::dup2(log, STDOUT_FILENO);
            ::dup2(log, STDERR_FILENO);
        }
        if (log > STDERR_FILENO && log != devNull) ::close(log);
        if (devNull > STDERR_FILENO) ::close(devNull);

        std::vector<char*> argv;
        std::string program = binary;
        argv.push_back(const_cast<char*>(program.c_str()));
        for (const std::string& argument : arguments)
        {
            argv.push_back(const_cast<char*>(argument.c_str()));
        }
        argv.push_back(nullptr);
        ::execv(binary.c_str(), argv.data());
        ::_exit(127);
    }

    int status = 0;
    ::waitpid(pid, &status, 0);

    // The daemon has forked away by this point, but "has forked" and "is listening"
    // are different instants.  Poll for an answering socket rather than
    // sleeping a guessed interval.
    for (int attempt = 0; attempt < 200; ++attempt)
    {
        if (pf_ControlApi::Client::socketAnswers(socketPath)) return true;
        ::usleep(50000);
    }
    // THE DAEMON'S OWN DIAGNOSIS IS SURFACED, not just pointed at.
    //
    // Measured while writing this: a socket path one byte over the AF_UNIX
    // limit made pf_Conductor refuse to bind and say exactly why, and this
    // message reported only "nothing answered" -- pointing at a log the user
    // then had to go and read. A front end that has the reason in a file it
    // just wrote and prints a symptom instead is making the user do its work.
    error = "started " + binary + " but nothing answered on " + socketPath + " within 10s";
    {
        std::ifstream log(logPath);
        std::vector<std::string> lines;
        std::string line;
        while (std::getline(log, line))
        {
            if (!line.empty()) lines.push_back(line);
        }
        const std::size_t show = lines.size() < 5U ? lines.size() : 5U;
        for (std::size_t i = lines.size() - show; i < lines.size(); ++i)
        {
            error += "\n    " + lines[i];
        }
        if (lines.empty()) error += "\n    (" + logPath + " is empty)";
    }
    return false;
}

//---------------------------------------------------------------------------
// Presentation
//---------------------------------------------------------------------------

std::string field(const pf_JsonValue& data, const char* key)
{
    const pf_JsonValue* value = data.find(key);
    if (value == nullptr) return std::string();
    if (value->isString()) return value->asString();
    return value->dump(-1);
}

std::vector<std::string> stringsOf(const pf_JsonValue& data, const char* key)
{
    std::vector<std::string> values;
    const pf_JsonValue* array = data.find(key);
    if (array == nullptr || !array->isArray()) return values;
    for (const pf_JsonValue& entry : array->asArray())
    {
        std::string text;
        if (entry.tryGetString(text)) values.push_back(text);
    }
    return values;
}

void printCandidates(const pf_JsonValue& candidates, std::ostream& out)
{
    if (!candidates.isArray()) return;
    int index = 0;
    for (const pf_JsonValue& candidate : candidates.asArray())
    {
        ++index;
        out << "  [" << index << "] " << field(candidate, "app") << "@" << field(candidate, "rev")
            << "  " << field(candidate, "matchKind") << "  score " << field(candidate, "score");
        const std::string title = field(candidate, "title");
        if (!title.empty()) out << "\n      " << title;
        const std::string snippet = field(candidate, "snippet");
        if (!snippet.empty()) out << "\n      " << snippet;
        out << "\n";
    }
}

/** Emit the reply's data verbatim under --json.  Deterministic by construction. */
void printJson(const pf_JsonValue& value)
{
    std::cout << value.dump(2) << "\n";
}

// a failed reply for a JSON client: its detail, and beside it the reply's code and message
pf_JsonValue errorReplyJson(const pf_ControlApi::Reply& reply)
{
    pf_JsonValue::Object data;
    if (reply.errorDetail.isObject())
    {
        data = reply.errorDetail.asObject();
    }
    else
    {
        data.emplace("detail", reply.errorDetail);
    }
    data["errorCode"] = pf_JsonValue(reply.errorCode);
    data["errorMessage"] = pf_JsonValue(reply.errorMessage);
    return pf_JsonValue(std::move(data));
}

/**
 * Write ONE JSON OBJECT PER LINE, compact and deterministic (pf_Json's lexical
 * key order), to a file the caller named.
 *
 * THE EXPORT IS THE REPLAY-EQUALITY ORACLE'S INPUT, so its shape is decided by
 * what that comparison needs: one line per RESULT EVENT and nothing else -- no
 * header, no trailer, no summary object -- because a line that is not an event
 * is a line the comparison would have to know to skip, and every such rule is
 * a place the oracle can silently stop testing what it names.
 *
 * Events from a streaming verb are written when there are any; otherwise the
 * reply's own data.events array is.  Both carry the same objects.
 */
bool exportJsonLines(
    const std::string& path,
    const pf_JsonValue& data,
    const std::vector<pf_JsonValue>& events,
    std::string& error)
{
    std::ofstream out(path, std::ios::out | std::ios::binary | std::ios::trunc);
    if (!out)
    {
        error = "could not open " + path + " for writing";
        return false;
    }

    std::size_t written = 0U;
    for (const pf_JsonValue& event : events)
    {
        out << event.dump(-1) << "\n";
        ++written;
    }
    if (written == 0U)
    {
        const pf_JsonValue* rows = data.find("events");
        if (rows != nullptr && rows->isArray())
        {
            for (const pf_JsonValue& row : rows->asArray())
            {
                out << row.dump(-1) << "\n";
                ++written;
            }
        }
    }
    out.flush();
    if (!out)
    {
        error = "could not write " + path;
        return false;
    }
    return true;
}

// THE PACK AND ITS REPORT, written so that a failure publishes no pack. With no --out file the report goes to
// stderr FIRST and the pack to stdout after it, so `pf promptpack build --mode m > pack.txt` yields the pack and
// nothing else, and a report that cannot be written leaves the pack unwritten. When --out named a file the conductor
// has already written the pack there; the report is the whole of what belongs on stdout, and a report that cannot be
// written removes that file. Under --json the reply's data is the report (with the pack in it). False on any failed
// write, the reason on stderr.
bool printPromptPackBuild(const pf_JsonValue& data, bool json)
{
    const std::string outPath = field(data, "out");
    const bool wroteFile = !outPath.empty();
    bool written = true;
    if (json)
    {
        printJson(data);
        std::cout.flush();
        written = static_cast<bool>(std::cout);
    }
    else
    {
        std::ostream& report = wroteFile ? std::cout : std::cerr;
        report << "prompt pack  mode " << field(data, "mode") << "  packVersion "
               << field(data, "packVersion") << "\n"
               << "  root       " << field(data, "packRoot") << "\n"
               << "  snapshot   " << field(data, "snapshotComponent")
               << (field(data, "snapshotRegenerated") == "true" ? "   REGENERATED"
                                                                : "   read from disk")
               << "\n";
        const std::string snapshotError = field(data, "snapshotError");
        if (!snapshotError.empty()) report << "  WARNING    " << snapshotError << "\n";

        const pf_JsonValue* components = data.find("components");
        if (components != nullptr && components->isArray())
        {
            for (const pf_JsonValue& component : components->asArray())
            {
                report << "  " << field(component, "words") << " words  "
                       << field(component, "bytes") << " bytes  "
                       << field(component, "path") << "\n";
            }
        }
        report << "  TOTAL      " << field(data, "totalWords") << " words, "
               << field(data, "totalBytes") << " bytes\n"
               << "  sha256     " << field(data, "sha256") << "\n";
        if (wroteFile) report << "  written to " << outPath << "\n";
        report.flush();
        written = static_cast<bool>(report);

        if (written && !wroteFile)
        {
            const pf_JsonValue* pack = data.find("pack");
            if (pack != nullptr && pack->isString()) std::cout << pack->asString();
            std::cout.flush();
            written = static_cast<bool>(std::cout);
        }
    }
    if (written) return true;
    if (wroteFile)
    {
        std::error_code ignored;
        std::filesystem::remove(outPath, ignored);
        std::cerr << "pf: the prompt pack's report could not be written; the pack written to " << outPath
                  << " is removed\n";
    }
    else
    {
        std::cerr << "pf: the prompt pack or its report could not be written\n";
    }
    return false;
}

/** pf_App's exit for a run, from the run's `exitCode`; -1 where the run carries none. */
int runExitOf(const pf_JsonValue& run)
{
    const pf_JsonValue* value = run.find("exitCode");
    std::int64_t code = -1;
    if (value == nullptr || !value->tryGetInt64(code)) return -1;
    return static_cast<int>(code);
}

/**
 * A run whose pf_App exited 10 ended with an answer and no proof (`feasible`, or a limit with its point and bound):
 * its summary is printed as an answer, and pf exits 10, apart from a failed submission's 1 and a proven answer's 0.
 */
bool runEndedUnproven(const pf_JsonValue& run)
{
    return runExitOf(run) == pf_Submit_Flow::exit_Feasible && field(run, "runId") != "";
}

/**
 * A RUN'S SUMMARY: its status with the proof word beside it, its objective, pf_App's exit and where its results are.
 * \p failure is the conductor's message for a run that did not succeed (empty for one that did): the summary then
 * names the reason pf_App's exit stands for, and the path of the run's log.
 */
void printRunSummary(const pf_JsonValue& data, const std::string& failure)
{
    const std::string proof = field(data, "proofStatus");
    std::cout << "run " << field(data, "runId") << "\n"
              << "  status       " << field(data, "status") << (proof.empty() ? std::string() : " / " + proof)
              << "\n"
              << "  objective    "
              << (data.find("objective") != nullptr ? field(data, "objective") : std::string("(not observed)"))
              << "\n"
              << "  exit         " << field(data, "exitCode") << "\n";
    // A degraded completion says so, once.
    if (data.find("warning") != nullptr)
    {
        std::cout << "  warning      " << field(data, "warning") << "\n";
    }
    const bool unproven = runEndedUnproven(data);
    if (!failure.empty() || unproven)
    {
        // The reason: what pf_App's exit means, unless the conductor ended the child itself, whose own message says why.
        const bool endedByConductor = field(data, "timedOut") == "true" || field(data, "stopped") == "true";
        const std::string meaning = pf_Submit_Flow::exitMeaning(runExitOf(data));
        const std::string reason = (!endedByConductor && !meaning.empty()) ? meaning : failure;
        if (!reason.empty()) std::cout << "  reason       " << reason << "\n";
    }
    std::cout << "  results      " << field(data, "resultsPath") << "\n"
              << "  correlation  " << field(data, "correlationId") << "\n";
    if (!failure.empty() || unproven)
    {
        std::cout << "  log          " << field(data, "logPath") << "\n";
    }
}

/** A path in the form the conductor states its own: absolute against this directory, lexically normal. */
std::string conductorPathForm(const std::string& path)
{
    std::error_code ec;
    const std::filesystem::path absolute = std::filesystem::absolute(path, ec);
    return ec ? path : absolute.lexically_normal().string();
}

/** A whole number in the form the conductor states its own (`0440` is `440`); the text itself where it is not one. */
std::string conductorNumberForm(const std::string& text)
{
    if (text.empty() || text.size() > 18U || text.find_first_not_of("0123456789") != std::string::npos) return text;
    return std::to_string(std::stoll(text));
}

/**
 * AN OPTION THAT SETS UP A CONDUCTOR IS NOT APPLIED TO ONE THAT ALREADY ANSWERS. Each of --catalog-db, --app-dir,
 * --run-root, --domain and --inforepo-port on the command line is compared with the running conductor's own setting, as
 * its `ping` states it; one that differs is named on stderr with that setting, and a last line says how to start a
 * conductor with them. A setting the conductor already has draws no warning. With none of them on the command line,
 * nothing is asked.
 */
void warnUnappliedConductorOptions(const Invocation& invocation, pf_ControlApi::Client& client,
                                   const std::string& socketPath)
{
    struct Given
    {
        const char* flag;
        const std::string& value;
        const char* key;
        const char* name;
        bool path;
    };
    const Given options[] = {
        {"--catalog-db", invocation.catalogDatabase, "catalog", "catalog", true},
        {"--app-dir", invocation.applicationDirectory, "appDir", "application directory", true},
        {"--run-root", invocation.runRoot, "runRoot", "run root", true},
        {"--domain", invocation.domain, "domain", "domain", false},
        {"--inforepo-port", invocation.inforepoPort, "inforepoPort", "InfoRepo port", false},
    };
    bool anyGiven = false;
    for (const Given& option : options) anyGiven = anyGiven || !option.value.empty();
    if (!anyGiven) return;

    pf_ControlApi::Reply settings;
    std::string error;
    const bool answered = client.call("ping", pf_JsonValue(pf_JsonValue::Object()), settings, nullptr, error) &&
                          settings.kind == pf_ControlApi::Reply::Kind::Ok;
    bool warned = false;
    for (const Given& option : options)
    {
        if (option.value.empty()) continue;
        std::string setting;
        if (!answered || settings.data.find(option.key) == nullptr)
        {
            setting = std::string(" keeps its own ") + option.name;
        }
        else
        {
            const std::string running = field(settings.data, option.key);
            const std::string given =
                option.path ? conductorPathForm(option.value) : conductorNumberForm(option.value);
            if (given == running) continue;   // the conductor already has this setting
            setting = (running.empty() || running == "0") ? std::string(" states no ") + option.name
                                                          : std::string(" has ") + option.name + " " + running;
        }
        std::cerr << "pf: warning: " << option.flag << " " << option.value << " is not applied: the conductor "
                  << "already answering on " << socketPath << setting << "\n";
        warned = true;
    }
    if (warned)
    {
        std::cerr << "pf: warning: these options act only when pf starts the conductor; 'pf conductor stop' ends the "
                     "running one, and the next pf command given them starts one with them\n";
    }
}

void printHuman(const std::string& command, const pf_JsonValue& data)
{
    if (command == "ping")
    {
        std::cout << "pong  pid " << field(data, "pid") << "  protocol v"
                  << field(data, "protocolVersion") << "\n"
                  << "  socket   " << field(data, "socket") << "\n"
                  << "  catalog  " << field(data, "catalog") << "\n"
                  << "  app dir  " << field(data, "appDir") << "\n"
                  << "  run root " << field(data, "runRoot") << "\n"
                  << "  domain   " << field(data, "domain") << " / inforepo port "
                  << field(data, "inforepoPort") << "\n"
                  << "  runs     " << field(data, "runs") << "\n";
    }
    else if (command == "conductor stop")
    {
        std::cout << "conductor " << field(data, "pid") << " is stopping\n";
    }
    else if (command == "capabilities")
    {
        std::cout << "schema               " << field(data, "schema") << "\n";
        std::cout << "frontends            ";
        for (const std::string& value : stringsOf(data, "frontends")) std::cout << value << " ";
        std::cout << "\ncoordinationMethods  ";
        for (const std::string& value : stringsOf(data, "coordinationMethods"))
        {
            std::cout << value << " ";
        }
        std::cout << "\nengines\n";
        const pf_JsonValue* engines = data.find("engines");
        if (engines != nullptr && engines->isArray())
        {
            for (const pf_JsonValue& engine : engines->asArray())
            {
                const bool executable = field(engine, "executable") == "true";
                std::cout << "  " << (executable ? "x " : "- ") << field(engine, "name");
                if (!executable)
                {
                    std::cout << "   refused at submission";
                }
                std::cout << "\n";
            }
        }
        const auto modes = [&](const char* key) {
            const pf_JsonValue* block = data.find(key);
            if (block == nullptr) return;
            std::cout << key << "\n  executable ";
            for (const std::string& value : stringsOf(*block, "executable"))
            {
                std::cout << value << " ";
            }
            std::cout << "\n  refused    ";
            for (const std::string& value : stringsOf(*block, "refused")) std::cout << value << " ";
            std::cout << "\n";
        };
        modes("placementModes");
        modes("runSpecModes");
        modes("solverKinds");
        std::cout << "updates              " << field(data, "updates") << "\n"
                  << "commands             " << field(data, "commands") << "\n";
    }
    else if (command == "spec import")
    {
        std::cout << "imported " << field(data, "app") << "@" << field(data, "rev") << "\n"
                  << "  contentHash       " << field(data, "contentHash") << "\n"
                  << "  validationStatus  " << field(data, "validationStatus")
                  << "   (as ingested; run `pf spec validate` for the authority)\n"
                  << "  applicationId     " << field(data, "appIdOrigin") << "\n"
                  << "  storedSources     " << stringsOf(data, "storedSources").size() << "\n"
                  << "  unresolved        " << field(data, "unresolvedCount") << "\n";
        for (const std::string& name : stringsOf(data, "unresolvedSources"))
        {
            std::cout << "    UNRESOLVED " << name << "\n";
        }
        if (field(data, "identicalToParent") == "true")
        {
            std::cout << "  identical to parent (same contentHash) -- the store is append-only, "
                         "so this is a new revision recording a re-submission\n";
        }
    }
    else if (command == "spec show")
    {
        if (field(data, "view") == "canonical")
        {
            // The canonical bytes go to STDOUT ALONE so the command is
            // pipeable; everything about them goes to stderr.  Same discipline
            // pf_CatalogTool's `show` follows.
            std::cerr << field(data, "app") << "@" << field(data, "rev") << "  "
                      << field(data, "contentHash") << "\n";
            std::cout << field(data, "canonicalDocument") << "\n";
        }
        else
        {
            std::cout << field(data, "app") << "@" << field(data, "rev") << "\n"
                      << "  title             " << field(data, "title") << "\n"
                      << "  problemId         " << field(data, "problemId") << "\n"
                      << "  contentHash       " << field(data, "contentHash") << "\n"
                      << "  schemaVersion     " << field(data, "schemaVersion") << "\n"
                      << "  author            " << field(data, "author") << "\n"
                      << "  created           " << field(data, "createdUtc") << "\n"
                      << "  stored status     " << field(data, "storedValidationStatus")
                      << "   (as ingested, not a validation verdict)\n"
                      << "  rootNodeId        " << field(data, "rootNodeId") << "\n"
                      << "  nodes/boundaries  " << field(data, "nodeCount") << "/"
                      << field(data, "boundaryCount") << "\n"
                      << "  sources           " << stringsOf(data, "sources").size() << "\n";
        }
    }
    else if (command == "spec search")
    {
        std::cout << field(data, "candidateCount") << " candidate(s) for '"
                  << field(data, "query") << "'  [" << field(data, "textSearchMode") << "]\n";
        const pf_JsonValue* candidates = data.find("candidates");
        if (candidates != nullptr) printCandidates(*candidates, std::cout);
    }
    else if (command == "spec validate")
    {
        const bool valid = field(data, "valid") == "true";
        std::cout << (valid ? "VALID" : "REFUSED") << "  " << field(data, "document") << "\n"
                  << "  authority  " << field(data, "authority") << " (exit "
                  << field(data, "exitCode") << ")\n";
        for (const std::string& line : stringsOf(data, "refusals"))
        {
            std::cout << "  " << line << "\n";
        }
    }
    else if (command == "spec diff")
    {
        std::cout << field(data, "a") << " -> " << field(data, "b") << "\n"
                  << "  identical " << field(data, "identical") << "   -"
                  << field(data, "removed") << " +" << field(data, "added") << "\n";
        const pf_JsonValue* hunks = data.find("hunks");
        if (hunks != nullptr && hunks->isArray())
        {
            for (const pf_JsonValue& hunk : hunks->asArray())
            {
                std::cout << "  " << field(hunk, "op") << field(hunk, "text") << "\n";
            }
        }
    }
    else if (command == "spec export")
    {
        std::cout << "exported " << field(data, "app") << "@" << field(data, "rev") << " -> "
                  << field(data, "outDir") << " (" << field(data, "fileCount") << " file(s))\n";
        for (const std::string& path : stringsOf(data, "written"))
        {
            std::cout << "  " << path << "\n";
        }
    }
    else if (command == "run")
    {
        printRunSummary(data, std::string());
    }
    else if (command == "command")
    {
        std::cout << field(data, "verb") << " -> " << field(data, "target") << "\n"
                  << "  published     " << field(data, "published") << "\n"
                  << "  acknowledged  " << field(data, "acknowledged") << "  ("
                  << field(data, "ackSemantics") << ")\n"
                  << "  exit          " << field(data, "exitCode") << "\n";
    }
    else if (command == "deploy plan")
    {
        std::cout << "plan " << field(data, "app") << "@" << field(data, "rev") << "  profile "
                  << field(data, "profile") << "\n"
                  << "  problem      " << field(data, "problemId") << "  root "
                  << field(data, "rootNodeId") << "\n"
                  << "  domain       " << field(data, "domain") << " / inforepo port "
                  << field(data, "inforepoPort") << "\n";
        const pf_JsonValue* infoRepo = data.find("infoRepo");
        if (infoRepo != nullptr)
        {
            std::cout << "  infoRepo     "
                      << (field(*infoRepo, "spawn") == "true" ? "spawn"
                                                              : "expected to be running");
            // Under a file profile the InfoRepo binds a host's address.
            const std::string infoRepoHost = field(*infoRepo, "host");
            if (!infoRepoHost.empty())
            {
                std::cout << " on " << infoRepoHost << " (" << field(*infoRepo, "address") << ")";
            }
            std::cout << "\n";
        }
        // The profile's file, conductor, loss policy and hosts,
        // printed only when the plan carries them (a file profile).
        const std::string profileFile = field(data, "profileFile");
        if (!profileFile.empty())
        {
            std::cout << "  profileFile  " << profileFile << "\n"
                      << "  conductor    " << field(data, "conductorHost") << "  onChannelLoss "
                      << field(data, "onChannelLoss") << "\n";
            const pf_JsonValue* hosts = data.find("hosts");
            if (hosts != nullptr && hosts->isObject())
            {
                for (const auto& entry : hosts->asObject())
                {
                    std::cout << "  host         " << entry.first << "  "
                              << field(entry.second, "address") << "  "
                              << field(entry.second, "provider");
                    const std::string target = field(entry.second, "ssh");
                    if (!target.empty()) std::cout << "  ssh " << target;
                    std::cout << "\n";
                }
            }
        }
        std::cout << "  actions      " << field(data, "actionCount") << "\n";
        const pf_JsonValue* actions = data.find("actions");
        if (actions != nullptr && actions->isArray())
        {
            for (const pf_JsonValue& action : actions->asArray())
            {
                std::cout << "    " << field(action, "action") << "  "
                          << field(action, "serviceRole");
                const std::string instance = field(action, "instance");
                if (!instance.empty()) std::cout << " [" << instance << "]";
                const std::string binding = field(action, "binding");
                if (!binding.empty()) std::cout << "  " << binding;
                // The host beside each instance, under a file profile.
                const std::string provider = field(action, "provider");
                if (!provider.empty())
                {
                    std::cout << "  host " << field(action, "host") << " (" << provider << ")";
                }
                const pf_JsonValue* readiness = action.find("readiness");
                if (readiness != nullptr)
                {
                    std::cout << "\n      readiness  " << field(*readiness, "kind")
                              << ", deadline " << field(*readiness, "deadlineSeconds") << "s";
                    const std::string banner = field(*readiness, "bannerDeadlineSeconds");
                    if (!banner.empty()) std::cout << " (banner " << banner << "s)";
                }
                std::cout << "\n";
            }
        }
        const pf_JsonValue* fallbacks = data.find("fallbacks");
        if (fallbacks != nullptr && fallbacks->isArray())
        {
            for (const pf_JsonValue& chain : fallbacks->asArray())
            {
                std::cout << "  fallbacks for " << field(chain, "binding") << "\n";
                const pf_JsonValue* alternatives = chain.find("alternatives");
                if (alternatives == nullptr || !alternatives->isArray()) continue;
                for (const pf_JsonValue& alternative : alternatives->asArray())
                {
                    std::cout << "    " << field(alternative, "action") << " -- "
                              << field(alternative, "why");
                    const std::string outcome = field(alternative, "outcome");
                    if (!outcome.empty()) std::cout << "  [" << outcome << "]";
                    std::cout << "\n";
                }
            }
        }
    }
    else if (command == "deploy start" || command == "deploy status" || command == "deploy restart")
    {
        // What the restart did, before the table.
        if (const pf_JsonValue* restarted = data.find("restarted"))
        {
            std::cout << "restarted " << field(*restarted, "instance") << "  restartCount " << field(*restarted, "restartCount")
                      << "  drainedBy " << field(*restarted, "drainedBy") << "  previous pid " << field(*restarted, "previousPid")
                      << "  pid " << field(*restarted, "pid");
            const std::string remotePid = field(*restarted, "remotePid");
            if (!remotePid.empty()) std::cout << "  remote pid " << remotePid;
            std::cout << "  " << field(*restarted, "status") << "\n";
        }
        std::cout << "deployment " << field(data, "deployId") << "\n"
                  << "  owned      " << field(data, "ownedCount") << "\n"
                  << "  discovered " << field(data, "discoveredCount") << "\n";
        const pf_JsonValue* processes = data.find("processes");
        if (processes != nullptr && processes->isArray())
        {
            for (const pf_JsonValue& process : processes->asArray())
            {
                std::cout << "  " << field(process, "status") << "  "
                          << field(process, "instance") << "  " << field(process, "serviceRole");
                if (field(process, "owned") == "true")
                {
                    std::cout << "  pid " << field(process, "pid");
                }
                else
                {
                    std::cout << "  (not ours)";
                }
                // The host under a file profile; a channel's state.
                const std::string provider = field(process, "provider");
                if (!provider.empty())
                {
                    std::cout << "  host " << field(process, "host") << " (" << provider << ")";
                }
                const std::string channelState = field(process, "channelState");
                if (!channelState.empty())
                {
                    std::cout << "  channel " << channelState << "  remote pid " << field(process, "remotePid")
                              << "  reattached " << field(process, "reattachCount");
                    // The last loss and the last re-attach attempt.
                    const std::string channelLostUtc = field(process, "channelLostUtc");
                    if (!channelLostUtc.empty()) std::cout << "  lost " << channelLostUtc;
                    const std::string lastAttemptUtc = field(process, "lastAttemptUtc");
                    if (!lastAttemptUtc.empty()) std::cout << "  last attempt " << lastAttemptUtc;
                }
                const std::string exitCode = field(process, "exitCode");
                if (!exitCode.empty()) std::cout << "  exit " << exitCode;
                const std::string restartCount = field(process, "restartCount");
                if (!restartCount.empty()) std::cout << "  restarted " << restartCount;
                std::cout << "\n";
                const std::string failure = field(process, "failure");
                if (!failure.empty()) std::cout << "      " << failure << "\n";
                const std::string channelNote = field(process, "channelNote");
                if (!channelNote.empty()) std::cout << "      " << channelNote << "\n";
            }
        }
    }
    else if (command == "deploy stop")
    {
        const auto list = [&](const char* key, const char* label) {
            const pf_JsonValue* array = data.find(key);
            if (array == nullptr || !array->isArray() || array->asArray().empty()) return;
            std::cout << label << "\n";
            for (const pf_JsonValue& entry : array->asArray())
            {
                std::cout << "  " << field(entry, "instance") << "  "
                          << field(entry, "serviceRole");
                // The host, and a channel's remote exit and drain.
                const std::string provider = field(entry, "provider");
                if (!provider.empty())
                {
                    std::cout << "  host " << field(entry, "host") << " (" << provider << ")";
                }
                const std::string remotePid = field(entry, "remotePid");
                if (!remotePid.empty())
                {
                    std::cout << "  remote pid " << remotePid << "  drainedBy " << field(entry, "drainedBy");
                }
                const std::string exitCode = field(entry, "exitCode");
                if (!exitCode.empty()) std::cout << "  exit " << exitCode;
                std::cout << "\n";
                const std::string reason = field(entry, "reason");
                if (!reason.empty()) std::cout << "      " << reason << "\n";
                const std::string note = field(entry, "note");
                if (!note.empty()) std::cout << "      " << note << "\n";
                const std::string channelNote = field(entry, "channelNote");
                if (!channelNote.empty()) std::cout << "      " << channelNote << "\n";
            }
        };
        std::cout << "deployment " << field(data, "deployId") << " stopped\n";
        list("drained", "drained (this deployment started these)");
        list("leftRunning", "left running (this deployment never started these)");
        list("notSignalled", "not signalled");
    }
    else if (command == "status")
    {
        std::cout << field(data, "runCount") << " run(s)\n";
        const pf_JsonValue* runs = data.find("runs");
        if (runs != nullptr && runs->isArray())
        {
            for (const pf_JsonValue& run : runs->asArray())
            {
                std::cout << "  " << field(run, "runId") << "  " << field(run, "status")
                          << "  exit " << field(run, "exitCode") << "\n";
            }
        }
    }
    else
    {
        printJson(data);
    }
}

//---------------------------------------------------------------------------
// The call
//---------------------------------------------------------------------------

/**
 * Ask the operator to choose among candidates.  Only ever reached when BOTH
 * stdin and stderr are terminals: a prompt written into a pipe is a hang, and
 * a prompt nobody can answer is worse than a refusal.
 */
bool promptForCandidate(const pf_JsonValue& candidates, std::string& reference)
{
    if (::isatty(STDIN_FILENO) == 0 || ::isatty(STDERR_FILENO) == 0) return false;
    if (!candidates.isArray() || candidates.asArray().empty()) return false;

    std::cerr << "Several revisions match. Choose one:\n";
    printCandidates(candidates, std::cerr);
    std::cerr << "number (anything else cancels): ";

    std::string answer;
    if (!std::getline(std::cin, answer)) return false;
    const long choice = std::strtol(answer.c_str(), nullptr, 10);
    if (choice < 1 || static_cast<std::size_t>(choice) > candidates.asArray().size()) return false;

    const pf_JsonValue& chosen = candidates.asArray()[static_cast<std::size_t>(choice - 1)];
    reference = field(chosen, "app") + "@" + field(chosen, "rev");
    return true;
}

} // namespace

int main(int argc, char* argv[])
{
    // `pf --version` prints `pf <commit>` and exits 0 before
    // anything else is read (pf_BuildStamp.h, generated at configure time).
    if (argc > 1 && std::strcmp(argv[1], "--version") == 0)
    {
        std::cout << "pf " << PF_BUILD_STAMP << "\n";
        return kExitOk;
    }

    Invocation invocation;
    std::string error;
    if (!parse(argc, argv, invocation, error))
    {
        std::cerr << "pf: " << error << "\n\n";
        printUsage();
        return kExitUsage;
    }
    if (invocation.help || invocation.words.empty())
    {
        printUsage();
        return invocation.help ? kExitOk : kExitUsage;
    }

    // Map the word path onto one verb plus its arguments.
    std::string command = invocation.words[0];
    std::string verb;
    pf_JsonValue::Object args;
    std::string reference;

    const auto positional = [&](std::size_t index) -> std::string {
        return index < invocation.words.size() ? invocation.words[index] : std::string();
    };

    if (command == "ping")
    {
        verb = "ping";
    }
    else if (command == "capabilities")
    {
        verb = "capabilities";
    }
    else if (command == "status")
    {
        verb = "run.status";
        if (!invocation.runId.empty()) args.emplace("runId", pf_JsonValue(invocation.runId));
    }
    else if (command == "conductor")
    {
        if (positional(1) != "stop")
        {
            std::cerr << "pf: the only conductor subcommand is 'stop'\n";
            return kExitUsage;
        }
        command = "conductor stop";
        verb = "conductor.stop";
    }
    else if (command == "run")
    {
        reference = positional(1);
        if (reference.empty())
        {
            std::cerr << "pf: run needs <app[@rev]>\n";
            return kExitUsage;
        }
        verb = "run.submit";
        if (!invocation.wait.empty())
        {
            args.emplace("wait", pf_JsonValue(static_cast<std::int64_t>(std::strtoll(invocation.wait.c_str(), nullptr, 10))));
        }
        if (!invocation.waitServices.empty())
        {
            args.emplace(
                "waitServices",
                pf_JsonValue(static_cast<std::int64_t>(std::strtoll(invocation.waitServices.c_str(), nullptr, 10))));
        }
    }
    else if (command == "command")
    {
        const std::string requested = positional(1);
        if (requested != "pause" && requested != "resume" && requested != "stop" && requested != "patch")
        {
            std::cerr << "pf: command takes pause, resume, stop or patch\n";
            return kExitUsage;
        }
        verb = "run.command";
        args.emplace("verb", pf_JsonValue(requested));
        // A patch names its target (a node, a service id
        // or a template) and at least one KEY=VALUE limit, a whole number; the
        // conductor writes the document and pf_App --command resolves it.
        if (requested == "patch")
        {
            if (invocation.target.empty() || invocation.limits.empty())
            {
                std::cerr << "pf: command patch needs --target <NODE|SERVICE_ID|MODEL> and --limit KEY=VALUE\n";
                return kExitUsage;
            }
            pf_JsonValue::Object limits;
            for (const std::string& limit : invocation.limits)
            {
                const std::size_t equals = limit.find('=');
                const std::string key = (equals == std::string::npos) ? limit : limit.substr(0U, equals);
                const std::string value = (equals == std::string::npos) ? std::string() : limit.substr(equals + 1U);
                if (key.empty() || value.empty() || value.size() > 18U
                    || value.find_first_not_of("0123456789") != std::string::npos)
                {
                    std::cerr << "pf: --limit wants KEY=VALUE with a whole number, got '" << limit << "'\n";
                    return kExitUsage;
                }
                limits.emplace(key, pf_JsonValue(static_cast<std::int64_t>(std::strtoll(value.c_str(), nullptr, 10))));
            }
            args.emplace("limits", pf_JsonValue(std::move(limits)));
        }
        if (!invocation.target.empty()) args.emplace("target", pf_JsonValue(invocation.target));
        if (!invocation.runId.empty()) args.emplace("runId", pf_JsonValue(invocation.runId));
        if (!invocation.wait.empty())
        {
            args.emplace("wait", pf_JsonValue(static_cast<std::int64_t>(std::strtoll(invocation.wait.c_str(), nullptr, 10))));
        }
    }
    else if (command == "campaign")
    {
        const std::string subcommand = positional(1);
        command = "campaign " + subcommand;

        if (subcommand == "start")
        {
            verb = "campaign.start";
            reference = positional(2);
            if (reference.empty())
            {
                std::cerr << "pf: campaign start needs <app[@rev]>\n";
                return kExitUsage;
            }
            if (!invocation.wait.empty())
            {
                args.emplace(
                    "wait",
                    pf_JsonValue(static_cast<std::int64_t>(
                        std::strtoll(invocation.wait.c_str(), nullptr, 10))));
            }
            if (!invocation.budget.empty())
            {
                args.emplace(
                    "budgetSeconds",
                    pf_JsonValue(static_cast<std::int64_t>(
                        std::strtoll(invocation.budget.c_str(), nullptr, 10))));
            }
            // THE INJECTED FAILURE IS A LANE'S TOOL AND IT IS NAMED AS ONE.
            // It makes the named tick submit an unresolvable reference, so the
            // failure happens on the real path for a real reason -- which is
            // what makes the consecutiveFailures accounting worth asserting.
            if (!invocation.failTick.empty())
            {
                args.emplace(
                    "failTick",
                    pf_JsonValue(static_cast<std::int64_t>(
                        std::strtoll(invocation.failTick.c_str(), nullptr, 10))));
            }
        }
        else if (subcommand == "status")
        {
            verb = "campaign.status";
            if (!invocation.campaignId.empty())
            {
                args.emplace("campaignId", pf_JsonValue(invocation.campaignId));
            }
        }
        else
        {
            std::cerr << "pf: campaign takes start or status\n";
            return kExitUsage;
        }
    }
    else if (command == "results")
    {
        // --follow AND A PLAIN QUERY ARE TWO VERBS, not one with a flag, because
        // they answer differently: query returns rows in data, follow streams
        // them as events from a resumable cursor.  The CLI hides that; the
        // protocol does not blur it.
        verb = invocation.follow ? "results.follow" : "results.query";
        const std::string app = positional(1);
        if (!app.empty()) args.emplace("app", pf_JsonValue(app));
        if (!invocation.runId.empty()) args.emplace("runId", pf_JsonValue(invocation.runId));
        if (app.empty() && invocation.runId.empty())
        {
            std::cerr << "pf: results needs <app> or --run <id>\n";
            return kExitUsage;
        }
    }
    else if (command == "logs")
    {
        verb = "logs.tail";
        // A POSITIONAL app[@rev] NAMES THE POLICY, not the logs.  The streams
        // are the deployment's; what the document contributes is the
        // observability block that says how they should be presented.
        reference = positional(1);
        if (!invocation.services.empty())
        {
            args.emplace("services", pf_JsonValue(invocation.services));
        }
        if (!invocation.level.empty()) args.emplace("level", pf_JsonValue(invocation.level));
        if (!invocation.terminal.empty())
        {
            args.emplace("terminal", pf_JsonValue(invocation.terminal));
        }
    }
    else if (command == "deploy")
    {
        const std::string subcommand = positional(1);
        command = "deploy " + subcommand;

        if (subcommand == "plan" || subcommand == "start")
        {
            verb = "deploy." + subcommand;
            reference = positional(2);
            if (reference.empty())
            {
                std::cerr << "pf: deploy " << subcommand << " needs <app[@rev]>\n";
                return kExitUsage;
            }
            if (!invocation.profile.empty())
            {
                // made absolute here, as every path option is: the conductor reads it from its own directory
                args.emplace("profile", pf_JsonValue(std::filesystem::absolute(invocation.profile).string()));
            }
        }
        else if (subcommand == "status" || subcommand == "stop")
        {
            verb = "deploy." + subcommand;
        }
        else if (subcommand == "restart")
        {
            // The one instance to restart.
            verb = "deploy.restart";
            const std::string instance = positional(2);
            if (instance.empty())
            {
                std::cerr << "pf: deploy restart needs <instance>\n";
                return kExitUsage;
            }
            args.emplace("instance", pf_JsonValue(instance));
        }
        else
        {
            std::cerr << "pf: deploy takes plan, start, status, stop or restart\n";
            return kExitUsage;
        }
    }
    else if (command == "promptpack")
    {
        const std::string subcommand = positional(1);
        if (subcommand != "build")
        {
            std::cerr << "pf: the only promptpack subcommand is 'build'\n";
            return kExitUsage;
        }
        command = "promptpack build";
        verb = "promptpack.build";

        if (invocation.mode.empty())
        {
            std::cerr << "pf: promptpack build needs --mode <m>\n";
            return kExitUsage;
        }
        args.emplace("mode", pf_JsonValue(invocation.mode));

        // WHERE THE PACK LIVES, resolved by the CLI rather than guessed by the
        // conductor.  The conductor is a daemon with its own working directory
        // and no idea where the user's checkout is; the CLI knows where it is
        // invoked from and where its own binary sits, so it resolves and sends
        // an ABSOLUTE path.  Order: --pack-root, then $PF_PROMPTPACK_DIR, then
        // ./promptpack, then <dir of this binary>/../promptpack.
        std::string packRoot = invocation.packRoot;
        if (packRoot.empty()) packRoot = environmentValue("PF_PROMPTPACK_DIR");
        if (packRoot.empty() && std::filesystem::exists("promptpack/manifest.yaml"))
        {
            packRoot = "promptpack";
        }
        if (packRoot.empty())
        {
            const std::filesystem::path beside =
                std::filesystem::path(ownDirectory()).parent_path() / "promptpack";
            if (std::filesystem::exists(beside / "manifest.yaml")) packRoot = beside.string();
        }
        if (packRoot.empty())
        {
            std::cerr << "pf: no prompt pack found; pass --pack-root <dir> or set "
                         "PF_PROMPTPACK_DIR\n";
            return kExitUsage;
        }
        args.emplace(
            "packRoot", pf_JsonValue(std::filesystem::absolute(packRoot).string()));

        // --out FILE writes the pack there; --out - (or no --out) sends the
        // pack to stdout and the per-component report to stderr, so a caller
        // that pipes the pack somewhere gets the pack and nothing else.
        if (!invocation.outDir.empty() && invocation.outDir != "-")
        {
            args.emplace(
                "out", pf_JsonValue(std::filesystem::absolute(invocation.outDir).string()));
        }
    }
    else if (command == "spec")
    {
        const std::string subcommand = positional(1);
        command = "spec " + subcommand;

        if (subcommand == "import")
        {
            verb = "spec.import";
            const std::string file = positional(2);
            if (file.empty())
            {
                std::cerr << "pf: spec import needs a file\n";
                return kExitUsage;
            }
            args.emplace("file", pf_JsonValue(std::filesystem::absolute(file).string()));
            if (!invocation.author.empty()) args.emplace("author", pf_JsonValue(invocation.author));
            if (!invocation.note.empty()) args.emplace("note", pf_JsonValue(invocation.note));
        }
        else if (subcommand == "show")
        {
            verb = "spec.show";
            reference = positional(2);
            args.emplace(
                "view", pf_JsonValue(invocation.view.empty() ? std::string("canonical")
                                                             : invocation.view));
        }
        else if (subcommand == "search")
        {
            verb = "spec.search";
            std::string query;
            for (std::size_t i = 2; i < invocation.words.size(); ++i)
            {
                if (!query.empty()) query += " ";
                query += invocation.words[i];
            }
            if (query.empty())
            {
                std::cerr << "pf: spec search needs a query\n";
                return kExitUsage;
            }
            args.emplace("query", pf_JsonValue(query));
        }
        else if (subcommand == "validate")
        {
            verb = "spec.validate";
            // Emplaced ONLY when the flag is given, so without it the args object
            // a conductor sees carries no deep key.
            if (invocation.deep) args.emplace("deep", pf_JsonValue(true));
            // The same rule.
            if (invocation.noAdvisories) args.emplace("noAdvisories", pf_JsonValue(true));
            if (!invocation.file.empty())
            {
                args.emplace(
                    "file", pf_JsonValue(std::filesystem::absolute(invocation.file).string()));
                if (!invocation.sourceRoot.empty())
                {
                    args.emplace(
                        "sourceRoot",
                        pf_JsonValue(std::filesystem::absolute(invocation.sourceRoot).string()));
                }
            }
            else
            {
                reference = positional(2);
                if (reference.empty())
                {
                    std::cerr << "pf: spec validate needs <app[@rev]> or --file <f>\n";
                    return kExitUsage;
                }
            }
        }
        else if (subcommand == "diff")
        {
            verb = "spec.diff";
            const std::string left = positional(2);
            const std::string right = positional(3);
            if (left.empty() || right.empty())
            {
                std::cerr << "pf: spec diff needs two references\n";
                return kExitUsage;
            }
            args.emplace("a", pf_JsonValue(left));
            args.emplace("b", pf_JsonValue(right));
        }
        else if (subcommand == "export")
        {
            verb = "spec.export";
            reference = positional(2);
            if (reference.empty() || invocation.outDir.empty())
            {
                std::cerr << "pf: spec export needs <a@r> and --out <dir>\n";
                return kExitUsage;
            }
            args.emplace(
                "outDir", pf_JsonValue(std::filesystem::absolute(invocation.outDir).string()));
        }
        else
        {
            std::cerr << "pf: unknown spec subcommand '" << subcommand << "'\n";
            return kExitUsage;
        }
    }
    else
    {
        std::cerr << "pf: unknown command '" << command << "'\n\n";
        printUsage();
        return kExitUsage;
    }

    //-----------------------------------------------------------------------
    // Connect, autostarting if the socket is not there.
    //-----------------------------------------------------------------------
    std::string socketPath = invocation.socketPath;
    if (socketPath.empty()) socketPath = pf_ControlApi::socketPath();
    if (socketPath.empty())
    {
        std::cerr << "pf: no control socket path: neither PF_CONDUCTOR_SOCK nor HOME is set\n";
        return kExitError;
    }

    const pf_ControlApi::Autostart decision = pf_ControlApi::autostartDecision(
        pf_ControlApi::Client::socketAnswers(socketPath), invocation.noAutostart);

    if (decision == pf_ControlApi::Autostart::Suppressed)
    {
        std::cerr << "pf: no conductor is answering on " << socketPath
                  << " and --no-autostart was given\n";
        return kExitError;
    }
    if (decision == pf_ControlApi::Autostart::Spawn)
    {
        if (!autostart(invocation, socketPath, error))
        {
            std::cerr << "pf: " << error << "\n";
            return kExitError;
        }
    }

    pf_ControlApi::Client client;
    if (!client.connect(socketPath, error))
    {
        std::cerr << "pf: " << error << "\n";
        return kExitError;
    }
    // A conductor this command did not start keeps its own settings: the options that would have set it up are named.
    // A stop ends that conductor, and needs none of them.
    if (decision != pf_ControlApi::Autostart::Spawn && command != "conductor stop")
    {
        warnUnappliedConductorOptions(invocation, client, socketPath);
    }

    //-----------------------------------------------------------------------
    // Call, resolving ambiguity at most once.
    //-----------------------------------------------------------------------
    for (int attempt = 0; attempt < 2; ++attempt)
    {
        if (!reference.empty()) args["ref"] = pf_JsonValue(reference);

        pf_ControlApi::Reply reply;
        std::vector<pf_JsonValue> events;
        if (!client.call(verb, pf_JsonValue(args), reply, &events, error))
        {
            std::cerr << "pf: " << error << "\n";
            return kExitError;
        }

        if (reply.kind == pf_ControlApi::Reply::Kind::Ok)
        {
            // --follow PRINTS THE LIFECYCLE EVENTS, IN ORDER.
            //
            // What it does NOT do is claim liveness the protocol does not have:
            // pf_Conductor::answer() composes a verb's events and its terminal
            // reply into ONE write, so a follower receives the sequence when the
            // verb returns rather than as each event happens.  The content and
            // the order are exactly the conductor's; only the arrival is
            // batched, and saying so here is cheaper than an operator inferring
            // it from a quiet terminal.  See
            // docs/design/run_policies_results_plane.md.
            if (invocation.follow)
            {
                for (const pf_JsonValue& event : events)
                {
                    if (invocation.json) std::cout << event.dump(-1) << "\n";
                    else std::cout << "event " << field(event, "phase") << "  "
                                   << event.dump(-1) << "\n";
                }
            }
            if (!invocation.exportPath.empty())
            {
                if (!exportJsonLines(invocation.exportPath, reply.data, events, error))
                {
                    std::cerr << "pf: " << error << "\n";
                    return kExitError;
                }
            }
            if (command == "promptpack build")
            {
                return printPromptPackBuild(reply.data, invocation.json) ? kExitOk : kExitError;
            }
            if (invocation.json) printJson(reply.data);
            else printHuman(command, reply.data);
            return kExitOk;
        }

        if (reply.errorCode == pf_ControlApi::kErrorAmbiguous && attempt == 0)
        {
            const pf_JsonValue* candidates = reply.errorDetail.find("candidates");
            if (candidates != nullptr && promptForCandidate(*candidates, reference)) continue;

            // NON-INTERACTIVE AMBIGUITY IS A FAILURE, NOT A GUESS.
            if (invocation.json)
            {
                printJson(errorReplyJson(reply));
            }
            else
            {
                std::cerr << "pf: " << reply.errorMessage << "\n";
                if (candidates != nullptr) printCandidates(*candidates, std::cerr);
            }
            return kExitAmbiguous;
        }

        // A FAILED VERB'S EVENTS ARE PRINTED AND EXPORTED TOO.  --follow prints,
        // and --export writes, a verb's events on an error reply as on an Ok one,
        // so a failed run.submit's `submitting` and `ingest` events -- the
        // deadline it ran under, what its results set held -- stay with the
        // failure they explain.  The same lines, the same file; the error
        // reply's detail stands where the Ok reply's data stood.
        if (invocation.follow)
        {
            for (const pf_JsonValue& event : events)
            {
                if (invocation.json) std::cout << event.dump(-1) << "\n";
                else std::cout << "event " << field(event, "phase") << "  "
                               << event.dump(-1) << "\n";
            }
        }
        if (!invocation.exportPath.empty() &&
            !exportJsonLines(invocation.exportPath, reply.errorDetail, events, error))
        {
            std::cerr << "pf: " << error << "\n";
        }

        // A RUN THAT DID NOT SUCCEED IS SUMMARIZED. The reply's detail is the run: printed as a summary with the
        // reason its exit stands for and its log's path. A run that ended with an answer and no proof (pf_App exit 10)
        // is that answer, not a failure: its summary alone is printed, and pf exits 10.
        const bool runDetail = command == "run" && reply.errorCode == pf_ControlApi::kErrorRunFailed &&
                               reply.errorDetail.isObject() && !field(reply.errorDetail, "runId").empty();
        const bool unproven = runDetail && runEndedUnproven(reply.errorDetail);
        if (invocation.json)
        {
            printJson(errorReplyJson(reply));
        }
        else if (unproven)
        {
            printRunSummary(reply.errorDetail, std::string());
        }
        else
        {
            if (runDetail) printRunSummary(reply.errorDetail, reply.errorMessage);
            std::cerr << "pf: " << reply.errorCode << ": " << reply.errorMessage << "\n";
        }
        return unproven ? kExitUnproven : kExitError;
    }

    return kExitError;
}
