//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_MipNoPoint.h -- the rules and keys over a node's certificate, its refused points and its shipped models,
// each with its record. Every rule here is always in force (pf_Config.h's retired-names table names the switch each
// once had); the keys are pf_Config.h's (pf.oracle.integer, pf.contract.model_probe, pf.oracle.mip_no_point) and are
// named with their parts.
//
//   A MID'S HONEST REFUSAL (a rule; record PF_MID_REFUSED_TRUNCATES; without it a feasible instance publishes
//       `infeasible`) A MID whose inner campaign ended with no incumbent and a candidate point REFUSED by the point
//       check (pf_HonestResult::pointRefused > 0) has proved nothing empty: the refused node is closed with its
//       bound recorded, not shown infeasible. `proofStands` in runMidInnerCampaign() reads the field,
//       and such a mid replies `inner_truncated` with no column and its valid bound (the honest mids' own no-incumbent
//       reply), not "proved its block empty; proof=confirmed". The root has the same rule at its node close
//       (`infeasible` withheld, status unknown).
//       THE PARENT'S SIDE: that reply carries no column, and the honest mids' rule keeps the block
//       out of DIP's built-in IP fallback with a column DIP already holds -- the last one built from that child's
//       reply in this campaign, or a pooled one. At a placed parent's first round neither exists and the campaign
//       would end in the named error pf.remote_block_lost; so the slice the oracle SEEDED for the block
//       (the child confirmed it; the master holds it) is the third keep-alive source, so the round is answered,
//       inexactly, with the child's bound, and the campaign goes on to its own end.
//       Records: PF_MID_REFUSED_TRUNCATES event=truncated (the mid, once per such campaign);
//       event=keepalive_from_seed (the parent, per round so answered).
//
//   AN UNKNOWN CARRIES ITS BOUND (a rule; record PF_UNKNOWN_CARRIES_BOUND; else `unknown` has no bestBound while a valid
//       bound sits in the `true_bound` diagnostic) A ROOT that ends `unknown` -- `infeasible` withheld because a
//       node's point is refused, or because it rests on an inexact phase-I round -- publishes the best valid bound
//       it holds in the envelope's bestBound field: the search's true_lb (every closed node's bound is in it, the
//       refused node's too), which is the value the `true_bound` diagnostic names. The absent rule lets an `unknown`
//       so armed carry its bound, and only its bound: no objective, no primal, no gap. Its source is said in a
//       diagnostic, `unknown_bound=<v>; source=search_true_lb; why_unknown=...`. With no finite true_lb nothing is
//       carried and the diagnostic says `unknown_bound=none`.
//       Record: PF_UNKNOWN_CARRIES_BOUND event=carried | no_bound (the root).
//
//   THE CERTIFICATE'S GAP CHECK (a rule; record PF_CERT_GAP_CHECK; else `x_int_corruptseed`, master 117644.99999999987
//       against the MIP's 117646, certifies) The certificate reads the fused MIP's own point and never the master. A master
//       seeded with exactly the plans the children confirmed has, at its first phase-II state, the MIP's value: each
//       block holds one column, the plan, at weight 1. Under this rule a node is certifiable only when
//       |master value - polished MIP value| <= pf_ContractStopTol() x max(1, |polished value|) (1e-6 relative, the stop
//       tolerance). Otherwise NO CERTIFICATE: what is seeded is not what the children checked. The node does not
//       end at round zero, the MIP's bound is NOT filed there (it is the certificate's bound; L(u*) is filed in its
//       place where the trust record rule formed it), the fused point -- which the children did confirm and the point
//       check accepted -- stays the incumbent, and the campaign continues from the seeded master at its own duals.
//       Records: PF_CERT_GAP_CHECK event=checked | cert_gap_refused (the node, at round zero);
//       incumbent_where=cert_gap_refused and cert_gap= on the campaign's line; the envelope's diagnostic
//       `cert_gap_refused: ...`.
//
//   THE COPY-ROW RULE (a rule; record PF_COPY_ROW_RULE; without it, on `x_lp_lie` and `x_int_lie`, DIP's own test refuses
//       the point on the copy row `sub000@6` and the node-close rule accepts it, because the strict check skips a mid child's copy
//       and asks the child, who lies) A parent's compiled model holds the document's COPY of each child's block. For a
//       mid child that copy is a stand-in, and the strict check leaves it to the child. Under this rule a copy row of a
//       mid child is the parent's own to check wherever it is ARMED, and a point violating an armed row by more than
//       its tolerance is REFUSED WHATEVER THE CHILD SAYS. A row is armed when
//         (a) the document declares its copies relaxations -- pf.contract.copies_are_relaxations=1, the document's declaration:
//             every copy row of every mid child (armed_by=declaration); or
//         (b) the child's GATHERED model implies it (pf.oracle.subtree_model=gather): the row is in the gathered model
//             with bounds at least as tight, or it is a column bound the gathered column's bounds give, or an LP over
//             the gathered model (its LP relaxation) keeps the row's activity inside the row's bounds
//             (armed_by=gathered_model). Tested once per gathered model and kept beside it.
//       A row with neither ground stays the child's to judge. THE LIMIT, said here because the fault matrix
//       shows it: (b) reads the model the child SHIPPED. A child that ships a model with the implying row dropped
//       (`relax@`) disarms exactly the copy row its lie would violate; only the declaration arms it then.
//       Two doors: the seed (a slice or plan for a mid child that violates an armed row is not seeded and counts as a
//       decline, whatever the child's CONFIRMED) and the candidate check (the candidate is refused; the child is
//       not asked). The tolerance: the copy row's tolerance (default 1e-6) x max(1, the block's largest |x|).
//       Records: PF_COPY_ROW_RULE event=armed (per block: rows, armed, by, the rows left unarmed);
//       event=copy_row_refused (door, block, child, row, activity, bounds, violation, tolerance, child_verdict);
//       the envelope's diagnostic `copy_row_refused=<n>; first=...`.
//
//   pf.oracle.integer=mip_nodes   (the key's default, beside `mip`: `mip` is global, and on an
//       LP tree it saves one round and gives up the only check of the shipped models -- `x_lpmip_tighten` certifies
//       a false proof where `x_lp_tighten` is correct in 8 rounds) The fused MIP is solved only at a placed node whose
//       SUBTREE HOLDS AN INTEGER COLUMN: an integer mark on one of the node's own columns, or on a column of a
//       gathered model (the count the `mip` record calls ints=). A node with none keeps the dual step exactly as with
//       no fused MIP: the fused LP's slices are seeded, the first round is priced at u*, and its children's
//       true pricing decides. Everything the `mip` family needs in every process is on under either value
//       (pf_OracleIntegerMip() reads both): a shipped model carries its integer marks, a leaf answers an exact
//       CONFIRM, rc* is kept for a request at u*. `mip` keeps its meaning.
//       One more condition under this value only: a node is certifiable only when EVERY pending slice is confirmed
//       (under `mip` a declined slice of a non-integer block leaves the test to the fused point's own check).
//       Records: PF_ORACLE_INTEGER event=mip_nodes (per seed: ints, mip_here, what the node solves); the gate line.
//
//   pf.contract.model_probe=on   (the key's default) A certificate rests on the models the children SHIPPED, and nobody
//       checks that the model shipped is the model held. THE PROBE: at a placed node, for every MID child, two numbers
//       that are one LP (or MIP) under a true shipped model:
//         shipped_min   the minimum over the model the child shipped of the child's part of the objective at the fused
//                       LP's prices u* (rc* on the block's own columns, 0 on its private ones), solved at the parent:
//                       an LP over the gathered model, and a MIP (CBC, gap 0, the fused MIP's cap) where the gathered
//                       model carries integer marks -- the LP value alone lies below an integer child's exact price by
//                       the block's integrality gap, on a clean cell too;
//         child's price the child's own EXACT answer at u*: [lb, value] from its reply (value when its token keeps the
//                       round exact; its reported bound beside it).
//       They agree when shipped_min lies in [lb - tol, value + tol], tol = pf.contract.model_probe_tol (default 1e-6) x
//       max(1, |shipped_min|, |value|). Otherwise: `model_mismatch@<child>`, both values recorded.
//       WHERE THE CHILD'S PRICE COMES FROM. At a CERTIFIABLE node: the trust record rule's request (required: the service
//       refuses the probe under mip|mip_nodes without it). At a mip node that is NOT certifiable and whose dual step is
//       disarmed (a declined plan): the same request, sent for the probe. Wherever a round is priced at u* (an LP-only
//       node's dual step; the hold at u*): that round's own replies, nothing extra.
//       WHAT A MISMATCH DOES. At a node that would have certified: NO CERTIFICATE. The fused point stays the incumbent
//       if the point check accepts it, the MIP's bound is NOT filed (L(u*), from the children's exact prices, is), and
//       the campaign continues as an uncertifiable node's does (the dual step re-armed). A child whose price could not
//       be compared (its reply lost, or the shipped model's MIP not proven within the cap) is counted `unformed` and
//       named on the proof line (`probe=<agreeing>/<mid children>_agree_at_ustar`); only a MISMATCH withholds a
//       certificate. Under the dual step: the round priced at u* never ends the node (the next is priced at the
//       master's own duals), as after a decline.
//       A CHILD CAUGHT IN A MISMATCH LOSES THE BENEFIT OF THE DOUBT: under the copy-row rule every copy row of
//       that child is armed for the rest of the campaign (armed_by=model_mismatch), and at a mip node its seeded plan
//       is checked again and taken back if it violates one. If the document's copy is not a relaxation of that child,
//       this can censor a run; it cannot make one wrong.
//       THE LIMIT: a detector, not a proof. Two models can have the same minimum at one price vector.
//       Records: PF_MODEL_PROBE event=compare (per mid child: where, shipped_min, shipped_kind, child_value,
//       child_lb, gap, tol, verdict, shipped_ms, price_ms); event=model_mismatch tag=model_mismatch@<child>;
//       event=certificate_withheld | dual_step_continues; event=campaign; the envelope's diagnostic `model_probe: ...`.
//
//   THE REVISION STAMP (a rule; record PF_MODEL_REVISION; a count that restarts at 1 on a new
//       module would guard a move inside one submission only) THE STAMP STARTS FROM THE DOCUMENT'S REVISION AND MOVES
//       WITH IT. A mid's stamp is the document revision its service holds (the arriving module's, m_HeldProblemRevision)
//       in front of a count: held x 1,000,000 + count, the count 1 at a new module and moved whenever the mid's
//       own model moves. A model gathered under document revision r and a model held under r' > r can then never carry
//       the same number, whatever each count is; a count alone would read 1 for both after an update. Besides: the
//       stamp rides the gather reply (`;rev=`), every CONFIRM carries the stamp the parent used, a child asked about
//       another stamp answers `declined;stale;rev=<current>` and the parent re-gathers and re-runs its seed once.
//       A module with no revision (held = 0) stamps with the count alone.
//       Records: PF_MODEL_REVISION, its numbers stamps; document_revision= beside them.
//       TEST HOOK (pf_TestFault.h): PF_TEST_FAULT_STALE_SHIP=<n> applies stale@ | stale_loose@ after the named mid's n-th
//       model ship (default 1): on the update lane n = 2 moves the mid's model after submission B's gathering.
//
//   THE NODE-CLOSE RECORD (records only): PF_TERMINAL_CLAIM's node-close record reads DIP's phase -- `phase2=` is the
//       callback's argument, which is the node's FEASIBLE STATUS, not its phase. The record reads DIP's phase as
//       the node left it (DecompAlgo::m_phaseLast: phase II is PHASE_PRICE2 or PHASE_CUT), names it (`phase_last=`),
//       and prints the status beside it (`node_feasible=`). The retraction test reads the callback's argument; a record
//       with phase2=0 node_feasible=1 on a retraction shows that case.
//
//   pf.oracle.mip_no_point=warm|plan   (default warm; under `plan` `x_mipa_cap20ms_d4` takes 714.9 s, against 159.3 s without the oracle) What a
//       node does when its capped fused MIP leaves NO POINT (mip_capped_no_point). `plan`:
//       the plan path, one exact price request per block at u* before the first round. `warm`: the campaign starts AS
//       ONE WITHOUT THE ORACLE DOES -- nothing is seeded from the oracle, no plan is requested, the dual step is disarmed (no round at
//       u*), and the warm pool seeds the master as it does with no oracle. Any other value is
//       refused by name.
//       AND ITS BUDGET (without this, 27 minutes against 156 s without the oracle, a level-2 mid at 161,182 price
//       calls): the integer arm raises a mid's adaptive call budget to 64, because campaigns that closed at
//       the seeds say nothing about one that does not. A campaign that starts as one without the oracle does has no seeds to close at,
//       so at a node whose LAST seed found no point the next campaign takes the adaptive budget's own rule (clamp(2 x median, 16,
//       512)), as a campaign without the oracle does; a seed that finds a point puts the node back under the integer arm's.
//       Record: PF_MIP_NO_POINT event=warm_fallback (the node, per such campaign); status=mip_no_point_warm on the
//       seed's line; rule=adaptive_fixed on the budget's record.
//
//   A REFUSED CLOSE IS UNPROVEN (a rule; record PF_REFUSED_GAP_UNPROVEN) The node-close rule closes a node whose
//       point the check refused "with its bound recorded, not proved empty". A root that ends so with NO incumbent
//       says `unknown` (and its bound, by the rule above). A root that ends so WITH an incumbent exits ALPS as Optimal, and its
//       envelope would say optimal/proven with a bestBound below the objective: `a3_int_corruptseed` would publish 117645.99999999988
//       `proven` over a bound of 117644.99999999981 (the objective is the optimum; the word is not earned). Under this
//       rule a root whose search refused a point and whose valid bound stays below its incumbent by more than
//       pf_ContractStopTol() x max(1, |incumbent|) publishes feasible / unproven with that bound, as an unguarded decision
//       already does. A mid needs nothing: an honest mid files `proven` only within 1e-5 of its own bound.
//       Record: PF_REFUSED_GAP_UNPROVEN event=proof_withheld (the root); the envelope's diagnostic.
//---------------------------------------------------------------------------

#ifndef PF_MIP_NO_POINT_H
#define PF_MIP_NO_POINT_H

#include "pf_Oracle.h"   // the keys and the rules this header's readers stand on
#include <cstdlib>
#include <sstream>
#include <string>

#include "pf_ConfirmRoute.h"   // pf_ConfirmRouteDetail::flag
#include "pf_WindowBound.h"   // the window's bound: its choice, the shipped-model condition and its cold LP solve

/** The key pf.oracle.mip_no_point (pf_Oracle.h), default warm. */
inline const char* pf_MipNoPointRaw() { return pf_OracleMipNoPointName().c_str(); }
inline bool pf_MipNoPointWarm() { return pf_OracleMipNoPointWarm(); }
inline bool pf_MipNoPointKnown() { return true; }   // the key's own parser refuses any other word

/** True iff this header's settings line is written (the gate line). */
inline bool pf_ModelSettingsWritten()
{
    return pf_ContractMidRefusedTruncates() || pf_ContractUnknownCarriesBound() || pf_ContractCertGapCheck() || pf_ContractCopyRowRule()
        || pf_ContractModelProbe() || pf_ContractModelRevisionFromDocument() || pf_MipNoPointRaw()[0] != '\0'
        || pf_ContractRefusedGapUnproven()
        || std::string(pf_OracleIntegerRaw()) == "mip_nodes";
}

/** The gate line's fields, one per switch. */
inline std::string pf_ModelSettingsText()
{
    std::ostringstream g;
    g << "mid_refused_truncates=" << (pf_ContractMidRefusedTruncates() ? 1 : 0)
      << " unknown_carries_bound=" << (pf_ContractUnknownCarriesBound() ? 1 : 0)
      << " cert_gap_check=" << (pf_ContractCertGapCheck() ? 1 : 0)
      << " copy_row_rule=" << (pf_ContractCopyRowRule() ? 1 : 0) << " copy_row_tol=" << pf_ContractCopyRowTol()
      << " copies_declared_relaxations=" << (pf_ContractCopiesDeclared() ? 1 : 0)
      << " oracle_integer=" << (pf_OracleIntegerRaw()[0] ? pf_OracleIntegerRaw() : "-")
      << " model_probe=" << (pf_ContractModelProbe() ? 1 : 0) << " model_probe_tol=" << pf_ContractModelProbeTol()
      << " model_revision=" << (pf_ContractModelRevisionFromDocument() ? "2" : (pf_ContractModelRevision() ? "1" : "-"))
      << " mip_no_point=" << (pf_MipNoPointRaw()[0] ? pf_MipNoPointRaw() : "-")
      << " refused_gap_unproven=" << (pf_ContractRefusedGapUnproven() ? 1 : 0);
    return g.str();
}

#endif  // PF_MIP_NO_POINT_H
