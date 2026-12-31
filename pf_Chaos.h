//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include <string>

/**
 * THE CHAOS MODE.
 *
 * A seam that reproduces once in thirteen runs cannot be regression-tested; a
 * seam with a knob can. Each fault widens ONE seam's window on purpose, so a
 * lane can assert the named outcome the product must produce inside it. The
 * faults live in the product, one guarded statement per fault, because the
 * harness cannot reach a seam.
 *
 *   PF_CHAOS=<fault>[:<arg>][,<fault>[:<arg>]...]
 *
 * A fault either REQUIRES a positive integer argument (delay_terminal_event_ms,
 * fail_module_publish and corrupt_map among them), REQUIRES one of a named set
 * of words (reject_graph), or takes NONE (a flag, such as
 * client_depart_after_campaign). The table in pf_Chaos.cpp says
 * which; an argument given to a flag is refused exactly as a missing one is
 * refused for the others. corrupt_map accepts a `:once` suffix after its
 * integer, and reject_graph after its word.
 *
 * READ ONCE. readEnvironmentOnce() is called on the main thread before any
 * other thread exists -- in each service main where it creates its
 * participant, at the top of pf_App's main, and at the top of a test binary's
 * main() -- and fills the one object instance() returns. Nothing writes it
 * afterwards, so every thread reads an immutable struct.
 *
 * ABSENT MEANS NOTHING DIFFERS. Every field is 0 when PF_CHAOS is unset or
 * empty, and every site guards with `if (chaos.<field>)`, so the unset code
 * path runs as if the chaos mode did not exist.
 *
 * REFUSED, NEVER IGNORED. A fault this build does not define, a fault named
 * twice, an empty token, and an argument that is not a positive unsigned
 * integer where one is required, and ANY argument given to a fault that
 * takes none, are refused at process start with ONE stderr
 * line beginning `chaos.invalid_spec:` that names the offending token; the
 * process then exits with its own usage-error code. A knob that silently does
 * nothing is the one behaviour this design forbids -- which is also why an
 * argument of 0 is refused: the field would read as "off".
 *
 * APPLIED OUT LOUD. A fault that fires calls applied(), which writes ONE line,
 * `chaos=<fault> applied arg=<n>`, on the process's stderr, so the lane that
 * set the knob can assert that it fired. A flag fault logs arg=0, so one
 * pattern reads every fault.
 *
 * THE DISCIPLINE. A knob goes on the shell line of a measurement or in a
 * registered lane's own command (its runner's --chaos option or the ctest
 * ENVIRONMENT property), never exported. The reference lanes and the ladder
 * never set it. docs/design/chaos_mode.md is the record.
 *
 * THE FAULTS THIS BUILD DEFINES (any other name is refused like any unknown
 * name):
 *
 *   delay_terminal_event_ms:<n>  the RMP's campaign thread sleeps n ms before
 *                                raising its price-path terminal event
 *   delay_match_ms:<n>           the supervisor probe creates its status
 *                                READER n ms after its writer; and
 *                                pf_App --command creates
 *                                its RETURN readers -- the status reader and,
 *                                for request_results, the results reader --
 *                                n ms after its commands writer, the target's
 *                                acknowledgement association made late
 *   hold_callback_ms:<n>         a DDS callback that reaches a main-owned
 *                                object through a pf_Shared slot sleeps n ms
 *                                right after its one load() (the RMP's
 *                                child-status arrival hook)
 *   delay_module_adoption_ms:<n> a leaf or an RMP sleeps n ms BEFORE it adopts
 *                                an arriving module -- at the head of its
 *                                manager's manage(), ahead of the campaign
 *                                boundary's watermark reset (one site per
 *                                binary, the leaf's and the RMP's)
 *   drop_first_price_samples:<n> a price child (a leaf, or a mid's upward
 *                                face: the same pf_ReducedCosts_Listener)
 *                                ignores the first n PRICES it receives after
 *                                each adoption (a request for its model or for
 *                                a point's confirmation is not a price and
 *                                passes) -- samples lost
 *                                after an adoption, without the transport (the
 *                                count restarts where the campaign boundary
 *                                resets the watermarks)
 *   client_depart_after_campaign pf_App (the submit flow) deletes its
 *                                participant the instant its final envelope
 *                                arrives -- as soon as waitForFinal() returns
 *                                with it, before the results document, the
 *                                snapshot and every other post-processing
 *                                step, none of which reads DDS (a flag: it
 *                                takes no argument)
 *
 * THE OVERALL-PROBLEM SERVICE'S KNOBS (the `ovr` target; each fires on
 * the thread that distributes a submission, and each logs applied()):
 *   reject_graph:missing_mid_master  the hierarchy check after the staging
 *                                walk reports a mid whose master half is
 *                                missing, on an intact graph, so that
 *                                branch's NACK is published (every sample
 *                                while set, or with `:once` the first sample
 *                                it rejects only)
 *   reject_graph:unmatched_begin  the first `#@end_constraints` line of the
 *                                received graph map text is removed before
 *                                the map reader runs (the map carries every
 *                                model's source verbatim), so the staging
 *                                plan reports its master's region as an
 *                                unmatched #@begin_constraints and the
 *                                distribution's UnmatchedBegin branch is
 *                                taken (every sample while set, or with
 *                                `:once` the first sample it applies to only)
 *   fail_module_publish:<n>      the n-th module write of the process, counted
 *                                in distribution order from 1 over RMP and
 *                                subproblem modules alike, is not made and
 *                                returns a failure (once). The order
 *                                is the walk's: within a master its children
 *                                first, then the master itself, deepest
 *                                master first -- on a one-master two-leaf
 *                                graph n=1 and n=2 are the leaves' subproblem
 *                                modules and n=3 is the root's RMP module
 *   corrupt_map:<line>[:once]    line <line> (1-based) of the received graph
 *                                map text is replaced by a bare `@es` before
 *                                the map reader runs; every sample, or
 *                                the first sample only with `:once`
 *
 * THE LEAF'S KNOB:
 *   setup_fail                   a LEAF (pf_SubService) refuses the setup of
 *                                every module it receives: at its
 *                                setup_successful guard, inside the guard's
 *                                first-cause capture, it logs ONE named cause
 *                                (compile.failed, `chaos=setup_fail;
 *                                site=setup_guard`) and returns false without
 *                                preparing the module -- a leaf-only setup
 *                                failure the deep review cannot see, so the
 *                                leaf's correlated rejection can be asserted
 *                                (a flag; only the leaf's guard reads it)
 *
 * THE APPLICATION'S KNOB:
 *   delay_results_reader_ms:<n>  pf_App (the submit flow) creates its
 *                                OVERALL_RESULTS reader n ms late, on a thread
 *                                of its own, instead of before anything is
 *                                published -- the association race in which
 *                                the root's envelope is published before the
 *                                application's results reader is matched,
 *                                made wide; the submit flow's match
 *                                wait is what keeps the submission from
 *                                going out before that reader is matched
 *
 * THE LEAF'S END AT ITS FIRST REPLY:
 *   exit_on_price                a price LEAF (pf_SubService) ends its process (exit 9) as it is about to publish
 *                                its first cost reply: a child lost in the exchange that asked it to price
 *
 * THE LEAF'S PER-REPLY KNOB:
 *   delay_price_reply_ms:<n>     a price LEAF (pf_SubService) sleeps n ms
 *                                before it publishes EACH cost reply -- at
 *                                the reply's publish site in
 *                                pf_SubprobService_Solver_Manager, after the
 *                                reply is built and before the write -- so a
 *                                fault from outside (a SIGKILL, a SIGSTOP, a
 *                                cable) can be placed INSIDE a round, between
 *                                a request and its reply. The mid's upward
 *                                face has no such site; the RMP accepts the
 *                                name and never applies it. The leaf also
 *                                sleeps before EACH cut reply on the
 *                                resource path -- the same knob at the
 *                                cut's publish site, so a SIGKILL can be
 *                                placed inside a resource round, which is
 *                                about 1 ms long otherwise
 *
 * THE DYING CHILD:
 *   exit_on_confirm              a price LEAF (pf_SubService) ends its process
 *                                (status 9) on the first CONFIRM request it
 *                                receives, before it answers: a child that
 *                                dies in the exchanges before the first
 *                                pricing round. Its parent's wait ends when
 *                                the child is marked lost, not at its deadline.
 *
 * THE LYING CHILD:
 *   lie_ready_without_reply      a price LEAF (pf_SubService) adopts and says so
 *                                (state.module_adopted goes out as always) and
 *                                then withholds EVERY cost reply: at the reply's
 *                                publish site the reply is built, logged
 *                                applied (its iteration) and NOT written. The
 *                                master's reply limit (transport.timeout) must
 *                                still bound it -- the liar is alive, so the
 *                                liveliness lease never fires -- and the
 *                                Substitute policy's round-skip must follow
 *                                (a flag: it takes no argument)
 *
 * THE TERMINAL-ROUND FAILURE:
 *   fail_reply_at_round:<r>      a price LEAF (pf_SubService) REPORTS A SOLVER
 *                                FAILURE instead of its r-th cost reply --
 *                                counting the price exchanges it answers,
 *                                never a rider's -- by the path a real
 *                                failure takes: the solve's own verdict is
 *                                replaced before the failure branch reads it,
 *                                so the status record solver.invalid_result
 *                                goes out at the request's iteration and the
 *                                machine resets to idle (st_NONE) exactly as
 *                                it does for a real failure; the leaf then
 *                                answers nothing until its next setup, which
 *                                is a real failure's own behaviour. The
 *                                master routes the record as it routes a real
 *                                one (outcome=reported_failure_routed) and
 *                                the policy resolves the block. A value below
 *                                1 is refused as every count is
 *
 * THE DROPPED RIDER REPLY:
 *   drop_rider_reply             a price LEAF (pf_SubService) DROPS the first
 *                                certify-rider reply it would publish -- at the
 *                                reply's publish site the reply is built,
 *                                logged applied with its iteration and not
 *                                written -- and answers every later request,
 *                                rider or not, normally: the stall hook's
 *                                `<id>:1` shape as a chaos flag on one launch
 *                                line. The master's rider deadline expires
 *                                once, the rider is re-issued, the re-issue is
 *                                answered and the claim settles (a flag: it
 *                                takes no argument)
 *
 * THE RIDER'S CANDIDATE FAILED:
 *   fail_rider_candidate         a price LEAF (pf_SubService) turns the
 *                                candidate solve of EVERY request that
 *                                carries a certify rider into a failed
 *                                one -- where the solve's verdict is first
 *                                read, the engine's answer is discarded and
 *                                the failure fields name the flag -- so what
 *                                a rider does about a candidate engine that
 *                                failed can be asserted from a lane: the
 *                                certifier is still owed its solve, and its
 *                                answer is the reply. A request with no
 *                                rider is untouched (a flag: it takes no
 *                                argument)
 *
 * THE CHANNEL A SERVICE ANSWERS OR IS CONTROLLED ON COULD NOT BE SET UP:
 *   fail_channel_setup           the OverallProblem service (pf_OvrService)
 *                                reads the setup of its STATUS WRITER as
 *                                failed, and an RMP service
 *                                (pf_RmpService) the setup of its
 *                                CONTROL-COMMANDS READER, each where the
 *                                setup's result is first read -- so what a
 *                                service does without the channel every
 *                                answer it owes goes out on, or every
 *                                pause, stop and abandon reaches it on,
 *                                can be asserted from a lane: it names
 *                                the failure, does not register and ends
 *                                itself (a flag: it takes no argument)
 */
class pf_Chaos
{
public:
    unsigned long delay_terminal_event_ms = 0;
    unsigned long delay_match_ms = 0;
    unsigned long hold_callback_ms = 0;
    unsigned long delay_module_adoption_ms = 0;
    unsigned long drop_first_price_samples = 0;
    bool client_depart_after_campaign = false;
    std::string reject_graph;
    bool reject_graph_once = false;   // reject_graph:<word>:once
    unsigned long fail_module_publish = 0;
    unsigned long corrupt_map = 0;
    bool corrupt_map_once = false;
    bool setup_fail = false;   // the leaf's setup guard
    unsigned long delay_results_reader_ms = 0;   // the application's results reader
    unsigned long delay_price_reply_ms = 0;   // a price leaf's sleep before each cost reply
    bool exit_on_price = false;   // a price leaf ends its process as it is about to publish its first cost reply
    bool lie_ready_without_reply = false;   // a price leaf adopts, says so, and never replies
    bool exit_on_confirm = false;   // a price leaf ends its process on its first confirmation request
    unsigned long fail_reply_at_round = 0;   // a price leaf reports a solver failure instead of its r-th cost reply
    bool drop_rider_reply = false;   // a price leaf drops its first certify-rider reply, then answers
    bool fail_rider_candidate = false;   // a price leaf's candidate solve fails on every certify rider
    bool fail_channel_setup = false;   // the distributor's status writer / a master's commands reader reads as not set up

    /** The process's one chaos configuration; all zero until read, and after
     *  a read of an absent variable. */
    static const pf_Chaos& instance();

    /**
     * Reads PF_CHAOS into instance(), once per process; a second call returns
     * the first call's verdict without reading again. Returns false after
     * printing the `chaos.invalid_spec:` line; the caller exits with its own
     * usage-error code. Must run before any other thread exists.
     */
    static bool readEnvironmentOnce();

    /**
     * The parser, free of the environment so the unit test can drive it.
     * \p spec may be null or empty (no fault). On refusal returns false with
     * the whole stderr line, `chaos.invalid_spec: ...`, in \p refusal and
     * leaves \p out untouched.
     */
    static bool parse(const char* spec, pf_Chaos& out, std::string& refusal);

    /** The one line a fault logs when it fires. */
    static void applied(const char* fault, unsigned long argument);

    /** The same line for a fault whose argument is a word (reject_graph). */
    static void applied(const char* fault, const std::string& argument);

    /**
     * reject_graph:unmatched_begin's one statement. When the
     * word is set, removes the first line of \p completeGraph that reads
     * exactly `#@end_constraints`, logs applied(), and returns true; else
     * leaves the text alone and returns false (a map with no such line says
     * `NOT applied` on stderr).
     */
    static bool applyUnmatchedBegin(std::string& completeGraph);
};
