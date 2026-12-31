//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include "pf_ProblemInput.h"
#include "pf_RuntimeTopology.h"

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

/**
 * Semantic classification of one committed problem-definition change.
 * changedPointers contains JSON Pointers into the canonical problem document.
 */
struct pf_ProblemInput_ChangeSet
{
    bool topologyChanged = false;
    bool modelLogicChanged = false;
    bool dataChanged = false;
    bool placementChanged = false;
    bool executionChanged = false;
    bool metadataChanged = false;

    std::set<std::string> affectedNodeIds;
    std::set<std::string> affectedBoundaryIds;
    std::set<std::string> affectedModelIds;
    std::set<std::string> affectedDataIds;
    std::vector<std::string> changedPointers;

    bool empty() const noexcept;
    bool affectsSolve() const noexcept;
};

/**
 * Immutable commit description delivered to callers and observers.  The
 * manager does not itself stop a solve; requiresSolveInterrupt tells the
 * future generalized app whether it should ask its solve controller to do so.
 */
struct pf_ProblemInput_Commit
{
    std::shared_ptr<const pf_ProblemDefinition> snapshot;
    std::uint64_t previousRevision = 0U;
    std::uint64_t newRevision = 0U;
    std::string previousContentHash;
    std::string newContentHash;
    bool fullReplacement = false;
    bool requiresSolveInterrupt = false;
    pf_InterruptDirective interruptDirective = pf_InterruptDirective::Auto;
    pf_ProblemInput_ChangeSet changes;
};

class pf_ProblemInput_Manager_TestAccess;

/**
 * Thread-safe transactional owner of the active problem definition.
 *
 * Submission is deliberately transport-neutral: callers may provide a JSON
 * string, an in-memory JSON value, a typed document, or a file.  Updates use
 * optimistic concurrency (problem ID, base revision, and optional content
 * hash), are applied to a copy, fully re-parsed and re-validated, and become
 * visible atomically only after validation succeeds.
 */
class pf_ProblemInput_Manager
{
public:
    using Observer = std::function<void(const pf_ProblemInput_Commit&)>;

    /**
     * Remember at most maxRememberedUpdateIds committed IDs for replay
     * rejection.  The bounded window prevents an untrusted long-lived input
     * stream from growing manager memory without limit.
     */
    explicit pf_ProblemInput_Manager(std::size_t maxRememberedUpdateIds = 4096U);

    pf_Status submitText(
        std::string_view jsonText,
        pf_ProblemInput_Commit& commit,
        pf_ProblemInput_Report& report,
        const pf_ProblemInput_Options& options = pf_ProblemInput_Options());

    pf_Status submitValue(
        const pf_JsonValue& document,
        pf_ProblemInput_Commit& commit,
        pf_ProblemInput_Report& report,
        const pf_ProblemInput_Options& options = pf_ProblemInput_Options());

    pf_Status submitFile(
        const std::string& fileName,
        pf_ProblemInput_Commit& commit,
        pf_ProblemInput_Report& report,
        pf_ProblemInput_Options options = pf_ProblemInput_Options());

    pf_Status submitProblem(
        const pf_ProblemDefinition& problem,
        pf_ProblemInput_Commit& commit,
        pf_ProblemInput_Report& report,
        const pf_ProblemInput_Options& options = pf_ProblemInput_Options());

    pf_Status applyUpdate(
        const pf_ProblemUpdate& update,
        pf_ProblemInput_Commit& commit,
        pf_ProblemInput_Report& report,
        const pf_ProblemInput_Options& options = pf_ProblemInput_Options());

    /**
     * Decide whether an update may be applied while services are running,
     * WITHOUT applying it.
     *
     * The update is evaluated exactly as applyUpdate would evaluate it -- same
     * optimistic-concurrency checks, same patch, same full re-parse and
     * re-validation of the candidate, same ChangeSet -- against a COPY that is
     * discarded.  Nothing is committed and no observer fires whatever the
     * verdict, so a caller may ask this question of a live manager freely.
     *
     * The optimistic-concurrency rejection still fires FIRST: an update built
     * against a stale revision is refused before any runtime rule is consulted,
     * because the change set of a stale update describes a diff that is never
     * going to be applied.
     *
     * On top of that, against the supplied runtime summary:
     *
     *   U1  update.running_paradigm_change   a boundary's paradigm or binding
     *                                        changed and its child subtree holds
     *                                        a Solving or Paused node
     *   U2  update.running_placement_change  a placement changed on such a subtree
     *   U3  update.running_solver_change     a solver engine or kind changed on
     *                                        such a subtree
     *   U4  update.running_node_removal      a node with running descendants is
     *                                        removed
     *
     * U1 through U3 are waived by update.interrupt == always: the operator has
     * said to interrupt the solve, so disturbing it is the instruction rather
     * than the accident.  U4 is not waivable -- interrupting a solve still
     * leaves the removed node's descendants with no parent to report to.
     *
     * Model- and data-only changes (U5) are legal against a running solve; the
     * caller acts on the commit's requiresSolveInterrupt as it does today.
     */
    pf_Status validateUpdateAgainstRuntime(
        const pf_ProblemUpdate& update,
        const pf_RuntimeTopologySummary& summary,
        pf_ProblemInput_Report& report,
        const pf_ProblemInput_Options& options = pf_ProblemInput_Options()) const;

    std::shared_ptr<const pf_ProblemDefinition> snapshot() const;
    std::uint64_t revision() const noexcept;
    std::string contentHash() const;

    /** Wait until a committed snapshot reaches at least minimumRevision. */
    std::shared_ptr<const pf_ProblemDefinition> waitForRevision(
        std::uint64_t minimumRevision,
        std::chrono::milliseconds timeout) const;

    /**
     * Observer notifications are serialized in commit order and invoked
     * outside the state mutex.  A callback may safely call back into the
     * manager; such nested notifications are queued behind the current one.
     */
    void setObserver(Observer observer);
    void clear();

private:
    friend class pf_ProblemInput_Manager_TestAccess;

    /** Deterministic private seam used only by concurrency regression tests. */
    void setBeforeUpdateCommitHookForTesting(std::function<void()> hook);

    /**
     * The whole of applyUpdate except the commit: normalize the update, take
     * the active snapshot, run the optimistic-concurrency checks, apply the
     * payload to a copy, re-parse and re-validate it, and classify the diff.
     *
     * applyUpdate calls it and then commits; validateUpdateAgainstRuntime calls
     * it and throws the candidate away.  Sharing the body is the point: a
     * dry-run that diverged from the real path would be answering a different
     * question from the one the caller asked.
     */
    pf_Status evaluateUpdate(
        const pf_ProblemUpdate& suppliedUpdate,
        pf_ProblemInput_Report& report,
        const pf_ProblemInput_Options& options,
        std::shared_ptr<const pf_ProblemDefinition>& base,
        pf_ProblemUpdate& normalizedUpdate,
        pf_ProblemDefinition& parsedCandidate,
        pf_ProblemInput_ChangeSet& changes) const;

    pf_Status dispatchParsedDocument(
        const pf_ProblemInput_Document& document,
        pf_ProblemInput_Commit& commit,
        pf_ProblemInput_Report& report,
        const pf_ProblemInput_Options& options);

    pf_Status commitDefinition(
        pf_ProblemDefinition problem,
        pf_ProblemInput_Commit& commit,
        pf_ProblemInput_Report& report,
        pf_InterruptDirective directive,
        bool fullReplacement);

    static pf_ProblemInput_ChangeSet describeChanges(
        const pf_JsonValue* previous,
        const pf_JsonValue& current);

    struct PendingNotification
    {
        Observer observer;
        pf_ProblemInput_Commit commit;
    };

    void rememberUpdateIdLocked(const std::string& updateId);
    bool queueNotificationLocked(const pf_ProblemInput_Commit& commit);
    void dispatchNotifications() noexcept;

    mutable std::mutex m_Mutex;
    mutable std::condition_variable m_Condition;
    std::shared_ptr<const pf_ProblemDefinition> m_Active;
    Observer m_Observer;
    std::set<std::string> m_AppliedUpdateIds;
    std::deque<std::string> m_AppliedUpdateOrder;
    std::size_t m_MaxRememberedUpdateIds;
    std::deque<PendingNotification> m_PendingNotifications;
    bool m_DispatchingNotifications = false;
    // The test seam remains private and empty during ordinary application use.
    std::function<void()> m_BeforeUpdateCommitHook;
};
