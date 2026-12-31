//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_SolverStateMachine.h"

#include "pf_Error.h"

#include <cstring>

namespace
{
	// Shorthands used only by the table below, so that each transcribed row fits
	// on one line and lines up with its CSV counterpart.
	using St = pfSolver_ns::solverStates;
	using Ev = pf_RuntimeEvent;

	constexpr bool kCommand = true;
	constexpr bool kEvent = false;

	/**
	* One transcribed CSV row.
	*
	* \p trigger holds a pfCmd_ns::cmdId when \p isCommand is true, and the
	* integer value of a pf_RuntimeEvent otherwise. \p toState is meaningless
	* when \p policyDependent is set.
	*/
	struct pf_TransitionRow
	{
		pf_SolverMachineKind kind;
		St fromState;
		bool isCommand;
		int trigger;
		const char* guardName;
		const char* actionName;
		St toState;
		bool policyDependent;
	};

	constexpr int ev(Ev runtimeEvent)
	{
		return static_cast<int>(runtimeEvent);
	}

	// =======================================================================
	// The transition table.
	//
	// Transcribed from tests/fixtures/pf_solver_state_transitions.csv IN CSV
	// ORDER. Grouped command cells are expanded to one entry per command, in
	// the order the CSV lists them, so a diff of this table against the CSV
	// reads line by line. Do not reorder; if the CSV changes, change this in
	// the same place and the CSV-driven test will confirm the pair still agree.
	//
	// The CSV's target state names map onto the frozen legacy enum:
	//     st_SENDING_REDUCED_COSTS    -> st_SENDING_PRICES
	//     st_WAITING_SUBPROB_SOLUTION -> st_WAITING_COSTS
	//     st_SENDING_SUBPROB_SOLUTION -> st_SENDING_COSTS
	//     st_WAITING_REDUCED_COSTS    -> st_WAITING_PRICES
	// =======================================================================
	constexpr pf_TransitionRow kTransitions[] =
	{
		// ---------------- rf_RmpSolverStateMachine ----------------

		{ pf_SolverMachineKind::Rmp, St::st_NONE, kCommand, pfCmd_ns::cmd_SETUP,  "setup_successful",  "setup_or_select_rmp", St::st_READY, false },
		{ pf_SolverMachineKind::Rmp, St::st_NONE, kCommand, pfCmd_ns::cmd_SELECT, "select_successful", "setup_or_select_rmp", St::st_READY, false },
		{ pf_SolverMachineKind::Rmp, St::st_NONE, kCommand, pfCmd_ns::cmd_NONE,   "",                  "no_op",               St::st_NONE,  false },

		// {cmd_ADD,cmd_REMOVE,cmd_LOAD,cmd_SAVE,cmd_ALERT,cmd_MESSAGE}
		{ pf_SolverMachineKind::Rmp, St::st_NONE, kCommand, pfCmd_ns::cmd_ADD,     "", "handle_async_without_state_change", St::st_NONE, false },
		{ pf_SolverMachineKind::Rmp, St::st_NONE, kCommand, pfCmd_ns::cmd_REMOVE,  "", "handle_async_without_state_change", St::st_NONE, false },
		{ pf_SolverMachineKind::Rmp, St::st_NONE, kCommand, pfCmd_ns::cmd_LOAD,    "", "handle_async_without_state_change", St::st_NONE, false },
		{ pf_SolverMachineKind::Rmp, St::st_NONE, kCommand, pfCmd_ns::cmd_SAVE,    "", "handle_async_without_state_change", St::st_NONE, false },
		{ pf_SolverMachineKind::Rmp, St::st_NONE, kCommand, pfCmd_ns::cmd_ALERT,   "", "handle_async_without_state_change", St::st_NONE, false },
		{ pf_SolverMachineKind::Rmp, St::st_NONE, kCommand, pfCmd_ns::cmd_MESSAGE, "", "handle_async_without_state_change", St::st_NONE, false },

		{ pf_SolverMachineKind::Rmp, St::st_READY, kCommand, pfCmd_ns::cmd_SOLVE,  "rerun_allowed",      "begin_rmp_solve",                          St::st_RUNNING_SOLVER, false },
		{ pf_SolverMachineKind::Rmp, St::st_READY, kCommand, pfCmd_ns::cmd_UPDATE, "update_successful",  "update_current_rmp",                       St::st_READY,          false },
		{ pf_SolverMachineKind::Rmp, St::st_READY, kCommand, pfCmd_ns::cmd_WAIT,   "update_successful",  "refresh_current_rmp_subprob_solution_view", St::st_READY,         false },
		{ pf_SolverMachineKind::Rmp, St::st_READY, kCommand, pfCmd_ns::cmd_HALT,   "",                   "halt_to_idle",                             St::st_NONE,           false },

		{ pf_SolverMachineKind::Rmp, St::st_RUNNING_SOLVER, kEvent,   ev(Ev::ev_generated_reduced_costs), "max_iters_not_reached", "publish_reduced_costs_to_subproblems",      St::st_SENDING_PRICES, false },
		{ pf_SolverMachineKind::Rmp, St::st_RUNNING_SOLVER, kEvent,   ev(Ev::ev_generated_decisions),     "",                      "publish_or_cache_decisions",                St::st_COMPLETED,      false },
		{ pf_SolverMachineKind::Rmp, St::st_RUNNING_SOLVER, kEvent,   ev(Ev::ev_solver_failure),          "",                      "emit_solver_failure_and_reset",             St::st_NONE,           false },
		{ pf_SolverMachineKind::Rmp, St::st_RUNNING_SOLVER, kEvent,   ev(Ev::ev_max_iters_reached),       "",                      "emit_max_iters_without_solution_and_reset", St::st_NONE,           false },
		{ pf_SolverMachineKind::Rmp, St::st_RUNNING_SOLVER, kCommand, pfCmd_ns::cmd_RESULTS,              "",                      "queue_until_completed_or_none",             St::st_RUNNING_SOLVER, false },

		// {cmd_ADD,cmd_REMOVE,cmd_LOAD,cmd_SAVE,cmd_MESSAGE}
		{ pf_SolverMachineKind::Rmp, St::st_RUNNING_SOLVER, kCommand, pfCmd_ns::cmd_ADD,     "", "queue_until_completed_or_none", St::st_RUNNING_SOLVER, false },
		{ pf_SolverMachineKind::Rmp, St::st_RUNNING_SOLVER, kCommand, pfCmd_ns::cmd_REMOVE,  "", "queue_until_completed_or_none", St::st_RUNNING_SOLVER, false },
		{ pf_SolverMachineKind::Rmp, St::st_RUNNING_SOLVER, kCommand, pfCmd_ns::cmd_LOAD,    "", "queue_until_completed_or_none", St::st_RUNNING_SOLVER, false },
		{ pf_SolverMachineKind::Rmp, St::st_RUNNING_SOLVER, kCommand, pfCmd_ns::cmd_SAVE,    "", "queue_until_completed_or_none", St::st_RUNNING_SOLVER, false },
		{ pf_SolverMachineKind::Rmp, St::st_RUNNING_SOLVER, kCommand, pfCmd_ns::cmd_MESSAGE, "", "queue_until_completed_or_none", St::st_RUNNING_SOLVER, false },

		{ pf_SolverMachineKind::Rmp, St::st_RUNNING_SOLVER, kCommand, pfCmd_ns::cmd_ALERT, "high_priority", "handle_async_alert_immediately", St::st_RUNNING_SOLVER, false },
		{ pf_SolverMachineKind::Rmp, St::st_RUNNING_SOLVER, kCommand, pfCmd_ns::cmd_HALT,  "",              "halt_to_idle",                   St::st_NONE,           false },

		{ pf_SolverMachineKind::Rmp, St::st_SENDING_PRICES, kEvent,   ev(Ev::ev_reduced_costs_published_ok),     "", "arm_subprob_solution_wait_for_current_iteration", St::st_WAITING_COSTS,  false },
		{ pf_SolverMachineKind::Rmp, St::st_SENDING_PRICES, kEvent,   ev(Ev::ev_reduced_costs_published_failed), "", "emit_failed_to_publish_reduced_costs_and_reset",  St::st_NONE,           false },
		{ pf_SolverMachineKind::Rmp, St::st_SENDING_PRICES, kCommand, pfCmd_ns::cmd_RESULTS,                     "", "queue_until_completed_or_none",                   St::st_SENDING_PRICES, false },
		{ pf_SolverMachineKind::Rmp, St::st_SENDING_PRICES, kCommand, pfCmd_ns::cmd_UPDATE,                      "", "queue_until_waiting_subprob_solution",           St::st_SENDING_PRICES, false },

		// {cmd_ADD,cmd_REMOVE,cmd_LOAD,cmd_SAVE,cmd_MESSAGE}
		{ pf_SolverMachineKind::Rmp, St::st_SENDING_PRICES, kCommand, pfCmd_ns::cmd_ADD,     "", "queue_until_completed_or_none", St::st_SENDING_PRICES, false },
		{ pf_SolverMachineKind::Rmp, St::st_SENDING_PRICES, kCommand, pfCmd_ns::cmd_REMOVE,  "", "queue_until_completed_or_none", St::st_SENDING_PRICES, false },
		{ pf_SolverMachineKind::Rmp, St::st_SENDING_PRICES, kCommand, pfCmd_ns::cmd_LOAD,    "", "queue_until_completed_or_none", St::st_SENDING_PRICES, false },
		{ pf_SolverMachineKind::Rmp, St::st_SENDING_PRICES, kCommand, pfCmd_ns::cmd_SAVE,    "", "queue_until_completed_or_none", St::st_SENDING_PRICES, false },
		{ pf_SolverMachineKind::Rmp, St::st_SENDING_PRICES, kCommand, pfCmd_ns::cmd_MESSAGE, "", "queue_until_completed_or_none", St::st_SENDING_PRICES, false },

		{ pf_SolverMachineKind::Rmp, St::st_SENDING_PRICES, kCommand, pfCmd_ns::cmd_ALERT, "high_priority", "handle_async_alert_immediately", St::st_SENDING_PRICES, false },
		{ pf_SolverMachineKind::Rmp, St::st_SENDING_PRICES, kCommand, pfCmd_ns::cmd_HALT,  "",              "halt_to_idle",                   St::st_NONE,           false },

		{ pf_SolverMachineKind::Rmp, St::st_WAITING_COSTS, kEvent,   ev(Ev::ev_all_subprob_solutions_received), "",                          "resume_rmp_iteration_with_subprob_solutions",                     St::st_RUNNING_SOLVER, false },
		{ pf_SolverMachineKind::Rmp, St::st_WAITING_COSTS, kEvent,   ev(Ev::ev_subprob_solution_timeout),       "policy=retry|ignore|fail",  "apply_missing_subproblem_policy",                                 St::st_WAITING_COSTS,  true  },
		{ pf_SolverMachineKind::Rmp, St::st_WAITING_COSTS, kCommand, pfCmd_ns::cmd_UPDATE,                      "",                          "update_subprob_solution_vector_for_reporting_subproblem_then_continue", St::st_WAITING_COSTS, false },
		{ pf_SolverMachineKind::Rmp, St::st_WAITING_COSTS, kCommand, pfCmd_ns::cmd_RESULTS,                     "",                          "queue_until_completed_or_none",                                   St::st_WAITING_COSTS,  false },

		// {cmd_ADD,cmd_REMOVE,cmd_LOAD,cmd_SAVE,cmd_MESSAGE}
		{ pf_SolverMachineKind::Rmp, St::st_WAITING_COSTS, kCommand, pfCmd_ns::cmd_ADD,     "", "queue_until_completed_or_none", St::st_WAITING_COSTS, false },
		{ pf_SolverMachineKind::Rmp, St::st_WAITING_COSTS, kCommand, pfCmd_ns::cmd_REMOVE,  "", "queue_until_completed_or_none", St::st_WAITING_COSTS, false },
		{ pf_SolverMachineKind::Rmp, St::st_WAITING_COSTS, kCommand, pfCmd_ns::cmd_LOAD,    "", "queue_until_completed_or_none", St::st_WAITING_COSTS, false },
		{ pf_SolverMachineKind::Rmp, St::st_WAITING_COSTS, kCommand, pfCmd_ns::cmd_SAVE,    "", "queue_until_completed_or_none", St::st_WAITING_COSTS, false },
		{ pf_SolverMachineKind::Rmp, St::st_WAITING_COSTS, kCommand, pfCmd_ns::cmd_MESSAGE, "", "queue_until_completed_or_none", St::st_WAITING_COSTS, false },

		{ pf_SolverMachineKind::Rmp, St::st_WAITING_COSTS, kCommand, pfCmd_ns::cmd_ALERT, "high_priority", "handle_async_alert_immediately", St::st_WAITING_COSTS, false },
		{ pf_SolverMachineKind::Rmp, St::st_WAITING_COSTS, kCommand, pfCmd_ns::cmd_HALT,  "",              "halt_to_idle",                   St::st_NONE,          false },

		{ pf_SolverMachineKind::Rmp, St::st_COMPLETED, kCommand, pfCmd_ns::cmd_RESULTS, "",                  "return_results_idempotently",               St::st_COMPLETED,      false },
		{ pf_SolverMachineKind::Rmp, St::st_COMPLETED, kCommand, pfCmd_ns::cmd_UPDATE,  "update_successful", "update_previous_problem_and_rerun",         St::st_RUNNING_SOLVER, false },
		{ pf_SolverMachineKind::Rmp, St::st_COMPLETED, kCommand, pfCmd_ns::cmd_SOLVE,   "rerun_allowed",     "rerun_previous_problem",                    St::st_RUNNING_SOLVER, false },
		{ pf_SolverMachineKind::Rmp, St::st_COMPLETED, kCommand, pfCmd_ns::cmd_WAIT,    "",                  "collate_subprob_solutions_and_handle_queue", St::st_WAITING_COSTS, false },

		// {cmd_ADD,cmd_REMOVE,cmd_LOAD,cmd_SAVE,cmd_ALERT,cmd_MESSAGE}
		{ pf_SolverMachineKind::Rmp, St::st_COMPLETED, kCommand, pfCmd_ns::cmd_ADD,     "", "handle_async_without_state_change", St::st_COMPLETED, false },
		{ pf_SolverMachineKind::Rmp, St::st_COMPLETED, kCommand, pfCmd_ns::cmd_REMOVE,  "", "handle_async_without_state_change", St::st_COMPLETED, false },
		{ pf_SolverMachineKind::Rmp, St::st_COMPLETED, kCommand, pfCmd_ns::cmd_LOAD,    "", "handle_async_without_state_change", St::st_COMPLETED, false },
		{ pf_SolverMachineKind::Rmp, St::st_COMPLETED, kCommand, pfCmd_ns::cmd_SAVE,    "", "handle_async_without_state_change", St::st_COMPLETED, false },
		{ pf_SolverMachineKind::Rmp, St::st_COMPLETED, kCommand, pfCmd_ns::cmd_ALERT,   "", "handle_async_without_state_change", St::st_COMPLETED, false },
		{ pf_SolverMachineKind::Rmp, St::st_COMPLETED, kCommand, pfCmd_ns::cmd_MESSAGE, "", "handle_async_without_state_change", St::st_COMPLETED, false },

		{ pf_SolverMachineKind::Rmp, St::st_COMPLETED, kCommand, pfCmd_ns::cmd_HALT, "", "halt_to_idle", St::st_NONE, false },

		// ---- the RESOURCE-DIRECTED rows, appended in CSV order ----
		//
		// They sit on the SAME states the price rows sit on, so the queue,
		// alert and halt rows above already cover the resource loop and are
		// not duplicated.  Every trigger below is a NEW event, so no existing
		// row's (machine, from_state, trigger) key is touched.  The memo that
		// authorized the fixture change, including the row-by-row collision
		// check, is docs/design/resource_machine_rows.md.

		{ pf_SolverMachineKind::Rmp, St::st_RUNNING_SOLVER,  kEvent, ev(Ev::ev_generated_allocation),        "max_iters_not_reached",    "publish_allocation_to_subproblems",               St::st_SENDING_PRICES, false },
		{ pf_SolverMachineKind::Rmp, St::st_SENDING_PRICES,  kEvent, ev(Ev::ev_allocation_published),        "",                         "arm_resource_response_wait_for_current_iteration", St::st_WAITING_COSTS,  false },
		{ pf_SolverMachineKind::Rmp, St::st_SENDING_PRICES,  kEvent, ev(Ev::ev_allocation_published_failed), "",                         "emit_failed_to_publish_allocation_and_reset",     St::st_NONE,           false },
		{ pf_SolverMachineKind::Rmp, St::st_WAITING_COSTS,   kEvent, ev(Ev::ev_resource_responses_received), "",                         "resume_resource_iteration_with_responses",        St::st_RUNNING_SOLVER, false },
		{ pf_SolverMachineKind::Rmp, St::st_WAITING_COSTS,   kEvent, ev(Ev::ev_resource_response_timeout),   "policy=retry|ignore|fail", "apply_missing_subproblem_policy",                 St::st_WAITING_COSTS,  true  },

		// -------------- rf_SubprobSolverStateMachine --------------

		{ pf_SolverMachineKind::Subprob, St::st_NONE, kCommand, pfCmd_ns::cmd_SETUP,  "setup_successful",  "setup_or_select_subproblem", St::st_READY, false },
		{ pf_SolverMachineKind::Subprob, St::st_NONE, kCommand, pfCmd_ns::cmd_SELECT, "select_successful", "setup_or_select_subproblem", St::st_READY, false },
		{ pf_SolverMachineKind::Subprob, St::st_NONE, kCommand, pfCmd_ns::cmd_NONE,   "",                  "no_op",                      St::st_NONE,  false },

		// {cmd_ADD,cmd_REMOVE,cmd_LOAD,cmd_SAVE,cmd_ALERT,cmd_MESSAGE}
		{ pf_SolverMachineKind::Subprob, St::st_NONE, kCommand, pfCmd_ns::cmd_ADD,     "", "handle_async_without_state_change", St::st_NONE, false },
		{ pf_SolverMachineKind::Subprob, St::st_NONE, kCommand, pfCmd_ns::cmd_REMOVE,  "", "handle_async_without_state_change", St::st_NONE, false },
		{ pf_SolverMachineKind::Subprob, St::st_NONE, kCommand, pfCmd_ns::cmd_LOAD,    "", "handle_async_without_state_change", St::st_NONE, false },
		{ pf_SolverMachineKind::Subprob, St::st_NONE, kCommand, pfCmd_ns::cmd_SAVE,    "", "handle_async_without_state_change", St::st_NONE, false },
		{ pf_SolverMachineKind::Subprob, St::st_NONE, kCommand, pfCmd_ns::cmd_ALERT,   "", "handle_async_without_state_change", St::st_NONE, false },
		{ pf_SolverMachineKind::Subprob, St::st_NONE, kCommand, pfCmd_ns::cmd_MESSAGE, "", "handle_async_without_state_change", St::st_NONE, false },

		{ pf_SolverMachineKind::Subprob, St::st_READY, kEvent,   ev(Ev::ev_reduced_costs_received), "",                  "begin_subproblem_solve_for_reduced_costs", St::st_RUNNING_SOLVER, false },
		{ pf_SolverMachineKind::Subprob, St::st_READY, kCommand, pfCmd_ns::cmd_SOLVE,               "",                  "begin_subproblem_solve",                   St::st_RUNNING_SOLVER, false },
		{ pf_SolverMachineKind::Subprob, St::st_READY, kCommand, pfCmd_ns::cmd_UPDATE,              "update_successful", "update_current_subproblem_reduced_costs",   St::st_READY,          false },
		{ pf_SolverMachineKind::Subprob, St::st_READY, kCommand, pfCmd_ns::cmd_WAIT,                "update_successful", "refresh_current_subproblem_reduced_costs",  St::st_READY,          false },
		{ pf_SolverMachineKind::Subprob, St::st_READY, kCommand, pfCmd_ns::cmd_HALT,                "",                  "halt_to_idle",                             St::st_NONE,           false },

		{ pf_SolverMachineKind::Subprob, St::st_RUNNING_SOLVER, kEvent,   ev(Ev::ev_subprob_solution_ready), "", "package_subprob_solution_for_rmp", St::st_SENDING_COSTS, false },
		{ pf_SolverMachineKind::Subprob, St::st_RUNNING_SOLVER, kEvent,   ev(Ev::ev_solver_failure),         "", "emit_solver_failure_and_reset",    St::st_NONE,          false },
		{ pf_SolverMachineKind::Subprob, St::st_RUNNING_SOLVER, kCommand, pfCmd_ns::cmd_RESULTS,             "", "return_local_results",             St::st_COMPLETED,     false },

		// {cmd_ADD,cmd_REMOVE,cmd_LOAD,cmd_SAVE,cmd_MESSAGE}
		{ pf_SolverMachineKind::Subprob, St::st_RUNNING_SOLVER, kCommand, pfCmd_ns::cmd_ADD,     "", "queue_until_completed_or_none", St::st_RUNNING_SOLVER, false },
		{ pf_SolverMachineKind::Subprob, St::st_RUNNING_SOLVER, kCommand, pfCmd_ns::cmd_REMOVE,  "", "queue_until_completed_or_none", St::st_RUNNING_SOLVER, false },
		{ pf_SolverMachineKind::Subprob, St::st_RUNNING_SOLVER, kCommand, pfCmd_ns::cmd_LOAD,    "", "queue_until_completed_or_none", St::st_RUNNING_SOLVER, false },
		{ pf_SolverMachineKind::Subprob, St::st_RUNNING_SOLVER, kCommand, pfCmd_ns::cmd_SAVE,    "", "queue_until_completed_or_none", St::st_RUNNING_SOLVER, false },
		{ pf_SolverMachineKind::Subprob, St::st_RUNNING_SOLVER, kCommand, pfCmd_ns::cmd_MESSAGE, "", "queue_until_completed_or_none", St::st_RUNNING_SOLVER, false },

		{ pf_SolverMachineKind::Subprob, St::st_RUNNING_SOLVER, kCommand, pfCmd_ns::cmd_ALERT, "high_priority", "handle_async_alert_immediately", St::st_RUNNING_SOLVER, false },
		{ pf_SolverMachineKind::Subprob, St::st_RUNNING_SOLVER, kCommand, pfCmd_ns::cmd_HALT,  "",              "halt_to_idle",                   St::st_NONE,           false },

		{ pf_SolverMachineKind::Subprob, St::st_SENDING_COSTS, kEvent,   ev(Ev::ev_subprob_solution_published_ok),     "", "await_next_reduced_costs",                          St::st_WAITING_PRICES, false },
		{ pf_SolverMachineKind::Subprob, St::st_SENDING_COSTS, kEvent,   ev(Ev::ev_subprob_solution_published_failed), "", "emit_failed_to_publish_subprob_solution_and_reset", St::st_NONE,           false },
		{ pf_SolverMachineKind::Subprob, St::st_SENDING_COSTS, kCommand, pfCmd_ns::cmd_RESULTS,                        "", "return_local_results",                              St::st_COMPLETED,      false },
		{ pf_SolverMachineKind::Subprob, St::st_SENDING_COSTS, kCommand, pfCmd_ns::cmd_UPDATE,                         "", "queue_until_waiting_reduced_costs",                 St::st_SENDING_COSTS,  false },

		// {cmd_ADD,cmd_REMOVE,cmd_LOAD,cmd_SAVE,cmd_MESSAGE}
		{ pf_SolverMachineKind::Subprob, St::st_SENDING_COSTS, kCommand, pfCmd_ns::cmd_ADD,     "", "queue_until_completed_or_none", St::st_SENDING_COSTS, false },
		{ pf_SolverMachineKind::Subprob, St::st_SENDING_COSTS, kCommand, pfCmd_ns::cmd_REMOVE,  "", "queue_until_completed_or_none", St::st_SENDING_COSTS, false },
		{ pf_SolverMachineKind::Subprob, St::st_SENDING_COSTS, kCommand, pfCmd_ns::cmd_LOAD,    "", "queue_until_completed_or_none", St::st_SENDING_COSTS, false },
		{ pf_SolverMachineKind::Subprob, St::st_SENDING_COSTS, kCommand, pfCmd_ns::cmd_SAVE,    "", "queue_until_completed_or_none", St::st_SENDING_COSTS, false },
		{ pf_SolverMachineKind::Subprob, St::st_SENDING_COSTS, kCommand, pfCmd_ns::cmd_MESSAGE, "", "queue_until_completed_or_none", St::st_SENDING_COSTS, false },

		{ pf_SolverMachineKind::Subprob, St::st_SENDING_COSTS, kCommand, pfCmd_ns::cmd_ALERT, "high_priority", "handle_async_alert_immediately", St::st_SENDING_COSTS, false },
		{ pf_SolverMachineKind::Subprob, St::st_SENDING_COSTS, kCommand, pfCmd_ns::cmd_HALT,  "",              "halt_to_idle",                   St::st_NONE,          false },

		{ pf_SolverMachineKind::Subprob, St::st_WAITING_PRICES, kEvent,   ev(Ev::ev_reduced_costs_received), "", "begin_subproblem_solve_for_next_iteration", St::st_RUNNING_SOLVER, false },
		{ pf_SolverMachineKind::Subprob, St::st_WAITING_PRICES, kCommand, pfCmd_ns::cmd_UPDATE,              "", "update_reduced_costs_vector_then_continue", St::st_WAITING_PRICES, false },
		{ pf_SolverMachineKind::Subprob, St::st_WAITING_PRICES, kCommand, pfCmd_ns::cmd_RESULTS,             "", "return_local_results",                     St::st_COMPLETED,      false },

		// {cmd_ADD,cmd_REMOVE,cmd_LOAD,cmd_SAVE,cmd_MESSAGE}
		{ pf_SolverMachineKind::Subprob, St::st_WAITING_PRICES, kCommand, pfCmd_ns::cmd_ADD,     "", "queue_until_completed_or_none", St::st_WAITING_PRICES, false },
		{ pf_SolverMachineKind::Subprob, St::st_WAITING_PRICES, kCommand, pfCmd_ns::cmd_REMOVE,  "", "queue_until_completed_or_none", St::st_WAITING_PRICES, false },
		{ pf_SolverMachineKind::Subprob, St::st_WAITING_PRICES, kCommand, pfCmd_ns::cmd_LOAD,    "", "queue_until_completed_or_none", St::st_WAITING_PRICES, false },
		{ pf_SolverMachineKind::Subprob, St::st_WAITING_PRICES, kCommand, pfCmd_ns::cmd_SAVE,    "", "queue_until_completed_or_none", St::st_WAITING_PRICES, false },
		{ pf_SolverMachineKind::Subprob, St::st_WAITING_PRICES, kCommand, pfCmd_ns::cmd_MESSAGE, "", "queue_until_completed_or_none", St::st_WAITING_PRICES, false },

		{ pf_SolverMachineKind::Subprob, St::st_WAITING_PRICES, kCommand, pfCmd_ns::cmd_ALERT, "high_priority", "handle_async_alert_immediately", St::st_WAITING_PRICES, false },
		{ pf_SolverMachineKind::Subprob, St::st_WAITING_PRICES, kCommand, pfCmd_ns::cmd_HALT,  "",              "halt_to_idle",                   St::st_NONE,           false },

		{ pf_SolverMachineKind::Subprob, St::st_COMPLETED, kCommand, pfCmd_ns::cmd_RESULTS, "", "return_local_results_idempotently", St::st_COMPLETED, false },
		{ pf_SolverMachineKind::Subprob, St::st_COMPLETED, kCommand, pfCmd_ns::cmd_HALT,    "", "halt_to_idle",                      St::st_NONE,      false },

		// ---- the RESOURCE-DIRECTED rows, appended in CSV order ----
		//
		// ev_allocation_received needs BOTH the st_READY row and the
		// st_WAITING_PRICES one, for the same reason ev_reduced_costs_received
		// has both: a child's FIRST allocation arrives in st_READY and every
		// later one arrives in its resting state, which is st_WAITING_PRICES
		// (st_WAITING_REDUCED_COSTS in corrected vocabulary) and not st_READY.
		// A child with only the first row would answer once and then reject
		// every later allocation with state.command_rejected.

		{ pf_SolverMachineKind::Subprob, St::st_READY,          kEvent, ev(Ev::ev_allocation_received),      "", "begin_subproblem_solve_for_allocation",      St::st_RUNNING_SOLVER, false },
		{ pf_SolverMachineKind::Subprob, St::st_RUNNING_SOLVER, kEvent, ev(Ev::ev_cut_ready),                "", "package_cut_for_resource_master",            St::st_SENDING_COSTS,  false },
		{ pf_SolverMachineKind::Subprob, St::st_SENDING_COSTS,  kEvent, ev(Ev::ev_cut_published),            "", "await_next_allocation",                      St::st_WAITING_PRICES, false },
		{ pf_SolverMachineKind::Subprob, St::st_SENDING_COSTS,  kEvent, ev(Ev::ev_cut_published_failed),     "", "emit_failed_to_publish_cut_and_reset",       St::st_NONE,           false },
		{ pf_SolverMachineKind::Subprob, St::st_WAITING_PRICES, kEvent, ev(Ev::ev_allocation_received),      "", "begin_subproblem_solve_for_next_allocation", St::st_RUNNING_SOLVER, false }
	};

	constexpr std::size_t kTransitionCount = sizeof(kTransitions) / sizeof(kTransitions[0]);

	/**
	* The deferral tag implied by a queue_* action name. Every deferring row in
	* the CSV uses one of these three action names, so the mapping is total for
	* the rows that need it.
	*/
	bool deferralTagForAction(const char* actionName, pf_DeferralTag& tag)
	{
		if (std::strcmp(actionName, "queue_until_completed_or_none") == 0)
		{
			tag = pf_DeferralTag::until_completed_or_none;
			return true;
		}
		if (std::strcmp(actionName, "queue_until_waiting_subprob_solution") == 0)
		{
			tag = pf_DeferralTag::until_waiting_costs;
			return true;
		}
		if (std::strcmp(actionName, "queue_until_waiting_reduced_costs") == 0)
		{
			tag = pf_DeferralTag::until_waiting_prices;
			return true;
		}
		return false;
	}

	/** True for the one non-boolean guard, "policy=retry|ignore|fail". */
	bool isPolicyGuard(const char* guardName)
	{
		return std::strncmp(guardName, "policy=", 7) == 0;
	}
}

pf_SolverStateMachine::pf_SolverStateMachine(
	pf_SolverMachineKind kind,
	GuardResolver guardResolver,
	ActionSink actionSink)
	: m_Kind(kind)
	, m_GuardResolver(std::move(guardResolver))
	, m_ActionSink(std::move(actionSink))
{
}

const char* pf_SolverStateMachine::machineName() const
{
	return (m_Kind == pf_SolverMachineKind::Rmp)
		? "pf_RmpSolverStateMachine"
		: "pf_SubprobSolverStateMachine";
}

pf_SolverMachineKind pf_SolverStateMachine::kind() const
{
	return m_Kind;
}

pfSolver_ns::solverStates pf_SolverStateMachine::state() const
{
	return m_State.load();
}

void pf_SolverStateMachine::setStateForTest(pfSolver_ns::solverStates state)
{
	m_State.store(state);
	m_PolicyDependentPending = false;
}

pf_TransitionResult pf_SolverStateMachine::dispatchCommand(
	pfCmd_ns::cmdId command,
	bool highPriority)
{
	return dispatch(
		m_State.load(),
		command,
		true,
		pf_RuntimeEvent::ev_transport_fault,
		highPriority);
}

pf_TransitionResult pf_SolverStateMachine::dispatchEvent(pf_RuntimeEvent runtimeEvent)
{
	return dispatch(m_State.load(), pfCmd_ns::cmd_NONE, false, runtimeEvent, false);
}

pf_TransitionResult pf_SolverStateMachine::dispatch(
	pfSolver_ns::solverStates fromState,
	pfCmd_ns::cmdId command,
	bool isCommand,
	pf_RuntimeEvent runtimeEvent,
	bool highPriority)
{
	const int trigger = isCommand ? command : static_cast<int>(runtimeEvent);

	pf_TransitionResult result;
	result.outcome = pf_TransitionOutcome::Rejected;
	result.toState = fromState;
	result.triggerIsKnown = isCommand ? isKnownCommand(command) : isKnownEvent(runtimeEvent);

	for (std::size_t rowIdx = 0; rowIdx < kTransitionCount; rowIdx++)
	{
		const pf_TransitionRow& row = kTransitions[rowIdx];

		if (row.kind != m_Kind) continue;
		if (row.fromState != fromState) continue;
		if (row.isCommand != isCommand) continue;
		if (row.trigger != trigger) continue;

		result.actionName = row.actionName;

		// The one non-boolean guard. The destination is not in the table; the
		// owner picks it and completes the transition with
		// resolvePolicyDependent(). The state is left alone until then.
		if (isPolicyGuard(row.guardName))
		{
			result.outcome = pf_TransitionOutcome::PolicyDependent;
			result.toState = fromState;
			m_PolicyDependentPending = true;
			if (m_ActionSink) m_ActionSink(result.actionName);
			return result;
		}

		if (row.guardName[0] != '\0')
		{
			const bool guardHolds =
				(std::strcmp(row.guardName, "high_priority") == 0)
					? highPriority
					: (m_GuardResolver ? m_GuardResolver(row.guardName) : false);

			if (!guardHolds)
			{
				// A guard that does not hold never changes the state. What
				// happens instead is row-specific: the CSV's cmd_ALERT notes
				// say a non-high-priority alert is queued under the general
				// deferred-command rule, while every other guarded row simply
				// does not fire.
				result.toState = fromState;
				if (std::strcmp(row.guardName, "high_priority") == 0)
				{
					result.outcome = pf_TransitionOutcome::Deferred;
					result.actionName = "queue_until_completed_or_none";
					result.deferralTag = pf_DeferralTag::until_completed_or_none;
					result.hasDeferralTag = true;
				}
				else
				{
					result.outcome = pf_TransitionOutcome::Rejected;
				}
				return result;
			}
		}

		pf_DeferralTag tag = pf_DeferralTag::until_completed_or_none;
		if (deferralTagForAction(row.actionName, tag))
		{
			// Deferred commands do not move the machine.
			result.outcome = pf_TransitionOutcome::Deferred;
			result.toState = fromState;
			result.deferralTag = tag;
			result.hasDeferralTag = true;
			return result;
		}

		if (std::strcmp(row.actionName, "no_op") == 0)
		{
			result.outcome = pf_TransitionOutcome::NoOp;
			result.toState = row.toState;
			m_State.store(row.toState);
			return result;
		}

		result.outcome = pf_TransitionOutcome::Applied;
		result.toState = row.toState;
		// AN APPLIED TRANSITION CANCELS A POLICY DECISION LEFT PENDING. The decision is about the state the
		// machine stood in when its trigger arrived; a transition applied since -- a halt -- has moved it, and a
		// resolve that came after it would write the policy's state over that transition's.
		m_PolicyDependentPending = false;
		m_State.store(row.toState);
		if (m_ActionSink) m_ActionSink(result.actionName);
		return result;
	}

	return result;
}

bool pf_SolverStateMachine::resolvePolicyDependent(pfSolver_ns::solverStates toState)
{
	if (!m_PolicyDependentPending)
	{
		PF_LOG_ERROR_NATIVE(
			pf_ErrorCategory::Internal,
			pf_ErrorCodes::InternalInvariant,
			"machine=" << machineName()
				<< "; requested_state=" << stateName(toState),
			"A policy-dependent transition was resolved when none was outstanding.");
		return false;
	}

	m_PolicyDependentPending = false;
	m_State.store(toState);
	return true;
}

bool pf_SolverStateMachine::isKnownCommand(pfCmd_ns::cmdId command) const
{
	for (std::size_t rowIdx = 0; rowIdx < kTransitionCount; rowIdx++)
	{
		const pf_TransitionRow& row = kTransitions[rowIdx];
		if (row.kind == m_Kind && row.isCommand && row.trigger == command)
		{
			return true;
		}
	}
	return false;
}

bool pf_SolverStateMachine::isKnownEvent(pf_RuntimeEvent runtimeEvent) const
{
	const int trigger = static_cast<int>(runtimeEvent);
	for (std::size_t rowIdx = 0; rowIdx < kTransitionCount; rowIdx++)
	{
		const pf_TransitionRow& row = kTransitions[rowIdx];
		if (row.kind == m_Kind && !row.isCommand && row.trigger == trigger)
		{
			return true;
		}
	}
	return false;
}

const char* pf_SolverStateMachine::stateName(pfSolver_ns::solverStates state)
{
	switch (state)
	{
	case pfSolver_ns::st_NONE:           return "st_NONE";
	case pfSolver_ns::st_READY:          return "st_READY";
	case pfSolver_ns::st_RUNNING_SOLVER: return "st_RUNNING_SOLVER";
	case pfSolver_ns::st_SENDING_COSTS:  return "st_SENDING_SUBPROB_SOLUTION";
	case pfSolver_ns::st_SENDING_PRICES: return "st_SENDING_REDUCED_COSTS";
	case pfSolver_ns::st_WAITING_COSTS:  return "st_WAITING_SUBPROB_SOLUTION";
	case pfSolver_ns::st_WAITING_PRICES: return "st_WAITING_REDUCED_COSTS";
	case pfSolver_ns::st_COMPLETED:      return "st_COMPLETED";
	}
	return "st_UNKNOWN";
}

const char* pf_SolverStateMachine::legacyStateName(pfSolver_ns::solverStates state)
{
	switch (state)
	{
	case pfSolver_ns::st_NONE:           return "st_NONE";
	case pfSolver_ns::st_READY:          return "st_READY";
	case pfSolver_ns::st_RUNNING_SOLVER: return "st_RUNNING_SOLVER";
	case pfSolver_ns::st_SENDING_COSTS:  return "st_SENDING_COSTS";
	case pfSolver_ns::st_SENDING_PRICES: return "st_SENDING_PRICES";
	case pfSolver_ns::st_WAITING_COSTS:  return "st_WAITING_COSTS";
	case pfSolver_ns::st_WAITING_PRICES: return "st_WAITING_PRICES";
	case pfSolver_ns::st_COMPLETED:      return "st_COMPLETED";
	}
	return "st_UNKNOWN";
}

const char* pf_SolverStateMachine::commandName(pfCmd_ns::cmdId command)
{
	switch (command)
	{
	case pfCmd_ns::cmd_NONE:     return "cmd_NONE";
	case pfCmd_ns::cmd_MESSAGE:  return "cmd_MESSAGE";
	case pfCmd_ns::cmd_ALERT:    return "cmd_ALERT";
	case pfCmd_ns::cmd_START:    return "cmd_START";
	case pfCmd_ns::cmd_STOP:     return "cmd_STOP";
	case pfCmd_ns::cmd_SOLVE:    return "cmd_SOLVE";
	case pfCmd_ns::cmd_WAIT:     return "cmd_WAIT";
	case pfCmd_ns::cmd_HALT:     return "cmd_HALT";
	case pfCmd_ns::cmd_RESULTS:  return "cmd_RESULTS";
	case pfCmd_ns::cmd_OVERLOOK: return "cmd_OVERLOOK";
	case pfCmd_ns::cmd_SETUP:    return "cmd_SETUP";
	case pfCmd_ns::cmd_UPDATE:   return "cmd_UPDATE";
	case pfCmd_ns::cmd_SELECT:   return "cmd_SELECT";
	case pfCmd_ns::cmd_ADD:      return "cmd_ADD";
	case pfCmd_ns::cmd_REMOVE:   return "cmd_REMOVE";
	case pfCmd_ns::cmd_LOAD:     return "cmd_LOAD";
	case pfCmd_ns::cmd_SAVE:     return "cmd_SAVE";
	case pfCmd_ns::cmd_REGISTER: return "cmd_REGISTER";
	case pfCmd_ns::cmd_REQUEST:  return "cmd_REQUEST";
	case pfCmd_ns::cmd_UTILIZE:  return "cmd_UTILIZE";
	default:                     return "cmd_UNKNOWN";
	}
}

bool pf_SolverStateMachine::stateFromName(
	const std::string& name,
	pfSolver_ns::solverStates& state)
{
	static const pfSolver_ns::solverStates allStates[] =
	{
		pfSolver_ns::st_NONE,
		pfSolver_ns::st_READY,
		pfSolver_ns::st_RUNNING_SOLVER,
		pfSolver_ns::st_SENDING_COSTS,
		pfSolver_ns::st_SENDING_PRICES,
		pfSolver_ns::st_WAITING_COSTS,
		pfSolver_ns::st_WAITING_PRICES,
		pfSolver_ns::st_COMPLETED
	};

	for (const pfSolver_ns::solverStates candidate : allStates)
	{
		if (name == stateName(candidate) || name == legacyStateName(candidate))
		{
			state = candidate;
			return true;
		}
	}
	return false;
}

bool pf_SolverStateMachine::commandFromName(const std::string& name, pfCmd_ns::cmdId& command)
{
	static const pfCmd_ns::cmdId allCommands[] =
	{
		pfCmd_ns::cmd_NONE,     pfCmd_ns::cmd_MESSAGE,  pfCmd_ns::cmd_ALERT,
		pfCmd_ns::cmd_START,    pfCmd_ns::cmd_STOP,     pfCmd_ns::cmd_SOLVE,
		pfCmd_ns::cmd_WAIT,     pfCmd_ns::cmd_HALT,     pfCmd_ns::cmd_RESULTS,
		pfCmd_ns::cmd_OVERLOOK, pfCmd_ns::cmd_SETUP,    pfCmd_ns::cmd_UPDATE,
		pfCmd_ns::cmd_SELECT,   pfCmd_ns::cmd_ADD,      pfCmd_ns::cmd_REMOVE,
		pfCmd_ns::cmd_LOAD,     pfCmd_ns::cmd_SAVE,     pfCmd_ns::cmd_REGISTER,
		pfCmd_ns::cmd_REQUEST,  pfCmd_ns::cmd_UTILIZE
	};

	for (const pfCmd_ns::cmdId candidate : allCommands)
	{
		if (name == commandName(candidate))
		{
			command = candidate;
			return true;
		}
	}
	return false;
}

bool pf_SolverStateMachine::eventFromName(const std::string& name, pf_RuntimeEvent& runtimeEvent)
{
	static const pf_RuntimeEvent allEvents[] =
	{
		pf_RuntimeEvent::ev_setup_ok,
		pf_RuntimeEvent::ev_setup_failed,
		pf_RuntimeEvent::ev_update_ok,
		pf_RuntimeEvent::ev_update_failed,
		pf_RuntimeEvent::ev_generated_reduced_costs,
		pf_RuntimeEvent::ev_generated_decisions,
		pf_RuntimeEvent::ev_subprob_solution_ready,
		pf_RuntimeEvent::ev_reduced_costs_received,
		pf_RuntimeEvent::ev_all_subprob_solutions_received,
		pf_RuntimeEvent::ev_reduced_costs_published_ok,
		pf_RuntimeEvent::ev_reduced_costs_published_failed,
		pf_RuntimeEvent::ev_subprob_solution_published_ok,
		pf_RuntimeEvent::ev_subprob_solution_published_failed,
		pf_RuntimeEvent::ev_subprob_solution_timeout,
		pf_RuntimeEvent::ev_solver_failure,
		pf_RuntimeEvent::ev_max_iters_reached,
		pf_RuntimeEvent::ev_transport_fault,
		pf_RuntimeEvent::ev_generated_allocation,
		pf_RuntimeEvent::ev_allocation_published,
		pf_RuntimeEvent::ev_allocation_published_failed,
		pf_RuntimeEvent::ev_resource_responses_received,
		pf_RuntimeEvent::ev_resource_response_timeout,
		pf_RuntimeEvent::ev_allocation_received,
		pf_RuntimeEvent::ev_cut_ready,
		pf_RuntimeEvent::ev_cut_published,
		pf_RuntimeEvent::ev_cut_published_failed
	};

	for (const pf_RuntimeEvent candidate : allEvents)
	{
		if (name == pf_RuntimeEventName(candidate))
		{
			runtimeEvent = candidate;
			return true;
		}
	}
	return false;
}
