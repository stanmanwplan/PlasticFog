//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_Conductor_LogRouter.h"

#include "pf_Json.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <sstream>

#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace
{

std::string utcNow()
{
    const std::time_t now = std::time(nullptr);
    std::tm parts{};
#if defined(_WIN32)
    gmtime_s(&parts, &now);
#else
    gmtime_r(&now, &parts);
#endif
    char buffer[32];
    const std::size_t length =
        std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", &parts);
    return std::string(buffer, length);
}

/**
 * Shell-quote one argument for the command strings tmux takes.  Written out
 * rather than assumed safe: a log path is a filesystem path this process did
 * not choose, and handing an unquoted one to a shell is how a path with a space
 * in it becomes two arguments.
 */
std::string singleQuote(const std::string& value)
{
    std::string out = "'";
    for (char c : value)
    {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    out += "'";
    return out;
}

/** An argv as one line, for an error message only; nothing executes it. */
std::string describe(const std::vector<std::string>& argv)
{
    std::string text;
    for (std::size_t index = 0U; index < argv.size(); ++index)
    {
        if (index != 0U) text += ' ';
        text += argv[index];
    }
    return text;
}

} // namespace

int pf_RunTmux(const std::vector<std::string>& argv)
{
    if (argv.empty()) return -1;

    std::vector<char*> args;
    for (const std::string& word : argv) args.push_back(const_cast<char*>(word.c_str()));
    args.push_back(nullptr);

    posix_spawn_file_actions_t actions;
    if (posix_spawn_file_actions_init(&actions) != 0) return -1;
    posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);

    pid_t child = 0;
    const int spawned = posix_spawnp(&child, args[0], &actions, nullptr, args.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    if (spawned != 0) return -1;

    int status = 0;
    while (::waitpid(child, &status, 0) < 0)
    {
        if (errno != EINTR) return -1;
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

pf_Conductor_LogRouter::pf_Conductor_LogRouter() = default;

//---------------------------------------------------------------------------
// Pure helpers
//---------------------------------------------------------------------------

bool pf_Conductor_LogRouter::parseLevel(const std::string& text, pf_LogLevel& level)
{
    if (text == "debug")   { level = pf_LogLevel::Debug;   return true; }
    if (text == "info")    { level = pf_LogLevel::Info;    return true; }
    if (text == "warning") { level = pf_LogLevel::Warning; return true; }
    if (text == "error")   { level = pf_LogLevel::Error;   return true; }
    if (text == "fatal")   { level = pf_LogLevel::Fatal;   return true; }
    return false;
}

const char* pf_Conductor_LogRouter::toString(pf_LogLevel level) noexcept
{
    switch (level)
    {
    case pf_LogLevel::Debug:   return "debug";
    case pf_LogLevel::Info:    return "info";
    case pf_LogLevel::Warning: return "warning";
    case pf_LogLevel::Error:   return "error";
    case pf_LogLevel::Fatal:   return "fatal";
    }
    return "info";
}

int pf_Conductor_LogRouter::rank(pf_LogLevel level) noexcept
{
    switch (level)
    {
    case pf_LogLevel::Debug:   return 0;
    case pf_LogLevel::Info:    return 1;
    case pf_LogLevel::Warning: return 2;
    case pf_LogLevel::Error:   return 3;
    case pf_LogLevel::Fatal:   return 4;
    }
    return 1;
}

std::string pf_Conductor_LogRouter::formatLine(
    const std::string& service,
    long pid,
    const std::string& utc,
    const std::string& payload)
{
    std::ostringstream line;
    line << '[' << service << '|' << pid << '|' << utc << "] " << payload;
    return line.str();
}

bool pf_Conductor_LogRouter::structuredRecord(const std::string& line, pf_LogLevel& level)
{
    // Cheap rejection first.  Every service line that is not a PF_LOG record
    // pays only this test, and there are far more of those than there are
    // records.
    std::size_t start = 0U;
    while (start < line.size() && (line[start] == ' ' || line[start] == '\t')) ++start;
    if (start >= line.size() || line[start] != '{') return false;

    pf_JsonValue value;
    if (!pf_Json::parse(line.substr(start), value)) return false;
    if (!value.isObject()) return false;

    const pf_JsonValue* severity = value.find("severity");
    if (!severity) return false;

    std::string text;
    if (!severity->tryGetString(text)) return false;

    return parseLevel(text, level);
}

bool pf_Conductor_LogRouter::passesLevel(
    const std::string& line,
    pf_LogLevel minimum,
    bool& wasStructured)
{
    pf_LogLevel level = pf_LogLevel::Info;
    wasStructured = structuredRecord(line, level);
    if (!wasStructured) return true;   // unstructured passes, always
    return rank(level) >= rank(minimum);
}

//---------------------------------------------------------------------------
// Routing
//---------------------------------------------------------------------------

void pf_Conductor_LogRouter::configure(const std::vector<pf_LogSource>& sources)
{
    m_Sources = sources;
    m_Offsets.assign(sources.size(), 0U);
    m_Emitted = 0U;
}

const std::vector<pf_LogSource>& pf_Conductor_LogRouter::sources() const noexcept
{
    return m_Sources;
}

void pf_Conductor_LogRouter::rewind()
{
    m_Offsets.assign(m_Sources.size(), 0U);
    m_Emitted = 0U;
}

std::size_t pf_Conductor_LogRouter::emitted() const noexcept
{
    return m_Emitted;
}

void pf_Conductor_LogRouter::collect(pf_LogLevel minimum, std::vector<pf_RoutedLine>& lines)
{
    const std::string stamp = utcNow();

    for (std::size_t index = 0U; index < m_Sources.size(); ++index)
    {
        const pf_LogSource& source = m_Sources[index];

        std::ifstream stream(source.path, std::ios::binary);
        if (!stream) continue;

        stream.seekg(0, std::ios::end);
        const std::streamoff size = stream.tellg();
        if (size < 0) continue;

        // A file that SHRANK has been rotated or replaced under us.  Rewinding that
        // source rather than seeking past the end is the only reading that
        // cannot silently stop following.
        if (static_cast<std::size_t>(size) < m_Offsets[index]) m_Offsets[index] = 0U;

        stream.clear();
        stream.seekg(static_cast<std::streamoff>(m_Offsets[index]), std::ios::beg);

        const std::size_t available = static_cast<std::size_t>(size) - m_Offsets[index];
        std::string buffer(available, '\0');
        stream.read(&buffer[0], static_cast<std::streamsize>(available));
        buffer.resize(static_cast<std::size_t>(stream.gcount()));

        // ONLY COMPLETE LINES ARE EMITTED.  A trailing fragment with no newline
        // yet is a PARTIAL WRITE, not a line: emitting it would emit half a
        // JSON record on this call and the other half, unstructured, on the next call.
        // The offset stops at the last newline, so the fragment is re-read
        // whole once the writer finishes it.
        std::size_t consumed = m_Offsets[index];
        std::size_t begin = 0U;
        while (true)
        {
            const std::size_t end = buffer.find('\n', begin);
            if (end == std::string::npos) break;

            std::string text = buffer.substr(begin, end - begin);
            begin = end + 1U;
            consumed = m_Offsets[index] + begin;

            if (!text.empty() && text.back() == '\r') text.pop_back();

            bool structured = false;
            if (!passesLevel(text, minimum, structured)) continue;

            pf_RoutedLine routed;
            routed.service = source.service;
            routed.pid = source.pid;
            routed.text = text;
            routed.structured = structured;
            if (structured) structuredRecord(text, routed.level);
            routed.formatted = formatLine(source.service, source.pid, stamp, text);
            lines.push_back(routed);
            ++m_Emitted;
        }
        m_Offsets[index] = consumed;
    }
}

//---------------------------------------------------------------------------
// tmux
//---------------------------------------------------------------------------

bool pf_Conductor_LogRouter::tmuxAvailable()
{
    return pf_RunTmux({"tmux", "-V"}) == 0;
}

bool pf_Conductor_LogRouter::validSessionName(const std::string& session)
{
    if (session.empty()) return false;
    for (const char c : session)
    {
        const bool allowed = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')
            || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
        if (!allowed) return false;
    }
    return true;
}

std::vector<std::vector<std::string>> pf_Conductor_LogRouter::tmuxCommands(
    const std::string& session,
    const std::vector<pf_LogSource>& sources)
{
    std::vector<std::vector<std::string>> commands;
    if (sources.empty()) return commands;

    // The first source opens the session; every later one splits it.  Each pane
    // runs `tail -F`, which follows a file BY NAME, so a pane survives the file
    // being rotated -- and, more to the point, a pane opened before the service
    // has written anything is not a pane that has to be reopened.
    for (std::size_t index = 0U; index < sources.size(); ++index)
    {
        std::vector<std::string> argv;
        argv.push_back("tmux");
        if (index == 0U)
        {
            argv.push_back("new-session");
            argv.push_back("-d");
            argv.push_back("-s");
            argv.push_back(session);
        }
        else
        {
            argv.push_back("split-window");
            argv.push_back("-t");
            argv.push_back(session);
        }
        argv.push_back("tail -F " + singleQuote(sources[index].path));
        commands.push_back(argv);
    }
    return commands;
}

bool pf_Conductor_LogRouter::tmuxPresent(
    const std::string& session,
    const std::vector<pf_LogSource>& sources,
    std::string& error)
{
    if (!validSessionName(session))
    {
        error = std::string(kTmuxSessionInvalid) + ": the tmux session name '" + session
            + "' is refused; a session name is [A-Za-z0-9._-]+";
        return false;
    }
    if (sources.empty())
    {
        error = "there are no captured streams to present";
        return false;
    }
    if (!tmuxAvailable())
    {
        error = "tmux is not on PATH, so the logs are routed to the caller instead of presented";
        return false;
    }

    // Each argv is run AS an argv: no shell sees any of it, so the session
    // name never reaches /bin/sh as bare words; the trailing element is the
    // pane's command line and goes to tmux as one argument.
    for (const std::vector<std::string>& argv : tmuxCommands(session, sources))
    {
        if (pf_RunTmux(argv) != 0)
        {
            error = "tmux refused: " + describe(argv);
            return false;
        }
    }
    return true;
}

void pf_Conductor_LogRouter::tmuxDismiss(const std::string& session)
{
    if (!validSessionName(session)) return;
    pf_RunTmux({"tmux", "kill-session", "-t", session});
}

bool pf_Conductor_LogRouter::tmuxSessionExists(const std::string& session)
{
    if (!validSessionName(session)) return false;
    return pf_RunTmux({"tmux", "has-session", "-t", session}) == 0;
}
