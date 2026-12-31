//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_LocalPricing -- see pf_LocalPricing.h for what this is, why it is its own
// DDS-free translation unit, why it is a re-implementation rather than an
// extraction, and why SYMPHONY cannot reach it.

#include "pf_LocalPricing.h"

#include "pf_SolverEngine.h"
#include "pf_VarValue.h"

#include <coin/CoinMpsIO.hpp>
#include <coin/OsiSolverInterface.hpp>

#include <cstdlib>
#include <sstream>

namespace
{

// pf_MidPricing.cpp's helper, verbatim in shape: pf_Status carries a pf_Error,
// and the PF_RETURN_ERROR* macros log the structured record and return whatever
// they are handed. Building the returned error here keeps the two consistent.
pf_Error makeError(
    pf_ErrorCategory category,
    const char* code,
    std::string message,
    pf_ErrorContext context = {})
{
    pf_Error error;
    error.severity = pf_ErrorSeverity::Error;
    error.category = category;
    error.code = code ? code : pf_ErrorCodes::GeneralFailure;
    error.message = std::move(message);
    error.context = std::move(context);
    return error;
}

// The Zimpl table quotes full names. The leaf unwraps them at
// pf_SubprobService_Solver_Manager::setupSubprob() and the mid in
// pf_MidPricing.cpp; this is the same rule, kept identical on purpose so that a
// name which matches at a leaf matches here. A name that opens with a quote and
// does not close with one is a parse failure rather than a silent strip: it
// means the table or the arriving vector is malformed, and guessing would map
// the wrong column.
bool unwrapQuoted(const std::string& input, std::string& output, std::string& why)
{
    output = input;
    if (output.empty())
    {
        why = "the name is empty";
        return false;
    }
    if (output.front() != '"')
    {
        return true;
    }
    if (output.size() < 2U || output.back() != '"')
    {
        why = "the name begins with a quote mark but does not end with one";
        return false;
    }
    output = output.substr(1, output.size() - 2U);
    return true;
}

}  // namespace

//===========================================================================//
// pf_LocalBlockModel -- the four members that cannot be defaulted in the
// header, because the header holds an INCOMPLETE OsiSolverInterface on purpose
// (see pf_LocalPricing.h: nothing outside this file needs COIN-OR to name a
// local block).
//===========================================================================//

pf_LocalBlockModel::pf_LocalBlockModel() = default;
pf_LocalBlockModel::~pf_LocalBlockModel() = default;
pf_LocalBlockModel::pf_LocalBlockModel(pf_LocalBlockModel&&) noexcept = default;
pf_LocalBlockModel& pf_LocalBlockModel::operator=(pf_LocalBlockModel&&) noexcept = default;

//===========================================================================//
// THE SAFETY GATE.
//
// One predicate, asked twice: once at setup, once at the solve site. It is a
// closed list rather than a capability query because what excludes SYMPHONY is
// not a missing capability -- symphony can price, and does at every remote leaf
// in this tree -- but the three facts in the header: its argv-only loading, its
// process-lifetime environment, and the use-after-free hazard of its
// container's cached objective pointer. No
// capability bit says any of that, so the rule is stated as the list it is, in
// one place, with its reason attached.
//===========================================================================//
bool pf_LocalEngineIsSupported(const std::string& engineName)
{
    return engineName == "highs" || engineName == "cbc" || engineName == "clp";
}

//===========================================================================//
// THE COLUMN MAPS -- the leaf's rule. See the header for why there are two
// rules in this tree and why this is the one a local block follows.
//===========================================================================//
pf_Status pf_LocalColumnMapsFromMps(
    const std::string& tblContents,
    const std::string& mpsContents,
    std::unordered_map<std::string, int>& fn2col,
    std::unordered_map<int, std::string>& col2fn,
    std::vector<std::string>* abbrevByIndex)
{
    fn2col.clear();
    col2fn.clear();
    if (abbrevByIndex != nullptr) abbrevByIndex->clear();

    if (tblContents.empty())
    {
        PF_RETURN_ERROR(
            pf_Status::failure(makeError(
                pf_ErrorCategory::Data,
                pf_ErrorCodes::InvalidData,
                "A local block's compiled table is empty.")),
            pf_ErrorCategory::Data,
            pf_ErrorCodes::InvalidData,
            "A local block's compiled table is empty.");
    }
    if (mpsContents.empty())
    {
        PF_RETURN_ERROR(
            pf_Status::failure(makeError(
                pf_ErrorCategory::Data,
                pf_ErrorCodes::InvalidData,
                "A local block's compiled MPS is empty.")),
            pf_ErrorCategory::Data,
            pf_ErrorCodes::InvalidData,
            "A local block's compiled MPS is empty.");
    }

    // --- half one: abbrev -> full name, out of the .tbl -------------------
    std::unordered_map<std::string, std::string> abbr2fn;
    {
        std::istringstream tbl(tblContents);
        std::string line;
        while (std::getline(tbl, line))
        {
            // zimpl <kind> <index> <abbrev> "<fullName>"
            std::istringstream fields(line);
            std::string tag, kind, index, abbrev, fullName;
            if (!(fields >> tag >> kind >> index >> abbrev >> fullName)) continue;
            if (kind != "v") continue;

            std::string unwrapped;
            std::string why;
            if (!unwrapQuoted(fullName, unwrapped, why))
            {
                PF_RETURN_ERROR_NATIVE(
                    pf_Status::failure(makeError(
                        pf_ErrorCategory::Data,
                        pf_ErrorCodes::ParseFailed,
                        "A decision-variable name in a local block's table could not be unwrapped.")),
                    pf_ErrorCategory::Data,
                    pf_ErrorCodes::ParseFailed,
                    "variable_full_name=" << fullName << "; reason=" << why,
                    "A decision-variable name in a local block's table could not be unwrapped.");
            }
            abbr2fn[abbrev] = unwrapped;
        }
    }

    if (abbr2fn.empty())
    {
        PF_RETURN_ERROR(
            pf_Status::failure(makeError(
                pf_ErrorCategory::Data,
                pf_ErrorCodes::InvalidData,
                "A local block's table declared no decision variables.")),
            pf_ErrorCategory::Data,
            pf_ErrorCodes::InvalidData,
            "A local block's table declared no decision variables.");
    }

    // --- half two: the INDEX, out of the MPS COLUMNS section --------------
    //
    // First occurrence wins, MARKER lines are skipped, and the walk stops at
    // RHS. This is the leaf's loop (pf_SubprobService_Solver_Manager.cpp:
    // 1745-1852), and its rule -- "the order of vars in redCostX is the same as
    // in the MPS file, and each var may be duplicated depending on how many
    // constraints it appears in, so only the first occurrence counts" -- is the
    // rule the container's own column order follows too, which is what makes
    // the cross-check in pf_LocalBlock_Setup() an equality rather than a hope.
    std::istringstream mps(mpsContents);
    std::string line;
    while (std::getline(mps, line))
    {
        if (line == "COLUMNS") break;
    }

    int indexCounter = 0;
    std::string curAbbrev;
    while (std::getline(mps, line))
    {
        if (line == "RHS") break;

        std::istringstream fields(line);
        std::string abbrev, rowName, coefficient;
        if (!(fields >> abbrev)) continue;
        fields >> rowName >> coefficient;

        if (abbrev == curAbbrev || rowName == "'MARKER'") continue;

        curAbbrev = abbrev;

        const std::unordered_map<std::string, std::string>::const_iterator found =
            abbr2fn.find(abbrev);
        if (found == abbr2fn.end())
        {
            PF_RETURN_ERROR_NATIVE(
                pf_Status::failure(makeError(
                    pf_ErrorCategory::Data,
                    pf_ErrorCodes::MappingFailed,
                    "An abbreviated decision variable in a local block's MPS is not "
                    "associated with a full variable name.")),
                pf_ErrorCategory::Data,
                pf_ErrorCodes::MappingFailed,
                "abbreviated_name=" << abbrev,
                "An abbreviated decision variable in a local block's MPS is not "
                "associated with a full variable name.");
        }

        fn2col[found->second] = indexCounter;
        col2fn[indexCounter] = found->second;
        if (abbrevByIndex != nullptr) abbrevByIndex->push_back(abbrev);
        indexCounter++;
    }

    if (indexCounter == 0)
    {
        PF_RETURN_ERROR(
            pf_Status::failure(makeError(
                pf_ErrorCategory::Data,
                pf_ErrorCodes::InvalidData,
                "A local block's MPS declared no columns.")),
            pf_ErrorCategory::Data,
            pf_ErrorCodes::InvalidData,
            "A local block's MPS declared no columns.");
    }

    return pf_Status::success();
}

//===========================================================================//
// SETUP -- once per cmd_SETUP, per local block.
//===========================================================================//
pf_Status pf_LocalBlock_Setup(
    const std::string& tblContents,
    const std::string& mpsContents,
    const std::string& mpsPath,
    const std::string& engineName,
    unsigned long long blockId,
    pf_LocalBlockModel& out)
{
    out = pf_LocalBlockModel();
    out.blockId = blockId;
    out.engineName = engineName;
    out.mpsPath = mpsPath;

    // THE GATE, first, before anything is built. A refused engine must not
    // leave a half-built container behind, and the reason for the refusal must
    // name the engine that is asked for.
    if (!pf_LocalEngineIsSupported(engineName))
    {
        PF_RETURN_ERROR_NATIVE(
            pf_Status::failure(makeError(
                pf_ErrorCategory::Solver,
                pf_ErrorCodes::UnsupportedOperation,
                "A local block's solve engine must be highs, cbc or clp.")),
            pf_ErrorCategory::Solver,
            pf_ErrorCodes::UnsupportedOperation,
            "block_id=" << blockId << "; engine=" << engineName,
            "A block designated placement.local is priced INSIDE the master's "
            "process on the DIP thread, where only highs, cbc and clp are "
            "permitted; symphony in particular is excluded in v1 because its "
            "adapter loads only through loadFromArgv into a process-lifetime "
            "OsiSym environment whose cached objective pointer is defect "
            "C0-002.");
    }

    if (mpsPath.empty())
    {
        PF_RETURN_ERROR_NATIVE(
            pf_Status::failure(makeError(
                pf_ErrorCategory::FileSystem,
                pf_ErrorCodes::FileOpenFailed,
                "A local block has no materialized model to load.")),
            pf_ErrorCategory::FileSystem,
            pf_ErrorCodes::FileOpenFailed,
            "block_id=" << blockId,
            "A local block has no materialized model to load.");
    }

    const pf_Status mapped =
        pf_LocalColumnMapsFromMps(tblContents, mpsContents, out.fn2col, out.col2fn,
                                  nullptr);
    if (!mapped) return mapped;

    // Rebuilt WITH the abbreviations this time, for the cross-check below. The
    // second call costs two string scans of a model the process just compiled
    // and buys the one guarantee this file most needs: that the index the
    // objective is stamped through is the index the engine solves.
    std::vector<std::string> abbrevByIndex;
    {
        std::unordered_map<std::string, int> ignoredFn2Col;
        std::unordered_map<int, std::string> ignoredCol2Fn;
        const pf_Status again = pf_LocalColumnMapsFromMps(
            tblContents, mpsContents, ignoredFn2Col, ignoredCol2Fn, &abbrevByIndex);
        if (!again) return again;
    }

    // --- the container -----------------------------------------------------
    //
    // ALWAYS OsiClp, and the Benders master's exact recipe: the clp engine's
    // createOsi(true) (name discipline 1, so the file's own names survive), and
    // CoinMpsIO rather than OsiSolverInterface::readMps() because Osi's forward
    // does not carry column names through every implementation.
    const std::unique_ptr<pf_SolverEngineBackend> container =
        pf_SolverEngineRegistry::create("clp");
    if (!container)
    {
        PF_RETURN_ERROR(
            pf_Status::failure(makeError(
                pf_ErrorCategory::Solver,
                pf_ErrorCodes::LookupFailed,
                "The 'clp' solver engine is not registered, so a local block's "
                "container cannot be built.")),
            pf_ErrorCategory::Solver,
            pf_ErrorCodes::LookupFailed,
            "The 'clp' solver engine is not registered, so a local block's "
            "container cannot be built.");
    }

    out.container.reset(container->createOsi(true));
    if (!out.container)
    {
        PF_RETURN_ERROR_NATIVE(
            pf_Status::failure(makeError(
                pf_ErrorCategory::Solver,
                pf_ErrorCodes::SolverFailed,
                "A local block's solver container could not be created.")),
            pf_ErrorCategory::Solver,
            pf_ErrorCodes::SolverFailed,
            "block_id=" << blockId,
            "A local block's solver container could not be created.");
    }

    CoinMpsIO mps;
    mps.messageHandler()->setLogLevel(0);
    if (mps.readMps(mpsPath.c_str(), "") != 0)
    {
        PF_RETURN_ERROR_NATIVE(
            pf_Status::failure(makeError(
                pf_ErrorCategory::Compile,
                pf_ErrorCodes::ParseFailed,
                "A local block's compiled model could not be read.")),
            pf_ErrorCategory::Compile,
            pf_ErrorCodes::ParseFailed,
            "block_id=" << blockId << "; path=" << mpsPath,
            "A local block's compiled model could not be read.");
    }

    const pf_Status loaded = container->loadFromMps(*out.container, mps);
    if (!loaded) return loaded;

    // Integrality as the FILE declared it -- loadFromMps does not carry it, and
    // the Benders master restores it the same way for the same reason: a model
    // whose binaries came back continuous is a different model.
    for (int column = 0; column < mps.getNumCols(); ++column)
    {
        if (mps.isInteger(column)) out.container->setInteger(column);
    }

    out.numCols = out.container->getNumCols();
    out.integral = (out.container->getNumIntegers() > 0);

    // --- THE CROSS-CHECK ---------------------------------------------------
    //
    // The maps above index by the MPS COLUMNS scan; the engine indexes by
    // whatever CoinMpsIO loaded. They are the same file and therefore the same
    // order -- but "therefore" is exactly the word that produces a wrong column
    // rather than an error when it turns out to be false, so it is asserted
    // instead of assumed. A disagreement here is a setup failure that names the
    // column, not a campaign that prices the wrong variable.
    if (static_cast<std::size_t>(out.numCols) != abbrevByIndex.size())
    {
        PF_RETURN_ERROR_NATIVE(
            pf_Status::failure(makeError(
                pf_ErrorCategory::Data,
                pf_ErrorCodes::MappingFailed,
                "A local block's column map and its loaded container disagree on "
                "how many columns the model has.")),
            pf_ErrorCategory::Data,
            pf_ErrorCodes::MappingFailed,
            "block_id=" << blockId << "; container_columns=" << out.numCols
                << "; mapped_columns=" << abbrevByIndex.size(),
            "A local block's column map and its loaded container disagree on how "
            "many columns the model has.");
    }
    for (int column = 0; column < out.numCols; ++column)
    {
        const char* const loadedName = mps.columnName(column);
        const std::string spelling = (loadedName != NULL) ? loadedName : "";
        if (spelling != abbrevByIndex[static_cast<std::size_t>(column)])
        {
            PF_RETURN_ERROR_NATIVE(
                pf_Status::failure(makeError(
                    pf_ErrorCategory::Data,
                    pf_ErrorCodes::MappingFailed,
                    "A local block's column map and its loaded container disagree "
                    "on a column's identity.")),
                pf_ErrorCategory::Data,
                pf_ErrorCodes::MappingFailed,
                "block_id=" << blockId << "; column=" << column
                    << "; container_name=" << spelling
                    << "; mapped_name=" << abbrevByIndex[static_cast<std::size_t>(column)],
                "A local block's column map and its loaded container disagree on a "
                "column's identity.");
        }
    }

    // --- the engine can actually solve THIS model --------------------------
    //
    // Asked here and not at validation, because integrality is a property of
    // the COMPILED model and no document states it. cbc prices a MIP, clp an
    // LP, highs either -- read off caps() rather than off the engine's name.
    const std::unique_ptr<pf_SolverEngineBackend> engine =
        pf_SolverEngineRegistry::create(engineName);
    if (!engine)
    {
        PF_RETURN_ERROR_NATIVE(
            pf_Status::failure(makeError(
                pf_ErrorCategory::Solver,
                pf_ErrorCodes::LookupFailed,
                "The solver engine named by a local binding is not registered.")),
            pf_ErrorCategory::Solver,
            pf_ErrorCodes::LookupFailed,
            "block_id=" << blockId << "; engine=" << engineName,
            "The solver engine named by a local binding is not registered.");
    }
    const pf_EngineCaps caps = engine->caps();
    if ((out.integral && !caps.mip) || (!out.integral && !caps.lp))
    {
        PF_RETURN_ERROR_NATIVE(
            pf_Status::failure(makeError(
                pf_ErrorCategory::Solver,
                pf_ErrorCodes::UnsupportedOperation,
                "The engine named by a local binding cannot solve that block's "
                "integrality class.")),
            pf_ErrorCategory::Solver,
            pf_ErrorCodes::UnsupportedOperation,
            "block_id=" << blockId << "; engine=" << engineName
                << "; model=" << (out.integral ? "mip" : "lp")
                << "; caps_mip=" << caps.mip << "; caps_lp=" << caps.lp,
            "The engine named by a local binding cannot solve that block's "
            "integrality class: cbc prices a MIP, clp an LP, highs either.");
    }

    return pf_Status::success();
}

//===========================================================================//
// PRICE -- the four steps.
//===========================================================================//
pf_Status pf_LocalBlock_Price(
    pf_LocalBlockModel& model,
    const pfVar_ns::reducedCostVars& prices,
    pfVar_ns::subprobSolutionVars& column,
    pf_LocalPriceStats& stats)
{
    column.varValues.clear();
    stats = pf_LocalPriceStats();
    stats.engine = model.engineName;

    if (!model.container)
    {
        PF_RETURN_ERROR_NATIVE(
            pf_Status::failure(makeError(
                pf_ErrorCategory::State,
                pf_ErrorCodes::InvalidState,
                "A local block was asked to price before its model was set up.")),
            pf_ErrorCategory::State,
            pf_ErrorCodes::InvalidState,
            "block_id=" << model.blockId,
            "A local block was asked to price before its model was set up.");
    }

    // THE SAFETY GATE, AT THE SOLVE SITE.
    //
    // Asked again here, and not only at setup, because THIS is the statement
    // the design has to be able to make: no path through this function can
    // construct a SYMPHONY environment inside the RMP process. A gate that
    // lived only at setup would be a claim about how the setup is called; a
    // gate here is a property of the solve.
    if (!pf_LocalEngineIsSupported(model.engineName))
    {
        PF_RETURN_ERROR_NATIVE(
            pf_Status::failure(makeError(
                pf_ErrorCategory::Solver,
                pf_ErrorCodes::UnsupportedOperation,
                "A local block's in-process solve refuses any engine but highs, "
                "cbc or clp.")),
            pf_ErrorCategory::Solver,
            pf_ErrorCodes::UnsupportedOperation,
            "block_id=" << model.blockId << "; engine=" << model.engineName,
            "A local block's in-process solve refuses any engine but highs, cbc "
            "or clp: it runs on the DIP thread inside the master's own process, "
            "and a second OsiSym environment beside DIP is not a lifetime this "
            "build takes on (defect C0-002).");
    }

    // --- step 1: zero EVERY objective coefficient -------------------------
    //
    // The ruling, not a default. The interface set is whatever the parent sent,
    // because the parent's stub is what declares it; leaving the model's own
    // compiled costs in place on the other columns would price this block's
    // NATIVE objective as well and return a column that is wrong rather than
    // merely suboptimal. pf_LocalPricing_Tests carries a fixture whose native
    // objective is non-zero precisely so that skipping this changes the answer
    // instead of hiding.
    for (int column_idx = 0; column_idx < model.numCols; ++column_idx)
    {
        model.container->setObjCoeff(column_idx, 0.0);
    }

    // --- step 2: stamp the arriving reduced costs by full name -------------
    for (std::size_t price_idx = 0; price_idx < prices.varValues.size(); ++price_idx)
    {
        const pfVar_ns::var& price = prices.varValues[price_idx];

        std::string fullName;
        std::string why;
        if (!unwrapQuoted(price.fullName, fullName, why))
        {
            PF_RETURN_ERROR_NATIVE(
                pf_Status::failure(makeError(
                    pf_ErrorCategory::Data,
                    pf_ErrorCodes::ParseFailed,
                    "A reduced-cost entry's decision-variable full name could not "
                    "be unwrapped.")),
                pf_ErrorCategory::Data,
                pf_ErrorCodes::ParseFailed,
                "block_id=" << model.blockId
                    << "; variable_full_name=" << price.fullName
                    << "; reason=" << why,
                "A reduced-cost entry's decision-variable full name could not be "
                "unwrapped.");
        }

        const std::unordered_map<std::string, int>::const_iterator found =
            model.fn2col.find(fullName);
        if (found == model.fn2col.end())
        {
            // SKIPPED, NOT FATAL -- the leaf's rule, and
            // for the leaf's reason. The RMP nominates a block's columns BY
            // NAME, and a master model may legitimately declare a variable that
            // carries this block's id and yet belongs to the MASTER:
            // PATH_SELECTOR$<id> appears only in rmp_* rows, so this block's
            // compiled model does not contain the column at all. A block cannot
            // price a column it does not have, and refusing the whole round
            // because of one answers a question nobody asked.
            //
            // A WARNING rather than silence, because the other cause of an
            // unmappable name is a genuine model divergence between parent and
            // child, and that must stay visible. The name is named.
            ++stats.skippedNames;
            PF_LOG_WARNING_NATIVE(
                pf_ErrorCategory::Data,
                pf_ErrorCodes::MappingFailed,
                "block_id=" << model.blockId
                    << "; variable_full_name=" << price.fullName
                    << "; known_column_count=" << model.fn2col.size(),
                "A reduced-cost variable is not a column of this local block's "
                "model, so it was not priced.");
            continue;
        }

        model.container->setObjCoeff(
            found->second, pf_VarValueToDouble(price));
    }

    // --- step 3: dispatch on the MODEL's own integrality -------------------
    //
    // The price child's rule, and its reason applies unchanged
    // here: an engine whose caps().mip is false must not be asked a MIP
    // question about a model that is continuous. warmStart is false because a
    // FRESH engine instance is constructed per solve (the generalized
    // fresh-instance rule, pf_BendersMaster::solveMaster()), so it holds no
    // basis on this container and passing true would claim a warm start it
    // never took.
    const std::unique_ptr<pf_SolverEngineBackend> engine =
        pf_SolverEngineRegistry::create(model.engineName);
    if (!engine)
    {
        PF_RETURN_ERROR_NATIVE(
            pf_Status::failure(makeError(
                pf_ErrorCategory::Solver,
                pf_ErrorCodes::LookupFailed,
                "The solver engine named by a local binding is not registered.")),
            pf_ErrorCategory::Solver,
            pf_ErrorCodes::LookupFailed,
            "block_id=" << model.blockId << "; engine=" << model.engineName,
            "The solver engine named by a local binding is not registered.");
    }

    const double startedAt = pf_EngineClockSeconds();
    pf_EngineSolveResult result;
    const pf_Status solved = model.integral
        ? engine->solveMip(*model.container, result)
        : engine->solveLp(*model.container, false, result);
    stats.solveMs = (pf_EngineClockSeconds() - startedAt) * 1000.0;
    pf_LogEngineSolve(engine->name(),
                      model.integral ? "local_price_mip" : "local_price_lp",
                      startedAt, result.status);
    stats.termination = pf_EngineStatusName(result.status);
    stats.objective = result.objective;

    if (!solved) return solved;

    if (result.status != pf_EngineStatus::Optimal)
    {
        PF_RETURN_ERROR_NATIVE(
            pf_Status::failure(makeError(
                pf_ErrorCategory::Solver,
                pf_ErrorCodes::SolverFailed,
                "A local block's solve finished without proving an optimal "
                "column.")),
            pf_ErrorCategory::Solver,
            pf_ErrorCodes::SolverFailed,
            "block_id=" << model.blockId << "; engine=" << engine->name()
                << "; status=" << pf_EngineStatusName(result.status),
            "A local block's solve finished without proving an optimal column.");
    }

    // --- step 4: read the primal and pack ---------------------------------
    //
    // THE PRICE CHILD'S CONSUMPTION RULE, WITH ONE MEASURED CORRECTION, and the
    // correction is the reason this is spelled out rather than copied.
    //
    // The leaf branches on solvesCallerModel(): an engine that answers FALSE
    // solved a COPY, so its answer is published into the container and every
    // read comes from one place. That is right for highs, the only engine that
    // overrides the predicate. It is NOT right HERE for cbc.
    //
    // MEASURED, not inferred. pf_Engine_Cbc::solveMip() builds a FRESH
    // `CbcModel tree(*clp)` -- a copy -- solves that, and returns the answer in
    // out.primal WITHOUT writing it back into the caller's OsiClp; it inherits
    // the base solvesCallerModel() of TRUE. At a Benders master this is
    // invisible, because that site reads an integral round's solution out of
    // out.primal and never off the Clp interface
    // (pf_BendersMaster.h, "an integral round reads it from the round's own
    // CbcModel"). Read off the container instead, as the leaf reads it, cbc
    // returns whatever the Clp interface last held -- which on this path is
    // nothing at all, and the packed column has the wrong support (measured by
    // pf_LocalPricing_Tests).
    //
    // So the rule here is stated about the ANSWER rather than about the engine:
    // a TRANSPORTED buffer of the right length is authoritative, whatever the
    // predicate says, and it is published into the container so that the
    // container holds this round's answer and there is still exactly one read
    // site below. An engine that transported nothing must be one that solves
    // the caller's model, or there is no answer to pack. A buffer of the WRONG
    // length is a refusal and never a partial copy: the tail would hold the
    // previous round's values and they would be packed as this round's column.
    // pf_Engine_Cbc is left as it is -- the leaf and the Benders
    // master both depend on it exactly as it stands.
    if (!result.primal.empty()
        && static_cast<int>(result.primal.size()) != model.numCols)
    {
        PF_RETURN_ERROR_NATIVE(
            pf_Status::failure(makeError(
                pf_ErrorCategory::Solver,
                pf_ErrorCodes::SolverInvalidResult,
                "A local block's engine transported a column solution of the "
                "wrong length.")),
            pf_ErrorCategory::Solver,
            pf_ErrorCodes::SolverInvalidResult,
            "block_id=" << model.blockId << "; engine=" << engine->name()
                << "; transported=" << result.primal.size()
                << "; columns=" << model.numCols,
            "A local block's engine transported a column solution of the wrong "
            "length, so its priced column could not be formed.");
    }

    if (static_cast<int>(result.primal.size()) == model.numCols)
    {
        model.container->setColSolution(result.primal.data());
    }
    else if (!engine->solvesCallerModel())
    {
        PF_RETURN_ERROR_NATIVE(
            pf_Status::failure(makeError(
                pf_ErrorCategory::Solver,
                pf_ErrorCodes::SolverInvalidResult,
                "A local block's engine neither transported a column solution nor "
                "solved the container.")),
            pf_ErrorCategory::Solver,
            pf_ErrorCodes::SolverInvalidResult,
            "block_id=" << model.blockId << "; engine=" << engine->name()
                << "; transported=" << result.primal.size()
                << "; columns=" << model.numCols,
            "A local block's engine neither transported a column solution nor "
            "solved the container, so its priced column could not be formed.");
    }

    const double* const solution = model.container->getColSolution();
    if (solution == NULL)
    {
        PF_RETURN_ERROR_NATIVE(
            pf_Status::failure(makeError(
                pf_ErrorCategory::Solver,
                pf_ErrorCodes::SolverInvalidResult,
                "A local block's solve returned no column-solution buffer.")),
            pf_ErrorCategory::Solver,
            pf_ErrorCodes::SolverInvalidResult,
            "block_id=" << model.blockId << "; engine=" << engine->name(),
            "A local block's solve returned no column-solution buffer.");
    }

    // The one zero tolerance, and the origin as a
    // point, both in pf_PackPricedColumn() so the unit test drives the rule
    // this solve runs. A local block whose optimum is x = 0 answers with the
    // origin, as a remote leaf does, rather than with an empty column, which
    // buildVarForBlock() declines. A block with no column to name has
    // no point, and that is this solve's failure.
    int unmappedColumn = -1;
    if (!pf_PackPricedColumn(solution, model.numCols, model.col2fn, column, unmappedColumn))
    {
        if (unmappedColumn >= 0)
        {
            PF_RETURN_ERROR_NATIVE(
                pf_Status::failure(makeError(
                    pf_ErrorCategory::Solver,
                    pf_ErrorCodes::SolverInvalidResult,
                    "A local block's solve returned a column absent from the "
                    "decision-variable map.")),
                pf_ErrorCategory::Solver,
                pf_ErrorCodes::SolverInvalidResult,
                "block_id=" << model.blockId << "; column=" << unmappedColumn,
                "A local block's solve returned a column absent from the "
                "decision-variable map.");
        }

        PF_RETURN_ERROR_NATIVE(
            pf_Status::failure(makeError(
                pf_ErrorCategory::Solver,
                pf_ErrorCodes::SolverInvalidResult,
                "A local block's solve returned no values.")),
            pf_ErrorCategory::Solver,
            pf_ErrorCodes::SolverInvalidResult,
            "block_id=" << model.blockId << "; engine=" << engine->name()
                << "; columns=" << model.numCols << "; mapped_columns=" << model.col2fn.size(),
            "A local block's solve returned no values: it has no column to name, "
            "so it has no point to answer with.");
    }
    stats.columns = static_cast<int>(column.varValues.size());
    return pf_Status::success();
}

//===========================================================================//
// THE LOCAL BLOCK'S PACKER (pf_LocalPricing.h).
//===========================================================================//

bool pf_PackPricedColumn(
    const double* solution,
    int numCols,
    const std::unordered_map<int, std::string>& col2fn,
    pfVar_ns::subprobSolutionVars& column,
    int& unmappedColumn)
{
    unmappedColumn = -1;
    for (int column_idx = 0; column_idx < numCols; ++column_idx)
    {
        if (pfIsZero(solution[column_idx])) continue;

        const std::unordered_map<int, std::string>::const_iterator named =
            col2fn.find(column_idx);
        if (named == col2fn.end())
        {
            unmappedColumn = column_idx;
            return false;
        }

        pfVar_ns::var packed;
        packed.id = static_cast<unsigned long long>(column_idx);
        packed.fullName = named->second;
        packed.type = pfVar_ns::varType::REAL;
        packed.value.realValue = solution[column_idx];
        column.varValues.push_back(packed);
    }

    return pf_PackOrigin(col2fn, numCols, column);
}

//===========================================================================//
// THE FAILURE HAND-OFF. See pf_LocalPricing.h for why a local
// failure reuses the existing converged outcome rather than getting a path.
//===========================================================================//

const char* pf_LocalBlock_FailureReason(const pf_LocalPriceStats& stats)
{
    // The engine's own word for it, not a re-derivation. pf_EngineStatusName()
    // spells a proved-infeasible model "primal_infeasible", and that is the one
    // termination that says the DOCUMENT is wrong rather than the run.
    if (stats.termination == "primal_infeasible") return "local_infeasible";
    return "local_solve_failed";
}

pf_NoSolutionOutcome pf_LocalBlock_FailureOutcome(
    int blockNumber,
    unsigned long long subprobServiceId,
    unsigned long iterCount,
    int round,
    const pf_LocalPriceStats& stats)
{
    pf_NoSolutionOutcome outcome;
    outcome.blockId = blockNumber;
    outcome.subprobServiceId = subprobServiceId;

    // THE ONE LINE THIS WHOLE STEP IS ABOUT. ReportedFailure, never
    // ReplyTimeout: nothing waited, so nothing timed out.
    outcome.cause = pf_NoSolutionCause::ReportedFailure;

    outcome.iterCount = iterCount;
    outcome.round = round;

    // -1 is pf_NoSolutionOutcome's own "not measured", and a failure that never
    // reached the engine measured nothing. stats.termination is empty in exactly
    // that case, because pf_LocalBlock_Price() writes it the moment a solve
    // returns and never before.
    outcome.waitedMilliseconds = stats.termination.empty()
        ? -1
        : static_cast<long long>(stats.solveMs);

    // The detail the memo names, and it is the part a reader needs: WHICH
    // engine, and what it said. The engine is known even when the solve never
    // ran, because pf_LocalBlock_Price() stamps it before doing anything else.
    std::string detail = "local_solve_failed:";
    detail += stats.engine.empty() ? std::string("unknown") : stats.engine;
    detail += ":";
    detail += stats.termination.empty() ? std::string("not_solved") : stats.termination;
    outcome.detail = detail;

    return outcome;
}
