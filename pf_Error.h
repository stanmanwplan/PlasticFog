//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#ifndef PF_ERROR_H
#define PF_ERROR_H

#include <cctype>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <exception>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <utility>

// The error model is intentionally independent of OpenDDS, ACE, TAO,
// COIN-OR, SQLite, and any future TAL backend. Adapter/native error data is
// retained as context, while callers reason about stable RFF categories and
// codes.
//
// Conventions:
//   * Use PF_LOG_* when the current function can continue.
//   * Use PF_RETURN_ERROR* when the current API already has a failure return.
//   * Use PF_FAIL_FAST* only at a legacy boundary that cannot safely recover
//     and cannot yet propagate pf_Status/pf_Result.
//   * Put module/service/correlation/state values in PF_ERROR_CONTEXT() rather
//     than embedding them in a message or native-detail string.
//   * native_detail is retained as raw adapter/library evidence. Existing
//     key=value segments are also copied into the JSON "details" object on a
//     best-effort basis so current call sites remain queryable.
//   * Use pf_ErrorContextScope at an operation boundary to inherit context
//     (especially correlation_id) through nested calls on the same thread.
//   * A propagated pf_Error may carry a cause chain. Log once at the service
//     boundary when practical instead of emitting an unrelated record at
//     every layer.
enum class pf_ErrorSeverity
{
    Debug,
    Info,
    Warning,
    Error,
    Fatal
};

enum class pf_ErrorCategory
{
    General,
    Configuration,
    Validation,
    State,
    Transport,
    Data,
    Persistence,
    FileSystem,
    Compile,
    Solver,
    Internal
};

namespace pf_ErrorCodes
{
    inline constexpr const char* GeneralFailure = "general.failure";
    inline constexpr const char* InvalidConfiguration = "configuration.invalid";
    // The liveness window under three heartbeats,
    // a WARNING once per process (pf_Heartbeat.h, pfWarnHeartbeatWindowOnce()):
    // a registrant where it resolves its heartbeat period, the Register at its
    // first query; each judges from the two values of its own environment.
    inline constexpr const char* ConfigurationHeartbeatWindow = "configuration.heartbeat_window";
    // A Substitute policy requested for a MID child, refused at
    // resolve time; the child is aborted instead (pf_FailurePolicy.h).
    inline constexpr const char* MidChildPolicyInvalid = "configuration.mid_child_policy_invalid";
    inline constexpr const char* InvalidArgument = "validation.invalid_argument";
    inline constexpr const char* InvalidData = "validation.invalid_data";
    inline constexpr const char* DuplicateData = "validation.duplicate_data";
    inline constexpr const char* ParseFailed = "data.parse_failed";
    inline constexpr const char* MappingFailed = "data.mapping_failed";
    inline constexpr const char* LookupFailed = "data.lookup_failed";
    // The overall-problem service's graph-map reader threw on,
    // or reported a failure for, a submitted graph. A NACK, category
    // validation, scope overall, correlated when the map yields its CID; the
    // detail carries the map reader's own message. The service lives on.
    inline constexpr const char* GraphReconstructFailed = "graph.reconstruct_failed";
    inline constexpr const char* InvalidState = "state.invalid";
    inline constexpr const char* CommandRejected = "state.command_rejected";
    inline constexpr const char* UnsupportedOperation = "state.unsupported_operation";

    // Control-plane lifecycle. These are STATE reports, not failures: a
    // paused node is doing exactly what it is told to do. They travel on
    // PF_SERVICE_STATUS with category "State" so a collector can tell a
    // deliberate pause from a subproblem that has gone silent -- which is the
    // whole point of answering a pricing request with one of these instead of
    // letting the RMP's reply deadline expire and calling it a timeout.
    inline constexpr const char* SubproblemPaused = "state.subproblem_paused";
    inline constexpr const char* SubproblemResumed = "state.subproblem_resumed";
    inline constexpr const char* RmpPaused = "state.rmp_paused";
    inline constexpr const char* RmpResumed = "state.rmp_resumed";
    // A STOPPED node's report, on the same channel
    // and in the same category as a pause's -- a stop is a command an operator
    // gave, not a failure. A leaf a stop halted inside a campaign answers every
    // request of that campaign with SubproblemStopped (and says it once at
    // iteration 0); a mid says it on both faces, RmpStopped as well. Its parent
    // maps SubproblemStopped to pf_NoSolutionCause::Stopped and applies the
    // stopped child's policy. state.command_rejected stays the code of a
    // refused command (and the parent's own record of the cause).
    inline constexpr const char* SubproblemStopped = "state.subproblem_stopped";
    inline constexpr const char* RmpStopped = "state.rmp_stopped";
    // A patch applied: a master's record (it reads
    // the target's reply limit, holds its own keys, and relays the target's
    // own keys to it) and a leaf's (its engine limit), each ONE record under
    // the command's correlation, saying what is applied and that it applies
    // from the next wait (the next solve at a leaf). A patch pauses nothing.
    inline constexpr const char* RmpPatched = "state.rmp_patched";
    inline constexpr const char* SubproblemPatched = "state.subproblem_patched";

    // THE READINESS BARRIER (docs/design/readiness_barrier.md).
    // A child reports that it adopted a module -- one PF_SERVICE_STATUS record
    // where it adopts, detail pf_ReadinessTable::formatDetail() -- and a master
    // logs how its wait for every child of a campaign ended (on its own stream
    // only, never on the wire). Both are STATE, not failures: a master that
    // waits for its children is doing what it is built to do.
    inline constexpr const char* StateModuleAdopted = "state.module_adopted";
    inline constexpr const char* StateChildrenReady = "state.children_ready";

    // Two INFO records on a process's own stream, never on the wire:
    // the reply deadline a master's waits for a child take this campaign
    // (`phase=deadline; ...`, pf_ReplyDeadline.h), and how an
    // application departed (`phase=departure; order=orderly; ...`,
    // pf_Participant::departOrderly()).
    inline constexpr const char* StateReplyDeadline = "state.reply_deadline";
    inline constexpr const char* StateClientDeparted = "state.client_departed";
    // A service's departure status to the masters that read its statuses: it ends in order and is going
    // (pf_ServiceDeparture.h); a master releases it at once, as it releases a lost child.
    inline constexpr const char* StateServiceDeparted = "state.service_departed";

    // THE RELEASE, both ends, on each process's own stream.
    // A master that ended a campaign logs state.subtree_released naming the
    // children it sent cmd_ABANDON to; a child that received it logs
    // campaign.abandoned (`scope=<itself>; submission=<token>;
    // reason=parent_terminal`), or, for a module of that campaign adopted
    // after the abandon, `reason=late_adoption`. Category State: a child
    // released by its parent is doing what it is built to do.
    inline constexpr const char* StateSubtreeReleased = "state.subtree_released";
    inline constexpr const char* CampaignAbandoned = "campaign.abandoned";

    // ADMISSION. A constellation runs one campaign at
    // a time; the root tells the submitting application, correlated by its
    // CID, that its submission waits (`state.submission_queued`, detail
    // `correlation_id; submission; rmp_id; position; ahead; bound`) and that
    // its campaign started (`state.submission_started`, detail
    // `correlation_id; submission; rmp_id; waited_ms; queued`). Category State:
    // neither is a failure, and pf_App prints both and collects neither. A
    // module the root cannot hold -- its queue already holds the bound -- is
    // refused to the application at once (`state.submission_refused`, category
    // Validation, scope `overall`: the NACK, pf_App exit 9; detail
    // `correlation_id; submission; rmp_id; recipient; queued; bound`).
    inline constexpr const char* StateSubmissionQueued = "state.submission_queued";
    inline constexpr const char* StateSubmissionStarted = "state.submission_started";
    inline constexpr const char* StateSubmissionRefused = "state.submission_refused";

    // A MID substituted one of its own children.
    //
    // A root's substitution already reaches the application inside the root's
    // results envelope, and that is where every existing lane reads it. A mid
    // publishes an envelope only when the document named it in returnScopes,
    // so without this record a mid could substitute a child, answer its parent
    // with a locally priced column, and leave the application with a result
    // whose provenance says "distributed" -- truthfully, from the root's side,
    // and misleadingly about the system. Category "solver": the block is
    // priced, just not where the topology says it should have been.
    inline constexpr const char* SubproblemSubstituted = "solver.subproblem_substituted";

    // A MID's inner campaign ended -- by a
    // cap, a limit, a stall or any engine status -- with NO feasible
    // incumbent, so the mid publishes no column. The name is the CAUSE carried
    // in the mid's one failure record (publishMidFailureRecord(): code
    // solver.invalid_result, so the parent routes it as any failed solve and its
    // mid-child rule decides), leading the record's message with the inner
    // status, the iterations run, the policy and its bound, `incumbent=none`.
    inline constexpr const char* MidNoIncumbent = "mid.no_incumbent";
    // The same ceiling stopped a MID's inner campaign: the
    // mid publishes no column -- never a silently local one -- and the cause
    // leads its one failure record (publishMidFailureRecord(): code
    // solver.invalid_result, termination pricing_ceiling), as mid.no_incumbent
    // does; the parent's mid-child rule decides.
    inline constexpr const char* MidPricingCeiling = "mid.pricing_ceiling";

    // Spot updates. A module whose pf.problem_revision is LOWER than the
    // one a service already holds is rejected AS DATA and never adopted: it is
    // a well-formed module that arrived too late, which is a fact about the
    // input and not a failure of the service. Category Data, so a collector
    // that branches on category does not mistake it for a solver or transport
    // fault and abort a healthy campaign over it.
    inline constexpr const char* StaleRevision = "data.stale_revision";
    inline constexpr const char* TransportInitializationFailed = "transport.initialization_failed";
    inline constexpr const char* TransportEntityCreationFailed = "transport.entity_creation_failed";
    inline constexpr const char* TransportTypeRegistrationFailed = "transport.type_registration_failed";
    inline constexpr const char* TransportTypeMismatch = "transport.type_mismatch";
    inline constexpr const char* TransportUnsupportedType = "transport.unsupported_type";
    inline constexpr const char* TransportDiscoveryFailed = "transport.discovery_failed";
    inline constexpr const char* TransportTimeout = "transport.timeout";
    inline constexpr const char* TransportStaleReply = "transport.stale_reply";
    // A child (a leaf, or a mid's upward face) dropped a
    // price sample of a campaign it did not adopt -- or any sample before its
    // first adoption -- with its watermark and its machine untouched. ONE
    // record per sample: the sample's token, the adopted one, the iteration,
    // the master's service id.
    inline constexpr const char* PricingForeignSubmission = "pricing.foreign_submission";
    // A master did not route a reply or a solver-failure
    // record of another campaign into a slot armed for this one (the
    // iteration restarts per campaign, so (ids, iteration) alone cannot tell
    // them apart). ONE record: the token, the slot's, the child's service id,
    // the iteration, kind=reply|failure; the slot is left as it is.
    inline constexpr const char* ReplyForeignSubmission = "reply.foreign_submission";
    // A collector dropped
    // an envelope -- or a status record -- of
    // ANOTHER submission of the definition it waits for (warning;
    // correlation_id, submission, expected_correlation_id,
    // expected_submission, scope, final, producer_service_id; a status record
    // adds record=status and its code at the end).
    inline constexpr const char* ResultsForeignSubmission = "results.foreign_submission";
    // A UTILIZE reply
    // answered another request than this application's and changed nothing
    // (request_id, expected_request_id).
    inline constexpr const char* RegistryStaleReply = "registry.stale_reply";
    // pf_App --command waited its window for its return
    // readers to be matched with the services it addresses and never saw the
    // match; the command is not published (exit 6). ONE record: the command
    // id, what is matched against what is needed, the wait.
    inline constexpr const char* CommandNoMatch = "command.no_match";
    // pf_App --command start against a snapshot
    // an UPDATE wrote -- its correlation id is minted for another revision
    // or content than the snapshot's own -- is refused before any DDS entity
    // (exit 4): start after a selective update is not a supported substitute
    // for a full resubmission. ONE record: the command id, the snapshot, its
    // revision and content, and the campaign id it records.
    inline constexpr const char* CommandStartAfterUpdate = "command.start_after_update";
    // pf_App --command patch refused before any DDS
    // entity (exit 4): a target the snapshot does not place -- a service id
    // no node places, a model no binding names, a template asked of a
    // snapshot that records none (an undeclared node id stays
    // command.node_ref) -- and a key no reader at a target reads, named.
    inline constexpr const char* CommandTargetUnknown = "command.target_unknown";
    inline constexpr const char* CommandPatchUnread = "command.patch_unread";
    // pf_App --command waited its --wait for
    // the acknowledgement of a command it published and a target never
    // answered: ONE record after the plain line and the NO ACK lines
    // (command_id, verb, targets, acknowledged, unacknowledged=<node/service,
    // ...>, waited_ms, correlation_id); exit 3. The command stays
    // queued at its target until the target next reads its commands (a
    // master at a pricing round's head, idle, or in its pause loop): it may
    // still be applied, and a patch whose campaign has ended by then is
    // refused (reply.foreign_submission ... kind=patch).
    inline constexpr const char* CommandNotAcknowledged = "command.not_acknowledged";
    // pf_App's own results window ended with
    // no final envelope: ONE record after the plain ERROR line, and one
    // entry in the results document's serviceErrors[] (scope client, origin
    // the application's own service id): correlation_id, window_seconds,
    // window_source=argument|document, waited_ms (measured),
    // submission=queued|started|unknown, heard=<scope,...|->, records,
    // envelopes, and position=<n> at the END after a queued submission;
    // exit 3.
    inline constexpr const char* ClientResultsTimeout = "client.results_timeout";
    // The Register could not supply the
    // required live services: ONE error on pf_App's stderr after the
    // shortfall's report (types, requested, available, liveness_excluded --
    // the Register's count, an absent count read as 0 -- window_seconds,
    // waited_seconds); exit 8.
    inline constexpr const char* ClientServicesUnavailable = "client.services_unavailable";
    // A campaign completed and its final
    // root envelope lists a block its master priced in place of its own
    // service: ONE warning on pf_App's stderr after the console's account,
    // whenever the status is neither error nor halted (correlation_id,
    // status, exit, substituted, truncated, blocks=<service>/<cause>,...);
    // the exit 11 in place of 0, 10 and 2. Not in the document.
    inline constexpr const char* ClientCompletedDegraded = "client.completed_degraded";
    // A child of the campaign had not reported
    // state.module_adopted when the readiness window closed, so no price or
    // allocation is published to it. One record per missing child, scope
    // subproblem:<id>, raised through the missing-subproblem policy
    // (pf_NoSolutionCause::ChildrenNotReady; Abort by default).
    inline constexpr const char* TransportChildrenNotReady = "transport.children_not_ready";
    // A master's share of the application's results
    // window ran out before its next wait for a child: ONE record per
    // campaign, scope the master itself (overall, or subproblem:<mid id>),
    // raised through the missing-subproblem path as
    // pf_NoSolutionCause::WindowExhausted and always resolved to Abort.
    inline constexpr const char* TransportWindowExhausted = "transport.window_exhausted";
    // The service's stop flag (SIGTERM, SIGINT) ended a
    // wait the campaign is parked in: ONE record per campaign, scope the
    // master itself, raised as pf_NoSolutionCause::ServiceStopping and always
    // resolved to Abort (not retried). Never a transport.timeout.
    inline constexpr const char* TransportServiceStopping = "transport.service_stopping";
    // `pf_App --update`'s OVERALL_PROBLEM writer
    // matched no reader within the submission path's own match wait
    // (pf_OverallProblem::publish(), 60 s): ONE record on the client's stream
    // naming the selected OverallProblem service; exit 6, no snapshot written.
    inline constexpr const char* TransportNoMatch = "transport.no_match";
    // The selected OverallProblem service's answer
    // to an update it distributed in full: ONE PF_SERVICE_STATUS record at the
    // end of distribute(), under the update's correlation, category state,
    // scope overall, detail `revision=<n>; modules=<m>`. The client counts the
    // update delivered only on it.
    inline constexpr const char* UpdateDistributed = "update.distributed";
    inline constexpr const char* TransportReadFailed = "transport.read_failed";
    inline constexpr const char* TransportWriteFailed = "transport.write_failed";
    inline constexpr const char* TransportAcknowledgmentFailed = "transport.acknowledgment_failed";
    inline constexpr const char* TransportFilterFailed = "transport.filter_failed";
    inline constexpr const char* TransportExternalException = "transport.external_exception";
    // DDS liveliness on the REDUCED_COSTS / SUBPROB_SOLUTION pair. Log-only:
    // the transition CSV names ev_transport_fault but defines no
    // transition rows for it, so wiring it into the machine would be invention
    // rather than transcription.
    inline constexpr const char* TransportLivelinessLost = "transport.liveliness_lost";
    // THE SIGNAL ACTED ON. A master's
    // wait ended because its peer-liveness set (pf_PeerLiveness.h) marked the
    // awaited child lost -- its writer unmatched (a dead process) or its lease
    // expired (a frozen process, an unplugged host) -- named by id and host:
    // `scope=subproblem:<id>; host=<h>; phase=readiness|reply[; round=<r>;
    // block=<b>]; lease_s=5; transition=unmatched|not_alive`. Resolved as
    // children_not_ready is at the barrier and as a reply timeout is in a
    // round, with `peer_lost` as the degraded reason.
    inline constexpr const char* TransportPeerLost = "transport.peer_lost";
    // pf.hosting.module_match_wait_s: the OverallProblem service's
    // SUBPROB_MODULE writer did not name the module's target reader among its
    // matched subscriptions inside the bound; the distribution is abandoned
    // with `module=subprob_module; service_id=<id>; elapsed_ms=<n>`.
    inline constexpr const char* TransportModuleUnmatched = "transport.module_unmatched";
    // pf.hosting.pair_repair: a child's REDUCED_COSTS reader stayed
    // unnamed among its master's writer's matched subscriptions after the
    // writer is re-created and the child's service restarted:
    // `pair=<master>-><child>; steps=<...>`.
    inline constexpr const char* TransportPairUnrepairable = "transport.pair_unrepairable";
    // The submission gate (pf.gate.results_match_wait_s): a leg of the application's
    // submission probe stayed unmatched through the wait, the DataReader's
    // re-creation and the named master's restart: `master=<id>; leg=<...>`.
    inline constexpr const char* TransportResultsUnmatched = "transport.results_unmatched";
    inline constexpr const char* PersistenceOpenFailed = "persistence.open_failed";
    inline constexpr const char* PersistenceQueryFailed = "persistence.query_failed";
    inline constexpr const char* PersistenceWriteFailed = "persistence.write_failed";
    // A RUNTIME PROTOCOL MARK, not a refusal. The Register service
    // writes one PF_REGISTRY_ACK line to stdout per row it inserts; the code is
    // spelled here so the name is reserved once, and the record itself is
    // formatted and counted through pf_RegistrationAck.h. It is deliberately
    // absent from docs/authoring/codes.md, which is the validator-refusal page.
    inline constexpr const char* RegistryServiceRegistered = "registry.service_registered";
    // A heartbeat named a service the registry did not
    // hold -- the database a restarted Register recreated -- and carried that
    // service's ADD fields, so the row is recreated from them (info, the
    // Register's stream; service_id, service_type, host, endpoint).
    inline constexpr const char* RegistryRowRecreated = "registry.row_recreated";
    // A Register asked every registrant to announce itself again,
    // once, at its startup: one cmd_REGISTER "W" to recipient 0 (info, the
    // Register's stream; register_service_id, recipient, return_code).
    inline constexpr const char* RegistryReannounceRequested = "registry.reannounce_requested";
    // A registrant answered its Register's re-announcement
    // request with its ADD (info, the registrant's stream; service_id,
    // register_service_id, return_code).
    inline constexpr const char* RegistryReannounced = "registry.reannounced";
    // A query's answer left out
    // registered services whose last heartbeat is older than the liveness
    // window (warning, the Register's stream; requester, request_id,
    // service_type, requested, granted, excluded, excluded_service_ids,
    // window_seconds, oldest_age_ms); the reply carries the count per type
    // (LX=<type>=<n>). The record changes nothing about whom the Register
    // leaves out.
    inline constexpr const char* RegistryLivenessExcluded = "registry.liveness_excluded";
    // A registrant's ADD carried a build stamp
    // (option V, the short commit it is built from) that differs from this
    // Register's own (pf_BuildStamp.h): ONE warning per ADD on the Register's
    // stream (service_id, their_stamp, our_stamp); the row is recorded with
    // the stamp and NOTHING is refused -- warn-only; refusing is a product
    // decision for later.
    inline constexpr const char* RegistryBuildStampMismatch = "registry.build_stamp_mismatch";
    // THE CONDUCTOR'S STALE SWEEP ENDED A
    // DEAD CONDUCTOR'S OWN CHANNEL: a launch|ssh pid record whose deploy id
    // names a conductor pid that is gone (or is not a pf_Conductor by its
    // argv0) and whose channel pid passed the pid + start-ticks + argv0 identity
    // check -- SIGTERM, two seconds, SIGKILL -- said as one line on the
    // conductor's stderr (`pf_Conductor: channel ended code=... pid= instance=
    // host= signal= conductor_pid= utc=`) beside the sweep report's
    // channelsEnded entry (deployment_supervisor.md s6). The only signal the
    // sweep ever sends; a service's pid never. The conductor's first code.
    inline constexpr const char* ConductorChannelEnded = "conductor.channel_ended";
    inline constexpr const char* FileAlreadyExists = "filesystem.already_exists";
    inline constexpr const char* FileNotFound = "filesystem.not_found";
    inline constexpr const char* FileOpenFailed = "filesystem.open_failed";
    inline constexpr const char* FileReadFailed = "filesystem.read_failed";
    inline constexpr const char* FileWriteFailed = "filesystem.write_failed";
    inline constexpr const char* FileCreateFailed = "filesystem.create_failed";
    inline constexpr const char* FileDeleteFailed = "filesystem.delete_failed";
    inline constexpr const char* CompileFailed = "compile.failed";
    inline constexpr const char* ExternalProcessFailed = "compile.external_process_failed";
    inline constexpr const char* SolverFailed = "solver.failed";
    inline constexpr const char* SolverInvalidResult = "solver.invalid_result";
    inline constexpr const char* SolverExternalException = "solver.external_exception";
    inline constexpr const char* SolverPricingDiag = "solver.pricing_diag";
    // An update's republished module or a stop (cmd_HALT)
    // ARRIVED at a master while one of its certify-rider waits is open: ONE
    // info record per open wait, its first arrival only, on the master's own
    // stream (never PF_SERVICE_STATUS, never an envelope); detail `command=
    // <update|stop>; child=<id>; round=<n>; attempt=<n>; since_rider_ms=<n>;
    // monotonic_us=<n>`, since_rider_ms on the steady clock from the wait's
    // attempt-0 rider_publish. The record changes nothing the master does
    // with the command.
    inline constexpr const char* SolverRiderCommandArrived = "solver.rider_command_arrived";
    // A pricing child's engine PROVED its
    // subproblem unbounded (DualInfeasible): the block has a ray and no
    // column, and a master carries no rays. Not a failed solve and
    // not substituted: the leaf logs it under this code, the master publishes
    // one record under it (detail `block=<n>; subproblem_service_id=<id>;
    // rays=unsupported`) and ends the campaign status error.
    inline constexpr const char* SolverBlockUnbounded = "solver.block_unbounded";
    // pf_OracleConfirm.h, PF_REASK_LOOP_STOP (a rule): a parent sent a
    // block the identical request n rounds running and received n identical
    // inexact replies (the re-ask livelock); the campaign ends with this named
    // error instead of running to its window.
    inline constexpr const char* ProtocolReaskLoop = "protocol.reask_loop";
    // PF_HELD_ROUND_STOP: a node kept answering held rounds after
    // a budget or a window ended its campaign (the held-round livelock).
    inline constexpr const char* ProtocolHeldRounds = "protocol.held_rounds";
    // An engine that answered "unbounded or infeasible" (HiGHS
    // kUnboundedOrInfeasible) or "finished, nothing found" (a Cbc search with no
    // incumbent over a relaxation not known to be bounded) is PROBED before its
    // status is read: the LP relaxation, then the MIP with a zero objective.
    // Logged only when the probe CANNOT decide (a limit, a numerical failure,
    // a contradiction): the status stays unknown and the failure path runs,
    // with this record beside it (detail `engine=<name>;
    // relaxation=<status>; feasibility=<status>; verdict=unknown`).
    inline constexpr const char* SolverUnboundedProbe = "solver.unbounded_probe";
    // The hard-coded pricing-call ceiling
    // (pf_Rmp_Module.h, m_MaxIterCount) stopped a ROOT's campaign: a LIMIT,
    // status iteration_limit, exit 10, the detail naming the ceiling and the
    // count (`ceiling=<max>; iteration=<count>`) in the envelope's diagnostics.
    inline constexpr const char* SolverPricingCeiling = "solver.pricing_ceiling";
    // A resource master's round found its upper bound
    // BELOW its lower bound by more than the convergence tolerance: an
    // invariant violation, never a convergence. ONE cause per campaign, in
    // the outcome's diagnostics; the detail names UB, LB, theta and theta's
    // floor as authored, because a floor that binds above the children's
    // total recourse is the one way a correct loop gets there. The campaign
    // ends status Error.
    inline constexpr const char* BendersNegativeGap = "benders.negative_gap";
    // A resource master's round in which a child
    // reported infeasible and NO feasibility cut is installed: the next
    // round would be the same round, so the campaign ends status Error with
    // this one cause (the child, the round, the certificate's violation in
    // both orientations and the install threshold) instead of spinning to
    // the iteration cap.
    inline constexpr const char* BendersNoProgress = "benders.no_progress";
    // At the first round in which every
    // resource child answered, the epigraph's floor as authored is ABOVE the
    // sum of the children's reported provable recourse floors (or that sum is
    // -infinity under a finite floor): the floor can bind silently, so the
    // campaign ends status Error with this one cause, naming both. Z52
    // (zimpl.theta_floor_unproven) is the same rule at review time.
    inline constexpr const char* BendersThetaFloorUnproven = "benders.theta_floor_unproven";
    // A resource master's OWN solve ended without a
    // proof -- MasterVerdict::Error on either arm: the LP arm's non-Optimal
    // engine status and the MIP arm's alike. ONE cause per
    // campaign; the detail names the engine and its termination. Kept apart
    // from solver.invalid_result, which is a CHILD's failed solve, so the two
    // are never confused.
    inline constexpr const char* BendersMasterUnproven = "benders.master_unproven";
    // A resource ROOT master whose objective gives its
    // epigraph a coefficient of zero (or none), or a negative one: the loop
    // weights every child's recourse by it, so the recourse is dropped (or
    // rewarded) and the master-only optimum would be published as `optimal`.
    // Refused at round 1 before any master solve -- the runtime twin of the
    // reviewer's Z53, because the deep review does not run at submission.
    // ONE cause per campaign; the campaign ends status Error.
    inline constexpr const char* BendersRootEpigraphUncosted = "benders.root_epigraph_uncosted";
    // A resource master solved by its LP engine (clp)
    // over INTEGER columns returned Optimal with an integer column FRACTIONAL
    // beyond kIntegralityTolerance: that is the relaxation's optimum, not the
    // problem's, so it is never `optimal`. An integral relaxation IS the
    // integer optimum and is accepted. ONE cause per campaign; the detail
    // names the engine, the round, the column and its value.
    inline constexpr const char* EngineMasterRelaxation = "engine.master_relaxation";
    // The RUNTIME TWINS of two silent-defect deep
    // rules, refused by the block plan at a price master's setup, because the
    // deep review runs only at --deep: a column with coefficients in the rows
    // of two blocks (Z57) and a non-rmp row carrying two child ids (G1). The
    // spellings are the deep review's, so one defect has one name. The
    // detail names the column (or row) and both blocks' service ids.
    inline constexpr const char* ZimplColumnSpansTwoBlocks = "zimpl.column_spans_two_blocks";
    inline constexpr const char* ZimplRowSpansTwoChildren = "zimpl.row_spans_two_children";
    // A certification or speculation policy on a MID's
    // priceSubproblem binding. A mid executes no certify rider and no farm;
    // the builder would stamp the policy on the mid's parent, which would owe
    // the mid's claim a rider the mid cannot answer. Refused at the codec,
    // naming the node and the policy, with the repair: the policy belongs on
    // the leaves' bindings, and the mid's own claim carries their proofs up.
    inline constexpr const char* PolicyMidBinding = "policy.mid_binding";
    // At --deep: a block whose rows in its master admit
    // the origin (a `<= 1` stub) while its subtree's compiled models exclude
    // it (some row or bound of the child, or of its descendants, is violated
    // at x = 0). DIP may then take the origin -- every lambda 0 -- as an
    // incumbent no block proposed. The detail names the block and the first
    // violated row or bound; the repair is `== 1`, or an origin-feasible block.
    inline constexpr const char* ZimplStubOriginInfeasible = "zimpl.stub_origin_infeasible";
    // The runtime twin: DIP offered an incumbent whose part
    // for some block is the ORIGIN while that block never proposed the origin
    // and its convexity row is not full -- a point no block proposed.
    // pf_DecompApp::APPisUserFeasible() rejects it; the record names the block.
    inline constexpr const char* SolverIncumbentNotProposed = "solver.incumbent_not_proposed";
    // solver.limits.perServiceId names a service id
    // its binding is not placed on, so the override would apply to no
    // instance. Refused when the graph is built (pf_ProblemGraph_Builder,
    // where the placement is known): at submit, at --dry-run and at --deep.
    // The detail names the id and the ids the binding is placed on.
    inline constexpr const char* LimitsServiceIdNotPlaced = "limits.service_id_not_placed";
    // A WARNING, never a refusal: a declared
    // limit in seconds (replyTimeoutSeconds, readinessSeconds,
    // engineTimeLimitSeconds, innerTimeLimitSeconds) at or above the
    // document's own execution.results.waitSeconds. The wait it bounds is cut
    // by the window first, so the limit as written can never take effect.
    // Emitted by the deep review (pf_DeepCheck); it changes no exit.
    inline constexpr const char* LimitsExceedsWindow = "limits.exceeds_window";
    inline constexpr const char* InternalInvariant = "internal.invariant_violation";
    inline constexpr const char* InternalLoggingFailure = "internal.logging_failure";
}

struct pf_ErrorContext
{
    std::string module_id;
    std::string service_id;
    std::string correlation_id;
    std::string state;
    std::string native_detail;
    std::string source_file;
    std::string function;
    int source_line = 0;
    std::map<std::string, std::string> details;
};

// Fluent construction keeps structured context available without coupling
// callers to a particular transport, solver, database, or logging backend.
//
// Example:
//   PF_ERROR_CONTEXT()
//       .serviceId(service_id)
//       .correlationId(correlation_id)
//       .state("waiting_costs")
//       .detail("iteration", iteration);
class pf_ErrorContextBuilder
{
public:
    template <typename T>
    pf_ErrorContextBuilder& moduleId(const T& value)
    {
        m_Context.module_id = stringify(value);
        return *this;
    }

    template <typename T>
    pf_ErrorContextBuilder& serviceId(const T& value)
    {
        m_Context.service_id = stringify(value);
        return *this;
    }

    template <typename T>
    pf_ErrorContextBuilder& correlationId(const T& value)
    {
        m_Context.correlation_id = stringify(value);
        return *this;
    }

    template <typename T>
    pf_ErrorContextBuilder& state(const T& value)
    {
        m_Context.state = stringify(value);
        return *this;
    }

    template <typename T>
    pf_ErrorContextBuilder& detail(std::string key, const T& value)
    {
        if (!key.empty())
        {
            m_Context.details[std::move(key)] = stringify(value);
        }
        return *this;
    }

    pf_ErrorContext build() const &
    {
        return m_Context;
    }

    pf_ErrorContext build() && noexcept
    {
        return std::move(m_Context);
    }

    operator pf_ErrorContext() const &
    {
        return build();
    }

    operator pf_ErrorContext() && noexcept
    {
        return std::move(*this).build();
    }

private:
    static std::string stringify(const std::string& value)
    {
        return value;
    }

    static std::string stringify(const char* value)
    {
        return value ? value : "";
    }

    template <typename T>
    static std::string stringify(const T& value)
    {
        std::ostringstream stream;
        stream << value;
        return stream.str();
    }

    pf_ErrorContext m_Context;
};

struct pf_Error
{
    pf_ErrorSeverity severity = pf_ErrorSeverity::Error;
    pf_ErrorCategory category = pf_ErrorCategory::General;
    std::string code = pf_ErrorCodes::GeneralFailure;
    std::string message;
    pf_ErrorContext context;
    std::shared_ptr<const pf_Error> cause;

    pf_Error& setCause(pf_Error causeError);
};

inline pf_Error& pf_Error::setCause(pf_Error causeError)
{
    cause = std::make_shared<pf_Error>(std::move(causeError));
    return *this;
}

class pf_Status
{
public:
    // A default pf_Status represents success.
    pf_Status() noexcept = default;

    static pf_Status success() noexcept
    {
        return pf_Status();
    }

    static pf_Status failure(pf_Error error)
    {
        pf_Status status;
        status.m_Error = std::move(error);
        return status;
    }

    static pf_Status failure(pf_Error error, pf_Error cause)
    {
        error.setCause(std::move(cause));
        return failure(std::move(error));
    }

    bool ok() const noexcept
    {
        return !m_Error.has_value();
    }

    explicit operator bool() const noexcept
    {
        return ok();
    }

    const std::optional<pf_Error>& error() const noexcept
    {
        return m_Error;
    }

private:
    std::optional<pf_Error> m_Error;
};

struct pf_Unit
{
};

// pf_Result is deliberately two-state: success(value) or failure(error).
// Default construction is forbidden so !result always implies error() is
// engaged. The optional accessors are const to prevent callers from clearing
// the active alternative and recreating an invalid third state.
template <typename T>
class pf_Result
{
public:
    pf_Result() = delete;

    static pf_Result<T> success(T value)
    {
        return pf_Result<T>(SuccessTag{}, std::move(value));
    }

    static pf_Result<T> failure(pf_Error error)
    {
        return pf_Result<T>(FailureTag{}, std::move(error));
    }

    static pf_Result<T> failure(pf_Error error, pf_Error cause)
    {
        error.setCause(std::move(cause));
        return failure(std::move(error));
    }

    bool ok() const noexcept
    {
        return m_Value.has_value();
    }

    explicit operator bool() const noexcept
    {
        return ok();
    }

    const std::optional<T>& value() const noexcept
    {
        return m_Value;
    }

    const std::optional<pf_Error>& error() const noexcept
    {
        return m_Error;
    }

private:
    struct SuccessTag
    {
    };

    struct FailureTag
    {
    };

    explicit pf_Result(SuccessTag, T value)
        : m_Value(std::move(value))
    {
    }

    explicit pf_Result(FailureTag, pf_Error error)
        : m_Error(std::move(error))
    {
    }

    std::optional<T> m_Value;
    std::optional<pf_Error> m_Error;
};

namespace pf_error_detail
{
    inline const char* toString(pf_ErrorSeverity severity) noexcept
    {
        switch (severity)
        {
        case pf_ErrorSeverity::Debug:
            return "debug";
        case pf_ErrorSeverity::Info:
            return "info";
        case pf_ErrorSeverity::Warning:
            return "warning";
        case pf_ErrorSeverity::Error:
            return "error";
        case pf_ErrorSeverity::Fatal:
            return "fatal";
        }
        return "error";
    }

    inline const char* toString(pf_ErrorCategory category) noexcept
    {
        switch (category)
        {
        case pf_ErrorCategory::General:
            return "general";
        case pf_ErrorCategory::Configuration:
            return "configuration";
        case pf_ErrorCategory::Validation:
            return "validation";
        case pf_ErrorCategory::State:
            return "state";
        case pf_ErrorCategory::Transport:
            return "transport";
        case pf_ErrorCategory::Data:
            return "data";
        case pf_ErrorCategory::Persistence:
            return "persistence";
        case pf_ErrorCategory::FileSystem:
            return "filesystem";
        case pf_ErrorCategory::Compile:
            return "compile";
        case pf_ErrorCategory::Solver:
            return "solver";
        case pf_ErrorCategory::Internal:
            return "internal";
        }
        return "general";
    }

    inline std::string jsonEscape(const std::string& value)
    {
        std::ostringstream escaped;
        escaped << std::hex << std::setfill('0');
        for (const unsigned char ch : value)
        {
            switch (ch)
            {
            case '"':
                escaped << "\\\"";
                break;
            case '\\':
                escaped << "\\\\";
                break;
            case '\b':
                escaped << "\\b";
                break;
            case '\f':
                escaped << "\\f";
                break;
            case '\n':
                escaped << "\\n";
                break;
            case '\r':
                escaped << "\\r";
                break;
            case '\t':
                escaped << "\\t";
                break;
            default:
                if (ch < 0x20)
                {
                    escaped << "\\u" << std::setw(4) << static_cast<unsigned int>(ch);
                }
                else
                {
                    escaped << static_cast<char>(ch);
                }
                break;
            }
        }
        return escaped.str();
    }

    inline std::string trimTrailingLineBreaks(std::string value)
    {
        while (!value.empty() && (value.back() == '\n' || value.back() == '\r'))
        {
            value.pop_back();
        }
        return value;
    }

    inline std::string trimWhitespace(std::string value)
    {
        std::size_t begin = 0;
        while (begin < value.size() &&
               std::isspace(static_cast<unsigned char>(value[begin])) != 0)
        {
            ++begin;
        }

        std::size_t end = value.size();
        while (end > begin &&
               std::isspace(static_cast<unsigned char>(value[end - 1])) != 0)
        {
            --end;
        }

        return value.substr(begin, end - begin);
    }

    inline bool isStructuredDetailKey(const std::string& key) noexcept
    {
        if (key.empty())
        {
            return false;
        }

        const unsigned char first = static_cast<unsigned char>(key.front());
        if (std::isalpha(first) == 0 && key.front() != '_')
        {
            return false;
        }

        for (const unsigned char ch : key)
        {
            if (std::isalnum(ch) == 0 &&
                ch != '_' &&
                ch != '.' &&
                ch != '-')
            {
                return false;
            }
        }
        return true;
    }

    // Existing call sites encode adapter and diagnostic facts as
    // "key=value; key=value". Preserve the raw string, but also expose those
    // fields structurally. Explicit PF_ERROR_CONTEXT().detail(...) values win.
    inline void addParsedNativeDetails(pf_ErrorContext& context)
    {
        std::size_t start = 0;
        while (start <= context.native_detail.size())
        {
            const std::size_t end = context.native_detail.find(';', start);
            const std::string segment = trimWhitespace(
                context.native_detail.substr(
                    start,
                    end == std::string::npos
                        ? std::string::npos
                        : end - start));

            const std::size_t separator = segment.find('=');
            if (separator != std::string::npos)
            {
                std::string key = trimWhitespace(segment.substr(0, separator));
                std::string value = trimWhitespace(segment.substr(separator + 1));
                if (isStructuredDetailKey(key))
                {
                    context.details.emplace(std::move(key), std::move(value));
                }
            }

            if (end == std::string::npos)
            {
                break;
            }
            start = end + 1;
        }
    }

    inline const char* baseName(const char* path) noexcept
    {
        if (!path)
        {
            return "";
        }

        const char* result = path;
        for (const char* cursor = path; *cursor != '\0'; ++cursor)
        {
            if (*cursor == '/' || *cursor == '\\')
            {
                result = cursor + 1;
            }
        }
        return result;
    }

    inline std::string timestampUtc()
    {
        const auto now = std::chrono::system_clock::now();
        const auto milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(
            now.time_since_epoch()) % 1000;
        const std::time_t nowTime = std::chrono::system_clock::to_time_t(now);
        std::tm utcTime{};

#if defined(_WIN32)
        gmtime_s(&utcTime, &nowTime);
#else
        gmtime_r(&nowTime, &utcTime);
#endif

        std::ostringstream stream;
        stream << std::put_time(&utcTime, "%Y-%m-%dT%H:%M:%S")
               << '.' << std::setw(3) << std::setfill('0') << milliseconds.count() << 'Z';
        return stream.str();
    }

    inline pf_ErrorSeverity minimumSeverity() noexcept
    {
        static const pf_ErrorSeverity minimum = []() noexcept {
            const char* configured = std::getenv("PF_LOG_LEVEL");
            if (!configured)
            {
                return pf_ErrorSeverity::Info;
            }

            const std::string value(configured);
            if (value == "debug" || value == "DEBUG")
            {
                return pf_ErrorSeverity::Debug;
            }
            if (value == "warning" || value == "WARNING" ||
                value == "warn" || value == "WARN")
            {
                return pf_ErrorSeverity::Warning;
            }
            if (value == "error" || value == "ERROR")
            {
                return pf_ErrorSeverity::Error;
            }
            if (value == "fatal" || value == "FATAL")
            {
                return pf_ErrorSeverity::Fatal;
            }
            return pf_ErrorSeverity::Info;
        }();
        return minimum;
    }

    inline bool shouldLog(pf_ErrorSeverity severity) noexcept
    {
        return static_cast<int>(severity) >= static_cast<int>(minimumSeverity());
    }

    inline std::mutex& logMutex() noexcept
    {
        static std::mutex mutex;
        return mutex;
    }

    inline pf_ErrorContext& threadErrorContext() noexcept
    {
        static thread_local pf_ErrorContext context;
        return context;
    }

    inline pf_ErrorContext mergeContext(
        pf_ErrorContext base,
        const pf_ErrorContext& overlay)
    {
        if (!overlay.module_id.empty())
        {
            base.module_id = overlay.module_id;
        }
        if (!overlay.service_id.empty())
        {
            base.service_id = overlay.service_id;
        }
        if (!overlay.correlation_id.empty())
        {
            base.correlation_id = overlay.correlation_id;
        }
        if (!overlay.state.empty())
        {
            base.state = overlay.state;
        }
        if (!overlay.native_detail.empty())
        {
            base.native_detail = overlay.native_detail;
        }
        for (const auto& detail : overlay.details)
        {
            base.details[detail.first] = detail.second;
        }
        return base;
    }

    inline void appendContextProperties(
        std::ostringstream& record,
        const pf_ErrorContext& context)
    {
        if (!context.native_detail.empty())
        {
            record << ",\"native_detail\":\""
                   << jsonEscape(context.native_detail) << '"';
        }
        if (!context.module_id.empty())
        {
            record << ",\"module_id\":\""
                   << jsonEscape(context.module_id) << '"';
        }
        if (!context.service_id.empty())
        {
            record << ",\"service_id\":\""
                   << jsonEscape(context.service_id) << '"';
        }
        if (!context.correlation_id.empty())
        {
            record << ",\"correlation_id\":\""
                   << jsonEscape(context.correlation_id) << '"';
        }
        if (!context.state.empty())
        {
            record << ",\"state\":\""
                   << jsonEscape(context.state) << '"';
        }
        if (!context.details.empty())
        {
            record << ",\"details\":{";
            bool first = true;
            for (const auto& detail : context.details)
            {
                if (!first)
                {
                    record << ',';
                }
                first = false;
                record << '"' << jsonEscape(detail.first) << "\":\""
                       << jsonEscape(detail.second) << '"';
            }
            record << '}';
        }
    }

    inline void appendErrorObject(
        std::ostringstream& record,
        const pf_Error& error,
        unsigned int causeDepth)
    {
        pf_ErrorContext context = error.context;
        addParsedNativeDetails(context);

        record << '{'
               << "\"severity\":\"" << toString(error.severity) << "\","
               << "\"category\":\"" << toString(error.category) << "\","
               << "\"code\":\"" << jsonEscape(error.code) << "\","
               << "\"message\":\""
               << jsonEscape(trimTrailingLineBreaks(error.message)) << "\","
               << "\"source\":{"
               << "\"file\":\""
               << jsonEscape(baseName(context.source_file.c_str())) << "\","
               << "\"line\":" << context.source_line << ','
               << "\"function\":\"" << jsonEscape(context.function) << "\"}";

        appendContextProperties(record, context);

        constexpr unsigned int maxCauseDepth = 8;
        if (error.cause)
        {
            if (causeDepth < maxCauseDepth)
            {
                record << ",\"cause\":";
                appendErrorObject(record, *error.cause, causeDepth + 1);
            }
            else
            {
                record << ",\"cause_truncated\":true";
            }
        }
        record << '}';
    }

    // A THREAD'S OBSERVER of the records logged on it. While one is set on a
    // thread, log() hands it every record logged on that thread, before the
    // severity filter, so it also sees a record PF_LOG_LEVEL keeps off stderr.
    // observe() must not throw, and an observer stays alive while it is set.
    struct pf_ErrorObserver
    {
        virtual void observe(const pf_Error& error) noexcept = 0;

    protected:
        ~pf_ErrorObserver() = default;
    };

    inline pf_ErrorObserver*& threadErrorObserver() noexcept
    {
        static thread_local pf_ErrorObserver* observer = nullptr;
        return observer;
    }

    inline void log(const pf_Error& error) noexcept
    {
        if (pf_ErrorObserver* const observer = threadErrorObserver())
        {
            observer->observe(error);
        }

        if (!shouldLog(error.severity))
        {
            return;
        }

        try
        {
            pf_Error normalizedError = error;
            addParsedNativeDetails(normalizedError.context);

            std::ostringstream threadId;
            threadId << std::this_thread::get_id();

            std::ostringstream record;
            record << '{'
                   << "\"timestamp\":\"" << jsonEscape(timestampUtc()) << "\","
                   << "\"severity\":\"" << toString(normalizedError.severity) << "\","
                   << "\"category\":\"" << toString(normalizedError.category) << "\","
                   << "\"code\":\"" << jsonEscape(normalizedError.code) << "\","
                   << "\"message\":\""
                   << jsonEscape(trimTrailingLineBreaks(normalizedError.message)) << "\","
                   << "\"thread_id\":\"" << jsonEscape(threadId.str()) << "\","
                   << "\"source\":{"
                   << "\"file\":\""
                   << jsonEscape(baseName(normalizedError.context.source_file.c_str())) << "\","
                   << "\"line\":" << normalizedError.context.source_line << ','
                   << "\"function\":\""
                   << jsonEscape(normalizedError.context.function) << "\"}";

            appendContextProperties(record, normalizedError.context);

            if (normalizedError.cause)
            {
                record << ",\"cause\":";
                appendErrorObject(record, *normalizedError.cause, 0);
            }
            record << '}';

            const std::lock_guard<std::mutex> guard(logMutex());
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cerr);
                pf_record << record.str() << '\n';
                std::cerr << pf_record.str();
            }
            std::cerr.flush();
        }
        catch (...)
        {
            const std::lock_guard<std::mutex> guard(logMutex());
            std::cerr << "{\"severity\":\"error\",\"category\":\"internal\","
                         "\"code\":\"internal.logging_failure\","
                         "\"message\":\"The structured error logger failed.\"}\n";
            std::cerr.flush();
        }
    }

    inline pf_Error makeError(
        pf_ErrorSeverity severity,
        pf_ErrorCategory category,
        const char* code,
        std::string message,
        const char* sourceFile,
        int sourceLine,
        const char* function,
        std::string nativeDetail = {},
        pf_ErrorContext explicitContext = {},
        std::shared_ptr<const pf_Error> cause = {})
    {
        pf_Error error;
        error.severity = severity;
        error.category = category;
        error.code = code ? code : pf_ErrorCodes::GeneralFailure;
        error.message = std::move(message);

        error.context = mergeContext(threadErrorContext(), explicitContext);
        error.context.native_detail = std::move(nativeDetail);
        addParsedNativeDetails(error.context);
        error.context.source_file = sourceFile ? sourceFile : "";
        error.context.source_line = sourceLine;
        error.context.function = function ? function : "";

        error.cause = std::move(cause);
        return error;
    }

    // A true fail-fast path must not run static destructors while DDS/ACE or
    // solver threads may still be active. The common logger has already
    // flushed stderr; flush both C++ diagnostic streams once more and
    // terminate without process teardown.
    [[noreturn]] inline void terminateImmediately(int status = EXIT_FAILURE) noexcept
    {
        try
        {
            std::cout.flush();
            std::cerr.flush();
        }
        catch (...)
        {
        }
        std::_Exit(status);
    }
}

// The scope overlays context on the current thread and restores the previous
// values on destruction. It intentionally does not imply propagation to a new
// thread or across TAL; those boundaries must copy the correlation fields into
// their message/envelope and establish a new scope at the receiving boundary.
class pf_ErrorContextScope
{
public:
    explicit pf_ErrorContextScope(pf_ErrorContext context)
        : m_Previous(pf_error_detail::threadErrorContext())
    {
        pf_error_detail::threadErrorContext() =
            pf_error_detail::mergeContext(m_Previous, context);
    }

    explicit pf_ErrorContextScope(const pf_ErrorContextBuilder& builder)
        : pf_ErrorContextScope(builder.build())
    {
    }

    explicit pf_ErrorContextScope(pf_ErrorContextBuilder&& builder)
        : pf_ErrorContextScope(std::move(builder).build())
    {
    }

    ~pf_ErrorContextScope() noexcept
    {
        pf_error_detail::threadErrorContext() = std::move(m_Previous);
    }

    pf_ErrorContextScope(const pf_ErrorContextScope&) = delete;
    pf_ErrorContextScope& operator=(const pf_ErrorContextScope&) = delete;
    pf_ErrorContextScope(pf_ErrorContextScope&&) = delete;
    pf_ErrorContextScope& operator=(pf_ErrorContextScope&&) = delete;

private:
    pf_ErrorContext m_Previous;
};

#define PF_ERROR_CONTEXT() ::pf_ErrorContextBuilder()

#define PF_LOG_IMPL_CONTEXT( \
    severity, \
    category, \
    code, \
    context_expression, \
    native_detail_expression, \
    message_expression) \
    do \
    { \
        std::ostringstream pf_log_message_stream_; \
        std::ostringstream pf_log_native_stream_; \
        ::pf_ErrorContext pf_log_context_ = (context_expression); \
        pf_log_message_stream_ << message_expression; \
        pf_log_native_stream_ << native_detail_expression; \
        ::pf_error_detail::log(::pf_error_detail::makeError( \
            severity, \
            category, \
            code, \
            pf_log_message_stream_.str(), \
            __FILE__, \
            __LINE__, \
            __func__, \
            pf_log_native_stream_.str(), \
            std::move(pf_log_context_))); \
    } while (false)

#define PF_LOG_IMPL(severity, category, code, native_detail_expression, message_expression) \
    PF_LOG_IMPL_CONTEXT( \
        severity, \
        category, \
        code, \
        ::pf_ErrorContext{}, \
        native_detail_expression, \
        message_expression)

#define PF_LOG_DEBUG(category, code, message_expression) \
    PF_LOG_IMPL(::pf_ErrorSeverity::Debug, category, code, "", message_expression)

#define PF_LOG_INFO(category, code, message_expression) \
    PF_LOG_IMPL(::pf_ErrorSeverity::Info, category, code, "", message_expression)

#define PF_LOG_WARNING(category, code, message_expression) \
    PF_LOG_IMPL(::pf_ErrorSeverity::Warning, category, code, "", message_expression)

#define PF_LOG_ERROR(category, code, message_expression) \
    PF_LOG_IMPL(::pf_ErrorSeverity::Error, category, code, "", message_expression)

#define PF_LOG_FATAL(category, code, message_expression) \
    PF_LOG_IMPL(::pf_ErrorSeverity::Fatal, category, code, "", message_expression)

// Compatibility note: the established *_NATIVE macros keep their existing
// argument order (native detail before human message) so current call sites do
// not churn. New *_CONTEXT_NATIVE macros below use the conventional order:
// context, human message, native detail.
#define PF_LOG_INFO_NATIVE(category, code, native_detail_expression, message_expression) \
    PF_LOG_IMPL(::pf_ErrorSeverity::Info, category, code, native_detail_expression, message_expression)

#define PF_LOG_WARNING_NATIVE(category, code, native_detail_expression, message_expression) \
    PF_LOG_IMPL(::pf_ErrorSeverity::Warning, category, code, native_detail_expression, message_expression)

#define PF_LOG_ERROR_NATIVE(category, code, native_detail_expression, message_expression) \
    PF_LOG_IMPL(::pf_ErrorSeverity::Error, category, code, native_detail_expression, message_expression)

#define PF_LOG_FATAL_NATIVE(category, code, native_detail_expression, message_expression) \
    PF_LOG_IMPL(::pf_ErrorSeverity::Fatal, category, code, native_detail_expression, message_expression)

#define PF_LOG_DEBUG_CONTEXT(category, code, context_expression, message_expression) \
    PF_LOG_IMPL_CONTEXT( \
        ::pf_ErrorSeverity::Debug, category, code, context_expression, "", message_expression)

#define PF_LOG_INFO_CONTEXT(category, code, context_expression, message_expression) \
    PF_LOG_IMPL_CONTEXT( \
        ::pf_ErrorSeverity::Info, category, code, context_expression, "", message_expression)

#define PF_LOG_WARNING_CONTEXT(category, code, context_expression, message_expression) \
    PF_LOG_IMPL_CONTEXT( \
        ::pf_ErrorSeverity::Warning, category, code, context_expression, "", message_expression)

#define PF_LOG_ERROR_CONTEXT(category, code, context_expression, message_expression) \
    PF_LOG_IMPL_CONTEXT( \
        ::pf_ErrorSeverity::Error, category, code, context_expression, "", message_expression)

#define PF_LOG_FATAL_CONTEXT(category, code, context_expression, message_expression) \
    PF_LOG_IMPL_CONTEXT( \
        ::pf_ErrorSeverity::Fatal, category, code, context_expression, "", message_expression)

#define PF_LOG_DEBUG_CONTEXT_NATIVE( \
    category, code, context_expression, message_expression, native_detail_expression) \
    PF_LOG_IMPL_CONTEXT( \
        ::pf_ErrorSeverity::Debug, \
        category, \
        code, \
        context_expression, \
        native_detail_expression, \
        message_expression)

#define PF_LOG_INFO_CONTEXT_NATIVE( \
    category, code, context_expression, message_expression, native_detail_expression) \
    PF_LOG_IMPL_CONTEXT( \
        ::pf_ErrorSeverity::Info, \
        category, \
        code, \
        context_expression, \
        native_detail_expression, \
        message_expression)

#define PF_LOG_WARNING_CONTEXT_NATIVE( \
    category, code, context_expression, message_expression, native_detail_expression) \
    PF_LOG_IMPL_CONTEXT( \
        ::pf_ErrorSeverity::Warning, \
        category, \
        code, \
        context_expression, \
        native_detail_expression, \
        message_expression)

#define PF_LOG_ERROR_CONTEXT_NATIVE( \
    category, code, context_expression, message_expression, native_detail_expression) \
    PF_LOG_IMPL_CONTEXT( \
        ::pf_ErrorSeverity::Error, \
        category, \
        code, \
        context_expression, \
        native_detail_expression, \
        message_expression)

#define PF_LOG_FATAL_CONTEXT_NATIVE( \
    category, code, context_expression, message_expression, native_detail_expression) \
    PF_LOG_IMPL_CONTEXT( \
        ::pf_ErrorSeverity::Fatal, \
        category, \
        code, \
        context_expression, \
        native_detail_expression, \
        message_expression)

#define PF_RETURN_ERROR(return_value, category, code, message_expression) \
    do \
    { \
        PF_LOG_ERROR(category, code, message_expression); \
        return return_value; \
    } while (false)

#define PF_RETURN_ERROR_NATIVE(return_value, category, code, native_detail_expression, message_expression) \
    do \
    { \
        PF_LOG_ERROR_NATIVE(category, code, native_detail_expression, message_expression); \
        return return_value; \
    } while (false)

#define PF_RETURN_ERROR_CONTEXT( \
    return_value, category, code, context_expression, message_expression) \
    do \
    { \
        PF_LOG_ERROR_CONTEXT(category, code, context_expression, message_expression); \
        return return_value; \
    } while (false)

#define PF_RETURN_ERROR_CONTEXT_NATIVE( \
    return_value, \
    category, \
    code, \
    context_expression, \
    message_expression, \
    native_detail_expression) \
    do \
    { \
        PF_LOG_ERROR_CONTEXT_NATIVE( \
            category, \
            code, \
            context_expression, \
            message_expression, \
            native_detail_expression); \
        return return_value; \
    } while (false)

#define PF_RETURN_ERROR_VOID(category, code, message_expression) \
    do \
    { \
        PF_LOG_ERROR(category, code, message_expression); \
        return; \
    } while (false)

#define PF_RETURN_ERROR_VOID_NATIVE(category, code, native_detail_expression, message_expression) \
    do \
    { \
        PF_LOG_ERROR_NATIVE(category, code, native_detail_expression, message_expression); \
        return; \
    } while (false)

#define PF_RETURN_ERROR_VOID_CONTEXT(category, code, context_expression, message_expression) \
    do \
    { \
        PF_LOG_ERROR_CONTEXT(category, code, context_expression, message_expression); \
        return; \
    } while (false)

#define PF_RETURN_ERROR_VOID_CONTEXT_NATIVE( \
    category, code, context_expression, message_expression, native_detail_expression) \
    do \
    { \
        PF_LOG_ERROR_CONTEXT_NATIVE( \
            category, \
            code, \
            context_expression, \
            message_expression, \
            native_detail_expression); \
        return; \
    } while (false)

// Use only at legacy boundaries whose signatures cannot yet propagate a
// pf_Status/pf_Result. These paths terminate immediately after logging; they
// do not run static destructors while middleware/solver threads may be live.
#define PF_FAIL_FAST(category, code, message_expression) \
    do \
    { \
        PF_LOG_FATAL(category, code, message_expression); \
        ::pf_error_detail::terminateImmediately(); \
    } while (false)

#define PF_FAIL_FAST_NATIVE(category, code, native_detail_expression, message_expression) \
    do \
    { \
        PF_LOG_FATAL_NATIVE(category, code, native_detail_expression, message_expression); \
        ::pf_error_detail::terminateImmediately(); \
    } while (false)

#define PF_FAIL_FAST_CONTEXT(category, code, context_expression, message_expression) \
    do \
    { \
        PF_LOG_FATAL_CONTEXT(category, code, context_expression, message_expression); \
        ::pf_error_detail::terminateImmediately(); \
    } while (false)

#define PF_FAIL_FAST_CONTEXT_NATIVE( \
    category, code, context_expression, message_expression, native_detail_expression) \
    do \
    { \
        PF_LOG_FATAL_CONTEXT_NATIVE( \
            category, \
            code, \
            context_expression, \
            message_expression, \
            native_detail_expression); \
        ::pf_error_detail::terminateImmediately(); \
    } while (false)

#endif // PF_ERROR_H
