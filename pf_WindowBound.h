//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_WindowBound.h -- the window's bound, the terminal claim at the node and the trust record: the
// honest end of a campaign a window or a budget cuts. Each is a rule (pf_Config.h's retired-names table names the
// switch each once had) or a key of pf_Config.h, named here with its
// parts.
//
//   THE WINDOW'S BOUND (a rule wherever the window exit is; record PF_WINDOW_BOUND).
//     (i) A ROOT whose window or budget has fired and whose round then finds a block with no column and nothing to
//         keep it alive does NOT end in the named error pf.remote_block_lost: it throws a distinct stop,
//         pf.window_cut, and the catch ends the run as time_limit / unproven through the window's choice of bound
//         (pf_DecompApp::windowBoundChoose(), the one function both ends call). A mid is unchanged.
//     (ii) The bound that choice publishes, in order: the kept phase-II bound if any; else the root's
//         fused LP over its GATHERED models and its own rows (source=gathered_relaxation, valid_by=construction:
//         every mid child's model is the child's own, every leaf's local copy IS its model, so the LP is a
//         relaxation of the document whatever the document's copies say); else the document-copy relaxation
//         (source=relaxation, valid_if=copies_are_relaxations), only under pf.contract.copies_are_relaxations=1.
//
//   pf.contract.window_bound_source=gathered|copies|both|none   (A1) Which last resort stands behind the kept bound.
//       Unset: `gathered` wherever pf.oracle.subtree_model=gather, and pf.contract.copies_are_relaxations=1 keeps its
//       meaning behind it. gathered: the gathered form only.
//       copies: the document's copies only (still needs pf.contract.copies_are_relaxations=1). both: gathered, then copies. none: no
//       gathered form. A mid child whose model is missing makes the gathered source unavailable
//       (gathered=gathered_incomplete); nothing partial is published under its name.
//       So that the models are in hand where no oracle is placed (a campaign that gathers without the oracle), pf.oracle.subtree_model=gather
//       is accepted without an oracle placement when the gathered form is wanted, and a root gathers its mid
//       children's models at its campaign's start (PF_WINDOW_BOUND event=gathered_for_bound).
//       Records: PF_WINDOW_BOUND event=window_cut (the stop and its kind); event=published with site=, source=,
//       valid_by=, valid_if=, gathered=, gathered_ms=; the envelope's diagnostic `window_bound: ...`.
//
//   THE TERMINAL CLAIM AT THE NODE (a rule; record PF_TERMINAL_CLAIM: "retract it at the node's close"). A terminal claim counted
//       inexact at a round -- neither that round's lb nor the node's bound at that round settled it -- is remembered
//       with its node. When that node CLOSES (the ALPS subclass's process(): fathomed or branched, not re-queued) it
//       is re-examined against the node's own valid bound as it stands then (DIP's, which rests on exact rounds and
//       the valid-bound feeds, or the app's tally if higher): within the window's own test, 1e-6 x max(1,|master|), no
//       column of any block can improve the master beyond the stop tolerance, the claim is RETRACTED and no longer
//       withholds a root's proof or a mid's `proven`. Otherwise, and for a node that ended in phase I, it stands.
//       Records: PF_TERMINAL_CLAIM event=retracted_at_node_close | stands_at_node_close; claims_retracted= on
//       the campaign's result line.
//
//   THE FAULT HOOKS (A3, A4): pf_TestFault.h. Test hooks, each read by one named service, one direction only.
//
//   the trust record rule   (what the fault matrix's `tighten` row under pf.oracle.integer=mip forces) the integer close test's
//       certificate rests on the models the children SHIPPED: a child confirms that its plan is feasible in its own
//       model, never that the bound is. Under this switch (i) the envelope says so: `proof=certified_mip;
//       trust=shipped_models`; (ii) a certifiable node also prices every child ONCE, exactly, at the fused LP's duals
//       u* (the plan path's own request, oraclePriceAtUstar(); nothing is seeded from it), and files
//       L(u*) = const + sum of the children's exact minima beside the certificate: `bound_lagrangian`. L(u*) is valid
//       for ANY multipliers when every child's answer is exact over its TRUE model, so it does not rest on what is
//       shipped; it is a Lagrangian bound, so on an integer document it may lie below a true optimum. Nothing else
//       changes: the published bestBound is still the certificate's. Records: PF_ORACLE_INTEGER
//       event=trust_price (per child), event=bound_lagrangian; trust= and bound_lagrangian= on the campaign's line.
//
//   PF_MODEL_REVISION (a rule)   (A5; what the fault matrix's `stale` rows force) REVISION STAMPS. A mid's model has a
//       revision (1 at a new module; it moves whenever the mid's own model moves). The model it ships says so
//       (`;rev=<n>` on the gather reply's token) and its parent keeps the number beside the model. Every CONFIRM
//       request the parent sends for that child -- slice, plan or candidate -- carries the revision it used
//       (cmd_SOLVE option pf.oracle.model_rev). A child asked about a revision that is not its current one answers
//       `declined;stale;rev=<current>` without checking: the question is about a model it no longer has. At its
//       seed the parent then drops that child's model, takes back the seeds of that pass, gathers the child again
//       (the child assembles its current model) and re-runs the seed ONCE over the fresh models. A second stale
//       answer is an ordinary decline. This catches a model that moved in EITHER direction; a decline by rows
//       catches only one. It does not catch a child that ships a model it does not hold (relax@, tighten@): that
//       child's revision is the one it shipped.
//       Records: PF_MODEL_REVISION event=bumped | stale_decline (the child) | regather_retry | retried (the parent).
//---------------------------------------------------------------------------

#ifndef PF_WINDOW_BOUND_H
#define PF_WINDOW_BOUND_H

#include <cstdlib>
#include <string>

#include "pf_Contract.h"          // the window's bound, its source and the document's declaration (a rule and two keys)
#include "pf_CandidateLedger.h"
#include "pf_ConfirmRoute.h"
#include "pf_SubtreeModel.h"   // PF_SUBTREE_MODEL
#include "pf_TestFault.h"          // A3, A4: the fault hooks (test hooks, one-directional and named)

class CoinPackedMatrix;


/** What A4's publish site decided (A1): the bound, its source and what its validity stands on. */
struct pf_WindowChoice
{
    bool have = false;
    double bound = 0.0;
    long long round = -1LL;            // the kept bound's round
    std::string source = "none";       // phase2_round | gathered_relaxation | relaxation | none
    std::string validBy = "-";         // construction (the gathered form)
    std::string validIf = "-";         // copies_are_relaxations (the document's declaration)
    std::string gathered = "not_wanted";   // gathered | gathered_incomplete | assembly_failed | lp_<status> | not_wanted
    double gatheredMs = 0.0;
    long gatheredRows = 0L;
    long gatheredCols = 0L;
    unsigned long gatheredBlocks = 0UL;   // mid children whose own model is in the LP
    unsigned long copyBlocks = 0UL;       // leaf children, whose local copy is their model
    unsigned long missingBlocks = 0UL;
    double relaxMs = 0.0;
    std::string probe = "-";           // the window's probe: <k>/<k>_agree_at_window_duals | mismatch:<tag> | unformed
    double gatheredValue = 0.0;        // the gathered relaxation's own optimum, where a probe's mismatch withheld it
};

/** A selected bound retains every shipped-model condition carried by the prices it depends on. */
inline void pf_WindowBoundKeepsContract(pf_WindowChoice& pf_choice, bool pf_underContract)
{
    if (!pf_choice.have || !pf_underContract) return;
    if (pf_choice.source != "phase2_round" && pf_choice.source != "gathered_relaxation"
        && pf_choice.source != "window_lagrangian") return;
    pf_choice.validBy = "-";
    pf_choice.validIf = "shipped_models";
}

/** One cold LP by CLP (a fresh OsiClpSolverInterface, DIP's own factory's choice): true and the optimum when proven optimal.
 *  limitSeconds above 0 is the engine limit the solve runs under; where the engine says the limit ended it (CLP status
 *  3, secondary 9) the status is `time_limit`, never a claim about the model. */
bool pf_WindowBoundColdLp(const CoinPackedMatrix& matrix, const double* colLB, const double* colUB, const double* objective,
                      const double* rowLB, const double* rowUB, double& value, std::string& status, long& iterations,
                      double limitSeconds);

/** The wire: one more cmd_SOLVE option on a CONFIRM request (A5), and the word a stale decline carries. */
inline const char* const PF_ORACLE_MODEL_REV_OPTION = "pf.oracle.model_rev";
inline const char* const PF_ORACLE_STALE_WORD = ";stale";

/** True iff this header's settings line is written (the gate line). */
inline bool pf_WindowSettingsWritten()
{
    return pf_Config::instance().isSet("pf.contract.window_bound_source") || pf_ContractWindowGatheredWanted()
        || pf_ContractMipTrust() || pf_TestFaultAny() || pf_ContractModelRevision();   // the trust record is a rule
}

#endif  // PF_WINDOW_BOUND_H
