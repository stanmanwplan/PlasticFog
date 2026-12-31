//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_MidPricing -- the D8 objective-injection core for a MID node.
//
// A mid is a subproblem to its parent and a master to its children. When its
// parent prices it, it must answer the same question a leaf answers -- "what
// is your cheapest column under these reduced costs?" -- except that answering
// requires running its own inner Dantzig-Wolfe campaign rather than a single
// solve.
//
// WHY THIS IS ITS OWN TRANSLATION UNIT, AND WHY IT IS DDS-FREE.
//
// The arithmetic that decides which column a mid returns is the part that can
// silently return a WRONG answer rather than a failed one: a column that is
// merely suboptimal still looks like a column, and the parent will happily
// price it. That arithmetic therefore has to be checkable against a hand
// computation, and it cannot be if reaching it requires standing up a DDS
// constellation. Everything here is consequently free of DDS, of
// pf_DecompApp (which reaches the RMP manager and through it the wire types),
// and of any service state. It takes compiled artifacts, a column map, a
// reduced-cost vector and a policy, and returns a column.
//
// tests/unit/pf_MidPricing_Tests.cpp exercises it against
// tests/fixtures/pf003m with two hand-computed reduced-cost vectors chosen so
// the inner optimum FLIPS between them, and the fixture carries a deliberately
// non-zero native inner objective so that a failure to apply the zeroing
// ruling below changes the answer instead of hiding.
//
// THE RULING IT IMPLEMENTS (D8). The inner objective is set to the arriving
// reduced costs on name-matched INTERFACE columns and to 0.0 on EVERY other
// column. Zero elsewhere is the ruling, not a default: the interface set is
// whatever the parent sent, because the parent's stub is what declares it, and
// leaving the model's own compiled costs in place on the other columns would
// price the mid's local objective as well -- returning a column that is wrong
// rather than merely suboptimal.

#ifndef PF_MID_PRICING_H
#define PF_MID_PRICING_H

#include "pf_Error.h"
#include "pf_ClaimStamp.h"   // the closing claim's two proof tokens

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// The compiled inner model, as paths. DIP opens its instance and block files BY
// PATH (DecompApp.cpp, readBlockFile()), so these are paths rather than buffers
// even though the compile that produced them happens in process. The mid
// materializes them once at setup time and reuses them for every pricing event;
// nothing here compiles anything.
struct pf_MidInnerArtifacts
{
    std::string workingDir;
    std::string mpsFileName;    // e.g. "M_rmp.mps", relative to workingDir
    std::string blockFileName;  // may be empty: no block file, one block
};

enum class pf_InnerSolvePolicyKind
{
    Converged,
    SingleIteration,
    BoundedIterations
};

// Mirrors execution.innerSolvePolicy as the builder stamps it onto the mid's
// master half (pf.inner_solve_policy / pf.inner_iteration_bound).
struct pf_MidPricingPolicy
{
    pf_InnerSolvePolicyKind kind = pf_InnerSolvePolicyKind::Converged;
    std::uint64_t iterationBound = 0U;

    // Parses the two stamped attribute values. An unrecognized policy name is
    // a failure rather than a silent fallback to Converged: falling back would
    // run an unbounded campaign for a caller who asked for a bounded one.
    static pf_Status fromAttributes(
        const std::string& policyValue,
        const std::string& boundValue,
        pf_MidPricingPolicy& output);

    // The same, with THIS mid's own bound -- the
    // pf.limits.innerIterationBound its master binding declares (instance,
    // binding or model). A non-empty \p limitBoundValue makes this mid's
    // policy bounded_iterations with that bound, whatever the document-global
    // policy says; empty, it is the overload above.
    static pf_Status fromAttributes(
        const std::string& policyValue,
        const std::string& boundValue,
        const std::string& limitBoundValue,
        pf_MidPricingPolicy& output);

    // The DIP knob this policy maps onto: TotalPriceItersLimit (a DecompParam.h
    // member). Returns 0 when the policy imposes no limit, which the caller
    // leaves at the vendor default of COIN_INT_MAX. See
    // docs/design/mid_node_runtime.md ("innerSolvePolicy and the DipParams knobs") for the reading of the
    // vendored source that selected this knob.
    //
    // The bound is read at the codec's 64-bit width and
    // a bound above what the loop counts (an int) is CLAMPED to INT_MAX, never
    // wrapped -- 4294967297 is not 1 and 4294967296 is not 0 ("no limit").
    int totalPriceItersLimit() const;

    // True when totalPriceItersLimit() clamped the bound; the
    // caller stamps it (PF_CAP_CLAMPED ... loop=inner).
    bool iterationBoundClamped() const;
};

struct pf_MidColumn
{
    // The mid's answer, keyed by decision variable full name. Only INTERFACE
    // columns appear: the parent has no columns for the mid's inner variables
    // and would fail to map them.
    std::map<std::string, double> interfaceValuesByName;

    double innerObjective = 0.0;

    // True only when a finite limit is imposed AND the campaign actually
    // consumed it. A campaign that converged inside its budget is NOT
    // truncated, even under a bounding policy.
    bool innerTruncated = false;

    // How the search ended: DIP's own exit status (an AlpsExitStatus value),
    // so that a reader can tell a campaign that ran to its end from one a
    // limit ended. -1 until a campaign has run.
    int innerExit = -1;

    // Reported for the cost accounting in docs/design/mid_node_runtime.md.
    int pricingIterations = 0;
};

// Did a search with this exit (an AlpsExitStatus value) stop at a limit --
// nodes (how the price cap binds), time or solutions -- rather than at its
// end? The column such a search leaves is truncated.
bool pf_MidExitIsALimit(int alpsExitStatus);

// Runs one inner pricing campaign.
//
// nameToColumnIndex maps decision variable FULL NAME to the inner model's
// column index -- the mid's own fn_2_col, built from its inner .tbl exactly as
// the RMP manager builds one for its model.
//
// reducedCostsByName is what arrived on the wire. Names are unwrapped of Zimpl
// quoting exactly as the leaf subproblem manager unwraps them
// (pf_SubprobService_Solver_Manager::runSymphony()). A name with no inner
// column is a STRUCTURED ERROR, and every such name is collected so the whole
// disagreement is reported at once rather than the first one.
//
// interfaceNames is the mid's INTERFACE: the columns that belong to none of
// its children's blocks. It is the key set of the answer, never the names
// that arrived -- a parent sends only its non-zero prices, and a column whose
// price is zero is as likely to be the one chosen as any.
pf_Status computeMidColumn(
    const pf_MidInnerArtifacts& artifacts,
    const std::unordered_map<std::string, int>& nameToColumnIndex,
    const std::vector<std::pair<std::string, double>>& reducedCostsByName,
    const std::set<std::string>& interfaceNames,
    const pf_MidPricingPolicy& policy,
    pf_MidColumn& output);

// Exposed for the unit target: builds the injected objective vector without
// solving. Separating it is what lets a test assert the ZEROING ruling
// directly, rather than inferring it from a solve outcome.
pf_Status buildInjectedObjective(
    const std::unordered_map<std::string, int>& nameToColumnIndex,
    const std::vector<std::pair<std::string, double>>& reducedCostsByName,
    int numCols,
    std::vector<double>& objective,
    std::vector<std::string>& matchedNames);

// Reads a Zimpl .tbl into a full-name -> column-index map, unwrapping the
// quoting the table applies. Shared by the mid runtime and the unit target so
// both agree on what a column is called.
pf_Status readColumnMapFromTbl(
    const std::string& tblContents,
    std::unordered_map<std::string, int>& nameToColumnIndex);

//---------------------------------------------------------------------------
// WHAT A TRUNCATED INNER CAMPAIGN'S COLUMN IS WORTH TO THE PARENT.
//
// A mid's inner campaign is TRUNCATED when a cap ended it after a feasible
// incumbent: its column is feasible for the mid's subtree but not the pricing
// problem's optimum. Three rules, one place, used by the RMP manager (the mid)
// and pf_DecompApp (the parent), and pinned by pf_MidPricing_Tests:
//
//   (a) A TRUNCATED ANSWER CARRIES AN IMPROVING COLUMN ONLY. The parent's
//       convexity dual alpha is not on the wire, so the mid proves
//       improvement against alpha's floor, min(1, min over the columns it has
//       answered this parent campaign of rc.x) (pfMidAlphaFloor in the
//       manager says why that is a floor in both DIP phases). A column not
//       below it by PF_MID_IMPROVING_MARGIN is not answered truncated: the mid
//       lifts its cap and runs to convergence, so its claim that nothing
//       improves is always exact.
//   (b) A TRUNCATED COLUMN IS NEVER EXACT. A round holding one is filed
//       inexact (DecompSolStatFeasible, not Optimal), so DIP moves no DW bound
//       on it.
//   (c) THE CARRIER. The mid stamps PF_MID_INNER_TRUNCATED_TOKEN on its
//       reply's retCode.value (Messenger.idl SUBPROB_SOLUTION): never a
//       leaf's proof token ("proven" / "unproven"), so every
//       reader -- the certification adjudication's `== "proven"` -- reads it as
//       not proven, which it is.
//---------------------------------------------------------------------------

/** The truncation carrier's value; see (c). */
inline const char* const PF_MID_INNER_TRUNCATED_TOKEN = "inner_truncated";

/** Twice DIP's RedCostEpsilon default (1e-4, DecompParam.h, setDefaults()). */
inline const double PF_MID_IMPROVING_MARGIN = 2.0e-4;

/** rc.x over one column's (full name, value) entries; names without a price are 0. */
double pf_MidPriceColumn(
    const std::vector<std::pair<std::string, double>>& reducedCostsByName,
    const std::vector<std::pair<std::string, double>>& column);

/** (a): min(1, min over \p answered of rc.x) -- 1 when nothing is answered. */
double pf_MidAlphaFloor(
    const std::vector<std::pair<std::string, double>>& reducedCostsByName,
    const std::vector<std::vector<std::pair<std::string, double>>>& answered);

/** (a): a truncated column may be answered iff this holds. */
bool pf_MidTruncatedColumnImproves(double pricedColumn, double alphaFloor);

/** (c): the reply's retCode.value marks a truncated mid column. */
bool pf_MidReplyIsTruncated(const std::string& retCodeValue);

/** (b): a round is exact iff no reply it filed is truncated. */
bool pf_MidRoundIsExact(bool anyTruncatedReply);

//---------------------------------------------------------------------------
// A MID STAMPS ITS OWN CLAIM.
//
// The carrier of (c) holds one of these values on every mid reply, and
// the parent reads all three off the same retCode.value:
//
//   inner_truncated  the campaign is capped after its incumbent -- never a
//                    closing claim (a truncated answer is always improving,
//                    (a)), and never exact (b);
//   proven           the inner campaign CONVERGED and every closing claim it
//                    settled on is proven -- the mid's own terminal invariant,
//                    one level down (pf_DecompApp::closingClaimsProven() for a
//                    price mid; a converged Benders loop for a resource mid,
//                    which converges only on proven masters and certified
//                    cuts);
//   best_effort      the inner campaign CONVERGED, no
//                    closing claim it held is unproven, and at least one is
//                    best_effort (pf_DecompApp::closingClaimsBestEffort()):
//                    the author asked for an unproven answer from a block
//                    below, so this mid's claim says the same word and a
//                    nested best_effort settles at the root -- never proven;
//   unproven         anything else.
//
// The parent settles a closing claim only on `proven` (pf_DecompApp's
// closing-claim census and adjudication read the leaf's token and the mid's
// the same way), so a mid's claim is exactly as good as its leaves' proofs.
//---------------------------------------------------------------------------

/** The mid's reply token -- see the block above.
 *  \p innerClaimsBestEffort is closingClaimsBestEffort(); false never answers best_effort. */
const char* pf_MidReplyToken(bool innerTruncated, bool innerConverged, bool everyInnerClaimProven,
                             bool innerClaimsBestEffort = false);

#endif  // PF_MID_PRICING_H
