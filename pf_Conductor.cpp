//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_Clock.h"
#include "pf_Conductor.h"

#include "pf_BuildStamp.h"
#include "pf_Conductor_Child.h"
#include "pf_Config.h"
#include "pf_TransportRtps.h"

#include "pf_Hash.h"
#include "pf_Results_Types.h"

#include "pf_Json.h"

#include <algorithm>
#include <cerrno>
#include <climits>
#include <chrono>
#include <cstdlib>
#include <csignal>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <functional>
#include <map>
#include <fstream>
#include <iostream>
#include <sstream>

#include <arpa/inet.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

namespace
{

//---------------------------------------------------------------------------
// Small shared helpers
//---------------------------------------------------------------------------

std::string nowUtc()
{
    const std::time_t seconds = std::time(nullptr);
    std::tm broken{};
    gmtime_r(&seconds, &broken);
    char buffer[32] = {0};
    std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", &broken);
    return std::string(buffer);
}

std::string readString(const pf_JsonValue& args, const char* key)
{
    const pf_JsonValue* value = args.find(key);
    std::string text;
    if (value != nullptr) value->tryGetString(text);
    return text;
}

long long readInteger(const pf_JsonValue& args, const char* key, long long fallback)
{
    const pf_JsonValue* value = args.find(key);
    std::int64_t number = 0;
    if (value != nullptr && value->tryGetInt64(number)) return static_cast<long long>(number);
    return fallback;
}

bool readBoolean(const pf_JsonValue& args, const char* key, bool fallback)
{
    const pf_JsonValue* value = args.find(key);
    bool flag = false;
    if (value != nullptr && value->tryGetBoolean(flag)) return flag;
    return fallback;
}

pf_JsonValue stringArray(const std::vector<std::string>& values)
{
    pf_JsonValue::Array array;
    array.reserve(values.size());
    for (const std::string& value : values) array.emplace_back(pf_JsonValue(value));
    return pf_JsonValue(std::move(array));
}

std::vector<std::string> splitLines(const std::string& text)
{
    std::vector<std::string> lines;
    std::string current;
    for (const char ch : text)
    {
        if (ch == '\n')
        {
            lines.push_back(current);
            current.clear();
        }
        else
        {
            current.push_back(ch);
        }
    }
    if (!current.empty()) lines.push_back(current);
    return lines;
}

std::string readWholeFile(const std::string& path)
{
    std::ifstream in(path, std::ios::in | std::ios::binary);
    if (!in) return std::string();
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

//---------------------------------------------------------------------------
// Running the staged pf_App -- "plan B" (see the header).
//---------------------------------------------------------------------------

// The struct is in the header (pf_ConductorChildOutcome),
// because a WAITING REPLY completes its child on a later tick of the serving
// loop and the completion is a member of the conductor.
using ChildOutcome = pf_ConductorChildOutcome;

// THE STORED DOCUMENT OF A REVISION, as an export wrote it: the source the catalog stored in the role `document`,
// whatever its file name (an import keeps the name it is given: document.json, model.json and the like are the
// revision's document as much as a *.problem.json is). Empty, with `error` set where the catalog cannot be read, and
// empty where the revision stores no document.
std::string exportedDocumentPath(const pf_Catalog& catalog, const std::string& app, std::int64_t rev,
                                 const std::string& exportedInto, std::string& error)
{
    std::vector<pf_CatalogSourceRecord> records;
    if (!catalog.sources(app, rev, records, error)) return std::string();
    for (const pf_CatalogSourceRecord& record : records)
    {
        if (record.role == "document") return (std::filesystem::path(exportedInto) / record.relpath).string();
    }
    return std::string();
}

/**
 * fork/exec a child with its stdout and stderr appended to one log, its stdin
 * on /dev/null, and a hard deadline.
 *
 * stdin is /dev/null DELIBERATELY.  pf_App's legacy demo path blocks in
 * `cin >>`; the generalized path does not, but a daemon that handed a child an
 * inherited terminal would make the difference matter one day, and it never
 * has to.
 */
// THE SPAWN ALONE -- fork/exec, the pid back to the caller.
// runChild() below is spawnChild() followed by awaitChild(); a WAITING
// REPLY (pf_Conductor::answerOnConnection) spawns and lets the serving
// loop's ticks reap.
pid_t spawnChild(
    const std::string& executable,
    const std::vector<std::string>& arguments,
    const std::string& workingDirectory,
    const std::string& logPath,
    std::string& error)
{
    const pid_t pid = ::fork();
    if (pid < 0)
    {
        error = std::string("fork failed: ") + std::strerror(errno);
        return -1;
    }

    if (pid == 0)
    {
        // Child.  Every failure below is fatal to the child alone and is
        // reported through _exit(127), which the parent reads back as a spawn
        // failure rather than as a submission result.
        if (!workingDirectory.empty() && ::chdir(workingDirectory.c_str()) != 0) ::_exit(127);

        const int devNull = ::open("/dev/null", O_RDONLY);
        if (devNull >= 0)
        {
            ::dup2(devNull, STDIN_FILENO);
            if (devNull > STDERR_FILENO) ::close(devNull);
        }

        const int log = ::open(logPath.c_str(), O_WRONLY | O_CREAT | O_APPEND, S_IRUSR | S_IWUSR);
        if (log < 0) ::_exit(127);
        ::dup2(log, STDOUT_FILENO);
        ::dup2(log, STDERR_FILENO);
        if (log > STDERR_FILENO) ::close(log);

        std::vector<char*> argv;
        argv.reserve(arguments.size() + 2U);
        std::string program = executable;
        argv.push_back(const_cast<char*>(program.c_str()));
        for (const std::string& argument : arguments)
        {
            argv.push_back(const_cast<char*>(argument.c_str()));
        }
        argv.push_back(nullptr);

        ::execv(executable.c_str(), argv.data());
        ::_exit(127);
    }
    return pid;
}

volatile std::sig_atomic_t g_SignalStop = 0;

/** THE WAIT ALONE -- the loop runChild() runs after its spawn. \p tick, when
 *  given, runs between its polls (a campaign's supervision); a stop signal ends
 *  the child as its deadline would. */
ChildOutcome awaitChild(pid_t pid, int deadlineSeconds,
                        const std::function<void()>& tick = std::function<void()>())
{
    ChildOutcome outcome;
    outcome.spawned = true;

    const auto started = pf_RawClock::now();
    for (;;)
    {
        int status = 0;
        const pid_t reaped = ::waitpid(pid, &status, WNOHANG);
        if (reaped == pid)
        {
            if (WIFEXITED(status))
            {
                outcome.exitCode = WEXITSTATUS(status);
            }
            else if (WIFSIGNALED(status))
            {
                outcome.signalNumber = WTERMSIG(status);
                outcome.exitCode = 128 + outcome.signalNumber;
            }
            return outcome;
        }
        if (reaped < 0 && errno != EINTR)
        {
            outcome.message = std::string("waitpid failed: ") + std::strerror(errno);
            return outcome;
        }

        const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
                                 pf_RawClock::now() - started)
                                 .count();
        if (tick) tick();
        const bool stopping = (g_SignalStop != 0);
        if (stopping || (deadlineSeconds > 0 && elapsed >= deadlineSeconds))
        {
            // TERM first, then KILL.  pf_App's own signal handling runs its
            // cleanup path, and a child that ignores that has still had its
            // chance.
            outcome.timedOut = true;
            ::kill(pid, SIGTERM);
            for (int waited = 0; waited < 50; ++waited)
            {
                if (::waitpid(pid, &status, WNOHANG) == pid)
                {
                    outcome.exitCode = WIFEXITED(status) ? WEXITSTATUS(status) : 143;
                    outcome.message = stopping
                        ? std::string("the conductor is stopping, and the child was terminated")
                        : "the child exceeded the conductor's deadline of " +
                              std::to_string(deadlineSeconds) + "s and was terminated";
                    return outcome;
                }
                ::usleep(100000);
            }
            ::kill(pid, SIGKILL);
            ::waitpid(pid, &status, 0);
            outcome.exitCode = 137;
            outcome.message = stopping
                ? std::string("the conductor is stopping, and the child was killed")
                : "the child exceeded the conductor's deadline of " +
                      std::to_string(deadlineSeconds) + "s and was killed";
            return outcome;
        }

        ::usleep(50000);
    }
}

ChildOutcome runChild(
    const std::string& executable,
    const std::vector<std::string>& arguments,
    const std::string& workingDirectory,
    const std::string& logPath,
    int deadlineSeconds,
    const std::function<void()>& tick = std::function<void()>())
{
    std::string error;
    const pid_t pid = spawnChild(executable, arguments, workingDirectory, logPath, error);
    if (pid < 0)
    {
        ChildOutcome outcome;
        outcome.message = error;
        return outcome;
    }
    return awaitChild(pid, deadlineSeconds, tick);
}

//---------------------------------------------------------------------------
// The canonical-line diff (spec.diff)
//---------------------------------------------------------------------------

// Beyond this many lines on either side the quadratic table is not built.  No
// document in this tree comes near it; the cap exists so that a pathological
// input degrades into a stated, coarse answer instead of into an allocation.
constexpr std::size_t kDiffLineCap = 4000U;

struct DiffResult
{
    std::vector<std::pair<char, std::string>> hunks; // '-' left only, '+' right only
    std::size_t removed = 0;
    std::size_t added = 0;
    bool coarse = false;
};

DiffResult diffLines(const std::vector<std::string>& left, const std::vector<std::string>& right)
{
    DiffResult result;

    std::size_t prefix = 0;
    while (prefix < left.size() && prefix < right.size() && left[prefix] == right[prefix])
    {
        ++prefix;
    }
    std::size_t suffix = 0;
    while (suffix < left.size() - prefix && suffix < right.size() - prefix &&
           left[left.size() - 1U - suffix] == right[right.size() - 1U - suffix])
    {
        ++suffix;
    }

    const std::size_t leftCount = left.size() - prefix - suffix;
    const std::size_t rightCount = right.size() - prefix - suffix;
    if (leftCount == 0U && rightCount == 0U) return result;

    if (leftCount > kDiffLineCap || rightCount > kDiffLineCap)
    {
        result.coarse = true;
        for (std::size_t i = 0; i < leftCount; ++i)
        {
            result.hunks.emplace_back('-', left[prefix + i]);
        }
        for (std::size_t i = 0; i < rightCount; ++i)
        {
            result.hunks.emplace_back('+', right[prefix + i]);
        }
        result.removed = leftCount;
        result.added = rightCount;
        return result;
    }

    // Longest common subsequence over the differing middle only.
    std::vector<std::uint32_t> table((leftCount + 1U) * (rightCount + 1U), 0U);
    const auto at = [&](std::size_t i, std::size_t j) -> std::uint32_t& {
        return table[i * (rightCount + 1U) + j];
    };
    for (std::size_t i = leftCount; i-- > 0;)
    {
        for (std::size_t j = rightCount; j-- > 0;)
        {
            if (left[prefix + i] == right[prefix + j])
            {
                at(i, j) = at(i + 1U, j + 1U) + 1U;
            }
            else
            {
                at(i, j) = std::max(at(i + 1U, j), at(i, j + 1U));
            }
        }
    }

    std::size_t i = 0;
    std::size_t j = 0;
    while (i < leftCount && j < rightCount)
    {
        if (left[prefix + i] == right[prefix + j])
        {
            ++i;
            ++j;
        }
        else if (at(i + 1U, j) >= at(i, j + 1U))
        {
            result.hunks.emplace_back('-', left[prefix + i]);
            ++result.removed;
            ++i;
        }
        else
        {
            result.hunks.emplace_back('+', right[prefix + j]);
            ++result.added;
            ++j;
        }
    }
    for (; i < leftCount; ++i)
    {
        result.hunks.emplace_back('-', left[prefix + i]);
        ++result.removed;
    }
    for (; j < rightCount; ++j)
    {
        result.hunks.emplace_back('+', right[prefix + j]);
        ++result.added;
    }
    return result;
}

/**
 * Canonical bytes are COMPACT -- one line -- so a line diff of them says only
 * "these differ".  The diff is taken over the canonical value re-serialized
 * with an indent, which is still deterministic (pf_Json emits object keys in
 * lexical order) and is what makes the answer readable AND machine-stable.
 */
std::vector<std::string> canonicalDiffLines(const std::string& canonicalDocument)
{
    pf_JsonValue parsed;
    if (!pf_Json::parse(canonicalDocument, parsed)) return splitLines(canonicalDocument);
    return splitLines(parsed.dump(2));
}

//---------------------------------------------------------------------------
// Candidate rendering
//---------------------------------------------------------------------------

pf_JsonValue candidateValue(const pf_CatalogCandidate& candidate)
{
    pf_JsonValue::Object object;
    object.emplace("app", pf_JsonValue(candidate.app));
    object.emplace("rev", pf_JsonValue(static_cast<std::int64_t>(candidate.rev)));
    object.emplace("title", pf_JsonValue(candidate.title));
    object.emplace("tags", stringArray(candidate.tags));
    object.emplace("snippet", pf_JsonValue(candidate.snippet));
    object.emplace("score", pf_JsonValue(candidate.score));
    object.emplace("matchKind", pf_JsonValue(candidate.matchKind));
    return pf_JsonValue(std::move(object));
}

pf_JsonValue candidateArray(const std::vector<pf_CatalogCandidate>& candidates)
{
    pf_JsonValue::Array array;
    array.reserve(candidates.size());
    for (const pf_CatalogCandidate& candidate : candidates)
    {
        array.emplace_back(candidateValue(candidate));
    }
    return pf_JsonValue(std::move(array));
}

pf_JsonValue runValue(const pf_ConductorRun& run)
{
    pf_JsonValue::Object object;
    object.emplace("runId", pf_JsonValue(run.runId));
    object.emplace("app", pf_JsonValue(run.app));
    object.emplace("rev", pf_JsonValue(static_cast<std::int64_t>(run.rev)));
    object.emplace("problemId", pf_JsonValue(run.problemId));
    object.emplace("status", pf_JsonValue(run.status));
    // The proof word beside the status, where the run's results document carried one (absent: not observed).
    if (!run.proofStatus.empty()) object.emplace("proofStatus", pf_JsonValue(run.proofStatus));
    object.emplace("exitCode", pf_JsonValue(static_cast<std::int64_t>(run.exitCode)));
    object.emplace("resultsPath", pf_JsonValue(run.resultsPath));
    object.emplace("snapshotPath", pf_JsonValue(run.snapshotPath));
    object.emplace("specDirectory", pf_JsonValue(run.specDirectory));
    object.emplace("logPath", pf_JsonValue(run.logPath));
    object.emplace("correlationId", pf_JsonValue(run.correlationId));
    object.emplace("startedUtc", pf_JsonValue(run.startedUtc));
    object.emplace("finishedUtc", pf_JsonValue(run.finishedUtc));
    // ABSENT MEANS NOT OBSERVED.  A run that never produced an envelope has no
    // objective, and emitting 0.0 for it would be inventing a measurement --
    // the same rule the results envelope states for its provenance fields.
    if (run.hasObjective) object.emplace("objective", pf_JsonValue(run.objective));

    // THE PROVENANCE PAIR, SURFACED.  contentHash is what the catalog
    // stores; resolvedDocSha256 is what is actually submitted.  They differ
    // exactly when a deployment resolved the placements, and a caller that
    // could see only one of them could not tell a run of the stored document
    // from a run of a rewritten one.  Emitted only when observed, on the rule
    // this object already follows for the objective.
    if (!run.contentHash.empty()) object.emplace("contentHash", pf_JsonValue(run.contentHash));
    if (!run.resolvedDocSha256.empty())
    {
        object.emplace("resolvedDocSha256", pf_JsonValue(run.resolvedDocSha256));
    }
    if (!run.campaignId.empty())
    {
        object.emplace("campaignId", pf_JsonValue(run.campaignId));
        object.emplace("runIndex", pf_JsonValue(static_cast<std::int64_t>(run.runIndex)));
    }
    if (!run.warmStart.empty()) object.emplace("warmStart", pf_JsonValue(run.warmStart));
    object.emplace(
        "ingestedEnvelopes", pf_JsonValue(static_cast<std::int64_t>(run.ingestedEnvelopes)));
    return pf_JsonValue(std::move(object));
}

void handleSignal(int)
{
    g_SignalStop = 1;
}

//---------------------------------------------------------------------------
// THE PROMPT-PACK ASSEMBLER.
//
// TWO IMPLEMENTATIONS ON PURPOSE, and the conformance lane asserts they agree
// byte for byte.  This one is the product path behind `pf promptpack build`;
// tests/promptpack/build_pack.sh is a pure-script path that needs no binary,
// because a prompt pack a user cannot assemble without building C++ is a pack
// they will copy by hand and then have a stale copy of.  Two implementations
// is a cost paid deliberately, and the sha256 equality check in
// pf_PromptPack_Conformance is what makes it safe to pay.
//
// THE MANIFEST SUBSET IS TINY FOR THAT REASON.  See promptpack/manifest.yaml's
// own header: blank and '#' lines skipped, `key: "value"` at column 0,
// `modes:` at column 0, `  <name>:` at two spaces, `    - "path"` at four.
// A richer YAML would mean two YAML parsers, and two parsers of anything is
// where a byte difference comes from.
//---------------------------------------------------------------------------

/** Strip ASCII spaces and tabs from both ends.  No locale, no surprises. */
std::string trimAscii(const std::string& text)
{
    std::size_t begin = 0U;
    while (begin < text.size() && (text[begin] == ' ' || text[begin] == '\t')) ++begin;
    std::size_t end = text.size();
    while (end > begin && (text[end - 1U] == ' ' || text[end - 1U] == '\t' ||
                           text[end - 1U] == '\r'))
    {
        --end;
    }
    return text.substr(begin, end - begin);
}

/** `"quoted"` -> `quoted`; anything else is returned unchanged. */
std::string unquote(const std::string& text)
{
    if (text.size() >= 2U && text.front() == '"' && text.back() == '"')
    {
        return text.substr(1U, text.size() - 2U);
    }
    return text;
}

/**
 * Whitespace-separated token count.
 *
 * DEFINED HERE AND MIRRORED IN THE SCRIPT, because "word count" is exactly the
 * kind of quantity two implementations agree on until one of them meets a tab.
 * A word is a maximal run of characters that are none of space, tab, CR, LF.
 */
std::size_t countWords(const std::string& text)
{
    std::size_t words = 0U;
    bool inWord = false;
    for (const char ch : text)
    {
        const bool space = (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n');
        if (space) { inWord = false; }
        else if (!inWord) { inWord = true; ++words; }
    }
    return words;
}

struct PromptPackManifest
{
    bool parsed = false;
    std::string error;
    std::string packVersion;
    std::string snapshotComponent;
    std::map<std::string, std::vector<std::string> > modes;
};

// A manifest path names a file inside the pack: relative, with no component that climbs out of it (..).
bool pfPackPathInside(const std::string& relative)
{
    if (relative.empty()) return false;
    const std::filesystem::path path(relative);
    if (path.is_absolute() || path.has_root_name() || path.has_root_directory()) return false;
    for (const std::filesystem::path& part : path.lexically_normal())
    {
        if (part == "..") return false;
    }
    return true;
}

// A manifest path resolved against the pack's root stays inside it, a link in the pack followed: the path a write or
// a read takes.
bool pfPackPathResolvesInside(const std::filesystem::path& root, const std::string& relative)
{
    std::error_code ec;
    const std::filesystem::path base = std::filesystem::weakly_canonical(root, ec);
    if (ec) return false;
    const std::filesystem::path full = std::filesystem::weakly_canonical(root / relative, ec);
    if (ec) return false;
    const std::filesystem::path within = full.lexically_relative(base);
    return !within.empty() && *within.begin() != "..";
}

PromptPackManifest parsePromptPackManifest(const std::string& text)
{
    PromptPackManifest manifest;
    std::string currentMode;
    bool inModes = false;

    for (const std::string& raw : splitLines(text))
    {
        const std::string body = trimAscii(raw);
        if (body.empty() || body[0] == '#') continue;

        // Column 0: a scalar, or the modes table opening.
        if (raw.size() > 0U && raw[0] != ' ')
        {
            if (body == "modes:") { inModes = true; currentMode.clear(); continue; }
            inModes = false;
            currentMode.clear();
            const std::size_t colon = body.find(':');
            if (colon == std::string::npos) continue;
            const std::string key = trimAscii(body.substr(0U, colon));
            const std::string value = unquote(trimAscii(body.substr(colon + 1U)));
            if (key == "packVersion") manifest.packVersion = value;
            else if (key == "snapshotInjectionPoint") manifest.snapshotComponent = value;
            continue;
        }

        if (!inModes) continue;

        // Two spaces: a mode name.  Four spaces and a dash: one component.
        if (raw.compare(0U, 4U, "    ") == 0 && body.size() > 1U && body[0] == '-')
        {
            if (currentMode.empty())
            {
                manifest.error = "a component is listed before any mode is named";
                return manifest;
            }
            manifest.modes[currentMode].push_back(unquote(trimAscii(body.substr(1U))));
        }
        else if (raw.compare(0U, 2U, "  ") == 0 && !body.empty() && body.back() == ':')
        {
            currentMode = body.substr(0U, body.size() - 1U);
            manifest.modes[currentMode];
        }
    }

    if (manifest.packVersion.empty())
    {
        manifest.error = "the manifest states no packVersion";
        return manifest;
    }
    if (manifest.modes.empty())
    {
        manifest.error = "the manifest names no modes";
        return manifest;
    }
    // EVERY PATH THE MANIFEST NAMES IS INSIDE THE PACK: the snapshot is written there and each component read from
    // there. A path that is absolute or climbs out of the pack is refused, so that a manifest can neither overwrite a
    // file outside the pack nor pull one into the assembled text.
    if (!manifest.snapshotComponent.empty() && !pfPackPathInside(manifest.snapshotComponent))
    {
        manifest.error = "the snapshot path '" + manifest.snapshotComponent + "' is not a path inside the pack";
        return manifest;
    }
    for (const auto& mode : manifest.modes)
    {
        for (const std::string& component : mode.second)
        {
            if (!pfPackPathInside(component))
            {
                manifest.error = "the component '" + component + "' of mode '" + mode.first + "' is not a path inside the pack";
                return manifest;
            }
        }
    }
    manifest.parsed = true;
    return manifest;
}

/**
 * THE PACK FORMAT, and it is deliberately dull.
 *
 *   === PlasticFog prompt pack ===
 *   packVersion: <v>
 *   mode: <m>
 *   components: <n>
 *   <blank>
 *   --- BEGIN component: <path> ---
 *   <the file's bytes, verbatim>
 *   --- END component: <path> ---
 *   <blank>
 *
 * A component whose last byte is not a newline gets one, so a file saved
 * without a trailing newline cannot run its last line into the END marker.
 * That single rule is the only transformation applied to any component's
 * bytes; everything else is a copy.
 */
std::string promptPackComponentBlock(const std::string& relativePath, const std::string& content)
{
    std::string out;
    out += "--- BEGIN component: " + relativePath + " ---\n";
    out += content;
    if (content.empty() || content.back() != '\n') out += "\n";
    out += "--- END component: " + relativePath + " ---\n\n";
    return out;
}

} // namespace

//---------------------------------------------------------------------------
// Lifetime
//---------------------------------------------------------------------------

pf_Conductor::pf_Conductor() = default;

pf_Conductor::~pf_Conductor()
{
    shutdown();
}

const std::string& pf_Conductor::socketPath() const noexcept
{
    return m_Options.socketPath;
}

void pf_Conductor::requestStop() noexcept
{
    m_Stop.store(true, std::memory_order_relaxed);
}

bool pf_Conductor::start(const pf_ConductorOptions& options, std::string& error)
{
    m_Options = options;

    if (m_Options.socketPath.empty()) m_Options.socketPath = pf_ControlApi::socketPath();
    if (m_Options.socketPath.empty())
    {
        error = "no control socket path: neither PF_CONDUCTOR_SOCK nor HOME is set";
        return false;
    }
    if (!pf_ControlApi::ensureRuntimeDirectory(m_Options.socketPath, error)) return false;

    if (m_Options.runRoot.empty())
    {
        m_Options.runRoot =
            (std::filesystem::path(m_Options.socketPath).parent_path() / "runs").string();
    }
    std::error_code ec;
    std::filesystem::create_directories(m_Options.runRoot, ec);

    if (!m_Options.applicationDirectory.empty() && m_Options.applicationBinary.empty())
    {
        m_Options.applicationBinary =
            (std::filesystem::path(m_Options.applicationDirectory) / "pf_App").string();
    }

    // SINGLE INSTANCE, before anything else is touched: a second conductor
    // that got as far as opening the catalog would have written WAL files for
    // a database the first one owns.
    if (!m_Lock.acquire(pf_ControlApi::lockPathFor(m_Options.socketPath), error)) return false;
    if (m_Lock.wasStale())
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "pf_Conductor: took over a stale lock left by pid " << m_Lock.stalePid()
                      << " (that process is gone; its lock was not released)\n";
            std::cerr << pf_record.str();
        }
    }

    // The catalog is opened EAGERLY so a bad --catalog-db is a startup failure
    // rather than a surprise on the first spec verb.  The failure is kept, and
    // reported by every verb that needs the store, rather than being retried
    // silently per request.
    std::string catalogError;
    if (m_Options.catalogDatabase.empty())
    {
        m_CatalogOpen = m_Catalog.open(catalogError);
    }
    else
    {
        m_CatalogOpen = m_Catalog.open(m_Options.catalogDatabase, catalogError);
    }
    if (!m_CatalogOpen) m_CatalogError = catalogError;

    if (!m_Listener.listen(m_Options.socketPath, error))
    {
        m_Lock.release();
        return false;
    }

    //-----------------------------------------------------------------------
    // The supervisor's configuration, and the STALE SWEEP.
    //
    // The sweep removes dead RECORDS and signals NOTHING -- not even a pidfile
    // whose process is alive and still ours by the identity check, because a
    // live deployment belongs to whoever started it.  The result is kept and
    // reported by deploy.status rather than only logged, so an operator who
    // wonders what happened to a previous conductor's children can ask.
    //-----------------------------------------------------------------------
    if (m_Options.stagingRoot.empty() && !m_Options.applicationDirectory.empty())
    {
        m_Options.stagingRoot =
            std::filesystem::path(m_Options.applicationDirectory).parent_path().string();
    }
    {
        pf_SupervisorOptions supervisorOptions;
        supervisorOptions.runRoot = m_Options.runRoot;
        // This conductor's commit, compared with each remote
        // host's pf_Launch --version before the first spawn there.
        supervisorOptions.buildStamp = PF_BUILD_STAMP;
        m_Supervisor.configure(supervisorOptions);
    }
    m_StaleSweep = pf_Conductor_Supervisor::sweepStalePidFiles(m_Options.runRoot);

    return true;
}

bool pf_Conductor::recordLockOwner(std::string& error)
{
    return m_Lock.recordOwner(error);
}

void pf_Conductor::shutdown()
{
    endWaitingRepliesAtStop();   // before the socket closes
    m_Listener.close();
    if (m_CatalogOpen)
    {
        m_Catalog.close();
        m_CatalogOpen = false;
    }
    m_Lock.release();
}

int pf_Conductor::serve()
{
    std::signal(SIGINT, handleSignal);
    std::signal(SIGTERM, handleSignal);
    std::signal(SIGPIPE, SIG_IGN);

    while (!m_Stop.load(std::memory_order_relaxed) && g_SignalStop == 0)
    {
        const int connection = m_Listener.acceptOne(250);
        // The supervisor's recovery loop runs in the
        // serving loop's quarter-seconds -- a lost channel is re-attached
        // without a verb asking. And the WAITING
        // REPLIES are polled beside it -- a run.submit or run.command whose
        // child is in flight holds nothing: its child is reaped here and its
        // reply written on the child's end or at its deadline.
        m_Supervisor.tick();
        pollWaitingReplies();
        if (connection < 0) continue;
        if (!serveConnection(connection))
        {
            ::close(connection);
        }
        // else: parked in m_Waiting -- closed when its reply is written.
    }

    shutdown();
    return 0;
}

bool pf_Conductor::serveConnection(int fd)
{
    std::string buffer;
    // THE IDLE BOUND.  The conductor
    // serves one connection at a time, so a client that connected and never
    // sent a complete request line would hold every other client for its whole
    // life (a `nc -U` with nothing to say would block a ping for the 10 s of
    // its timeout).  A connection with no complete line for idleConnectionSeconds
    // (default 5: a legitimate client sends its one line within milliseconds,
    // and the conductor is never the one waited on in that direction) is closed
    // with one stderr line and no reply.  The clock restarts at every complete
    // line, so a client that sends a second request after its first reply is
    // served as before.
    // The bound closes a connection silent BEFORE a
    // request, never one awaiting its reply -- a parked connection has left
    // this loop (answerOnConnection() returned Parked) and is written to by
    // pollWaitingReplies() when its child ends.
    auto quietSince = pf_RawClock::now();
    while (!m_Stop.load(std::memory_order_relaxed) && g_SignalStop == 0)
    {
        std::string line;
        const int got = pf_ControlApi::readLine(fd, buffer, line, 250);
        if (got < 0) return false;
        if (got == 0)
        {
            if (m_Options.idleConnectionSeconds > 0 &&
                pf_RawClock::now() - quietSince >=
                    std::chrono::seconds(m_Options.idleConnectionSeconds))
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "pf_Conductor: closed an idle connection after "
                              << m_Options.idleConnectionSeconds << " s with no request\n";
                    std::cerr << pf_record.str();
                }
                return false;
            }
            continue;
        }
        quietSince = pf_RawClock::now();
        if (line.empty()) continue;

        const AnswerResult result = answerOnConnection(fd, line);
        if (result == AnswerResult::Parked) return true;
        if (result == AnswerResult::Dropped) return false;
        if (m_Stop.load(std::memory_order_relaxed)) return false;
    }
    return false;
}

pf_Conductor::AnswerResult pf_Conductor::answerOnConnection(int fd, const std::string& requestLine)
{
    pf_ControlApi::Request request;
    std::string code;
    std::string message;
    if (!pf_ControlApi::decodeRequest(requestLine, request, code, message))
    {
        return pf_ControlApi::writeAll(fd, pf_ControlApi::encodeError(request.id, code, message))
            ? AnswerResult::Served : AnswerResult::Dropped;
    }

    // THE TWO VERBS WHOSE REPLY WAITS ON A CHILD. The
    // child is spawned here and the connection PARKED with it -- its pid, its
    // deadline, the reply's half-built state -- in m_Waiting; the loop goes on
    // accepting. A refusal before the spawn (a bad argument, no runtime, a
    // spawn failure) is answered at once. The campaign loop and
    // answer() (the unit's path) still call the verbs synchronously.
    // ONE SUBMISSION AT A TIME. A run.submit, or a campaign.start whose runs are submissions too, that arrives while a
    // run.submit's child is in flight is held, its connection open, and started when that run ends (startHeldSubmits(),
    // from pollWaitingReplies()), in the order held.
    if ((request.verb == "run.submit" || request.verb == "campaign.start")
        && (submitInFlight() || !m_HeldSubmits.empty()))
    {
        HeldSubmit held;
        held.fd = fd;
        held.requestId = request.id;
        held.verb = request.verb;
        held.args = request.args;
        m_HeldSubmits.push_back(std::move(held));
        return AnswerResult::Parked;
    }
    if (request.verb == "run.submit" || request.verb == "run.command")
    {
        WaitingReply waiting;
        waiting.fd = fd;
        waiting.requestId = request.id;
        waiting.verb = request.verb;
        const Outcome outcome = (request.verb == "run.submit")
            ? verbRunSubmit(request.args, &waiting)
            : verbRunCommand(request.args, &waiting);
        if (outcome.deferred)
        {
            m_Waiting.push_back(std::move(waiting));
            return AnswerResult::Parked;
        }
        return pf_ControlApi::writeAll(fd, encodeOutcome(request.id, outcome))
            ? AnswerResult::Served : AnswerResult::Dropped;
    }

    const Outcome outcome = dispatch(request);
    return pf_ControlApi::writeAll(fd, encodeOutcome(request.id, outcome))
        ? AnswerResult::Served : AnswerResult::Dropped;
}

void pf_Conductor::pollWaitingReplies()
{
    for (std::size_t index = 0U; index < m_Waiting.size();)
    {
        WaitingReply& waiting = m_Waiting[index];
        ChildOutcome child;
        child.spawned = true;
        bool ended = false;
        int status = 0;
        const pid_t reaped = ::waitpid(waiting.pid, &status, WNOHANG);
        if (reaped == waiting.pid)
        {
            ended = true;
            if (WIFEXITED(status))
            {
                child.exitCode = WEXITSTATUS(status);
            }
            else if (WIFSIGNALED(status))
            {
                child.signalNumber = WTERMSIG(status);
                child.exitCode = 128 + child.signalNumber;
            }
            if (waiting.termSent)
            {
                // The deadline's shape, as runChild() reports it: TERM first,
                // KILL five seconds later.
                child.timedOut = true;
                child.exitCode = WIFEXITED(status) ? WEXITSTATUS(status)
                                                   : (child.signalNumber == SIGKILL ? 137 : 143);
                child.message = "the child exceeded the conductor's deadline of " +
                                std::to_string(waiting.deadlineSeconds) + "s and was " +
                                (child.signalNumber == SIGKILL ? "killed" : "terminated");
            }
        }
        else if (reaped < 0 && errno != EINTR)
        {
            ended = true;
            child.message = std::string("waitpid failed: ") + std::strerror(errno);
        }
        else
        {
            const auto now = pf_RawClock::now();
            const long long elapsed =
                std::chrono::duration_cast<std::chrono::seconds>(now - waiting.started).count();
            if (!waiting.termSent && waiting.deadlineSeconds > 0 && elapsed >= waiting.deadlineSeconds)
            {
                ::kill(waiting.pid, SIGTERM);
                waiting.termSent = true;
                waiting.termAt = now;
            }
            else if (waiting.termSent && now - waiting.termAt >= std::chrono::seconds(5))
            {
                ::kill(waiting.pid, SIGKILL);
            }
        }
        if (!ended)
        {
            ++index;
            continue;
        }
        completeWaitingReply(waiting, child);
        m_Waiting.erase(m_Waiting.begin() + static_cast<std::ptrdiff_t>(index));
    }
    startHeldSubmits();
}

bool pf_Conductor::submitInFlight() const
{
    for (const WaitingReply& waiting : m_Waiting)
    {
        if (waiting.verb == "run.submit") return true;
    }
    return false;
}

void pf_Conductor::startHeldSubmits()
{
    while (!m_HeldSubmits.empty() && !submitInFlight())
    {
        HeldSubmit held = std::move(m_HeldSubmits.front());
        m_HeldSubmits.erase(m_HeldSubmits.begin());
        if (held.verb == "campaign.start")
        {
            // a campaign runs its submissions one after another on the serving thread, as it does with no run in flight
            const Outcome outcome = verbCampaignStart(held.args);
            (void)pf_ControlApi::writeAll(held.fd, encodeOutcome(held.requestId, outcome));
            ::close(held.fd);
            continue;
        }
        WaitingReply waiting;
        waiting.fd = held.fd;
        waiting.requestId = held.requestId;
        waiting.verb = "run.submit";
        const Outcome outcome = verbRunSubmit(held.args, &waiting);
        if (outcome.deferred)
        {
            m_Waiting.push_back(std::move(waiting));
            continue;
        }
        (void)pf_ControlApi::writeAll(held.fd, encodeOutcome(held.requestId, outcome));
        ::close(held.fd);
    }
}

void pf_Conductor::completeWaitingReply(WaitingReply& waiting, const ChildOutcome& child)
{
    Outcome outcome;
    outcome.events = waiting.events;
    if (waiting.verb == "run.submit")
    {
        finishRunSubmit(waiting.run, waiting.waitSeconds, child, outcome);
    }
    else
    {
        finishRunCommand(waiting.commandData, waiting.acknowledging, child, outcome);
    }
    // A waiting client whose connection dropped: the write fails and the run's
    // record (persisted in finishRunSubmit()) is what remains of its outcome.
    (void)pf_ControlApi::writeAll(waiting.fd, encodeOutcome(waiting.requestId, outcome));
    ::close(waiting.fd);
    waiting.fd = -1;
}

void pf_Conductor::endWaitingRepliesAtStop()
{
    // a held submission never started: it is answered with the stop, before the socket closes
    for (const HeldSubmit& held : m_HeldSubmits)
    {
        Outcome refused;
        refused.ok = false;
        refused.code = pf_ControlApi::kErrorUnavailable;
        refused.message = std::string("the conductor stopped before this ") +
                          (held.verb == "campaign.start" ? "campaign" : "submission") +
                          ", held behind a run in flight, was started";
        (void)pf_ControlApi::writeAll(held.fd, encodeOutcome(held.requestId, refused));
        ::close(held.fd);
    }
    m_HeldSubmits.clear();
    if (m_Waiting.empty()) return;
    // `conductor stop` with a child in flight -- the
    // deadline's ladder at once (TERM, then KILL after five seconds) and the
    // reply written before the socket closes, in the deadline's shape with
    // status conductor_stopped.
    for (WaitingReply& waiting : m_Waiting)
    {
        if (waiting.pid > 0) ::kill(waiting.pid, SIGTERM);
    }
    const auto termAt = pf_RawClock::now();
    for (WaitingReply& waiting : m_Waiting)
    {
        ChildOutcome child;
        child.spawned = true;
        int status = 0;
        for (;;)
        {
            const pid_t reaped = ::waitpid(waiting.pid, &status, WNOHANG);
            if (reaped == waiting.pid) break;
            if (reaped < 0 && errno != EINTR) break;
            if (pf_RawClock::now() - termAt >= std::chrono::seconds(5))
            {
                ::kill(waiting.pid, SIGKILL);
                ::waitpid(waiting.pid, &status, 0);
                break;
            }
            ::usleep(100000);
        }
        child.stopped = true;
        if (WIFEXITED(status)) child.exitCode = WEXITSTATUS(status);
        else if (WIFSIGNALED(status))
        {
            child.signalNumber = WTERMSIG(status);
            child.exitCode = child.signalNumber == SIGKILL ? 137 : 143;
        }
        child.message = "the conductor stopped while this child was in flight; the child was " +
                        std::string(child.signalNumber == SIGKILL ? "killed" : "terminated");
        completeWaitingReply(waiting, child);
    }
    m_Waiting.clear();
}

//---------------------------------------------------------------------------
// Dispatch
//---------------------------------------------------------------------------

std::string pf_Conductor::answer(const std::string& requestLine)
{
    pf_ControlApi::Request request;
    std::string code;
    std::string message;
    if (!pf_ControlApi::decodeRequest(requestLine, request, code, message))
    {
        return pf_ControlApi::encodeError(request.id, code, message);
    }

    const Outcome outcome = dispatch(request);
    return encodeOutcome(request.id, outcome);
}

std::string pf_Conductor::encodeOutcome(const pf_JsonValue& requestId, const Outcome& outcome)
{
    std::string lines;
    for (const pf_JsonValue& event : outcome.events)
    {
        lines += pf_ControlApi::encodeEvent(requestId, event);
    }

    if (!outcome.ok)
    {
        lines += pf_ControlApi::encodeError(requestId, outcome.code, outcome.message, outcome.detail);
        return lines;
    }

    if (outcome.events.empty())
    {
        lines += pf_ControlApi::encodeOk(requestId, outcome.data);
        return lines;
    }

    // A streaming verb terminates with an ok that also carries done:true, so
    // one reader can serve both shapes.
    pf_JsonValue::Object terminal;
    terminal.emplace("id", requestId);
    terminal.emplace("ok", pf_JsonValue(true));
    terminal.emplace("done", pf_JsonValue(true));
    terminal.emplace("data", outcome.data.isObject() ? outcome.data : pf_JsonValue::object());
    lines += pf_JsonValue(std::move(terminal)).dump(-1) + "\n";
    return lines;
}

pf_Conductor::Outcome pf_Conductor::dispatch(const pf_ControlApi::Request& request)
{
    const std::string& verb = request.verb;

    if (verb == "ping") return verbPing(request.args);
    if (verb == "conductor.stop") return verbStop(request.args);
    if (verb == "capabilities") return verbCapabilities(request.args);
    if (verb == "spec.import") return verbSpecImport(request.args);
    if (verb == "spec.show") return verbSpecShow(request.args);
    if (verb == "spec.search") return verbSpecSearch(request.args);
    if (verb == "spec.validate") return verbSpecValidate(request.args);
    if (verb == "spec.diff") return verbSpecDiff(request.args);
    if (verb == "spec.export") return verbSpecExport(request.args);
    if (verb == "run.submit") return verbRunSubmit(request.args);
    if (verb == "run.command") return verbRunCommand(request.args);
    if (verb == "run.status") return verbRunStatus(request.args);
    if (verb == "deploy.plan") return verbDeployPlan(request.args);
    if (verb == "deploy.start") return verbDeployStart(request.args);
    if (verb == "deploy.status") return verbDeployStatus(request.args);
    if (verb == "deploy.stop") return verbDeployStop(request.args);
    if (verb == "deploy.restart") return verbDeployRestart(request.args);

    // REPEATED EXECUTION AND OBSERVATION.  results.* and logs.* are answered
    // here, as deploy.* is: v1 gaining verbs it named as coming is additive.
    if (verb == "campaign.start") return verbCampaignStart(request.args);
    if (verb == "campaign.status") return verbCampaignStatus(request.args);
    if (verb == "results.query") return verbResultsQuery(request.args);
    if (verb == "results.follow") return verbResultsFollow(request.args);
    if (verb == "logs.tail") return verbLogsTail(request.args);
    if (verb == "promptpack.build") return verbPromptPackBuild(request.args);

    Outcome failure;
    failure.ok = false;
    failure.code = pf_ControlApi::kErrorUnknownVerb;
    if (pf_ControlApi::isDeferredVerb(verb))
    {
        // NAMED, AND STILL UNKNOWN.  A verb named ahead of its implementation
        // is not a verb this build half-implements, so the code is the same one
        // a typo gets; the message is the part that differs.
        failure.message = "verb '" + verb +
                          "' is named by protocol v1 and is not offered by this "
                          "build";
    }
    else
    {
        failure.message = "verb '" + verb + "' is not one this conductor answers";
    }
    pf_JsonValue::Object detail;
    detail.emplace("verbs", stringArray(pf_ControlApi::knownVerbs()));
    failure.detail = pf_JsonValue(std::move(detail));
    return failure;
}

//---------------------------------------------------------------------------
// Preconditions
//---------------------------------------------------------------------------

bool pf_Conductor::ensureCatalog(Outcome& failure)
{
    if (m_CatalogOpen) return true;
    failure.ok = false;
    failure.code = pf_ControlApi::kErrorUnavailable;
    failure.message = "this conductor has no catalog: " + m_CatalogError;
    return false;
}

bool pf_Conductor::ensureRuntime(Outcome& failure)
{
    if (!m_Options.applicationDirectory.empty() && !m_Options.applicationBinary.empty())
    {
        std::error_code ec;
        if (!std::filesystem::exists(m_Options.applicationBinary, ec))
        {
            failure.ok = false;
            failure.code = pf_ControlApi::kErrorUnavailable;
            failure.message = "no pf_App at " + m_Options.applicationBinary;
            return false;
        }

        // THE DOMAIN IS CHECKED, NOT ASSUMED.  pf_App reads its DDS domain
        // from pf_Domain_Id.ini in its working directory -- there is no
        // --domain flag to pass it through.  So a conductor configured for one
        // domain and pointed at staging for another would submit, silently,
        // into the wrong constellation.  --domain is what makes that a
        // refusal instead, which is also what gives the flag a real job in a
        // daemon that creates no participant of its own.
        if (m_Options.domain > 0)
        {
            const std::filesystem::path idFile =
                std::filesystem::path(m_Options.applicationDirectory) / "pf_Domain_Id.ini";
            const std::string staged = readWholeFile(idFile.string());
            const long stagedDomain = std::strtol(staged.c_str(), nullptr, 10);
            if (staged.empty() || stagedDomain != m_Options.domain)
            {
                failure.ok = false;
                failure.code = pf_ControlApi::kErrorUnavailable;
                failure.message =
                    "this conductor was started with --domain " +
                    std::to_string(m_Options.domain) + " but " + idFile.string() +
                    (staged.empty() ? " could not be read"
                                    : " stages domain " + std::to_string(stagedDomain));
                return false;
            }
        }
        return true;
    }
    failure.ok = false;
    failure.code = pf_ControlApi::kErrorUnavailable;
    failure.message =
        "this conductor was started without --app-dir, so it has no staged constellation to "
        "submit against";
    return false;
}

//---------------------------------------------------------------------------
// Verbs
//---------------------------------------------------------------------------

pf_Conductor::Outcome pf_Conductor::verbPing(const pf_JsonValue&)
{
    Outcome outcome;
    pf_JsonValue::Object data;
    data.emplace("pong", pf_JsonValue(true));
    data.emplace("protocolVersion", pf_JsonValue(static_cast<std::int64_t>(pf_ControlApi::kProtocolVersion)));
    data.emplace("pid", pf_JsonValue(static_cast<std::int64_t>(::getpid())));
    data.emplace("socket", pf_JsonValue(m_Options.socketPath));
    data.emplace("catalog", pf_JsonValue(m_CatalogOpen ? m_Catalog.databasePath() : std::string()));
    data.emplace("appDir", pf_JsonValue(m_Options.applicationDirectory));
    data.emplace("runRoot", pf_JsonValue(m_Options.runRoot));
    data.emplace("domain", pf_JsonValue(static_cast<std::int64_t>(m_Options.domain)));
    data.emplace("inforepoPort", pf_JsonValue(static_cast<std::int64_t>(m_Options.inforepoPort)));
    data.emplace("runs", pf_JsonValue(static_cast<std::int64_t>(m_Runs.size())));
    outcome.data = pf_JsonValue(std::move(data));
    return outcome;
}

pf_Conductor::Outcome pf_Conductor::verbStop(const pf_JsonValue&)
{
    Outcome outcome;
    pf_JsonValue::Object data;
    data.emplace("stopping", pf_JsonValue(true));
    data.emplace("pid", pf_JsonValue(static_cast<std::int64_t>(::getpid())));
    outcome.data = pf_JsonValue(std::move(data));
    // Set AFTER the reply is built; serveConnection writes the reply and then
    // sees the flag, so a client always learns that its stop is accepted.
    m_Stop.store(true, std::memory_order_relaxed);
    return outcome;
}

pf_Conductor::Outcome pf_Conductor::verbCapabilities(const pf_JsonValue&)
{
    Outcome outcome;
    outcome.data = pf_ControlApi::capabilitiesDocument();
    return outcome;
}

pf_Conductor::Outcome pf_Conductor::verbPromptPackBuild(const pf_JsonValue& args)
{
    Outcome outcome;

    const std::string mode = readString(args, "mode");
    const std::string packRoot = readString(args, "packRoot");
    const std::string outPath = readString(args, "out");

    if (mode.empty() || packRoot.empty())
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorBadRequest;
        outcome.message = "promptpack.build needs args.mode and args.packRoot";
        return outcome;
    }

    const std::filesystem::path root(packRoot);
    const std::string manifestText = readWholeFile((root / "manifest.yaml").string());
    if (manifestText.empty())
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorNotFound;
        outcome.message = "no readable manifest at " + (root / "manifest.yaml").string();
        return outcome;
    }

    const PromptPackManifest manifest = parsePromptPackManifest(manifestText);
    if (!manifest.parsed)
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorInvalidDocument;
        outcome.message = "the pack manifest is unreadable: " + manifest.error;
        return outcome;
    }

    // ... and stays inside it when resolved, a link in the pack followed
    {
        std::vector<std::string> paths;
        if (!manifest.snapshotComponent.empty()) paths.push_back(manifest.snapshotComponent);
        const auto named = manifest.modes.find(mode);
        if (named != manifest.modes.end()) paths.insert(paths.end(), named->second.begin(), named->second.end());
        for (const std::string& relative : paths)
        {
            if (!pfPackPathResolvesInside(root, relative))
            {
                outcome.ok = false;
                outcome.code = pf_ControlApi::kErrorInvalidDocument;
                outcome.message = "the pack manifest is unreadable: the path '" + relative +
                                  "' resolves outside the pack root " + root.string();
                return outcome;
            }
        }
    }

    const auto found = manifest.modes.find(mode);
    if (found == manifest.modes.end())
    {
        std::string known;
        for (const auto& entry : manifest.modes)
        {
            if (!known.empty()) known += ", ";
            known += entry.first;
        }
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorNotFound;
        outcome.message = "the manifest names no mode '" + mode + "'; it names " + known;
        return outcome;
    }

    // THE SNAPSHOT IS REGENERATED, NOT READ.  This is the whole point of
    // building the pack through the binary: the capability statement in the
    // pack is written by the build that answers for it, in the same bytes
    // `pf capabilities --json` prints, so the two cannot disagree.  The CLI's
    // --json printer is dump(2) followed by a newline; that is reproduced here
    // rather than described, and pf_PromptPack_Conformance asserts the two are
    // byte-identical rather than trusting this comment.
    bool snapshotRegenerated = false;
    std::string snapshotError;
    std::string snapshotPath;
    if (!manifest.snapshotComponent.empty())
    {
        snapshotPath = (root / manifest.snapshotComponent).string();
        const std::string snapshot = pf_ControlApi::capabilitiesDocument().dump(2) + "\n";

        std::error_code ec;
        std::filesystem::create_directories(
            std::filesystem::path(snapshotPath).parent_path(), ec);

        std::ofstream out(snapshotPath, std::ios::out | std::ios::binary | std::ios::trunc);
        if (out)
        {
            out.write(snapshot.data(), static_cast<std::streamsize>(snapshot.size()));
            out.close();
            snapshotRegenerated = out.good() || !out.fail();
        }
        if (!snapshotRegenerated)
        {
            // NOT FATAL, AND NOT SILENT.  A read-only pack root is a legitimate
            // way to assemble a pack that is generated elsewhere, and the
            // assembly below still uses whatever snapshot is on disk.  What is
            // never acceptable is assembling from a stale snapshot while
            // reporting that it is refreshed, so the reply says which happened.
            snapshotError = "the snapshot could not be written to " + snapshotPath;
        }
    }

    //-----------------------------------------------------------------------
    // Assemble.
    //-----------------------------------------------------------------------
    const std::vector<std::string>& components = found->second;

    std::string pack;
    pack += "=== PlasticFog prompt pack ===\n";
    pack += "packVersion: " + manifest.packVersion + "\n";
    pack += "mode: " + mode + "\n";
    pack += "components: " + std::to_string(components.size()) + "\n\n";

    pf_JsonValue::Array report;
    std::size_t totalWords = 0U;
    std::vector<std::string> missing;

    for (const std::string& relative : components)
    {
        const std::string absolute = (root / relative).string();
        const std::string content = readWholeFile(absolute);
        if (content.empty() && !std::filesystem::exists(absolute)) missing.push_back(relative);

        const std::size_t words = countWords(content);
        totalWords += words;

        pf_JsonValue::Object entry;
        entry.emplace("path", pf_JsonValue(relative));
        entry.emplace("bytes", pf_JsonValue(static_cast<std::int64_t>(content.size())));
        entry.emplace("words", pf_JsonValue(static_cast<std::int64_t>(words)));
        report.emplace_back(pf_JsonValue(std::move(entry)));

        pack += promptPackComponentBlock(relative, content);
    }

    if (!missing.empty())
    {
        // A pack silently short one component is the failure this verb exists
        // to make impossible: it would assemble, hash, and read as complete.
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorNotFound;
        outcome.message = "the manifest names " + std::to_string(missing.size()) +
                          " component(s) that do not exist under " + packRoot +
                          ", first: " + missing.front();
        return outcome;
    }

    if (!outPath.empty())
    {
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::path(outPath).parent_path(), ec);
        std::ofstream out(outPath, std::ios::out | std::ios::binary | std::ios::trunc);
        if (!out)
        {
            outcome.ok = false;
            outcome.code = pf_ControlApi::kErrorInternal;
            outcome.message = "could not write the pack to " + outPath;
            return outcome;
        }
        out.write(pack.data(), static_cast<std::streamsize>(pack.size()));
        out.close();
        if (out.fail())
        {
            // the write's own result: a pack that did not reach its file is not reported as written
            outcome.ok = false;
            outcome.code = pf_ControlApi::kErrorInternal;
            outcome.message = "the pack could not be written to " + outPath;
            return outcome;
        }
    }

    pf_JsonValue::Object data;
    data.emplace("mode", pf_JsonValue(mode));
    data.emplace("packRoot", pf_JsonValue(packRoot));
    data.emplace("packVersion", pf_JsonValue(manifest.packVersion));
    data.emplace("snapshotComponent", pf_JsonValue(manifest.snapshotComponent));
    data.emplace("snapshotRegenerated", pf_JsonValue(snapshotRegenerated));
    if (!snapshotError.empty()) data.emplace("snapshotError", pf_JsonValue(snapshotError));
    data.emplace("components", pf_JsonValue(std::move(report)));
    data.emplace("totalWords", pf_JsonValue(static_cast<std::int64_t>(totalWords)));
    data.emplace("totalBytes", pf_JsonValue(static_cast<std::int64_t>(pack.size())));
    data.emplace("sha256", pf_JsonValue(pf_Hash::sha256(pack)));
    if (!outPath.empty()) data.emplace("out", pf_JsonValue(outPath));
    data.emplace("pack", pf_JsonValue(pack));
    outcome.data = pf_JsonValue(std::move(data));
    return outcome;
}

pf_Conductor::Outcome pf_Conductor::verbSpecImport(const pf_JsonValue& args)
{
    Outcome outcome;
    if (!ensureCatalog(outcome)) return outcome;

    const std::string file = readString(args, "file");
    if (file.empty())
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorBadRequest;
        outcome.message = "spec.import needs args.file";
        return outcome;
    }

    pf_CatalogIngestOptions ingestOptions;
    ingestOptions.author = readString(args, "author");
    ingestOptions.note = readString(args, "note");

    pf_CatalogIngestResult result;
    std::string error;
    if (!m_Catalog.ingest(file, ingestOptions, result, error))
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorInvalidDocument;
        outcome.message = error;
        return outcome;
    }

    // RE-IMPORTING IDENTICAL BYTES APPENDS A REVISION.  The store is
    // append-only by design, so a re-submission is a
    // real event and recording it is the honest behaviour.  What would be
    // dishonest is letting the caller believe something changed, so the fact
    // is SURFACED: the new revision's contentHash is compared with its
    // parent's and the answer carries identicalToParent.
    bool identicalToParent = false;
    if (result.hasParent)
    {
        pf_CatalogRevisionRecord parent;
        std::string parentError;
        if (m_Catalog.get(result.app, result.parentRev, parent, parentError))
        {
            identicalToParent = (parent.contentHash == result.contentHash);
        }
    }

    pf_JsonValue::Object data;
    data.emplace("app", pf_JsonValue(result.app));
    data.emplace("rev", pf_JsonValue(static_cast<std::int64_t>(result.rev)));
    data.emplace("hasParent", pf_JsonValue(result.hasParent));
    if (result.hasParent)
    {
        data.emplace("parentRev", pf_JsonValue(static_cast<std::int64_t>(result.parentRev)));
    }
    data.emplace("identicalToParent", pf_JsonValue(identicalToParent));
    data.emplace("contentHash", pf_JsonValue(result.contentHash));
    data.emplace("sourceHash", pf_JsonValue(result.sourceHash));
    data.emplace("schemaVersion", pf_JsonValue(result.schemaVersion));
    data.emplace("validationStatus", pf_JsonValue(result.validationStatus));
    data.emplace("appIdOrigin", pf_JsonValue(result.appIdOrigin));
    data.emplace("storedSources", stringArray(result.storedSources));
    data.emplace("unresolvedSources", stringArray(result.unresolvedSources));
    data.emplace(
        "unresolvedCount",
        pf_JsonValue(static_cast<std::int64_t>(result.unresolvedSources.size())));
    outcome.data = pf_JsonValue(std::move(data));
    return outcome;
}

bool pf_Conductor::resolveReference(
    const std::string& reference,
    std::string& app,
    std::int64_t& rev,
    Outcome& failure) const
{
    std::vector<pf_CatalogCandidate> candidates;
    std::string error;
    if (!m_Catalog.search(reference, candidates, error))
    {
        failure.ok = false;
        failure.code = pf_ControlApi::kErrorInternal;
        failure.message = error;
        return false;
    }

    if (candidates.empty())
    {
        failure.ok = false;
        failure.code = pf_ControlApi::kErrorNotFound;
        failure.message = "nothing in the catalog matches '" + reference + "'";
        return false;
    }

    const pf_CatalogCandidate& best = candidates.front();
    const bool identity = (best.matchKind == "exact_revision" || best.matchKind == "exact_app");
    const bool unique = (candidates.size() == 1U) || (candidates[1].score < best.score);

    if (identity && unique)
    {
        app = best.app;
        rev = best.rev;
        return true;
    }

    // NEVER A SILENT SELECTION.  A text hit, or a tie at the top of the
    // ranking, is ambiguity -- and ambiguity is answered with the ranked list
    // so the caller (interactively) or the operator (in a script) decides.
    failure.ok = false;
    failure.code = pf_ControlApi::kErrorAmbiguous;
    failure.message = "'" + reference + "' matched " + std::to_string(candidates.size()) +
                      " candidate(s); name one as app@rev";
    pf_JsonValue::Object detail;
    detail.emplace("candidates", candidateArray(candidates));
    failure.detail = pf_JsonValue(std::move(detail));
    return false;
}

pf_Conductor::Outcome pf_Conductor::verbSpecShow(const pf_JsonValue& args)
{
    Outcome outcome;
    if (!ensureCatalog(outcome)) return outcome;

    const std::string reference = readString(args, "ref");
    if (reference.empty())
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorBadRequest;
        outcome.message = "spec.show needs args.ref";
        return outcome;
    }
    std::string view = readString(args, "view");
    if (view.empty()) view = "canonical";
    if (view != "canonical" && view != "summary")
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorBadRequest;
        outcome.message = "args.view must be 'canonical' or 'summary'";
        return outcome;
    }

    std::string app;
    std::int64_t rev = 0;
    if (!resolveReference(reference, app, rev, outcome)) return outcome;

    pf_CatalogRevisionRecord record;
    std::string error;
    if (!m_Catalog.get(app, rev, record, error))
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorNotFound;
        outcome.message = error;
        return outcome;
    }

    pf_JsonValue::Object data;
    data.emplace("app", pf_JsonValue(record.app));
    data.emplace("rev", pf_JsonValue(static_cast<std::int64_t>(record.rev)));
    data.emplace("view", pf_JsonValue(view));
    data.emplace("contentHash", pf_JsonValue(record.contentHash));
    data.emplace("sourceHash", pf_JsonValue(record.sourceHash));
    data.emplace("schemaVersion", pf_JsonValue(record.schemaVersion));
    data.emplace("author", pf_JsonValue(record.author));
    data.emplace("createdUtc", pf_JsonValue(record.createdUtc));
    data.emplace("hasParent", pf_JsonValue(record.hasParent));
    if (record.hasParent)
    {
        data.emplace("parentRev", pf_JsonValue(static_cast<std::int64_t>(record.parentRev)));
    }
    // THE STORED STATUS IS AN OFFLINE MEASUREMENT, NOT A VERDICT.  It records
    // what the codec said of these bytes at INGEST, in whatever environment
    // the import ran in.  spec.validate is the authority; the field is named
    // storedValidationStatus so a reader cannot mistake one for the other.
    data.emplace("storedValidationStatus", pf_JsonValue(record.validationStatus));
    data.emplace("note", pf_JsonValue(record.note));

    if (view == "canonical")
    {
        data.emplace("canonicalDocument", pf_JsonValue(record.canonicalDoc));
    }
    else
    {
        pf_JsonValue parsed;
        if (pf_Json::parse(record.canonicalDoc, parsed) && parsed.isObject())
        {
            const pf_JsonValue* problem = parsed.find("problem");
            if (problem != nullptr && problem->isObject())
            {
                if (const pf_JsonValue* id = problem->find("id")) data.emplace("problemId", *id);
                if (const pf_JsonValue* version = problem->find("version"))
                {
                    data.emplace("problemVersion", *version);
                }
            }
            const pf_JsonValue* catalog = parsed.find("catalog");
            if (catalog != nullptr && catalog->isObject())
            {
                if (const pf_JsonValue* title = catalog->find("title"))
                {
                    data.emplace("title", *title);
                }
                if (const pf_JsonValue* tags = catalog->find("tags")) data.emplace("tags", *tags);
            }
            const pf_JsonValue* topology = parsed.find("topology");
            if (topology != nullptr && topology->isObject())
            {
                if (const pf_JsonValue* root = topology->find("rootNodeId"))
                {
                    data.emplace("rootNodeId", *root);
                }
                if (const pf_JsonValue* nodes = topology->find("nodes"))
                {
                    data.emplace(
                        "nodeCount", pf_JsonValue(static_cast<std::int64_t>(nodes->size())));
                    pf_JsonValue::Array nodeIds;
                    if (nodes->isObject())
                    {
                        for (const auto& entry : nodes->asObject())
                        {
                            nodeIds.emplace_back(pf_JsonValue(entry.first));
                        }
                    }
                    data.emplace("nodeIds", pf_JsonValue(std::move(nodeIds)));
                }
                if (const pf_JsonValue* boundaries = topology->find("boundaries"))
                {
                    data.emplace(
                        "boundaryCount",
                        pf_JsonValue(static_cast<std::int64_t>(boundaries->size())));
                }
            }
        }
        std::vector<pf_CatalogSourceRecord> sources;
        std::string sourceError;
        if (m_Catalog.sources(app, rev, sources, sourceError))
        {
            std::vector<std::string> names;
            names.reserve(sources.size());
            for (const pf_CatalogSourceRecord& source : sources) names.push_back(source.relpath);
            data.emplace("sources", stringArray(names));
        }
    }

    outcome.data = pf_JsonValue(std::move(data));
    return outcome;
}

pf_Conductor::Outcome pf_Conductor::verbSpecSearch(const pf_JsonValue& args)
{
    Outcome outcome;
    if (!ensureCatalog(outcome)) return outcome;

    const std::string query = readString(args, "query");
    if (query.empty())
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorBadRequest;
        outcome.message = "spec.search needs args.query";
        return outcome;
    }

    std::vector<pf_CatalogCandidate> candidates;
    std::string error;
    if (!m_Catalog.search(query, candidates, error))
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorInternal;
        outcome.message = error;
        return outcome;
    }

    // NOTHING MATCHED IS NOT AN ERROR.  search() returns a ranked list, and an
    // empty ranked list is a complete answer to "what matched".
    pf_JsonValue::Object data;
    data.emplace("query", pf_JsonValue(query));
    data.emplace("candidates", candidateArray(candidates));
    data.emplace("candidateCount", pf_JsonValue(static_cast<std::int64_t>(candidates.size())));
    data.emplace(
        "textSearchMode",
        pf_JsonValue(std::string(pf_Catalog::textSearchModeName(m_Catalog.textSearchMode()))));
    outcome.data = pf_JsonValue(std::move(data));
    return outcome;
}

pf_Conductor::Outcome pf_Conductor::verbSpecExport(const pf_JsonValue& args)
{
    Outcome outcome;
    if (!ensureCatalog(outcome)) return outcome;

    const std::string reference = readString(args, "ref");
    const std::string outDir = readString(args, "outDir");
    if (reference.empty() || outDir.empty())
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorBadRequest;
        outcome.message = "spec.export needs args.ref and args.outDir";
        return outcome;
    }

    std::string app;
    std::int64_t rev = 0;
    if (!resolveReference(reference, app, rev, outcome)) return outcome;

    std::vector<std::string> written;
    std::string error;
    if (!m_Catalog.exportRevision(app, rev, outDir, written, error))
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorInternal;
        outcome.message = error;
        return outcome;
    }

    pf_JsonValue::Object data;
    data.emplace("app", pf_JsonValue(app));
    data.emplace("rev", pf_JsonValue(static_cast<std::int64_t>(rev)));
    data.emplace("outDir", pf_JsonValue(outDir));
    data.emplace("written", stringArray(written));
    data.emplace("fileCount", pf_JsonValue(static_cast<std::int64_t>(written.size())));
    outcome.data = pf_JsonValue(std::move(data));
    return outcome;
}

pf_Conductor::Outcome pf_Conductor::verbSpecDiff(const pf_JsonValue& args)
{
    Outcome outcome;
    if (!ensureCatalog(outcome)) return outcome;

    const std::string leftRef = readString(args, "a");
    const std::string rightRef = readString(args, "b");
    if (leftRef.empty() || rightRef.empty())
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorBadRequest;
        outcome.message = "spec.diff needs args.a and args.b";
        return outcome;
    }

    std::string leftApp;
    std::int64_t leftRev = 0;
    if (!resolveReference(leftRef, leftApp, leftRev, outcome)) return outcome;
    std::string rightApp;
    std::int64_t rightRev = 0;
    if (!resolveReference(rightRef, rightApp, rightRev, outcome)) return outcome;

    pf_CatalogRevisionRecord left;
    pf_CatalogRevisionRecord right;
    std::string error;
    if (!m_Catalog.get(leftApp, leftRev, left, error) ||
        !m_Catalog.get(rightApp, rightRev, right, error))
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorNotFound;
        outcome.message = error;
        return outcome;
    }

    const DiffResult diff =
        diffLines(canonicalDiffLines(left.canonicalDoc), canonicalDiffLines(right.canonicalDoc));

    pf_JsonValue::Array hunks;
    hunks.reserve(diff.hunks.size());
    for (const auto& hunk : diff.hunks)
    {
        pf_JsonValue::Object entry;
        entry.emplace("op", pf_JsonValue(std::string(1, hunk.first)));
        entry.emplace("text", pf_JsonValue(hunk.second));
        hunks.emplace_back(pf_JsonValue(std::move(entry)));
    }

    pf_JsonValue::Object data;
    data.emplace("a", pf_JsonValue(leftApp + "@" + std::to_string(leftRev)));
    data.emplace("b", pf_JsonValue(rightApp + "@" + std::to_string(rightRev)));
    data.emplace("aContentHash", pf_JsonValue(left.contentHash));
    data.emplace("bContentHash", pf_JsonValue(right.contentHash));
    // IDENTITY IS DECIDED BY THE HASH, NOT BY THE DIFF.  An empty hunk list
    // and an equal content hash are two independent statements of the same
    // fact, and reporting both means a defect in one is visible against the other.
    data.emplace("identical", pf_JsonValue(left.contentHash == right.contentHash));
    data.emplace("removed", pf_JsonValue(static_cast<std::int64_t>(diff.removed)));
    data.emplace("added", pf_JsonValue(static_cast<std::int64_t>(diff.added)));
    data.emplace("coarse", pf_JsonValue(diff.coarse));
    data.emplace("hunks", pf_JsonValue(std::move(hunks)));
    outcome.data = pf_JsonValue(std::move(data));
    return outcome;
}

bool pf_Conductor::readProblemIdentity(
    const std::string& documentPath,
    std::string& problemId,
    std::string& rootNodeId)
{
    pf_JsonValue parsed;
    if (!pf_Json::readFile(documentPath, parsed) || !parsed.isObject()) return false;
    if (const pf_JsonValue* problem = parsed.find("problem"))
    {
        if (problem->isObject())
        {
            if (const pf_JsonValue* id = problem->find("id")) id->tryGetString(problemId);
        }
    }
    if (const pf_JsonValue* topology = parsed.find("topology"))
    {
        if (topology->isObject())
        {
            if (const pf_JsonValue* root = topology->find("rootNodeId"))
            {
                root->tryGetString(rootNodeId);
            }
        }
    }
    return !problemId.empty();
}

long long pf_Conductor::readResultsWindow(const std::string& documentPath)
{
    pf_JsonValue parsed;
    if (pf_Json::readFile(documentPath, parsed))
    {
        std::int64_t window = 0;
        const pf_JsonValue* const stated = parsed.findPointer("/execution/results/waitSeconds");
        if (stated != nullptr && stated->tryGetInt64(window) && window >= 0)
        {
            return static_cast<long long>(window);
        }
    }
    return static_cast<long long>(pf_ProblemResultsSpec().waitSeconds);
}

pf_Conductor::Outcome pf_Conductor::verbSpecValidate(const pf_JsonValue& args)
{
    Outcome outcome;

    // THE AUTHORITY IS pf_App --dry-run, NOT THE STORED STATUS.  The catalog's
    // validation_status is what the codec said when the bytes were INGESTED,
    // offline, in whatever environment ran the import; a document whose model
    // files were unreadable then and readable later is stored "invalid" and
    // validates clean.  So this verb runs the real thing: the same binary and
    // the same argument the harness proves, on a path that creates no DDS
    // participant and contacts no registry.
    std::string documentPath = readString(args, "file");
    std::string sourceRoot = readString(args, "sourceRoot");
    std::string app;
    std::int64_t rev = 0;
    std::string exportedInto;

    if (documentPath.empty())
    {
        const std::string reference = readString(args, "ref");
        if (reference.empty())
        {
            outcome.ok = false;
            outcome.code = pf_ControlApi::kErrorBadRequest;
            outcome.message = "spec.validate needs args.ref or args.file";
            return outcome;
        }
        if (!ensureCatalog(outcome)) return outcome;
        if (!resolveReference(reference, app, rev, outcome)) return outcome;

        // an id a catalog holds from before the codec's rule held at import names no directory
        if (!pf_ProblemInput::isStableIdentifier(app))
        {
            outcome.ok = false;
            outcome.code = pf_ControlApi::kErrorInvalidDocument;
            outcome.message = "the application id '" + app + "' may contain only letters, digits, underscore, "
                              "period and hyphen, and names no directory";
            return outcome;
        }
        exportedInto = (std::filesystem::path(m_Options.runRoot) /
                        ("validate-" + app + "-r" + std::to_string(rev)))
                           .string();
        std::error_code ec;
        std::filesystem::remove_all(exportedInto, ec);
        std::filesystem::create_directories(exportedInto, ec);

        std::vector<std::string> written;
        std::string error;
        if (!m_Catalog.exportRevision(app, rev, exportedInto, written, error))
        {
            outcome.ok = false;
            outcome.code = pf_ControlApi::kErrorInternal;
            outcome.message = error;
            return outcome;
        }
        documentPath = exportedDocumentPath(m_Catalog, app, rev, exportedInto, error);
        if (documentPath.empty())
        {
            outcome.ok = false;
            outcome.code = pf_ControlApi::kErrorInternal;
            outcome.message = "the export of " + app + "@" + std::to_string(rev) +
                              " holds no stored document" + (error.empty() ? std::string() : ": " + error);
            return outcome;
        }
        if (sourceRoot.empty()) sourceRoot = exportedInto;
    }
    else if (sourceRoot.empty())
    {
        sourceRoot = std::filesystem::path(documentPath).parent_path().string();
    }

    if (!ensureRuntime(outcome)) return outcome;

    const std::string logPath =
        (std::filesystem::path(m_Options.runRoot) / "validate.log").string();
    std::error_code ec;
    std::filesystem::remove(logPath, ec);

    // The argv is a VECTOR so that --deep can be pushed onto it; without the
    // flag it holds exactly the five arguments below, in this order. --deep is a
    // pf_App --dry-run facility, which is why it is appended here rather than
    // given a verb of its own.
    std::vector<std::string> childArguments = {
        "--problem", documentPath, "--source-root", sourceRoot, "--dry-run"};
    if (readBoolean(args, "deep", false)) childArguments.push_back("--deep");
    // --no-advisories on the same rule: pushed ONLY when the verb's args
    // carry it, so the absent-flag argv is the same five arguments in the
    // same order.
    if (readBoolean(args, "noAdvisories", false)) childArguments.push_back("--no-advisories");

    const ChildOutcome child = runChild(
        m_Options.applicationBinary,
        childArguments,
        m_Options.applicationDirectory,
        logPath,
        m_Options.validateSeconds);

    if (!child.spawned)
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorInternal;
        outcome.message = child.message;
        return outcome;
    }

    const std::string log = readWholeFile(logPath);

    // pf_App reports refusals as diagnostic lines; they are lifted verbatim
    // rather than re-worded, so the CLI shows what the codec actually said:
    // its error and warning lines (`error [<code>] <where>: <message>`, `warning [<code>] ...`)
    // and its other refusal lines. A validation its deadline ended says so
    // first, with the child's message.
    std::vector<std::string> refusals;
    if (child.timedOut) refusals.push_back("the validation did not finish: " + child.message);
    for (const std::string& line : splitLines(log))
    {
        if (line.find("error [") != std::string::npos ||
            line.find("warning [") != std::string::npos ||
            line.find("ERROR") != std::string::npos ||
            line.find("WARNING") != std::string::npos ||
            line.find("refus") != std::string::npos ||
            line.find("not executed") != std::string::npos)
        {
            refusals.push_back(line);
        }
    }

    pf_JsonValue::Object data;
    if (!app.empty())
    {
        data.emplace("app", pf_JsonValue(app));
        data.emplace("rev", pf_JsonValue(static_cast<std::int64_t>(rev)));
    }
    data.emplace("document", pf_JsonValue(documentPath));
    data.emplace("sourceRoot", pf_JsonValue(sourceRoot));
    data.emplace("valid", pf_JsonValue(child.exitCode == 0));
    data.emplace("exitCode", pf_JsonValue(static_cast<std::int64_t>(child.exitCode)));
    data.emplace("refusals", stringArray(refusals));
    data.emplace("authority", pf_JsonValue(std::string("pf_App --dry-run")));
    data.emplace("logPath", pf_JsonValue(logPath));
    outcome.data = pf_JsonValue(std::move(data));
    return outcome;
}

pf_Conductor::Outcome pf_Conductor::verbRunSubmit(const pf_JsonValue& args)
{
    // The synchronous form: the campaign loop's and answer()'s.
    return verbRunSubmit(args, nullptr);
}

pf_Conductor::Outcome pf_Conductor::verbRunSubmit(const pf_JsonValue& args, WaitingReply* deferTo)
{
    Outcome outcome;
    if (!ensureRuntime(outcome)) return outcome;

    // --wait ONLY WHEN GIVEN. A `wait`
    // argument, or the conductor's own --wait SEC, is passed to pf_App as
    // given; with neither, pf_App is launched with no --wait and the
    // definition's execution.results.waitSeconds is the window, which is read
    // below from the document the run names to bound the child.
    std::int64_t waitArgument = 0;
    const pf_JsonValue* const waitValue = args.find("wait");
    const bool waitArgumentGiven = waitValue != nullptr && waitValue->tryGetInt64(waitArgument);
    const bool waitGiven = waitArgumentGiven || m_Options.defaultWaitSeconds > 0;
    long long waitSeconds = waitArgumentGiven ? static_cast<long long>(waitArgument)
                                              : static_cast<long long>(m_Options.defaultWaitSeconds);
    const long long waitServices =
        readInteger(args, "waitServices", m_Options.defaultWaitServicesSeconds);

    pf_ConductorRun run;
    run.startedUtc = nowUtc();

    // A campaign drives this verb per tick with these three fields set;
    // a bare `pf run` leaves them empty, which is what makes a one-off run and
    // a campaign's run ONE code path rather than two that must agree.
    run.campaignId = readString(args, "campaignId");
    run.runIndex = readInteger(args, "runIndex", 0);
    run.warmStart = readString(args, "warmStart");

    std::string documentPath = readString(args, "file");
    std::string sourceRoot = readString(args, "sourceRoot");

    if (documentPath.empty())
    {
        const std::string reference = readString(args, "ref");
        if (reference.empty())
        {
            outcome.ok = false;
            outcome.code = pf_ControlApi::kErrorBadRequest;
            outcome.message = "run.submit needs args.ref or args.file";
            return outcome;
        }
        if (!ensureCatalog(outcome)) return outcome;
        if (!resolveReference(reference, run.app, run.rev, outcome)) return outcome;

        // THE STORED IDENTITY, read from the revision that is about to be
        // exported.  Recorded here rather than derived later: after the export
        // and the placement rewrite, the bytes on disk are no longer the bytes
        // the hash is taken over, which is precisely the fact the pair exists
        // to record.
        pf_CatalogRevisionRecord stored;
        std::string storedError;
        if (m_Catalog.get(run.app, run.rev, stored, storedError))
        {
            run.contentHash = stored.contentHash;
        }
    }

    ++m_RunSequence;
    run.runId = (run.app.empty() ? std::string("inline") : run.app) + "-r" +
                std::to_string(run.rev) + "-" + std::to_string(::getpid()) + "." +
                std::to_string(m_RunSequence);

    // A RUN'S DIRECTORY IS MADE BY THIS RUN: create_directory() is true only
    // for a directory it makes here. An id an earlier run left there -- a
    // conductor that got an earlier conductor's pid -- takes ~2, ~3, ..., so
    // that run's results.json is never read as this run's.
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(m_Options.runRoot), ec);
    std::filesystem::path runDirectory = std::filesystem::path(m_Options.runRoot) / run.runId;
    {
        const std::string baseId = run.runId;
        bool claimed = false;
        std::error_code claimError;
        for (unsigned attempt = 2U; attempt < 1000U; ++attempt)
        {
            if (std::filesystem::create_directory(runDirectory, claimError))
            {
                claimed = true;
                break;
            }
            if (claimError) break;
            run.runId = baseId + "~" + std::to_string(attempt);
            runDirectory = std::filesystem::path(m_Options.runRoot) / run.runId;
        }
        // every later copy, spawn and result read needs a directory this submission made
        if (!claimed)
        {
            outcome.ok = false;
            outcome.code = pf_ControlApi::kErrorInternal;
            outcome.message = "could not claim a fresh run directory under " + m_Options.runRoot +
                              (claimError ? ": " + claimError.message()
                                          : std::string(": the run-id candidates already exist"));
            return outcome;
        }
    }

    if (documentPath.empty())
    {
        // THE SOURCE ROOT IS AN EXPORT OF THE REVISION.  Not the directory the
        // document is imported from: a run has to be reproducible from the
        // store alone, and an export reproduces the SUBMITTED bytes of the
        // document and of every resource it references.
        run.specDirectory = (runDirectory / "spec").string();
        std::filesystem::create_directories(run.specDirectory, ec);

        std::vector<std::string> written;
        std::string error;
        if (!m_Catalog.exportRevision(run.app, run.rev, run.specDirectory, written, error))
        {
            outcome.ok = false;
            outcome.code = pf_ControlApi::kErrorInternal;
            outcome.message = error;
            return outcome;
        }
        documentPath = exportedDocumentPath(m_Catalog, run.app, run.rev, run.specDirectory, error);
        if (documentPath.empty())
        {
            outcome.ok = false;
            outcome.code = pf_ControlApi::kErrorInternal;
            outcome.message =
                "the export of " + run.app + "@" + std::to_string(run.rev) +
                " holds no stored document" + (error.empty() ? std::string() : ": " + error);
            return outcome;
        }
        sourceRoot = run.specDirectory;
    }
    else
    {
        if (sourceRoot.empty())
        {
            sourceRoot = std::filesystem::path(documentPath).parent_path().string();
        }
        // THE DOCUMENT THAT RUNS IS THE RUN'S OWN COPY. The author's file is
        // read, never written: a deployment's placements are written into this
        // copy (rewritePlacementsForDeployment()), and the document's references
        // still resolve against the author's directory (--source-root).
        const std::filesystem::path inputDirectory = runDirectory / "definition";
        std::error_code inputError;
        if (!std::filesystem::create_directory(inputDirectory, inputError))
        {
            outcome.ok = false;
            outcome.code = pf_ControlApi::kErrorInternal;
            outcome.message = "could not create the run's definition directory " + inputDirectory.string() +
                              (inputError ? ": " + inputError.message() : ": the path already exists");
            return outcome;
        }
        const std::filesystem::path copy = inputDirectory / std::filesystem::path(documentPath).filename();
        std::error_code copied;
        std::filesystem::copy_file(documentPath, copy, std::filesystem::copy_options::none, copied);
        if (copied)
        {
            outcome.ok = false;
            outcome.code = pf_ControlApi::kErrorInternal;
            outcome.message = "could not copy " + documentPath + " into the run's directory " +
                              runDirectory.string() + ": " + copied.message();
            return outcome;
        }
        documentPath = copy.string();
    }

    run.documentPath = documentPath;
    if (run.specDirectory.empty()) run.specDirectory = sourceRoot;

    // A DEPLOYMENT IS THE PLACEMENT RESOLUTION, so a submission made against
    // one carries the RESOLVED form of every binding rather than the authored
    // one.  See rewritePlacementsForDeployment().
    std::string rewriteError;
    const std::size_t rewritten = rewritePlacementsForDeployment(run.documentPath, run.app, run.rev, rewriteError);
    if (!rewriteError.empty())
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorInternal;
        outcome.message = rewriteError;
        return outcome;
    }
    if (rewritten > 0U)
    {
        pf_JsonValue::Object event;
        event.emplace("phase", pf_JsonValue(std::string("placements_resolved")));
        event.emplace("deployId", pf_JsonValue(m_Supervisor.deployId()));
        event.emplace("bindings", pf_JsonValue(static_cast<std::int64_t>(rewritten)));
        outcome.events.emplace_back(pf_JsonValue(std::move(event)));
    }

    // THE RESOLVED IDENTITY.  Taken AFTER the placement rewrite, over the exact
    // bytes pf_App is about to be handed, so it answers "what actually ran"
    // rather than "what is stored".  On an undeployed submission the export is
    // unchanged and the two hashes describe the same document -- and it is
    // still recorded, because absent would mean not observed and it is.
    run.resolvedDocSha256 = pf_Hash::sha256(readWholeFile(run.documentPath));

    readProblemIdentity(run.documentPath, run.problemId, run.rootNodeId);
    if (!waitGiven) waitSeconds = readResultsWindow(run.documentPath);

    run.resultsPath = (runDirectory / "results.json").string();
    run.snapshotPath = run.resultsPath + ".topology.json";
    run.logPath = (runDirectory / "app.log").string();

    std::vector<std::string> arguments = {
        "--problem", run.documentPath,
        "--source-root", sourceRoot};
    if (waitGiven)
    {
        arguments.push_back("--wait");
        arguments.push_back(std::to_string(waitSeconds));
    }
    arguments.push_back("--out");
    arguments.push_back(run.resultsPath);
    if (waitServices > 0)
    {
        arguments.push_back("--wait-services");
        arguments.push_back(std::to_string(waitServices));
    }
    std::string ddsError;
    const std::vector<std::string> ddsArguments = ddsArgumentsFor(runDirectory.string(), ddsError);
    if (!ddsError.empty())
    {
        // the requested transport could not be generated or written whole: no child is started
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorUnavailable;
        outcome.message = ddsError;
        return outcome;
    }
    for (const std::string& argument : ddsArguments)
    {
        arguments.push_back(argument);
    }

    {
        pf_JsonValue::Object event;
        event.emplace("phase", pf_JsonValue(std::string("submitting")));
        event.emplace("runId", pf_JsonValue(run.runId));
        event.emplace("document", pf_JsonValue(run.documentPath));
        event.emplace("sourceRoot", pf_JsonValue(sourceRoot));
        // The window the child runs under, where it came from,
        // and the deadline the conductor kills it at.
        event.emplace("waitSeconds", pf_JsonValue(static_cast<std::int64_t>(waitSeconds)));
        event.emplace("waitFrom", pf_JsonValue(std::string(
            waitArgumentGiven ? "argument" : (waitGiven ? "conductor" : "definition"))));
        // The services window is part of the deadline.
        event.emplace("deadlineSeconds", pf_JsonValue(static_cast<std::int64_t>(
            pfChildDeadlineSeconds(waitSeconds, waitServices, m_Options.childGraceSeconds))));
        outcome.events.emplace_back(pf_JsonValue(std::move(event)));
    }

    const int deadlineSeconds =
        pfChildDeadlineSeconds(waitSeconds, waitServices, m_Options.childGraceSeconds);

    // A WAITING REPLY. The child is spawned and the
    // connection parked with it; the serving loop's ticks reap it and
    // finishRunSubmit() completes the reply then, exactly as the synchronous
    // form below completes it at once.
    if (deferTo != nullptr)
    {
        std::string spawnError;
        const pid_t pid = spawnChild(
            m_Options.applicationBinary, arguments, m_Options.applicationDirectory, run.logPath, spawnError);
        if (pid < 0)
        {
            outcome.ok = false;
            outcome.code = pf_ControlApi::kErrorInternal;
            outcome.message = spawnError;
            return outcome;
        }
        deferTo->pid = pid;
        deferTo->started = pf_RawClock::now();
        deferTo->deadlineSeconds = deadlineSeconds;
        deferTo->run = run;
        deferTo->waitSeconds = waitSeconds;
        deferTo->events = outcome.events;
        outcome.deferred = true;
        return outcome;
    }

    const ChildOutcome child = runChild(
        m_Options.applicationBinary,
        arguments,
        m_Options.applicationDirectory,
        run.logPath,
        deadlineSeconds,
        m_CampaignTick);
    finishRunSubmit(run, waitSeconds, child, outcome);
    return outcome;
}

void pf_Conductor::finishRunSubmit(
    pf_ConductorRun& run, long long waitSeconds, const ChildOutcome& child, Outcome& outcome)
{
    run.finishedUtc = nowUtc();
    run.exitCode = child.exitCode;

    if (!child.spawned)
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorInternal;
        outcome.message = child.message;
        return;
    }

    // The results document is the RUN's own account of itself.  It is read
    // whatever the exit code is: a failed submission that still published a
    // terminal envelope has a status worth reporting, and the exit code alone
    // would throw it away.
    pf_ConductorDocumentFacts facts;   // what pf_App's exit is taken from, where it ended on a signal
    {
        pf_JsonValue results;
        if (pf_Json::readFile(run.resultsPath, results) && results.isObject())
        {
            facts.read = true;
            if (const pf_JsonValue* correlation = results.find("correlationId"))
            {
                correlation->tryGetString(run.correlationId);
            }
            if (const pf_JsonValue* rejected = results.find("rejected"))
            {
                rejected->tryGetBoolean(facts.rejected);
            }
            if (const pf_JsonValue* proof = results.find("proofStatus"))
            {
                proof->tryGetString(run.proofStatus);
            }
            bool finalWord = true;
            if (const pf_JsonValue* finalField = results.find("final"))
            {
                finalField->tryGetBoolean(finalWord);
            }
            if (const pf_JsonValue* overall = results.find("overall"))
            {
                if (overall->isObject())
                {
                    facts.finalArrived = finalWord;
                    if (const pf_JsonValue* status = overall->find("status"))
                    {
                        status->tryGetString(run.status);
                    }
                    if (const pf_JsonValue* provenance = overall->find("provenance"))
                    {
                        std::string pricing;
                        const pf_JsonValue* word = provenance->isObject() ? provenance->find("pricing") : nullptr;
                        const pf_JsonValue* blocks = provenance->isObject() ? provenance->find("substitutedBlocks") : nullptr;
                        if (word != nullptr && word->tryGetString(pricing))
                        {
                            facts.pricingDistributed = pricing == "distributed";
                        }
                        else
                        {
                            facts.pricingDistributed =
                                !(blocks != nullptr && blocks->isArray() && !blocks->asArray().empty());
                        }
                    }
                    if (const pf_JsonValue* errors = overall->find("serviceErrors"))
                    {
                        facts.envelopeServiceErrors = errors->isArray() && !errors->asArray().empty();
                    }
                    if (const pf_JsonValue* objective = overall->find("objectiveValue"))
                    {
                        run.hasObjective = objective->tryGetDouble(run.objective);
                    }
                }
            }
            facts.status = run.status;
        }
    }
    if (run.status.empty())
    {
        // A child the conductor's stop ended says so.
        run.status = child.stopped ? "conductor_stopped"
                   : child.timedOut ? "deadline_exceeded" : "no_envelope";
    }

    // THE RUN IS RECORDED FIRST.  The catalog keeps an envelope only beside the
    // run it belongs to (its trigger refuses an event whose run is not
    // recorded), so the run's row is written before its envelopes, and again
    // after them with what the ingestion read (the correlation id the results
    // document carries fills the one the first write left empty).
    persistRun(run);

    // INGESTION.  The run's own results-document set becomes rows, once.
    // It runs whatever the exit code is, for the same reason the document is
    // read whatever the exit code is: a failed submission that still published
    // a terminal envelope has evidence in it.
    {
        std::vector<std::string> diagnostics;
        run.ingestedEnvelopes = ingestRunResults(run, diagnostics);
        for (const std::string& diagnostic : diagnostics)
        {
            pf_JsonValue::Object event;
            event.emplace("phase", pf_JsonValue(std::string("ingest")));
            event.emplace("runId", pf_JsonValue(run.runId));
            event.emplace("note", pf_JsonValue(diagnostic));
            outcome.events.emplace_back(pf_JsonValue(std::move(event)));
        }
        if (run.ingestedEnvelopes > 0)
        {
            pf_JsonValue::Object event;
            event.emplace("phase", pf_JsonValue(std::string("ingested")));
            event.emplace("runId", pf_JsonValue(run.runId));
            event.emplace(
                "envelopes", pf_JsonValue(static_cast<std::int64_t>(run.ingestedEnvelopes)));
            outcome.events.emplace_back(pf_JsonValue(std::move(event)));
        }
    }
    persistRun(run);

    m_Runs.push_back(run);

    pf_JsonValue data = runValue(run);
    data.asObject().emplace("timedOut", pf_JsonValue(child.timedOut));
    if (child.stopped) data.asObject().emplace("stopped", pf_JsonValue(true));
    data.asObject().emplace("waitSeconds", pf_JsonValue(static_cast<std::int64_t>(waitSeconds)));
    outcome.data = data;

    // Exit 11 is a success with a
    // warning -- the run keeps exitCode 11 and its status, and its data says
    // it is degraded; every other non-zero exit is a failed run.
    // AN ANSWER ON DISK BESIDE A CRASH. pf_App that ended on a signal after it wrote its results document (a crash as
    // it left, in its transport's teardown) left the run's account whole: the run reads as pf_App would have exited
    // on that document, by pf_App's own mapping (a rejection, no final envelope, a service error, the status), its
    // real exit kept, the signal named in its data.
    int readExit = child.exitCode;
    if (facts.read && child.signalNumber != 0 && !child.timedOut && !child.stopped)
    {
        readExit = pf_ConductorExitForDocument(facts);
        outcome.data.asObject().emplace(
            "crashedWhileLeaving",
            pf_JsonValue("pf_App ended on signal " + std::to_string(child.signalNumber) +
                         " after it wrote its results document (results.json); the run reads as pf_App's exit for"
                         " that document would (exit " + std::to_string(readExit) + ")"));
    }
    const pf_ConductorRunExitReading reading = pf_ConductorReadRunExit(readExit);
    if (reading.degraded)
    {
        outcome.data.asObject().emplace(
            "warning",
            pf_JsonValue(std::string(
                "completed_degraded: optimal, with a block priced by its master in place of its own "
                "service (pf_App exit 11)")));
    }
    if (!reading.succeeded)
    {
        // a run read by its results document says so: the exit it is read as, beside the one pf_App ended with
        std::string meaning = reading.meaning;
        if (readExit != child.exitCode)
        {
            meaning = "read as exit " + std::to_string(readExit) + " by its results document" +
                      (meaning.empty() ? std::string() : ", " + meaning);
        }
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorRunFailed;
        outcome.message = "pf_App exited " + std::to_string(child.exitCode) +
                          (!meaning.empty() ? " (" + meaning + ")"
                           : child.message.empty() ? std::string() : " (" + child.message + ")");
        outcome.detail = outcome.data;
    }
}

pf_Conductor::Outcome pf_Conductor::verbRunCommand(const pf_JsonValue& args)
{
    return verbRunCommand(args, nullptr);
}

pf_Conductor::Outcome pf_Conductor::verbRunCommand(const pf_JsonValue& args, WaitingReply* deferTo)
{
    Outcome outcome;
    if (!ensureRuntime(outcome)) return outcome;

    const std::string verb = readString(args, "verb");
    if (verb != "pause" && verb != "resume" && verb != "stop" && verb != "patch")
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorBadRequest;
        outcome.message = "run.command args.verb must be pause, resume, stop or patch";
        return outcome;
    }

    const std::string runId = readString(args, "runId");
    // THE RUN IN FLIGHT FIRST: a submission waiting on its child is the newest
    // run, and its snapshot is written as soon as its OverallProblem is
    // published; then the finished runs, newest first. Copied: answering may
    // move the waiting list.
    pf_ConductorRun addressed;
    bool found = false;
    for (auto it = m_Waiting.rbegin(); it != m_Waiting.rend() && !found; ++it)
    {
        if (it->verb == "run.submit" && (runId.empty() || it->run.runId == runId))
        {
            addressed = it->run;
            found = true;
        }
    }
    for (auto it = m_Runs.rbegin(); it != m_Runs.rend() && !found; ++it)
    {
        if (runId.empty() || it->runId == runId)
        {
            addressed = *it;
            found = true;
        }
    }
    const pf_ConductorRun* run = found ? &addressed : nullptr;
    if (run == nullptr)
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorNotFound;
        outcome.message = runId.empty()
                              ? std::string("this conductor has run nothing to command")
                              : "no run named '" + runId + "'";
        return outcome;
    }

    std::error_code ec;
    if (!std::filesystem::exists(run->snapshotPath, ec))
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorNotFound;
        outcome.message = "run '" + run->runId + "' wrote no topology snapshot at " +
                          run->snapshotPath + ", so there is nothing to address";
        return outcome;
    }

    std::string target = readString(args, "target");
    if (target.empty()) target = run->rootNodeId;
    if (target.empty())
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorBadRequest;
        outcome.message = "run.command needs args.target and the run names no root node";
        return outcome;
    }

    const long long waitSeconds = readInteger(args, "wait", 10);

    ++m_RunSequence;
    const std::string commandId =
        run->problemId + "_" + verb + "_" + std::to_string(m_RunSequence);
    const std::filesystem::path commandPath =
        std::filesystem::path(m_Options.runRoot) / run->runId / (commandId + ".json");

    // A patch's document names its target by the form
    // the run's snapshot says it is (patchCommandDocument()) and carries its
    // limits; pf_App --command resolves and refuses as for any patch.
    if (verb == "patch")
    {
        const pf_JsonValue* limits = args.find("limits");
        if (limits == nullptr || !limits->isObject() || limits->asObject().empty())
        {
            outcome.ok = false;
            outcome.code = pf_ControlApi::kErrorBadRequest;
            outcome.message = "run.command patch needs args.limits, an object of KEY: VALUE";
            return outcome;
        }
        std::vector<std::string> nodeIds;
        pf_JsonValue snapshot;
        if (pf_Json::readFile(run->snapshotPath, snapshot) && snapshot.find("nodes") != nullptr
            && snapshot.find("nodes")->isObject())
        {
            for (const auto& node : snapshot.find("nodes")->asObject()) nodeIds.push_back(node.first);
        }
        if (!pf_Json::writeFile(
                commandPath.string(),
                patchCommandDocument(commandId, run->problemId, target, *limits, nodeIds)))
        {
            outcome.ok = false;
            outcome.code = pf_ControlApi::kErrorInternal;
            outcome.message = "could not write the command document at " + commandPath.string();
            return outcome;
        }
    }
    else
    {
        pf_JsonValue::Object targets;
        targets.emplace("nodeIds", stringArray({target}));

        pf_JsonValue::Object command;
        command.emplace("id", pf_JsonValue(commandId));
        command.emplace("problemId", pf_JsonValue(run->problemId));
        command.emplace("verb", pf_JsonValue(verb));
        command.emplace("targets", pf_JsonValue(std::move(targets)));
        command.emplace("applyToChildren", pf_JsonValue(readBoolean(args, "applyToChildren", false)));

        pf_JsonValue::Object document;
        document.emplace("schemaVersion", pf_JsonValue(std::string("pf.problem_command.v1")));
        document.emplace("command", pf_JsonValue(std::move(command)));

        if (!pf_Json::writeFile(commandPath.string(), pf_JsonValue(std::move(document))))
        {
            outcome.ok = false;
            outcome.code = pf_ControlApi::kErrorInternal;
            outcome.message = "could not write the command document at " + commandPath.string();
            return outcome;
        }
    }

    const std::string logPath =
        (std::filesystem::path(m_Options.runRoot) / run->runId / (commandId + ".log")).string();

    std::vector<std::string> arguments = {
        "--command", commandPath.string(),
        "--against", run->snapshotPath,
        "--wait", std::to_string(waitSeconds)};
    std::string ddsError;
    const std::vector<std::string> ddsArguments = ddsArgumentsFor(
        (std::filesystem::path(m_Options.runRoot) / run->runId).string(), ddsError);
    if (!ddsError.empty())
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorUnavailable;
        outcome.message = ddsError;
        return outcome;
    }
    for (const std::string& argument : ddsArguments)
    {
        arguments.push_back(argument);
    }

    // WHAT EXIT 0 MEANS DEPENDS ON THE VERB, and saying so is the whole point
    // of reporting ackSemantics.  pause and resume report themselves on
    // PF_SERVICE_STATUS, so exit 0 means every target acknowledged.  start,
    // stop and halt have carried no lifecycle report since 2021, so exit 0
    // means the command is PUBLISHED (pf_Submit_Flow.h, "VERBS WITHOUT AN
    // ACKNOWLEDGEMENT").  A reply that called both of those "acknowledged"
    // would be inventing evidence for the second.
    const bool acknowledging = (verb == "pause" || verb == "resume" || verb == "patch");

    pf_JsonValue::Object data;
    data.emplace("runId", pf_JsonValue(run->runId));
    data.emplace("verb", pf_JsonValue(verb));
    data.emplace("target", pf_JsonValue(target));
    data.emplace("problemId", pf_JsonValue(run->problemId));
    data.emplace("commandDocument", pf_JsonValue(commandPath.string()));
    data.emplace("against", pf_JsonValue(run->snapshotPath));
    data.emplace(
        "ackSemantics",
        pf_JsonValue(std::string(acknowledging ? "acknowledged" : "publish_only")));
    data.emplace("logPath", pf_JsonValue(logPath));

    const int deadlineSeconds = pfChildDeadlineSeconds(waitSeconds, 0, 30);

    // A WAITING REPLY, as run.submit's.
    if (deferTo != nullptr)
    {
        std::string spawnError;
        const pid_t pid = spawnChild(
            m_Options.applicationBinary, arguments, m_Options.applicationDirectory, logPath, spawnError);
        if (pid < 0)
        {
            outcome.ok = false;
            outcome.code = pf_ControlApi::kErrorInternal;
            outcome.message = spawnError;
            return outcome;
        }
        deferTo->pid = pid;
        deferTo->started = pf_RawClock::now();
        deferTo->deadlineSeconds = deadlineSeconds;
        deferTo->commandData = data;
        deferTo->acknowledging = acknowledging;
        outcome.deferred = true;
        return outcome;
    }

    const ChildOutcome child = runChild(
        m_Options.applicationBinary,
        arguments,
        m_Options.applicationDirectory,
        logPath,
        deadlineSeconds);
    finishRunCommand(data, acknowledging, child, outcome);
    return outcome;
}

void pf_Conductor::finishRunCommand(
    const pf_JsonValue::Object& commandData, bool acknowledging, const ChildOutcome& child, Outcome& outcome)
{
    if (!child.spawned)
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorInternal;
        outcome.message = child.message;
        return;
    }

    pf_JsonValue::Object data = commandData;
    // Exit 3 means published and not acknowledged, 9 published and answered
    // with a failure.
    const pf_ConductorCommandExitReading reading = pf_ConductorReadCommandExit(child.exitCode, acknowledging);
    data.emplace("exitCode", pf_JsonValue(static_cast<std::int64_t>(child.exitCode)));
    data.emplace("published", pf_JsonValue(reading.published));
    data.emplace("acknowledged", pf_JsonValue(reading.acknowledged));
    if (child.stopped) data.emplace("stopped", pf_JsonValue(true));
    outcome.data = pf_JsonValue(std::move(data));

    if (!reading.succeeded)
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorRunFailed;
        outcome.message = "pf_App --command exited " + std::to_string(child.exitCode) +
                          (reading.meaning.empty() ? std::string() : " (" + reading.meaning + ")");
        outcome.detail = outcome.data;
    }
}

pf_JsonValue pf_Conductor::patchCommandDocument(
    const std::string& commandId,
    const std::string& problemId,
    const std::string& target,
    const pf_JsonValue& limits,
    const std::vector<std::string>& snapshotNodeIds)
{
    pf_JsonValue::Object targets;
    if (!target.empty() && target.size() <= 19U && target.find_first_not_of("0123456789") == std::string::npos)
    {
        pf_JsonValue::Array serviceIds;
        serviceIds.emplace_back(pf_JsonValue(static_cast<std::uint64_t>(std::strtoull(target.c_str(), nullptr, 10))));
        targets.emplace("serviceIds", pf_JsonValue(std::move(serviceIds)));
    }
    else if (std::find(snapshotNodeIds.begin(), snapshotNodeIds.end(), target) != snapshotNodeIds.end())
    {
        targets.emplace("nodeIds", stringArray({target}));
    }
    else
    {
        targets.emplace("modelRefs", stringArray({target}));
    }

    pf_JsonValue::Object command;
    command.emplace("id", pf_JsonValue(commandId));
    command.emplace("problemId", pf_JsonValue(problemId));
    command.emplace("verb", pf_JsonValue(std::string("patch")));
    command.emplace("targets", pf_JsonValue(std::move(targets)));
    command.emplace("limits", limits);

    pf_JsonValue::Object document;
    document.emplace("schemaVersion", pf_JsonValue(std::string("pf.problem_command.v1")));
    document.emplace("command", pf_JsonValue(std::move(command)));
    return pf_JsonValue(std::move(document));
}

pf_Conductor::Outcome pf_Conductor::verbRunStatus(const pf_JsonValue& args)
{
    Outcome outcome;
    const std::string runId = readString(args, "runId");

    pf_JsonValue::Array runs;
    for (const pf_ConductorRun& run : m_Runs)
    {
        if (!runId.empty() && run.runId != runId) continue;
        runs.emplace_back(runValue(run));
    }
    // the runs still in flight, after the finished ones, marked so
    for (const WaitingReply& waiting : m_Waiting)
    {
        if (waiting.verb != "run.submit") continue;
        if (!runId.empty() && waiting.run.runId != runId) continue;
        pf_JsonValue value = runValue(waiting.run);
        if (value.isObject()) value.asObject().emplace("inFlight", pf_JsonValue(true));
        runs.emplace_back(std::move(value));
    }

    if (!runId.empty() && runs.empty())
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorNotFound;
        outcome.message = "no run named '" + runId + "'";
        return outcome;
    }

    pf_JsonValue::Object data;
    data.emplace("runCount", pf_JsonValue(static_cast<std::int64_t>(runs.size())));
    data.emplace("runs", pf_JsonValue(std::move(runs)));
    // The run records this verb lists live for the life of this daemon; the
    // store's pf_run rows (recordRun()) are a separate record.
    data.emplace("persistent", pf_JsonValue(false));
    outcome.data = pf_JsonValue(std::move(data));
    return outcome;
}

//---------------------------------------------------------------------------
// Deployment
//---------------------------------------------------------------------------

bool pf_Conductor::loadDefinition(
    const std::string& reference,
    std::string& app,
    std::int64_t& rev,
    pf_ProblemDefinition& definition,
    Outcome& failure)
{
    if (!ensureCatalog(failure)) return false;
    if (!resolveReference(reference, app, rev, failure)) return false;

    pf_CatalogRevisionRecord record;
    std::string error;
    if (!m_Catalog.get(app, rev, record, error))
    {
        failure.ok = false;
        failure.code = pf_ControlApi::kErrorNotFound;
        failure.message = error;
        return false;
    }

    pf_JsonValue parsed;
    if (!pf_Json::parse(record.canonicalDoc, parsed))
    {
        failure.ok = false;
        failure.code = pf_ControlApi::kErrorInternal;
        failure.message = "the stored canonical document of " + app + "@" +
                          std::to_string(rev) + " does not parse";
        return false;
    }

    pf_ProblemInput_Report report;
    pf_ProblemInput_Options options;
    // NOT RESOLVED, DELIBERATELY.  A plan is decided by topology and
    // placement; opening model files to decide where to put a process would
    // make `deploy plan` depend on a filesystem it is only describing, and
    // would give the verb a side condition an operator cannot see.
    options.resolveExternalResources = false;
    pf_ProblemInput::parseProblemValue(parsed, definition, report, options);

    // A REFUSED DOCUMENT STILL HAS A TOPOLOGY, and that is exactly what makes
    // `deploy plan` useful before a retirement lands: the plan is what the
    // deployment WOULD be.  Only a document that could not be read at all --
    // no root node -- has no plan to describe.
    if (definition.rootNodeId.empty())
    {
        failure.ok = false;
        failure.code = pf_ControlApi::kErrorInvalidDocument;
        failure.message = app + "@" + std::to_string(rev) +
                          " could not be read into a topology:\n" + report.toText();
        return false;
    }
    return true;
}

pf_DeployPlanner::Context pf_Conductor::planContext(
    const std::string& app,
    std::int64_t rev) const
{
    pf_DeployPlanner::Context context;
    context.app = app;
    context.rev = rev;
    context.applicationDirectory = m_Options.applicationDirectory;
    context.stagingRoot = m_Options.stagingRoot;
    context.domain = m_Options.domain;
    context.inforepoPort = m_Options.inforepoPort;

    // THE DISCOVERY FORM (pf_Config.h): the key when it is set, the repository
    // when this conductor is given an InfoRepo port, else the key's default.
    const pf_Config& config = pf_Config::instance();
    context.discovery = pf_DiscoveryFor(m_Options.inforepoPort > 0);
    context.domainGain = static_cast<int>(config.getLong("pf.transport.domain_gain"));
    context.resendPeriodSeconds = static_cast<int>(config.getLong("pf.transport.resend_period_s"));
    const std::string peersFile = config.get("pf.transport.peers");
    if (context.discovery == "rtps" && !peersFile.empty())
    {
        std::ifstream file(peersFile);
        if (!file)
        {
            context.peersError = "the peers file " + peersFile + " cannot be read";
        }
        else
        {
            std::ostringstream text;
            text << file.rdbuf();
            if (pf_TransportRtps::parsePeers(text.str(), context.peers, context.peersError))
            {
                // This host's own line: the one whose address an interface of this host holds.
                struct ifaddrs* interfaces = nullptr;
                if (::getifaddrs(&interfaces) == 0)
                {
                    for (const struct ifaddrs* each = interfaces; each != nullptr; each = each->ifa_next)
                    {
                        if (each->ifa_addr == nullptr || each->ifa_addr->sa_family != AF_INET) continue;
                        char buffer[INET_ADDRSTRLEN] = {0};
                        const struct sockaddr_in* in = reinterpret_cast<const struct sockaddr_in*>(each->ifa_addr);
                        if (::inet_ntop(AF_INET, &in->sin_addr, buffer, sizeof(buffer)) == nullptr) continue;
                        for (const pf_RtpsPeerHost& peer : context.peers)
                        {
                            if (peer.address == buffer && context.localAddress.empty()) context.localAddress = buffer;
                        }
                    }
                    ::freeifaddrs(interfaces);
                }
                if (context.localAddress.empty())
                {
                    context.peersError = "no line of the peers file " + peersFile +
                                         " names an address of this host";
                }
            }
        }
    }
    // THE HOST MAP (pf.hosting.host_map; pf_HostMap.h): read here, placed by the planner.
    context.hostMapFile = config.get("pf.hosting.host_map");
    if (!context.hostMapFile.empty())
    {
        std::ifstream file(context.hostMapFile);
        if (!file)
        {
            context.hostMapError = "the host map " + context.hostMapFile + " cannot be read";
        }
        else
        {
            std::ostringstream text;
            text << file.rdbuf();
            pf_HostMap::parse(text.str(), context.hostMap, context.hostMapError);
        }
    }
    return context;
}

std::vector<std::string> pf_Conductor::ddsArgumentsFor(const std::string& runDirectory, std::string& failure) const
{
    failure.clear();
    // Under `local`, and with no deployment, the plain line --
    // `-DCPSInfoRepo localhost:<port>` when a
    // port is stated.  Under a deployment made from a file profile the
    // conductor's own pf_App children point at the InfoRepo's address and
    // advertise the conductor's host in THE FORM: a transport file written
    // into the run's directory, -DCPSConfigFile <that file>,
    // -ORBListenEndpoints iiop://<address>:, never -DCPSDefaultAddress.
    std::vector<std::string> arguments;
    // UNDER RTPS DISCOVERY (pf.transport.discovery; pf_Config.h): no InfoRepo
    // to point at. The conductor's own pf_App children take the configuration
    // file its host's services take -- the active plan's when there is one,
    // else the multicast form -- written into the run's directory.
    if (pf_DiscoveryFor(m_Options.inforepoPort > 0) == "rtps")
    {
        std::string text;
        const auto planned = m_ActivePlan.rtpsIniByHost.find(std::string());
        if (m_HasActivePlan && planned != m_ActivePlan.rtpsIniByHost.end())
        {
            text = planned->second;
        }
        else
        {
            const pf_Config& config = pf_Config::instance();
            std::string error;
            if (!pf_TransportRtps::rtpsIniText(
                    m_Options.domain, static_cast<int>(config.getLong("pf.transport.domain_gain")),
                    static_cast<int>(config.getLong("pf.transport.resend_period_s")), std::string(), {}, 0, text, error))
            {
                // the port-range refusal stops the launch before any file is written
                failure = "pf.transport.discovery=rtps: " + error;
                return {};
            }
        }
        const std::string file = (std::filesystem::path(runDirectory) / "pf_rtps.ini").string();
        std::error_code ec;
        std::filesystem::create_directories(runDirectory, ec);
        std::ofstream rtps(file, std::ios::out | std::ios::binary | std::ios::trunc);
        rtps << text;
        rtps.close();
        if (rtps.fail())
        {
            failure = "the RTPS configuration could not be written whole into " + file;
            return {};
        }
        arguments = {"-DCPSConfigFile", file};
        return arguments;
    }
    // (A file profile's conductor host, or a host map's `local`: either gives the plan an address.)
    if (m_HasActivePlan && !m_ActivePlan.conductorAddress.empty() && !m_ActivePlan.infoRepoAddress.empty() &&
        m_Options.inforepoPort > 0)
    {
        const std::string file =
            (std::filesystem::path(runDirectory) / "pf_transport.ini").string();
        std::error_code ec;
        std::filesystem::create_directories(runDirectory, ec);
        std::ofstream transport(file, std::ios::out | std::ios::binary | std::ios::trunc);
        transport << pf_Child::transportFileText(m_ActivePlan.conductorAddress);
        transport.close();
        if (transport.fail())
        {
            failure = "the transport configuration could not be written whole into " + file;
            return {};
        }
        arguments = {"-DCPSConfigFile", file,
                     "-ORBListenEndpoints", "iiop://" + m_ActivePlan.conductorAddress + ":",
                     "-DCPSInfoRepo", m_ActivePlan.infoRepoAddress + ":" + std::to_string(m_Options.inforepoPort)};
        return arguments;
    }
    if (m_Options.inforepoPort > 0)
    {
        arguments.push_back("-DCPSInfoRepo");
        arguments.push_back("localhost:" + std::to_string(m_Options.inforepoPort));
    }
    return arguments;
}

void pf_Conductor::applyProfile(const std::string& profile, pf_DeployPlanner::Context& context) const
{
    context.runRoot = m_Options.runRoot;
    {
        // pf_Launch beside this conductor's own binary: a `launch` host's
        // launcher unless its profile names one.
        char buffer[4096] = {0};
        const ssize_t got = ::readlink("/proc/self/exe", buffer, sizeof(buffer) - 1U);
        if (got > 0)
        {
            context.launcherDefault =
                (std::filesystem::path(std::string(buffer, static_cast<std::size_t>(got)))
                     .parent_path() /
                 "pf_Launch")
                    .string();
        }
    }
    if (profile.empty() || profile == "local")
    {
        context.deployProfile = pf_DeployProfiles::localProfile();
        return;
    }
    const char* home = std::getenv("HOME");
    const std::string path = pf_DeployProfiles::pathFor(profile, home == nullptr ? "" : home);
    pf_DeployProfile read;
    std::string error;
    if (!pf_DeployProfiles::read(path, read, error))
    {
        context.profileError = error;
        return;
    }
    context.deployProfile = read;
}

std::size_t pf_Conductor::rewritePlacementsForDeployment(const std::string& documentPath, const std::string& app,
                                                        std::int64_t rev, std::string& writeError)
{
    //-----------------------------------------------------------------------
    // A DEPLOYMENT IS THE PLACEMENT RESOLUTION.
    //
    // pf_Submit_Flow resolves placements against the REGISTRY and has no
    // concept of starting anything.  The supervisor starts and owns
    // processes, so a document that still said "spawn" at submit time would reach
    // the submission path and fail with exit_PlacementUnresolved against
    // processes that are up, registered and answering: an exit code that is
    // right about the code path and completely wrong about the world.
    //
    // So the run submits the RESOLVED form. Spawned and attached members
    // keep the service ids captured when the deployment started; a discovered
    // binding keeps the query the author wrote. The submission path is the one every document
    // takes, and the document that
    // ran is left on disk in the run directory, so what is submitted can be
    // read afterwards rather than inferred.
    //
    // Only the run's copy inside the run directory is rewritten -- the export
    // of a revision, or the copy of a submitted file.  The stored revision is
    // immutable and the author's file is untouched; a deployment rewriting the
    // catalog would be a deployment editing history.
    //
    // ONLY A SUBMISSION OF THE DEPLOYMENT'S OWN DEFINITION, WHILE IT STANDS:
    // a revision of the catalog when it is the application and revision
    // deployed; a submitted file when its parsed problem id, revision and
    // content hash match the deployed definition. Every other definition
    // keeps its own placements.
    //-----------------------------------------------------------------------
    writeError.clear();
    if (!m_Supervisor.deployed() || m_Supervisor.drained()) return 0U;
    if (!app.empty() && (app != m_DeployedApp || rev != m_DeployedRev)) return 0U;

    pf_JsonValue document;
    if (!pf_Json::readFile(documentPath, document) || !document.isObject()) return 0U;
    if (app.empty())
    {
        pf_ProblemDefinition pf_SubmittedDefinition;
        pf_ProblemInput_Report pf_SubmittedReport;
        pf_ProblemInput_Options pf_SubmittedOptions;
        pf_SubmittedOptions.resolveExternalResources = false;
        pf_ProblemInput::parseProblemValue(
            document, pf_SubmittedDefinition, pf_SubmittedReport, pf_SubmittedOptions);
        if (pf_SubmittedDefinition.rootNodeId.empty() ||
            pf_SubmittedDefinition.problemId != m_DeployedProblemId ||
            pf_SubmittedDefinition.revision != pf_DeployedDefinitionRevision ||
            pf_SubmittedDefinition.contentHash.empty() || pf_DeployedDefinitionHash.empty() ||
            pf_SubmittedDefinition.contentHash != pf_DeployedDefinitionHash) return 0U;
    }

    pf_JsonValue* topology = document.find("topology");
    if (topology == nullptr || !topology->isObject()) return 0U;
    pf_JsonValue* nodes = topology->find("nodes");
    if (nodes == nullptr || !nodes->isObject()) return 0U;

    // A BINDING'S ACTIONS TOGETHER: one placement per binding, from every
    // action that resolved it (pf_DeployPlacementFor); a discovered binding
    // keeps the query the author wrote.
    std::vector<std::string> bindings;
    std::map<std::string, std::vector<const pf_DeployAction*> > actionsOf;
    for (const pf_DeployAction& action : m_Supervisor.resolvedActions())
    {
        if (action.binding.empty()) continue;             // infrastructure
        if (actionsOf.count(action.binding) == 0U) bindings.push_back(action.binding);
        actionsOf[action.binding].push_back(&action);
    }

    std::size_t rewritten = 0U;
    for (const std::string& bindingName : bindings)
    {
        const std::size_t slash = bindingName.find('/');
        if (slash == std::string::npos) continue;
        const std::string nodeId = bindingName.substr(0, slash);
        const std::string role = bindingName.substr(slash + 1U);

        pf_JsonValue* node = nodes->find(nodeId.c_str());
        if (node == nullptr || !node->isObject()) continue;
        pf_JsonValue* services = node->find("services");
        if (services == nullptr || !services->isObject()) continue;
        pf_JsonValue* binding = services->find(role.c_str());
        if (binding == nullptr || !binding->isObject()) continue;

        const pf_JsonValue* pf_AuthoredPlacement = binding->find("placement");
        if (pf_AuthoredPlacement == nullptr) continue;
        pf_JsonValue placement = *pf_AuthoredPlacement;
        if (!pf_DeployPlacementFor(actionsOf[bindingName], placement)) continue;
        binding->asObject()["placement"] = placement;
        ++rewritten;
    }

    if (rewritten > 0U && !pf_Json::writeFile(documentPath, document))
    {
        writeError = "the deployment's placements could not be written into " + documentPath;
    }
    return rewritten;
}

pf_Conductor::Outcome pf_Conductor::verbDeployPlan(const pf_JsonValue& args)
{
    Outcome outcome;

    const std::string reference = readString(args, "ref");
    if (reference.empty())
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorBadRequest;
        outcome.message = "deploy.plan needs args.ref";
        return outcome;
    }

    std::string app;
    std::int64_t rev = 0;
    pf_ProblemDefinition definition;
    if (!loadDefinition(reference, app, rev, definition, outcome)) return outcome;

    pf_DeployPlanner::Context context = planContext(app, rev);
    const std::string profile = readString(args, "profile");
    if (!profile.empty()) context.profile = profile;
    applyProfile(context.profile, context);

    const pf_DeployPlan plan = pf_DeployPlanner::resolve(definition, context);
    outcome.data = pf_DeployPlanner::toJson(plan);

    // A PLAN THAT CANNOT BE RESOLVED IS AN ERROR WITH THE PLAN ATTACHED, not a
    // successful answer carrying an errors array a caller might not read.
    if (!plan.ok())
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorInvalidDocument;
        outcome.message = plan.errors.front();
        outcome.detail = outcome.data;
    }
    return outcome;
}

pf_Conductor::Outcome pf_Conductor::verbDeployStart(const pf_JsonValue& args)
{
    Outcome outcome;

    if (m_Supervisor.deployed())
    {
        // ONE deployment per conductor life
        // (deployment_supervisor.md s9): after `deploy stop` the refusal names
        // the STOPPED deployment and says what to do, in the same family
        // (unavailable); a live one is refused as well.
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorUnavailable;
        outcome.message = m_Supervisor.drained()
            ? "this conductor's deployment '" + m_Supervisor.deployId() +
                  "' is stopped; a conductor serves one deployment in its life: stop this conductor and start another"
            : "this conductor already has deployment '" + m_Supervisor.deployId() +
                  "'; stop it before starting another";
        return outcome;
    }

    const std::string reference = readString(args, "ref");
    if (reference.empty())
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorBadRequest;
        outcome.message = "deploy.start needs args.ref";
        return outcome;
    }

    std::string app;
    std::int64_t rev = 0;
    pf_ProblemDefinition definition;
    if (!loadDefinition(reference, app, rev, definition, outcome)) return outcome;

    pf_DeployPlanner::Context context = planContext(app, rev);
    const std::string profile = readString(args, "profile");
    if (!profile.empty()) context.profile = profile;
    applyProfile(context.profile, context);

    pf_DeployPlan plan = pf_DeployPlanner::resolve(definition, context);
    if (!plan.ok())
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorInvalidDocument;
        outcome.message = plan.errors.front();
        outcome.detail = pf_DeployPlanner::toJson(plan);
        return outcome;
    }

    ++m_DeploySequence;
    const std::string deployId =
        pf_DeployPlanner::deploymentId(app, rev, static_cast<long long>(::getpid()), m_DeploySequence, m_LifeToken);
    // The remote run directories carry the id from here on.
    pf_DeployPlanner::bindDeployId(plan, deployId);

    {
        pf_JsonValue::Object event;
        event.emplace("phase", pf_JsonValue(std::string("deploying")));
        event.emplace("deployId", pf_JsonValue(deployId));
        event.emplace("plan", pf_DeployPlanner::toJson(plan));
        outcome.events.emplace_back(pf_JsonValue(std::move(event)));
    }

    std::string error;
    const bool started = m_Supervisor.start(plan, deployId, error);

    // The plan is active only while the supervisor
    // holds a deployment.  A start it refused before spawning anything (the
    // build-stamp check) left none, so no plan is active either and the run
    // children keep their local addressing; a start that failed after
    // spawning keeps its plan for the status and the stop.
    m_HasActivePlan = m_Supervisor.deployed();
    if (m_HasActivePlan) m_ActivePlan = plan;
    if (m_HasActivePlan)
    {
        m_DeployedApp = app;
        m_DeployedRev = rev;
        m_DeployedProblemId = definition.problemId;
        pf_DeployedDefinitionRevision = definition.revision;
        pf_DeployedDefinitionHash = definition.contentHash;
    }

    pf_JsonValue data = m_Supervisor.statusJson();
    data.asObject().emplace("app", pf_JsonValue(app));
    data.asObject().emplace("rev", pf_JsonValue(rev));
    data.asObject().emplace("plan", pf_DeployPlanner::toJson(plan));
    outcome.data = data;

    if (!started)
    {
        // THE DEADLINE NAMES ITS SERVICE, and whatever DID start stays in the
        // table so `deploy status` can show it and `deploy stop` can drain it.
        // A failed start that forgot its children would be the orphan case.
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorRunFailed;
        outcome.message = error;
        outcome.detail = data;
    }
    return outcome;
}

pf_Conductor::Outcome pf_Conductor::verbDeployStatus(const pf_JsonValue&)
{
    Outcome outcome;
    // Reap, and the channels' recovery loop (tick() includes reap()).
    m_Supervisor.tick();

    pf_JsonValue data = m_Supervisor.statusJson();
    if (m_HasActivePlan)
    {
        data.asObject().emplace("plan", pf_DeployPlanner::toJson(m_ActivePlan));
    }
    if (m_StaleSweep.isObject())
    {
        data.asObject().emplace("staleSweepAtStartup", m_StaleSweep);
    }
    outcome.data = data;
    return outcome;
}

pf_Conductor::Outcome pf_Conductor::verbDeployStop(const pf_JsonValue&)
{
    Outcome outcome;

    if (!m_Supervisor.deployed())
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorNotFound;
        outcome.message = "this conductor has no deployment to stop";
        return outcome;
    }

    pf_JsonValue report;
    m_Supervisor.drain(report);
    outcome.data = report;
    return outcome;
}

pf_Conductor::Outcome pf_Conductor::verbDeployRestart(const pf_JsonValue& args)
{
    // `pf deploy restart <instance>`
    // -- the operator's restart of ONE owned row of the live deployment; never
    // automatic. The supervisor refuses by name (an unknown instance, a row it
    // does not own, the InfoRepo, a lost or re-attaching channel), and the
    // reply says which and what to do.
    Outcome outcome;
    const std::string instance = readString(args, "instance");
    if (instance.empty())
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorBadRequest;
        outcome.message = "deploy.restart needs args.instance";
        return outcome;
    }
    if (!m_Supervisor.deployed())
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorNotFound;
        outcome.message = "this conductor has no deployment to restart an instance of";
        return outcome;
    }
    pf_JsonValue report;
    std::string refusal;
    std::string error;
    const bool restarted = m_Supervisor.restart(instance, report, refusal, error);
    pf_JsonValue data = m_Supervisor.statusJson();
    if (report.isObject()) data.asObject().emplace("restarted", report);
    outcome.data = data;
    if (!restarted)
    {
        outcome.ok = false;
        outcome.code = refusal == "not_found" ? pf_ControlApi::kErrorNotFound
                     : refusal.empty() ? pf_ControlApi::kErrorRunFailed : pf_ControlApi::kErrorUnavailable;
        outcome.message = error;
        outcome.detail = data;
    }
    return outcome;
}

//---------------------------------------------------------------------------
// THE RESULTS PLANE
//
// INGESTION IS EXEC-BASED AND DOCUMENT-GRANULAR, and both halves of that are
// measurements rather than preferences.  The supervisor's probe established that the
// conductor cannot hold a DDS participant usefully (PF_SERVICE_STATUS is silent
// on healthy paths, and TheServiceParticipant pins the first InfoRepo endpoint
// for process life), so there is no wire to read.  What there IS, always, is
// the run's own results document -- the --out artifact pf_App writes -- and
// every envelope the campaign produced that reached the application is in it.
//
// So the granularity this achieves is exactly the document's: one row per
// envelope the document carries, ingested once, with the root's "overall"
// labelled root_final and every non-root scope labelled intermediate_local.
// Interim envelopes appear when the app wrote them (the request_results command
// appends to nodeResults[]); envelopes that never reached the application are
// not invented.
//---------------------------------------------------------------------------

namespace
{

/**
 * One envelope pulled out of a results document, before it becomes a row.
 *
 * 'scope' is the envelope's own spelling ("overall", "node:<id>",
 * "subproblem:<id>[/...]"); 'nodePath' is the running-tree path.  They are
 * carried SEPARATELY and never collapsed, for the reason pf_Results_Types.h
 * spells out at length: they answer different questions, and a reader that has
 * to trust they agree has no way to notice the day they stop.
 */
struct IngestedEnvelope
{
    std::string scope;
    std::string nodePath;
    bool isRoot = false;
    bool isFinal = false;
    std::string payload;
};

/**
 * ONE ENVELOPE'S CANONICAL BYTES.  The payload stored is pf_Json's own
 * deterministic serialization of the envelope object as the document carried
 * it, NOT a restatement built from a parsed pf_ResultsEnvelope.  Re-serializing
 * through the struct would silently drop any field this build does not model,
 * and the replay-equality oracle would then be comparing this build against
 * itself rather than against the document.
 */
std::string canonicalPayload(const pf_JsonValue& envelope)
{
    return envelope.dump(-1);
}

/** "a,b , c" -> {"a","b","c"}.  Empty fields are dropped, never named. */
std::vector<std::string> splitFields(const std::string& text)
{
    std::vector<std::string> fields;
    std::string current;
    for (const char ch : text)
    {
        if (ch == ',')
        {
            if (!current.empty()) fields.push_back(current);
            current.clear();
            continue;
        }
        if (ch == ' ' || ch == '\t') continue;
        current.push_back(ch);
    }
    if (!current.empty()) fields.push_back(current);
    return fields;
}

/**
 * Read a results document into envelopes, in a DETERMINISTIC order: the root's
 * final envelope first, then the named node scopes in document order, then the
 * subproblem envelopes in document order.
 *
 * Order matters because it is the seq, and seq is part of the dedupe key.  A
 * document re-ingested must produce the same sequence or idempotence would be
 * an accident.
 */
bool readResultsDocument(
    const std::string& path,
    std::string& correlationId,
    std::vector<IngestedEnvelope>& envelopes,
    std::string& diagnostic)
{
    pf_JsonValue document;
    if (!pf_Json::readFile(path, document) || !document.isObject())
    {
        diagnostic = "no readable results document at " + path;
        return false;
    }

    if (const pf_JsonValue* cid = document.find("correlationId"))
    {
        cid->tryGetString(correlationId);
    }

    if (const pf_JsonValue* overall = document.find("overall"))
    {
        if (overall->isObject())
        {
            IngestedEnvelope entry;
            entry.scope = PF_RESULTS_SCOPE_OVERALL;
            entry.nodePath = PF_RESULTS_SCOPE_OVERALL;
            entry.isRoot = true;
            entry.isFinal = true;

            // The document's own "final" flag governs, and the envelope's
            // scope is read rather than assumed: a document whose overall
            // envelope carried a different scope would be a fact worth
            // recording, not one worth overwriting.
            if (const pf_JsonValue* scope = overall->find("scope"))
            {
                std::string text;
                if (scope->tryGetString(text) && !text.empty()) entry.scope = text;
            }
            if (const pf_JsonValue* final = document.find("final"))
            {
                bool flag = true;
                if (final->tryGetBoolean(flag)) entry.isFinal = flag;
            }
            entry.payload = canonicalPayload(*overall);
            envelopes.push_back(entry);
        }
    }

    if (const pf_JsonValue* nodes = document.find("nodeResults"))
    {
        if (nodes->isArray())
        {
            for (const pf_JsonValue& node : nodes->asArray())
            {
                if (!node.isObject()) continue;
                const pf_JsonValue* envelope = node.find("envelope");
                if (!envelope || !envelope->isObject()) continue;

                IngestedEnvelope entry;
                entry.isRoot = false;
                entry.isFinal = true;
                if (const pf_JsonValue* scope = node.find("scope")) scope->tryGetString(entry.scope);
                if (const pf_JsonValue* nodePath = node.find("nodePath"))
                {
                    nodePath->tryGetString(entry.nodePath);
                }
                if (entry.nodePath.empty()) entry.nodePath = pf_NodeIdFromScopePath(entry.scope);
                if (const pf_JsonValue* isFinal = envelope->find("isFinal"))
                {
                    bool flag = true;
                    if (isFinal->tryGetBoolean(flag)) entry.isFinal = flag;
                }
                entry.payload = canonicalPayload(*envelope);
                envelopes.push_back(entry);
            }
        }
    }

    if (const pf_JsonValue* subproblems = document.find("subproblems"))
    {
        if (subproblems->isArray())
        {
            for (const pf_JsonValue& envelope : subproblems->asArray())
            {
                if (!envelope.isObject()) continue;
                IngestedEnvelope entry;
                entry.isRoot = false;
                entry.isFinal = false;
                if (const pf_JsonValue* scope = envelope.find("scope")) scope->tryGetString(entry.scope);
                entry.nodePath = entry.scope;
                if (const pf_JsonValue* isFinal = envelope.find("isFinal"))
                {
                    bool flag = false;
                    if (isFinal->tryGetBoolean(flag)) entry.isFinal = flag;
                }
                entry.payload = canonicalPayload(envelope);
                envelopes.push_back(entry);
            }
        }
    }

    return true;
}

double monotonicSeconds()
{
    struct timespec now = {0, 0};
    clock_gettime(CLOCK_MONOTONIC, &now);
    return static_cast<double>(now.tv_sec) + (static_cast<double>(now.tv_nsec) / 1e9);
}

void sleepSeconds(double seconds)
{
    if (!(seconds > 0.0)) return;
    struct timespec request;
    request.tv_sec = static_cast<time_t>(seconds);
    request.tv_nsec = static_cast<long>((seconds - static_cast<double>(request.tv_sec)) * 1e9);
    nanosleep(&request, nullptr);
}

pf_JsonValue resultEventValue(const pf_CatalogResultEvent& event)
{
    pf_JsonValue::Object object;
    object.emplace("runId", pf_JsonValue(event.runId));
    object.emplace("app", pf_JsonValue(event.app));
    object.emplace("rev", pf_JsonValue(static_cast<std::int64_t>(event.rev)));
    object.emplace("seq", pf_JsonValue(static_cast<std::int64_t>(event.seq)));
    object.emplace("correlationId", pf_JsonValue(event.correlationId));
    object.emplace("nodePath", pf_JsonValue(event.nodePath));
    object.emplace("scope", pf_JsonValue(event.scope));
    object.emplace("label", pf_JsonValue(event.label));
    object.emplace("isFinal", pf_JsonValue(event.isFinal));
    object.emplace("isRoot", pf_JsonValue(event.isRoot));
    object.emplace("receivedUtc", pf_JsonValue(event.receivedUtc));

    // THE PAYLOAD IS RE-PARSED, NOT QUOTED.  An exported line has to be the
    // envelope, not a string containing the envelope: replay equality compares
    // an exported envelope against the document's, and a JSON string holding
    // JSON would never compare equal to a JSON object however correct it is.
    pf_JsonValue payload;
    if (pf_Json::parse(event.payload, payload))
    {
        object.emplace("envelope", payload);
    }
    else
    {
        object.emplace("envelopeRaw", pf_JsonValue(event.payload));
    }
    return pf_JsonValue(std::move(object));
}

pf_JsonValue runRowValue(const pf_CatalogRunRecord& record)
{
    pf_JsonValue::Object object;
    object.emplace("runId", pf_JsonValue(record.runId));
    object.emplace("app", pf_JsonValue(record.app));
    object.emplace("rev", pf_JsonValue(static_cast<std::int64_t>(record.rev)));
    object.emplace("correlationId", pf_JsonValue(record.correlationId));
    object.emplace("status", pf_JsonValue(record.status));
    object.emplace("startedUtc", pf_JsonValue(record.startedUtc));
    object.emplace("endedUtc", pf_JsonValue(record.endedUtc));
    object.emplace("exitCode", pf_JsonValue(static_cast<std::int64_t>(record.exitCode)));
    object.emplace("contentHash", pf_JsonValue(record.contentHash));
    object.emplace("resolvedDocSha256", pf_JsonValue(record.resolvedDocSha256));
    if (!record.campaignId.empty())
    {
        object.emplace("campaignId", pf_JsonValue(record.campaignId));
        object.emplace("runIndex", pf_JsonValue(static_cast<std::int64_t>(record.runIndex)));
    }
    if (!record.warmStart.empty()) object.emplace("warmStart", pf_JsonValue(record.warmStart));
    if (record.hasObjective) object.emplace("objective", pf_JsonValue(record.objective));
    return pf_JsonValue(std::move(object));
}

} // namespace

std::int64_t pf_Conductor::ingestRunResults(
    pf_ConductorRun& run,
    std::vector<std::string>& diagnostics)
{
    if (!m_CatalogOpen) return 0;

    std::string correlationId = run.correlationId;
    std::vector<IngestedEnvelope> envelopes;
    std::string diagnostic;
    if (!readResultsDocument(run.resultsPath, correlationId, envelopes, diagnostic))
    {
        if (!diagnostic.empty()) diagnostics.push_back(diagnostic);
        return 0;
    }
    if (run.correlationId.empty()) run.correlationId = correlationId;

    const std::string received = nowUtc();
    std::int64_t inserted = 0;
    std::int64_t seq = 0;

    for (const IngestedEnvelope& envelope : envelopes)
    {
        pf_CatalogResultEvent event;
        event.runId = run.runId;
        event.app = run.app;
        event.rev = run.rev;
        event.seq = seq++;
        event.correlationId = correlationId;
        event.nodePath = envelope.nodePath;
        event.scope = envelope.scope;
        event.isFinal = envelope.isFinal;
        event.isRoot = envelope.isRoot;
        event.payload = envelope.payload;
        event.receivedUtc = received;

        // THE LABEL, AND THE WHOLE OF WHY IT EXISTS.  Only the ROOT's final
        // envelope is the campaign's answer.  Every other scope is a master
        // reporting on its own subtree -- an intermediate, local result -- and
        // capability_expansion_close.md's per-master language is explicit that
        // a mid speaks as the master of its subtree and not for the problem.
        event.label = (envelope.isRoot && envelope.isFinal) ? "root_final" : "intermediate_local";

        bool wasInserted = false;
        std::string error;
        if (!m_Catalog.appendResultEvent(event, wasInserted, error))
        {
            diagnostics.push_back("could not persist envelope " + std::to_string(event.seq) +
                                  " of " + run.runId + ": " + error);
            continue;
        }
        if (wasInserted) ++inserted;
    }
    return inserted;
}

void pf_Conductor::persistRun(const pf_ConductorRun& run)
{
    if (!m_CatalogOpen) return;

    pf_CatalogRunRecord record;
    record.runId = run.runId;
    record.app = run.app;
    record.rev = run.rev;
    record.campaignId = run.campaignId;
    record.runIndex = run.runIndex;
    record.correlationId = run.correlationId;
    record.contentHash = run.contentHash;
    record.resolvedDocSha256 = run.resolvedDocSha256;
    record.startedUtc = run.startedUtc;
    record.endedUtc = run.finishedUtc;
    record.status = run.status;
    record.hasObjective = run.hasObjective;
    record.objective = run.objective;
    record.exitCode = run.exitCode;
    record.warmStart = run.warmStart;
    record.documentPath = run.documentPath;

    // A FAILED WRITE IS SWALLOWED, DELIBERATELY.  Losing the record of a run
    // must not fail the run that produced it -- the same judgement
    // pf_ResultsPublisher records for a failed results write.  The run's own
    // reply still carries everything the row would have held.
    std::string error;
    m_Catalog.recordRun(record, error);
}

std::vector<pf_LogSource> pf_Conductor::logSources() const
{
    std::vector<pf_LogSource> sources;
    for (const pf_SupervisedProcess& process : m_Supervisor.processes())
    {
        if (process.logPath.empty()) continue;
        pf_LogSource source;
        source.service = process.instance;
        source.pid = static_cast<long>(process.pid);
        source.path = process.logPath;
        sources.push_back(source);
    }
    return sources;
}

pf_Conductor::Outcome pf_Conductor::verbCampaignStart(const pf_JsonValue& args)
{
    Outcome outcome;
    if (!ensureRuntime(outcome)) return outcome;
    if (!ensureCatalog(outcome)) return outcome;

    const std::string reference = readString(args, "ref");
    if (reference.empty())
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorBadRequest;
        outcome.message = "campaign.start needs args.ref";
        return outcome;
    }

    std::string app;
    std::int64_t rev = 0;
    if (!resolveReference(reference, app, rev, outcome)) return outcome;

    // THE runSpec IS THE DOCUMENT'S, not the caller's.  A campaign that took
    // its cadence from a flag would let an operator run a document at a
    // schedule its author never wrote, and the stored revision is the thing
    // under version control.
    pf_ProblemDefinition definition;
    if (!loadDefinition(reference, app, rev, definition, outcome)) return outcome;

    ++m_CampaignSequence;
    pf_ConductorCampaign campaign;
    campaign.campaignId =
        app + "-c" + std::to_string(::getpid()) + "." + std::to_string(m_CampaignSequence);
    campaign.app = app;
    campaign.rev = rev;
    campaign.startedUtc = nowUtc();

    pf_Conductor_RunScheduler scheduler;
    const double origin = monotonicSeconds();
    scheduler.configure(definition.runSpec, origin);

    campaign.mode = scheduler.spec().mode;
    campaign.overlap = scheduler.spec().overlap;
    campaign.warmStartPolicy = scheduler.spec().warmStart.policy;

    {
        pf_JsonValue::Object event;
        event.emplace("phase", pf_JsonValue(std::string("campaign_started")));
        event.emplace("campaignId", pf_JsonValue(campaign.campaignId));
        event.emplace("app", pf_JsonValue(app));
        event.emplace("rev", pf_JsonValue(rev));
        event.emplace("mode", pf_JsonValue(campaign.mode));
        event.emplace("overlap", pf_JsonValue(campaign.overlap));
        event.emplace("warmStartPolicy", pf_JsonValue(campaign.warmStartPolicy));
        outcome.events.emplace_back(pf_JsonValue(std::move(event)));
    }

    // A LANE-VISIBLE CEILING ON WAITING, and it is not a schedule.  The whole
    // campaign is bounded by the caller's own budget so that a continuous mode
    // with no maxRuns cannot hold the daemon's single serving connection for
    // ever; when it bites, the stop reason SAYS it is the budget rather than
    // the runSpec.
    const long long budgetSeconds = readInteger(args, "budgetSeconds", 900);
    // Each tick's run.submit carries `wait`
    // only when one is given (the argument, or the conductor's --wait SEC);
    // otherwise each run takes its definition's window.
    std::int64_t waitArgument = 0;
    const pf_JsonValue* const waitValue = args.find("wait");
    const bool waitArgumentGiven = waitValue != nullptr && waitValue->tryGetInt64(waitArgument);
    const bool waitGiven = waitArgumentGiven || m_Options.defaultWaitSeconds > 0;
    const long long waitSeconds = waitArgumentGiven ? static_cast<long long>(waitArgument)
                                                    : static_cast<long long>(m_Options.defaultWaitSeconds);
    const bool failFast = readBoolean(args, "failFast", false);

    // THE INJECTED FAILURE, for the lane that must observe consecutiveFailures
    // accounting without breaking a constellation.  A tick named here is
    // submitted against a reference that does not resolve, so the run FAILS for
    // a real reason on the real path rather than through a test hook that
    // short-circuits it.
    const long long failTick = readInteger(args, "failTick", -1);

    std::vector<pf_JsonValue> collectedRuns;

    // THE CONDUCTOR KEEPS SUPERVISING, AND STAYS STOPPABLE, while its serving
    // thread runs the campaign: the supervisor ticks between the waits' slices
    // and the run's child polls, and a stop ends the campaign with that reason.
    struct CampaignTickScope
    {
        std::function<void()>& slot;
        CampaignTickScope(std::function<void()>& s, std::function<void()> tick) : slot(s) { slot = std::move(tick); }
        ~CampaignTickScope() { slot = std::function<void()>(); }
    } tickScope(m_CampaignTick, [this]() { m_Supervisor.tick(); });
    const auto stopRequested = [this]() { return m_Stop.load(std::memory_order_relaxed) || g_SignalStop != 0; };

    while (true)
    {
        if (stopRequested())
        {
            scheduler.stop("conductor_stopping: the conductor was asked to stop");
        }
        const double now = monotonicSeconds();
        if (now - origin > static_cast<double>(budgetSeconds))
        {
            scheduler.stop("budget_exhausted: the campaign's " +
                           std::to_string(budgetSeconds) + "s budget was reached");
        }

        const pf_RunSchedulerDecision decision = scheduler.decide(now);

        if (decision.action == pf_RunTickAction::Stop)
        {
            campaign.stopReason = decision.reason;
            break;
        }
        if (decision.action == pf_RunTickAction::Wait)
        {
            // the wait in quarter-second slices, the supervisor ticking between
            for (double left = decision.waitSeconds; left > 0.0 && !stopRequested(); left -= 0.25)
            {
                sleepSeconds(left < 0.25 ? left : 0.25);
                m_Supervisor.tick();
            }
            continue;
        }
        if (decision.action == pf_RunTickAction::Skip)
        {
            scheduler.applySkip(decision);
            pf_JsonValue::Object event;
            event.emplace("phase", pf_JsonValue(std::string("tick_skipped")));
            event.emplace("campaignId", pf_JsonValue(campaign.campaignId));
            event.emplace("tick", pf_JsonValue(static_cast<std::int64_t>(decision.tickIndex)));
            event.emplace("reason", pf_JsonValue(decision.reason));
            outcome.events.emplace_back(pf_JsonValue(std::move(event)));
            continue;
        }

        const std::uint32_t runIndex = scheduler.counters().started;
        const std::string warmStart = scheduler.warmStartFor(runIndex, false);

        {
            pf_JsonValue::Object event;
            event.emplace("phase", pf_JsonValue(std::string("run_starting")));
            event.emplace("campaignId", pf_JsonValue(campaign.campaignId));
            event.emplace("runIndex", pf_JsonValue(static_cast<std::int64_t>(runIndex)));
            event.emplace("tick", pf_JsonValue(static_cast<std::int64_t>(decision.tickIndex)));
            event.emplace("warmStart", pf_JsonValue(warmStart));
            event.emplace("queueDepth", pf_JsonValue(static_cast<std::int64_t>(decision.queueDepth)));
            event.emplace("reason", pf_JsonValue(decision.reason));
            outcome.events.emplace_back(pf_JsonValue(std::move(event)));
        }

        // ONE CODE PATH.  A campaign's run is run.submit's run, driven with the
        // campaign's three extra fields; a second submission path would be a
        // second place for the provenance, the ingestion and the exec discipline
        // to drift.
        pf_JsonValue::Object submitArgs;
        const bool injectFailure =
            (failTick >= 0) && (static_cast<long long>(runIndex) == failTick);
        submitArgs.emplace(
            "ref",
            pf_JsonValue(injectFailure ? std::string("pf-w4-injected-failure-no-such-app")
                                       : (app + "@" + std::to_string(rev))));
        if (waitGiven) submitArgs.emplace("wait", pf_JsonValue(static_cast<std::int64_t>(waitSeconds)));
        submitArgs.emplace("campaignId", pf_JsonValue(campaign.campaignId));
        submitArgs.emplace("runIndex", pf_JsonValue(static_cast<std::int64_t>(runIndex)));
        submitArgs.emplace("warmStart", pf_JsonValue(warmStart));

        scheduler.onRunStarted(now);
        ++campaign.runsStarted;

        const Outcome runOutcome = verbRunSubmit(pf_JsonValue(std::move(submitArgs)));
        const double finished = monotonicSeconds();
        scheduler.onRunFinished(finished, runOutcome.ok);

        if (runOutcome.ok) ++campaign.runsSucceeded; else ++campaign.runsFailed;

        pf_JsonValue runData = runOutcome.ok ? runOutcome.data : runOutcome.detail;
        if (runData.isObject())
        {
            std::string runId;
            if (const pf_JsonValue* id = runData.find("runId")) id->tryGetString(runId);
            if (!runId.empty()) campaign.runIds.push_back(runId);
            collectedRuns.push_back(runData);
        }

        {
            pf_JsonValue::Object event;
            event.emplace("phase", pf_JsonValue(std::string("run_finished")));
            event.emplace("campaignId", pf_JsonValue(campaign.campaignId));
            event.emplace("runIndex", pf_JsonValue(static_cast<std::int64_t>(runIndex)));
            event.emplace("ok", pf_JsonValue(runOutcome.ok));
            if (!runOutcome.ok) event.emplace("error", pf_JsonValue(runOutcome.message));
            event.emplace(
                "consecutiveFailures",
                pf_JsonValue(static_cast<std::int64_t>(scheduler.counters().consecutiveFailures)));
            outcome.events.emplace_back(pf_JsonValue(std::move(event)));
        }

        if (failFast && !runOutcome.ok)
        {
            scheduler.stop("fail_fast: the caller asked for the campaign to end on the first failure");
        }
    }

    campaign.finishedUtc = nowUtc();
    campaign.ticksSkipped = scheduler.counters().skipped;
    campaign.consecutiveFailures = scheduler.counters().consecutiveFailures;
    m_Campaigns.push_back(campaign);

    pf_JsonValue::Object data;
    data.emplace("campaignId", pf_JsonValue(campaign.campaignId));
    data.emplace("app", pf_JsonValue(campaign.app));
    data.emplace("rev", pf_JsonValue(campaign.rev));
    data.emplace("mode", pf_JsonValue(campaign.mode));
    data.emplace("overlap", pf_JsonValue(campaign.overlap));
    data.emplace("warmStartPolicy", pf_JsonValue(campaign.warmStartPolicy));
    data.emplace("startedUtc", pf_JsonValue(campaign.startedUtc));
    data.emplace("finishedUtc", pf_JsonValue(campaign.finishedUtc));
    data.emplace("stopReason", pf_JsonValue(campaign.stopReason));
    data.emplace("runsStarted", pf_JsonValue(static_cast<std::int64_t>(campaign.runsStarted)));
    data.emplace("runsSucceeded", pf_JsonValue(static_cast<std::int64_t>(campaign.runsSucceeded)));
    data.emplace("runsFailed", pf_JsonValue(static_cast<std::int64_t>(campaign.runsFailed)));
    data.emplace("ticksSkipped", pf_JsonValue(static_cast<std::int64_t>(campaign.ticksSkipped)));
    data.emplace(
        "consecutiveFailures",
        pf_JsonValue(static_cast<std::int64_t>(campaign.consecutiveFailures)));
    {
        pf_JsonValue::Array runs;
        for (const pf_JsonValue& run : collectedRuns) runs.emplace_back(run);
        data.emplace("runs", pf_JsonValue(std::move(runs)));
    }
    outcome.data = pf_JsonValue(std::move(data));

    // A CAMPAIGN THAT RAN AND FAILED IS NOT A FAILED CALL.  The verb reports
    // what happened; the runs carry their own outcomes, and a campaign whose
    // stop condition fired did exactly what its document asked for.
    return outcome;
}

pf_Conductor::Outcome pf_Conductor::verbCampaignStatus(const pf_JsonValue& args)
{
    Outcome outcome;

    const std::string wanted = readString(args, "campaignId");

    pf_JsonValue::Array campaigns;
    for (const pf_ConductorCampaign& campaign : m_Campaigns)
    {
        if (!wanted.empty() && campaign.campaignId != wanted) continue;

        pf_JsonValue::Object object;
        object.emplace("campaignId", pf_JsonValue(campaign.campaignId));
        object.emplace("app", pf_JsonValue(campaign.app));
        object.emplace("rev", pf_JsonValue(campaign.rev));
        object.emplace("mode", pf_JsonValue(campaign.mode));
        object.emplace("overlap", pf_JsonValue(campaign.overlap));
        object.emplace("warmStartPolicy", pf_JsonValue(campaign.warmStartPolicy));
        object.emplace("startedUtc", pf_JsonValue(campaign.startedUtc));
        object.emplace("finishedUtc", pf_JsonValue(campaign.finishedUtc));
        object.emplace("stopReason", pf_JsonValue(campaign.stopReason));
        object.emplace("runsStarted", pf_JsonValue(static_cast<std::int64_t>(campaign.runsStarted)));
        object.emplace(
            "runsSucceeded", pf_JsonValue(static_cast<std::int64_t>(campaign.runsSucceeded)));
        object.emplace("runsFailed", pf_JsonValue(static_cast<std::int64_t>(campaign.runsFailed)));
        object.emplace(
            "ticksSkipped", pf_JsonValue(static_cast<std::int64_t>(campaign.ticksSkipped)));
        object.emplace("runIds", stringArray(campaign.runIds));

        // THE ROWS, not a second copy of the counters.  A campaign's durable
        // record is its runs; reading them back through the catalog is what
        // makes `campaign status` answer about what is persisted rather than
        // about what this process remembers.
        if (m_CatalogOpen)
        {
            std::vector<pf_CatalogRunRecord> records;
            std::string error;
            if (m_Catalog.runs(std::string(), std::string(), campaign.campaignId, records, error))
            {
                pf_JsonValue::Array rows;
                for (const pf_CatalogRunRecord& record : records)
                {
                    rows.emplace_back(runRowValue(record));
                }
                object.emplace("runRows", pf_JsonValue(std::move(rows)));
            }
        }
        campaigns.emplace_back(pf_JsonValue(std::move(object)));
    }

    pf_JsonValue::Object data;
    data.emplace("campaigns", pf_JsonValue(std::move(campaigns)));
    data.emplace("campaignCount", pf_JsonValue(static_cast<std::int64_t>(m_Campaigns.size())));

    // SYNCHRONOUS BY DESIGN, AND SAID SO.  See the header: a campaign runs on
    // the connection that started it, so this verb necessarily answers about
    // campaigns that have already returned.
    data.emplace(
        "note",
        pf_JsonValue(std::string(
            "campaigns execute synchronously on the connection that started them, so this "
            "reports campaigns that have already returned; a campaign in flight is observed "
            "through campaign.start's own event stream")));
    outcome.data = pf_JsonValue(std::move(data));
    return outcome;
}

bool pf_Conductor::resultsSubjectExists(const std::string& app, const std::string& runId, Outcome& outcome)
{
    std::string error;
    if (!runId.empty())
    {
        bool known = false;
        for (const pf_ConductorRun& run : m_Runs) known = known || run.runId == runId;
        for (const WaitingReply& waiting : m_Waiting)
        {
            known = known || (waiting.verb == "run.submit" && waiting.run.runId == runId);
        }
        std::vector<pf_CatalogRunRecord> records;
        if (!known) known = m_Catalog.runs(std::string(), runId, std::string(), records, error) && !records.empty();
        if (!known)
        {
            outcome.ok = false;
            outcome.code = pf_ControlApi::kErrorNotFound;
            outcome.message = "no run named '" + runId + "'";
            return false;
        }
    }
    if (!app.empty())
    {
        std::vector<pf_CatalogRevisionRecord> revisions;
        bool known = m_Catalog.revisions(app, revisions, error) && !revisions.empty();
        std::vector<pf_CatalogRunRecord> records;
        if (!known) known = m_Catalog.runs(app, std::string(), std::string(), records, error) && !records.empty();
        for (const pf_ConductorRun& run : m_Runs) known = known || run.app == app;
        for (const WaitingReply& waiting : m_Waiting)
        {
            known = known || (waiting.verb == "run.submit" && waiting.run.app == app);
        }
        if (!known)
        {
            outcome.ok = false;
            outcome.code = pf_ControlApi::kErrorNotFound;
            outcome.message = "no application named '" + app + "'";
            return false;
        }
    }
    return true;
}

pf_Conductor::Outcome pf_Conductor::verbResultsQuery(const pf_JsonValue& args)
{
    Outcome outcome;
    if (!ensureCatalog(outcome)) return outcome;

    const std::string app = readString(args, "app");
    const std::string runId = readString(args, "runId");
    const bool rootOnly = readBoolean(args, "rootOnly", false);
    const bool finalOnly = readBoolean(args, "finalOnly", false);
    const std::string scope = readString(args, "scope");
    if (!resultsSubjectExists(app, runId, outcome)) return outcome;

    std::vector<pf_CatalogResultEvent> events;
    std::vector<std::int64_t> rowIds;
    std::string error;
    if (!m_Catalog.resultEvents(app, runId, 0, events, rowIds, error))
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorInternal;
        outcome.message = error;
        return outcome;
    }

    pf_JsonValue::Array rows;
    std::int64_t rootFinals = 0;
    std::int64_t intermediates = 0;
    for (const pf_CatalogResultEvent& event : events)
    {
        if (rootOnly && !event.isRoot) continue;
        if (finalOnly && !event.isFinal) continue;
        if (!scope.empty() && event.scope != scope) continue;
        if (event.label == "root_final") ++rootFinals; else ++intermediates;
        rows.emplace_back(resultEventValue(event));
    }

    std::vector<pf_CatalogRunRecord> records;
    std::string runsError;
    m_Catalog.runs(app, runId, std::string(), records, runsError);
    pf_JsonValue::Array runRows;
    for (const pf_CatalogRunRecord& record : records) runRows.emplace_back(runRowValue(record));

    pf_JsonValue::Object data;
    data.emplace("events", pf_JsonValue(std::move(rows)));
    data.emplace("runs", pf_JsonValue(std::move(runRows)));
    data.emplace("rootFinalCount", pf_JsonValue(rootFinals));
    data.emplace("intermediateLocalCount", pf_JsonValue(intermediates));
    outcome.data = pf_JsonValue(std::move(data));
    return outcome;
}

pf_Conductor::Outcome pf_Conductor::verbResultsFollow(const pf_JsonValue& args)
{
    Outcome outcome;
    if (!ensureCatalog(outcome)) return outcome;

    const std::string app = readString(args, "app");
    const std::string runId = readString(args, "runId");
    const long long sinceRow = readInteger(args, "sinceRowId", 0);
    if (!resultsSubjectExists(app, runId, outcome)) return outcome;

    // TAIL-FROM-DB, and that is the whole mechanism.  Rows appear when a run's
    // documents are ingested, and a follower streams them in rowid order --
    // ingestion order -- from a cursor it can resume at.  There is no wire tap
    // here and none is claimed: see the header.
    std::vector<pf_CatalogResultEvent> events;
    std::vector<std::int64_t> rowIds;
    std::string error;
    if (!m_Catalog.resultEvents(app, runId, sinceRow, events, rowIds, error))
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorInternal;
        outcome.message = error;
        return outcome;
    }

    std::int64_t lastRow = sinceRow;
    for (std::size_t index = 0U; index < events.size(); ++index)
    {
        pf_JsonValue value = resultEventValue(events[index]);
        value.asObject().emplace("rowId", pf_JsonValue(rowIds[index]));
        value.asObject().emplace("phase", pf_JsonValue(std::string("result_event")));
        outcome.events.emplace_back(value);
        lastRow = rowIds[index];
    }

    pf_JsonValue::Object data;
    data.emplace("streamed", pf_JsonValue(static_cast<std::int64_t>(events.size())));
    data.emplace("lastRowId", pf_JsonValue(lastRow));
    outcome.data = pf_JsonValue(std::move(data));
    return outcome;
}

pf_Conductor::Outcome pf_Conductor::verbLogsTail(const pf_JsonValue& args)
{
    Outcome outcome;

    const std::string wanted = readString(args, "services");
    const std::string levelText = readString(args, "level");
    const std::string terminal = readString(args, "terminal");
    const long long sinceOffset = readInteger(args, "since", 0);

    // THE DOCUMENT'S OWN observability BLOCK GOVERNS, when one is named.
    //
    // An operator who wrote logs.display 'fanin' and logs.persist false into a
    // definition has stated a policy, and a routing verb that ignored it would
    // make the block decoration.  Explicit arguments still win -- the CLI is
    // the more specific instrument -- but the DEFAULT comes from the stored
    // revision rather than from this function's opinion.
    std::string display = readString(args, "display");
    bool persist = readBoolean(args, "persist", true);
    std::string policySource = "default";

    const std::string reference = readString(args, "ref");
    if (!reference.empty())
    {
        if (!ensureCatalog(outcome)) return outcome;
        std::string app;
        std::int64_t rev = 0;
        pf_ProblemDefinition definition;
        if (!loadDefinition(reference, app, rev, definition, outcome)) return outcome;
        if (definition.observability.present)
        {
            if (args.find("display") == nullptr) display = definition.observability.logs.display;
            if (args.find("persist") == nullptr) persist = definition.observability.logs.persist;
            policySource = app + "@" + std::to_string(rev);
        }
        else
        {
            // AN ABSENT BLOCK IS THE DEFAULT POLICY, said out loud rather than
            // silently: display none, persist true.
            policySource = app + "@" + std::to_string(rev) + " (no observability block)";
        }
    }

    pf_LogLevel minimum = pf_LogLevel::Debug;
    if (!levelText.empty() && !pf_Conductor_LogRouter::parseLevel(levelText, minimum))
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorBadRequest;
        outcome.message =
            "level '" + levelText + "' is not one of debug, info, warning, error, fatal";
        return outcome;
    }

    std::vector<pf_LogSource> available = logSources();
    std::vector<pf_LogSource> selected;
    std::vector<std::string> missing;

    if (wanted.empty())
    {
        selected = available;
    }
    else
    {
        for (const std::string& name : splitFields(wanted))
        {
            bool found = false;
            for (const pf_LogSource& source : available)
            {
                if (source.service == name)
                {
                    selected.push_back(source);
                    found = true;
                    break;
                }
            }
            // A NAMED SERVICE THAT DOES NOT EXIST IS REPORTED, not silently
            // dropped.  An operator who mistypes a service name and gets an
            // empty log has been told nothing at all.
            if (!found) missing.push_back(name);
        }
    }

    if (selected.empty())
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorNotFound;
        outcome.message =
            available.empty()
                ? std::string("this conductor has captured no service streams; only a "
                              "deployment it started has logs to route")
                : std::string("none of the named services has a captured stream");
        pf_JsonValue::Object detail;
        detail.emplace("missing", stringArray(missing));
        {
            std::vector<std::string> names;
            for (const pf_LogSource& source : available) names.push_back(source.service);
            detail.emplace("available", stringArray(names));
        }
        outcome.detail = pf_JsonValue(std::move(detail));
        return outcome;
    }

    pf_Conductor_LogRouter router;
    router.configure(selected);
    if (sinceOffset > 0)
    {
        // Nothing to do: a fresh router starts at zero, and the caller's cursor
        // is applied by discarding what it has already seen.  Stated rather
        // than implemented as a seek, because a byte offset that meant
        // different things for different sources would be a cursor that lies.
    }

    std::vector<pf_RoutedLine> lines;
    router.collect(minimum, lines);

    pf_JsonValue::Array routed;
    std::int64_t structured = 0;
    for (const pf_RoutedLine& line : lines)
    {
        if (line.structured) ++structured;
        pf_JsonValue::Object object;
        object.emplace("service", pf_JsonValue(line.service));
        object.emplace("pid", pf_JsonValue(static_cast<std::int64_t>(line.pid)));
        object.emplace("structured", pf_JsonValue(line.structured));
        if (line.structured)
        {
            object.emplace(
                "level", pf_JsonValue(std::string(pf_Conductor_LogRouter::toString(line.level))));
        }
        object.emplace("line", pf_JsonValue(line.formatted));
        routed.emplace_back(pf_JsonValue(std::move(object)));
    }

    pf_JsonValue::Object data;
    data.emplace("lines", pf_JsonValue(std::move(routed)));
    data.emplace("lineCount", pf_JsonValue(static_cast<std::int64_t>(lines.size())));
    data.emplace("structuredCount", pf_JsonValue(structured));
    data.emplace("missing", stringArray(missing));
    {
        std::vector<std::string> names;
        for (const pf_LogSource& source : selected) names.push_back(source.service);
        data.emplace("services", stringArray(names));
    }

    // DISPLAY 'none' IS THE DEFAULT AND IT IS TRUE.  Nothing on this path
    // writes to the conductor's own stdout or stderr; the lines go back to the
    // caller, which is the only place they can be displayed from.
    data.emplace("display", pf_JsonValue(display.empty() ? std::string("none") : display));
    data.emplace("policySource", pf_JsonValue(policySource));

    if (!persist)
    {
        // ONE WARNING, NOT ONE PER LINE.  An operator who turned persistence
        // off should be told once that the evidence goes away with the run
        // directory; telling them per line would bury the thing being said.
        data.emplace(
            "persistWarning",
            pf_JsonValue(std::string(
                "observability.logs.persist is false: these streams live only inside this "
                "run's directory and are removed with it, so nothing survives the run")));
    }
    data.emplace("persist", pf_JsonValue(persist));

    if (terminal == "tmux")
    {
        const std::string session = "pf-logs-" + std::to_string(::getpid());
        std::string error;
        const bool presented = pf_Conductor_LogRouter::tmuxPresent(session, selected, error);
        pf_JsonValue::Object tmux;
        tmux.emplace("session", pf_JsonValue(session));
        tmux.emplace("presented", pf_JsonValue(presented));
        tmux.emplace("paneCount", pf_JsonValue(static_cast<std::int64_t>(selected.size())));
        // SERVICES NEVER RUN INSIDE tmux.  A pane tails a file, so closing one
        // changes nothing about the run -- which is what the lane asserts by
        // killing a pane and requiring the run to complete anyway.
        tmux.emplace(
            "note",
            pf_JsonValue(std::string(
                "each pane tails a captured file; no service runs inside tmux, so closing a "
                "pane changes nothing about the run")));
        if (!presented) tmux.emplace("error", pf_JsonValue(error));
        data.emplace("tmux", pf_JsonValue(std::move(tmux)));
    }
    else if (!terminal.empty())
    {
        outcome.ok = false;
        outcome.code = pf_ControlApi::kErrorBadRequest;
        outcome.message = "terminal '" + terminal + "' is not one this build presents; tmux is";
        return outcome;
    }

    outcome.data = pf_JsonValue(std::move(data));
    return outcome;
}

//---------------------------------------------------------------------------
// Invocation
//---------------------------------------------------------------------------

void pf_Conductor::printUsage()
{
    {
        std::ostringstream pf_record;
        pf_record.copyfmt(std::cerr);
        pf_record << "Usage: pf_Conductor [options]\n"
            << "\n"
            << "  --socket PATH        Control socket. Default $PF_CONDUCTOR_SOCK, else\n"
            << "                       $HOME/.plasticfog/conductor.sock (dir 0700, socket 0600).\n"
            << "  --catalog-db PATH    Catalog database. Default $PF_CATALOG_DB, else\n"
            << "                       $HOME/.plasticfog/catalog.sqlite.\n"
            << "  --app-dir DIR        Staged application directory: the working directory\n"
            << "                       pf_App is run in, holding pf_App_Service_Id.ini,\n"
            << "                       pf_Register_Service_Id.ini and pf_Domain_Id.ini.\n"
            << "                       Without it, run.submit and run.command answer\n"
            << "                       'unavailable'.\n"
            << "  --pf-app PATH        The pf_App binary. Default <app-dir>/pf_App.\n"
            << "  --run-root DIR       Where exports, results and child logs go.\n"
            << "                       Default <socket dir>/runs.\n"
            << "  --staging-root DIR   Where a SPAWNING deployment copies its private service\n"
            << "                       directories from. Default <app-dir>/.., which is the\n"
            << "                       layout every harness stages. Never written to.\n"
            << "  --domain N           DDS domain. CHECKED against <app-dir>/pf_Domain_Id.ini\n"
            << "                       before anything is submitted.\n"
            << "  --inforepo-port P    Passed to every child as -DCPSInfoRepo localhost:P (under a\n"
            << "                       deploy profile: <the conductor's address>:P).\n"
            << "  --wait SEC           Default --wait for run.submit. Default: none -- each\n"
            << "                       run is launched without --wait, so its definition's\n"
            << "                       execution.results.waitSeconds is the window.\n"
            << "  --wait-services SEC  Default --wait-services for run.submit (default 0).\n"
            << "  --child-grace SEC    Seconds a child pf_App is given beyond its own --wait and\n"
            << "                       --wait-services before the conductor kills it (default 60).\n"
            << "  --foreground         Do not detach. The end-to-end lane uses this.\n"
            << "  --version            Print `pf_Conductor <commit>` and exit.\n"
            << "  --help               This text.\n"
            << "\n"
            << "The conductor creates NO DDS participant. It execs the staged pf_App for\n"
            << "every submission and command; see the header of pf_Conductor.h.\n";
        std::cerr << pf_record.str();
    }
}

bool pf_Conductor::parseOptions(
    int argc,
    char* argv[],
    pf_ConductorOptions& options,
    bool& usageRequested,
    bool& foreground,
    std::string& error)
{
    usageRequested = false;
    foreground = false;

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
        // a whole-number option is one, refused otherwise (not read as the number its text begins with)
        const auto nextInt = [&](int& target) -> bool {
            std::string text;
            if (!next(text)) return false;
            char* end = nullptr;
            errno = 0;
            const long value = std::strtol(text.c_str(), &end, 10);
            if (text.empty() || end == nullptr || *end != '\0' || errno == ERANGE || value < INT_MIN || value > INT_MAX)
            {
                error = argument + " wants a whole number, got '" + text + "'";
                return false;
            }
            target = static_cast<int>(value);
            return true;
        };

        if (argument == "--help" || argument == "-h")
        {
            usageRequested = true;
            return true;
        }
        else if (argument == "--foreground") { foreground = true; }
        else if (argument == "--socket") { if (!next(options.socketPath)) return false; }
        else if (argument == "--catalog-db") { if (!next(options.catalogDatabase)) return false; }
        else if (argument == "--app-dir") { if (!next(options.applicationDirectory)) return false; }
        else if (argument == "--pf-app") { if (!next(options.applicationBinary)) return false; }
        else if (argument == "--run-root") { if (!next(options.runRoot)) return false; }
        else if (argument == "--staging-root") { if (!next(options.stagingRoot)) return false; }
        else if (argument == "--domain") { if (!nextInt(options.domain)) return false; }
        else if (argument == "--inforepo-port") { if (!nextInt(options.inforepoPort)) return false; }
        else if (argument == "--wait") { if (!nextInt(options.defaultWaitSeconds)) return false; }
        else if (argument == "--wait-services")
        {
            if (!nextInt(options.defaultWaitServicesSeconds)) return false;
        }
        else if (argument == "--child-grace") { if (!nextInt(options.childGraceSeconds)) return false; }
        else
        {
            error = "unknown argument '" + argument + "'";
            return false;
        }
    }
    // A PATH IS MADE ABSOLUTE WHERE IT IS GIVEN, against the directory the conductor is started from: its children
    // run in other directories (a run's child changes into the application directory before it runs the binary),
    // where a relative path would name something else or nothing.
    for (std::string* path : {&options.socketPath, &options.catalogDatabase, &options.applicationDirectory,
                              &options.applicationBinary, &options.runRoot})
    {
        if (path->empty()) continue;
        std::error_code ec;
        const std::filesystem::path absolute = std::filesystem::absolute(*path, ec);
        if (ec)
        {
            error = "the path '" + *path + "' cannot be made absolute: " + ec.message();
            return false;
        }
        *path = absolute.lexically_normal().string();
    }
    return true;
}

//---------------------------------------------------------------------------
// The daemon entry point.
//
// Guarded so that the unit suite can compile this translation unit and drive
// the dispatcher directly.  A second file holding four lines of main() would
// be a fifth owned source for no gain; a macro states the same thing in one
// place.
//---------------------------------------------------------------------------
#ifndef PF_CONDUCTOR_NO_MAIN

namespace
{

/**
 * Detach: fork, setsid, fork again.  The second fork is what makes the daemon
 * unable to reacquire a controlling terminal, and the reason the CLI can exit
 * without taking the conductor with it -- "conductor lifetime is its own".
 *
 * The intermediate parent exits only AFTER the grandchild has been forked, so
 * a caller that waits on the child it spawned learns that the daemon started
 * rather than that it is still starting.
 */
bool detachFromTerminal()
{
    const pid_t first = ::fork();
    if (first < 0) return false;
    if (first > 0) ::_exit(0);

    if (::setsid() < 0) return false;

    const pid_t second = ::fork();
    if (second < 0) return false;
    if (second > 0) ::_exit(0);

    const int devNull = ::open("/dev/null", O_RDONLY);
    if (devNull >= 0)
    {
        ::dup2(devNull, STDIN_FILENO);
        if (devNull > STDERR_FILENO) ::close(devNull);
    }
    return true;
}

} // namespace

int main(int argc, char* argv[])
{
    // `pf_Conductor --version` prints `pf_Conductor <commit>` and exits 0 before
    // anything else is read (pf_BuildStamp.h, generated at configure time).
    if (argc > 1 && std::strcmp(argv[1], "--version") == 0)
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cout);
            pf_record << "pf_Conductor " << PF_BUILD_STAMP << "\n";
            std::cout << pf_record.str();
        }
        return 0;
    }

    pf_ConductorOptions options;
    bool usageRequested = false;
    bool foreground = false;
    std::string error;

    if (!pf_Conductor::parseOptions(argc, argv, options, usageRequested, foreground, error))
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "pf_Conductor: " << error << "\n\n";
            std::cerr << pf_record.str();
        }
        pf_Conductor::printUsage();
        return 2;
    }
    if (usageRequested)
    {
        pf_Conductor::printUsage();
        return 0;
    }

    // THE LOCK AND THE SOCKET ARE TAKEN BEFORE DETACHING.  A conductor that
    // forked first and then discovered another instance would have printed its
    // refusal to a terminal nobody is watching, and the caller that spawned it
    // would have seen a successful fork.
    pf_Conductor conductor;
    if (!conductor.start(options, error))
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "pf_Conductor: " << error << "\n";
            std::cerr << pf_record.str();
        }
        return 1;
    }

    if (!foreground && !detachFromTerminal())
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "pf_Conductor: could not detach: " << std::strerror(errno) << "\n";
            std::cerr << pf_record.str();
        }
        return 1;
    }

    // THE LOCK NAMES THE DAEMON.  It is taken above, in the
    // process that has just forked away (its flock survives in this one); the
    // bytes are rewritten here, after setsid, with the pid that will serve.
    if (!conductor.recordLockOwner(error))
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "pf_Conductor: " << error << "\n";
            std::cerr << pf_record.str();
        }
        return 1;
    }

    // A DISCOVERY FORM THIS CONDUCTOR RESOLVED to something other than the key's
    // default (the repository, named by --inforepo-port) is handed down as
    // the key -- in this process's environment, which every child inherits --
    // so that each process's own PF_CONFIG record names the form it is
    // started under. A form the key itself named is already there.
    {
        const pf_Config& config = pf_Config::instance();
        const std::string resolved = pf_DiscoveryFor(options.inforepoPort > 0);
        if (!config.isSet("pf.transport.discovery") && resolved != config.get("pf.transport.discovery"))
        {
            const std::string inherited = config.inlineText();
            ::setenv("PF_CONFIG",
                     ((inherited.empty() ? std::string() : inherited + ";") + "pf.transport.discovery=" + resolved).c_str(), 1);
        }
        // This process's configuration keys, one record (pf_Config.h); on stderr, beside the line below.
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << pf_Config::announcement("conductor")
                      << "PF_CONFIG role=conductor discovery_resolved=" << resolved
                      << (config.isSet("pf.transport.discovery") ? " (the key)"
                              : (options.inforepoPort > 0 ? " (named by --inforepo-port)" : " (the default)")) << "\n";
            std::cerr << pf_record.str();
        }
    }
    {
        std::ostringstream pf_record;
        pf_record.copyfmt(std::cerr);
        pf_record << "pf_Conductor: serving " << conductor.socketPath() << " (pid " << ::getpid()
                  << ")\n";
        std::cerr << pf_record.str();
    }
    return conductor.serve();
}

#endif // PF_CONDUCTOR_NO_MAIN
