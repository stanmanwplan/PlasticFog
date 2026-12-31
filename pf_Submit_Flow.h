//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include "pf_Clock.h"
#include <ace/Global_Macros.h>

#include <chrono>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#include "pf_Error.h"
#include "pf_SubmissionExit.h"   // the exit codes and the one mapping from a submission's outcome to its exit

/**
 * The generalized submission path for pf_App (design memo D6).
 *
 * Every invocation of pf_App but `pf_App --demo` (App.cpp's built-in
 * demonstration) is this path's. With --problem it runs this flow (--command
 * and --update have their own, below); with no arguments, or an option it does
 * not know, it prints its usage and exits 4:
 *
 *   pf_App --problem <file.json> [--source-root <dir>] [--wait <sec>]
 *          [--out <file>] [--dry-run]
 *
 * Flow: validate the pf.problem_definition.v1 document through
 * pf_ProblemInput_Manager -> translate placement queries onto the frozen
 * registry request protocol -> resolve them over DDS, waiting on a
 * pf_SyncGate -> project the committed snapshot into a pf_Graph through
 * pf_ProblemGraph_Builder with the campaign's CID/RT options -> refuse to
 * publish anything the current runtime cannot execute -> publish the
 * OVERALL_PROBLEM.
 *
 * Exit codes (memo D6):
 *   0  optimal, with no block of the root envelope substituted (Phase 2:
 *      submission accepted); feasible is 10
 *   2  infeasible or unbounded
 *   3  timed out waiting for results
 *   4  problem definition invalid, unsupported by this runtime, or bad usage
 *   5  placement unresolvable
 *   6  transport or publish error
 *   7  solver-reported error
 *   8  required services are not available (registry count enforcement failed
 *      under the liveness window)
 *   9  a service reported a structured failure that ended the solve
 *  10  a limit ended the solve: the envelope status is iteration_limit
 *      (execution.maxIterations) or time_limit (execution.timeLimitSeconds),
 *      and the envelope carries the incumbent, if there is one, and the bound
 *  11  completed degraded: optimal, with a block its master
 *      priced in place of its own service (the root envelope's
 *      substitutedBlocks); exit 0 is optimal with no block of the root
 *      envelope substituted -- a block a mid priced in
 *      place of one of its own children is listed there too, by the mid's
 *      answer, and counts
 *  12  halted: a command stopped the campaign -- a `stop`
 *      (cmd_HALT) at its root, which ended it with a final `halted` envelope
 *
 * 8 and 9 exist so that a script can BRANCH: a constellation
 * missing a subproblem service and a constellation whose subproblem service
 * died mid-solve would otherwise both reach the caller as exit 3, "timed out"
 * -- true of the symptom and useless as a diagnosis, because the two need
 * completely different operator responses.
 *
 * ---------------------------------------------------------------------------
 * THE CONTROL-PLANE INVOCATION
 * ---------------------------------------------------------------------------
 *
 *   pf_App --command <cmd.json> --against <topology.json>
 *          [--wait <sec>] [--out <file>]
 *
 * Flow: read the snapshot a previous --problem run wrote -> re-parse the
 * problem document EMBEDDED in it (no filesystem access; the referenced models
 * and data belong to the submitting run's source root) -> validateCommand
 * against that definition, including command.start_on_mid -> expandTargets,
 * honouring applyToChildren -> resolve node IDs to service IDs through the
 * snapshot's placements -> publish one recipient-keyed PF_COMMANDS per target
 * -> collect acknowledging PF_SERVICE_STATUS records until --wait expires.
 *
 * EXIT MAPPING. The submission codes above are REUSED rather than given a
 * second vocabulary, because a script that branches on pf_App's exit status
 * should not have to know which mode produced it:
 *
 *   0  every target acknowledged -- or the verb has no acknowledgement in this
 *      runtime (start, stop, halt: see below) and the publish succeeded
 *   3  acknowledgement timeout: the command went out, and at least one target
 *      did not answer within --wait. Distinct from 9: nothing said no, nothing
 *      said yes
 *   4  the command document is invalid, is invalid AGAINST the topology
 *      (command.node_ref, command.start_on_mid), names a node with no resolved
 *      placement, or the invocation itself is malformed. The validation report
 *      is printed. Nothing is published: this is decided before a DDS
 *      participant exists
 *   6  transport error -- the participant, the writer or the DataReaders could not
 *      be created, or a publish failed
 *   9  a target answered with a structured failure instead of an
 *      acknowledgement (ruling P4's vocabulary, reused)
 *
 * VERBS WITHOUT AN ACKNOWLEDGEMENT. pause and resume report themselves on
 * PF_SERVICE_STATUS, and request_results answers with an envelope. start, stop
 * and halt carry no lifecycle report, so for those three
 * exit 0 confirms that the command is PUBLISHED, not that it took effect.
 * The distinction is printed at the point it matters rather than left for the
 * reader to infer from an exit code.
 */
namespace pf_Submit_Flow
{
    // The exit codes (enum ExitCode) and the mapping from a submission's outcome to its exit are pf_SubmissionExit.h's,
    // included above: the conductor reads a run whose pf_App ended on a signal by the same mapping.

    /**
     * Runs the generalized submission. Returns a process exit code from the
     * table of pf_SubmissionExit.h. Never throws; CORBA and standard exceptions are converted
     * to exit_Transport.
     */
    int run(int argc, ACE_TCHAR* argv[]);

    /**
     * Mints a campaign correlation ID (memo D1.1):
     *
     *   <problemId>@r<revision>.<contentHash[0..11]>-<appServiceId>.<submission>
     *
     * The leading component is deterministic so logs and regression output are
     * greppable across runs. The last field is the submission
     * token, so two processes that submit one definition under one application
     * id mint two ids (a per-process counter would be 1 in
     * every process). pf_Results_MakeCorrelationId is the rule.
     */
    std::string makeCorrelationId(
        const std::string& problemId,
        unsigned long long revision,
        const std::string& contentHash,
        unsigned long long appServiceId,
        const std::string& submission);

    /**
     * THE WINDOW AN UPDATE STAMPS on
     * the masters it republishes, from the window its snapshot recorded: the
     * snapshot's seconds where the submission took them from its --wait
     * ("argument"), else the updated document's own (so an update that
     * changes execution.results.waitSeconds applies it). A snapshot that
     * records none leaves the document's.
     *
     * AN UPDATE THAT CHANGES THE WINDOW
     * APPLIES IT. Where the updated document's window differs from the
     * previous document's (the one the snapshot embeds), the updated
     * document's is stamped whatever the snapshot's source, and the update's
     * snapshot records `document`; where the two are equal the rule above
     * stands and the recorded source is carried over. \p stampedSource, when
     * given, receives the source the update's snapshot records.
     */
    inline long updateStampedWindow(
        const std::string& recordedSource, unsigned long long recordedSeconds, long documentSeconds,
        long previousDocumentSeconds, std::string* stampedSource = nullptr)
    {
        const bool fromArgument = recordedSource == "argument" && documentSeconds == previousDocumentSeconds;
        if (stampedSource != nullptr) *stampedSource = fromArgument ? "argument" : "document";
        return fromArgument ? static_cast<long>(recordedSeconds) : documentSeconds;
    }

    /**
     * The window the PREVIOUS revision's masters carry,
     * for the republish comparison: the one the snapshot recorded, else the
     * previous document's.
     */
    inline long previousStampedWindow(
        const std::string& recordedSource, unsigned long long recordedSeconds, long previousDocumentSeconds)
    {
        return recordedSource.empty() ? previousDocumentSeconds : static_cast<long>(recordedSeconds);
    }


    /**
     * THE EXIT WHEN AN OUTPUT FILE COULD NOT BE WRITTEN: an exit 0 becomes
     * exit_OutputNotWritten; any other exit stands.
     */
    inline int exitWithOutputs(int exitCode, bool everyOutputWritten)
    {
        return (exitCode == exit_Ok && !everyOutputWritten) ? static_cast<int>(exit_OutputNotWritten)
                                                            : exitCode;
    }

    /**
     * The console's line before the exit when output files that were asked
     * for could not be written: each file by name, and the exit it takes.
     * Empty when every file is written.
     */
    inline std::string outputsNotWrittenLine(const std::vector<std::string>& notWritten, int exitCode)
    {
        if (notWritten.empty()) return std::string();
        std::string line = "ERROR: not written:";
        for (std::size_t i = 0U; i < notWritten.size(); ++i)
        {
            line += (i == 0U ? " '" : ", '") + notWritten[i] + "'";
        }
        line += "; exit " + std::to_string(exitCode) + "\n";
        return line;
    }

    /**
     * The detail of client.completed_degraded:
     * the campaign, its status, the exit it takes, how many blocks the root
     * envelope lists as substituted and how many it shed, then the blocks as
     * <service>/<cause>, at most 16, then +<n>.
     */
    inline std::string completedDegradedDetail(
        const std::string& correlationId, const std::string& status, int exitCode,
        std::size_t substituted, std::size_t truncated, const std::vector<std::string>& blocks)
    {
        std::string detail = "correlation_id=" + correlationId + "; status=" + status
            + "; exit=" + std::to_string(exitCode) + "; substituted=" + std::to_string(substituted)
            + "; truncated=" + std::to_string(truncated) + "; blocks=";
        const std::size_t shown = blocks.size() < 16U ? blocks.size() : 16U;
        for (std::size_t i = 0U; i < shown; ++i)
        {
            if (i > 0U) detail += ",";
            detail += blocks[i];
        }
        if (blocks.size() > shown) detail += ",+" + std::to_string(blocks.size() - shown);
        if (blocks.empty()) detail += "-";
        return detail;
    }

    /**
     * The detail of
     * client.services_unavailable: how many types fell short, how many
     * services they asked for and how many were found, how many the Register
     * says it left out for their heartbeat, the window, the wait.
     */
    inline std::string servicesUnavailableDetail(
        std::size_t types, unsigned long long requested, unsigned long long available,
        unsigned long long livenessExcluded, long windowSeconds, long waitedSeconds)
    {
        return "types=" + std::to_string(types) + "; requested=" + std::to_string(requested)
            + "; available=" + std::to_string(available)
            + "; liveness_excluded=" + std::to_string(livenessExcluded)
            + "; window_seconds=" + std::to_string(windowSeconds)
            + "; waited_seconds=" + std::to_string(waitedSeconds);
    }

    /**
     * The detail of the Register reply's
     * transport.timeout: its base fields, then the phase and the
     * wait measured, at the END.
     */
    inline std::string registryReplyTimeoutDetail(
        unsigned long long registryServiceId, long timeoutSeconds, long long waitedMs)
    {
        return "registry_service_id=" + std::to_string(registryServiceId)
            + "; timeout_seconds=" + std::to_string(timeoutSeconds)
            + "; phase=registry_reply; waited_ms=" + std::to_string(waitedMs);
    }

    /**
     * The detail of
     * command.not_acknowledged: `command_id; verb; targets; acknowledged;
     * unacknowledged=<node/service,...>; waited_ms; correlation_id`.
     */
    inline std::string commandNotAcknowledgedDetail(
        const std::string& commandId,
        const std::string& verb,
        std::size_t targets,
        std::size_t acknowledged,
        const std::string& unacknowledged,
        long long waitedMs,
        const std::string& correlationId)
    {
        return "command_id=" + commandId
            + "; verb=" + verb
            + "; targets=" + std::to_string(targets)
            + "; acknowledged=" + std::to_string(acknowledged)
            + "; unacknowledged=" + (unacknowledged.empty() ? std::string("-") : unacknowledged)
            + "; waited_ms=" + std::to_string(waitedMs)
            + "; correlation_id=" + (correlationId.empty() ? std::string("-") : correlationId);
    }

    /**
     * THE CLIENT'S ONE MATCH WAIT.
     * The command path and the submission each wait
     * for their round trip to be matched before publishing; both wait
     * here, polling \p probe every 2 ms (the submission's interval: a 20 ms
     * poll measured +20 ms on every publish whose first look came a moment
     * early) until it answers Matched or Abandon, or \p bound passes. Each
     * caller keeps its own bound (the command's --wait; the submission's
     * results window up to the DDS match wait) and its own records. Returns
     * the last answer -- Pending at the bound -- and the time waited in
     * \p waitedMs.
     */
    enum class MatchProbe { Pending, Matched, Abandon };

    inline MatchProbe waitForMatch(
        std::chrono::seconds bound, const std::function<MatchProbe()>& probe, long long& waitedMs)
    {
        const pf_RawClock::time_point start = pf_RawClock::now();
        const pf_RawClock::time_point deadline = start + bound;
        MatchProbe answer = MatchProbe::Pending;
        for (;;)
        {
            answer = probe();
            if (answer != MatchProbe::Pending) break;
            if (pf_RawClock::now() >= deadline) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        waitedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            pf_RawClock::now() - start).count();
        return answer;
    }
}
