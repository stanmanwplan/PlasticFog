//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// THE LOG ROUTER'S UNIT SUITE.
//
// Everything the router decides is decided about TEXT, so everything here is
// asserted against text this suite wrote: real files in a scratch directory,
// with real PF_LOG-shaped records beside real unstructured service output.
//
// The tmux half asserts the COMMAND SHAPE rather than a running session, and
// that is deliberate: a test that only checked "a session appeared" could not
// tell a pane tailing the right file from one tailing the wrong one.  A live
// session is exercised by the wb-logs lane, where a real deployment exists to
// present.
//
// Nothing here touches $HOME and nothing here starts a service.

#include "pf_Conductor_LogRouter.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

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

void writeFile(const std::string& name, const std::string& contents)
{
    std::ofstream out(g_Scratch / name, std::ios::binary | std::ios::trunc);
    out << contents;
}

void appendFile(const std::string& name, const std::string& contents)
{
    std::ofstream out(g_Scratch / name, std::ios::binary | std::ios::app);
    out << contents;
}

std::string sourcePath(const std::string& name)
{
    return (g_Scratch / name).string();
}

/** One PF_LOG-shaped record, in the exact shape pf_Error.h emits. */
std::string record(const char* severity, const char* code, const char* message)
{
    return std::string("{\"timestamp\":\"2026-08-13T00:00:00.000Z\",\"severity\":\"") + severity +
           "\",\"category\":\"Transport\",\"code\":\"" + code + "\",\"message\":\"" + message +
           "\",\"thread_id\":\"140000\",\"source\":{\"file\":\"pf_Thing.cpp\",\"line\":12}}\n";
}

//==========================================================================
// 1 -- the label
//==========================================================================

void testLabel()
{
    std::cout << "\n-- 1: the fan-in label --\n";

    checkEqual(
        pf_Conductor_LogRouter::formatLine("sub1", 4242, "2026-08-13T10:11:12Z", "hello"),
        "[sub1|4242|2026-08-13T10:11:12Z] hello",
        "label: [service|pid|utc] then the payload");

    // THE PAYLOAD IS NEVER REWRITTEN.  A router that reformatted a service's
    // line would make the log a report about the log.
    const std::string awkward = "  {\"not\":\"a record\"}   trailing   ";
    checkEqual(
        pf_Conductor_LogRouter::formatLine("rmp", 1, "T", awkward),
        "[rmp|1|T] " + awkward,
        "label: the payload passes through byte for byte, whitespace included");

    checkEqual(
        pf_Conductor_LogRouter::formatLine("", 0, "T", ""),
        "[|0|T] ",
        "label: an empty service and an empty payload still produce the shape, never a "
        "guess at either");
}

//==========================================================================
// 2 -- structured detection
//==========================================================================

void testStructuredDetection()
{
    std::cout << "\n-- 2: what counts as a PF_LOG record --\n";

    pf_LogLevel level = pf_LogLevel::Info;

    check(
        pf_Conductor_LogRouter::structuredRecord(record("error", "transport.timeout", "gone"), level),
        "structured: a PF_LOG record is recognised");
    checkEqual(
        pf_Conductor_LogRouter::toString(level), "error", "structured: its severity is read");

    check(
        pf_Conductor_LogRouter::structuredRecord(
            "   " + record("warning", "data.stale_revision", "old"), level),
        "structured: leading whitespace does not hide a record");
    checkEqual(pf_Conductor_LogRouter::toString(level), "warning", "structured: severity warning");

    check(
        !pf_Conductor_LogRouter::structuredRecord("PF_ZIMPL timing role=rmp cacheHit=1", level),
        "structured: an ordinary service line is NOT a record");
    check(
        !pf_Conductor_LogRouter::structuredRecord("", level),
        "structured: an empty line is not a record");

    // A JSON OBJECT WITHOUT A SEVERITY IS NOT A LOG RECORD.  The filter has
    // nothing to decide on, and inventing one would be inventing evidence.
    check(
        !pf_Conductor_LogRouter::structuredRecord("{\"objective\":5.0,\"status\":\"Optimal\"}", level),
        "structured: a JSON object carrying no severity is treated as unstructured");
    check(
        !pf_Conductor_LogRouter::structuredRecord("{\"severity\":\"chatty\"}", level),
        "structured: a severity this build does not know is not silently mapped");
    check(
        !pf_Conductor_LogRouter::structuredRecord("{not json at all", level),
        "structured: a line that starts with a brace and does not parse is unstructured");
}

//==========================================================================
// 3 -- the filter, and the asymmetry that makes it safe
//==========================================================================

void testFilter()
{
    std::cout << "\n-- 3: --level --\n";

    bool structured = false;

    check(
        pf_Conductor_LogRouter::passesLevel(
            record("error", "x", "m"), pf_LogLevel::Warning, structured),
        "filter: error passes a warning floor");
    check(structured, "filter: and it was reported as structured");

    check(
        !pf_Conductor_LogRouter::passesLevel(
            record("info", "x", "m"), pf_LogLevel::Warning, structured),
        "filter: info is dropped by a warning floor");

    check(
        pf_Conductor_LogRouter::passesLevel(
            record("warning", "x", "m"), pf_LogLevel::Warning, structured),
        "filter: the floor is inclusive");

    // THE ASYMMETRY.  An unstructured line passes EVERY floor, because guessing
    // a severity for it would drop exactly the lines nobody anticipated -- which
    // is the set an operator raising --level is looking for.
    check(
        pf_Conductor_LogRouter::passesLevel(
            "SIGSEGV in the solver, aborting", pf_LogLevel::Fatal, structured),
        "filter: an unstructured line passes even a fatal floor");
    check(!structured, "filter: and it is reported as unstructured");

    check(
        pf_Conductor_LogRouter::rank(pf_LogLevel::Debug) < pf_Conductor_LogRouter::rank(pf_LogLevel::Fatal),
        "filter: the severity order is debug < fatal");

    pf_LogLevel parsed = pf_LogLevel::Info;
    check(pf_Conductor_LogRouter::parseLevel("fatal", parsed), "filter: 'fatal' parses");
    check(!pf_Conductor_LogRouter::parseLevel("FATAL", parsed),
          "filter: the vocabulary is lowercase, and a near miss is refused rather than guessed");
    check(!pf_Conductor_LogRouter::parseLevel("verbose", parsed), "filter: an unknown level is refused");
}

//==========================================================================
// 4 -- fan-in over two sources
//==========================================================================

void testFanIn()
{
    std::cout << "\n-- 4: fan-in --\n";

    writeFile("sub1.out", "banner one\n" + record("info", "a", "one") + "PF_ZIMPL timing x\n");
    writeFile("sub2.out", "banner two\n" + record("error", "b", "two") + "");

    std::vector<pf_LogSource> sources;
    sources.push_back(pf_LogSource{"sub1", 11, sourcePath("sub1.out")});
    sources.push_back(pf_LogSource{"sub2", 22, sourcePath("sub2.out")});

    pf_Conductor_LogRouter router;
    router.configure(sources);

    std::vector<pf_RoutedLine> lines;
    router.collect(pf_LogLevel::Debug, lines);

    // THE COUNT IS THE SUM OF THE SOURCES', which is the claim the lane makes
    // end to end: fan-in loses nothing and invents nothing.
    check(lines.size() == 5U, "fan-in: five lines from 3 + 2 sources");
    checkEqual(lines[0].service, "sub1", "fan-in: sources are read in configuration order");
    checkEqual(lines[3].service, "sub2", "fan-in: the second source follows the first");
    check(lines[0].pid == 11 && lines[3].pid == 22, "fan-in: each line carries ITS source's pid");
    check(
        lines[0].formatted.rfind("[sub1|11|", 0) == 0,
        "fan-in: the label is applied to every line");
    check(lines[1].structured, "fan-in: the PF_LOG record is marked structured");
    check(!lines[2].structured, "fan-in: the PF_ZIMPL line is not");

    // OFFSETS ADVANCE, which is what --follow is built out of.
    std::vector<pf_RoutedLine> second;
    router.collect(pf_LogLevel::Debug, second);
    check(second.empty(), "follow: a second collect with nothing new returns nothing");

    appendFile("sub1.out", record("warning", "c", "three"));
    std::vector<pf_RoutedLine> third;
    router.collect(pf_LogLevel::Debug, third);
    check(third.size() == 1U, "follow: only what arrived since is returned");
    checkEqual(third[0].service, "sub1", "follow: from the source that grew");

    // A PARTIAL WRITE IS NOT A LINE.  Emitting it would emit half a record on this call
    // and the other half, unstructured, on the next call.
    appendFile("sub1.out", "{\"severity\":\"err");
    std::vector<pf_RoutedLine> partial;
    router.collect(pf_LogLevel::Debug, partial);
    check(partial.empty(), "follow: a fragment with no newline yet is NOT emitted");

    appendFile("sub1.out", "or\",\"message\":\"done\"}\n");
    std::vector<pf_RoutedLine> completed;
    router.collect(pf_LogLevel::Debug, completed);
    check(completed.size() == 1U, "follow: the fragment is emitted WHOLE once it is finished");
    check(completed[0].structured, "follow: and it parses as the record it always was");

    // THE FILTER APPLIES ACROSS THE FAN-IN.
    //
    // By this point the two files hold FOUR structured records between them --
    // sub1's info, warning and the error completed above, plus sub2's error --
    // and an error floor keeps exactly the two errors.  The count is spelled
    // against that inventory rather than against a round number, because a
    // filter test whose expectation drifts with the fixture is a filter test
    // that has stopped testing the filter.
    pf_Conductor_LogRouter filtered;
    filtered.configure(sources);
    std::vector<pf_RoutedLine> errorsOnly;
    filtered.collect(pf_LogLevel::Error, errorsOnly);
    std::size_t structuredKept = 0U;
    for (const pf_RoutedLine& line : errorsOnly)
    {
        if (line.structured) ++structuredKept;
        check(
            !line.structured || line.level == pf_LogLevel::Error ||
                line.level == pf_LogLevel::Fatal,
            "filter over fan-in: every structured line kept is at or above the floor");
    }
    check(
        structuredKept == 2U,
        "filter over fan-in: exactly the two ERROR records survive an error floor "
        "(the info and warning records are dropped)");
    check(
        errorsOnly.size() > structuredKept,
        "filter over fan-in: the unstructured lines are all still there");
}

//==========================================================================
// 5 -- a missing source is not an error, and a shrinking one rewinds
//==========================================================================

void testEdgeCases()
{
    std::cout << "\n-- 5: sources that misbehave --\n";

    std::vector<pf_LogSource> sources;
    sources.push_back(pf_LogSource{"ghost", 1, sourcePath("no_such_file.out")});
    sources.push_back(pf_LogSource{"real", 2, sourcePath("sub2.out")});

    pf_Conductor_LogRouter router;
    router.configure(sources);
    std::vector<pf_RoutedLine> lines;
    router.collect(pf_LogLevel::Debug, lines);

    // A SERVICE THAT HAS WRITTEN NOTHING YET HAS NO FILE.  Skipping it is
    // correct; failing the whole fan-in because one child is slow to start
    // would make the router the thing that breaks first.
    check(!lines.empty(), "missing source: the readable source is still routed");
    for (const pf_RoutedLine& line : lines)
    {
        checkEqual(line.service, "real", "missing source: no line is attributed to the ghost");
        break;
    }

    writeFile("shrink.out", "one\ntwo\nthree\n");
    std::vector<pf_LogSource> shrinking;
    shrinking.push_back(pf_LogSource{"s", 3, sourcePath("shrink.out")});
    pf_Conductor_LogRouter follower;
    follower.configure(shrinking);
    std::vector<pf_RoutedLine> before;
    follower.collect(pf_LogLevel::Debug, before);
    check(before.size() == 3U, "rotation: three lines read");

    writeFile("shrink.out", "fresh\n");
    std::vector<pf_RoutedLine> after;
    follower.collect(pf_LogLevel::Debug, after);
    check(
        after.size() == 1U,
        "rotation: a file that SHRANK is rewound rather than seeked past, so a follower "
        "cannot silently stop following");

    follower.rewind();
    std::vector<pf_RoutedLine> rewound;
    follower.collect(pf_LogLevel::Debug, rewound);
    check(rewound.size() == 1U, "rewind: reads the source from the beginning again");
}

//==========================================================================
// 6 -- tmux command shape
//==========================================================================

void testTmuxShape()
{
    std::cout << "\n-- 6: tmux --\n";

    std::vector<pf_LogSource> sources;
    sources.push_back(pf_LogSource{"reg", 1, "/tmp/reg.out"});
    sources.push_back(pf_LogSource{"rmp", 2, "/tmp/rmp.out"});
    sources.push_back(pf_LogSource{"odd", 3, "/tmp/a b'c.out"});

    const std::vector<std::vector<std::string>> commands =
        pf_Conductor_LogRouter::tmuxCommands("pf-logs-test", sources);

    check(commands.size() == 3U, "tmux: one command per source");
    checkEqual(commands[0][1], "new-session", "tmux: the first source opens the session");
    checkEqual(commands[0][2], "-d", "tmux: detached -- nothing attaches to this terminal");
    checkEqual(commands[1][1], "split-window", "tmux: later sources split it");

    // EACH PANE TAILS A FILE.  Services never run inside tmux, which is what
    // makes closing a pane harmless.
    checkEqual(
        commands[0].back(),
        "tail -F '/tmp/reg.out'",
        "tmux: the pane runs tail -F on the captured file, not the service");
    check(
        commands[1].back().find("tail -F") == 0U,
        "tmux: every pane is a tail, never a service");

    // A PATH THIS PROCESS DID NOT CHOOSE IS QUOTED.  A log path with a space in
    // it must not become two arguments.
    checkEqual(
        commands[2].back(),
        "tail -F '/tmp/a b'\\''c.out'",
        "tmux: a path with a space and a quote in it is shell-quoted");

    check(
        pf_Conductor_LogRouter::tmuxCommands("s", std::vector<pf_LogSource>()).empty(),
        "tmux: no sources means no commands, never an empty session");

    // Whether tmux exists here is MEASURED and reported, never assumed.  The
    // router routes either way; the lane is where a live session is opened.
    std::cout << "      tmux on PATH: "
              << (pf_Conductor_LogRouter::tmuxAvailable() ? "yes" : "no") << "\n";
}


//==========================================================================
// 7 -- tmux runs with no shell between it and the session name
//==========================================================================
//
// THE HAZARD. tmuxPresent() refuses a session name outside [A-Za-z0-9._-]+ and
// runs tmux through pf_RunTmux(), which hands each argument to posix_spawnp()
// as its own argv element, so no shell sits between it and the session name.
// Joined into one command line for std::system, a name carrying ';' or
// '$(...)' would run as a command. The one caller builds the name from a pid;
// the entry point is public.
//
// THE CASE NEVER RUNS AN INJECTION STRING AGAINST A SHELL. A stub named `tmux`
// is put first on PATH; it appends each argument it receives, one per line, to
// a log in the scratch directory and exits 0. It is what the router spawns, so
// the log is the exact argv the router produced, and an injected command, had
// one run, would have created the marker file this case checks is absent.

std::vector<std::string> readLines(const std::string& path)
{
    std::vector<std::string> lines;
    std::ifstream in(path);
    std::string line;
    while (std::getline(in, line)) lines.push_back(line);
    return lines;
}

void testTmuxHasNoShell()
{
    std::cout << "\n-- 7: tmux runs without a shell --\n";

    // The validator: [A-Za-z0-9._-]+, and nothing else.
    check(pf_Conductor_LogRouter::validSessionName("pf-logs-4242"),
          "session name: the conductor's own shape is accepted");
    check(pf_Conductor_LogRouter::validSessionName("a.b_c-9"),
          "session name: letters, digits, '.', '_' and '-' are accepted");
    check(!pf_Conductor_LogRouter::validSessionName("a;touch /tmp/hunt_u_injected"),
          "session name: ';' and a space are refused");
    check(!pf_Conductor_LogRouter::validSessionName("$(id)"),
          "session name: a command substitution is refused");
    check(!pf_Conductor_LogRouter::validSessionName("a'b"),
          "session name: a quote is refused");
    check(!pf_Conductor_LogRouter::validSessionName(""),
          "session name: empty is refused");

    // The stub, first on PATH.
    const std::filesystem::path stubDir = g_Scratch / "stub_bin";
    std::error_code ec;
    std::filesystem::create_directories(stubDir, ec);
    const std::string argvLog = (g_Scratch / "tmux_argv.log").string();
    {
        std::ofstream stub(stubDir / "tmux", std::ios::binary | std::ios::trunc);
        stub << "#!/bin/sh\n"
                "for a in \"$@\"; do printf '%s\\n' \"$a\" >> '" << argvLog << "'; done\n"
                "printf -- '--\\n' >> '" << argvLog << "'\n"
                "exit 0\n";
    }
    std::filesystem::permissions(stubDir / "tmux", std::filesystem::perms::owner_all, ec);
    const char* const oldPathC = std::getenv("PATH");
    const std::string oldPath = oldPathC != nullptr ? oldPathC : "";
    ::setenv("PATH", (stubDir.string() + ":" + oldPath).c_str(), 1);

    const std::string marker = "/tmp/hunt_u_injected";
    std::filesystem::remove(marker, ec);

    std::vector<pf_LogSource> sources;
    sources.push_back(pf_LogSource{"reg", 1, "/tmp/reg.out"});
    sources.push_back(pf_LogSource{"odd", 3, "/tmp/a b'c.out"});

    // A refused name spawns nothing.
    std::string error;
    const bool refused =
        pf_Conductor_LogRouter::tmuxPresent("a;touch /tmp/hunt_u_injected", sources, error);
    check(!refused, "present: a session name with a metacharacter is refused");
    check(error.find(pf_Conductor_LogRouter::kTmuxSessionInvalid) == 0U,
          "present: the refusal names its code (" + error + ")");
    check(!std::filesystem::exists(argvLog), "present: a refused name reaches no tmux at all");
    check(!std::filesystem::exists(marker), "present: nothing was executed");
    check(!pf_Conductor_LogRouter::tmuxSessionExists("a;b"),
          "exists: a refused name is never looked up");
    check(!std::filesystem::exists(argvLog), "exists: a refused name reaches no tmux at all");

    // An accepted name: the router's argv arrives word for word, one argument
    // per element, the pane's command line unquoted by any outer shell.
    error.clear();
    const bool presented = pf_Conductor_LogRouter::tmuxPresent("pf-logs-hunt-u", sources, error);
    check(presented, "present: an accepted name is presented (" + error + ")");
    const std::vector<std::string> expected = {
        "-V", "--",
        "new-session", "-d", "-s", "pf-logs-hunt-u", "tail -F '/tmp/reg.out'", "--",
        "split-window", "-t", "pf-logs-hunt-u", "tail -F '/tmp/a b'\\''c.out'", "--"};
    const std::vector<std::string> seen = readLines(argvLog);
    std::string seenText;
    for (const std::string& line : seen) seenText += "[" + line + "]";
    std::string expectedText;
    for (const std::string& line : expected) expectedText += "[" + line + "]";
    checkEqual(seenText, expectedText, "present: tmux receives exactly the argv the router built");

    // pf_RunTmux itself: a metacharacter in an argument is one argument.
    std::filesystem::remove(argvLog, ec);
    check(pf_RunTmux({"tmux", "has-session", "-t", "x;touch /tmp/hunt_u_injected"}) == 0,
          "pf_RunTmux: the stub ran and exited 0");
    const std::vector<std::string> direct = readLines(argvLog);
    check(direct.size() == 4U && direct[2] == "x;touch /tmp/hunt_u_injected",
          "pf_RunTmux: a ';' arrives inside one argument, never as a command separator");
    check(!std::filesystem::exists(marker), "pf_RunTmux: nothing was executed");
    check(pf_RunTmux({"pf_hunt_u_no_such_program"}) != 0,
          "pf_RunTmux: a program that is not on PATH is a failure, not a success");

    ::setenv("PATH", oldPath.c_str(), 1);
}

} // namespace

int main()
{
    g_Scratch = std::filesystem::temp_directory_path() /
                ("pf_logrouter_tests_" + std::to_string(static_cast<long>(::getpid())));
    std::error_code ec;
    std::filesystem::remove_all(g_Scratch, ec);
    std::filesystem::create_directories(g_Scratch, ec);

    std::cout << "pf_Conductor_LogRouter_Tests -- scratch " << g_Scratch << "\n";

    testLabel();
    testStructuredDetection();
    testFilter();
    testFanIn();
    testEdgeCases();
    testTmuxShape();
    testTmuxHasNoShell();

    std::filesystem::remove_all(g_Scratch, ec);

    std::cout << "\nchecks=" << g_Checks << " failures=" << g_Failures << "\n";
    return g_Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
