//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
#ifndef PF_EXACT_FALLBACK_H
#define PF_EXACT_FALLBACK_H
//===========================================================================//
// pf_ExactFallback.h -- the exact engine's fallback, the prices at u* asked together, the probe's comparisons run together,
// the gathered integer marks, the proof's own word and the exact root confined to node 0: rules and keys of pf_Config.h (its
// retired-names table names the switch each rule once had), and one test hook.
//
//   the prices at u* asked together   (a rule, THE PRICES AT u* ASKED TOGETHER; asked one at a time under an inexact engine, the sixteen
//       exact prices at u* take 25.0 s of a 26.7 s tail and 56.7 s of a 58.4 s one at 4,096 devices.)
//       In oracleSeed()'s plans at u* the exact price requests go to every child at once -- each built by the round's
//       own builder from rc*, armed and published in block order, as a pricing round publishes -- and the replies are
//       collected as they arrive (pf_DecompApp::oraclePricesAtUstarTogether()). Nothing else about the step changes:
//       the same requests, the same replies read in block order, L(u*) the same sum in the same order, the same columns
//       seeded in the same order.
//       Record: PF_USTAR_PRICES event=step where=plan children=<n> published=<n> got=<n> wall_ms= publish_ms= slowest_ms=
//       slowest_child= slowest_block= sum_ms= per_child=<child:ms,...> (each child's own time: its publish to its reply).
//
//   the probe's comparisons run together   (a rule, THE PROBE'S COMPARISONS TOGETHER; one after another the probe is 21 s of
//       every exact submission's tail at 4,096 devices -- the root solves each of the sixteen gathered models itself, one
//       after another, and 71.5 s of the first round at a 64-leaf integer root.) At each site where
//       the probe compares (the dual step's round, the trust record's prices, the probe before the seed, the window's
//       probe) the shipped-side minima of every mid child's model are solved TOGETHER, one thread per model up to the
//       host's cores, before the comparisons read them (pf_DecompApp::probeShippedTogether()). The comparisons, their
//       tolerance and their records are the model probe's, unchanged; the price vector is the one the comparison would have used.
//       Record: PF_MODEL_PROBE event=step where= children= threads= wall_ms= sum_ms= slowest_ms= slowest_block=.
//
//   pf.contract.model_probe_cap_s=<s>   (THE PROBE'S OWN CAP; without it the shipped-side MIP runs under the
//       oracle's cap, pf.oracle.mip_s, and a comparison that hits it is unformed after waiting all of it.) The
//       shipped-side MIP's own time cap. Unset (default): the oracle's cap at this node. A shipped-side MIP that
//       ends on the cap makes its comparison `unformed why=mip_capped` when the cap is reached.
//
//   THE GATHERED INTEGER MARKS (a rule where the probe is on; record PF_GATHER_MARKS; without it the gather ships a model's integer marks only
//       under pf.oracle.integer, so the window's probe sets a shipped LP minimum against a child's exact integer price
//       and can only compare one-sided.) The assembled model carries its columns' integer marks (this node's own and its
//       gathered children's) whatever pf.oracle.integer says; the probe's shipped side is then a MIP wherever
//       the child's is, and the comparison is two-sided. Record: PF_GATHER_MARKS event=model_marks (per assembly).
//
//   THE PROOF'S OWN WORD (a rule; record PF_PROOF_WORD_RULE; without it a campaign closed under the application
//       contract would read `optimal`/`proven` in its results document, and the contract's name is a diagnostic line.)
//       THE WORD'S WRITER IS THE APPLICATION (pf_Submit_Flow.cpp, documentProofStatus(): none | proven | unproven, from the
//       overall envelope's status and its per-node entries, whose own vocabulary -- proved | unproven | not_applicable --
//       is closed at the decoder), so the root needs a carrier: a campaign whose seed is admitted under
//       pf.oracle.point_contract and that publishes `optimal` sets the envelope's additive field `contract` to
//       `app<tol>` (pf_ResultsEnvelope::contract; emitted only when set, so every other envelope serializes to the bytes
//       it had). The application writes proofStatus `proven_under_contract` for an optimal overall envelope that carries
//       it (a per-node `unproven` still withdraws the proof, as before) and the top-level field `contract` beside it;
//       `status` stays `optimal`. The two diagnostic lines stay. Record: PF_PROOF_WORD_RULE event=envelope.
//
//   the exact engine's fallback   (a rule, THE WAY BACK FROM A REFUSED POINT; without it,
//       when PlasticFog's check refuses an inexact engine's point the seeds are withheld and the root prices from the
//       plans at u*; at 4,096 devices that path neither finishes nor stays inside the memory, 27.1 GiB in ten minutes.)
//       In oracleSeed(), right after an inexact engine's solve of the fused LP and before anything is read from it:
//       when the engine did not end optimal with its values (it failed, refused or timed out), or PlasticFog's own check
//       of its point finds a row or a variable bound beyond the contract (pf.oracle.point_contract's tolerance x
//       max(1, |side|)) or, with no contract set, beyond 1e-9 x max(1, |side|), the root solves the SAME fused LP once
//       more with the named exact engine and goes on exactly as that engine's lane does: its primal and its duals, the
//       seeds and their confirmations at the slice tolerance, the round at u*, the integer close. The campaign is then not under
//       the contract (the admission is never reached), and its proof is the exact lane's word. A point that is not
//       refused changes nothing. The exact engine is pf.oracle.engine_exact's (highs or clp).
//       Records: PF_ENGINE_FALLBACK event=fired engine_fallback=<engine> why=point_refused|engine_failed
//       cost_ms=<the wasted solve> (and the refused point's worst residual and counts) | event=not_fired why=point_within_check;
//       the seed line and the envelope's diagnostics carry `engine_fallback=<engine> why=... cost_ms=...` when it fired.
//
//   pf.oracle.root_exact=node0   (THE EXACT ROOT CONFINED TO NODE 0; with `on`, the
//       key's default, the two DIP knobs the exact root files -- MasterGapLimit = 1e-12, TailoffLength =
//       2000000000 -- are filed for the root's algorithm and so hold at every node of its search; a dive below node 0
//       then prices each node to its end, and the 16,4 tree ends at 0.050% under it and at 0.025% without it.) The knobs
//       are filed exactly as under `on` (DecompAuto(), the same guard: a root of a tree that holds an oracle) and are
//       returned to the values they would have held without the filing when processNode() returns for node 0 the first
//       time (pf_AlpsDecompTreeNode::process(), through DIP's own DecompAlgo::getMutableParam(): no vendor file is
//       touched): TailoffLength to what the parameters held before the filing (DIP's default 10), MasterGapLimit to what
//       they held (DIP's default 1e-6; 1e-8 at a core with no integer column, DIP's own rule). Every node after node 0
//       prices as DIP's own rules have it. Records: PF_ROOT_EXACT filed ... exact_scope=node0; PF_ROOT_EXACT
//       event=node0_end returned TailoffLength= MasterGapLimit= (the node's master, its bound, its rounds).
//
//   PF_TEST_BUDGET_STOP_PRIMAL=1   (a test hook, THE PRIMAL STEP AT THE BUDGET STOP: when node 0's own end
//       falls on the root's budget there is a valid bound and no point -- `u_h64mids_2`.) DIP's node-end primal step is
//       DecompAlgoPC::phaseDone() -> solveMasterAsMIP(): the master's columns set integer, solved under DIP's own limits
//       (SolveMasterAsMipTimeLimit, 30 s), its point recomposed and offered to APPisUserFeasible() (PlasticFog's
//       candidate door, door=dip). DIP skips it when the node stopped on time (DecompStopTime), which is how a budget's
//       held rounds end a node that the price-call limit did not (the held rounds' second lever). Under the hook, at a ROOT,
//       when processNode() returns for node 0 with a budget hit and no incumbent in hand, PlasticFog calls that same
//       step once, through DecompAlgo's public virtual, on the master as the budget left it; a point it accepts is the
//       node's incumbent exactly as DIP's own would be (the same door, the same checks, the same confirmations), and
//       the node is then closed and published as before. Nothing is called at a mid, at a later node, or where the
//       node already holds a point. Record: PF_TEST_BUDGET_STOP_PRIMAL event=step node=0 stop_criteria= ms= found= value=.
//       THE VALUE `node0` (a node 0 priced to its end can close with no incumbent, where a node 0
//       ended by tail-off has one): the same single call when processNode() returns for node 0 with no incumbent in
//       hand whether or not a budget stopped it (trigger=node0_end_no_incumbent). It asks one question of DIP's own step.
//===========================================================================//
#include "pf_Oracle.h"   // the keys and the rules this header's readers stand on
#include <cstdlib>
#include <sstream>
#include <string>

#include "pf_Contract.h"   // A3a, A3b and A3c (the probe's comparisons together, its cap, the integer marks) are a rule, a key and a rule

namespace pf_ExactFallbackDetail
{
inline bool flag(const char* name)
{
    const char* const raw = std::getenv(name);
    return (raw != nullptr) && (std::string(raw) == "1");
}
inline std::string raw(const char* name)
{
    const char* const r = std::getenv(name);
    return (r == nullptr) ? std::string() : std::string(r);
}
}  // namespace pf_ExactFallbackDetail

/** THE PRICES AT u* ASKED TOGETHER: a rule (pf_Oracle.h). */
inline bool pf_UstarParallel() { return pf_OracleUstarTogether(); }

/** A campaign closed under the application contract says so in its envelope's own field, by rule (pf_Oracle.h). */
inline bool pf_ContractProofWord() { return pf_OracleContractProofWord(); }
/** The third value of the results document's proofStatus. */
inline const char* pf_ContractProofStatusWord() { return "proven_under_contract"; }

/** THE WAY BACK's engine for a fused LP of \p rows rows: the exact engine (pf.oracle.engine_exact; by rows under auto). */
inline std::string pf_EngineRefusedFallback(long rows) { return pf_OracleExactEngineIsHighs(rows) ? std::string("highs") : std::string("clp"); }
inline bool pf_EngineRefusedFallbackSet() { return pf_OracleFallback(); }   // the way back is always there, by rule

/** pf.oracle.root_exact=node0: the root's two exact-pricing knobs hold while node 0 is processed and are returned at its end. */
inline bool pf_RootExactNode0() { return pf_OracleRootExactNode0(); }
/** What the two knobs held before A3's filing (DecompAuto()), and whether node 0's end has returned them (per campaign). */
struct pf_RootExactNode0State
{
    bool filed = false;
    bool returned = false;
    int tailoffLength = 10;
    double masterGapLimit = 1.0e-6;
    unsigned long returns = 0UL;
};
inline pf_RootExactNode0State& pf_RootExactNode0StateRef()
{
    static pf_RootExactNode0State state;
    return state;
}

/** PF_TEST_BUDGET_STOP_PRIMAL=1 (A6): DIP's node-end primal step runs once when the root's budget stops node 0 without a point.
 *  =node0 (ADDED): the same step also when node 0 ends by itself with no point in hand (no budget stop needed). */
inline bool pf_BudgetStopPrimal()
{
    static const bool on = (pf_ExactFallbackDetail::raw("PF_TEST_BUDGET_STOP_PRIMAL") == "1" || pf_ExactFallbackDetail::raw("PF_TEST_BUDGET_STOP_PRIMAL") == "node0");
    return on;
}
inline bool pf_BudgetStopPrimalNode0()
{
    static const bool on = (pf_ExactFallbackDetail::raw("PF_TEST_BUDGET_STOP_PRIMAL") == "node0");
    return on;
}
/** Whether this process's campaign is a ROOT's (set by DecompAuto() at every campaign), and how often A6's step ran in it. */
struct pf_BudgetStopPrimalState
{
    bool root = false;
    unsigned long steps = 0UL;
};
inline pf_BudgetStopPrimalState& pf_BudgetStopPrimalStateRef()
{
    static pf_BudgetStopPrimalState state;
    return state;
}

inline bool pf_ExactSettingsWritten()
{
    return pf_UstarParallel() || pf_ContractModelProbeParallel() || pf_ContractModelProbeCapSet() || pf_ContractGatherMarks()
        || pf_ContractProofWord() || pf_EngineRefusedFallbackSet() || pf_RootExactNode0() || pf_BudgetStopPrimal();
}

/** The gate line's fields, one per switch. */
inline std::string pf_ExactSettingsText()
{
    std::ostringstream g;
    g << "ustar_parallel=" << (pf_UstarParallel() ? 1 : 0)
      << " model_probe_parallel=" << (pf_ContractModelProbeParallel() ? 1 : 0)
      << " model_probe_cap_s=" << pf_ContractModelProbeCapSeconds()
      << " gather_marks=" << (pf_ContractGatherMarks() ? 1 : 0)
      << " contract_proof_word=" << (pf_ContractProofWord() ? 1 : 0)
      << " engine_refused_fallback=" << pf_Config::instance().get("pf.oracle.engine_exact")
      << " exact_scope=" << (pf_RootExactNode0() ? "node0" : (pf_OracleRootExact() ? "all_nodes" : "-"))
      << " budget_stop_primal=" << (pf_BudgetStopPrimalNode0() ? "node0" : (pf_BudgetStopPrimal() ? "1" : "0"));
    return g.str();
}

#endif  // PF_EXACT_FALLBACK_H
