//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_Contract.h -- THE CORRECTNESS CONTRACT: what a published answer means,
// and the rules that keep it true.
//
// A RULE of this file has NO switch and NO key. It is always in force wherever
// the path it stands on exists, and it says what it did on the record line it
// writes. A deployment cannot turn one off: a guard that keeps a
// false `proven`, `infeasible` or bound from being published is not a choice.
// The few things here that ARE choices are keys of pf_Config.h, each with the
// safe value as its default.
//
// Every rule below has no switch: pf_Config.h's retired-names table names the
// environment variable each once had (a process that
// still finds one in its environment refuses it by name and does not read it).
// docs/configuration/correctness_contract.md has each rule's measurement.
//
// THE PATHS SOME RULES STAND ON are still switches of the oracle's group
// (PF_INEXACT_GUARD, PF_HONEST_MID, PF_WINDOW_EXIT, the placement,
// the gathered models): where such a path is off the rule has nothing to act
// on. Each such rule says so on its own line.
//
// C. THE CERTIFICATE AND ITS CHECKS
//
//   THE POINT CHECK AT ADMISSION (pf_ContractPointCheck). Every candidate
//       incumbent is checked BEFORE it becomes the incumbent, at the one door
//       every DIP site that records an incumbent passes through
//       (pf_DecompApp::APPisUserFeasible(), inside DIP's own feasibility
//       test): the core rows, each at row_tol x max(1, |its side|); every
//       column bound at row_tol x max(1, |x_j|); integer columns at 1e-6; a
//       block whose local copy IS its model against the block's own rows at
//       row_tol x max(1, max|x_b|); a mid child's part by the child's own
//       confirmation of the candidate (as sent where its children are leaves,
//       else through the ledger of the points it replied with). A refused
//       point never enters DIP's list, its record or its upper bound.
//       Record: PF_POINT_ACCEPT event=incumbent_accepted |
//       incumbent_refused | confirm | confirm_check | candidate_recurse.
//   THE EXACT RE-ASK (pf_ContractReaskExact). A re-ask carries the
//       exact-closure flag; the child's campaign for it files RedCostEpsilon
//       at 1e-6 and runs to its exact end or its budget; a second inexact
//       answer feeds its valid bound and is not asked a third time. In force
//       wherever a re-ask exists: under the inexact guard over honest mids.
//       Record: PF_REASK_EXACT event=...
//   THE CERTIFICATE'S GAP CHECK (pf_ContractCertGapCheck). A node is
//       certifiable only when |master - polished MIP value| <= stop_tol x
//       max(1, |polished value|): what is seeded must be what the children
//       checked. Record: PF_CERT_GAP_CHECK event=checked | cert_gap_refused.
//   THE MID'S HONEST REFUSAL (pf_ContractMidRefusedTruncates). A mid whose
//       candidate point is refused has proved nothing empty: it replies
//       `inner_truncated` with its valid bound. Record:
//       PF_MID_REFUSED_TRUNCATES event=truncated | keepalive_from_seed.
//   AN UNKNOWN CARRIES ITS VALID BOUND (pf_ContractUnknownCarriesBound). A
//       root that ends `unknown` publishes the valid bound it holds in
//       bestBound, and only that: no objective, no primal, no gap. Record:
//       PF_UNKNOWN_CARRIES_BOUND event=carried | no_bound.
//   A REFUSED CLOSE IS UNPROVEN (pf_ContractRefusedGapUnproven). A root whose
//       search closed a node on a refused point and whose valid bound stays
//       below its incumbent by more than stop_tol x max(1, |incumbent|)
//       publishes feasible / unproven. Record: PF_REFUSED_GAP_UNPROVEN
//       event=proof_withheld.
//   THE OVERRIDE GUARD (pf_ContractOverrideStopGuard). A round priced at a
//       vector that is not the master's own duals may end the node only when
//       |master - L(u)| <= stop_tol x max(1, |master|): the ABSOLUTE gap, so a
//       master BELOW a valid bound is a contradiction and not a closed node.
//       Record: PF_OVERRIDE_STOP_GUARD event=override_round ...
//       within_tol_test=abs.
//   THE REFUTATION GUARD (pf_ContractBoundRefutes). A valid bound -- one
//       formed from the children's own exact prices -- above a candidate by
//       more than stop_tol x max(1, |candidate|) refutes it: at the candidate
//       door, at an incumbent the node already holds (it is taken back), and
//       at the publish (`unknown` with that bound). Record:
//       PF_BOUND_REFUTES event=bound_noted | candidate_refuted |
//       incumbent_taken_back | published_refuted; `refuted_by=bound:<v>`.
//   THE STATUS WORD OBEYS THE GAP (pf_ContractStatusObeysGap). An envelope
//       about to say `optimal` while its objective lies above its bestBound by
//       more than stop_tol x max(1, |objective|) says `feasible`
//       (proofStatus `unproven`). Never the other way. Record:
//       PF_STATUS_OBEYS_GAP event=proof_withheld; `status_by=gap`.
//   THE LEDGER'S LEAST-DEVIATION READING (pf_ContractLedgerLeastDeviation).
//       Where the hull ledger's feasibility LP is not proven optimal the hull
//       is read by its least max-deviation mix, at the same tolerance. Record:
//       PF_LEDGER_LEAST_DEVIATION event=hull_recovered | hull_declined.
//   THE TERMINAL CLAIM AT THE NODE (pf_ContractTerminalClaimNode). A terminal
//       claim still unproven after exact closure is settled by the round's
//       bound or by the node's own valid bound, and is re-examined when the
//       node closes. Record: PF_TERMINAL_CLAIM event=settled_by_node_bound
//       | retracted_at_node_close | stands_at_node_close.
//   THE BUDGET ENDS THE NODE HONESTLY (pf_ContractBudgetEndsNode,
//       pf_ContractHeldRoundStop). When a budget or a window ended a campaign
//       its held rounds end the node, which closes with its valid bound; 1000
//       held rounds at one node end the campaign with the named error
//       protocol.held_rounds. The budget's SIZE and its guard are the
//       oracle's group's, not this file's.
//   THE WITHHELD PROOF'S BOUND (pf_ContractMipTrust). A certificate names
//       what it rests on (`proof=certified_mip;trust=shipped_models`) and
//       every child is priced once, exactly, at u*, so that L(u*) -- valid
//       whatever is shipped -- is filed beside it (`bound_lagrangian=`).
//       A bound derived under shipped_models keeps that condition on an
//       inexact reply and at every publication, including a limit or error.
//       Records: PF_ORACLE_INTEGER event=trust_price | bound_lagrangian.
//
// H. THE HONEST END
//
//   THE WINDOW'S BOUND (pf_ContractWindowBound). A master keeps its best valid
//       bound and the round it came from. A root whose window or budget ended
//       its search publishes time_limit (a window) or iteration_limit (any
//       other budget) / unproven with that bound and its best checked
//       incumbent; a round left with a block and nothing to keep it alive
//       after the window fired is the stop pf.window_cut, never the error
//       pf.remote_block_lost. In force wherever the window exit is (the
//       oracle's group's PF_WINDOW_EXIT). Records: PF_WINDOW_BOUND
//       event=window_cut | published | gathered_for_bound; `;cut=window` on a
//       mid's reply token.
//   ITS SOURCE (the key pf.contract.window_bound_source, default gathered):
//       what stands behind the kept bound. gathered: the root's fused LP over
//       its own rows and the models its children shipped
//       (source=gathered_relaxation), where they are gathered -- where they
//       are not, nothing stands behind the kept bound. copies: the LP over
//       the root's own rows and its document's copies (source=relaxation,
//       valid_if=copies_are_relaxations), only where the document's copies
//       are declared relaxations (pf.contract.copies_are_relaxations=1).
//       both: gathered, then copies. none: neither; a deployment that names
//       it publishes NO bound at a limit unless a round had already earned
//       one.
//   THE DOCUMENT'S DECLARATION (the key pf.contract.copies_are_relaxations,
//       default 0): the document's copy of each mid child is a relaxation of
//       that child. It arms every copy row of every mid child (the copy-row
//       rule's first ground) and makes the `copies` source available. A false
//       declaration can censor a run and can make a copies-sourced bound
//       wrong. Such a bound carries valid_if=copies_are_relaxations: its
//       validity depends on the declaration being true.
//   THE WORDING (pf_ContractWindowWording). A gathered relaxation published
//       where no probe ran at its LP reads `valid_if=shipped_models`: it is a
//       relaxation of the document IF the models the children shipped are
//       their own. Never `valid_by=construction` without a probe.
//   THE WINDOW'S PROBE (pf_ContractWindowProbe; where pf.contract.model_probe
//       is on). Where the gathered relaxation is about to be published, every
//       child is priced once, exactly, at that LP's own duals and each mid
//       child's exact minimum is compared with the minimum of the model it
//       shipped. All agree: `valid_by=construction;
//       window_probe=<k>/<k>_agree_at_window_duals`. A mismatch: the gathered
//       bound is NOT published; a Lagrangian lower bound is used where formed.
//       Exact prices read `valid_by=children_exact_prices`; a valid child lower
//       bound used instead reads `valid_by=children_valid_bounds`. A lost price
//       with no valid bound leaves that bound unformed. A truncated price
//       does not establish model agreement.
//       Records: PF_WINDOW_PROBE event=compare | probed.
//   THE END WITH NO BOUND SOURCE (pf_ContractNoBoundSourceIsUnknown). A root
//       that ends at a limit with no kept bound and nothing behind it
//       publishes NO bound and says why (`bound_source=none; why=<why>`):
//       never a number without a source. With no checked incumbent either,
//       its status is `unknown`: a limit that left neither a point nor a
//       bound has said nothing. Record: PF_CONTRACT_HONEST_END
//       event=no_bound_source.
//
// T. THE TRUST MODEL AND THE MODEL'S IDENTITY
//
//   THE REVISION STAMP (pf_ContractModelRevision). A mid's model carries a
//       stamp that starts from the document's revision: the revision its
//       service holds x 1,000,000 + a count that moves whenever the mid's own
//       model moves. The model it ships says so (`;rev=<n>`); every
//       confirmation its parent sends carries the stamp the parent used; a
//       child asked about a stamp that is not its current one answers
//       `declined;stale;rev=<current>` without checking, and the parent then
//       gathers that child again and re-runs its seed once. Records:
//       PF_MODEL_REVISION event=bumped | stale_decline | regather_retry |
//       retried.
//   THE COPY-ROW RULE (pf_ContractCopyRowRule). A parent's model holds the
//       document's copy of each child's block. A copy row of a mid child that
//       is ARMED is the parent's own to check, and a point violating it by
//       more than 1e-6 x max(1, the block's largest |x|) is refused whatever
//       the child says. Armed by the document's declaration
//       (pf.contract.copies_are_relaxations), by the child's gathered model
//       implying the row, or by a probe's mismatch. Records:
//       PF_COPY_ROW_RULE event=armed | copy_row_refused.
//   THE MODEL PROBE (the key pf.contract.model_probe, default on; in force
//       where the children's models are gathered and the dual step is placed).
//       A certificate rests on the models the children SHIPPED. The probe sets,
//       for every mid child, the minimum over the model it shipped at the
//       fused LP's prices u* against the child's own exact answer there; they
//       agree within pf.contract.model_probe_tol x max(1, |shipped_min|,
//       |value|). A mismatch withholds a certificate, arms that child's copy
//       rows and is named (`model_mismatch@<child>`); a comparison that could
//       not be formed is counted and named, and withholds nothing.
//       THE PROBE IS A DETECTOR, NOT A PROOF: two models can have the same
//       minimum at one price vector. It looks at up to three: the seed's
//       duals, the dual step's, the window's.
//       pf.contract.model_probe_cap_s is the shipped-side MIP's own time cap;
//       0 (the default) is the oracle's cap at that node. Records:
//       PF_MODEL_PROBE event=compare | model_mismatch | step |
//       certificate_withheld | dual_step_continues | campaign.
//     WHERE THE PROBE IS ON, these are rules:
//       THE COMPARISONS TOGETHER (pf_ContractModelProbeParallel): the
//           shipped-side minima of every mid child's model are solved together
//           before the comparisons read them.
//       THE PROBE BEFORE THE SEED (pf_ContractProbeFirst): at an LP node whose
//           dual step is armed every mid child is priced once, exactly, at u*
//           BEFORE any slice is sent for confirmation, so that a mismatch arms
//           that child's copy rows before its slice is confirmed. The requests
//           are asked TOGETHER (one after another they cost 30 s at sixteen
//           mids of 256 devices), and where the node goes on to the plans at
//           u* those replies ARE the plans': each child is asked once. Record:
//           PF_PROBE_FIRST event=probed.
//       THE GATHER SHIPS THE INTEGER MARKS (pf_ContractGatherMarks): the
//           assembled model carries its columns' integer marks whether or not
//           the integer oracle is placed, so that a probe compares like with
//           like. Record: PF_GATHER_MARKS event=model_marks.
//
// THE TOLERANCES
//
//   pf.contract.row_tol   1e-9   a row's violation in its own units against
//       row_tol x max(1, |side|): the point check's core rows (and, on their
//       own scales, its bounds and its local blocks' rows), the candidate's
//       confirmation at a child and the hull ledger's band (the parent sends
//       its scale with the candidate), the exact plan check at a leaf. Under
//       the application contract the larger of this and the contract's
//       tolerance: the same scale by construction.
//   pf.contract.stop_tol  1e-6   relative to max(1, |value|): the override
//       guard, the terminal claim, the refutation, the certificate's gap
//       check, the integer close, the refused gap, the status word.
//   NOT ONE OF THESE, each for its reason: the copy row's 1e-6 on the BLOCK's
//       scale (a copy row is the document's stand-in for a subtree, and it is
//       held at 1e-6 only); integrality's 1e-6 (a distance to an integer);
//       the exact re-ask's RedCostEpsilon 1e-6 (an admission threshold in
//       reduced-cost units); DIP's own row test (feasVarTol 1e-6, feasConTol
//       1e-5, intTol 1e-5: the vendor's defaults, which PlasticFog does not
//       set and inside whose door the point check runs).
//
// DDS-free. It includes the exploratory headers that still own the paths
// named above, and nothing of this file is included by them.

#pragma once

#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

#include "pf_Config.h"
#include "pf_PointRules.h"     // how far a point stands outside a row or a bound
#include "pf_Oracle.h"          // the keys and rules of the oracle that four rules below stand on
#include "pf_ContractSettings.h"       // the window exit (the oracle's group's): the path the window's bound stands on
#include "pf_SubtreeModel.h"   // the gathered models (the oracle's group's): the path the gathered source stands on
#include "pf_OracleConfirm.h"        // the dual step and the placement (the oracle's group's): the paths the model probe stands on
#include "pf_EngineContract.h"   // the application contract's state (the oracle's group's): the candidate's scale folds it in

//---------------------------------------------------------------------------
// THE TOLERANCES (keys)
//---------------------------------------------------------------------------

/** pf.contract.row_tol: a row's violation in its own units is held to this x max(1, |side|). */
inline double pf_ContractRowTol()
{
    static const double tol = pf_Config::instance().getDouble("pf.contract.row_tol");
    return tol;
}

/** pf.contract.stop_tol: the guards' stop tolerance, relative to max(1, |value|). */
inline double pf_ContractStopTol()
{
    static const double tol = pf_Config::instance().getDouble("pf.contract.stop_tol");
    return tol;
}

/** A VALUE IS IN HAND: finite and below the solvers' infinities. The status guards read a bound and an objective
 *  against 1e30, and the answer's absent-field rule reads this same bound: what a guard takes as present is published. */
inline bool pf_ContractValueInHand(double value) { return std::isfinite(value) && std::fabs(value) < 1.0e+30; }

/** THE LIVE BOUND CLOSES THE CERTIFICATE. A fused-MIP certificate is a proof over the models the children shipped; it
 *  stands on its own -- the word `proven` -- only where the live bound closes it: L(u*), formed from every child's exact
 *  minimum of its own live model at the fused LP's duals (lagrangianExact), lies within the stop tolerance of the
 *  certified value, relative to max(1, |value|). Otherwise the optimum is proved under the contract `shipped_models`. */
inline bool pf_LiveBoundCloses(bool lagrangianExact, double boundLagrangian, double certifiedValue)
{
    if (!lagrangianExact || !pf_ContractValueInHand(boundLagrangian) || !pf_ContractValueInHand(certifiedValue)) return false;
    return certifiedValue - boundLagrangian <= pf_ContractStopTol() * std::max(1.0, std::fabs(certifiedValue));
}

/** The candidate's row scale: row_tol, or the application contract's tolerance where a campaign's seed is admitted
 *  under it (or a parent's candidate under it is being confirmed here) and that is larger. */
inline double pf_ContractCandidateRowTolScale()
{
    const pf_AppContract& contract = pf_AppContractState();
    double scale = pf_ContractRowTol();
    if (contract.active && contract.tol > scale) scale = contract.tol;
    if (contract.requestScale > scale) scale = contract.requestScale;
    return scale;
}

/** Integrality at the candidate door: a distance to the nearest integer, not a row tolerance. */
inline double pf_ContractIntTol() { return 1.0e-6; }

/** The copy row's tolerance, relative to max(1, the block's largest |x|): measured at 1e-6 and only there. */
inline double pf_ContractCopyRowTol() { return 1.0e-6; }

/** The admission threshold an exact-closure campaign files (RedCostEpsilon). */
inline double pf_ContractExactClosureEps() { return 1.0e-6; }

/** A BLOCK'S TERM IN A BOUND FORMED AT A ROUND'S PRICES: the child's bound where its reply carried one (the lower of
 *  it and its column's value); else its column's value where that value is an exact minimum. ownBlock: the block is
 *  priced in the master's own process; replyStamped / replyProven: a remote reply's proof word is there / is `proven`.
 *  False: the block leaves the bound unformed. */
inline bool pf_ContractBlockTerm(bool ownBlock, bool replyStamped, bool replyProven, bool hasBound, double bound,
                                 bool hasValue, double value, double& use)
{
    (void)replyStamped;   // a reply with no proof word claims nothing: it is not the master's own block
    if (hasBound) { use = hasValue ? ((value < bound) ? value : bound) : bound; return true; }
    if (hasValue && (ownBlock || replyProven)) { use = value; return true; }
    return false;
}

/** THE BOUND FILED AT THE SEEDS (the first phase-II state of node 0): L(u*) from the kept plans; the fused MIP's own
 *  where it is higher and is not withheld (the certificate's gap check, a model mismatch); the trust round's L(u*) in
 *  its place where it is. modelMoved: a child declined this campaign's candidate `stale` -- its model is no longer the
 *  one these bounds were formed over. */
struct pf_ContractSeedBound
{
    bool have = false;
    double bound = 0.0;
    const char* source = "-";
};
inline pf_ContractSeedBound pf_ContractSeedBoundOf(bool keptFormed, double keptBound, bool mipRun, double mipBound, bool mipWithheld,
                                                  bool lagrangianFormed, double lagrangianBound, bool modelMoved)
{
    pf_ContractSeedBound s;
    if (modelMoved) return s;
    if (keptFormed) { s.have = true; s.bound = keptBound; s.source = "l_ustar"; }
    if (!mipWithheld && mipRun && std::isfinite(mipBound) && (!s.have || mipBound > s.bound))
    {
        s.have = true; s.bound = mipBound; s.source = "mip";
    }
    if (mipWithheld && lagrangianFormed && std::isfinite(lagrangianBound) && (!s.have || lagrangianBound > s.bound))
    {
        s.have = true; s.bound = lagrangianBound; s.source = "bound_lagrangian";
    }
    return s;
}

/** A stored column stands for the candidate's part only when every coordinate is finite and lies within the scale of
 *  ITS OWN magnitude (scale * max(1, |coordinate|)): a recomposition's noise stays inside it, and no coordinate's
 *  difference is measured against another coordinate's magnitude, where a row with a large coefficient would turn it
 *  into a material residual. Row feasibility keeps its own tolerance. */
inline bool pf_ContractColumnStandsForPart(const std::vector<double>& part, const std::vector<double>& column, double scale)
{
    if (part.size() != column.size()) return false;
    for (std::size_t pf_coordinateIndex = 0U; pf_coordinateIndex < part.size(); pf_coordinateIndex++)
    {
        const double pf_coordinate = part[pf_coordinateIndex];
        if (!std::isfinite(pf_coordinate) || !std::isfinite(column[pf_coordinateIndex])) return false;
        const double pf_magnitude = std::fabs(pf_coordinate);
        const double pf_band = scale * (pf_magnitude > 1.0 ? pf_magnitude : 1.0);
        if (!(std::fabs(pf_coordinate - column[pf_coordinateIndex]) <= pf_band)) return false;
    }
    return true;
}

/** THE NAME `proof=at-oracle;contract=app<tol>`: admitted: the campaign's seed is admitted under the application
 *  contract; optimal: the answer's status; closedAtSeeds: that campaign closed at its seeds, at round zero. */
inline bool pf_ContractAtOracleProof(bool admitted, bool optimal, bool closedAtSeeds)
{
    return admitted && optimal && closedAtSeeds;
}

/** THE CLOSE AT THE SEEDS: the master, over the columns it is seeded with, meets a valid bound on a point the
 *  check accepted. gap is master - bound, gapRel the same over max(1, |master|), absTol what the node may hide. */
inline bool pf_ContractSeedsClose(bool haveBound, double gap, double gapRel, double absTol, bool haveIncumbent,
                                  double incumbent, double master)
{
    return haveBound && std::fabs(gapRel) <= pf_ContractStopTol() && std::fabs(gap) <= absTol && haveIncumbent
        && incumbent <= master + absTol;
}

/** THE CLOSE ON THE INCUMBENT, at a linear root's round zero: an incumbent the check accepted whose own value lies within
 *  absTol of the valid bound, either side, with the master within the stop tolerance of that bound (gapRel is
 *  master - bound over max(1, |master|): the seeds are the points the check accepted). A NaN refuses. */
inline bool pf_ContractIncumbentMeetsBound(bool haveBound, double gapRel, double absTol, bool haveIncumbent,
                                           double incumbent, double bound)
{
    return haveBound && haveIncumbent && std::fabs(gapRel) <= pf_ContractStopTol()
        && std::fabs(incumbent - bound) <= absTol;
}

/** THE ABSOLUTE TOLERANCE OF THE CLOSE AT THE SEEDS: the node's own (baseTol) or, where the close reads the application
 *  contract's scale (appClose), contractTol x max(1, |master|) when that is the larger. */
inline double pf_ContractSeedsCloseTol(double baseTol, bool appClose, double contractTol, double master)
{
    return appClose ? std::max(baseTol, contractTol * std::max(1.0, std::fabs(master))) : baseTol;
}

/** WHAT A LINEAR ROOT'S ROUND ZERO OFFERS DIP where the master's close did not close it: nothing where DIP holds an
 *  incumbent that meets the bound or lies below it; else the exact point the check validated at the node, where its
 *  value meets the bound (pf_ContractIncumbentMeetsBound); else the engine's admitted point, where its value does; else
 *  nothing. A value that is NaN meets nothing. */
enum class pf_RoundZeroOffer
{
    none,
    exact_point,
    admitted_point
};

inline pf_RoundZeroOffer pf_ContractRoundZeroOffer(bool haveBound, double bound, double gapRel, double absTol,
                                                   bool dipHolds, double dipValue, double exactValue,
                                                   double admittedValue)
{
    if (dipHolds && !(dipValue - bound > absTol)) return pf_RoundZeroOffer::none;
    if (pf_ContractIncumbentMeetsBound(haveBound, gapRel, absTol, true, exactValue, bound))
        return pf_RoundZeroOffer::exact_point;
    if (pf_ContractIncumbentMeetsBound(haveBound, gapRel, absTol, true, admittedValue, bound))
        return pf_RoundZeroOffer::admitted_point;
    return pf_RoundZeroOffer::none;
}

/** WHERE THAT STEP RUNS, decided at the seed: the root, its fused model linear, the engine's point admitted under the
 *  application contract, round zero armed by the plans at u*, a slice validated for every block and none refused,
 *  every slice sent to a child confirmed, and every copy row of every mid child armed by the test of implication (not
 *  by the declaration pf.contract.copies_are_relaxations, nor after a model-probe mismatch at that child). */
inline bool pf_ContractRoundZeroLinear(bool root, bool linear, bool admitted, bool armed, unsigned long blocks,
                                       unsigned long validated, unsigned long refused, unsigned long sent,
                                       unsigned long confirmed, bool copyRowsAllImplied)
{
    return root && linear && admitted && armed && blocks > 0UL && validated == blocks && refused == 0UL
        && confirmed == sent && copyRowsAllImplied;
}

//---------------------------------------------------------------------------
// C. THE CERTIFICATE AND ITS CHECKS (rules: no switch, no key)
//---------------------------------------------------------------------------

/** THE POINT CHECK AT ADMISSION. */
inline bool pf_ContractPointCheck() { return true; }

/** THE EXACT RE-ASK: in force (the inexact guard over honest mids it stands on is a rule of pf_Oracle.h). */
inline bool pf_ContractReaskExact() { return pf_OracleInexactGuard() && pf_OracleHonestMid(); }

/** THE CERTIFICATE'S GAP CHECK. */
inline bool pf_ContractCertGapCheck() { return true; }

/** THE MID'S HONEST REFUSAL. */
inline bool pf_ContractMidRefusedTruncates() { return true; }

/** AN UNKNOWN CARRIES ITS VALID BOUND. */
inline bool pf_ContractUnknownCarriesBound() { return true; }

/** A REFUSED CLOSE IS UNPROVEN. */
inline bool pf_ContractRefusedGapUnproven() { return true; }

/** THE OVERRIDE GUARD, on the absolute gap. */
inline bool pf_ContractOverrideStopGuard() { return true; }

/** THE REFUTATION GUARD. */
inline bool pf_ContractBoundRefutes() { return true; }

/** THE STATUS WORD OBEYS THE GAP. */
inline bool pf_ContractStatusObeysGap() { return true; }

/** THE LEDGER'S LEAST-DEVIATION READING. */
inline bool pf_ContractLedgerLeastDeviation() { return true; }

/** THE TERMINAL CLAIM AT THE NODE. */
inline bool pf_ContractTerminalClaimNode() { return true; }

/** THE BUDGET ENDS THE NODE HONESTLY, and its detector: this many held rounds at one node end the campaign. */
inline bool pf_ContractBudgetEndsNode() { return true; }
inline long pf_ContractHeldRoundStop() { return 1000L; }

/** THE WITHHELD PROOF'S BOUND: a certificate names what it trusts, and L(u*) is filed beside it. */
inline bool pf_ContractMipTrust() { return true; }

/** The rules of section C as one record's fields (the settings lines print them under their record names). */
inline std::string pf_ContractRecordC()
{
    return std::string("contract.point_check=1 contract.reask_exact=") + (pf_ContractReaskExact() ? "1" : "0")
        + " contract.cert_gap_check=1 contract.mid_refused_truncates=1 contract.unknown_carries_bound=1"
          " contract.refused_gap_unproven=1 contract.override_stop_guard=abs contract.bound_refutes=1"
          " contract.status_obeys_gap=1 contract.ledger_least_deviation=1 contract.terminal_claim=node"
          " contract.budget_ends_node=1 contract.held_round_stop=1000 contract.mip_trust=1 "
        + pf_Config::instance().recordOf("pf.contract.row_tol") + " " + pf_Config::instance().recordOf("pf.contract.stop_tol");
}

//---------------------------------------------------------------------------
// H. THE HONEST END
//---------------------------------------------------------------------------

/** THE WINDOW'S BOUND: in force (the window exit it stands on is a rule of pf_Oracle.h). */
inline bool pf_ContractWindowBound() { return pf_OracleWindowExit(); }

/** pf.contract.window_bound_source: what stands behind the kept bound. */
enum class pf_ContractWindowSource { Gathered, Copies, Both, None };
inline pf_ContractWindowSource pf_ContractWindowSourceOf(const std::string& word)
{
    if (word == "copies") return pf_ContractWindowSource::Copies;
    if (word == "both") return pf_ContractWindowSource::Both;
    if (word == "none") return pf_ContractWindowSource::None;
    return pf_ContractWindowSource::Gathered;
}
inline pf_ContractWindowSource pf_ContractWindowSourceValue()
{
    static const pf_ContractWindowSource value = pf_ContractWindowSourceOf(pf_Config::instance().get("pf.contract.window_bound_source"));
    return value;
}

/** pf.contract.copies_are_relaxations: the document declares its copies of mid children to be relaxations of them. */
inline bool pf_ContractCopiesDeclared()
{
    static const bool declared = (pf_Config::instance().get("pf.contract.copies_are_relaxations") == "1");
    return declared;
}

/** The gathered relaxation stands behind the kept bound: the models are gathered (pf.oracle.subtree_model, default
 *  gather) and the key names it -- which is the default of both, so the rule is in force with nothing set. */
inline bool pf_ContractWindowGatheredWanted()
{
    const pf_ContractWindowSource s = pf_ContractWindowSourceValue();
    return pf_ContractWindowBound() && pf_OracleSubtreeGatherKey()
        && (s == pf_ContractWindowSource::Gathered || s == pf_ContractWindowSource::Both);
}
/** The document-copy relaxation stands: the key names it AND the document's copies are declared relaxations. */
inline bool pf_ContractWindowCopiesWanted()
{
    const pf_ContractWindowSource s = pf_ContractWindowSourceValue();
    return pf_ContractWindowBound() && pf_ContractCopiesDeclared()
        && (s == pf_ContractWindowSource::Copies || s == pf_ContractWindowSource::Both);
}
/** The source IN FORCE in this process, by name (the records). */
inline const char* pf_ContractWindowSourceName()
{
    const bool g = pf_ContractWindowGatheredWanted();
    const bool c = pf_ContractWindowCopiesWanted();
    return g ? (c ? "both" : "gathered") : (c ? "copies" : "none");
}

/** THE WORDING: an unprobed gathered relaxation is `valid_if=shipped_models`. */
inline bool pf_ContractWindowWording() { return true; }

/** pf.contract.model_probe: the key alone (the probe's own readers are below). */
inline bool pf_ContractModelProbeKey()
{
    static const bool on = (pf_Config::instance().get("pf.contract.model_probe") == "on");
    return on;
}

/** THE WINDOW'S PROBE: where the probe is on. */
inline bool pf_ContractWindowProbe() { return pf_ContractModelProbeKey(); }

/** THE END WITH NO BOUND SOURCE: no bound, the reason said; `unknown` where there is no checked incumbent either. */
inline bool pf_ContractNoBoundSourceIsUnknown() { return true; }

/** THE WINDOW PROBE'S VERDICT over its mid children's comparisons. 2: a shipped minimum contradicts its child's price.
 *  1: every comparison is formed, like with like. 3: none contradicts the gathered relaxation and none vouches for it.
 *  0: the probe did not form. onInterval counts the comparisons that rested on a price interval (a bound and a feasible
 *  value), not on an exact minimum. */
inline int pf_ContractWindowProbeVerdict(unsigned long midChildren, unsigned long mismatches, unsigned long unformed,
                                         unsigned long lost, unsigned long oneSided, unsigned long onInterval)
{
    if (mismatches > 0UL) return 2;
    if (midChildren > 0UL && unformed == 0UL && lost == 0UL) return (oneSided > 0UL || onInterval > 0UL) ? 3 : 1;
    return 0;
}

/** THE WINDOW'S NOTE: is the window_bound diagnostic written for the bound a budget's end chose? source and gathered
 *  are the choice's own words; kept: a bound is chosen; truePresent: the search's own valid bound stands. */
inline bool pf_ContractWindowNoteWritten(const std::string& source, const std::string& gathered, bool kept, bool truePresent)
{
    return source == "gathered_relaxation" || source == "window_lagrangian" || source == "relaxation"
        || gathered == "probe_mismatch" || (!kept && !truePresent);
}

/** THE WINDOW'S NOTE where the gathered relaxation is published under `valid_if=shipped_models`: what it says of the
 *  probe at that LP. probe is the choice's own word: `-` (none ran), `unformed` (one ran and formed no verdict), or
 *  what a probe that formed found. token: the `window_probe=` part written beside the wording; clause: the
 *  sentence's own words. */
inline void pf_ContractWindowNoteProbe(const std::string& probe, std::string& token, std::string& clause)
{
    token = (probe == "-") ? std::string() : ("; window_probe=" + probe);
    if (probe == "-") clause = "no probe ran at this LP";
    else if (probe == "unformed") clause = "the probe at this LP's duals formed no verdict and vouches for nothing";
    else clause = "the probe at this LP's duals found no shipped minimum above its child's price and vouches for none of them";
}

/** THE STAND-IN'S BOUND at a master that priced a stand-in itself: does the bound it kept stand for the document's
 *  problem? keptRound: the round the kept bound is earned at; ownFirstRound, belowFirstRound: the round of this
 *  master's first own stand-in and of the first one a master below it reported (-1: none). */
inline bool pf_ContractStandInBoundStands(bool keptHave, long long keptRound, long long ownFirstRound, long long belowFirstRound)
{
    if (!keptHave) return false;
    if (ownFirstRound >= 0LL && keptRound >= ownFirstRound) return false;
    if (belowFirstRound >= 0LL && keptRound >= belowFirstRound) return false;
    return true;
}

/** THE END THAT SAID NOTHING: a budget ended the search and left neither a valid bound nor a checked incumbent. */
inline bool pf_ContractBudgetEndSaysNothing(const std::string& budgetKind, bool boundStands, bool incumbentStands)
{
    (void)budgetKind;   // a window, a seconds budget and a round budget alike
    return pf_ContractNoBoundSourceIsUnknown() && !boundStands && !incumbentStands;
}

/** Section H as one record's fields. */
inline std::string pf_ContractRecordH()
{
    const pf_Config& config = pf_Config::instance();
    return std::string("contract.window_bound=") + (pf_ContractWindowBound() ? "1" : "0")
        + " contract.window_source_in_force=" + pf_ContractWindowSourceName()
        + " contract.window_wording=1 contract.window_probe=" + (pf_ContractWindowProbe() ? "1" : "0")
        + " contract.no_bound_source=unknown "
        + config.recordOf("pf.contract.window_bound_source") + " " + config.recordOf("pf.contract.copies_are_relaxations")
        + " " + config.recordOf("pf.contract.model_probe");
}

//---------------------------------------------------------------------------
// T. THE TRUST MODEL AND THE MODEL'S IDENTITY
//---------------------------------------------------------------------------

/** THE REVISION STAMP: always, and from the document's revision. */
inline bool pf_ContractModelRevision() { return true; }
inline bool pf_ContractModelRevisionFromDocument() { return true; }

/** THE COPY-ROW RULE. */
inline bool pf_ContractCopyRowRule() { return true; }

/** THE MODEL PROBE: the key, in force where the children's models are gathered and the dual step is placed -- the
 *  defaults of pf.oracle.subtree_model, pf.oracle.dual_step and pf.oracle.placement, so with nothing set it is
 *  in force; a deployment that places no master, or builds from copies, has nothing for it to act on. */
inline bool pf_ContractModelProbe()
{
    return pf_ContractModelProbeKey() && pf_OracleSubtreeGatherKey() && pf_OracleDualStep();
}

/** pf.contract.model_probe_tol: the comparison's tolerance, relative to max(1, |shipped_min|, |value|). */
inline double pf_ContractModelProbeTol()
{
    static const double tol = pf_Config::instance().getDouble("pf.contract.model_probe_tol");
    return tol;
}

/** pf.contract.model_probe_cap_s: the shipped-side MIP's own time cap, seconds; 0 = the oracle's cap at the node. */
inline double pf_ContractModelProbeCapSeconds()
{
    static const double seconds = pf_Config::instance().getDouble("pf.contract.model_probe_cap_s");
    return seconds;
}
inline bool pf_ContractModelProbeCapSet() { return pf_ContractModelProbeCapSeconds() > 0.0; }

/** WHERE THE PROBE IS ON: the comparisons together, the probe before the seed, the gather ships the integer marks. */
inline bool pf_ContractModelProbeParallel() { return true; }
inline bool pf_ContractProbeFirst() { return true; }
inline bool pf_ContractGatherMarks() { return pf_ContractModelProbeKey(); }

/** Section T as one record's fields. */
inline std::string pf_ContractRecordT()
{
    const pf_Config& config = pf_Config::instance();
    return std::string("contract.model_revision=document contract.copy_row_rule=1 contract.model_probe_in_force=")
        + (pf_ContractModelProbe() ? "1" : "0") + " contract.probe_parallel=1 contract.probe_first=1 contract.gather_marks="
        + (pf_ContractGatherMarks() ? "1" : "0") + " " + config.recordOf("pf.contract.model_probe_tol") + " "
        + config.recordOf("pf.contract.model_probe_cap_s");
}

//---------------------------------------------------------------------------
// THE STAND-IN AND THE END'S WORD
//
//   THE STAND-IN. A block the failure policy substituted is priced on its master's own copy of it by the solver
//       library's built-in pricing. That copy is the document's statement of the block, not the service's model:
//       the campaign that finishes over it has solved the document with the copy in the block's place. So it
//       claims no proof of the original problem -- `feasible`, unproven, where its search would say optimal -- it
//       publishes no bound of its own search (the bound that stands is the best valid one kept from the rounds
//       before the first stand-in round, each priced by every child on its own model; else none), a mid over a
//       stand-in never answers `proven`, and the answer names the services stood in for (`stand_in=`).
//       Records: PF_HOSTING event=substitute; PF_CONTRACT_HONEST_END event=stand_in | stand_in_published.
//   THE END'S WORD. What a master prints of its campaign's end is the word its own records earned, on every path --
//       the path that publishes no results envelope included. pf_ContractEndWord() is that rule as one function
//       of the end's facts; a campaign a named end closed prints its block where the end is published.
//       Record: PF_CONTRACT_HONEST_END event=word_differs (the printed word and a published status disagree).
//---------------------------------------------------------------------------

/** The facts a campaign's end is worded from; each is what the master's own records concluded. */
struct pf_ContractEndFacts
{
    int searchExit = 9;              // the search's own exit: 0 optimal, 1 time limit, 2 node limit, 3 solution limit,
                                     // 4 feasible, 5 infeasible, 6 no memory, 7 failed, 8 unbounded, 9 unknown
    bool budgetEnded = false;        // a budget ended the search
    bool windowEnded = false;        // ... and the budget is the window
    bool boundStands = true;         // a valid bound is in hand
    bool incumbentStands = true;     // a checked incumbent is in hand
    bool lostEnded = false;          // a lost child ended the campaign as a distributed solve
    bool unguarded = false;          // a node closed after an inexact round with no valid bound that closes it
    bool inexactClaims = false;      // the search closed on claims nothing settled
    bool bestEffortClaims = false;   // the closing claims were proven or best_effort, at least one best_effort
    bool refusedPoint = false;       // a node closed on a point the check refused
    bool gapOpen = false;            // the incumbent lies above the valid bound beyond the stop tolerance
    bool refuted = false;            // the incumbent lies below a valid bound beyond the stop tolerance
    bool standIn = false;            // a remote block is priced on the master's own copy of it
};

/** THE END'S WORD, in the spelling of the printed solution block. */
inline const char* pf_ContractEndWord(const pf_ContractEndFacts& facts)
{
    static const char* const searchWord[] = {"Optimal", "TimeLimit", "NodeLimit", "SolLimit", "Feasible", "Infeasible",
                                             "NoMemory", "Failed", "Unbounded", "Unknown"};
    const int exit = (facts.searchExit >= 0 && facts.searchExit <= 8) ? facts.searchExit : 9;
    if (facts.lostEnded) return "Failed";
    if (facts.budgetEnded)
    {
        if (!facts.boundStands && !facts.incumbentStands) return "Unknown";
        if (facts.refuted) return "Unknown";
        return facts.windowEnded ? "TimeLimit" : "NodeLimit";
    }
    if (exit == 0)
    {
        if (facts.refuted) return "Unknown";
        if (facts.unguarded || facts.inexactClaims || facts.bestEffortClaims || facts.standIn || facts.gapOpen) return "Feasible";
        return "Optimal";
    }
    if ((exit == 5 || exit == 8) && facts.standIn) return "Unknown";
    if (exit == 5 && (facts.refusedPoint || facts.unguarded)) return "Unknown";
    // an incumbent the bound refutes is not stood behind at any exit that could have left one: a limit of time,
    // of nodes or of solutions, or a feasible end
    if ((exit == 1 || exit == 2 || exit == 3 || exit == 4) && facts.refuted) return "Unknown";
    return searchWord[exit];
}

/** THE END'S STAND-IN FACT: is any block of this campaign answered by a stand-in -- one this master priced
 *  itself, or one a master BELOW it priced and reported? Either way the answer rests on a block its own child did
 *  not price. Every master's printed word withholds an original-domain proof, as its envelope does.
 *  belowFirstRound: this master's round when a descendant first reported a stand-in (-1: none). */
inline bool pf_ContractEndOverStandIn(bool ownStandIn, long long belowFirstRound)
{
    return ownStandIn || belowFirstRound >= 0LL;
}

/** THE PRINTED INCUMBENT: does the solution block print the search's upper bound beside this end's word? */
inline bool pf_ContractEndPrintsIncumbent(const std::string& endWord)
{
    return endWord != "Unknown";   // an unknown carries no objective: a refuted or unaccepted incumbent is not printed
}

/** The same, where the caller knows whether the search holds an incumbent at all: the search's upper bound is
 *  printed as an incumbent only where there is one (an end with none -- infeasible, failed -- prints none). */
inline bool pf_ContractEndPrintsIncumbent(const std::string& endWord, bool incumbentExists)
{
    return incumbentExists && pf_ContractEndPrintsIncumbent(endWord);
}

/** THE SOLUTION OUTPUT FOLLOWS THE CHECKS: the solution file and the printed point are the incumbent the end
 *  stands behind. A point its own check withheld, and a point beside an end that says Unknown, is neither written
 *  to the file nor printed. */
inline bool pf_ContractSolutionOutputStands(bool pointWithheld, const std::string& endWord)
{
    return !pointWithheld && pf_ContractEndPrintsIncumbent(endWord);
}

/** A NAMED END'S BLOCK: does it print the bound and the incumbent the end left standing, or `none`? */
inline bool pf_ContractEndBlockCarries(const std::string& endWord, bool errorBoundArmed)
{
    // a halt leaves neither standing: the stop command ended the campaign, and nothing it held is this end's to print
    return (endWord != "Failed" && endWord != "Infeasible" && endWord != "Halted") || (endWord == "Failed" && errorBoundArmed);
}
