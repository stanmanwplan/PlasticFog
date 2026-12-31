//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_SubmissionExit.h -- THE EXIT CODES OF pf_App AND THE ONE MAPPING FROM A SUBMISSION'S OUTCOME TO ITS EXIT. DDS-free,
// so that two readers apply one rule: pf_App as it leaves (pf_Submit_Flow.cpp), and the conductor where pf_App ended on
// a signal after it wrote its results document (pf_Conductor.cpp), which reads the same facts off that document.

#pragma once

#include <string>

namespace pf_Submit_Flow
{
    enum ExitCode
    {
        exit_Ok = 0,
        exit_Infeasible = 2,
        exit_ResultsTimeout = 3,
        exit_InvalidProblem = 4,
        exit_PlacementUnresolved = 5,
        exit_Transport = 6,
        exit_SolverError = 7,

        /**
         * The registry could not supply the required number of live services
         * of some type. Distinct from exit_PlacementUnresolved (5), which
         * means the problem definition itself could not be translated into
         * queries at all: 8 means the queries were well-formed and the
         * services are simply not there.
         */
        exit_ServicesUnavailable = 8,

        /**
         * A PF_SERVICE_STATUS record or a results envelope named a structured
         * service failure that terminated the solve -- the Abort policy's
         * outcome (design memo DESIGN_FAILURE_POLICY.md ruling P4), or an
         * OverallProblem NACK. Distinct from exit_ResultsTimeout (3): the
         * framework knows what went wrong and said so.
         */
        exit_ServiceFailure = 9,

        /**
         * The solve ENDED, on a limit the document set: the
         * envelope arrived and its status is iteration_limit or time_limit.
         * Distinct from exit_ResultsTimeout (3), which means no envelope
         * arrived at all -- a limit that is reached and reported is an
         * answer, and a script must be able to tell it from a hang. A
         * halted solve has its own code, exit_Halted (12).
         */
        exit_LimitReached = 10,

        /**
         * The solve ENDED `feasible`: an
         * incumbent nothing proved optimal (the resource loop's stall, the
         * price path's AlpsExitStatusFeasible). Exit 0 beside Optimal would let
         * a script branching on the exit code believe an unproven answer. It
         * shares 10 with the limits deliberately: each is an answer that
         * arrived and is not a proof, and the status field says which.
         */
        exit_Feasible = 10,

        /**
         * COMPLETED
         * DEGRADED: the envelope is `optimal` and its pricing provenance lists
         * a block its master priced in place of its own service
         * (substitutedBlocks non-empty, or substitutionsTruncated above 0),
         * whatever the cause -- `paused` included. It takes the place of an
         * exit 0 only: feasible and the limits keep 10, an error 7 or 9, a
         * local placement (localBlocks) and a block that is only degraded
         * (degradedBlocks) keep 0. A block a mid priced in place of one of its
         * own children is in the root envelope's list
         * and exits 11 the same way. The stderr record
         * client.completed_degraded names the blocks.
         */
        exit_CompletedDegraded = 11,

        /**
         * HALTED: a command
         * stopped the campaign -- a `stop` (cmd_HALT on the wire) at its root,
         * which ended it with ONE final `halted` envelope: an answer, kept
         * apart from exit 3's lost envelope.
         */
        exit_Halted = 12,

        /**
         * THE SUBMISSION GATE (pf.gate.results_match_wait_s, pf_Config.h): a
         * leg of the submission's probe stayed unmatched through the gate's wait,
         * the DataReader's re-creation and the named service's restart:
         * transport.results_unmatched, which names it. Exit 6 stays the
         * compile-time probe's (the key at 0).
         */
        exit_ResultsUnmatched = 13,

        /**
         * AN OUTPUT FILE THAT IS ASKED FOR CANNOT BE WRITTEN: the results
         * document or the topology snapshot of a submission, the snapshot or
         * the definition an update writes, the results document a command
         * appends to. It takes the place of an exit 0 only (exitWithOutputs()):
         * every other exit says what became of the campaign, the update or the
         * command, and stands. What is done is done -- the answer arrived,
         * the update is distributed, the command is published -- and the
         * file that is to record it is not there, or is the one from before.
         */
        exit_OutputNotWritten = 14,
    };

    /**
     * WHAT AN EXIT OF pf_App MEANS, in the words of the release notes' table of the application's exit codes: the
     * reason a front end prints beside a run that did not end with 0. Empty for a number that is not one of pf_App's
     * codes (a signal's or a launcher's).
     */
    inline const char* exitMeaning(int code)
    {
        switch (code)
        {
        case exit_Ok: return "optimal, with no block of the answer substituted";
        case exit_Infeasible: return "infeasible or unbounded";
        case exit_ResultsTimeout: return "no result arrived within the results window";
        case exit_InvalidProblem: return "the problem definition is invalid or unsupported, or the command line is wrong";
        case exit_PlacementUnresolved: return "a placement could not be resolved";
        case exit_Transport: return "a transport or publish error";
        case exit_SolverError: return "a solver reported an error, or the search stopped without a conclusion (unknown)";
        case exit_ServicesUnavailable: return "the services the definition needs are not available";
        case exit_ServiceFailure: return "a service reported a failure that ended the solve";
        case exit_Feasible:
            return "the solve ended without a proof: feasible, or a limit (time_limit, iteration_limit) with its point and bound";
        case exit_CompletedDegraded: return "optimal, with a substituted block";
        case exit_Halted: return "halted: a stop command ended the campaign";
        case exit_ResultsUnmatched: return "the submission's own check of its connections to the services stayed unmatched";
        case exit_OutputNotWritten: return "the work is done and a file that records it could not be written; in place of 0 only";
        default: return "";
        }
    }

    /**
     * THE EXIT OF A COMPLETED CAMPAIGN: the
     * status's own exit, except that an exit 0 whose final root envelope is
     * not distributed becomes exit_CompletedDegraded. Nothing else moves.
     */
    inline int completedCampaignExit(int statusExit, bool pricingDistributed)
    {
        return (statusExit == exit_Ok && !pricingDistributed) ? static_cast<int>(exit_CompletedDegraded)
                                                              : statusExit;
    }

    /**
     * THE EXIT A TERMINAL STATUS STANDS FOR, by its word (pf_SolveStatusToString's): optimal 0, feasible and the two
     * limits 10, infeasible and unbounded 2, halted 12, anything else (error, unknown) 7.
     */
    inline int exitForStatusWord(const std::string& status)
    {
        if (status == "optimal") return exit_Ok;
        if (status == "feasible") return exit_Feasible;
        if (status == "time_limit" || status == "iteration_limit") return exit_LimitReached;
        if (status == "infeasible" || status == "unbounded") return exit_Infeasible;
        if (status == "halted") return exit_Halted;
        return exit_SolverError;
    }

    /**
     * THE EXIT OF A SUBMISSION, from what it heard, in this order: a submission the root rejected before any result
     * (a NACK; the results document's `rejected`) is 9; one whose final envelope did not arrive (the document's
     * `final` false, no `overall`) is 3; a final envelope that names a service error is 9; otherwise its status's exit
     * (\p statusExit, exitForStatusWord's), an exit 0 whose pricing is not distributed becoming 11
     * (completedCampaignExit).
     */
    inline int submissionExit(bool rejected, bool finalArrived, bool envelopeServiceErrors, int statusExit,
                              bool pricingDistributed)
    {
        if (rejected) return exit_ServiceFailure;
        if (!finalArrived) return exit_ResultsTimeout;
        if (envelopeServiceErrors) return exit_ServiceFailure;
        return completedCampaignExit(statusExit, pricingDistributed);
    }
}
