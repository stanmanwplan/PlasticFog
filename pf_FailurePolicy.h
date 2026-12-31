//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include <cstdint>
#include <map>
#include <mutex>
#include <set>
#include <string>

/**
* The per-subproblem missing-subproblem failure policy (design memo
* docs/design/DESIGN_FAILURE_POLICY.md, rulings P1-P6).
*
* The response to "no solution came back for block B this round" is determined
* by the SUBPROBLEM'S CONFIGURED POLICY, not by which mechanism failed. A reply
* timeout, a failed publish and an explicitly reported subproblem failure all
* converge on one internal outcome (pf_NoSolutionOutcome) carrying the cause as
* data; the policy then decides what happens.
*
* Why these names:
*
*   - Substitute, not Ignore. The framework is not ignoring anything, it is
*     substituting a master-side approximation, and the honest name is what
*     lets a user reason about whether that is acceptable for their block.
*   - Abort, with no Fail alias. The memo (B4) establishes that no
*     configuration, test or service main depends on the name Fail.
*/
enum class pf_MissingSubproblemPolicy
{
	/**
	* Price the block locally via DIP's per-block CBC fallback and continue.
	* This is the proven reply-timeout behaviour and the DEFAULT, for
	* backward compatibility. Resolves the machine to st_RUNNING_SOLVER.
	*
	* Whether Substitute should remain the SHIPPING default for the COIN-OR
	* release is an open product decision recorded in the memo (P2).
	*/
	Substitute,

	/**
	* Re-publish the same request up to n times before falling through to
	* `then`. Meaningful for the WriteFailure cause only -- see
	* pf_MissingSubproblemPolicySpec::retryAppliesTo().
	*/
	Retry,

	/**
	* Terminate the solve and return control to the application with a
	* structured cause. Resolves the machine to st_NONE, which is exactly what
	* transition-fixture row RMP-18 describes.
	*/
	Abort
};

/**
* Which mechanism produced the converged no-solution outcome. This is DATA
* carried alongside the outcome (P1); it never branches the control flow, which
* is the policy's job. P6's diagnostics fold into the same record.
*/
enum class pf_NoSolutionCause
{
	/** The subproblem service did not answer inside the reply deadline. */
	ReplyTimeout,

	/** The reduced-cost request never left this process. */
	WriteFailure,

	/**
	* The peer answered, but the answer is unusable: an empty or lost reply, or
	* an explicit PF_SERVICE_STATUS naming a solver failure.
	*/
	ReportedFailure,

	/**
	* The peer answered a pricing request with SubproblemPaused: it is alive,
	* it received the request, and it is deliberately not solving (ruling D5).
	*
	* This is a CAUSE, not a mechanism, and that is the entire point of ruling
	* D6. A paused child produces no column, and "no column this round" is a
	* question the per-subproblem policy already answers -- so pause reuses
	* pf_ResolveNoSolution untouched rather than introducing a parallel
	* reaction path. Substitute (the default) approximates the block master-
	* side and carries on; Abort refuses to approximate it, which is the right
	* answer for an operator who paused a child precisely because its real
	* answer matters.
	*
	* What DOES differ from every other cause is reversibility: the skip a
	* Paused substitution installs is cleared when SubproblemResumed arrives,
	* so the block re-enters the next round. See pf_ResultsSubstitution's
	* reincludedAtRound.
	*/
	Paused,

	/**
	* The peer reported itself stopped (cmd_HALT/cmd_STOP reached it) rather
	* than paused. Identical policy treatment to Paused -- it is still "no
	* column this round" -- but it is NOT reversible: nothing republishes a
	* Stopped block, because nothing resumes a stopped one.
	*/
	Stopped,

	/**
	* The child had not reported state.module_adopted for
	* the campaign when the master's readiness window closed, so nothing is
	* published to it (docs/design/readiness_barrier.md). It is an ordinary
	* no-solution outcome -- the policy decides it -- with one rule of its own:
	* the BUILT-IN default resolves it to Abort (pf_ApplyChildrenNotReadyDefault()),
	* because a campaign whose children are not ready has no answer.
	*/
	ChildrenNotReady,

	/**
	* The master's share of the application's results
	* window is spent before a wait for a child can begin: the campaign has
	* no one left to answer. A TERMINAL, not a per-child verdict -- the master
	* resolves it to Abort whatever the child's policy says, records it once
	* per campaign with its OWN scope (transport.window_exhausted), and never
	* times the remaining children out one by one at a 1 s floor.
	*/
	WindowExhausted,

	/**
	* The service's stop flag ended a wait the campaign
	* is parked in (pf_StopWait.h): the service is leaving. A TERMINAL, as
	* WindowExhausted is -- Abort whatever the child's policy says, recorded
	* once per campaign with the master's OWN scope
	* (transport.service_stopping), never retried and never a timeout.
	*/
	ServiceStopping
};

/** The pf_Error code string that matches a cause, for PF_SERVICE_STATUS. */
const char* pf_NoSolutionCauseToErrorCode(pf_NoSolutionCause cause) noexcept;

/** The provenance/report spelling of a cause: "reply_timeout" etc. */
const char* pf_NoSolutionCauseToString(pf_NoSolutionCause cause) noexcept;

/** The report spelling of a policy: "substitute" | "retry" | "abort". */
const char* pf_MissingSubproblemPolicyToString(pf_MissingSubproblemPolicy policy) noexcept;

/**
* SUBSTITUTE IS INVALID FOR A RESOURCE CHILD.
*
* Substitute is honest on the price path because there IS a local surrogate: a
* block whose subproblem does not answer can be priced by DIP's internal CBC
* fallback, which is a fair approximation for replicated data and is recorded
* as a degradation either way (ruling P3).
*
* There is no such surrogate for a CUT. A resource child answers with a
* constraint the master must adopt or abandon correctness, and the master
* cannot manufacture one locally: it does not hold the child's recourse model,
* and inventing a cut would either exclude feasible allocations (wrong answer,
* reported as optimal) or exclude none (a bound that ignores the child's cost
* entirely, also reported as optimal). Both are confidently wrong rather than
* degraded, which is the distinction ruling P3 exists to preserve.
*
* So the resource path's default is Abort, and a definition that REQUESTS
* Substitute for a resource boundary is refused at validation rather than
* honoured at runtime. This predicate is the single place that rule lives, so
* the validator and the runtime assert the same thing rather than two things
* that agree today.
*
* Retry remains legal and remains subject to retryAppliesTo(): re-publishing an
* allocation to a child that never received it is a reasonable thing to do.
*/
bool pf_PolicyIsValidForResourceChild(pf_MissingSubproblemPolicy policy) noexcept;

/** The refusal text, spelled once so the validator and the runtime agree. */
const char* pf_ResourceSubstituteRefusalText() noexcept;

/**
* SUBSTITUTE IS INVALID FOR A MID CHILD, and for a reason that
* is the price path's own rather than a second copy of the resource rule above.
*
* Substitute means "price this block from DIP's LOCAL copy of it" -- the rows
* the parent's own compile unit holds for that child. For a LEAF that local
* copy is the author's statement of the child's model (its staged unit is the
* parent's stub prefaced to its template), which the service may tighten, so a
* campaign that prices on it ends `feasible` / `unproven` and names the stand-in.
*
* For a MID the copy is known to fall short. A mid's subtree adds rows the parent's unit never saw
* -- its own coupling rows, its children's one-choice rows, its cap -- so the
* parent's copy is a strict RELAXATION of what the mid can actually realize.
* Pricing from it manufactures columns the child could never propose, and the
* master keeps the cheapest of them: measured on d3-dwdw-symphony as
* `optimal 4.0` against a true optimum of 6.0. That is not a degraded answer,
* it is a confidently wrong one, which is the distinction ruling P3 exists to
* preserve -- the same distinction, reached by a different route, that makes
* Substitute invalid for a resource child.
*
* This is the failure-policy half of the COLUMN-PROVENANCE RULE whose other
* half is InitVarsLimit=0: together they say that every column of a remote
* block is proposed by the child that owns it, on the normal path and on the
* degraded one alike. Closing only the init path would leave the same wrong
* answer reachable through a mid that merely times out.
*
* Retry remains legal for exactly the resource rule's reason.
*/
bool pf_PolicyIsValidForMidChild(pf_MissingSubproblemPolicy policy) noexcept;

struct pf_MissingSubproblemPolicySpec;

/**
* THE RULE ABOVE, APPLIED TO A RESOLVED SPEC. The
* builder stamps `pf.children.mids` on every parent master that has one,
* the RMP manager hands the set to pf_FailurePolicyTable::setMidChildren(), and
* resolve() passes each mid child's spec through this function.
*
* A head of Substitute becomes Abort with source "mid_default"; a Retry whose
* terminal disposition is Substitute keeps its retries and has Abort put in the
* terminal slot alone (the resource rule's field-by-field forcing, for the same
* reason). `refusedExplicitSubstitute` is set only when a level of the chain
* other than the built-in default ASKED for Substitute as the head policy --
* the one case the table reports as configuration.mid_child_policy_invalid.
* A spec that is already legal is returned unchanged.
*/
pf_MissingSubproblemPolicySpec pf_ApplyMidChildRule(
	const pf_MissingSubproblemPolicySpec& resolved,
	bool& refusedExplicitSubstitute);

/**
* THE RESOURCE RULE, APPLIED TO A RESOLVED SPEC: what the RMP manager installs
* for each resource child (pf_PolicyIsValidForResourceChild() above).
*
* A spec whose head and terminal policies are both valid for a resource child
* is returned unchanged, and `forced` is false. Any other is forced FIELD BY
* FIELD, not wholesale: an invalid head becomes Abort, the terminal slot
* becomes Abort and the source "resource_default". Retry is legal for a
* resource child, so a configured `retry:3` whose only fault is an unstated
* terminal disposition keeps its retries and has Abort put in the terminal
* slot alone; replacing the whole spec would abort on its first occurrence a
* WriteFailure the operator asked to have re-published.
*/
pf_MissingSubproblemPolicySpec pf_ApplyResourceChildRule(
	const pf_MissingSubproblemPolicySpec& resolved,
	bool& forced);

/**
* THE CAUSE A MID'S RULE SEES BY NAME.
*
* A mid whose inner campaign ended -- by a cap, a limit, a stall or any engine
* status -- with no feasible incumbent publishes NO column. It fails its
* parent's request through its one failure record (code solver.invalid_result,
* so the parent parks a ReportedFailure outcome and the rule above decides:
* Abort by default, PF_MISSING_SUBPROB_POLICY and the per-child keys governing
* as for any mid child). This is that record's engine message, the text the
* parent's serviceErrors carries after `termination=<innerStatus>`:
*
*   mid.no_incumbent: the inner campaign ended with no feasible incumbent, so
*   the mid publishes no column (inner_status=<s>, iterations=<n>,
*   policy=<innerSolvePolicy>, bound=<cap, 0 for converged>, incumbent=none)
*
* Commas, never ';': the failure-detail grammar splits on "; ".
*/
std::string pf_MidNoIncumbentMessage(
	const std::string& innerStatus,
	long long iterations,
	const std::string& policy,
	int bound);

/**
* THE CHILDREN-NOT-READY DEFAULT, applied to a resolved
* spec for an outcome whose cause is pf_NoSolutionCause::ChildrenNotReady.
*
* A spec whose source is the built-in "default" becomes Abort with source
* "children_not_ready_default": the built-in Substitute would price, for the
* whole campaign, a block whose child the topology says is there and which
* never adopted the campaign's module -- a campaign whose children are not
* ready has no answer. A policy the document or the environment CONFIGURED is
* returned unchanged and decides the outcome as it decides every other cause;
* a mid child and a resource child are already Abort by their own rules.
* pf_ResolveNoSolution() treats the cause as any other: it changes the answer
* only through retryAppliesTo() once the spec is resolved.
*/
pf_MissingSubproblemPolicySpec pf_ApplyChildrenNotReadyDefault(
	const pf_MissingSubproblemPolicySpec& resolved);

/**
* The refusal text, spelled once so the validator and the runtime agree.
*
* INLINE, unlike pf_ResourceSubstituteRefusalText()'s out-of-line twin, because
* this one's validator is pf_ProblemGraph_Builder, which is linked into pf_App
* -- a target that does not link pf_FailurePolicy.cpp and has no reason to.
* The resource rule pays for that by spelling its message a second time in
* pf_ProblemInput.cpp; one spelling in a header is the cheaper way to keep the
* validator and the runtime saying the same sentence.
*/
inline const char* pf_MidSubstituteRefusalText() noexcept
{
	return "A boundary whose child is a MID node cannot use the 'substitute' policy: "
	       "substituting prices the block from the parent's local copy of it, which for "
	       "a mid is a relaxation of the child's whole subtree, so the master would keep "
	       "a column the child cannot realize and report a wrong answer as an optimal "
	       "one rather than as a degraded one. Use 'abort' (the default for a mid child) "
	       "or 'retry'.";
}

/**
* One converged no-solution outcome. Every mechanism in the memo's P1 table
* produces one of these, and exactly one function consumes them.
*/
struct pf_NoSolutionOutcome
{
	int blockId = -1;
	unsigned long long subprobServiceId = 0ULL;
	pf_NoSolutionCause cause = pf_NoSolutionCause::ReplyTimeout;
	unsigned long iterCount = 0UL;

	/** P6 diagnostics. Never fabricated: -1 means "not measured". */
	long long waitedMilliseconds = -1;
	int round = -1;

	/** Liveliness/heartbeat age in seconds, or -1 when not known. */
	long long heartbeatAgeSeconds = -1;

	std::string detail;
};

/**
* A resolved policy for one subproblem, including the compound Retry form and
* the provenance of the decision.
*
* Textual form accepted by parse():
*
*   substitute | abort | retry
*   retry:N | retry:N:BACKOFF_MS | retry:N:then=abort | retry:N:BACKOFF_MS:then=abort
*
* Case-insensitive. `ignore` and `fail` are accepted as DEPRECATED aliases of
* `substitute` and `abort` so an operator who learned the earlier names is warned
* rather than silently misconfigured.
*/
struct pf_MissingSubproblemPolicySpec
{
	pf_MissingSubproblemPolicy policy = pf_MissingSubproblemPolicy::Substitute;

	/** Retry only. Number of re-publishes before `retryThen` applies. */
	unsigned int retryCount = 1U;
	unsigned int retryBackoffMilliseconds = 100U;
	pf_MissingSubproblemPolicy retryThen = pf_MissingSubproblemPolicy::Substitute;

	/**
	* Where this value came from, for the decision log:
	* "attribute" | "env:PF_SUBPROB_POLICY_<id>" | "env:PF_MISSING_SUBPROB_POLICY"
	* | "default".
	*/
	std::string source = "default";

	/** True when a deprecated name (ignore/fail) is used. */
	bool usedDeprecatedAlias = false;

	/**
	* Retry is meaningful for WriteFailure ONLY, and the memo (P2) sets out why:
	* the subproblem-side monotonic stale-price guard drops a re-publish at the
	* same iterCount if the peer already received the original, so under
	* RELIABLE transport a reply-timeout retry burns a second full deadline to
	* re-ask a question that is already delivered. A reported failure re-asks
	* an identical question and gets an identical answer. Only a write failure
	* means the original never left, and only then is a re-publish the peer's
	* FIRST sight of that iterCount.
	*/
	static bool retryAppliesTo(pf_NoSolutionCause cause) noexcept
	{
		// Written as an exhaustive switch rather than a single equality so that
		// adding a cause is a COMPILE-TIME question -- "could a re-publish
		// possibly help for this one?" -- instead of silently inheriting
		// "false" from a comparison that never mentioned it.
		switch (cause)
		{
		case pf_NoSolutionCause::WriteFailure:
			return true;

		case pf_NoSolutionCause::ReplyTimeout:
		case pf_NoSolutionCause::ReportedFailure:
			return false;

		// Re-publishing to a paused or stopped peer re-asks a question it
		// has already declined to answer, and it will decline identically for
		// as long as the flag is set. Retry would burn its whole budget and
		// arrive at the configured then-policy having changed nothing. The
		// route back for a paused block is SubproblemResumed clearing the
		// skip, which is a re-inclusion, not a retry.
		case pf_NoSolutionCause::Paused:
		case pf_NoSolutionCause::Stopped:
			return false;

		// Nothing is published to a child that never adopted, but
		// a re-publish at the same iteration would reach a child that still
		// holds the previous campaign's watermark -- the very discard the
		// barrier exists to prevent. Not retried.
		case pf_NoSolutionCause::ChildrenNotReady:
			return false;

		// The window is spent: there is no time left to re-ask in.
		case pf_NoSolutionCause::WindowExhausted:
			return false;

		// The service is leaving: nobody will wait for the re-ask.
		case pf_NoSolutionCause::ServiceStopping:
			return false;
		}
		return false;
	}

	/** The policy that actually applies once retries are spent or inapplicable. */
	pf_MissingSubproblemPolicy effectiveAfterRetry() const noexcept
	{
		return (policy == pf_MissingSubproblemPolicy::Retry) ? retryThen : policy;
	}

	/** Human-readable, round-trippable through parse(). */
	std::string toString() const;

	/**
	* Parses \p text. Returns false and leaves \p out untouched when the text is
	* not a policy; the caller reports and falls back rather than guessing.
	*/
	static bool parse(const std::string& text, pf_MissingSubproblemPolicySpec& out);
};

/**
* What one converged outcome resolves to, once its cause and its configured
* policy are both known. This is the memo's mechanism x policy matrix as a
* value, and it is what the unit tests drive as a table -- so a new policy value
* cannot be added without a test row for it.
*/
enum class pf_NoSolutionResolution
{
	/** Price the block locally and continue; machine -> st_RUNNING_SOLVER. */
	Substitute,

	/** Re-publish and keep waiting; machine stays in the waiting state. */
	Retry,

	/** Terminate the solve; machine -> st_NONE. */
	Abort
};

const char* pf_NoSolutionResolutionToString(pf_NoSolutionResolution resolution) noexcept;

/**
* THE decision function. Given a configured policy and the cause that actually
* occurred, says what happens.
*
* This is ruling P1 made executable: the cause is an INPUT, never a branch. Every
* mechanism in the memo's table reaches this one function, and the only way the
* cause can change the answer is through
* pf_MissingSubproblemPolicySpec::retryAppliesTo() -- which is a statement about
* whether a re-publish could possibly help, not about which mechanism is more
* serious than which.
*/
pf_NoSolutionResolution pf_ResolveNoSolution(
	const pf_MissingSubproblemPolicySpec& spec,
	pf_NoSolutionCause cause) noexcept;

/**
* Aggregation across one pricing round (memo section 3): Abort beats Retry beats
* Substitute.
*
* A single block whose configured policy says an approximation here is
* unacceptable cannot be overruled by another block that is content to be
* approximated. Exposed so the table test can assert the ordering directly
* rather than inferring it from a solve.
*/
pf_NoSolutionResolution pf_AggregateResolutions(
	pf_NoSolutionResolution left,
	pf_NoSolutionResolution right) noexcept;

/**
* Resolves the effective policy for a subproblem service id, applying the
* memo's P5 precedence chain:
*
*     per-subproblem attribute   (pf_ProblemServiceBindingSpec::missingPolicy)
*   > per-subproblem env         (PF_SUBPROB_POLICY_<serviceId>)
*   > global env                 (PF_MISSING_SUBPROB_POLICY)
*   > built-in default           (Substitute)
*
* The four-level chain (rather than P5's three) exists because the e2e harness
* drives the LEGACY .zpl submission path, which never builds a
* pf.problem_definition.v1 document and so cannot carry the attribute at all
* (memo B7). PF_SUBPROB_POLICY_<serviceId> is therefore a first-class
* configuration mechanism with its own precedence slot, not a harness-only shim.
*
* Thread safety: resolve() is called from the DIP-calling thread and from the
* solver manager's action sink, so the attribute map and the resolution cache
* are guarded. Environment variables are read once per (chain level, id) and
* cached, so a run cannot see the chain change under it.
*/
class pf_FailurePolicyTable
{
public:

	pf_FailurePolicyTable() = default;

	/**
	* Installs a per-subproblem attribute, the highest-precedence level. Called
	* by the generalized submission path once the problem definition is
	* committed; the legacy path installs nothing and the chain falls through.
	*/
	void setAttributePolicy(
		unsigned long long subprobServiceId,
		const pf_MissingSubproblemPolicySpec& spec);

	/** The resolved policy for one subproblem, with its source recorded. */
	pf_MissingSubproblemPolicySpec resolve(unsigned long long subprobServiceId) const;

	/**
	* Whether a block already resolved by Substitute is skipped for the rest of
	* the solve (memo B5). ON by default; PF_SUBSTITUTE_ROUND_SKIP=0
	* re-publishes to a dead block every round instead.
	*
	* This is part of Substitute's DEFINITION, not a global setting: it is right
	* for a policy that has already declared a master-side approximation
	* acceptable, and would be wrong for Retry.
	*/
	static bool substituteRoundSkipEnabled();

	/**
	* The child services that are MIDS, read by the RMP manager
	* from the builder's `pf.children.mids` stamp. resolve() applies
	* pf_ApplyMidChildRule() to every one of them, whatever level of the chain
	* decided it, so a mid child is never substituted. Replaces the set and
	* clears the cache: a new module is a new tree.
	*/
	void setMidChildren(const std::set<unsigned long long>& midChildServiceIds);

	/** Clears the resolution cache. Test seam; no production caller. */
	void clearCacheForTest();

private:

	mutable std::mutex m_Mutex;
	std::map<unsigned long long, pf_MissingSubproblemPolicySpec> m_Attributes;
	mutable std::map<unsigned long long, pf_MissingSubproblemPolicySpec> m_Cache;
	std::set<unsigned long long> m_MidChildren;

	/** Uncached resolution; m_Mutex must be held. */
	pf_MissingSubproblemPolicySpec resolveLocked(unsigned long long subprobServiceId) const;
};
