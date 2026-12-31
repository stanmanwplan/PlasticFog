//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_DecompAppRules_Tests.cpp -- RULES OF THE DECOMPOSITION APPLICATION, each held on the application's own function.
//
// Compiled with the pf_RmpService sources (as pf_DecompAppGetters_Tests is) and with access control off for this one
// file, so that a case can give the application a small model and read what a rule left behind. No DDS entity is
// created and no campaign runs.
//
//   pf_DecompAppRules_Tests ledger_single    a part matches ONE ledger entry only when every coordinate is within the band
//   pf_DecompAppRules_Tests contract_state   (run with pf.oracle.point_contract named) a campaign's seed begins with the
//                                            application contract not admitted, whatever an earlier campaign left
//   pf_DecompAppRules_Tests relay_part       a part relayed one level down keeps every non-zero entry it is given
//   pf_DecompAppRules_Tests absent_rule      a value the status guards read as present is present in the answer
//   pf_DecompAppRules_Tests dual_zero        a master-only reduced cost in the repair band is repaired, not read as 0
//   pf_DecompAppRules_Tests probe_refutation the window probe's dual preparation leaves the campaign's refuting bound standing
//   pf_DecompAppRules_Tests candidate_memo   a remembered verdict does not answer after what the check reads has moved
//   pf_DecompAppRules_Tests candidate_key    a remembered verdict does not answer for another point whose key hashes alike
//   pf_DecompAppRules_Tests rerun_contract   a solve reset for a rerun forgets that a price below is answered under contract
//   pf_DecompAppRules_Tests rerun_clean      a solve reset for a rerun clears what ended or qualified the campaign before
//   pf_DecompAppRules_Tests rerun_round_zero a solve reset for a rerun clears the round-zero step's point, filed point, way
//                                            and gate counts: only the rerun's own seed opens the step
//   pf_DecompAppRules_Tests candidate_refusal a remembered refusal does not answer: the point is asked again; an acceptance does
//   pf_DecompAppRules_Tests stale_block      a block whose child holds another model loses its column hashes and its copy-row
//                                            and model-probe verdicts; every other block keeps its own
//   pf_DecompAppRules_Tests copy_rows_declared (run with pf.contract.copies_are_relaxations=1) a mid child's copy rows
//                                            armed by the declaration do not open the round-zero step on the incumbent
//   pf_DecompAppRules_Tests copy_rows_mismatch a mid child's copy rows armed after a model-probe mismatch do not open it;
//                                            armed by the test of implication they do
//   pf_DecompAppRules_Tests copy_rows_not_implied a copy row its child's gathered model does not imply, or an entry not
//                                            yet made, does not open it
//   pf_DecompAppRules_Tests copy_rows_every_child of two mid children, the first with its copy rows implied and a later
//                                            one with a row not armed: the step does not open
//   pf_DecompAppRules_Tests round_zero_keep  the gate at an admitted seed at a linear node: each of its own clauses
//                                            shuts it alone, and its counts are this solve's

#include "pf_DecompApp.h"
#include "pf_SubtreeModel.h"
#include "pf_Contract.h"
#include "pf_Results_Types.h"
#include "pf_VarValue.h"
#include "pf_Vocabulary.h"

#include <algorithm>
#include <deque>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <sys/stat.h>
#include <unistd.h>

void pfApplyAbsentRule(pf_ResultsEnvelope& envelope, const std::string& ownNodePath);

namespace
{

int g_Checks = 0;
int g_Failures = 0;

void check(bool condition, const std::string& what)
{
    g_Checks++;
    if (!condition)
    {
        g_Failures++;
        std::cout << "FAIL  " << what << "\n";
    }
    else
    {
        std::cout << "ok    " << what << "\n";
    }
}

void caseLedgerSingle()
{
    UtilParameters utilParam;
    pf_DecompApp app(utilParam);
    // this mid's own model: two columns in [0, 1] and one row of its own, x2 = 0
    DecompConstraintSet* const core = new DecompConstraintSet();
    core->M = new CoinPackedMatrix(false, 0.0, 0.0);
    core->M->setDimensions(0, 2);
    {
        CoinPackedVector row;
        row.insert(1, 1.0);
        core->M->appendRow(row);
    }
    core->rowLB.push_back(0.0);
    core->rowUB.push_back(0.0);
    core->colLB.assign(2U, 0.0);
    core->colUB.assign(2U, 1.0);
    app.m_modelCore.setModel(core);
    app.m_fn_2_col["x1"] = 0;
    app.m_fn_2_col["x2"] = 1;
    const double t = 1.0e-9;
    // what this mid replied with: q = (1.25 t, 0), a point its row accepts
    std::deque<pf_LedgerEntry> ledger(1U);
    ledger[0].reply.push_back(std::make_pair(0, 1.25 * t));
    ledger[0].full = ledger[0].reply;
    // what its parent asks about: p = (0.75 t, 1) -- within the band of q on x1, a whole unit from it on x2
    std::vector<std::pair<std::string, double> > part;
    part.push_back(std::make_pair(std::string("x1"), 0.75 * t));
    part.push_back(std::make_pair(std::string("x2"), 1.0));
    std::string how;
    const pf_ConfirmVerdict verdict =
        app.candidateConfirmCheck(part, t, ledger, true, how, std::vector<int>(), 1, false);
    std::cout << "      confirmed=" << (verdict.confirmed ? 1 : 0) << " how=" << how << " why=" << verdict.why << "\n";
    check(how != "single", "an entry a whole unit away on one coordinate is not taken for the part");
    check(!verdict.confirmed, "a part this mid's own row excludes is not confirmed");
}

void caseContractState()
{
    check(pf_EnginePointAccept() > 0.0, "the case runs with a point contract named");
    UtilParameters utilParam;
    pf_DecompApp app(utilParam);
    pf_AppContractState().active = true;                    // as an earlier campaign of this process left it
    pf_AppContractState().tol = pf_EnginePointAccept();
    DecompVarList seeds;
    (void)app.oracleSeed(seeds);                            // this campaign's seed ends before any point is judged
    std::cout << "      active=" << (pf_AppContractState().active ? 1 : 0) << " candidate_scale=" << pf_ContractCandidateRowTolScale() << "\n";
    check(!pf_AppContractState().active, "a seed that admitted no point leaves the contract not admitted");
    check(pf_ContractCandidateRowTolScale() == pf_ContractRowTol(), "and the candidate's scale is the strict one");
}

void caseRelayPart()
{
    UtilParameters utilParam;
    pf_DecompApp app(utilParam);
    pfDecomp_ns::IdxAndFn c0, c1;
    c0.idx = 0; c0.fn = "x1";
    c1.idx = 1; c1.fn = "x2";
    app.m_RedCostX_idx[0].push_back(c0);
    app.m_RedCostX_idx[0].push_back(c1);
    app.m_fn_2_col["x1"] = 0;
    app.m_fn_2_col["x2"] = 1;
    std::vector<std::pair<std::string, double> > point;
    point.push_back(std::make_pair(std::string("x1"), 5.0e-9));
    point.push_back(std::make_pair(std::string("x2"), 2.0));
    std::vector<double> x(2U, 0.0);
    x[0] = 5.0e-9;
    x[1] = 2.0;
    const pfVar_ns::subprobSolutionVars part = app.relayedPartOf(0, point, x);
    bool small = false, large = false;
    for (std::size_t i = 0U; i < part.varValues.size(); i++)
    {
        if (part.varValues[i].fullName == "x1" && pf_VarValueToDouble(part.varValues[i]) == 5.0e-9) small = true;
        if (part.varValues[i].fullName == "x2" && pf_VarValueToDouble(part.varValues[i]) == 2.0) large = true;
    }
    std::cout << "      entries=" << part.varValues.size() << "\n";
    check(large, "the part carries the block's entry of ordinary size");
    check(small, "the part carries the block's entry of 5e-9 as it was given");
}

void caseAbsentRule()
{
    pf_ResultsEnvelope envelope;
    envelope.status = pf_SolveStatus::Optimal;
    envelope.incumbentAccepted = true;
    envelope.primalValues.push_back(pf_ResultsVariable());
    envelope.objectiveValue = 5.0e24;   // below the 1e30 the status guards read as "a value is in hand"
    envelope.bestBound = 5.0e24;
    envelope.gap = 0.0;
    pfApplyAbsentRule(envelope, "root");
    std::cout << "      objective=" << envelope.objectiveValue << " bound=" << envelope.bestBound << "\n";
    check(envelope.objectiveValue == 5.0e24, "an objective the guards read as present is published");
    check(envelope.bestBound == 5.0e24, "a bound the guards read as present is published");
    pf_ResultsEnvelope none;
    none.status = pf_SolveStatus::Optimal;
    none.incumbentAccepted = true;
    none.primalValues.push_back(pf_ResultsVariable());
    none.objectiveValue = 1.0e30;
    none.bestBound = -1.0e30;
    pfApplyAbsentRule(none, "root");
    check(none.objectiveValue == 0.0 && none.bestBound == 0.0, "a value at the solvers' infinity is absent");
}


void caseDualZero()
{
    UtilParameters utilParam;
    pf_DecompApp app(utilParam);
    // one core row, x0 + x1 = 1; x0 is the master's own FREE column with cost 1, x1 in [0, 10] with cost 0
    DecompConstraintSet* const core = new DecompConstraintSet();
    core->M = new CoinPackedMatrix(false, 0.0, 0.0);
    core->M->setDimensions(0, 2);
    {
        CoinPackedVector row;
        row.insert(0, 1.0);
        row.insert(1, 1.0);
        core->M->appendRow(row);
    }
    core->rowLB.push_back(1.0);
    core->rowUB.push_back(1.0);
    core->colLB.push_back(-1.0e30);
    core->colLB.push_back(0.0);
    core->colUB.push_back(1.0e30);
    core->colUB.push_back(10.0);
    core->nBaseRows = 1;
    app.m_modelCore.setModel(core);
    double* const objective = new double[2];
    objective[0] = 1.0;
    objective[1] = 0.0;
    app.m_objective = objective;
    // an exact engine's duals: the row's dual is 1 less 5e-10, so the free column's reduced cost is 5e-10 -- in the
    // repair band (every nonzero reduced cost up to pf.oracle.dual_zero, 1e-7 by default, times max(1, max|c|) = 1),
    // and pointing at the column's infinite lower side
    OsiClpSolverInterface si;
    si.messageHandler()->setLogLevel(0);
    const double clb[2] = {-si.getInfinity(), 0.0}, cub[2] = {si.getInfinity(), 10.0}, obj[2] = {1.0, 0.0};
    const double rlb[1] = {1.0}, rub[1] = {1.0};
    si.loadProblem(*core->M, clb, cub, obj, rlb, rub);
    const double y[1] = {1.0 - 5.0e-10};
    si.setRowPrice(y);
    const double x[2] = {1.0, 0.0};
    app.dualStepPrepare(&si, core, 2, x, nullptr);
    const double d = (app.m_DualU.empty()) ? 1.0 : (app.m_objective[0] - app.m_DualU[0]);
    std::cout.precision(17);
    std::cout << "      armed=" << (app.m_DualArmed ? 1 : 0) << " dual=" << (app.m_DualU.empty() ? 0.0 : app.m_DualU[0])
              << " free_column_reduced_cost=" << d << "\n";
    check(app.m_DualArmed, "the step is armed");
    check(std::fabs(d) <= 4.0e-16, "the free column's reduced cost of 5e-10 was repaired, not read as zero");
}


void caseProbeRefutation()
{
    UtilParameters utilParam;
    pf_DecompApp app(utilParam);
    // a bound formed from the children's exact prices stands above the incumbent: the campaign's refutation
    app.m_RefuteHave = true;
    app.m_RefuteBound = 101.0;
    app.m_RefuteSource = "dual_step";
    app.m_NodeValidNode = 0LL;
    app.m_NodeValidBest = 101.0;
    // the window's probe prepares its own duals (here it has no model and forms none)
    const bool armed = app.windowProbePrepareDuals(nullptr, nullptr, 0, nullptr);
    double bound = 0.0;
    std::string source;
    const bool have = app.refuteBound(bound, source);
    std::cout << "      probe_duals_formed=" << (armed ? 1 : 0) << " refutation_kept=" << (have ? 1 : 0) << " bound=" << bound << "\n";
    check(have && bound == 101.0 && source == "dual_step", "the campaign's refuting bound survives the window probe's dual preparation");
    check(app.m_NodeValidNode == 0LL && app.m_NodeValidBest == 101.0, "and so does the node's valid bound");
}


void caseCandidateMemo()
{
    UtilParameters utilParam;
    pf_DecompApp app(utilParam);
    // two columns in [0, 1], one core row x0 + x1 <= 2
    DecompConstraintSet* const core = new DecompConstraintSet();
    core->M = new CoinPackedMatrix(false, 0.0, 0.0);
    core->M->setDimensions(0, 2);
    {
        CoinPackedVector row;
        row.insert(0, 1.0);
        row.insert(1, 1.0);
        core->M->appendRow(row);
    }
    core->rowLB.push_back(-1.0e30);
    core->rowUB.push_back(2.0);
    core->colLB.assign(2U, 0.0);
    core->colUB.assign(2U, 1.0);
    app.m_modelCore.setModel(core);
    double* const objective = new double[2];
    objective[0] = 1.0;
    objective[1] = 1.0;
    app.m_objective = objective;
    const double x[2] = {1.0, 1.0};
    const bool first = app.checkCandidate(x, 2, "node").ok;
    // what the check reads moves under the remembered verdict -- as an armed copy row or a model gathered again moves it --
    // and the application is told so
    core->colUB[0] = 0.5;
    app.candidateBasisMoved();
    const bool second = app.checkCandidate(x, 2, "node").ok;
    std::cout << "      first=" << (first ? 1 : 0) << " second=" << (second ? 1 : 0) << "\n";
    check(first, "the point passes the check as the model stood");
    check(!second, "after what the check reads has moved, the remembered verdict does not answer for the point");
}

// THE MEMO ANSWERS WITH ACCEPTANCES ONLY. Two columns in [0, 1] (column 0's bound first 0.5), one core row x0 + x1 <= 2.
// The point (1, 1) is refused (x0 beyond 0.5); what the check reads then moves without the memo being told -- as a
// reply still arriving moves the evidence -- and the point is asked again and accepted. That acceptance answers from the
// memo while what it is reached under stands; a point that stays infeasible, (1, 1.5), is refused every time.
void caseCandidateRefusal()
{
    UtilParameters utilParam;
    pf_DecompApp app(utilParam);
    DecompConstraintSet* const core = new DecompConstraintSet();
    core->M = new CoinPackedMatrix(false, 0.0, 0.0);
    core->M->setDimensions(0, 2);
    {
        CoinPackedVector row;
        row.insert(0, 1.0);
        row.insert(1, 1.0);
        core->M->appendRow(row);
    }
    core->rowLB.push_back(-1.0e30);
    core->rowUB.push_back(2.0);
    core->colLB.assign(2U, 0.0);
    core->colUB.assign(2U, 1.0);
    core->colUB[0] = 0.5;
    app.m_modelCore.setModel(core);
    double* const objective = new double[2];
    objective[0] = 1.0;
    objective[1] = 1.0;
    app.m_objective = objective;
    const double x[2] = {1.0, 1.0};
    const bool first = app.checkCandidate(x, 2, "node").ok;
    core->colUB[0] = 1.0;   // the evidence moves; the memo is not told
    const bool second = app.checkCandidate(x, 2, "node").ok;
    core->colUB[0] = 0.5;   // and moves back, untold
    const bool third = app.checkCandidate(x, 2, "node").ok;
    const double y[2] = {1.0, 1.5};
    const bool stuckFirst = app.checkCandidate(y, 2, "node").ok;
    const bool stuckSecond = app.checkCandidate(y, 2, "node").ok;
    std::cout << "      first=" << first << " second=" << second << " third=" << third << " stuck=" << stuckFirst << stuckSecond << "\n";
    check(!first, "the point is refused as the evidence stood");
    check(second, "the refusal does not answer from the memo: the point is asked again and accepted");
    check(third, "an acceptance answers from the memo while what it was reached under stands");
    check(!stuckFirst && !stuckSecond, "a point that stays infeasible is refused every time");
}

// One reply for block 0, armed and routed through the application's own table, answered with \p word.
void routeProofWord(pf_DecompApp& app, unsigned long iteration, const std::string& word)
{
    pf_ExpectedReply expected;
    expected.rmpId = 1ULL;
    expected.rmpServiceId = 1038ULL;
    expected.subprobId = 2ULL;
    expected.subprobServiceId = 10048ULL;
    expected.iterCount = iteration;
    expected.armed = true;
    app.m_ReplyTable->arm(0, expected);
    pfVar_ns::subprobSolutionVars solution;
    int block = -1;
    pf_ExpectedReply got;
    bool echoMismatch = false;
    app.m_ReplyTable->routeReply(1ULL, 1038ULL, 2ULL, 10048ULL, iteration, 0ULL, solution, block, got, echoMismatch, word);
}

// A root's start at a completed campaign reruns on the same application: what the campaign before left -- a price below
// under contract, a window that ended it, a search bound withheld, a lost child, closing claims that were not proofs,
// terminal claims left inexact -- is cleared by the reset, so the rerun's first round, its nodes and its word are its own.
void caseRerunClean()
{
    UtilParameters utilParam;
    pf_DecompApp app(utilParam);
    app.m_PriceBelowUnderContract = true;
    app.m_Guard.budgetHit = true;
    app.m_Guard.budgetKind = "window";
    app.m_Guard.budgetHitRound = 12;
    app.m_Guard.searchBoundWithheld = true;
    app.m_Guard.lostEnd = true;
    app.m_Guard.lostCause = "child_lost";
    app.m_Guard.lostRound = 7;
    app.m_UnprovenClosingClaims = 1UL;
    app.m_BestEffortClosingClaims = 1UL;
    app.m_InexactTerminalClaims = 1UL;
    app.resetSolveOutcome();   // the rerun's start
    check(!app.priceBelowUnderContract(), "a price below under contract is the campaign before's");
    check(!app.guardState().budgetHit && app.guardState().budgetKind.empty() && app.guardState().budgetHitRound == -1,
          "the budget flag, its kind and its round are cleared");
    check(!app.guardState().searchBoundWithheld, "the search's withheld bound is cleared");
    check(!app.guardState().lostEnd && app.guardState().lostCause.empty() && app.guardState().lostRound == -1,
          "a lost child's end is cleared");
    check(app.closingClaimsProven(), "the closing claims' census starts at nothing");
    check(app.inexactTerminalClaims() == 0UL, "the inexact terminal claims start at nothing");
}

// The same rerun and the round-zero step on the incumbent (pf_ContractRoundZeroLinear): the point the step kept, the point
// it filed, the way it closed and the counts its gate read are the campaign before's, so only the rerun's own seed opens
// the step, and a seed that admits nothing opens nothing. The gate is reached only where the seed admitted the engine's
// point at a linear node (the seed's call site reads that first).
void caseRerunRoundZero()
{
    UtilParameters utilParam;
    pf_DecompApp app(utilParam);
    pf_OracleCampaignStats& st = app.m_OracleStats;
    // one seed over two blocks: both slices validated, sent and confirmed, and round zero armed by its plans at u*
    const auto seedWhole = [&app, &st]() -> void
    {
        st.slicesValidated += 2UL;
        st.confirmSent += 2UL;
        st.confirmConfirmed += 2UL;
        st.integer.plansAsked += 2UL;
        st.integer.keptFormed = true;
        app.m_IntegerRoundZeroArmed = true;
    };
    // each campaign's seed offers its own point; the step keeps it where the gate opens
    const auto keeps = [&app](const double* x) -> bool
    {
        const std::vector<double>& kept = app.roundZeroAdmittedPoint();
        return app.roundZeroLinear() && kept.size() == 2U && kept[0] == x[0] && kept[1] == x[1];
    };
    const double first[2] = {1.0, 0.5};
    const double second[2] = {2.0, 0.25};
    const double third[2] = {3.0, 0.125};
    const double fourth[2] = {4.0, 0.0625};
    // the first campaign: its seed opens the step, and the campaign is stopped before round zero
    app.resetSolveOutcome();
    seedWhole();
    app.roundZeroKeep(2UL, first, 2);
    check(keeps(first), "the first campaign's seed, admitted whole, opens the step and keeps its point");
    // the rerun: its seed admits nothing, so the gate is not reached
    app.resetSolveOutcome();
    check(!app.roundZeroLinear() && app.roundZeroAdmittedPoint().empty(),
          "a rerun whose seed admits nothing keeps no point of the campaign before: the step does not run");
    // a campaign the step closed on the exact point it filed
    app.m_RoundZeroFiledWay = "exact_point";
    app.m_RoundZeroFiledValue = 1.5;
    app.m_RoundZeroWay = "exact_point";
    app.m_ClosedAtSeedsUnderContract = true;
    app.resetSolveOutcome();
    check(app.roundZeroWay().empty(), "the rerun names no way: a close on the master's value publishes no word of the step");
    check(app.m_RoundZeroFiledWay.empty() && app.m_RoundZeroFiledValue == 0.0, "nor holds the point the step filed");
    // a rerun whose seed is admitted whole: the running counts stand above the blocks, the gate reads this seed's own
    seedWhole();
    app.roundZeroKeep(2UL, second, 2);
    check(keeps(second), "a rerun whose seed is admitted whole opens the step on its own counts and keeps its own point");
    // a rerun whose seed asked no plans at u*: round zero armed by an earlier campaign does not open the step
    app.resetSolveOutcome();
    st.slicesValidated += 2UL;
    st.confirmSent += 2UL;
    st.confirmConfirmed += 2UL;
    app.m_IntegerRoundZeroArmed = true;
    app.roundZeroKeep(2UL, third, 2);
    check(!app.roundZeroLinear(), "round zero armed by a campaign before does not open the rerun's step");
    // a rerun whose seed refused a slice: the gate is shut, and the rerun after it, which refused none, opens it
    app.resetSolveOutcome();
    seedWhole();
    st.buildRefused += 1UL;
    app.roundZeroKeep(2UL, third, 2);
    check(!app.roundZeroLinear(), "a seed that refused a slice does not open the step");
    app.resetSolveOutcome();
    seedWhole();
    app.roundZeroKeep(2UL, fourth, 2);
    check(keeps(fourth), "the next rerun, which refused none, opens it: the refusal is the campaign before's");
}

// The gate at a seed that admitted the engine's point at a linear node (roundZeroKeep), each of its own clauses alone: the
// root, round zero armed by this seed's own plans at u* (the plans asked in this seed and formed), and the counts of this
// solve -- from nothing again where the seed re-gathered in this solve, from the solve's start where it re-gathered in
// a campaign before.
void caseRoundZeroKeep()
{
    UtilParameters utilParam;
    pf_DecompApp app(utilParam);
    pf_OracleCampaignStats& st = app.m_OracleStats;
    const double x[2] = {1.0, 0.5};
    const auto seedWhole = [&app, &st]() -> void
    {
        st.slicesValidated += 2UL;
        st.confirmSent += 2UL;
        st.confirmConfirmed += 2UL;
        st.integer.plansAsked += 2UL;
        st.integer.keptFormed = true;
        app.m_IntegerRoundZeroArmed = true;
    };
    const auto opened = [&app, &x]() -> bool
    {
        std::vector<double>().swap(app.m_RoundZeroAdmitted);
        app.roundZeroKeep(2UL, x, 2);
        return app.roundZeroLinear();
    };
    app.resetSolveOutcome();
    seedWhole();
    check(opened(), "a seed admitted whole over two blocks opens the step");
    app.m_OracleIsMid = true;
    check(!opened(), "at a mid: shut");
    app.m_OracleIsMid = false;
    app.m_IntegerRoundZeroArmed = false;
    check(!opened(), "round zero not armed: shut");
    app.m_IntegerRoundZeroArmed = true;
    st.integer.keptFormed = false;
    check(!opened(), "this seed's plans at u* asked and not formed: shut");
    st.integer.keptFormed = true;
    check(opened(), "the same seed with its plans formed: open");
    // the seed re-gathers in this solve: the statistics start again from nothing, and the gate reads them whole
    app.resetSolveOutcome();
    seedWhole();
    app.m_RevisionRetried = true;
    st = pf_OracleCampaignStats();
    app.m_IntegerRoundZeroArmed = false;
    seedWhole();
    check(opened(), "a seed that re-gathered in this solve is read from nothing: open");
    // a rerun after a campaign that re-gathered: no re-gather is possible again, the counts start at the rerun's start
    app.resetSolveOutcome();
    seedWhole();
    check(opened(), "a rerun after a campaign that re-gathered reads its own counts: open");
}

void caseRerunContract()
{
    UtilParameters utilParam;
    pf_DecompApp app(utilParam);
    std::string word;
    // the first campaign: block 0's price is answered under the shipped-model contract
    routeProofWord(app, 1UL, PF_WORD_PROOF_UNDER_CONTRACT);
    check(app.childProofWord(0, word) && word == PF_WORD_PROOF_PROVEN, "the first campaign reads the price as proven");
    check(pf_EnvelopeContractWord("", true, true, app.priceBelowUnderContract()) == PF_WORD_CONTRACT_SHIPPED_MODELS,
          "the first campaign's envelope names the shipped-model contract");
    // the rerun of the same application: the solve's outcome is reset, and its price below is proven outright
    app.resetSolveOutcome();
    check(!app.priceBelowUnderContract(), "the reset for the rerun forgets the earlier campaign's price under contract");
    routeProofWord(app, 2UL, PF_WORD_PROOF_PROVEN);
    check(app.childProofWord(0, word) && word == PF_WORD_PROOF_PROVEN, "the rerun reads its own price as proven");
    check(pf_EnvelopeContractWord("", true, true, app.priceBelowUnderContract()).empty(),
          "the rerun's envelope names no contract");
    check(pf_MidUpwardProofWord(PF_WORD_PROOF_PROVEN, true, true, app.priceBelowUnderContract()) == PF_WORD_PROOF_PROVEN,
          "the rerun's upward word is proven");
    // a price of the rerun itself answered under contract still qualifies the rerun
    routeProofWord(app, 3UL, std::string(PF_WORD_PROOF_UNDER_CONTRACT) + ";lb=4");
    check(app.childProofWord(0, word) && word == std::string(PF_WORD_PROOF_PROVEN) + ";lb=4",
          "a price under contract in the rerun is read as proven, its bound kept beside the word");
    check(pf_EnvelopeContractWord("", true, true, app.priceBelowUnderContract()) == PF_WORD_CONTRACT_SHIPPED_MODELS,
          "and the rerun's envelope names the contract it now stands under");
}

// The block a hashed point is built for, where the point names it.
template <class Point>
auto tagBlock(Point& point, int block, int) -> decltype(point.block = block, void()) { point.block = block; }
template <class Point>
void tagBlock(Point&, int, long) {}

void caseStaleBlock()
{
    UtilParameters utilParam;
    pf_DecompApp app(utilParam);
    pf_GatheredModels gathered;
    app.setGathered(&gathered);
    // two blocks' columns hashed for a basis rebuilt at the campaign's end, and the verdicts formed on each
    // block's current model: a copy-row arm, the model probe's comparison, a mismatch on block 0
    for (int block = 0; block < 2; ++block)
    {
        pf_PooledPoint point;
        point.key = "point-of-block-" + std::to_string(block);
        tagBlock(point, block, 0);
        app.m_PointOfHash["hash-of-block-" + std::to_string(block)] = point;
        app.m_CopyRowBlocks[block].ready = true;
        gathered.copyRowArm[block].computed = true;
        app.m_ProbeDone.insert(block);
        app.m_ProbeFirstReplies[block] = pf_DecompApp::pf_UstarReply();
    }
    app.m_ProbeMismatchBlocks.insert(0);
    // block 0's child is found to hold another model
    app.dropWarmPointsOfBlock(0);
    check(app.m_PointOfHash.count("hash-of-block-0") == 0U, "the stale block's column hash is gone: no basis is rebuilt from it");
    check(app.m_CopyRowBlocks.count(0) == 0U && gathered.copyRowArm.count(0) == 0U,
          "the stale block's copy-row verdicts are gone: its copy rows are armed afresh");
    check(app.m_ProbeDone.count(0) == 0U && app.m_ProbeMismatchBlocks.count(0) == 0U
              && app.m_ProbeFirstReplies.count(0) == 0U,
          "the stale block's model-probe verdicts are gone: its new model is compared afresh");
    check(app.m_PointOfHash.count("hash-of-block-1") == 1U && app.m_CopyRowBlocks.count(1) == 1U
              && gathered.copyRowArm.count(1) == 1U && app.m_ProbeDone.count(1) == 1U
              && app.m_ProbeFirstReplies.count(1) == 1U,
          "the unchanged block keeps its hash and its verdicts");
}

// The two constraint sets of the copy-row rule's small model: the application reads them by pointer and frees neither,
// so a case holds them here, declared before its application, and they are freed after it.
struct pfCopyRowModels
{
    std::unique_ptr<DecompConstraintSet> core;
    std::unique_ptr<DecompConstraintSet> block;
};

// The copy-row rule's small model: two columns in [0, 1] (col0, col1) and block 0's relaxation, one row col0 + col1 <= 2,
// with the gathered model of block 0's child holding the same row, so that the test of implication arms it.
void giveCopyRowModel(pf_DecompApp& app, pf_GatheredModels& gathered, pfCopyRowModels& owned)
{
    owned.core.reset(new DecompConstraintSet());
    DecompConstraintSet* const core = owned.core.get();
    core->M = new CoinPackedMatrix(false, 0.0, 0.0);
    core->M->setDimensions(0, 2);
    core->colLB.assign(2U, 0.0);
    core->colUB.assign(2U, 1.0);
    app.m_modelCore.setModel(core);
    owned.block.reset(new DecompConstraintSet());
    DecompConstraintSet* const block = owned.block.get();
    block->M = new CoinPackedMatrix(false, 0.0, 0.0);
    block->M->setDimensions(0, 2);
    {
        CoinPackedVector row;
        row.insert(0, 1.0);
        row.insert(1, 1.0);
        block->M->appendRow(row);
    }
    block->rowLB.push_back(-1.0e30);
    block->rowUB.push_back(2.0);
    block->colLB.assign(2U, 0.0);
    block->colUB.assign(2U, 1.0);
    app.setModelRelax(block, "block", 0);
    pf_GatheredModel& model = gathered.byBlock[0];
    model.colNames = {"col0", "col1"};
    model.colLB.assign(2U, 0.0);
    model.colUB.assign(2U, 1.0);
    model.colObj.assign(2U, 0.0);
    model.rowNames = {"sum"};
    model.rowLB = {-1.0e30};
    model.rowUB = {2.0};
    model.rows = {{{0, 1.0}, {1, 1.0}}};
    app.setGathered(&gathered);
}

// pf_ContractRoundZeroLinear's copy-row clause under pf.contract.copies_are_relaxations=1 (the case's environment): the
// copy-row rule arms every row of the mid child's copy by the declaration, where its gathered model would imply them,
// so no row is armed by the test of implication; the clause the gate reads for that child is false, the step does not
// run, and round zero takes today's lines.
void caseCopyRowsDeclared()
{
    check(pf_ContractCopiesDeclared(), "the case runs with the copies declared relaxations");
    UtilParameters utilParam;
    pfCopyRowModels owned;
    pf_DecompApp app(utilParam);
    pf_GatheredModels gathered;
    giveCopyRowModel(app, gathered, owned);
    const pf_DecompApp::pfCopyRowBlock& block = app.copyRowBlock(0);
    std::cout << "      by=" << block.by << " rows=" << block.rows.size() << " armed=" << block.armedCount << "\n";
    check(block.by == "declaration" && block.rows.size() == 1U && block.armedCount == 1UL,
          "every copy row is armed, by the declaration");
    check(!pf_DecompApp::copyRowsImplied(block), "the gate's clause for that child is false: no row armed by implication");
}

// The same clause after a model-probe mismatch at a mid child: the child's rows are armed by the test of implication and
// the clause holds; the probe then finds the shipped model mismatched (the probe's comparison marks the child and drops
// its arming), the copy-row rule arms every row again by the mismatch, and the clause is false.
void caseCopyRowsMismatch()
{
    UtilParameters utilParam;
    pfCopyRowModels owned;
    pf_DecompApp app(utilParam);
    pf_GatheredModels gathered;
    giveCopyRowModel(app, gathered, owned);
    const pf_DecompApp::pfCopyRowBlock& implied = app.copyRowBlock(0);
    std::cout << "      by=" << implied.by << " rows=" << implied.rows.size() << " armed=" << implied.armedCount << "\n";
    check(implied.by == "gathered_model" && implied.armedCount == 1UL, "the gathered model implies the copy row");
    check(pf_DecompApp::copyRowsImplied(implied), "the gate's clause for that child holds");
    app.m_ProbeMismatchBlocks.insert(0);
    app.m_CopyRowBlocks.erase(0);
    const pf_DecompApp::pfCopyRowBlock& mismatched = app.copyRowBlock(0);
    std::cout << "      by=" << mismatched.by << " rows=" << mismatched.rows.size() << " armed=" << mismatched.armedCount << "\n";
    check(mismatched.by == "model_mismatch" && mismatched.armedCount == 1UL, "after the mismatch every copy row is armed, by it");
    check(!pf_DecompApp::copyRowsImplied(mismatched), "the gate's clause for that child is false: no row armed by implication");
}

// The same clause where the test of implication leaves a copy row unarmed (the child's gathered model does not hold one of
// the row's columns): one row of the copy not armed, the clause false; and an entry the rule has not yet made (not
// ready), the clause false.
void caseCopyRowsNotImplied()
{
    UtilParameters utilParam;
    pfCopyRowModels owned;
    pf_DecompApp app(utilParam);
    pf_GatheredModels gathered;
    giveCopyRowModel(app, gathered, owned);
    pf_GatheredModel& model = gathered.byBlock[0];
    model.colNames = {"col0"};
    model.colLB.assign(1U, 0.0);
    model.colUB.assign(1U, 1.0);
    model.colObj.assign(1U, 0.0);
    model.rows = {{{0, 1.0}}};
    const pf_DecompApp::pfCopyRowBlock& block = app.copyRowBlock(0);
    std::cout << "      by=" << block.by << " rows=" << block.rows.size() << " armed=" << block.armedCount << "\n";
    check(block.by == "gathered_model" && block.rows.size() == 1U && block.armedCount == 0UL,
          "the gathered model does not imply the copy row: it is not armed");
    check(!pf_DecompApp::copyRowsImplied(block), "the gate's clause for that child is false");
    pf_DecompApp::pfCopyRowBlock notYet;
    notYet.by = "gathered_model";
    check(!pf_DecompApp::copyRowsImplied(notYet), "an entry the copy-row rule has not made: the clause is false");
}

// A directory of the case's own, holding the service-ID file a solver manager reads when it is made.
bool enterOwnDirectory(const std::string& caseName)
{
    const std::string own = "pf_DecompAppRules_Tests.d";
    (void)::mkdir(own.c_str(), 0755);
    const std::string mine = own + "/" + caseName;
    (void)::mkdir(mine.c_str(), 0755);
    if (::chdir(mine.c_str()) != 0) return false;
    std::ofstream id("pf_Rmp_Service_Id.ini");
    id << "1038\n";
    return static_cast<bool>(id);
}

// pf_ContractRoundZeroLinear's copy-row clause over every mid child of the node (copyRowsAllImplied): two mid children,
// each with its entry in the copy-row rule's table. The first child the loop visits has every copy row armed by the test
// of implication and a later one has one of its two rows unarmed: the clause is false. With that row armed as well, it
// holds.
void caseCopyRowsEveryChild()
{
    if (!enterOwnDirectory("copy_rows_every_child")) { check(false, "the case has a directory of its own"); return; }
    UtilParameters managerParam;
    pf_RmpService_Solver_Manager manager(&managerParam);
    pf_Rmp_Module module;
    UtilParameters utilParam;
    pf_DecompApp app(utilParam);
    app.m_SolverManager_ptr = &manager;
    app.m_RmpToSolve_ptr = &module;
    for (int block = 0; block < 2; ++block)
    {
        const unsigned long long child = 2000ULL + static_cast<unsigned long long>(block);
        manager.m_MidChildren.insert(child);
        module.m_AssociatedBlocksSubprobs[block] = std::make_pair(0ULL, child);
        (void)app.m_RedCostX_idx[block];
    }
    std::vector<int> visited;   // the blocks in the order the clause's loop visits them
    for (const auto& entry : app.m_RedCostX_idx) visited.push_back(entry.first);
    check(visited.size() == 2U && app.oracleChildIsMid(visited[0]) && app.oracleChildIsMid(visited[1]),
          "the node has two mid children");
    if (visited.size() != 2U) return;
    const auto give = [&app](int block, const std::vector<char>& armed) -> void
    {
        pf_DecompApp::pfCopyRowBlock& entry = app.m_CopyRowBlocks[block];
        entry.ready = true;
        entry.child = 2000ULL + static_cast<unsigned long long>(block);
        entry.by = "gathered_model";
        entry.rows.assign(armed.size(), pf_DecompApp::pfCopyRow());
        entry.armed = armed;
        entry.armedCount = static_cast<unsigned long>(std::count(armed.begin(), armed.end(), 1));
    };
    give(visited[0], {1, 1});
    give(visited[1], {1, 0});
    std::cout << "      visited first: block " << visited[0] << ", 2 of 2 rows armed; then block " << visited[1]
              << ", 1 of 2\n";
    check(pf_DecompApp::copyRowsImplied(app.m_CopyRowBlocks[visited[0]]), "the first child's copy rows are implied");
    check(!app.copyRowsAllImplied(), "a later child's copy row is not armed: the gate's clause is false");
    give(visited[1], {1, 1});
    check(app.copyRowsAllImplied(), "every copy row of both children armed by implication: the clause holds");
}

void caseCandidateKey()
{
    // two columns in [0, 1], one core row x0 + x1 <= 2, objective x0 + x1
    const auto give = [](pf_DecompApp& target) -> void
    {
        DecompConstraintSet* const core = new DecompConstraintSet();
        core->M = new CoinPackedMatrix(false, 0.0, 0.0);
        core->M->setDimensions(0, 2);
        {
            CoinPackedVector row;
            row.insert(0, 1.0);
            row.insert(1, 1.0);
            core->M->appendRow(row);
        }
        core->rowLB.push_back(-1.0e30);
        core->rowUB.push_back(2.0);
        core->colLB.assign(2U, 0.0);
        core->colUB.assign(2U, 1.0);
        target.m_modelCore.setModel(core);
        double* const objective = new double[2];
        objective[0] = 1.0;
        objective[1] = 1.0;
        target.m_objective = objective;
    };
    UtilParameters utilParam;
    pf_DecompApp app(utilParam);
    give(app);
    // (1, 0) and (0, 1.0002441406250966): the second value's bits are the first's with the position term of column 1
    // folded in, so the two points hash alike; the second lies above its column's upper bound of 1
    const double inside[2] = {1.0, 0.0};
    const double outside[2] = {0.0, 1.0002441406250966};
    const bool first = app.checkCandidate(inside, 2, "node").ok;
    const bool second = app.checkCandidate(outside, 2, "node").ok;
    pf_DecompApp fresh(utilParam);
    give(fresh);
    const bool alone = fresh.checkCandidate(outside, 2, "node").ok;
    std::cout << "      first=" << (first ? 1 : 0) << " second=" << (second ? 1 : 0) << " alone=" << (alone ? 1 : 0) << "\n";
    check(first, "the point inside its bounds passes the check");
    check(!alone, "the point above its column's bound fails the check when it is asked first");
    check(second == alone, "asked after the other point, it is checked as itself, not answered by the other's verdict");
}

}   // namespace

int main(int argc, char** argv)
{
    const std::string which = (argc > 1) ? argv[1] : "";
    if (which == "ledger_single") caseLedgerSingle();
    else if (which == "contract_state") caseContractState();
    else if (which == "relay_part") caseRelayPart();
    else if (which == "absent_rule") caseAbsentRule();
    else if (which == "dual_zero") caseDualZero();
    else if (which == "probe_refutation") caseProbeRefutation();
    else if (which == "candidate_memo") caseCandidateMemo();
    else if (which == "candidate_key") caseCandidateKey();
    else if (which == "rerun_contract") caseRerunContract();
    else if (which == "rerun_clean") caseRerunClean();
    else if (which == "rerun_round_zero") caseRerunRoundZero();
    else if (which == "candidate_refusal") caseCandidateRefusal();
    else if (which == "stale_block") caseStaleBlock();
    else if (which == "copy_rows_declared") caseCopyRowsDeclared();
    else if (which == "copy_rows_mismatch") caseCopyRowsMismatch();
    else if (which == "copy_rows_not_implied") caseCopyRowsNotImplied();
    else if (which == "copy_rows_every_child") caseCopyRowsEveryChild();
    else if (which == "round_zero_keep") caseRoundZeroKeep();
    else
    {
        std::cout << "usage: pf_DecompAppRules_Tests ledger_single|contract_state|relay_part|absent_rule|dual_zero|probe_refutation|"
                     "candidate_memo|candidate_key\n";
        return 2;
    }
    std::cout << g_Checks << " checks, " << g_Failures << " failed\n";
    return g_Failures == 0 ? 0 : 1;
}
