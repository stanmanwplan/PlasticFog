//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include <atomic>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>

#include "pf_Error.h"

/**
 * THE HEARTBEAT AND THE LIVENESS WINDOW, CHECKED
 * TOGETHER. The Register leaves out of a query every service whose last
 * heartbeat is older than its window (PF_LIVENESS_WINDOW_SECONDS, default 30,
 * [5, 3600]); a window under three heartbeats (PF_HEARTBEAT_SECONDS, default
 * 10, [1, 300]) leaves live services out of every short query -- exit 8, with
 * registry.liveness_excluded naming them. Each process decides it from the
 * two values its own environment gives, else the defaults, and says so ONCE:
 * a WARNING, configuration.heartbeat_window, never a refusal. A registrant
 * checks where it resolves its heartbeat period, the Register where it
 * resolves its window.
 */
inline bool pfHeartbeatWindowTooShort(long heartbeatSeconds, long windowSeconds)
{
    return windowSeconds < 3L * heartbeatSeconds;
}

/** Whole seconds from \p name, clamped to [lo, hi]; \p def when unset or not
 *  a number. Silent: the variable's owner logs its own warning for it. */
inline long pfEnvironmentSeconds(const char* name, long def, long lo, long hi)
{
    const char* const raw = std::getenv(name);
    if (raw == nullptr || raw[0] == '\0') return def;
    char* end = nullptr;
    const long parsed = std::strtol(raw, &end, 10);
    if (end == raw || (end != nullptr && *end != '\0')) return def;
    return parsed < lo ? lo : (parsed > hi ? hi : parsed);
}

/** The heartbeat period this process's environment gives (pf_Heartbeat's own
 *  default and range). */
inline long pfEnvironmentHeartbeatSeconds() { return pfEnvironmentSeconds("PF_HEARTBEAT_SECONDS", 10L, 1L, 300L); }

/** The liveness window this process's environment gives (the Register's own
 *  default and range). */
inline long pfEnvironmentLivenessWindowSeconds() { return pfEnvironmentSeconds("PF_LIVENESS_WINDOW_SECONDS", 30L, 5L, 3600L); }

/** The one warning, at most once per process. */
inline void pfWarnHeartbeatWindowOnce(long heartbeatSeconds, long windowSeconds)
{
    static std::atomic<bool> said{false};
    if (!pfHeartbeatWindowTooShort(heartbeatSeconds, windowSeconds)) return;
    if (said.exchange(true)) return;
    PF_LOG_WARNING_NATIVE(
        pf_ErrorCategory::Configuration,
        pf_ErrorCodes::ConfigurationHeartbeatWindow,
        "heartbeat_seconds=" << heartbeatSeconds
            << "; liveness_window_seconds=" << windowSeconds
            << "; minimum_window_seconds=" << 3L * heartbeatSeconds,
        "The liveness window is shorter than three heartbeats, so the Register can leave a live "
        "service out of a query (exit 8, registry.liveness_excluded); set PF_LIVENESS_WINDOW_SECONDS "
        "to at least three times PF_HEARTBEAT_SECONDS.");
}

class pf_Command;
class pf_Commands_Writer;

/**
 * Periodic liveness publication to the Register service.
 *
 * The V2 registry schema carries LAST_HEARTBEAT and STATUS columns and a
 * heartbeat "B" verb; with nothing publishing heartbeats a
 * dead-but-registered service would be indistinguishable from a live one and
 * LAST_HEARTBEAT would only ever hold its registration-time value. This class is the
 * producer half of that pair; pf_RegistryQueryHandler's freshness predicate is
 * the consumer half.
 *
 * THE WIRE FORMAT, read out of the parser rather than assumed
 * (pf_RegService_Commands_Listener.cpp, on_data_available(), and its dispatch
 * there): a heartbeat is a cmd_REGISTER command whose FIRST option has the
 * letter "B" and the service id in decimal as its value, parsed with
 * strtoull(..., 10). "B" is a NONE-state verb -- it must be the first
 * state-selecting option in the command -- so it comes first; the
 * announcement's fields follow it (below). The recipient is the Register
 * service id, exactly as for the registration publish this heartbeat follows.
 *
 * Five service mains share this one implementation. It REUSES the existing
 * registration Commands writer and creates no DDS entity of its own: a second
 * writer would appear in discovery as a second publisher for the same topic and
 * would have to be torn down on every shutdown path.
 *
 * THE HEARTBEAT CARRIES THE ADD. A registrant's ADD and its
 * heartbeats are samples of ONE instance of the registration writer
 * (recipient = the Register service), so once a heartbeat has gone out the
 * ADD is no longer in the writer's durable history, and a Register that
 * restarts -- and recreates its database -- is replayed heartbeats only.
 * Each heartbeat therefore carries what the ADD carries, as options at the
 * END of the "B" verb ("T" the type, then the ADD's other fields), all built
 * from the process's announcement (announceAs()), and the Register recreates
 * a row it does not hold from them (pf_RegistryQueryHandler::heartbeatUpsert).
 * A Register that predates them ignores the extra options.
 *
 * THE ANSWER TO A RE-ANNOUNCEMENT REQUEST. A Register
 * asks, once at its startup, every registrant to announce itself again: ONE
 * cmd_REGISTER on PF_COMMANDS to recipient 0 (no service has that id) whose
 * option "W" is the asking Register's id (App_Register_Service.cpp). The
 * heartbeat owns the one reader that hears it -- a listener-less reader on
 * PF_COMMANDS filtered to recipient 0, durable, so a request published before
 * it matched still arrives -- polls it in its own stop slices, and answers a
 * request from ITS Register with the ADD (registrationCommand()), on the
 * registration writer, saying so once (registry.reannounced) -- but not the
 * request of the first Register it hears, which is the one this service's own
 * ADD went to. The two are told apart by the DDS
 * publication that sent the request, never by comparing the Register's clock
 * with this host's; a restarted Register is a new writer, and is answered once
 * (pf_ReannounceGate.h, with its known limit). That reader is the heartbeat's
 * only DDS entity; stop() deletes it.
 */
class pf_Heartbeat
{
public:

    pf_Heartbeat();

    /** Joins the thread if start() is called and stop() is not. */
    ~pf_Heartbeat();

    pf_Heartbeat(const pf_Heartbeat&) = delete;
    pf_Heartbeat& operator=(const pf_Heartbeat&) = delete;

    /**
     * Starts publishing every intervalSeconds() until \p stopFlag_ptr becomes
     * non-zero or stop() is called. Call immediately after the service's own
     * cmd_REGISTER publish, so the row exists before the first heartbeat
     * addresses it.
     *
     * \p stopFlag_ptr is the main's g_StopRequested, so a SIGTERM stops the
     * heartbeat through the same flag that stops the main loop.
     *
     * Publishing nothing and returning is the correct behaviour for a null
     * writer; it is reported, not fatal.
     */
    void start(
        pf_Commands_Writer* commandsWriter_ptr,
        unsigned long long registerServiceId,
        unsigned long long thisServiceId,
        const std::atomic<int>* stopFlag_ptr);

    /**
     * Signals the thread and joins it. Idempotent, and safe to call when
     * start() is never called.
     *
     * MUST be called before the participant is deleted: the thread publishes
     * through a writer that the participant owns, so tearing the participant
     * down underneath a live heartbeat is a use-after-free. Every service main
     * calls it on the shutdown path immediately before deleteParticipant().
     *
     * The join is bounded by one slice plus one write. pf_Commands::publish()
     * blocks up to 60 s waiting for a matched subscriber, so the thread waits
     * for the matched reader ITSELF, in 100 ms slices with the stop flags read
     * between them, and calls publish() only once one is matched, so publish()'s
     * own 60 s wait returns at once; a stop during that wait ends the thread
     * within one slice. The sleep between heartbeats is sliced the same way,
     * so stopping while idle returns within about 100 ms.
     *
     * After the join, the re-announcement request's reader --
     * the one DDS entity the heartbeat owns -- is deleted here, so it too goes
     * before the participant does.
     */
    void stop();

    /**
     * The heartbeat period, from PF_HEARTBEAT_SECONDS, default 10, clamped to
     * [1, 300]. Resolved once per process and logged, so every service in a
     * constellation is judged on the same cadence and an out-of-range value is
     * visible rather than silently taking effect.
     *
     * The default is deliberately well inside PF_LIVENESS_WINDOW_SECONDS
     * (default 30), so a service has to miss three consecutive heartbeats
     * before a query stops seeing it.
     */
    static long intervalSeconds();

    /**
     * THE ANNOUNCEMENT -- what this service's ADD
     * carries, set ONCE by the service main before its ADD is published. One
     * process registers one service, so the announcement is the process's, as
     * intervalSeconds() is. The ADD (registrationCommand()) and every
     * heartbeat are built from it, so the two carry the same fields by
     * construction. \p commandsWriter_ptr is the registration writer the ADD
     * and the heartbeats go out on.
     */
    static void announceAs(
        unsigned long long serviceId,
        const std::string& serviceType,
        pf_Commands_Writer* commandsWriter_ptr);

    /**
     * The ADD, from the announcement: a new cmd_REGISTER carrying "A" the id,
     * "T" the type, then "H" the machine's hostname and "P"
     * the DDS transport address the participant advertises,
     * "tcp://<host>:<port>" -- each omitted when it cannot be read -- and
     * "V" the build stamp, the short commit of
     * pf_BuildStamp.h, always present. The caller hands it to a pf_Commands,
     * which owns it.
     */
    static pf_Command* registrationCommand();

private:

    void run();

    /** stop() is called, or the service's stop flag is set. */
    bool stopping() const;

    /** The re-announcement request's reader (pf_Heartbeat.cpp). */
    struct RequestReader;
    void openRequestReader();
    void answerReannounceRequests();
    void closeRequestReader();

    /**
    * DataReaders matched to the registration writer at the call
    * (the writer's PublicationMatchedStatus), without waiting; -1 when the
    * status cannot be read, so publish() reports that failure itself.
    */
    long matchedReaderCount() const;

    pf_Commands_Writer* m_CommandsWriter_ptr = nullptr;
    unsigned long long m_RegisterServiceId = 0ULL;
    unsigned long long m_ThisServiceId = 0ULL;
    const std::atomic<int>* m_StopFlag_ptr = nullptr;

    std::atomic<bool> m_Stop{ false };
    std::thread m_Thread;
    bool m_Started = false;

    std::unique_ptr<RequestReader> m_Request;
};
