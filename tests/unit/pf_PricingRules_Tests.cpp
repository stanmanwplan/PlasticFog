//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_PricingRules_Tests.cpp -- RULES OF A MASTER'S PRICING ROUND, OF A NODE'S CLOSE AND OF THE GATHERED MODEL, each held
// on the function the product calls (pf_PricingRules.h, pf_GuardedThreads.h, pf_ScopeOwner.h, pf_Vocabulary.h and the
// decomposition application's own members).
//
// Compiled with the pf_RmpService sources and with access control off for this one file (as pf_DecompAppRules_Tests
// is), so that a case can give the application a small model and read what a rule left behind. No DDS entity is
// created and no campaign runs.
//
//   pf_PricingRules_Tests gather_private       two children's private columns of one name stay two columns
//   pf_PricingRules_Tests gather_bounds        a child's tighter bound on a shared column stands in the fused model
//   pf_PricingRules_Tests gather_chunks        every chunk of a shipped model states the same count
//   pf_PricingRules_Tests gather_numbers       a shipped model's numeric field that is not a number refuses the model
//   pf_PricingRules_Tests verifier_block       the verifier prices the column the builder builds
//   pf_PricingRules_Tests verifier_inequality  the verifier's inequality is the algorithm's, to the last bit
//   pf_PricingRules_Tests rider_origin         a rider that answers the origin is judged by the inequality
//   pf_PricingRules_Tests rider_unreadable     a reply that cannot be read settles nothing, whatever its word
//   pf_PricingRules_Tests reask_word           a re-ask's proving word replaces the block's only with its column
//   pf_PricingRules_Tests reask_fingerprint    a child whose bound moves is not answering identically
//   pf_PricingRules_Tests reask_cut            a window cut learned from a re-ask is counted
//   pf_PricingRules_Tests window_cut           "every child is cut" is said of every block of the round
//   pf_PricingRules_Tests slice_tiny           a slice's one small entry is not the origin's placeholder
//   pf_PricingRules_Tests seed_replay          a seed kept with every entry is rebuilt with every entry
//   pf_PricingRules_Tests stale_warm           a child found to hold another model keeps no warm point here
//   pf_PricingRules_Tests seed_origin          seeds taken back leave no block recorded as having proposed the origin
//   pf_PricingRules_Tests node_bound           a node's bound settles a claim by agreeing with the master
//   pf_PricingRules_Tests claims_phase         claims are retracted at a close only where the node ended in phase II
//   pf_PricingRules_Tests budget_bound         a budget-closed node keeps the search's bound only from phase II
//   pf_PricingRules_Tests accepted_point_close an accepted point solves its node only where the node's pricing ended there
//   pf_PricingRules_Tests inexact_infeasible   a phase-I infeasibility over inexact replies holds where their lower endpoints
//                                              still keep the phase-I bound above DIP's PhaseIObjTol
//   pf_PricingRules_Tests open_bound           an open node without a bound leaves the campaign without one
//   pf_PricingRules_Tests root_prune           the root is priced before it is tested against anything
//   pf_PricingRules_Tests terminal_round       a round whose batch holds another improving column is not terminal
//   pf_PricingRules_Tests build_failure        a block whose request or column cannot be built meets its policy
//   pf_PricingRules_Tests local_keepalive      a block priced in this process leaves a keep-alive source
//   pf_PricingRules_Tests probe_threads        a failure on a worker thread comes back to the calling thread
//   pf_PricingRules_Tests polish_limit         the fused MIP's polish runs under the limit it is given
//   pf_PricingRules_Tests scope_owner          a matrix held through a raw pointer is freed when a load throws
//   pf_PricingRules_Tests mid_contract         a mid's price proved under a contract says so upward, and the root follows
//   pf_PricingRules_Tests moved_model          a bound filed before a child's model moved is withheld
//   pf_PricingRules_Tests pool_malformed       (run with a malformed PF_TEST_POOL_SELECT) the selector reads as off
//   pf_PricingRules_Tests pool_ordinal         a new submission's inner campaigns are counted from one
//   pf_PricingRules_Tests honest_bound         a mid's bound suffix is read only where the writer could have written it
//   pf_PricingRules_Tests verifier_nan_claim   a claimed reduced cost that is not a number agrees with nothing

#include "pf_DecompApp.h"
#include "pf_ColumnVerifier.h"
#include "pf_OracleMip.h"
#include "pf_SubtreeModel.h"
#include "pf_FailurePolicy.h"
#include "pf_GuardedThreads.h"
#include "pf_PricingRules.h"
#include "pf_ScopeOwner.h"
#include "pf_TestFault.h"
#include "pf_VarValue.h"
#include "pf_Vocabulary.h"

#include <coin/OsiClpSolverInterface.hpp>

#include <atomic>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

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

pfVar_ns::var realVar(const std::string& name, double value)
{
    pfVar_ns::var v;
    v.fullName = name;
    v.type = pfVar_ns::varType::REAL;
    v.value.realValue = value;
    return v;
}

pfVar_ns::subprobSolutionVars reply(const std::vector<std::pair<std::string, double> >& entries)
{
    pfVar_ns::subprobSolutionVars costs;
    for (std::size_t i = 0U; i < entries.size(); i++) costs.varValues.push_back(realVar(entries[i].first, entries[i].second));
    return costs;
}

// A master with `own` columns named x0..x<own-1>, each of them block 0's, one core row over all of them, and `more`
// further columns named m0.. that are the master's own and no block's.
void giveModel(pf_DecompApp& app, int own, int more)
{
    const int n = own + more;
    DecompConstraintSet* const core = new DecompConstraintSet();
    core->M = new CoinPackedMatrix(false, 0.0, 0.0);
    core->M->setDimensions(0, n);
    {
        CoinPackedVector row;
        for (int j = 0; j < n; j++) row.insert(j, 1.0);
        core->M->appendRow(row);
    }
    core->rowLB.push_back(0.0);
    core->rowUB.push_back(10.0);
    core->colLB.assign(static_cast<std::size_t>(n), 0.0);
    core->colUB.assign(static_cast<std::size_t>(n), 10.0);
    core->nBaseRows = 1;
    for (int j = 0; j < n; j++)
    {
        const std::string name = (j < own) ? ("x" + std::to_string(j)) : ("m" + std::to_string(j - own));
        core->colNames.push_back(name);
        app.m_fn_2_col[name] = j;
        if (j < own)
        {
            pfDecomp_ns::IdxAndFn entry;
            entry.idx = j;
            entry.fn = name;
            app.m_RedCostX_idx[0].push_back(entry);
        }
    }
    app.m_modelCore.setModel(core);
    double* const objective = new double[static_cast<std::size_t>(n)];
    for (int j = 0; j < n; j++) objective[j] = 1.0;
    app.m_objective = objective;
}

pf_GatheredModel childModel(const std::string& shared, const std::string& privateName, double sharedUB, double privateUB)
{
    pf_GatheredModel gm;
    gm.level = 1;
    gm.colNames.push_back(shared);
    gm.colNames.push_back(privateName);
    gm.colLB.assign(2U, 0.0);
    gm.colUB.push_back(sharedUB);
    gm.colUB.push_back(privateUB);
    gm.colObj.assign(2U, 0.0);
    gm.rowNames.push_back("link");
    gm.rowLB.push_back(0.0);
    gm.rowUB.push_back(0.0);
    std::vector<std::pair<int, double> > row;
    row.push_back(std::make_pair(0, 1.0));
    row.push_back(std::make_pair(1, -1.0));
    gm.rows.push_back(row);
    return gm;
}

// Two blocks, each with one own column (x0, x1) and a gathered model that links it to a private column named "p".
void giveTwoGatheredChildren(pf_DecompApp& app, pf_GatheredModels& gathered, double sharedUB0)
{
    giveModel(app, 2, 0);
    app.m_RedCostX_idx.clear();
    for (int b = 0; b < 2; b++)
    {
        pfDecomp_ns::IdxAndFn entry;
        entry.idx = b;
        entry.fn = "x" + std::to_string(b);
        app.m_RedCostX_idx[b].push_back(entry);
    }
    gathered.byBlock[0] = childModel("x0", "p", sharedUB0, 1.0);
    gathered.byBlock[1] = childModel("x1", "p", 10.0, 5.0);
    app.m_Gathered_ptr = &gathered;
}

// THE WARM SEEDING VISITS A BLOCK ONLY THE BASIS LEDGER HOLDS. The pool holds points for block 2; the ledger for blocks
// 1 and 2: with basis retention on, blocks 1 and 2 are visited, each once (block 1 seeded from the ledger alone); with
// it off, or with no ledger, the pool's blocks as the pool gives them.
void caseWarmSeedBlocks()
{
    pf_WarmBasis basis;
    basis.points[1].push_back(pf_PooledPoint());
    basis.points[2].push_back(pf_PooledPoint());
    const std::vector<int> pool = {2};
    check(pf_WarmSeedBlocks(pool, &basis, true) == std::vector<int>({1, 2}),
          "with retention on, the block only the ledger holds is visited, and a block in both once");
    check(pf_WarmSeedBlocks(pool, &basis, false) == pool, "with retention off, the pool's blocks");
    check(pf_WarmSeedBlocks(pool, nullptr, true) == pool, "with no ledger, the pool's blocks");
}

void caseGatherPrivate()
{
    UtilParameters utilParam;
    pf_DecompApp app(utilParam);
    pf_GatheredModels gathered;
    giveTwoGatheredChildren(app, gathered, 10.0);
    pf_GatheredModel fused;
    std::string why;
    std::map<int, std::pair<int, int> > rowsOfBlock;
    std::map<int, std::vector<int> > extraOfBlock;
    const bool assembled = app.assembleSubtreeModel(fused, why, &rowsOfBlock, &extraOfBlock);
    std::cout << "      assembled=" << (assembled ? 1 : 0) << " columns=" << fused.colNames.size() << " why=" << why << "\n";
    check(assembled, "the two children's models are assembled");
    check(fused.colNames.size() == 4U, "two own columns and one private column for each child: four");
    const bool apart = extraOfBlock[0].size() == 1U && extraOfBlock[1].size() == 1U && extraOfBlock[0][0] != extraOfBlock[1][0];
    check(apart, "each child's private column is a column of its own, though both call it p");
    if (apart)
    {
        check(fused.colUB[static_cast<std::size_t>(extraOfBlock[0][0])] == 1.0
              && fused.colUB[static_cast<std::size_t>(extraOfBlock[1][0])] == 5.0, "and each keeps its own child's bounds");
    }
    // one child's model that names a private column twice cannot be sent back down by name
    pf_GatheredModel twice = childModel("x0", "p", 10.0, 1.0);
    twice.colNames.push_back("p");
    twice.colLB.push_back(0.0);
    twice.colUB.push_back(2.0);
    twice.colObj.push_back(0.0);
    gathered.byBlock[0] = twice;
    pf_GatheredModel refused;
    std::string whyRefused;
    const bool second = app.assembleSubtreeModel(refused, whyRefused, nullptr, nullptr);
    std::cout << "      repeated private name: assembled=" << (second ? 1 : 0) << " why=" << whyRefused << "\n";
    check(!second && whyRefused.find("private_name_repeats") != std::string::npos, "a child's own repeated private name refuses the assembly, and says so");
    app.m_Gathered_ptr = nullptr;
}

void caseGatherBounds()
{
    UtilParameters utilParam;
    pf_DecompApp app(utilParam);
    pf_GatheredModels gathered;
    giveTwoGatheredChildren(app, gathered, 0.5);   // block 0's child holds x0 in [0, 0.5]; this node in [0, 10]
    gathered.byBlock[1].colLB[0] = 2.0;            // block 1's child holds x1 in [2, 10]
    pf_GatheredModel fused;
    std::string why;
    const bool assembled = app.assembleSubtreeModel(fused, why, nullptr, nullptr);
    std::cout.precision(17);
    std::cout << "      assembled=" << (assembled ? 1 : 0) << " x0=[" << (assembled ? fused.colLB[0] : 0.0) << "," << (assembled ? fused.colUB[0] : 0.0)
              << "] x1=[" << (assembled ? fused.colLB[1] : 0.0) << "," << (assembled ? fused.colUB[1] : 0.0) << "]\n";
    check(assembled, "the two children's models are assembled");
    check(assembled && fused.colUB[0] == 0.5, "the child's tighter upper bound on a shared column stands");
    check(assembled && fused.colLB[1] == 2.0, "the child's tighter lower bound on a shared column stands");
    check(assembled && fused.colLB[0] == 0.0 && fused.colUB[1] == 10.0, "and this node's bound stands where it is the tighter one");
    app.m_Gathered_ptr = nullptr;
}

void caseGatherChunks()
{
    // two chunks, ordinals 0 and 1, the first stating a text of two chunks and the second one of three
    pfVar_ns::vars in;
    pfVar_ns::var a = realVar("AAA", 2.0);
    a.id = 0ULL;
    pfVar_ns::var b = realVar("BBB", 3.0);
    b.id = 1ULL;
    in.varValues.push_back(a);
    in.varValues.push_back(b);
    std::string text, why;
    const bool accepted = pf_ModelFromChunks(in, text, why);
    std::cout << "      accepted=" << (accepted ? 1 : 0) << " why=" << why << "\n";
    check(!accepted, "chunks that state two different counts are not one text");
    pfVar_ns::vars good;
    b.value.realValue = 2.0;
    good.varValues.push_back(a);
    good.varValues.push_back(b);
    std::string whole, whyGood;
    check(pf_ModelFromChunks(good, whole, whyGood) && whole == "AAABBB", "chunks that agree are put together in ordinal order");
}

void caseGatherNumbers()
{
    pf_GatheredModel model;
    model.colNames.push_back("x");
    model.colLB.push_back(0.0);
    model.colUB.push_back(1.0);
    model.colObj.push_back(2.0);
    model.rowNames.push_back("r");
    model.rowLB.push_back(0.0);
    model.rowUB.push_back(1.0);
    model.rows.push_back(std::vector<std::pair<int, double> >(1U, std::make_pair(0, 1.0)));
    const std::string text = model.serialize();
    pf_GatheredModel back;
    std::string why;
    check(back.parse(text, why) && back.colUB.size() == 1U && back.colUB[0] == 1.0, "a model's own text reads back");
    // the column's upper bound, as a field that is not a number
    const std::string::size_type at = text.find("C\tx\t");
    std::string broken = text;
    bool placed = false;
    if (at != std::string::npos)
    {
        const std::string::size_type lb = at + 4U;
        const std::string::size_type ub = broken.find('\t', lb);
        const std::string::size_type end = (ub != std::string::npos) ? broken.find('\t', ub + 1U) : std::string::npos;
        if (ub != std::string::npos && end != std::string::npos)
        {
            broken.replace(ub + 1U, end - ub - 1U, "1x");
            placed = true;
        }
    }
    pf_GatheredModel bad;
    std::string whyBad;
    const bool parsed = placed && bad.parse(broken, whyBad);
    std::cout << "      field_placed=" << (placed ? 1 : 0) << " parsed=" << (parsed ? 1 : 0) << " why=" << whyBad << "\n";
    check(placed, "the case found the column's upper bound in the text");
    check(placed && !parsed, "a bound that is not a number refuses the model");
    double value = 0.0;
    check(!pf_GatheredModel::number("", value) && !pf_GatheredModel::number("nan", value) && !pf_GatheredModel::number("1e3z", value),
          "an empty field, a NaN and a number followed by anything are not numbers");
    check(pf_GatheredModel::number("-1e+30", value) && value == -1.0e30 && pf_GatheredModel::number("inf", value) && std::isinf(value),
          "a bound of 1e30 and an infinity are numbers");
}

void caseVerifierBlock()
{
    UtilParameters utilParam;
    pf_DecompApp app(utilParam);
    giveModel(app, 1, 1);   // x0 is block 0's; m0 is the master's own
    // the child compiles the master's shared declarations, and its reply names the master-only column too
    const pfVar_ns::subprobSolutionVars costs = reply({{"x0", 1.0}, {"m0", 1.0}});
    // at this round's prices the block's own coordinate does not improve; the master-only one would, by a hundred
    const std::vector<double> reducedCost = {1.0, -100.0};
    std::vector<int> indices;
    std::vector<double> values;
    const pf_PointReading reading = pf_ReadReplyPoint(costs, app.m_fn_2_col, app.ownColumnsOfBlock(0), indices, values);
    const pf_ColumnVerification verdict = pf_VerifyColumn(indices, values, reducedCost, 0.0, 1.0e-6);
    DecompVarList built;
    const DecompSolverStatus status = app.buildVarForBlock(0, reducedCost.data(), 77ULL, costs, built);
    const bool haveColumn = (status == DecompSolStatOptimal && built.size() == 1U);
    const double builtReducedCost = haveColumn ? built.front()->getReducedCost() : std::numeric_limits<double>::quiet_NaN();
    std::cout << "      read_entries=" << indices.size() << " verifier_reduced_cost=" << verdict.trueReducedCost
              << " built_reduced_cost=" << builtReducedCost << "\n";
    check(reading == pf_PointReading::Point && indices.size() == 1U && indices[0] == 0, "the reply is read on the block's own column alone");
    check(haveColumn, "the builder builds the reply's column");
    check(haveColumn && verdict.trueReducedCost == builtReducedCost, "the verifier prices the column the builder builds");
    check(verdict.verdict != pf_ColumnVerdict::ADMIT, "a coordinate the builder discards admits nothing");
    for (DecompVar* v : built) delete v;
    // a block with no column of its own: every column is left out, and the reply reads as the origin
    std::vector<int> none;
    std::vector<double> noneValues;
    check(pf_ReadReplyPoint(costs, app.m_fn_2_col, app.ownColumnsOfBlock(9), none, noneValues) == pf_PointReading::Origin && none.empty(),
          "for a block that has no column here nothing of the reply is read");
}

void caseVerifierInequality()
{
    // a reduced cost and a convexity dual one epsilon apart, where the two forms of the test part in the last bit
    const double reducedCostBeforeAlpha = 3.297881240462968;
    const double alpha = 3.297882240462968;
    const double epsilon = 1.0e-6;
    const bool algorithmTakesIt = (reducedCostBeforeAlpha - alpha) < -epsilon;   // the algorithm's own expression
    const pf_ColumnVerification verdict = pf_VerifyColumn(std::vector<int>(1U, 0), std::vector<double>(1U, 1.0),
                                                          std::vector<double>(1U, reducedCostBeforeAlpha), alpha, epsilon);
    std::cout << "      algorithm_takes_it=" << (algorithmTakesIt ? 1 : 0) << " verifier_admits=" << ((verdict.verdict == pf_ColumnVerdict::ADMIT) ? 1 : 0) << "\n";
    check(algorithmTakesIt, "the case's numbers are ones the algorithm takes");
    check((verdict.verdict == pf_ColumnVerdict::ADMIT) == algorithmTakesIt, "the verifier admits exactly what the algorithm takes");
    check(pf_BuiltColumnImproves(reducedCostBeforeAlpha, alpha, epsilon) == algorithmTakesIt, "and so does the test on a built column");
}

void caseRiderOrigin()
{
    UtilParameters utilParam;
    pf_DecompApp app(utilParam);
    giveModel(app, 1, 0);
    // the rider answers the origin: one explicit zero on the block's own column
    const pfVar_ns::subprobSolutionVars origin = reply({{"x0", 0.0}});
    std::vector<int> indices;
    std::vector<double> values;
    const pf_PointReading reading = pf_ReadReplyPoint(origin, app.m_fn_2_col, app.ownColumnsOfBlock(0), indices, values);
    check(reading == pf_PointReading::Origin, "a reply of explicit zeros is the origin");
    const std::vector<double> reducedCost(1U, 4.0);
    const double epsilon = 1.0e-6;
    // the block's convexity dual is 2: the origin's reduced cost is minus two, and it improves
    const bool improves = pf_ReadingIsAPoint(reading)
        && pf_VerifyColumn(indices, values, reducedCost, 2.0, epsilon).verdict == pf_ColumnVerdict::ADMIT;
    check(improves, "at a positive convexity dual the origin passes the admission inequality");
    check(pf_JudgeRiderReply(reading, improves, true) == pf_RiderOutcome::Counterexample, "a proven rider that answers an improving origin is a counterexample");
    check(!pf_ReplyClaimsEmptiness(reading, improves), "and a first reply that is an improving origin is no emptiness claim");
    // at a convexity dual of zero the origin improves nothing, and a proven rider confirms the claim
    const bool flat = pf_VerifyColumn(indices, values, reducedCost, 0.0, epsilon).verdict == pf_ColumnVerdict::ADMIT;
    check(!flat && pf_JudgeRiderReply(reading, flat, true) == pf_RiderOutcome::Confirmed, "where the origin does not improve, a proven rider confirms");
    check(pf_JudgeRiderReply(reading, flat, false) == pf_RiderOutcome::Unsettled, "and an unproven one settles nothing");
}

void caseRiderUnreadable()
{
    UtilParameters utilParam;
    pf_DecompApp app(utilParam);
    giveModel(app, 1, 0);
    const pfVar_ns::subprobSolutionVars unknown = reply({{"x0", 1.0}, {"no_such_column", 3.0}});
    std::vector<int> indices;
    std::vector<double> values;
    const pf_PointReading reading = pf_ReadReplyPoint(unknown, app.m_fn_2_col, app.ownColumnsOfBlock(0), indices, values);
    check(reading == pf_PointReading::Unreadable && indices.empty(), "a non-zero value that names no column of this master makes the reply unreadable");
    check(pf_JudgeRiderReply(reading, false, true) == pf_RiderOutcome::Unsettled, "a proven rider that cannot be read settles nothing");
    check(!pf_ProvenEmptinessSettles(reading, true), "a proven first reply that cannot be read does not settle its claim without a rider");
    check(pf_ProvenEmptinessSettles(pf_PointReading::None, true) && pf_ProvenEmptinessSettles(pf_PointReading::Point, true),
          "a proven reply that was read, or that carries nothing, does");
    // a zero under an unknown name is no value at all, as the builder reads it
    const pfVar_ns::subprobSolutionVars zeroUnknown = reply({{"x0", 1.0}, {"no_such_column", 0.0}});
    check(pf_ReadReplyPoint(zeroUnknown, app.m_fn_2_col, app.ownColumnsOfBlock(0), indices, values) == pf_PointReading::Point && indices.size() == 1U,
          "a zero under an unknown name is read as the builder reads it: not at all");
}

void caseReaskWord()
{
    check(!pf_ReaskWordReplaces(true, false), "a proving word that came with no column leaves the earlier word");
    check(pf_ReaskWordReplaces(true, true), "a proving word with its column replaces it");
    check(pf_ReaskWordReplaces(false, false) && pf_ReaskWordReplaces(false, true), "a word that proves nothing replaces it either way");
}

void caseReaskFingerprint()
{
    const std::string before = pf_ReaskReplyFingerprint("inner_truncated", true, 10.0, "0:1");
    const std::string after = pf_ReaskReplyFingerprint("inner_truncated", true, 12.5, "0:1");
    std::cout << "      before=" << before << " after=" << after << "\n";
    check(before != after, "the same word and point with a bound that moved is another answer");
    check(pf_ReaskReplyFingerprint("inner_truncated", true, 10.0, "0:1") == before, "the same word, bound and point is the same answer");
    check(pf_ReaskReplyFingerprint("inner_truncated", false, 0.0, "0:1") != before, "an answer without a bound is not one with a bound");
}

void caseReaskCut()
{
    std::set<int> cut;
    pf_NoteReaskWindowCut(cut, 3, true);
    check(cut.count(3) == 1U, "a re-ask that says its window cut it is counted as cut");
    pf_NoteReaskWindowCut(cut, 3, false);
    check(cut.count(3) == 0U, "and one that says nothing of a cut is not");
}

void caseWindowCut()
{
    // three blocks in the round; one answered remotely and its window cut it; two were priced in this process
    check(!pf_EveryBlockCutByWindow(1U, 3U, 1U), "one cut reply among three blocks is not every child cut");
    check(pf_EveryBlockCutByWindow(3U, 3U, 3U), "three cut blocks of three is");
    check(!pf_EveryBlockCutByWindow(0U, 0U, 0U), "a round with no block was not cut");
}

void caseSliceTiny()
{
    check(!pf_SliceIsOriginPlaceholder(1U, 5.0e-9, true, true), "one small entry of a slice that keeps every entry is the slice's own");
    check(pf_SliceIsOriginPlaceholder(1U, 0.0, true, true), "one exact zero is the origin's placeholder");
    check(pf_SliceIsOriginPlaceholder(1U, 5.0e-9, false, true), "where small entries are dropped, one small entry is the placeholder");
    check(!pf_SliceIsOriginPlaceholder(2U, 0.0, true, true), "two entries are not a placeholder");
}

void caseSeedReplay()
{
    UtilParameters utilParam;
    pf_DecompApp app(utilParam);
    giveModel(app, 2, 0);
    // the slice the oracle seeded for block 0, built with every non-zero entry kept: its entry on x0 is 5e-9
    app.m_SeededSlice[0] = reply({{"x0", 5.0e-9}, {"x1", 2.0}});
    app.m_SeededSliceKeepsEveryEntry.insert(0);
    const std::vector<double> reducedCost = {1.0, 1.0};
    DecompVarList vars;
    const bool built = app.keepAliveColumn(0, reducedCost.data(), 77ULL, vars);
    const int entries = (built && vars.size() == 1U) ? vars.front()->m_s.getNumElements() : -1;
    std::cout << "      built=" << (built ? 1 : 0) << " source=" << app.m_KeepAliveSource << " entries=" << entries << "\n";
    check(built && std::string(app.m_KeepAliveSource) == "oracle_seed", "the keep-alive is rebuilt from the seeded slice");
    check(entries == 2, "with the entry of 5e-9 the seed was built with");
    check(!app.m_SeedKeepTiny, "and the rule is put back for the columns that follow");
    for (DecompVar* v : vars) delete v;
    // a slice seeded under the ordinary zero rule is rebuilt under it
    app.m_SeededSliceKeepsEveryEntry.clear();
    DecompVarList ordinary;
    const bool again = app.keepAliveColumn(0, reducedCost.data(), 77ULL, ordinary);
    check(again && ordinary.size() == 1U && ordinary.front()->m_s.getNumElements() == 1, "a slice seeded under the ordinary zero rule is rebuilt under it");
    for (DecompVar* v : ordinary) delete v;
}

void caseStaleWarm()
{
    UtilParameters utilParam;
    pf_DecompApp app(utilParam);
    giveModel(app, 2, 0);
    const pfVar_ns::subprobSolutionVars point = reply({{"x0", 1.0}});
    pf_ColumnPool pool;
    (void)pool.add(0, "k0", point);
    (void)pool.add(1, "k1", point);
    pf_WarmBasis basis;
    pf_PooledPoint kept;
    kept.costs = point;
    kept.key = "k0";
    basis.points[0].push_back(kept);
    basis.points[1].push_back(kept);
    app.m_MidPool_ptr = &pool;
    app.m_WarmBasis_ptr = &basis;
    for (int b = 0; b < 2; b++)
    {
        app.m_LastBuilt[b] = point;
        app.m_PoolOffered[b].insert("k" + std::to_string(b));
        app.m_SeededSlice[b] = point;
    }
    app.dropWarmPointsOfBlock(0);   // block 0's child is found to hold another model
    std::cout << "      pool0=" << pool.sizeFor(0) << " pool1=" << pool.sizeFor(1) << " basis0=" << basis.points.count(0)
              << " last_built0=" << app.m_LastBuilt.count(0) << "\n";
    check(pool.sizeFor(0) == 0U && !pool.holds(0, "k0"), "the pool holds no point of the block whose model moved");
    check(basis.points.count(0) == 0U, "the kept basis holds none");
    check(app.m_LastBuilt.count(0) == 0U && app.m_PoolOffered.count(0) == 0U && app.m_SeededSlice.count(0) == 0U,
          "nor the last point built, the offers' ledger or the seeded slice");
    check(pool.sizeFor(1) == 1U && basis.points.count(1) == 1U && app.m_LastBuilt.count(1) == 1U, "another block's points are untouched");
    check(pool.add(0, "k0", point), "and the pool takes the block's points of its new model");
    app.m_MidPool_ptr = nullptr;
    app.m_WarmBasis_ptr = nullptr;
}

void casePoolMalformed()
{
    // registered twice: a width with a sign (-1, which a stream reads into the unsigned width as its largest value) and
    // fields with characters after their digits (3:7extra)
    const char* const raw = std::getenv("PF_TEST_POOL_SELECT");
    check(raw != nullptr && *raw != '\0', "the case runs with PF_TEST_POOL_SELECT set");
    const pf_PoolSelectSpec spec = pf_PoolSelect();
    std::cout << "      value=" << (raw != nullptr ? raw : "") << " columns=" << spec.columns << " seed=" << spec.seed << "\n";
    check(spec.columns == 0UL, "a value that is not <K>[:<seed>] in digits reads as the selector off");
}

void casePoolOrdinal()
{
    const pfVar_ns::subprobSolutionVars point = reply({{"x0", 1.0}});
    pf_ColumnPool pool;
    (void)pool.clearForSubmission("submission-a");
    pool.noteCampaignStart();
    pool.noteCampaignStart();   // two inner campaigns of the first submission
    const bool cleared = pool.clearForSubmission("submission-b");
    pool.noteCampaignStart();
    (void)pool.add(0, "k0", point, 1ULL);
    const std::vector<pf_PooledPoint>& points = pool.pointsFor(0);
    std::cout << "      cleared=" << (cleared ? 1 : 0) << " ordinal=" << pool.campaignOrdinal()
              << " first_campaign=" << (points.empty() ? 0ULL : points.front().firstCampaign) << "\n";
    check(cleared, "a new submission clears the pool");
    check(pool.campaignOrdinal() == 1ULL, "the new submission's first inner campaign is its campaign 1");
    check(points.size() == 1U && points.front().firstCampaign == 1ULL, "and its first point is stamped with it");
}

void caseHonestBound()
{
    const auto read = [](const std::string& sent, std::string& word, double& bound) -> bool
    {
        word = sent;
        bound = -7.0;
        return pf_HonestSplitToken(word, bound);
    };
    std::string word;
    double bound = 0.0;
    const bool finite = read("inner_truncated;lb=4.5", word, bound);
    check(finite && word == "inner_truncated" && bound == 4.5, "a finite bound is read with its word");
    const char* const malformed[] = {"inner_truncated;lb=nan", "inner_truncated;lb=inf", "inner_truncated;lb=-inf",
                                     "inner_truncated;lb=4junk", "inner_truncated;lb=", "inner_truncated;lb=1e+300"};
    for (const char* sent : malformed)
    {
        const bool taken = read(sent, word, bound);
        std::cout << "      " << sent << " -> " << (taken ? "bound" : "no bound") << " word=" << word << "\n";
        check(!taken && word == "inner_truncated" && bound == -7.0,
              std::string("no bound and the bare word from ") + sent);
    }
    check(pf_HonestTokenWithBound("inner_truncated", 1.0e+300) == "inner_truncated",
          "the writer sends the bare word for a bound it does not write, which is read back as no bound");
}

void caseVerifierNanClaim()
{
    const std::vector<int> indices = {0};
    const std::vector<double> values = {1.0};
    const std::vector<double> reducedCost = {-2.0};
    const pf_ColumnVerification agreed =
        pf_VerifyColumn(indices, values, reducedCost, 0.0, 1.0e-9, -2.0, 1.0e-6, true);
    const pf_ColumnVerification nanClaim =
        pf_VerifyColumn(indices, values, reducedCost, 0.0, 1.0e-9, std::numeric_limits<double>::quiet_NaN(), 1.0e-6, true);
    std::cout << "      agreed=" << pf_ColumnVerdictName(agreed.verdict) << " nan_claim=" << pf_ColumnVerdictName(nanClaim.verdict)
              << "\n";
    check(agreed.verdict == pf_ColumnVerdict::ADMIT, "a claim that agrees with the master's price admits an improving point");
    check(nanClaim.verdict == pf_ColumnVerdict::REJECT_COST_MISMATCH,
          "a claim that is not a number is a cost mismatch, not an agreement");
}

void caseSeedOrigin()
{
    UtilParameters utilParam;
    pf_DecompApp app(utilParam);
    app.m_OriginProposedBlocks.insert(0);   // as a seed's origin column recorded it
    app.m_OriginProposedBlocks.insert(2);
    app.forgetOriginProposals();            // the seeds are taken back
    check(app.m_OriginProposedBlocks.empty(), "no block is recorded as having proposed the origin once its seed is taken back");
}

void caseNodeBound()
{
    const double tolerance = 1.0e-6;
    check(pf_NodeBoundSettlesClaim(5.0, 5.0, tolerance), "a bound that agrees with the master settles the claim");
    check(!pf_NodeBoundSettlesClaim(5.0, 4.0, tolerance), "a bound below the master leaves it open");
    check(!pf_NodeBoundSettlesClaim(5.0, 7.0, tolerance), "a bound above the master is a contradiction, not a closed node");
    check(!pf_NodeBoundSettlesClaim(5.0, std::numeric_limits<double>::infinity(), tolerance), "and so is one that is not finite");
}

void caseClaimsPhase()
{
    const double tolerance = 1.0e-6;
    check(pf_ClaimsRetractAtClose(true, true, true, 5.0, 5.0, tolerance), "feasible, phase II, master and bound agree: retracted");
    check(!pf_ClaimsRetractAtClose(true, false, true, 5.0, 5.0, tolerance), "feasible and not in phase II: the claims stand");
    check(!pf_ClaimsRetractAtClose(true, true, true, 5.0, 7.0, tolerance), "a bound above the master retracts nothing");
    // the application's own close of a node whose algorithm object is not in phase II (here there is none)
    UtilParameters utilParam;
    pf_DecompApp app(utilParam);
    pf_DecompApp::pfCountedClaim claim;
    claim.node = 3LL;
    claim.round = 4ULL;
    claim.block = 0;
    claim.child = 77ULL;
    app.m_ClaimsCounted.push_back(claim);
    app.m_UnprovenClosingClaims = 1UL;
    app.terminalClaimsAtNodeClose(3LL, true, 5.0, 5.0, "test");
    std::cout << "      retracted=" << app.m_TerminalClaimsRetracted << " unproven_claims=" << app.m_UnprovenClosingClaims << "\n";
    check(app.m_TerminalClaimsRetracted == 0UL && app.m_UnprovenClosingClaims == 1UL,
          "a node whose status says feasible and that did not end in phase II retracts no claim");
}

void caseBudgetBound()
{
    const double absent = -1.0e75;
    check(pf_BudgetCloseBound(false, absent, 3.0, true, false, 9.0) == 3.0, "a node the budget closed in phase I keeps the bound it inherited");
    check(pf_BudgetCloseBound(false, absent, 3.0, true, true, 9.0) == 9.0, "one closed in phase II takes the search's own higher bound");
    check(pf_BudgetCloseBound(true, absent, 3.0, true, false, 9.0) == absent, "the root closed in phase I has no bound");
    check(pf_BudgetCloseBound(false, absent, 3.0, false, true, 9.0) == 3.0, "a node whose status is not feasible keeps the inherited one");
}

// EASY-64's node 73 (round 218): phase I, every reply proven but its bound 1e-13 below its point, the phase-I bound from
// the lower endpoints far above DIP's PhaseIObjTol 0.0005 -- the infeasibility holds; just below the threshold, in phase
// II, for a closing that is not an infeasibility, or with no bound formed, it does not
void caseInexactInfeasible()
{
    const double tol = 0.0005;
    check(pf_InexactInfeasibilityHolds(true, true, 0.07692307692307, tol),
          "phase I, the bound from the lower endpoints above the threshold: the infeasibility holds");
    check(!pf_InexactInfeasibilityHolds(true, true, 0.0004, tol),
          "phase I, the bound from the lower endpoints below the threshold: it does not");
    check(!pf_InexactInfeasibilityHolds(true, false, 1.0, tol), "phase II: it does not (the phase-I bound says nothing there)");
    check(!pf_InexactInfeasibilityHolds(false, true, 1.0, tol), "a closing that is not an infeasibility: it does not");
    check(!pf_InexactInfeasibilityHolds(true, true, -std::numeric_limits<double>::infinity(), tol),
          "no bound formed (a block with neither proof nor bound): it does not");
}

void caseAcceptedPointClose()
{
    // the mid's first inner campaign of the time-capped document: DIP stopped node 0 on time after one phase-I round
    check(!pf_AcceptedPointClosesNode(true, true, true), "a node stopped on time after a phase-I round is not solved by its point");
    check(!pf_AcceptedPointClosesNode(false, true, true), "a node whose last round there was phase I is not solved by its point");
    check(!pf_AcceptedPointClosesNode(true, true, false), "a node stopped on time is not solved by its point");
    // stopped on time with no pricing round at this node: neither phase makes its point a solution
    check(!pf_AcceptedPointClosesNode(true, false, false),
          "a node stopped on time with no round of its own in phase II is not solved by its point");
    check(!pf_AcceptedPointClosesNode(true, false, true),
          "a node stopped on time whose last round, at another node, was phase I is not solved by its point");
    // the neighbor: a node priced to its end in phase II is solved by the point its check accepts
    check(pf_AcceptedPointClosesNode(false, true, false), "a node whose pricing ended there in phase II is solved by its point");
    check(pf_AcceptedPointClosesNode(false, false, true), "a phase-I round at another node says nothing of this one");
}

void caseOpenBound()
{
    // the search's own magnitudes: a value below `present` is a value; `none` is a bound nobody recorded
    const double present = 1.0e70, absent = -1.0e75, none = 1.0e75;
    // the search stopped at a limit with an open node nobody bounded and an incumbent of 10
    check(pf_TrueBoundAtEnd(none, false, absent, true, 10.0, absent, present, false) == absent,
          "an open node without a bound leaves the campaign without one: the incumbent is not its bound");
    check(pf_TrueBoundAtEnd(4.0, false, absent, true, 10.0, absent, present, false) == absent,
          "nor is the bound of the nodes closed so far");
    check(pf_TrueBoundAtEnd(none, false, 6.0, false, 10.0, absent, present, false) == 6.0, "the best open bound stands where every open node has one");
    check(pf_TrueBoundAtEnd(none, false, none, false, 10.0, absent, present, false) == absent,
          "a search that did not finish and recorded no bound does not take the incumbent for one");
    check(pf_TrueBoundAtEnd(none, true, 0.0, false, 10.0, absent, present, false) == 10.0, "a finished search that recorded none stands at its incumbent");
    check(pf_TrueBoundAtEnd(12.0, true, 0.0, false, 10.0, absent, present, false) == 10.0, "the incumbent lowers a bound that lies above it");
    check(pf_TrueBoundAtEnd(4.0, true, 0.0, false, 10.0, absent, present, false) == 4.0, "and leaves one that lies below it");
}

void caseRootPrune()
{
    check(!pf_ParentBoundFathoms(true, 1.0e75, 1.0e-6, 10.0), "the root is not fathomed on the value it starts with");
    check(pf_ParentBoundFathoms(false, 11.0, 1.0e-6, 10.0), "a node whose inherited bound lies above the incumbent is");
    check(!pf_ParentBoundFathoms(false, 9.0, 1.0e-6, 10.0), "one whose inherited bound lies below it is not");
}

void caseTerminalRound()
{
    check(pf_RoundIsCandidateTerminal(true, false), "every first reply empty and nothing else improving: a candidate terminal round");
    check(!pf_RoundIsCandidateTerminal(true, true), "a pooled point or a re-ask's column that improves makes the round no terminal one");
    check(!pf_RoundIsCandidateTerminal(false, false), "and so does an improving first reply");
    check(pf_BuiltColumnImproves(-3.0, 0.0, 1.0e-6) && !pf_BuiltColumnImproves(1.0, 0.0, 1.0e-6), "a built column improves by the algorithm's own test");
}

void caseBuildFailure()
{
    check(pf_BuildFailureGoesToPolicy(pf_BuildFailure::Request, false), "a request that could not be built is the policy's to decide");
    check(pf_BuildFailureGoesToPolicy(pf_BuildFailure::Column, true), "values that could not be built into a column are too");
    check(!pf_BuildFailureGoesToPolicy(pf_BuildFailure::Column, false), "an empty reply is an emptiness claim, not a build failure");
    const pf_NoSolutionOutcome request = pf_BuildFailureOutcome(pf_BuildFailure::Request, 4, 77ULL, 9, 12UL, "request_build_failed");
    const pf_NoSolutionOutcome column = pf_BuildFailureOutcome(pf_BuildFailure::Column, 4, 77ULL, 9, 12UL, "column_build_failed");
    check(request.cause == pf_NoSolutionCause::WriteFailure && request.blockId == 4 && request.subprobServiceId == 77ULL
          && request.round == 9 && request.iterCount == 12UL && request.detail == "request_build_failed",
          "the request's outcome names the block, the round and a request that never left");
    check(column.cause == pf_NoSolutionCause::ReportedFailure && column.detail == "column_build_failed", "the column's outcome is an answer that cannot be used");
    pf_MissingSubproblemPolicySpec abortIt;
    abortIt.policy = pf_MissingSubproblemPolicy::Abort;
    check(pf_ResolveNoSolution(abortIt, request.cause) == pf_NoSolutionResolution::Abort
          && pf_ResolveNoSolution(abortIt, column.cause) == pf_NoSolutionResolution::Abort, "a block whose policy is abort ends the run on either");
    pf_MissingSubproblemPolicySpec substitute;
    check(pf_ResolveNoSolution(substitute, column.cause) == pf_NoSolutionResolution::Substitute, "and the default policy substitutes it");
}

void caseLocalKeepAlive()
{
    check(pf_BlockLeavesKeepAliveSource(true, true), "a block priced in this process leaves a keep-alive source where one is kept");
    check(pf_BlockLeavesKeepAliveSource(false, true), "as a block priced by its service does");
    check(!pf_BlockLeavesKeepAliveSource(true, false) && !pf_BlockLeavesKeepAliveSource(false, false), "where none is kept, neither does");
}

void caseProbeThreads()
{
    // eight solves on four threads; the fourth throws
    std::atomic<int> ran(0);
    bool caught = false;
    std::string what;
    try
    {
        pf_RunOnWorkers(8U, 4U, [&ran](std::size_t i)
        {
            ran.fetch_add(1);
            if (i == 3U) throw std::runtime_error("a solve that throws");
        });
    }
    catch (const std::runtime_error& e)
    {
        caught = true;
        what = e.what();
    }
    std::cout << "      caught=" << (caught ? 1 : 0) << " what=" << what << " ran=" << ran.load() << "\n";
    check(caught && what == "a solve that throws", "a worker's exception is thrown on the calling thread");
    // every solve runs where none throws
    std::vector<int> done(8U, 0);
    pf_RunOnWorkers(8U, 4U, [&done](std::size_t i) { done[i] = 1; });
    bool all = true;
    for (int d : done) if (d == 0) all = false;
    check(all, "and where none throws every solve runs");
    // the second thread cannot be started: the first and the calling thread do the work
    std::vector<int> short1(8U, 0);
    int starts = 0;
    bool threw = false;
    try
    {
        pf_RunOnWorkersStartedBy(8U, 4U, [&short1](std::size_t i) { short1[i] = 1; },
                                 [&starts](const std::function<void()>& body)
                                 {
                                     if (++starts == 2) throw std::system_error(std::make_error_code(std::errc::resource_unavailable_try_again));
                                     return std::thread(body);
                                 });
    }
    catch (...)
    {
        threw = true;
    }
    bool allShort = true;
    for (int d : short1) if (d == 0) allShort = false;
    std::cout << "      thread_starts_tried=" << starts << " threw=" << (threw ? 1 : 0) << "\n";
    check(!threw && allShort, "a thread that cannot be started is done without, and every solve still runs");
    // one task beside the caller
    pf_SideTask task;
    task.start([]() { throw std::runtime_error("beside"); });
    task.wait();
    bool sideCaught = false;
    try { task.rethrowFailure(); }
    catch (const std::runtime_error&) { sideCaught = true; }
    check(sideCaught, "a task beside the caller hands its exception to the caller");
    bool again = false;
    try { task.rethrowFailure(); }
    catch (...) { again = true; }
    check(!again, "once");
}

void casePolishLimit()
{
    // One integer column x and forty continuous ones, coupled three to a row: the tree pins x, and the polish's LP
    // over the continuous columns is one the simplex has to pivot on (no bound alone settles it).
    const int n = 41;
    OsiClpSolverInterface lp;
    lp.messageHandler()->setLogLevel(0);
    CoinPackedMatrix matrix(false, 0.0, 0.0);
    matrix.setDimensions(0, n);
    std::vector<double> colLB(static_cast<std::size_t>(n), 0.0), colUB(static_cast<std::size_t>(n), 1.0), objective(static_cast<std::size_t>(n), 0.0);
    std::vector<double> rowLB, rowUB;
    objective[0] = -1.0;
    for (int j = 1; j < n; j++) objective[static_cast<std::size_t>(j)] = -(1.0 + static_cast<double>(j) / 100.0);
    {
        CoinPackedVector row;   // x + y1 <= 1.5
        row.insert(0, 1.0);
        row.insert(1, 1.0);
        matrix.appendRow(row);
        rowLB.push_back(-lp.getInfinity());
        rowUB.push_back(1.5);
    }
    for (int i = 0; i < 40; i++)
    {
        CoinPackedVector row;   // y_i + y_(i+1) + y_(i+7) <= 1.2, around the forty
        row.insert(1 + i, 1.0);
        row.insert(1 + (i + 1) % 40, 1.0);
        row.insert(1 + (i + 7) % 40, 1.0);
        matrix.appendRow(row);
        rowLB.push_back(-lp.getInfinity());
        rowUB.push_back(1.2);
    }
    lp.loadProblem(matrix, colLB.data(), colUB.data(), objective.data(), rowLB.data(), rowUB.data());
    std::vector<char> integer(static_cast<std::size_t>(n), 0);
    integer[0] = 1;
    pf_OracleMipResult generous;
    pf_OracleMipSolve(lp, integer, 60.0, 0.0, nullptr, generous, 60.0);
    std::cout.precision(17);
    std::cout << "      limit 60 s: status=" << generous.status << " polish_ok=" << (generous.polishOk ? 1 : 0)
              << " objective=" << generous.objective << " polished=" << generous.polished << "\n";
    check(generous.proven && generous.polishOk && generous.havePoint && std::fabs(generous.polished - generous.objective) <= 1.0e-6,
          "under a limit it does not meet the polish gives the tree's point, to the tree's value");
    pf_OracleMipResult cut;
    pf_OracleMipSolve(lp, integer, 60.0, 0.0, nullptr, cut, 1.0e-9);
    std::cout << "      limit 1 ns: status=" << cut.status << " polish_ok=" << (cut.polishOk ? 1 : 0) << " have_point=" << (cut.havePoint ? 1 : 0) << "\n";
    check(cut.proven, "the tree's own proof is not the polish's to take back");
    check(!cut.polishOk && !cut.havePoint, "a polish its limit ends leaves no polished point");
    check(cut.polishTimedOut && !generous.polishTimedOut,
          "the engine's own verdict says the limit ended the polish at 1 ns, and not at 60 s");
}

struct pfCounted
{
    static int alive;
    pfCounted() { alive++; }
    ~pfCounted() { alive--; }
};
int pfCounted::alive = 0;

bool fillCounted(pfCounted*& out)
{
    out = new pfCounted();
    return true;
}

void caseScopeOwner()
{
    // a builder fills the pointer, and the load that follows throws
    bool threw = false;
    try
    {
        pfCounted* held = nullptr;
        const pf_DeleteAtScopeEnd<pfCounted> owner(held);
        (void)fillCounted(held);
        throw std::runtime_error("a load that throws");
    }
    catch (const std::runtime_error&)
    {
        threw = true;
    }
    std::cout << "      alive_after_throw=" << pfCounted::alive << "\n";
    check(threw && pfCounted::alive == 0, "what the pointer held is freed when the scope is left by an exception");
    {
        pfCounted* held = nullptr;
        pf_DeleteAtScopeEnd<pfCounted> owner(held);
        (void)fillCounted(held);
        owner.freeNow();
        check(pfCounted::alive == 0 && held == nullptr, "and at once where the object is done with before the scope ends");
    }
    check(pfCounted::alive == 0, "and once only");
}

void caseMidContract()
{
    // a mid's own certificate without the complete trust-price round
    check(pf_MidUpwardProofWord("proven", true, false, false) == "proven_under_contract", "a certificate without the complete round is answered under contract");
    check(pf_MidUpwardProofWord("proven", true, true, false) == "proven", "one with the complete round is answered proven");
    check(pf_MidUpwardProofWord("proven", false, false, false) == "proven", "a price proved by pricing alone is answered proven");
    check(pf_MidUpwardProofWord("proven", false, false, true) == "proven_under_contract", "a price that rests on one answered under contract below is answered under contract");
    check(pf_MidUpwardProofWord("proven;lb=-3.5", true, false, false) == "proven_under_contract;lb=-3.5", "what rides beside the word stays beside it");
    check(pf_MidUpwardProofWord("inner_truncated;lb=-3.5", true, false, true) == "inner_truncated;lb=-3.5;contract=shipped_models",
          "a word that is no proof keeps its meaning, and the bound it carries carries the condition");
    // the parent's reading
    std::string word = "proven_under_contract;lb=-3.5;cut=window";
    check(pf_TakeUnderContractWord(word) && word == "proven;lb=-3.5;cut=window", "the parent prices with it as with proven, and is told the contract");
    std::string plain = "proven";
    check(!pf_TakeUnderContractWord(plain) && plain == "proven", "a plain proven tells it nothing");
    std::string other = "proven_under_contracts";
    check(!pf_TakeUnderContractWord(other) && other == "proven_under_contracts", "another word is left as it is");
    // the root's envelope
    check(pf_EnvelopeContractWord("", false, false, true) == "shipped_models", "a price under contract below puts the root's answer under shipped_models");
    check(pf_EnvelopeContractWord("", true, false, false) == "shipped_models", "as its own certificate without the complete round does");
    check(pf_EnvelopeContractWord("", true, true, false).empty() && pf_EnvelopeContractWord("", false, false, false).empty(), "and otherwise the strict word stands");
    check(pf_EnvelopeContractWord("app1e-9", true, false, true) == "app1e-9;shipped_models",
          "the application contract, where it is named, is named first, and the shipped models beside it");
    bool row = false;
    for (const pf_VocabularyWord& w : pf_Vocabulary())
        if (std::string(w.word) == PF_WORD_PROOF_UNDER_CONTRACT && std::string(w.lands) == "reply") row = true;
    check(row, "the vocabulary names the word as a reply's");
}

void caseMovedModel()
{
    // the rule
    check(!pf_MovedModelWithholdsSearchBound(0LL), "at the search's first node only that node's bounds are withheld: it prices on and earns them again");
    check(pf_MovedModelWithholdsSearchBound(3LL), "at a later node the search's bound is withheld: closed and queued nodes are not priced again");
    check(pf_MovedModelWithholdsSearchBound(-1LL), "and where the node in process is not known");
    const double present = 1.0e70, absent = -1.0e75;
    check(pf_TrueBoundAtEnd(4.0, true, 0.0, false, 10.0, absent, present, true) == absent, "a search whose bound was withheld has none at its end, whatever its exit");
    check(pf_TrueBoundAtEnd(4.0, true, 0.0, false, 10.0, absent, present, false) == 4.0, "one whose bound was not withheld keeps it");
    // the application, holding what its rounds filed before a child's model moved
    UtilParameters utilParam;
    pf_DecompApp app(utilParam);
    app.m_NodeValidNode = 0LL;
    app.m_NodeValidBest = 117645.5;
    app.m_Guard.lastValidBound = 117645.5;
    app.m_WindowBestValid = true;
    app.m_WindowBest = 117645.5;
    app.m_WindowBestRound = 20LL;
    app.m_ErrorBound.boundValid = true;
    app.m_ErrorBound.bound = 117645.5;
    app.withholdBoundsOfMovedModel(0, 1048ULL);
    double kept = 0.0;
    long long keptRound = 0LL;
    const bool keptStill = app.windowBest(kept, keptRound);
    std::cout << "      node_valid=" << app.m_NodeValidBest << " kept=" << (keptStill ? 1 : 0) << " running_valid="
              << (app.m_ErrorBound.boundValid ? 1 : 0) << " search_withheld=" << (app.m_Guard.searchBoundWithheld ? 1 : 0) << "\n";
    check(!std::isfinite(app.m_NodeValidBest) && app.m_NodeValidNode == -1LL, "the node's valid bound is withheld");
    check(!keptStill, "the bound kept across rounds for an end at a limit is withheld");
    check(!app.m_ErrorBound.boundValid, "the running bound is withheld until a round forms it again");
    check(!std::isfinite(app.m_Guard.lastValidBound), "and the last round's own");
    check(app.m_Guard.searchBoundWithheld, "with no node in process known, the search's bound is withheld too");
    // the test hook that moves a model in the middle of the rounds
    unsigned long nth = 0UL;
    check(pf_TestFaultStaleMomentOf("price_reply:20", nth) == "price_reply" && nth == 20UL, "price_reply:20 is the twentieth price reply");
    check(pf_TestFaultStaleMomentOf("price_reply", nth) == "price_reply" && nth == 1UL, "price_reply alone is the first");
    check(pf_TestFaultStaleMomentOf("plan_confirm", nth) == "plan_confirm" && nth == 1UL, "plan_confirm is read as it was");
    check(pf_TestFaultStaleMomentOf("price_reply:0", nth) == "ship" && pf_TestFaultStaleMomentOf("price_reply:x", nth) == "ship"
          && pf_TestFaultStaleMomentOf("", nth) == "ship", "a count that is not a positive number, and no value, are the ship");
}

}   // namespace

int main(int argc, char** argv)
{
    const std::string which = (argc > 1) ? argv[1] : "";
    if (which == "gather_private") caseGatherPrivate();
    else if (which == "gather_bounds") caseGatherBounds();
    else if (which == "gather_chunks") caseGatherChunks();
    else if (which == "gather_numbers") caseGatherNumbers();
    else if (which == "verifier_block") caseVerifierBlock();
    else if (which == "verifier_inequality") caseVerifierInequality();
    else if (which == "rider_origin") caseRiderOrigin();
    else if (which == "rider_unreadable") caseRiderUnreadable();
    else if (which == "reask_word") caseReaskWord();
    else if (which == "reask_fingerprint") caseReaskFingerprint();
    else if (which == "reask_cut") caseReaskCut();
    else if (which == "window_cut") caseWindowCut();
    else if (which == "slice_tiny") caseSliceTiny();
    else if (which == "seed_replay") caseSeedReplay();
    else if (which == "stale_warm") caseStaleWarm();
    else if (which == "seed_origin") caseSeedOrigin();
    else if (which == "node_bound") caseNodeBound();
    else if (which == "claims_phase") caseClaimsPhase();
    else if (which == "budget_bound") caseBudgetBound();
    else if (which == "accepted_point_close") caseAcceptedPointClose();
    else if (which == "inexact_infeasible") caseInexactInfeasible();
    else if (which == "open_bound") caseOpenBound();
    else if (which == "root_prune") caseRootPrune();
    else if (which == "terminal_round") caseTerminalRound();
    else if (which == "build_failure") caseBuildFailure();
    else if (which == "local_keepalive") caseLocalKeepAlive();
    else if (which == "probe_threads") caseProbeThreads();
    else if (which == "polish_limit") casePolishLimit();
    else if (which == "scope_owner") caseScopeOwner();
    else if (which == "mid_contract") caseMidContract();
    else if (which == "moved_model") caseMovedModel();
    else if (which == "pool_malformed") casePoolMalformed();
    else if (which == "pool_ordinal") casePoolOrdinal();
    else if (which == "honest_bound") caseHonestBound();
    else if (which == "verifier_nan_claim") caseVerifierNanClaim();
    else if (which == "warm_seed_blocks") caseWarmSeedBlocks();
    else
    {
        std::cout << "usage: pf_PricingRules_Tests <case> (the cases are listed at the head of the source)\n";
        return 2;
    }
    std::cout << g_Checks << " checks, " << g_Failures << " failed\n";
    return g_Failures == 0 ? 0 : 1;
}
