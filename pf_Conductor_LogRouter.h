//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// THE LOG ROUTER.
//
// The supervisor already captures each spawned child's stdout and stderr to a
// per-service file (pf_Conductor_Supervisor, pf_SupervisedProcess::logPath).
// This routes ON TOP of that.  It starts nothing, it does not re-plumb a
// child's streams, and it never becomes a service's parent: a router that owned
// the streams would make "the logs are being watched" a precondition for the
// solve, and it is not one.
//
// ---------------------------------------------------------------------------
// FAN-IN, AND WHY THE LABEL CARRIES THREE FIELDS
// ---------------------------------------------------------------------------
//
//   [service|pid|utc] <the line exactly as the service wrote it>
//
// The service says WHOSE line it is; the pid says WHICH INCARNATION, which is
// the field that matters the moment a deployment is restarted or a second
// deployment runs beside the first; the utc says when the ROUTER saw it, and it
// is deliberately not the service's own timestamp -- a structured record
// carries its own, and re-stamping one would produce a line with two clocks in
// it that disagree.  The payload is passed through byte for byte; a router that
// reformatted a service's line would make the log a report about the log.
//
// ---------------------------------------------------------------------------
// --level FILTERS STRUCTURED RECORDS AND ONLY STRUCTURED RECORDS
// ---------------------------------------------------------------------------
//
// PF_LOG (pf_Error.h) emits one JSON object per line carrying "severity", one
// of debug|info|warning|error|fatal.  Those are filterable.  Everything else on
// a service's stdout -- banners, DIP's own output, the PF_ZIMPL timing lines,
// the solver's chatter -- is NOT structured, carries no severity, and is PASSED
// THROUGH UNFILTERED.
//
// That asymmetry is deliberate and it is the safe direction.  Guessing a
// severity for an unstructured line would drop exactly the lines nobody
// anticipated, which is the set an operator raising --level is looking for.  A
// filter that silently swallowed a solver's crash banner because it could not
// classify it would be worse than no filter at all.
//
// ---------------------------------------------------------------------------
// tmux PRESENTS; IT DOES NOT HOST
// ---------------------------------------------------------------------------
//
// --terminal tmux opens panes that TAIL the per-service files.  Services never
// run inside tmux, so a pane is a window onto a file and nothing depends on it:
// closing one changes nothing about the run, and the lane asserts exactly that
// by killing a pane mid-run and requiring the run to complete.  If tmux is not
// installed the router says so and routes to the caller anyway -- a missing
// presentation tool is not a reason to lose the logs.
//
// ---------------------------------------------------------------------------
// SILENCE IS A REAL MODE
// ---------------------------------------------------------------------------
//
// observability.logs.display 'none' is the default, and it is TRUE: nothing in
// this class writes to stdout or stderr.  It returns lines; the caller decides
// whether any of them are displayed.  logs.persist=false is honoured by the
// conductor with ONE explicit warning line -- an operator who turned off
// persistence should be told once that the evidence is going away, and told
// once rather than per line.

#pragma once

#include <cstddef>
#include <string>
#include <vector>

/** One captured stream this router can read.  It never opens a process. */
struct pf_LogSource
{
    std::string service;
    long pid = 0;
    std::string path;
};

/** PF_LOG's severity vocabulary, in order. */
enum class pf_LogLevel
{
    Debug,
    Info,
    Warning,
    Error,
    Fatal
};

/** One routed line, before the caller decides what to do with it. */
struct pf_RoutedLine
{
    std::string service;
    long pid = 0;
    std::string text;        // the payload, byte for byte
    std::string formatted;   // "[service|pid|utc] payload"
    bool structured = false; // it parsed as a PF_LOG record
    pf_LogLevel level = pf_LogLevel::Info;
};

class pf_Conductor_LogRouter
{
public:
    pf_Conductor_LogRouter();

    //-----------------------------------------------------------------------
    // Pure helpers.  Every one of these is a unit test rather than a lane.
    //-----------------------------------------------------------------------

    static bool parseLevel(const std::string& text, pf_LogLevel& level);
    static const char* toString(pf_LogLevel level) noexcept;
    static int rank(pf_LogLevel level) noexcept;

    /** "[service|pid|utc] payload".  The payload is never rewritten. */
    static std::string formatLine(
        const std::string& service,
        long pid,
        const std::string& utc,
        const std::string& payload);

    /**
     * True when the line is a PF_LOG record -- a JSON object carrying a
     * "severity" this build knows.  A JSON object WITHOUT a severity is not a
     * log record and is treated as unstructured, because the filter has nothing
     * to decide on and inventing one would be inventing evidence.
     */
    static bool structuredRecord(const std::string& line, pf_LogLevel& level);

    /**
     * The filter.  Structured records below 'minimum' are dropped; everything
     * else passes.  'wasStructured' is reported so a caller can count the two
     * populations separately rather than infer them.
     */
    static bool passesLevel(
        const std::string& line,
        pf_LogLevel minimum,
        bool& wasStructured);

    //-----------------------------------------------------------------------
    // Routing
    //-----------------------------------------------------------------------

    void configure(const std::vector<pf_LogSource>& sources);
    const std::vector<pf_LogSource>& sources() const noexcept;

    /**
     * Read every source from the offset this router last reached, label each
     * line, and return the ones that pass the filter.  Offsets advance, so a
     * second call returns only what arrived since -- which is what --follow is
     * built out of, and what makes a follow that misses nothing possible
     * without holding a file handle open across calls.
     *
     * Sources are read in configuration order.  Interleaving by the services'
     * own timestamps is NOT attempted: two services' clocks are the same clock
     * here, but the order two lines were WRITTEN in is not recoverable from two
     * files, and a router that sorted by a parsed timestamp would claim an
     * ordering it cannot observe.
     */
    void collect(pf_LogLevel minimum, std::vector<pf_RoutedLine>& lines);

    /** Rewind to the beginning of every source. */
    void rewind();

    /** Total lines this router has emitted since configure(). */
    std::size_t emitted() const noexcept;

    //-----------------------------------------------------------------------
    // tmux presentation
    //-----------------------------------------------------------------------

    /** Is a usable tmux on PATH?  Measured, once, by running `tmux -V`. */
    static bool tmuxAvailable();

    /**
     * The refusal code for a session name validSessionName() rejects.  It
     * leads the error text tmuxPresent() returns, and the conductor
     * carries that text into logs.tail's `tmux.error`.
     */
    static constexpr const char* kTmuxSessionInvalid = "logs.tmux_session_invalid";

    /**
     * Is `session` a name this router hands to tmux?  [A-Za-z0-9._-]+ and
     * nothing else.  Checked once, at each public entry that takes a name, and
     * a refused name reaches no process at all.  The conductor's own name is
     * "pf-logs-<pid>", which always passes.
     */
    static bool validSessionName(const std::string& session);

    /**
     * The exact argv lists this router would run to present these sources.
     * Exposed so the shape is a unit test: a lane that only checked "a session
     * appeared" could not tell a pane tailing the right file from one tailing
     * the wrong one.
     */
    static std::vector<std::vector<std::string>> tmuxCommands(
        const std::string& session,
        const std::vector<pf_LogSource>& sources);

    /**
     * Open one detached tmux session with one pane per source, each running
     * `tail -F` on the source's file.  Returns false with a reason when the
     * name is refused (the reason then begins with kTmuxSessionInvalid), when
     * tmux is absent, or when the session could not be created; the caller
     * keeps routing.
     */
    static bool tmuxPresent(
        const std::string& session,
        const std::vector<pf_LogSource>& sources,
        std::string& error);

    /** Kill a session this router opened.  Absent, or a refused name, is not an error. */
    static void tmuxDismiss(const std::string& session);

    /** Does a session by this name exist at this moment?  False for a refused name. */
    static bool tmuxSessionExists(const std::string& session);

private:
    std::vector<pf_LogSource> m_Sources;
    std::vector<std::size_t> m_Offsets;
    std::size_t m_Emitted = 0U;
};

/**
 * Run one tmux command as an ARGV, with no shell in between.
 *
 * argv[0] is looked up on PATH and every element reaches the program as one
 * argument, exactly as written: a ';' or a '$(' in an element is a character
 * of that argument and never a command.  The child's stdout and stderr go to
 * /dev/null.
 * Returns the program's exit status, or -1 when it could not be started or did
 * not exit normally.  The trailing element of a tmuxCommands() argv is still a
 * command line FOR TMUX to run in its pane; that is tmux's shell, reading a
 * line whose one variable part -- the log path -- tmuxCommands() quotes.
 */
int pf_RunTmux(const std::vector<std::string>& argv);
