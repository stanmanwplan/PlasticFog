//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_LocalPricing_Tests -- the IN-PROCESS pricing math, and the SYMPHONY
// refusal, checked before any constellation runs.
//
// ============================ WHY THIS EXISTS ==============================
//
// A local block answers DIP with a COLUMN, through the same buildVarForBlock()
// a remote reply goes through. A column that is merely suboptimal is not a
// visible failure: it is well-formed, DIP prices it, and the campaign converges
// to the wrong answer while every service reports success. There is no runtime
// signal for that. The only place it can be caught is here, against a feasible
// set small enough to enumerate by hand.
//
// The second thing proved here cannot be proved by a run at all: that the
// in-process solve REFUSES SYMPHONY AT THE SOLVE SITE. Document validation
// refuses a local binding that names symphony, but validation is a claim about
// documents; the claim this design has to make is a claim about the CODE -- no
// path through pf_LocalBlock_Price() can stand a SYMPHONY environment up beside
// DIP, in DIP's own process, on DIP's own thread. A test that hands a
// set-up model a symphony engine name and watches the solve refuse is that
// claim, captured.
//
// ============================== THE FIXTURE ================================
//
// tests/fixtures/lr/local_leaf/10058.{tbl,mps} -- the STAGED CHILD UNIT of
// block 10058, compiled by the tree's own Zimpl. It is not a model written for
// this test: it is byte-for-byte the unit the staging plan emits for that child
// (`pf_App --dump-staging` writes it as 10058_subprob/), which is what a REMOTE
// leaf would have compiled and is therefore what "the same column" is a claim
// about.
//
// Two binary columns, one row:
//
//     PICK$10058$a1     native objective coefficient 2      \  exactly one
//     PICK$10058$a2     native objective coefficient 5      /  of the two
//     sub000_001_1:  PICK$10058$a1 + PICK$10058$a2 == 1
//
// THE NATIVE COEFFICIENTS 2 AND 5 ARE THE TRAP, and they are the reason this
// fixture is usable at all. The D8 zeroing ruling says the injected objective
// carries the arriving reduced costs on name-matched columns and 0.0 on every
// other column -- including on columns the vector did not name. If the zeroing
// were skipped, the model's own compiled costs would be priced alongside the
// parent's, and cases B and C below would return the OTHER column. So a failure
// to zero changes the answer here instead of hiding.
//
//   case A   prices a1 = 1, a2 = 4            -> a1, objective 1
//   case B   prices a1 = 3, a2 = 1            -> a2, objective 1
//              (native leak would give a1: 2+3 = 5 against a2: 5+1 = 6)
//   case C   prices a2 = -1 ONLY              -> a2, objective -1
//              (native leak would give a1: 2 against a2: 5-1 = 4)
//
// A and B flip the argmin between them, which is what proves the answer follows
// the PRICES rather than the model. C additionally exercises the shape the wire
// actually carries -- buildReducedCostsForBlock() sends NON-ZERO entries only,
// so a column the vector does not name must be priced at zero, not at its
// native cost.

#include "pf_LocalPricing.h"
#include "pf_MidPricing.h"
#include "pf_SolverEngine.h"
#include "pf_VarValue.h"

#include <unistd.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace
{

int g_checks = 0;
int g_failures = 0;

void check(bool condition, const std::string& what)
{
    ++g_checks;
    if (!condition)
    {
        ++g_failures;
        std::cout << "  FAIL: " << what << "\n";
    }
}

void checkClose(double produced, double expected, const std::string& what)
{
    ++g_checks;
    if (!(std::fabs(produced - expected) <= 1.0e-9))
    {
        ++g_failures;
        std::cout << "  FAIL: " << what << " -- expected " << expected
                  << ", produced " << produced << "\n";
    }
}

std::string g_fixtureDir;

std::string readFile(const std::string& path)
{
    std::ifstream in(path.c_str(), std::ios::binary);
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

const char* const kA1 = "PICK$10058$a1";
const char* const kA2 = "PICK$10058$a2";

std::string tblPath() { return g_fixtureDir + "/10058.tbl"; }
std::string mpsPath() { return g_fixtureDir + "/10058.mps"; }

pfVar_ns::reducedCostVars pricesOf(
    const std::vector<std::pair<std::string, double> >& entries)
{
    pfVar_ns::reducedCostVars prices;
    for (std::size_t i = 0; i < entries.size(); ++i)
    {
        pfVar_ns::var one;
        one.id = i;
        one.fullName = entries[i].first;
        one.type = pfVar_ns::varType::REAL;
        one.value.realValue = entries[i].second;
        prices.varValues.push_back(one);
    }
    return prices;
}

// The column, as a name the assertions can compare. A local block's reply is
// the NON-ZERO primal only, exactly as a remote leaf's is, so a one-hot answer
// is one entry.
std::string soleName(const pfVar_ns::subprobSolutionVars& column)
{
    if (column.varValues.size() != 1U) return "<not a single column>";
    return column.varValues[0].fullName;
}

double soleValue(const pfVar_ns::subprobSolutionVars& column)
{
    if (column.varValues.size() != 1U) return -1.0e300;
    return static_cast<double>(column.varValues[0].value.realValue);
}

//---------------------------------------------------------------------------
// 1. THE COLUMN MAPS, AND THE TWO RULES THAT DO NOT ALWAYS AGREE.
//
// This tree carries two column-index conventions. The leaf derives the index
// from the MPS COLUMNS order (and says in its own comment that the .tbl index
// "is WRONG" for the purpose); readColumnMapFromTbl() uses the .tbl index, and
// a mid's replies are correct at depth 6 with it. pf_LocalColumnMapsFromMps()
// implements the LEAF's rule, because a local block is a leaf by the
// placement.local_role_invalid validation.
//
// On THIS block the two rules agree, and that agreement is asserted because a
// divergence would not surface as an error -- it would surface as a wrong
// column, priced confidently. The SIBLING block is where they part company, and
// that is testDivergentColumnRules() below.
//---------------------------------------------------------------------------
void testColumnMapsAgree()
{
    std::cout << "-- column maps: on block 10058 the MPS rule and the .tbl rule agree\n";

    const std::string tbl = readFile(tblPath());
    const std::string mps = readFile(mpsPath());
    check(!tbl.empty(), "the fixture's compiled table was read from " + tblPath());
    check(!mps.empty(), "the fixture's compiled MPS was read from " + mpsPath());

    std::unordered_map<std::string, int> fn2col;
    std::unordered_map<int, std::string> col2fn;
    std::vector<std::string> abbrevByIndex;
    const pf_Status mapped =
        pf_LocalColumnMapsFromMps(tbl, mps, fn2col, col2fn, &abbrevByIndex);
    check(mapped.ok(), "the local column maps were built from the compiled artifacts");

    check(fn2col.size() == 2U,
          "the staged child unit declares 2 columns, got " + std::to_string(fn2col.size()));
    check(fn2col.count(kA1) == 1U, "the map carries PICK$10058$a1");
    check(fn2col.count(kA2) == 1U, "the map carries PICK$10058$a2");
    check(col2fn.size() == fn2col.size(), "the forward and reverse maps are the same size");

    for (std::unordered_map<std::string, int>::const_iterator it = fn2col.begin();
         it != fn2col.end(); ++it)
    {
        const std::unordered_map<int, std::string>::const_iterator back =
            col2fn.find(it->second);
        check(back != col2fn.end() && back->second == it->first,
              "the reverse map inverts the forward map at " + it->first);
    }

    std::unordered_map<std::string, int> byTbl;
    const pf_Status tblMapped = readColumnMapFromTbl(tbl, byTbl);
    check(tblMapped.ok(), "the mid's .tbl rule read the same table");
    check(byTbl.size() == fn2col.size(),
          "the two rules find the same number of columns");
    for (std::unordered_map<std::string, int>::const_iterator it = byTbl.begin();
         it != byTbl.end(); ++it)
    {
        const std::unordered_map<std::string, int>::const_iterator mine =
            fn2col.find(it->first);
        check(mine != fn2col.end() && mine->second == it->second,
              "the two column-index rules agree on " + it->first);
    }
}

//---------------------------------------------------------------------------
// 1b. THE COUNTEREXAMPLE -- and it is in this tree, not in a contrived model.
//
// A staged CHILD unit is the parent's stub narrowed to ONE child, so Zimpl
// keeps that child's ORIGINAL variable ordinals in the .tbl while writing a
// model that holds only its own columns. Block 10058 is the first child, so its
// ordinals happen to start at 0 and the two rules agree. Block 10048 is the
// SECOND child, and they part company:
//
//     10048.tbl              b1 -> 2      b2 -> 3
//     10048.mps COLUMNS      b1 -> 0      b2 -> 1     <- what CoinMpsIO loads
//
// Under the .tbl rule a local 10048 would stamp its prices onto columns 2 and 3
// of a two-column model and pack its answer under the wrong names -- a wrong
// column, not an error. This case is what makes "pf_LocalBlock_Setup uses ONE
// of the two rules, and it is the leaf's" a measured decision rather than a
// preference, and the all-local run of this fixture -- where 10048 IS priced in
// process and answers b1, b2, b1 exactly as it does remotely -- is the same
// fact end to end.
//---------------------------------------------------------------------------
void testDivergentColumnRules()
{
    std::cout << "-- column maps: on block 10048 the two rules DIVERGE, and the "
                 "MPS rule is the one the container agrees with\n";

    const std::string tbl = readFile(g_fixtureDir + "/10048.tbl");
    const std::string mps = readFile(g_fixtureDir + "/10048.mps");
    check(!tbl.empty() && !mps.empty(), "the sibling block's artifacts were read");

    std::unordered_map<std::string, int> byMps;
    std::unordered_map<int, std::string> col2fn;
    check(pf_LocalColumnMapsFromMps(tbl, mps, byMps, col2fn, nullptr).ok(),
          "the leaf's MPS rule read the sibling block");
    check(byMps.size() == 2U, "the sibling block declares 2 columns");
    check(byMps.count("PICK$10048$b1") == 1U && byMps["PICK$10048$b1"] == 0,
          "the MPS rule puts b1 at column 0");
    check(byMps.count("PICK$10048$b2") == 1U && byMps["PICK$10048$b2"] == 1,
          "the MPS rule puts b2 at column 1");

    std::unordered_map<std::string, int> byTbl;
    check(readColumnMapFromTbl(tbl, byTbl).ok(), "the mid's .tbl rule read the same table");
    check(byTbl.count("PICK$10048$b1") == 1U && byTbl["PICK$10048$b1"] == 2,
          "the .tbl rule puts b1 at column 2 -- the ordinal it had in the PARENT");
    check(byTbl["PICK$10048$b1"] != byMps["PICK$10048$b1"],
          "the two rules DISAGREE on this block, which is why there is a rule");

    // The container cross-check inside pf_LocalBlock_Setup() is what turns the
    // disagreement into a decision: it passes only for the rule that indexes
    // the model CoinMpsIO actually loaded.
    pf_LocalBlockModel model;
    const pf_Status built = pf_LocalBlock_Setup(
        tbl, mps, g_fixtureDir + "/10048.mps", "highs", 10048ULL, model);
    check(built.ok(),
          "the sibling block sets up under the MPS rule, cross-check and all");
    check(model.numCols == 2, "its container carries 2 columns");

    std::vector<std::pair<std::string, double> > entries;
    entries.push_back(std::make_pair(std::string("PICK$10048$b1"), 4.0));
    entries.push_back(std::make_pair(std::string("PICK$10048$b2"), 1.0));

    pfVar_ns::subprobSolutionVars column;
    pf_LocalPriceStats stats;
    check(pf_LocalBlock_Price(model, pricesOf(entries), column, stats).ok(),
          "the sibling block priced");
    check(soleName(column) == "PICK$10048$b2",
          "and it answers b2 under those prices, got " + soleName(column));
}

//---------------------------------------------------------------------------
// 2. SETUP over the staged unit.
//---------------------------------------------------------------------------
bool setUpModel(const std::string& engineName, pf_LocalBlockModel& model)
{
    const pf_Status status = pf_LocalBlock_Setup(
        readFile(tblPath()), readFile(mpsPath()), mpsPath(), engineName, 10058ULL, model);
    return status.ok();
}

void testSetup()
{
    std::cout << "-- setup: the staged child unit loads as an OsiClp MIP\n";

    pf_LocalBlockModel model;
    check(setUpModel("highs", model), "the local block set up with engine highs");
    check(model.numCols == 2, "the container carries 2 columns");
    check(model.integral, "the block is integral, so the MIP arm dispatches");
    check(model.blockId == 10058ULL, "the model carries its block id");
    check(model.engineName == "highs", "the model carries its engine");
}

//---------------------------------------------------------------------------
// 3. THE PRICING MATH -- A, B and C from the header.
//---------------------------------------------------------------------------
void testPricing(const char* engineName)
{
    std::cout << "-- pricing with " << engineName
              << ": the answer follows the PRICES, never the native objective\n";

    pf_LocalBlockModel model;
    if (!setUpModel(engineName, model))
    {
        check(false, std::string("the local block set up with engine ") + engineName);
        return;
    }

    {
        std::vector<std::pair<std::string, double> > entries;
        entries.push_back(std::make_pair(std::string(kA1), 1.0));
        entries.push_back(std::make_pair(std::string(kA2), 4.0));

        pfVar_ns::subprobSolutionVars column;
        pf_LocalPriceStats stats;
        const pf_Status priced =
            pf_LocalBlock_Price(model, pricesOf(entries), column, stats);
        check(priced.ok(), "case A priced");
        check(soleName(column) == kA1, "case A picks a1, got " + soleName(column));
        checkClose(soleValue(column), 1.0, "case A's column value");
        checkClose(stats.objective, 1.0, "case A's objective");
        check(stats.skippedNames == 0, "case A skipped no name");
    }

    {
        // THE ARGMIN FLIPS against case A, and it flips against the NATIVE
        // objective too: native costs (2, 5) would make a1 the cheaper of the
        // two here (2+3 = 5 against 5+1 = 6).
        std::vector<std::pair<std::string, double> > entries;
        entries.push_back(std::make_pair(std::string(kA1), 3.0));
        entries.push_back(std::make_pair(std::string(kA2), 1.0));

        pfVar_ns::subprobSolutionVars column;
        pf_LocalPriceStats stats;
        const pf_Status priced =
            pf_LocalBlock_Price(model, pricesOf(entries), column, stats);
        check(priced.ok(), "case B priced");
        check(soleName(column) == kA2,
              "case B picks a2 -- a1 would mean the native objective leaked; got "
                  + soleName(column));
        checkClose(soleValue(column), 1.0, "case B's column value");
        checkClose(stats.objective, 1.0, "case B's objective");
    }

    {
        // The shape the wire actually carries: buildReducedCostsForBlock()
        // sends NON-ZERO entries only, so a1 is not named at all and must be
        // priced at ZERO. With the native cost left in place a1 would cost 2
        // and a2 would cost 4, and this case would answer a1.
        std::vector<std::pair<std::string, double> > entries;
        entries.push_back(std::make_pair(std::string(kA2), -1.0));

        pfVar_ns::subprobSolutionVars column;
        pf_LocalPriceStats stats;
        const pf_Status priced =
            pf_LocalBlock_Price(model, pricesOf(entries), column, stats);
        check(priced.ok(), "case C priced");
        check(soleName(column) == kA2,
              "case C picks a2 -- an unnamed column must be priced at 0.0, not at "
              "its native cost; got " + soleName(column));
        checkClose(stats.objective, -1.0, "case C's objective");
    }
}

//---------------------------------------------------------------------------
// 4. THE UNMAPPABLE NAME IS SKIPPED, NOT FATAL -- the leaf's rule.
//
// The RMP nominates a block's columns BY NAME, and a master may legitimately
// declare a variable carrying this block's id that belongs to the MASTER:
// PATH_SELECTOR$<id> appears only in rmp_* rows, so the child's compiled model
// never contains the column. A block cannot price a column it does not have,
// and failing the round over one answers a question nobody asked.
//---------------------------------------------------------------------------
void testUnmappableNameIsSkipped()
{
    std::cout << "-- an unmappable reduced-cost name is skipped with a warning\n";

    pf_LocalBlockModel model;
    if (!setUpModel("highs", model))
    {
        check(false, "the local block set up with engine highs");
        return;
    }

    std::vector<std::pair<std::string, double> > entries;
    entries.push_back(std::make_pair(std::string("PATH_SELECTOR$10058"), 5.0));
    entries.push_back(std::make_pair(std::string(kA1), -1.0));

    pfVar_ns::subprobSolutionVars column;
    pf_LocalPriceStats stats;
    const pf_Status priced =
        pf_LocalBlock_Price(model, pricesOf(entries), column, stats);
    check(priced.ok(), "the round survived a name this block does not carry");
    check(stats.skippedNames == 1, "exactly one name was skipped");
    check(soleName(column) == kA1, "the rest of the vector was still priced");
}

//---------------------------------------------------------------------------
// 5. LOCAL AND REMOTE ARE THE SAME QUESTION -- two engines, one column.
//
// The invariant the whole feature rests on is that a block's column depends on
// the MODEL and the PRICES and on nothing else. The strongest thing this
// DDS-free target can say about it is that two different engines, over the same
// staged unit and the same vector, return the identical column -- so the answer
// is a property of the question rather than of who is asked.
//---------------------------------------------------------------------------
void testEnginesAgree()
{
    std::cout << "-- highs and cbc return the identical column for the same prices\n";

    pf_LocalBlockModel byHighs;
    pf_LocalBlockModel byCbc;
    if (!setUpModel("highs", byHighs) || !setUpModel("cbc", byCbc))
    {
        check(false, "both engines set up over the staged unit");
        return;
    }

    std::vector<std::pair<std::string, double> > entries;
    entries.push_back(std::make_pair(std::string(kA1), 3.0));
    entries.push_back(std::make_pair(std::string(kA2), 1.0));

    pfVar_ns::subprobSolutionVars highsColumn;
    pfVar_ns::subprobSolutionVars cbcColumn;
    pf_LocalPriceStats highsStats;
    pf_LocalPriceStats cbcStats;

    check(pf_LocalBlock_Price(byHighs, pricesOf(entries), highsColumn, highsStats).ok(),
          "highs priced the block");
    check(pf_LocalBlock_Price(byCbc, pricesOf(entries), cbcColumn, cbcStats).ok(),
          "cbc priced the block");

    check(highsColumn.varValues.size() == cbcColumn.varValues.size(),
          "the two engines returned columns of the same length");
    if (highsColumn.varValues.size() == cbcColumn.varValues.size())
    {
        for (std::size_t i = 0; i < highsColumn.varValues.size(); ++i)
        {
            check(highsColumn.varValues[i].fullName == cbcColumn.varValues[i].fullName,
                  "entry " + std::to_string(i) + " names the same column");
            check(highsColumn.varValues[i].id == cbcColumn.varValues[i].id,
                  "entry " + std::to_string(i) + " carries the same column index");
            checkClose(static_cast<double>(highsColumn.varValues[i].value.realValue),
                       static_cast<double>(cbcColumn.varValues[i].value.realValue),
                       "entry " + std::to_string(i) + " carries the same value");
        }
    }
    checkClose(cbcStats.objective, highsStats.objective,
               "the two engines agree on the priced objective");
}

//---------------------------------------------------------------------------
// 6. NO SYMPHONY -- THE SAFETY GATE, at the SOLVE SITE.
//
// The first two checks are the predicate. The third is the one that matters:
// a model that IS set up, handed the symphony name, must be refused BY THE
// SOLVE -- because that is the statement the design makes, and a gate that
// lived only in setup or only in validation would be a statement about callers
// instead.
//---------------------------------------------------------------------------
void testNoSymphony()
{
    std::cout << "-- symphony is refused at the SOLVE site, not only in validation\n";

    check(pf_LocalEngineIsSupported("highs"), "highs is in scope for a local block");
    check(pf_LocalEngineIsSupported("cbc"), "cbc is in scope for a local block");
    check(pf_LocalEngineIsSupported("clp"), "clp is in scope for a local block");
    check(!pf_LocalEngineIsSupported("symphony"), "symphony is NOT in scope");
    check(!pf_LocalEngineIsSupported("cuopt"), "cuopt is NOT in scope");
    check(!pf_LocalEngineIsSupported(""), "an unnamed engine is NOT in scope");

    {
        pf_LocalBlockModel refused;
        const pf_Status status = pf_LocalBlock_Setup(
            readFile(tblPath()), readFile(mpsPath()), mpsPath(), "symphony",
            10058ULL, refused);
        check(!status.ok(), "setup refuses a symphony local block");
        check(!refused.container,
              "a refused setup left no container standing -- nothing was built");
    }

    {
        pf_LocalBlockModel model;
        if (!setUpModel("highs", model))
        {
            check(false, "the local block set up with engine highs");
            return;
        }

        // The model is REAL and READY. Only the engine name is changed, which
        // is exactly the state a future caller could reach by trusting
        // validation alone.
        model.engineName = "symphony";

        std::vector<std::pair<std::string, double> > entries;
        entries.push_back(std::make_pair(std::string(kA1), 1.0));

        pfVar_ns::subprobSolutionVars column;
        pf_LocalPriceStats stats;
        const pf_Status priced =
            pf_LocalBlock_Price(model, pricesOf(entries), column, stats);
        check(!priced.ok(),
              "the in-process solve REFUSED symphony on a fully set-up model");
        check(column.varValues.empty(),
              "the refused solve produced no column");
    }
}

//---------------------------------------------------------------------------
// 7. THE ENGINE MUST MATCH THE MODEL'S INTEGRALITY CLASS.
//
// cbc prices a MIP, clp an LP, highs either. Integrality is a property of the
// COMPILED model and no document states it, so the check cannot live at
// validation -- it lives at setup and names the engine. The staged unit is
// integral, so clp is refused here and that refusal is the capture.
//---------------------------------------------------------------------------
void testEngineIntegralityClass()
{
    std::cout << "-- clp is refused on an integral local block, by capability\n";

    pf_LocalBlockModel refused;
    const pf_Status status = pf_LocalBlock_Setup(
        readFile(tblPath()), readFile(mpsPath()), mpsPath(), "clp", 10058ULL, refused);
    check(!status.ok(), "setup refuses clp on an integral block");
}

//---------------------------------------------------------------------------
// THE FAILURE HAND-OFF.
//
// WHAT IS BEING PROVED HERE, and why it is proved in a DDS-free unit rather
// than only by a lane. The claim is a NEGATIVE one: a local block
// that fails does NOT get a failure path of its own. It reaches the same
// converged pf_NoSolutionOutcome, carrying the same cause, that a REMOTE block
// of the same id reaches when it answers unusably -- and it is therefore
// governed by the identical row of the identical policy table. A negative claim
// is exactly the kind a lane run cannot settle: a lane shows what happened
// once, and what has to be shown is that nothing else is reachable.
//
// So: the INFEASIBLE model is built here (an == 3 row over two binaries, which
// no engine can satisfy and every engine can refute), priced through the real
// pf_LocalBlock_Price(), and the resulting stats are handed to the real
// hand-off. The outcome that comes back is then run through the REAL
// pf_ResolveNoSolution() -- the same function actionApplyMissingSubproblemPolicy()
// calls -- beside a remote reply_lost outcome, and the two must resolve alike
// under every policy.
//---------------------------------------------------------------------------

std::string infeasibleMpsText()
{
    // The staged unit's own bytes, with the one-choice row's RHS moved from 1
    // to 3. Two binaries cannot sum to three, so the block's own model has no
    // feasible point -- the `local_infeasible` case, reached without inventing
    // a model this fixture does not otherwise carry.
    std::string mps = readFile(mpsPath());
    const std::string rhsLine = "    RHS       sub000@0             1";
    const std::string::size_type at = mps.find(rhsLine);
    if (at == std::string::npos) return std::string();
    return mps.substr(0, at) + "    RHS       sub000@0             3"
         + mps.substr(at + rhsLine.size());
}

std::string tempMpsPath()
{
    const char* const tmp = std::getenv("TMPDIR");
    std::ostringstream path;
    path << (tmp != NULL && tmp[0] != '\0' ? tmp : "/tmp")
         << "/pf_LocalPricing_infeasible_" << static_cast<long>(::getpid()) << ".mps";
    return path.str();
}

void testLocalInfeasibleIsRefusedAndNamed()
{
    std::cout << "-- failure: an infeasible local block is refused, and the engine "
                 "names why\n";

    const std::string mps = infeasibleMpsText();
    check(!mps.empty(), "the infeasible variant was derived from the staged unit");
    if (mps.empty()) return;

    const std::string path = tempMpsPath();
    {
        std::ofstream out(path.c_str(), std::ios::binary);
        out << mps;
    }

    pf_LocalBlockModel model;
    const pf_Status built = pf_LocalBlock_Setup(
        readFile(tblPath()), mps, path, "highs", 10058ULL, model);
    check(built.ok(), "the infeasible unit still SETS UP -- infeasibility is a "
                      "property of the solve, not of the compile");
    if (!built.ok()) { std::remove(path.c_str()); return; }

    pfVar_ns::subprobSolutionVars column;
    pf_LocalPriceStats stats;
    const pf_Status priced = pf_LocalBlock_Price(
        model, pricesOf({ { kA1, 1.0 }, { kA2, 4.0 } }), column, stats);

    check(!priced.ok(), "pricing an infeasible local block FAILS rather than "
                        "returning a column");
    check(stats.engine == "highs", "the failed stats still name the engine");
    check(stats.termination == "primal_infeasible",
          "the engine's own termination is carried, unnormalized");
    check(column.varValues.empty(), "no column is packed from a failed solve");

    check(std::string(pf_LocalBlock_FailureReason(stats)) == "local_infeasible",
          "an infeasible model degrades as local_infeasible, not as a solve failure");

    std::remove(path.c_str());
}

void testFailureOutcomeIsTheRemoteOne()
{
    std::cout << "-- failure: the hand-off builds the SAME converged outcome a "
                 "remote failure builds\n";

    pf_LocalPriceStats stats;
    stats.engine = "highs";
    stats.termination = "primal_infeasible";
    stats.solveMs = 4.0;

    const pf_NoSolutionOutcome local =
        pf_LocalBlock_FailureOutcome(0, 10058ULL, 7UL, 3, stats);

    // THE CAUSE. ReportedFailure -- "the peer answered, but the answer is
    // unusable" -- and never ReplyTimeout, because nothing waited.
    check(local.cause == pf_NoSolutionCause::ReportedFailure,
          "a failed local price is a ReportedFailure");
    check(local.cause != pf_NoSolutionCause::ReplyTimeout,
          "a local block cannot produce a ReplyTimeout: there is no reply and no "
          "deadline");
    check(local.cause != pf_NoSolutionCause::WriteFailure,
          "a local block cannot produce a WriteFailure: nothing is written");
    check(local.cause != pf_NoSolutionCause::Paused
            && local.cause != pf_NoSolutionCause::Stopped,
          "a local block has no child process to pause or stop");

    check(std::string(pf_NoSolutionCauseToString(local.cause)) == "reported_failure",
          "the provenance spelling of the cause is the remote one, so a "
          "substituted local block's record reads identically");

    check(local.blockId == 0, "the block is carried");
    check(local.subprobServiceId == 10058ULL, "the block's id is carried");
    check(local.iterCount == 7UL, "the round's iteration is carried");
    check(local.round == 3, "the round is carried");
    check(local.waitedMilliseconds == 4LL,
          "waitedMilliseconds carries the SOLVE time when a solve ran");
    check(local.detail == "local_solve_failed:highs:primal_infeasible",
          "the detail names the engine and the engine's own status");

    // A failure that never reached the engine measures nothing, and says so.
    pf_LocalPriceStats never;
    never.engine = "cbc";
    const pf_NoSolutionOutcome unrun =
        pf_LocalBlock_FailureOutcome(1, 10048ULL, 2UL, 1, never);
    check(unrun.cause == pf_NoSolutionCause::ReportedFailure,
          "a refusal before the solve is still a ReportedFailure");
    check(unrun.waitedMilliseconds == -1LL,
          "a failure that never reached the engine reports NOT MEASURED, not 0 ms");
    check(unrun.detail == "local_solve_failed:cbc:not_solved",
          "the detail says the solve never ran");
    check(std::string(pf_LocalBlock_FailureReason(never)) == "local_solve_failed",
          "a non-infeasible failure degrades as local_solve_failed");
}

void testLocalFailureResolvesAsARemoteOneDoes()
{
    std::cout << "-- failure: every policy resolves a LOCAL failure exactly as it "
                 "resolves a REMOTE one\n";

    pf_LocalPriceStats stats;
    stats.engine = "highs";
    stats.termination = "primal_infeasible";
    stats.solveMs = 4.0;
    const pf_NoSolutionOutcome local =
        pf_LocalBlock_FailureOutcome(0, 10058ULL, 7UL, 3, stats);

    // The outcome pf_DecompApp's COLLECT loop builds for a remote block that
    // answered unusably (its `reply_lost` arm), transcribed field for field.
    pf_NoSolutionOutcome remote;
    remote.blockId = 0;
    remote.subprobServiceId = 10058ULL;
    remote.cause = pf_NoSolutionCause::ReportedFailure;
    remote.round = 3;
    remote.detail = "reply_lost";

    check(local.cause == remote.cause,
          "the local and remote outcomes carry the SAME cause, which is the whole "
          "of what the policy sees");

    const char* const policies[] = {
        "substitute", "abort", "retry", "retry:2:then=abort", "retry:2:then=substitute"
    };

    for (const char* const text : policies)
    {
        pf_MissingSubproblemPolicySpec spec;
        check(pf_MissingSubproblemPolicySpec::parse(text, spec),
              std::string("the policy '") + text + "' parses");

        const pf_NoSolutionResolution localResolution =
            pf_ResolveNoSolution(spec, local.cause);
        const pf_NoSolutionResolution remoteResolution =
            pf_ResolveNoSolution(spec, remote.cause);

        check(localResolution == remoteResolution,
              std::string("under policy '") + text
                  + "' a local failure resolves exactly as a remote one: "
                  + pf_NoSolutionResolutionToString(localResolution));
    }

    // THE CAUSE IS AN INPUT, NOT A BRANCH (ruling P1), and the single place it
    // can change an answer is retryAppliesTo(). Asserted here so the sentence
    // above is checked rather than believed: a local failure and a remote
    // reported failure share the one bit that matters, and both differ from a
    // write failure -- the only cause a re-publish can help.
    check(!pf_MissingSubproblemPolicySpec::retryAppliesTo(pf_NoSolutionCause::ReportedFailure),
          "retry does not apply to the cause a local failure carries");
    check(pf_MissingSubproblemPolicySpec::retryAppliesTo(pf_NoSolutionCause::WriteFailure),
          "retry applies to a write failure, which a local block cannot produce");

    check(!pf_MissingSubproblemPolicySpec::retryAppliesTo(pf_NoSolutionCause::ReportedFailure),
          "Retry does not apply to a local failure, for the reason it does not "
          "apply to a remote reported failure: re-asking gets the same answer");

    pf_MissingSubproblemPolicySpec abortSpec;
    check(pf_MissingSubproblemPolicySpec::parse("abort", abortSpec), "'abort' parses");
    check(pf_ResolveNoSolution(abortSpec, local.cause) == pf_NoSolutionResolution::Abort,
          "a local failure under abort ABORTS");

    pf_MissingSubproblemPolicySpec substituteSpec;
    check(pf_MissingSubproblemPolicySpec::parse("substitute", substituteSpec),
          "'substitute' parses");
    check(pf_ResolveNoSolution(substituteSpec, local.cause)
              == pf_NoSolutionResolution::Substitute,
          "a local failure under substitute SUBSTITUTES");
}

// A var's value is read through ONE function, and that function
// reads the union member the var's `type` names. Each arm is set the way the
// listeners set it -- the member the wire type names, nothing else -- and read
// back as a number. REAL is the control: it is the only arm the in-tree packers
// produce, and every read is right for it.
void testVarValueReadsTheActiveArm()
{
    std::cout << "\n-- varValue: the read follows the var's type\n";

    pfVar_ns::var real;
    real.type = pfVar_ns::varType::REAL;
    real.value.realValue = 2.5;
    checkClose(pf_VarValueToDouble(real), 2.5, "REAL 2.5 reads as 2.5 (the control)");

    pfVar_ns::var integer;
    integer.type = pfVar_ns::varType::INTEGER;
    integer.value.integerValue = 1;
    checkClose(pf_VarValueToDouble(integer), 1.0, "INTEGER 1 reads as 1.0");

    pfVar_ns::var negative;
    negative.type = pfVar_ns::varType::INTEGER;
    negative.value.integerValue = -3;
    checkClose(pf_VarValueToDouble(negative), -3.0, "INTEGER -3 reads as -3.0");

    pfVar_ns::var binaryOn;
    binaryOn.type = pfVar_ns::varType::BINARY;
    binaryOn.value.binaryValue = true;
    checkClose(pf_VarValueToDouble(binaryOn), 1.0, "BINARY true reads as 1.0");

    pfVar_ns::var binaryOff;
    binaryOff.type = pfVar_ns::varType::BINARY;
    binaryOff.value.binaryValue = false;
    checkClose(pf_VarValueToDouble(binaryOff), 0.0, "BINARY false reads as 0.0");
}

}  // namespace

//---------------------------------------------------------------------------
// THE ORIGIN IS A POINT.
//
// The staged unit's one row is `sum PICK == 1`, so its origin is infeasible;
// the variant below relaxes it to `<= 1` ("pick at most one"), the shape of the
// bh2 origin fixtures. Under positive prices on both columns the optimum is to
// pick NOTHING: x = (0, 0), objective 0. That answer is a POINT, and the
// block's reply carries it as ONE explicit zero entry on the lowest-indexed
// mapped column (pf_PackOrigin) -- not an empty column, which
// buildVarForBlock() would decline, and not a failure.
//---------------------------------------------------------------------------
std::string originFeasibleMpsText()
{
    std::string mps = readFile(mpsPath());
    const std::string rowLine = " E  sub000@0";
    const std::string::size_type at = mps.find(rowLine);
    if (at == std::string::npos) return std::string();
    return mps.substr(0, at) + " L  sub000@0" + mps.substr(at + rowLine.size());
}

void testOriginIsAPointOnALocalBlock(const char* engineName)
{
    std::cout << "-- an all-zero optimum on a local block (" << engineName
              << ") packs to the origin and is not a failure\n";

    const std::string mps = originFeasibleMpsText();
    check(!mps.empty(), "the origin-feasible variant was derived from the staged unit");
    if (mps.empty()) return;

    const char* const tmp = std::getenv("TMPDIR");
    std::ostringstream pathStream;
    pathStream << (tmp != NULL && tmp[0] != '\0' ? tmp : "/tmp")
               << "/pf_LocalPricing_origin_" << static_cast<long>(::getpid()) << ".mps";
    const std::string path = pathStream.str();
    {
        std::ofstream out(path.c_str(), std::ios::binary);
        out << mps;
    }

    pf_LocalBlockModel model;
    const pf_Status built = pf_LocalBlock_Setup(
        readFile(tblPath()), mps, path, engineName, 10058ULL, model);
    check(built.ok(), std::string("the origin-feasible unit sets up with ") + engineName);
    if (!built.ok()) { std::remove(path.c_str()); return; }

    {
        pfVar_ns::subprobSolutionVars column;
        pf_LocalPriceStats stats;
        const pf_Status priced = pf_LocalBlock_Price(
            model, pricesOf({ { kA1, 1.0 }, { kA2, 4.0 } }), column, stats);

        check(priced.ok(), "an all-zero optimum is a successful pricing solve, not a failure");
        check(stats.termination == "optimal", "the engine calls the origin optimal");
        checkClose(stats.objective, 0.0, "the origin costs 0 under the prices");
        check(column.varValues.size() == 1U,
              "the origin packs to exactly ONE entry, never to an empty column");
        check(soleName(column) == kA1,
              "the origin's entry names the lowest-indexed mapped column; got " + soleName(column));
        checkClose(soleValue(column), 0.0, "the origin's entry is an explicit zero");
        check(column.varValues.size() == 1U && column.varValues[0].id == 0ULL,
              "the origin's entry carries that column's index");
        check(stats.columns == 1, "stats.columns counts the entry that goes out");
    }

    {
        // CONTROL: a negative price on a2 still picks a2 alone -- the origin
        // rule touches an empty column only.
        pfVar_ns::subprobSolutionVars column;
        pf_LocalPriceStats stats;
        const pf_Status priced = pf_LocalBlock_Price(
            model, pricesOf({ { kA1, 1.0 }, { kA2, -1.0 } }), column, stats);
        check(priced.ok(), "the control priced");
        check(soleName(column) == kA2, "the control picks a2 alone; got " + soleName(column));
        checkClose(soleValue(column), 1.0, "the control's entry is a2 = 1");
    }

    std::remove(path.c_str());
}

void testPackOriginRules()
{
    std::cout << "-- pf_PackOrigin -- the origin gains one zero entry, a point "
                 "is untouched, no nameable column is not a point\n";

    {
        std::unordered_map<int, std::string> col2fn;
        col2fn[1] = "x$1";
        col2fn[2] = "x$2";
        pfVar_ns::subprobSolutionVars column;
        check(pf_PackOrigin(col2fn, 3, column), "an empty column with mapped columns packs");
        check(column.varValues.size() == 1U, "the origin is ONE entry");
        check(soleName(column) == "x$1",
              "the entry is the lowest-indexed MAPPED column (index 0 is unmapped); got "
                  + soleName(column));
        check(column.varValues.size() == 1U && column.varValues[0].id == 1ULL,
              "the entry carries index 1");
        checkClose(pf_VarValueToDouble(column.varValues[0]), 0.0, "the entry is zero");
    }
    {
        std::unordered_map<int, std::string> col2fn;
        col2fn[0] = "x$0";
        pfVar_ns::subprobSolutionVars column;
        pfVar_ns::var point;
        point.id = 0;
        point.fullName = "x$0";
        point.type = pfVar_ns::varType::REAL;
        point.value.realValue = 1.0;
        column.varValues.push_back(point);
        check(pf_PackOrigin(col2fn, 1, column), "a non-empty column is accepted as it is");
        check(column.varValues.size() == 1U && soleValue(column) == 1.0,
              "a non-empty column is left exactly as it was");
    }
    {
        std::unordered_map<int, std::string> col2fn;
        pfVar_ns::subprobSolutionVars column;
        check(!pf_PackOrigin(col2fn, 2, column),
              "a block with no mapped column has no origin to name: false, the caller's failure");
        check(column.varValues.empty(), "and nothing is packed");
        check(!pf_PackOrigin(col2fn, 0, column), "nor does a block with no column at all");
    }

    // THE MID'S RULE (a mid's origin is a column): keyed on the interface
    // names, the first by the set's order, carrying the mid's own index.
    {
        std::set<std::string> interfaceNames;
        interfaceNames.insert("use$y1");
        interfaceNames.insert("use$x1");
        std::unordered_map<std::string, int> fn2col;
        fn2col["use$x1"] = 7;
        pfVar_ns::subprobSolutionVars column;
        check(pf_PackOrigin(interfaceNames, fn2col, column),
              "a mid whose incumbent zeroes every interface column packs the origin");
        check(soleName(column) == "use$x1",
              "the mid's origin names the first interface column; got " + soleName(column));
        check(column.varValues.size() == 1U && column.varValues[0].id == 7ULL,
              "the mid's origin carries the mid's own index for that name");
        checkClose(soleValue(column), 0.0, "the mid's origin entry is zero");
    }
    {
        std::set<std::string> interfaceNames;
        std::unordered_map<std::string, int> fn2col;
        pfVar_ns::subprobSolutionVars column;
        check(!pf_PackOrigin(interfaceNames, fn2col, column),
              "a mid with no interface column has no point: false, the inner campaign's failure");
    }
}

//---------------------------------------------------------------------------
// ONE ZERO TOLERANCE. A packer testing `!= 0` exactly would turn a solver
// residue of 1e-13 on an integer column into a column entry at
// the master. pf_PackPricedColumn() is the local block's packer, and it drops
// by pfIsZero() -- DIP's UtilIsZero at 1e-8, the predicate the leaf's
// packers, the master's builder and the primal filter share.
//---------------------------------------------------------------------------
void testZeroToleranceDropsAResidue()
{
    std::cout << "-- xx044: a 1e-13 residue on an integer column is not a column entry\n";

    checkClose(PF_ZERO_TOLERANCE, 1.0e-8, "the one tolerance is UtilIsZero's default, 1e-8");
    check(pfIsZero(1.0e-13) && pfIsZero(-1.0e-13), "a 1e-13 residue is zero");
    check(pfIsZero(0.0), "zero is zero");
    check(!pfIsZero(1.0e-7) && !pfIsZero(1.0), "1e-7 and 1 are not");

    std::unordered_map<int, std::string> col2fn;
    col2fn[0] = kA1;
    col2fn[1] = kA2;

    {
        // a1 is binary; the engine left 1e-13 on it beside the real pick a2 = 1.
        const double solution[] = { 1.0e-13, 1.0 };
        pfVar_ns::subprobSolutionVars column;
        int unmapped = -7;
        check(pf_PackPricedColumn(solution, 2, col2fn, column, unmapped), "the residue case packs");
        check(unmapped == -1, "and names no unmapped column");
        check(soleName(column) == kA2,
              "the 1e-13 residue on a1 is DROPPED; only a2 is packed; got " + soleName(column));
        checkClose(soleValue(column), 1.0, "a2's value is carried exactly");
    }
    {
        // Nothing but residue: the point is the origin, and it is packed as one.
        const double solution[] = { 1.0e-13, -2.0e-13 };
        pfVar_ns::subprobSolutionVars column;
        int unmapped = -7;
        check(pf_PackPricedColumn(solution, 2, col2fn, column, unmapped),
              "an all-residue solution packs");
        check(soleName(column) == kA1 && soleValue(column) == 0.0,
              "and packs as the origin: one explicit zero on the first column");
    }
    {
        // A kept entry with no name is still refused, and named.
        std::unordered_map<int, std::string> partial;
        partial[0] = kA1;
        const double solution[] = { 0.0, 1.0 };
        pfVar_ns::subprobSolutionVars column;
        int unmapped = -7;
        check(!pf_PackPricedColumn(solution, 2, partial, column, unmapped)
                  && unmapped == 1,
              "a nonzero entry on an unmapped column is refused and names index 1");
    }
}

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::cout << "usage: pf_LocalPricing_Tests <fixture-dir>\n";
        return 2;
    }
    g_fixtureDir = argv[1];

    std::cout << "pf_LocalPricing_Tests -- fixture " << g_fixtureDir << "\n";

    testColumnMapsAgree();
    testDivergentColumnRules();
    testSetup();
    testPricing("highs");
    testPricing("cbc");
    testUnmappableNameIsSkipped();
    testEnginesAgree();
    testNoSymphony();
    testEngineIntegralityClass();
    testLocalInfeasibleIsRefusedAndNamed();
    testFailureOutcomeIsTheRemoteOne();
    testLocalFailureResolvesAsARemoteOneDoes();
    testVarValueReadsTheActiveArm();
    testPackOriginRules();
    testOriginIsAPointOnALocalBlock("highs");
    testOriginIsAPointOnALocalBlock("cbc");
    testZeroToleranceDropsAResidue();

    std::cout << "\n" << (g_failures == 0 ? "PASS" : "FAIL") << " -- " << g_checks
              << " checks, " << g_failures << " failure(s)\n";
    return g_failures == 0 ? 0 : 1;
}
