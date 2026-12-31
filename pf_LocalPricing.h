//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_LocalPricing -- the IN-PROCESS pricing core for a block designated
// placement.local.
//
// WHAT A LOCAL BLOCK IS. A child whose binding says `placement.local` is not
// bound to any subproblem service: its compiled unit travels to the PARENT's
// RMP_MODULE as pf.local.<id>.* attributes, the parent compiles it
// at cmd_SETUP, and the parent answers its own pricing request for that block
// on the DIP thread -- in the window it would otherwise spend blocked in
// pf_ReplyTable::waitForBlock() waiting for the REMOTE blocks. The column then
// enters DIP through the same buildVarForBlock() a remote reply enters through,
// so DIP cannot tell a local block from a remote one.
//
// WHY THIS IS ITS OWN DDS-FREE TRANSLATION UNIT -- pf_MidPricing's reason,
// restated because it is the same reason and it is the important one. The
// arithmetic that decides which column a block returns is the part that can
// return a WRONG answer rather than a failed one: a merely suboptimal column
// is still a well-formed column, the master will price it, and the campaign
// will converge confidently to the wrong number with every service reporting
// success. That arithmetic has to be checkable against a hand computation, and
// it cannot be if reaching it requires standing up a DDS constellation.
// So nothing here includes DDS, pf_DecompApp (which reaches the RMP manager and
// through it the generated wire types) or any service state: compiled artifacts
// in, a reduced-cost vector in, a column out.
// tests/unit/pf_LocalPricing_Tests.cpp is what that buys.
//
// THIS IS A RE-IMPLEMENTATION, NOT AN EXTRACTION. The leaf's pricing core (runSymphony(),
// pf_SubprobService_Solver_Manager.cpp) is WELDED to the leaf service:
// it reads a pf_Utilize_ReducedCosts mailbox, a pf_Subprob_Module whose header
// drags ACE/DDS, the value member m_OsiSymph, the objective copy m_OrigCoefs, the
// certification re-solve and three PF_PRICING_FORCE_* hooks. Lifting it means
// dragging DDS into the RMP's pricing path or parameterising six members and
// three test hooks. The ESSENTIAL steps are four and small, and they are what
// this file implements, over an OsiClp container instead of an OsiSym one:
//
//   1. zero EVERY objective coefficient                    (runSymphony())
//   2. stamp the arriving reduced costs by full name,
//      SKIPPING with a warning a name this block does not
//      hold -- the PATH_SELECTOR case                      (runSymphony())
//   3. dispatch on the model's own integrality to
//      solveMip / solveLp                                  (runSymphony())
//   4. read the primal and pack every non-zero as
//      { id = column, fullName, REAL, value } (symphonySolve(), runSubproblemSolve())
//
// ============================ NO SYMPHONY =================================
//
// THE ENGINE SET IS {highs, cbc, clp} AND IT IS ENFORCED HERE, AT THE SOLVE
// SITE, not only in document validation. Validation refuses a local binding
// that NAMES symphony (placement.local_engine_unsupported); this is the
// structural half of the same rule, and it exists because this code runs
// INSIDE THE RMP PROCESS, ON THE DIP THREAD. Three code facts decide it:
//
//   (1) SYMPHONY's adapter loads only through loadFromArgv into an
//       OsiSymSolverInterface whose environment the leaf keeps for the whole
//       process lifetime. A second such environment beside DIP, in DIP's own
//       process, is a lifetime this design does not take on.
//   (2) Its getObjCoefficients() returns a pointer into a cached column rim
//       that the first setObjCoeff() frees, so a pointer held across a
//       modifying call is a use-after-free; the leaf copies the objective
//       out (m_OrigCoefs) for that reason.
//   (3) It buys nothing: highs covers both the MIP and the LP case with no
//       container state, and over an OsiClp container cbc and clp are
//       first-class (pf_Engine_Cbc::solveMip() and pf_Engine_Clp::solveLp() both
//       dynamic_cast to OsiClpSolverInterface and refuse anything else --
//       which is why they answer `not_solved` at a leaf, whose container is
//       OsiSym, and why they are the Benders master's proven engines here).
//
// The container built by pf_LocalBlock_Setup() is therefore ALWAYS OsiClp, and
// pf_LocalBlock_Price() refuses an unsupported engine name before it constructs
// anything. Neither this file nor anything it calls names OsiSym.

#ifndef PF_LOCAL_PRICING_H
#define PF_LOCAL_PRICING_H

#include "pf_Error.h"
#include "pf_FailurePolicy.h"
#include "pf_Globals.h"

#include <coin/UtilMacros.h>

#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

class OsiSolverInterface;

/**
 * ONE local block's compiled model, built once per cmd_SETUP and reused for
 * every pricing round of the campaign.
 *
 * The container is an OsiClp loaded from the materialized <blockId>.mps -- the
 * same bytes the remote leaf would have loaded, because it is the same compile
 * unit (the master's unit carries a copy of the child's, not a recomputation).
 * Re-stamping the objective on it each round is exactly what the leaf does to
 * its own container; nothing else about it changes between rounds.
 */
struct pf_LocalBlockModel
{
    pf_LocalBlockModel();
    ~pf_LocalBlockModel();
    pf_LocalBlockModel(pf_LocalBlockModel&&) noexcept;
    pf_LocalBlockModel& operator=(pf_LocalBlockModel&&) noexcept;

    /// The document's placement.local.blockId -- which is also the id the
    /// models, subprobs.data and every report spell this block with.
    unsigned long long blockId = 0ULL;

    /// highs | cbc | clp. Never symphony; see the header comment.
    std::string engineName;

    /// The materialized <blockId>.mps. CoinMpsIO reads by path.
    std::string mpsPath;

    /// Full name -> column index, and back. Built by the LEAF's rule: the .tbl
    /// supplies abbrev -> full name, and the MPS COLUMNS section supplies the
    /// INDEX, in first-occurrence order. See pf_LocalColumnMapsFromMps().
    std::unordered_map<std::string, int> fn2col;
    std::unordered_map<int, std::string> col2fn;

    /// The OsiClp container. Owned.
    std::unique_ptr<OsiSolverInterface> container;

    int  numCols  = 0;
    /// container->getNumIntegers() > 0, asked of the MODEL and never of a
    /// document -- the price child's own rule.
    bool integral = false;
};

/** What one in-process solve did, for the PF_LOCAL_SOLVE marker. */
struct pf_LocalPriceStats
{
    std::string engine;
    std::string termination;
    double      solveMs   = 0.0;
    double      objective = 0.0;
    /// Reduced-cost names this block does not carry (the PATH_SELECTOR case).
    int         skippedNames = 0;
    int         columns   = 0;
};

/**
 * THE SAFETY GATE, as a predicate so that both the setup site and the solve
 * site ask the identical question and a reader can find the whole answer in one
 * place. TRUE for exactly highs, cbc and clp.
 */
bool pf_LocalEngineIsSupported(const std::string& engineName);

/**
 * Builds one local block's model from the artifacts of its compile.
 *
 * tblContents / mpsContents are the compile's own bytes (ruling ZD6: the
 * consumers read these, not the filesystem). mpsPath is where the caller
 * materialized the SAME bytes, because CoinMpsIO opens by path.
 *
 * Refuses, rather than guesses, when:
 *   - the engine is not one of the three (the gate above);
 *   - the engine cannot solve the model's own integrality class (cbc prices a
 *     MIP, clp an LP, highs either) -- a setup failure NAMING the engine,
 *     because integrality is a property of the compiled model and is not known
 *     until here;
 *   - the container's column order and the maps' column order disagree (see
 *     pf_LocalColumnMapsFromMps).
 */
pf_Status pf_LocalBlock_Setup(
    const std::string& tblContents,
    const std::string& mpsContents,
    const std::string& mpsPath,
    const std::string& engineName,
    unsigned long long blockId,
    pf_LocalBlockModel& out);

/**
 * Prices one local block: the four steps, over the model above.
 *
 * `prices` is the vector the parent built for THIS block with
 * pf_DecompApp::buildReducedCostsForBlock() -- the identical non-zero-only,
 * full-name-keyed vector it would have published to a remote leaf. `column` is
 * filled with exactly what a remote leaf would have replied: every non-zero
 * primal, keyed by full name, id = column index, type REAL.
 *
 * An empty column is NOT an error here: it is the leaf's `empty_reply`, and the
 * caller hands it to buildVarForBlock() which already declines it by name.
 */
pf_Status pf_LocalBlock_Price(
    pf_LocalBlockModel& model,
    const pfVar_ns::reducedCostVars& prices,
    pfVar_ns::subprobSolutionVars& column,
    pf_LocalPriceStats& stats);

//===========================================================================//
// THE FAILURE HAND-OFF.
//
// A LOCAL BLOCK'S FAILURE IS NOT A NEW KIND OF FAILURE, and these two functions
// exist to make that a compiled fact rather than a claim in a comment. A block
// that could not be priced this round is a block that produced no column this
// round, and this system already has exactly one answer to that: the converged
// pf_NoSolutionOutcome (ruling P1) that
// pf_RmpService_Solver_Manager::recordNoSolution() parks and
// actionApplyMissingSubproblemPolicy() resolves under the block's OWN policy --
// substitute, abort or retry, with the mid and resource rules applying
// unchanged. The local pass in pf_DecompApp::solveRelaxedAll() therefore builds
// its outcome HERE and hands it to that same entry point. There is no local
// failure path.
//
// THE CAUSE IS ReportedFailure, AND IT COULD NOT HONESTLY BE ANYTHING ELSE.
// pf_FailurePolicy.h's own words for that cause are "the peer answered, but the
// answer is unusable", and that is precisely what happens: the model is
// asked, it ran, and what came back cannot be priced. The three other price-path
// causes are all unreachable here and each for a structural reason:
//
//   ReplyTimeout   there is no reply and no deadline. The solve is a function
//                  call on the DIP thread; a call does not time out, there is
//                  no reply slot to arm, no watermark to compare, and
//                  therefore no stale-reply or deferral path either. A local
//                  block is never in publishedBlocks, so the collect loop --
//                  the ONLY site that raises ReplyTimeout for a price block --
//                  never iterates it.
//   WriteFailure   nothing is written. The request never leaves this process.
//   Paused/Stopped there is no child process to pause or stop; a HALT reaching
//                  this master is honoured at the round boundary as it always
//                  is.
//
// So a local block's causes are a STRICT SUBSET of a remote block's, and the
// subset is exactly {ReportedFailure} -- which is why routing it needs no new
// cause value, no new policy value and no new state-machine row. Note what
// follows for Retry: retryAppliesTo(ReportedFailure) is false, so a local block
// under `retry` falls through to its configured `then` policy with the existing
// WARNING said out loud, exactly as a remote reported failure does.
//
// AN EMPTY COLUMN IS NOT ROUTED HERE. It is `empty_reply` through
// buildVarForBlock(), which is where a remote empty reply is handled, and the
// caller reaches that function for a local column exactly as it does for a
// remote one.
//===========================================================================//

/**
 * The degradation reason for a failed local price: "local_infeasible" when the
 * engine proved the block's own model has no feasible point, "local_solve_failed"
 * otherwise (a refusal, a non-optimal termination, a setup that never ran).
 *
 * Two spellings rather than one because they are two different facts about the
 * document, and an operator reading degradedBlocks needs to tell them apart: an
 * infeasible block is a MODELLING error the author can correct, and a solve failure
 * is an OPERATIONAL one.
 */
const char* pf_LocalBlock_FailureReason(const pf_LocalPriceStats& stats);

/**
 * The converged outcome a failed local price hands to the EXISTING
 * missing-subproblem policy machinery. Filled here, in the DDS-free unit, so
 * that what the policy path receives is provable by a unit test rather than
 * only by a constellation.
 *
 * waitedMilliseconds carries the SOLVE time when a solve actually ran and -1 --
 * pf_NoSolutionOutcome's own spelling of "not measured" -- when it did not.
 * Writing 0 for a failure that never reached the engine would be a measurement
 * nobody took.
 */
pf_NoSolutionOutcome pf_LocalBlock_FailureOutcome(
    int blockNumber,
    unsigned long long subprobServiceId,
    unsigned long iterCount,
    int round,
    const pf_LocalPriceStats& stats);

/**
 * THE COLUMN MAPS, BY THE LEAF'S RULE -- and the reason there is a rule at all.
 *
 * Two column-index conventions exist in this tree. The leaf derives a column's
 * index from the MPS COLUMNS order, with its own comment saying the .tbl index
 * "is WRONG" for that purpose; readColumnMapFromTbl() (pf_MidPricing.cpp) uses
 * the .tbl index directly, and a mid's replies are correct at depth 6 with it
 * because a mid's inner model is compiled whole and its .tbl is dense from 0.
 *
 * THEY DO NOT ALWAYS AGREE, AND THE TREE HOLDS A MEASURED COUNTEREXAMPLE. A
 * staged CHILD unit is the parent's stub narrowed to one child, so
 * Zimpl keeps that child's ORIGINAL variable ordinals in the .tbl while writing
 * a model that holds only its own columns. On the lr/local_leaf fixture, block
 * 10058's unit agrees under both rules (a1 -> 0, a2 -> 1), and block 10048's
 * DIVERGES: its .tbl says b1 -> 2, b2 -> 3, while its MPS COLUMNS section --
 * and therefore the container CoinMpsIO loads -- says b1 -> 0, b2 -> 1. Under
 * the .tbl rule a local 10048 would stamp its prices onto columns that do not
 * exist and pack its answer under the wrong names.
 *
 * So this function implements the LEAF's rule -- the proven one for a
 * leaf-shaped block, which a local block is by the placement.local_role_invalid
 * validation -- and pf_LocalPricing_Tests pins BOTH halves of the measurement:
 * the agreement on 10058 and the divergence on 10048.
 *
 * abbrevByIndex, when non-null, receives the MPS abbreviation at each index; the
 * setup cross-checks it against CoinMpsIO's own column names so that the
 * container the engine solves and the map the objective is stamped through are
 * PROVED to share one indexing rather than assumed to.
 */
pf_Status pf_LocalColumnMapsFromMps(
    const std::string& tblContents,
    const std::string& mpsContents,
    std::unordered_map<std::string, int>& fn2col,
    std::unordered_map<int, std::string>& col2fn,
    std::vector<std::string>* abbrevByIndex = nullptr);

//===========================================================================//
// THE ONE ZERO TOLERANCE OF THE REPLY PATH.
//
// Every place a dense solution becomes a sparse reply, or a reply becomes a
// DIP column, drops an entry by THIS predicate: the leaf's two packers, the
// local block's packer, the master's builder (buildVarForBlock()) and its
// verifier twin (pfExtractPoint()), and the primal filter the results envelope
// reads (pf_RmpService_Solver_Manager.cpp). It is DIP's own UtilIsZero at its
// own default, 1e-8 -- the test DIP's fallback applies to the same solution
// when it builds a column itself (DecompAlgo.cpp, TolZero). A packer testing
// `!= 0` exactly would turn a 1e-13 solver residue on an integer column into
// a column entry at the master, which the primal filter would then hide.
//===========================================================================//
constexpr double PF_ZERO_TOLERANCE = 1.0e-8;

inline bool pfIsZero(double value)
{
    return UtilIsZero(value, PF_ZERO_TOLERANCE);
}

/**
 * The local block's packer, factored so the rule can be driven by a unit test
 * on a hand-built solution: every entry that is not pfIsZero() is packed under
 * its mapped name, in index order, and an all-zero solution packs to the
 * origin (pf_PackOrigin, below). Returns false with *unmappedColumn set to the
 * index when a kept entry has no name, and false with -1 when there is no
 * column to name at all.
 */
bool pf_PackPricedColumn(
    const double* solution,
    int numCols,
    const std::unordered_map<int, std::string>& col2fn,
    pfVar_ns::subprobSolutionVars& column,
    int& unmappedColumn);

//===========================================================================//
// THE ORIGIN IS A POINT.
//
// A pricing solve whose optimum is x = 0 ("choose nothing") has an answer:
// the origin, cost 0. Every packer keeps nonzero entries only, so that answer
// would pack to an EMPTY vector, which both ends read as failure -- the leaf
// would publish solver.invalid_result, the master would record empty_reply and
// decline the block, and DIP would price its own copy of it (at a mid's
// parent, the stub F'[k], which must stay out of the answer).
//
// THE REPRESENTATION: the origin travels as ONE EXPLICIT ZERO ENTRY,
// naming a real column of the block, so a reply is never empty because its
// point is. It is the shape the price face of a Benders mid has always sent
// (runMidBendersCampaign(): "A declared interface column the incumbent does not
// mention is zero, not missing"), and every consumer drops a zero before it
// maps a name: buildVarForBlock() forms the empty-support DecompVar_Point that
// DIP's own fallback forms for the same point (DecompAlgo.cpp, `ind`/`els`
// filled only for !UtilIsZero), and pfExtractPoint() returns "no proposal"
// for it exactly as for an empty vector.
//
// WHY NOT AN EMPTY VECTOR MEANING THE ORIGIN. DIP would accept it --
// the column is the one its own fallback builds -- but an empty vector is also
// what PF_PRICING_FORCE_FALSE_EMPTY manufactures, a claim that must
// reach the master WITHOUT a point: the fixture that hook lies on has
// `sum PICK == 1` in every block, so with an empty origin its lie would enter
// the master as an INFEASIBLE column, and the hook would stop being
// one-directional (speculative_farming.md s8). With the explicit zero, an
// empty vector is that hook's alone.
//
// Each returns false ONLY when the block has no column to name, which is not
// a point and is the caller's failure to report.
//===========================================================================//

/**
 * The leaf's and the local block's rule: an empty packed column after a solve
 * gains one zero entry on the LOWEST-indexed mapped column. A non-empty column
 * is left exactly as it is.
 */
inline bool pf_PackOrigin(
    const std::unordered_map<int, std::string>& col2fn,
    int numCols,
    pfVar_ns::subprobSolutionVars& column)
{
    if (!column.varValues.empty()) return true;
    for (int column_idx = 0; column_idx < numCols; ++column_idx)
    {
        const std::unordered_map<int, std::string>::const_iterator named =
            col2fn.find(column_idx);
        if (named == col2fn.end()) continue;

        pfVar_ns::var origin;
        origin.id = static_cast<unsigned long long>(column_idx);
        origin.fullName = named->second;
        origin.type = pfVar_ns::varType::REAL;
        origin.value.realValue = 0.0;
        column.varValues.push_back(origin);
        return true;
    }
    return false;
}

/**
 * A price-directed mid's rule: its column is keyed on its INTERFACE names, so
 * an empty upward column gains one zero entry on the first interface name (the
 * set's order), with the id the mid's own map gives it -- the id the mid's
 * nonzero entries carry.
 */
inline bool pf_PackOrigin(
    const std::set<std::string>& interfaceNames,
    const std::unordered_map<std::string, int>& fn2col,
    pfVar_ns::subprobSolutionVars& column)
{
    if (!column.varValues.empty()) return true;
    if (interfaceNames.empty()) return false;

    const std::string& name = *interfaceNames.begin();
    pfVar_ns::var origin;
    origin.id = 0;
    const std::unordered_map<std::string, int>::const_iterator fn2col_it = fn2col.find(name);
    if (fn2col_it != fn2col.end()) origin.id = static_cast<unsigned long long>(fn2col_it->second);
    origin.fullName = name;
    origin.type = pfVar_ns::varType::REAL;
    origin.value.realValue = 0.0;
    column.varValues.push_back(origin);
    return true;
}

#endif  // PF_LOCAL_PRICING_H
