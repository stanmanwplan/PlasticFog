//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_ConfirmRoute.h -- the confirm route, the override stop guard, the copies' declaration and the terminal
// claim at the node: rules and keys of pf_Config.h (its retired-names table names the switch each rule once
// had), each named here with its parts; and the integer oracle's `skip`, which is not a mode any more.
//
//
//   pf.oracle.confirm_route=hull|recursive|auto   (THE SEAM; default auto) How a
//       CANDIDATE incumbent's part for a mid child WHOSE CHILDREN INCLUDE MIDS is confirmed at that child.
//       hull: the hull form -- the part must lie in the convex hull of the whole points this mid replied with
//       this submission, the completed point goes through this mid's own rows, leaf copies, bounds and
//       integrality (strictPoint), and nothing is asked below. recursive: the same completion, then the
//       completed point's part for each MID child is sent one level down as a candidate CONFIRM request of
//       the same kind (the recursion), CONFIRMED only when this level's check passes and every mid child
//       confirms. auto: recursive wherever this child's subtree models are GATHERED (pf.oracle.subtree_model=
//       gather and every mid child's model received), hull otherwise. Under every route the as-sent form
//       stays where the child's children are all leaves. Two things make the recursion complete the point
//       correctly: (i) under recursive|auto the parent's candidate part is DENSE -- every column the parent
//       holds for the block, zeros explicit, marked pf.oracle.confirm_dense=1 -- so the child knows exactly
//       which columns the parent speaks for and matches the ledger on those (a private column the parent
//       does not hold is completed from the ledger, never compared); (ii) a slice this mid CONFIRMED for its
//       parent (the recursive CONFIRM, the full point) enters the ledger as a whole point (seed=1), so the seeded
//       optimum is in the hull it will be asked about. Records: PF_POINT_ACCEPT event=confirm_check
//       route= depth= dense= ledger_seed=; event=candidate_recurse per child asked.
//
//   THE OVERRIDE STOP GUARD (a rule; record PF_OVERRIDE_STOP_GUARD) "Nothing admitted" is a proof only over a seeded master. Whenever a
//       pricing round is priced at a vector that is not the master's own duals (the dual step, the
//       integer probe, any future override), a round that admits nothing may end the node ONLY if the
//       master's value is within the stop tolerance (1e-6 relative, DIP's MasterGapLimit) of the valid bound
//       at that vector, L(u); otherwise the next round is priced at the master's own duals (DIP's phase
//       override, m_phaseForce = PHASE_PRICE2, the hold at u* made general). Records:
//       PF_OVERRIDE_STOP_GUARD event=override_round source= admitted= gap= gap_rel= ended= continued=.
//
//   pf.contract.copies_are_relaxations=1   (the document's declaration, under the window's bound) The window's LAST RESORT on its own
//       key: a root its budget ended before any phase-II round is exact publishes the LP over its own
//       core rows and local copies (source=relaxation, valid_if=copies_are_relaxations). Without it
//       PF_WINDOW_BOUND (a rule) publishes only the kept phase-II bound.
//
//   THE TERMINAL CLAIM (a rule, at the node; record PF_TERMINAL_CLAIM) A terminal claim still unproven after
//       exact closure is settled by this round's lb (round) or, failing that, by the NODE's own valid bound
//       from any earlier exact round, the dual step or a valid-bound feed: when the master's value is within
//       the stop tolerance of that bound no column can improve it, and the claim is settled
//       (PF_TERMINAL_CLAIM event=settled_by_node_bound) instead of counted inexact_terminal_claims.
//
//   NOT A MODE: `skip` (pf.oracle.integer has mip_nodes and mip alone). Under it an INTEGER block
//       gets no slice AND no dual step is armed for the node (it runs as with no oracle); LP-only nodes of the same
//       tree are placed as usual. Records PF_ORACLE_INTEGER event=integer_block_skipped; the campaign
//       line's integer_skipped=.
//
//   (A6, the one-shot wait, is a rule, pf_OneshotWait.h. A7, the second submission
//   from the application that is already there, is a harness option of the application, PF_E2E_SUBMIT_TWICE,
//   read in pf_Submit_Flow.cpp and by no service.)
//---------------------------------------------------------------------------

#ifndef PF_CONFIRM_ROUTE_H
#define PF_CONFIRM_ROUTE_H

#include "pf_Oracle.h"   // the keys and the rules this header's readers stand on
#include <cstdlib>
#include <string>

#include "pf_Contract.h"   // the override guard and the terminal claim at the node are rules; the stop tolerance is a key

enum class pf_ConfirmRoute { Hull, Recursive, Auto, Unknown };

inline const char* pf_ConfirmRouteRaw() { return pf_OracleConfirmRouteName().c_str(); }   // the key pf.oracle.confirm_route (pf_Oracle.h), default auto
/** pf.oracle.confirm_route: `hull`, `recursive` or `auto`. */
inline pf_ConfirmRoute pf_ConfirmRouteValue()
{
    static const pf_ConfirmRoute route = []() -> pf_ConfirmRoute
    {
        const std::string v(pf_ConfirmRouteRaw());
        if (v.empty() || v == "hull") return pf_ConfirmRoute::Hull;
        if (v == "recursive") return pf_ConfirmRoute::Recursive;
        if (v == "auto") return pf_ConfirmRoute::Auto;
        return pf_ConfirmRoute::Unknown;
    }();
    return route;
}
inline const char* pf_ConfirmRouteName()
{
    switch (pf_ConfirmRouteValue())
    {
    case pf_ConfirmRoute::Hull:      return "hull";
    case pf_ConfirmRoute::Recursive: return "recursive";
    case pf_ConfirmRoute::Auto:      return "auto";
    default:                            return "unknown";
    }
}
/** True under recursive|auto: the parent's candidate part is dense and a confirmed seed enters the ledger. */
inline bool pf_ConfirmRouteBeyondHull()
{
    const pf_ConfirmRoute r = pf_ConfirmRouteValue();
    return r == pf_ConfirmRoute::Recursive || r == pf_ConfirmRoute::Auto;
}

namespace pf_ConfirmRouteDetail
{
inline bool flag(const char* name)
{
    const char* const raw = std::getenv(name);
    return (raw != nullptr) && (std::string(raw) == "1");
}
}  // namespace pf_ConfirmRouteDetail

/** The integer mode in force, for a record: the key pf.oracle.integer's word, or empty where it has nothing to stand on. */
inline const char* pf_OracleIntegerRaw() { return pf_OracleIntegerName(); }
inline bool pf_OracleIntegerSkip() { return false; }   // `skip` is not a mode of pf.oracle.integer
inline bool pf_OracleIntegerKnown() { return true; }   // the key's own parser refuses any other word

/** True iff this header's settings line is written (the gate line). */
inline bool pf_ConfirmSettingsWritten()
{
    // the override guard and the terminal claim at the node are rules, so the line is always printed
    return pf_ConfirmRouteValue() != pf_ConfirmRoute::Hull || pf_ContractOverrideStopGuard()
        || pf_ContractCopiesDeclared() || pf_ContractTerminalClaimNode()
        || pf_OracleIntegerSkip();
}

/** The wire: one more cmd_SOLVE option on a candidate CONFIRM request (A1). */
inline const char* const PF_CONFIRM_DENSE_OPTION = "pf.oracle.confirm_dense";

#endif  // PF_CONFIRM_ROUTE_H
