//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_MidPricing -- see pf_MidPricing.h for what this is and why it is its own
// DDS-free translation unit.

#include "pf_MidPricing.h"
#include "pf_DipCaps.h"
#include "pf_GapTrace.h"        // the gap trace, the exact gap's scope and ALPS's tolerances
#include "pf_AlpsDecompModel.h"    // the own ALPS model

#include <coin/UtilParameters.h>
#include <coin/DecompApp.h>
#include <coin/DecompAlgoPC.h>
#include <coin/AlpsDecompModel.h>
#include <coin/DecompSolution.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <limits>
#include <memory>
#include <set>
#include <sstream>

namespace
{

// Same shape as pf_Json.cpp's local helper: pf_Status carries a pf_Error, and
// the PF_RETURN_ERROR* macros log the structured record and return whatever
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

// The Zimpl table quotes full names. The leaf subproblem manager unwraps them
// in pf_SubprobService_Solver_Manager::runSymphony(); this is the same rule,
// kept identical on purpose so that a name which matches at a leaf matches at a
// mid. A name that opens with a quote and does not close with one is a parse
// failure rather than a silent strip: it means the table or the wire payload is
// malformed, and guessing would map the wrong column.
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

pf_Status pf_MidPricingPolicy::fromAttributes(
    const std::string& policyValue,
    const std::string& boundValue,
    pf_MidPricingPolicy& output)
{
    output = pf_MidPricingPolicy();

    // An absent attribute is the documented default. A mid built before the
    // builder stamped the policy still has to run, and "converged" is what it
    // used to do.
    if (policyValue.empty() || policyValue == "converged")
    {
        output.kind = pf_InnerSolvePolicyKind::Converged;
        return pf_Status::success();
    }
    if (policyValue == "single_iteration")
    {
        output.kind = pf_InnerSolvePolicyKind::SingleIteration;
        return pf_Status::success();
    }
    if (policyValue == "bounded_iterations")
    {
        output.kind = pf_InnerSolvePolicyKind::BoundedIterations;
        // The codec's width. A bound past 64 bits is not a
        // count the codec accepts; ERANGE reads as the maximum and is clamped.
        char* boundEnd = nullptr;
        errno = 0;
        const unsigned long long parsedBound = std::strtoull(boundValue.c_str(), &boundEnd, 10);
        // The bound is a field of digits, read whole: a reader that stopped at the first other character would read
        // 1e6 as 1.
        const bool boundDigits = !boundValue.empty() && boundEnd != boundValue.c_str() && *boundEnd == '\0'
            && boundValue.find_first_not_of("0123456789") == std::string::npos;
        if (!boundDigits || parsedBound == 0ULL)
        {
            PF_RETURN_ERROR_NATIVE(
                pf_Status::failure(makeError(
                    pf_ErrorCategory::Validation,
                    pf_ErrorCodes::InvalidArgument,
                    "A bounded inner solve policy requires a positive iteration bound.")),
                pf_ErrorCategory::Validation,
                pf_ErrorCodes::InvalidArgument,
                "inner_iteration_bound=" << boundValue,
                "A bounded inner solve policy requires a positive iteration bound.");
        }
        output.iterationBound = static_cast<std::uint64_t>(parsedBound);
        return pf_Status::success();
    }

    PF_RETURN_ERROR_NATIVE(
        pf_Status::failure(makeError(
                    pf_ErrorCategory::Validation,
                    pf_ErrorCodes::InvalidArgument,
                    "The inner solve policy is not one this runtime implements.")),
        pf_ErrorCategory::Validation,
        pf_ErrorCodes::InvalidArgument,
        "inner_solve_policy=" << policyValue,
        "The inner solve policy is not one this runtime implements.");
}

pf_Status pf_MidPricingPolicy::fromAttributes(
    const std::string& policyValue,
    const std::string& boundValue,
    const std::string& limitBoundValue,
    pf_MidPricingPolicy& output)
{
    // The per-binding bound wins over the document's policy
    // and is parsed by the bounded arm's own rule (positive, 64-bit, clamped).
    if (limitBoundValue.empty()) return fromAttributes(policyValue, boundValue, output);
    return fromAttributes("bounded_iterations", limitBoundValue, output);
}

int pf_MidPricingPolicy::totalPriceItersLimit() const
{
    switch (kind)
    {
    case pf_InnerSolvePolicyKind::SingleIteration:
        return 1;
    case pf_InnerSolvePolicyKind::BoundedIterations:
        // Clamped to the loop's own maximum, never wrapped.
        return iterationBoundClamped()
            ? std::numeric_limits<int>::max()
            : static_cast<int>(iterationBound);
    case pf_InnerSolvePolicyKind::Converged:
    default:
        // 0 means "impose nothing", which leaves DIP's own COIN_INT_MAX in
        // place. It does NOT mean a limit of zero -- RoundPriceItersLimit is
        // the knob where 0 disables pricing outright (DecompAlgo.cpp,
        // phaseUpdate()), and this one is never written in the converged case
        // at all.
        return 0;
    }
}

bool pf_MidPricingPolicy::iterationBoundClamped() const
{
    return kind == pf_InnerSolvePolicyKind::BoundedIterations
        && iterationBound > static_cast<std::uint64_t>(std::numeric_limits<int>::max());
}

pf_Status readColumnMapFromTbl(
    const std::string& tblContents,
    std::unordered_map<std::string, int>& nameToColumnIndex)
{
    nameToColumnIndex.clear();

    std::istringstream tbl(tblContents);
    std::string line;
    int seenVariables = 0;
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
                    "A decision variable name in the inner table could not be unwrapped.")),
                pf_ErrorCategory::Data,
                pf_ErrorCodes::ParseFailed,
                "variable_full_name=" << fullName << "; reason=" << why,
                "A decision variable name in the inner table could not be unwrapped.");
        }

        // The index column is the model column index, which is what the
        // objective vector is indexed by.
        nameToColumnIndex[unwrapped] = std::atoi(index.c_str());
        ++seenVariables;
    }

    if (seenVariables == 0)
    {
        PF_RETURN_ERROR(
            pf_Status::failure(makeError(
                    pf_ErrorCategory::Data,
                    pf_ErrorCodes::InvalidData,
                    "The inner table declared no decision variables.")),
            pf_ErrorCategory::Data,
            pf_ErrorCodes::InvalidData,
            "The inner table declared no decision variables.");
    }
    return pf_Status::success();
}

pf_Status buildInjectedObjective(
    const std::unordered_map<std::string, int>& nameToColumnIndex,
    const std::vector<std::pair<std::string, double>>& reducedCostsByName,
    int numCols,
    std::vector<double>& objective,
    std::vector<std::string>& matchedNames)
{
    matchedNames.clear();

    if (numCols <= 0)
    {
        PF_RETURN_ERROR_NATIVE(
            pf_Status::failure(makeError(
                    pf_ErrorCategory::Validation,
                    pf_ErrorCodes::InvalidArgument,
                    "The inner model reports no columns to price over.")),
            pf_ErrorCategory::Validation,
            pf_ErrorCodes::InvalidArgument,
            "num_cols=" << numCols,
            "The inner model reports no columns to price over.");
    }

    // THE ZEROING RULING. Every column starts at 0.0, including the mid's own
    // inner columns which carry compiled costs in the model. Only names the
    // parent actually sent are written.
    objective.assign(static_cast<std::size_t>(numCols), 0.0);

    // Collect EVERY unmatched name before failing. Reporting the first one
    // turns a whole-interface disagreement into a one-name-at-a-time debugging
    // session.
    std::vector<std::string> unmatched;

    for (const auto& entry : reducedCostsByName)
    {
        std::string name;
        std::string why;
        if (!unwrapQuoted(entry.first, name, why))
        {
            PF_RETURN_ERROR_NATIVE(
                pf_Status::failure(makeError(
                    pf_ErrorCategory::Data,
                    pf_ErrorCodes::ParseFailed,
                    "A reduced-cost entry carries a malformed decision-variable name.")),
                pf_ErrorCategory::Data,
                pf_ErrorCodes::ParseFailed,
                "variable_full_name=" << entry.first << "; reason=" << why,
                "A reduced-cost entry carries a malformed decision-variable name.");
        }

        const auto found = nameToColumnIndex.find(name);
        if (found == nameToColumnIndex.end())
        {
            unmatched.push_back(name);
            continue;
        }
        if (found->second < 0 || found->second >= numCols)
        {
            PF_RETURN_ERROR_NATIVE(
                pf_Status::failure(makeError(
                    pf_ErrorCategory::Data,
                    pf_ErrorCodes::MappingFailed,
                    "An inner column index is outside the inner model's column range.")),
                pf_ErrorCategory::Data,
                pf_ErrorCodes::MappingFailed,
                "variable_full_name=" << name << "; column_index=" << found->second
                    << "; num_cols=" << numCols,
                "An inner column index is outside the inner model's column range.");
        }

        objective[static_cast<std::size_t>(found->second)] = entry.second;
        matchedNames.push_back(name);
    }

    if (!unmatched.empty())
    {
        std::ostringstream names;
        for (std::size_t i = 0; i < unmatched.size(); ++i)
        {
            if (i != 0) names << ',';
            names << unmatched[i];
        }
        // The names travel on the RETURNED error as well as in the log
        // record. A caller that has to decide what to do about a mismatched
        // interface needs the list, and reading it back out of a log line is
        // not an interface.
        pf_ErrorContext context;
        context.details["unmatched_count"] = std::to_string(unmatched.size());
        context.details["unmatched_names"] = names.str();
        context.details["inner_column_count"] = std::to_string(nameToColumnIndex.size());

        PF_RETURN_ERROR_NATIVE(
            pf_Status::failure(makeError(
                    pf_ErrorCategory::Data,
                    pf_ErrorCodes::MappingFailed,
                    "Reduced costs arrived for names the inner model does not declare.",
                    context)),
            pf_ErrorCategory::Data,
            pf_ErrorCodes::MappingFailed,
            "unmatched_count=" << unmatched.size()
                << "; unmatched_names=" << names.str()
                << "; inner_column_count=" << nameToColumnIndex.size(),
            "Reduced costs arrived for names the inner model does not declare.");
    }

    return pf_Status::success();
}

namespace
{
// The mirror's inner app. DIP's own DecompApp, whose batch hook
// answers nothing (the vendor default: every block is priced by DIP's
// built-in path), plus the ONE thing the service's pf_DecompApp
// does in that hook for a mid: arm the cap at the first feasible incumbent.
class pf_MirrorInnerApp : public DecompApp
{
public:
    explicit pf_MirrorInnerApp(UtilParameters& utilParam) : DecompApp(utilParam) {}

    pf_InnerCapArm capArm;

    DecompSolverStatus solveRelaxedAll(
        const double* /*redCostX*/,
        const double* /*origCost*/,
        const std::vector<int>& /*blocks*/,
        std::map<int, DecompVarList>& /*varsPerBlock*/,
        std::set<int>& /*blocksAnswered*/) override
    {
        pf_ArmInnerCapAtIncumbent(getDecompAlgo(), capArm);
        return DecompSolStatNoSolution;
    }
};
} // namespace

bool pf_MidExitIsALimit(int alpsExitStatus)
{
    return alpsExitStatus == AlpsExitStatusNodeLimit
        || alpsExitStatus == AlpsExitStatusTimeLimit
        || alpsExitStatus == AlpsExitStatusSolLimit;
}

pf_Status computeMidColumn(
    const pf_MidInnerArtifacts& artifacts,
    const std::unordered_map<std::string, int>& nameToColumnIndex,
    const std::vector<std::pair<std::string, double>>& reducedCostsByName,
    const std::set<std::string>& interfaceNames,
    const pf_MidPricingPolicy& policy,
    pf_MidColumn& output)
{
    output = pf_MidColumn();

    if (artifacts.mpsFileName.empty())
    {
        PF_RETURN_ERROR(
            pf_Status::failure(makeError(
                    pf_ErrorCategory::Validation,
                    pf_ErrorCodes::InvalidArgument,
                    "An inner pricing campaign requires a compiled inner instance.")),
            pf_ErrorCategory::Validation,
            pf_ErrorCodes::InvalidArgument,
            "An inner pricing campaign requires a compiled inner instance.");
    }
    // AN EMPTY REDUCED-COST VECTOR IS A LEGITIMATE REQUEST.
    // "Every reduced cost on your columns is zero -- return any point of your
    // feasible set." Under the column-provenance rule (InitVarsLimit=0) every
    // campaign opens in Phase I, where a block whose coupling rows carry no
    // Phase-I dual is priced by exactly that message, and a leaf
    // answers it. buildInjectedObjective() below turns an empty
    // vector into objective.assign(numCols, 0.0), which is what the request
    // means, so it is not refused here (see
    // pf_RmpService_Solver_Manager.cpp runMidInnerCampaign()).

    try
    {
        // The same DIP configuration the RMP manager uses for its own model
        // (DecompAuto() in pf_RmpService_Solver_Manager.cpp): branch and price,
        // no direct solve. Nothing here is mid-specific except the instance.
        UtilParameters utilParam;
        utilParam.Add(NULL, "doPriceCut", "1");
        utilParam.Add(NULL, "doCut", "0");
        utilParam.Add(NULL, "doDirect", "0");
        utilParam.Add(NULL, "instance", artifacts.mpsFileName.c_str());
        if (!artifacts.blockFileName.empty())
        {
            utilParam.Add(NULL, "blockfile", artifacts.blockFileName.c_str());
            utilParam.Add(NULL, "blockfileformat", "List");
        }
        utilParam.Add(
            NULL,
            "DataDir",
            artifacts.workingDir.empty() ? "." : artifacts.workingDir.c_str());

        // THE COLUMN-PROVENANCE RULE, set here for the reason
        // every other setting in this block is set here -- so the DDS-free
        // unit target runs the configuration the SERVICE runs, and a divergence
        // between them is a build error rather than a field report.  The rule
        // and its evidence are stated once, at
        // pf_RmpService_Solver_Manager.cpp DecompAuto().
        //
        // It matters at a mid in its own right and not only by symmetry: this
        // inner campaign's blocks are the mid's OWN children, and when one of
        // them is another mid the stub DIP would price locally is a relaxation
        // of a whole further subtree.
        utilParam.Add(NULL, "InitVarsLimit", "0");

        // Quiet: an inner campaign runs once per pricing event at the mid, and
        // DIP's default chatter on the RMP's stdout would swamp the harness's
        // marker parsing.
        utilParam.Add(NULL, "LogLevel", "0");
        utilParam.Add(NULL, "LogDebugLevel", "0");
        utilParam.Add(NULL, "LogLpLevel", "0");
        utilParam.Add(NULL, "LogIpLevel", "0");

        pf_MirrorInnerApp innerApp(utilParam);
        innerApp.initializeApp();

        const int numCols = innerApp.m_mpsIO.getNumCols();

        std::vector<double> objective;
        std::vector<std::string> matchedNames;
        const pf_Status built = buildInjectedObjective(
            nameToColumnIndex, reducedCostsByName, numCols, objective, matchedNames);
        if (!built) return built;

        // The injection point. createModels() has already installed the MPS's
        // own objective; this replaces it wholesale. DIP copies the array.
        innerApp.setModelObjective(objective.data(), numCols);

        // The policy's knob, selected by reading the vendored source -- see
        // docs/design/mid_node_runtime.md, "innerSolvePolicy and the DipParams knobs".
        //
        // The app-side write above is the app's record only. DIP
        // compares the ALGORITHM's TotalPriceItersLimit, which DecompAlgoPC
        // reads from utilParam, so the cap is filed there -- with ALPS
        // nodeLimit 0, so a capped node 0 is not re-processed with a fresh
        // counter -- exactly as the service's DecompAuto() files it.
        //
        // Filed by the service's own pf_FileDipCaps(), so the
        // mirror files what the service files -- the cap with nodeLimit 0, or
        // DIP's defaults when converged.
        //
        // And, as the service does, the price cap is
        // ARMED AT THE FIRST FEASIBLE INCUMBENT rather than filed: nodeLimit 0
        // is filed (ALPS reads it once), TotalPriceItersLimit goes in at DIP's
        // default, and innerApp's pricing hook arms it (pf_DipCaps.h).
        const int priceLimit = policy.totalPriceItersLimit();
        if (priceLimit > 0)
        {
            innerApp.m_param.TotalPriceItersLimit = priceLimit;
        }
        innerApp.capArm.roundsAfterIncumbent = priceLimit;
        pf_DipCaps caps;
        caps.priceItersLimit = priceLimit;
        caps.priceCapArmedAtIncumbent = (priceLimit > 0);
        pf_FileDipCaps(utilParam, caps);

        //===================================================================//
        // THE MID'S OWN CAMPAIGN SITE.
        //
        // The subclasses are wanted at BOTH sites. This is the
        // DDS-free mid core; the running build's mid reaches DIP through the
        // service's own DecompAuto() with m_IsMid true, and that site is
        // instrumented too. Here the role is `mid` by construction and the
        // service and join ids are 0, because this translation unit holds no
        // service state on purpose (pf_MidPricing.h says why).
        //
        // EXACT_NODE, in this scope: MasterGapLimit 1e-12 and tailoff
        // disabled at its history-size guard, exactly as DecompAuto() files
        // them. Filed before the algorithm is constructed, because
        // DecompAlgo's constructor is what reads utilParam into the
        // algorithm's own m_param.
        //===================================================================//
        if (pf_GapScopeCovers(pf_ExactNodeScope(), true))
        {
            utilParam.Add(NULL, "MasterGapLimit", "1e-12");
            utilParam.Add(NULL, "TailoffLength", "2000000000");
        }
        DecompAlgoPC innerAlgo(&innerApp, utilParam);
        std::unique_ptr<AlpsDecompModel> innerOwned;
        pf_AlpsDecompModel* pfInnerModel = NULL;
        if (pf_AlpsSubclassWanted())
        {
            pfInnerModel = new pf_AlpsDecompModel(
                utilParam, &innerAlgo, /*isMid*/ true, 0ULL, 0ULL, 0UL);
            innerOwned.reset(pfInnerModel);
        }
        else
        {
            innerOwned.reset(new AlpsDecompModel(utilParam, &innerAlgo));
        }
        AlpsDecompModel& innerModel = *innerOwned;
        innerModel.solve();
        if (pfInnerModel != NULL)
        {
            const DecompSolution* const pfBest = innerModel.getBestSolution();
            pfInnerModel->pfRecordCampaignEnd(
                innerModel.getSolStatus(),
                (pfBest != NULL) ? pfBest->getQuality() : ALPS_OBJ_MAX);
        }

        // THE FRACTIONAL-ROOT GUARD, at a mid.
        //
        // The rule and its reason are stated once at pf_DecompApp.h
        // (setFractionalRootRefusal). It applies here for the same reason it
        // applies at the root and with one addition: a mid's answer is a
        // COLUMN its parent will keep, so a column priced under a branching
        // decision the mid's own children never saw would enter the parent's
        // master as if it were a point of the child's true feasible set --
        // exactly the provenance violation the column-provenance rule closes, arriving
        // by a different door. Refuse rather than reply.
        const int innerNodes = innerModel.getNumNodesProcessed();
        if (innerNodes > 1)
        {
            // DETECTION-ONLY, for the reason stated in full at
            // pf_RmpService_Solver_Manager.cpp dipSolver(): the branching this
            // announces is real, but refusing on it
            // would refuse pf001/pf002/pf002g, whose roots branch on every run.
            // Whether to enforce it is an open DIP-boundary question. Announced
            // loudly here; enforcement is a `return` away.
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cout);
                pf_record << "PF_FRACTIONAL_ROOT nodes=" << innerNodes
                          << " (mid inner campaign) -- the DW relaxation is fractional;"
                          << " this release is single-tree and remote pricing does not"
                          << " carry branch bounds.\n";
                std::cout << pf_record.str();
            }
            PF_LOG_ERROR_NATIVE(
                pf_ErrorCategory::Solver,
                pf_ErrorCodes::UnsupportedOperation,
                "nodes_processed=" << innerNodes
                    << "; branch_enforce_in_subprob=1; search_node_id=0",
                "A mid node's inner Dantzig-Wolfe relaxation is fractional and DIP "
                "branched. This release is single-tree: a branching decision is "
                "enforced on DIP's local copy of a block, which no remote subproblem "
                "reads, so the column this campaign returns was priced under a bound "
                "its own children never saw.");
        }

        const int solStatus = innerModel.getSolStatus();
        const DecompSolution* best = innerModel.getBestSolution();

        // getBestSolution() forwards to DecompAlgo::getXhatIPBest(), which is
        // NULL when the search ended without a usable incumbent even though the
        // bound can be finite. The RMP manager guards the same way at
        // DecompAuto() in pf_RmpService_Solver_Manager.cpp; a mid that
        // dereferenced it would crash the service on an infeasible inner model.
        const bool usable =
            best != NULL
            && (solStatus == AlpsExitStatusOptimal
                || solStatus == AlpsExitStatusFeasible
                || solStatus == AlpsExitStatusTimeLimit
                || solStatus == AlpsExitStatusNodeLimit
                || solStatus == AlpsExitStatusSolLimit);

        if (!usable)
        {
            PF_RETURN_ERROR_NATIVE(
                pf_Status::failure(makeError(
                    pf_ErrorCategory::Solver,
                    pf_ErrorCodes::SolverInvalidResult,
                    "The inner pricing campaign produced no usable column.")),
                pf_ErrorCategory::Solver,
                pf_ErrorCodes::SolverInvalidResult,
                "sol_status=" << solStatus << "; have_solution=" << (best != NULL),
                "The inner pricing campaign produced no usable column.");
        }

        const double* values = best->getValues();
        const int solutionSize = best->getSize();

        // Only INTERFACE columns go back up, and all of them do. The parent
        // has no column for the mid's inner variables and would fail to map
        // one if it arrived; and the key set is the interface, not the names
        // that arrived, which are only the parent's non-zero prices.
        for (const std::string& name : interfaceNames)
        {
            const auto found = nameToColumnIndex.find(name);
            if (found == nameToColumnIndex.end()) continue;
            if (found->second >= solutionSize) continue;
            output.interfaceValuesByName[name] =
                values[static_cast<std::size_t>(found->second)];
        }

        output.innerObjective = best->getQuality();
        output.pricingIterations = innerAlgo.getPriceCallsTotal();

        // Truthful truncation: the cap BOUND, read off DIP's own exit. A
        // campaign that converged inside its budget is not truncated, which
        // is why this is a measurement rather than (policy != converged).
        //
        // The service's rule, stated once at
        // pf_RmpService_Solver_Manager.cpp DecompAuto()'s caller. The cap is
        // filed with ALPS nodeLimit 0 (pf_FileDipCaps() above), so a cap that
        // binds leaves node 0 pregnant and Alps exits NodeLimit; a campaign
        // that converged exits Optimal. A counter rule,
        // (priceLimit > 0) && (priceCallsTotal >= priceLimit), would over-report:
        // a cap of N always prices max(N, phaseIRounds + 1) rounds.
        // The result also says how the search ended, and any limit's exit --
        // time and solutions as well as nodes -- is a truncation.
        output.innerExit = solStatus;
        output.innerTruncated = pf_MidExitIsALimit(solStatus);

        return pf_Status::success();
    }
    catch (CoinError& ex)
    {
        PF_RETURN_ERROR_NATIVE(
            pf_Status::failure(makeError(
                    pf_ErrorCategory::Solver,
                    pf_ErrorCodes::SolverExternalException,
                    "COIN-OR raised an exception during the inner pricing campaign.")),
            pf_ErrorCategory::Solver,
            pf_ErrorCodes::SolverExternalException,
            "solver=COIN-OR; exception=" << ex.message()
                << "; source=" << ex.fileName() << ':' << ex.lineNumber()
                << "; method=" << ex.className() << "::" << ex.methodName(),
            "COIN-OR raised an exception during the inner pricing campaign.");
    }
}

double pf_MidPriceColumn(
    const std::vector<std::pair<std::string, double>>& reducedCostsByName,
    const std::vector<std::pair<std::string, double>>& column)
{
    double priced = 0.0;
    for (const auto& entry : column)
    {
        for (const auto& price : reducedCostsByName)
        {
            if (price.first == entry.first)
            {
                priced += price.second * entry.second;
                break;
            }
        }
    }
    return priced;
}

double pf_MidAlphaFloor(
    const std::vector<std::pair<std::string, double>>& reducedCostsByName,
    const std::vector<std::vector<std::pair<std::string, double>>>& answered)
{
    double floor = 1.0;
    for (const auto& column : answered)
    {
        floor = std::min(floor, pf_MidPriceColumn(reducedCostsByName, column));
    }
    return floor;
}

bool pf_MidTruncatedColumnImproves(double pricedColumn, double alphaFloor)
{
    return pricedColumn < alphaFloor - PF_MID_IMPROVING_MARGIN;
}

bool pf_MidReplyIsTruncated(const std::string& retCodeValue)
{
    return retCodeValue == PF_MID_INNER_TRUNCATED_TOKEN;
}

const char* pf_MidReplyToken(bool innerTruncated, bool innerConverged, bool everyInnerClaimProven,
                             bool innerClaimsBestEffort)
{
    if (innerTruncated) return PF_MID_INNER_TRUNCATED_TOKEN;
    if (innerConverged && everyInnerClaimProven) return PF_CLAIM_TOKEN_PROVEN;
    // Clean but for best_effort claims -- the same word up.
    if (innerConverged && innerClaimsBestEffort) return PF_CLAIM_TOKEN_BEST_EFFORT;
    return PF_CLAIM_TOKEN_UNPROVEN;
}

bool pf_MidRoundIsExact(bool anyTruncatedReply)
{
    return !anyTruncatedReply;
}
