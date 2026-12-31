//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

/**
* Internal runtime events that drive the solver state machines.
*
* These are NOT pf_Command's. A pf_Command arrives from another service over
* DDS; a pf_RuntimeEvent is raised inside a service by the code that just
* observed the thing the event names -- a solver returning, a publish
* succeeding, a reply arriving, a deadline expiring.
*
* Terminology: the RMP -> subproblem payload is the
* "reduced-cost vector" and the subproblem -> RMP payload is the "subproblem
* solution" (a column proposal). The legacy identifiers pf_ReducedCosts / pf_SubprobSolution and
* the REDUCED_COSTS / SUBPROB_SOLUTION topic strings carry those same two
* payloads under their older, misleading names and are frozen; the event names
* below use the corrected terms.
*/
enum class pf_RuntimeEvent
{
	ev_setup_ok,
	ev_setup_failed,
	ev_update_ok,
	ev_update_failed,
	ev_generated_reduced_costs,
	ev_generated_decisions,
	ev_subprob_solution_ready,
	ev_reduced_costs_received,
	ev_all_subprob_solutions_received,
	ev_reduced_costs_published_ok,
	ev_reduced_costs_published_failed,
	ev_subprob_solution_published_ok,
	ev_subprob_solution_published_failed,
	ev_subprob_solution_timeout,
	ev_solver_failure,
	ev_max_iters_reached,
	ev_transport_fault,

	// ---- the RESOURCE-DIRECTED (Benders) loop ----
	//
	// Appended, never interleaved: the enum's integer values are what
	// pf_SolverStateMachine's table stores in its trigger field, so inserting
	// a member among the existing ones would renumber every event after it.
	//
	// These mirror the price-directed events one for one and sit on the SAME
	// states -- see docs/design/resource_machine_rows.md, which is the memo the
	// fixture rows were appended under. Master side: generate an allocation,
	// publish it, wait for cuts, time out. Child side: receive an allocation,
	// produce a cut, publish it.
	ev_generated_allocation,
	ev_allocation_published,
	ev_allocation_published_failed,
	ev_resource_responses_received,
	ev_resource_response_timeout,
	ev_allocation_received,
	ev_cut_ready,
	ev_cut_published,
	ev_cut_published_failed
};

/**
* The spelling of a pf_RuntimeEvent as it appears in
* tests/fixtures/pf_solver_state_transitions.csv. Used by the structured error
* records and by the CSV-driven regression test, so the two cannot drift.
*/
inline const char* pf_RuntimeEventName(pf_RuntimeEvent runtimeEvent)
{
	switch (runtimeEvent)
	{
	case pf_RuntimeEvent::ev_setup_ok:                          return "ev_setup_ok";
	case pf_RuntimeEvent::ev_setup_failed:                      return "ev_setup_failed";
	case pf_RuntimeEvent::ev_update_ok:                         return "ev_update_ok";
	case pf_RuntimeEvent::ev_update_failed:                     return "ev_update_failed";
	case pf_RuntimeEvent::ev_generated_reduced_costs:           return "ev_generated_reduced_costs";
	case pf_RuntimeEvent::ev_generated_decisions:               return "ev_generated_decisions";
	case pf_RuntimeEvent::ev_subprob_solution_ready:            return "ev_subprob_solution_ready";
	case pf_RuntimeEvent::ev_reduced_costs_received:            return "ev_reduced_costs_received";
	case pf_RuntimeEvent::ev_all_subprob_solutions_received:    return "ev_all_subprob_solutions_received";
	case pf_RuntimeEvent::ev_reduced_costs_published_ok:        return "ev_reduced_costs_published_ok";
	case pf_RuntimeEvent::ev_reduced_costs_published_failed:    return "ev_reduced_costs_published_failed";
	case pf_RuntimeEvent::ev_subprob_solution_published_ok:     return "ev_subprob_solution_published_ok";
	case pf_RuntimeEvent::ev_subprob_solution_published_failed: return "ev_subprob_solution_published_failed";
	case pf_RuntimeEvent::ev_subprob_solution_timeout:          return "ev_subprob_solution_timeout";
	case pf_RuntimeEvent::ev_solver_failure:                    return "ev_solver_failure";
	case pf_RuntimeEvent::ev_max_iters_reached:                 return "ev_max_iters_reached";
	case pf_RuntimeEvent::ev_transport_fault:                   return "ev_transport_fault";
	case pf_RuntimeEvent::ev_generated_allocation:              return "ev_generated_allocation";
	case pf_RuntimeEvent::ev_allocation_published:              return "ev_allocation_published";
	case pf_RuntimeEvent::ev_allocation_published_failed:       return "ev_allocation_published_failed";
	case pf_RuntimeEvent::ev_resource_responses_received:       return "ev_resource_responses_received";
	case pf_RuntimeEvent::ev_resource_response_timeout:         return "ev_resource_response_timeout";
	case pf_RuntimeEvent::ev_allocation_received:               return "ev_allocation_received";
	case pf_RuntimeEvent::ev_cut_ready:                         return "ev_cut_ready";
	case pf_RuntimeEvent::ev_cut_published:                     return "ev_cut_published";
	case pf_RuntimeEvent::ev_cut_published_failed:              return "ev_cut_published_failed";
	}
	return "ev_unknown";
}
