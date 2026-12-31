//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include <atomic>
#include <functional>
#include <string>

#include "pf_FailurePolicy.h"
#include "pf_Globals.h"
#include "pf_RuntimeEvent.h"

/**
* Which of the two canonical machines an instance implements.
*
* The transition tables are transcribed from
* tests/fixtures/pf_solver_state_transitions.csv, in CSV order, so that a diff
* of the table against the CSV reads line by line. The CSV's machine names map
* rf_RmpSolverStateMachine -> pf_RmpSolverStateMachine and likewise for Subprob.
*/
enum class pf_SolverMachineKind
{
	Rmp,
	Subprob
};

/**
* What the machine did with a trigger.
*
*   - \p Applied - the transition fired; run the action, then adopt toState.
*   - \p Deferred - the deferred-command rule applies; queue a copy of the
*     command with the returned release tag and leave the state alone.
*   - \p Rejected - no legal transition; the state is unchanged and the caller
*     emits a structured error.
*   - \p NoOp - the row exists and does nothing (the diagrams' explicit no-op).
*   - \p PolicyDependent - the destination is chosen by a policy hook rather
*     than by the table; the owning manager resolves it with resolvePolicyDependent().
*/
enum class pf_TransitionOutcome
{
	Applied,
	Deferred,
	Rejected,
	NoOp,
	PolicyDependent
};

/**
* Where a deferred command waits. The tag comes from the CSV action name:
* queue_until_completed_or_none, queue_until_waiting_subprob_solution (which is
* the legacy st_WAITING_COSTS) and queue_until_waiting_reduced_costs (legacy
* st_WAITING_PRICES).
*/
enum class pf_DeferralTag
{
	until_completed_or_none,
	until_waiting_costs,
	until_waiting_prices
};

// The policy applied when a subproblem does not answer (ruling N4), per
// subproblem. The enum lives in pf_FailurePolicy.h with its compound Retry
// form, precedence chain and resolution table; it is included here so that
// every include of this header compiles with it. See
// docs/design/DESIGN_FAILURE_POLICY.md for the vocabulary: Substitute, not
// Ignore, and Abort, with no Fail alias.

/**
* The result of one dispatch.
*
* \p actionName is the CSV action name for the row that fired, or an empty
* string when nothing fired. It is what the action sink receives, and what the
* manager switches on to run the matching action method.
*/
struct pf_TransitionResult
{
	pf_TransitionOutcome outcome = pf_TransitionOutcome::Rejected;
	pfSolver_ns::solverStates toState = pfSolver_ns::st_NONE;
	std::string actionName;
	pf_DeferralTag deferralTag = pf_DeferralTag::until_completed_or_none;
	bool hasDeferralTag = false;

	/** True when the trigger is spelled in this machine's table at all. */
	bool triggerIsKnown = false;
};

/**
* The formal solver state machine.
*
* Standalone by construction: it depends on pf_Globals.h, pf_RuntimeEvent.h and
* the standard library, and knows nothing about DDS, DIP, SYMPHONY or either
* solver manager. Everything service-specific arrives through the two
* std::function's supplied at construction.
*
* Usage:
*
* \code
*     pf_SolverStateMachine machine(
*         pf_SolverMachineKind::Rmp,
*         [this](const std::string& guardName) { return resolveGuard(guardName); },
*         [this](const std::string& actionName) { runAction(actionName); });
*
*     const pf_TransitionResult result = machine.dispatchCommand(command, hiPri);
*     switch (result.outcome) { ... }
* \endcode
*
* Thread safety: the current state is a std::atomic, but a dispatch is a
* read-modify-write across the table plus a guard call plus an action call, so
* concurrent dispatches must be serialised by the owning manager. Both managers hold a
* mutex for exactly the duration of a dispatch, and never across a DDS publish
* or a solver call.
*/
class pf_SolverStateMachine
{
public:

	using GuardResolver = std::function<bool(const std::string& guardName)>;
	using ActionSink = std::function<void(const std::string& actionName)>;

	pf_SolverStateMachine(
		pf_SolverMachineKind kind,
		GuardResolver guardResolver,
		ActionSink actionSink);

	/** The machine's canonical name, e.g. "pf_RmpSolverStateMachine". */
	const char* machineName() const;

	pf_SolverMachineKind kind() const;

	pfSolver_ns::solverStates state() const;

	/**
	* TEST-ONLY SEAM. Places the machine directly in a state without running a
	* transition.
	*
	* Compiled unconditionally so that tests/unit/pf_SolverStateMachine_Tests.cpp
	* can construct a machine in every from_state named by the CSV without
	* having to reach that state through a real solve. No production call site
	* uses it, and none may: production state changes go through dispatch only.
	*/
	void setStateForTest(pfSolver_ns::solverStates state);

	/**
	* Dispatches an external command. \p highPriority supplies the value of the
	* high_priority guard, which only the cmd_ALERT rows consult.
	*/
	pf_TransitionResult dispatchCommand(pfCmd_ns::cmdId command, bool highPriority);

	/** Dispatches an internal runtime event. */
	pf_TransitionResult dispatchEvent(pf_RuntimeEvent runtimeEvent);

	/**
	* Completes a PolicyDependent transition by adopting the state the policy
	* chose. Only legal immediately after a dispatch that returned
	* PolicyDependent; calling it at any other time is a programming error and
	* is reported as one. A transition applied since that dispatch -- a halt --
	* has cancelled the pending decision: a resolve after it is refused, and the
	* applied transition's state stands.
	*/
	bool resolvePolicyDependent(pfSolver_ns::solverStates toState);

	/** True when \p command appears anywhere in this machine's table. */
	bool isKnownCommand(pfCmd_ns::cmdId command) const;

	/** True when \p runtimeEvent appears anywhere in this machine's table. */
	bool isKnownEvent(pf_RuntimeEvent runtimeEvent) const;

	/** The CSV spelling of a state, e.g. "st_SENDING_REDUCED_COSTS". */
	static const char* stateName(pfSolver_ns::solverStates state);

	/** The legacy enum spelling of a state, e.g. "st_SENDING_PRICES". */
	static const char* legacyStateName(pfSolver_ns::solverStates state);

	/** The CSV spelling of a command, e.g. "cmd_SOLVE". */
	static const char* commandName(pfCmd_ns::cmdId command);

	/**
	* Maps a CSV state name (either the corrected name or the legacy name) onto
	* the enum. Returns false when the name is not a state.
	*/
	static bool stateFromName(const std::string& name, pfSolver_ns::solverStates& state);

	/** Maps a CSV command name onto the command id. */
	static bool commandFromName(const std::string& name, pfCmd_ns::cmdId& command);

	/** Maps a CSV event name onto the enum. */
	static bool eventFromName(const std::string& name, pf_RuntimeEvent& runtimeEvent);

private:

	pf_SolverMachineKind m_Kind;
	GuardResolver m_GuardResolver;
	ActionSink m_ActionSink;
	std::atomic<pfSolver_ns::solverStates> m_State{ pfSolver_ns::st_NONE };
	bool m_PolicyDependentPending = false;

	pf_TransitionResult dispatch(
		pfSolver_ns::solverStates fromState,
		pfCmd_ns::cmdId command,
		bool isCommand,
		pf_RuntimeEvent runtimeEvent,
		bool highPriority);
};
