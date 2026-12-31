//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_LeafRules.h -- RULES OF A LEAF'S ANSWERS AND OF THE MODULES IT TAKES, each a function of exactly what it reads, so
// that the leaf's manager (pf_SubprobService_Solver_Manager.cpp) and a test call the same sentence.
//
// What the rules have in common: a leaf answers for the request it is asked and the point it sends. A word is about
// the point on the wire, not about the one the engine held before it is packed; a confirmation is of the point as
// sent, not of one the leaf completed for itself; a reply belongs to the campaign of its request, whatever the leaf
// has adopted since; and a module that is refused changes nothing of what is served.

#ifndef PF_LEAF_RULES_H
#define PF_LEAF_RULES_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>

//---------------------------------------------------------------------------
// The price solve's verb.
//---------------------------------------------------------------------------
/** A price model with integer columns is solved by the engine's MIP verb; one without, by the engine's LP verb where it
 *  has one and by its MIP verb where it has none: a MIP solve of a model with no integer column is that model's LP
 *  solve (CBC has no LP verb and prices a continuous block by its MIP verb). */
inline bool pf_PriceSolveUsesMipVerb(bool modelHasIntegers, bool engineHasLp, bool engineHasMip)
{
    return modelHasIntegers || (!engineHasLp && engineHasMip);
}

//---------------------------------------------------------------------------
// The price reply's word and the point it travels with.
//---------------------------------------------------------------------------
/** What a `proven` price may hide: one tenth of a parent's admission threshold, in reduced-cost units -- the
 *  measure a mid's `proven` is held to. */
inline double pf_ProvedPriceSlack()
{
    return 1.0e-5;
}

/**
 * What the entries a reply's packing leaves out of a point weighed in the objective its engine minimised: the sum of
 * price x value over every entry the packer's zero rule calls zero and that is not zero. An entry that is left out
 * and cannot be weighed -- there are no prices to weigh it with -- makes the answer not a number, which vouches for
 * nothing below.
 */
template <class ZeroRule>
inline double pf_WeightOfDroppedEntries(const double* prices, const double* point, int columns, ZeroRule isZero)
{
    double weight = 0.0;
    if (point == nullptr) return weight;
    for (int column = 0; column < columns; column++)
    {
        if (point[column] == 0.0 || !isZero(point[column])) continue;
        if (prices == nullptr) return std::numeric_limits<double>::quiet_NaN();
        weight += prices[column] * point[column];
    }
    return weight;
}

/**
 * The reply path leaves out of a proved point every entry its zero tolerance calls zero. droppedWeight is what
 * those entries weighed in the objective the engine minimised: the point SENT is priced at the proved minimum less
 * that weight. Where the weight is negative beyond the tolerance, the point sent is priced ABOVE the minimum, and a
 * parent that took its price for the minimum would file a bound that is too high.
 */
inline bool pf_PackedPointIsTheProvedMinimum(double droppedWeight, double tolerance)
{
    return std::isfinite(droppedWeight) && droppedWeight >= -tolerance;
}

/**
 * The word of a price reply whose engine proved the minimum: `proven` where the point sent is that minimum; where it
 * is not, the truncated word with the proved minimum beside it as the bound (`<truncated>;lb=<minimum>`) -- the
 * parent then takes the lesser of the point's price and the bound. Any other word is the reply's own.
 */
inline std::string pf_LeafWordForPackedPoint(const std::string& word, const char* provenWord, const char* truncatedWord,
                                             bool packedPointIsTheMinimum, double provedMinimum)
{
    if (word != provenWord || packedPointIsTheMinimum) return word;
    char bound[48];
    std::snprintf(bound, sizeof(bound), "%.17g", provedMinimum);
    return std::string(truncatedWord) + ";lb=" + bound;
}

/** An engine that says its status is optimal and also says it stopped at a limit -- of time or of iterations --
 *  has not proved the minimum: either flag withholds `proven`. The target-gap flag is NOT one of them: an engine
 *  raises it at a proved optimum too (SYMPHONY's is true at its optimal termination, where the gap it reached is
 *  none), and a stop short of the optimum at a gap is the adapter's to say through the status. */
inline bool pf_LimitFlagWithholdsProof(bool timeLimit, bool iterationLimit)
{
    return timeLimit || iterationLimit;
}

/** Did a farm's extra reply prove its answer? Only by a solve of its own whose proof the round's records hold. An
 *  extra answered without one -- an aligned round's empty extras, a worker's point, a solve that failed -- proved
 *  nothing, whatever the first reply proved. */
inline bool pf_FarmExtraProved(bool answeredByItsOwnSolve, bool thatSolveProved)
{
    return answeredByItsOwnSolve && thatSolveProved;
}

/** The campaign a reply is stamped with: its REQUEST's. A leaf that has adopted another campaign since the request
 *  is queued still answers the request it solved; only a request that named no campaign takes the one served. */
inline std::string pf_ReplyCampaign(bool requestNamesItsCampaign, const std::string& requestCampaign, const std::string& servedCampaign)
{
    return requestNamesItsCampaign ? requestCampaign : servedCampaign;
}

//---------------------------------------------------------------------------
// A confirmation is of the point as sent.
//---------------------------------------------------------------------------
/** The value a confirmation checks for a column the request did not name. The point as sent has ZERO there; only a
 *  column its model pins (lower == upper) takes that one value, which no point of the model can differ from. A
 *  column whose bounds exclude zero is then outside them, and the check says so. */
inline double pf_ConfirmValueOfOmittedColumn(double lower, double upper)
{
    return (lower == upper) ? lower : 0.0;
}

enum class pf_ConfirmComparison
{
    Within,   // no violation
    Noted,    // a violation within the tolerance on the side's own scale: recorded, not refused
    Beyond    // beyond it, or not a number at all
};

/** One comparison of a confirmation. A violation that is not a number -- the point carried one, or an activity
 *  overflowed -- is beyond every tolerance: a confirmation is never given to what cannot be compared. */
inline pf_ConfirmComparison pf_ConfirmCompare(double violation, double side, double tolScale)
{
    if (std::isnan(violation)) return pf_ConfirmComparison::Beyond;
    if (violation <= 0.0) return pf_ConfirmComparison::Within;
    return (violation > tolScale * std::max(1.0, std::fabs(side))) ? pf_ConfirmComparison::Beyond : pf_ConfirmComparison::Noted;
}

//---------------------------------------------------------------------------
// The modules a leaf takes.
//---------------------------------------------------------------------------
/** The campaign a leaf's control commands answer to after a module arrived: the arriving module's, unless the
 *  module is refused as a stale revision -- a refused setup changes nothing of what is served. */
inline std::string pf_ControlCampaignAfterArrival(const std::string& servedBefore, const std::string& arriving, bool refusedAsStale)
{
    return (refusedAsStale || arriving.empty()) ? servedBefore : arriving;
}

/** Is a module that arrives while an update is held the STALE one of the two? It is when both are revisions of one
 *  problem and the held one is the later: the held update stays held for its boundary and the arrival is refused. */
inline bool pf_ArrivalIsStaleBesideHeldUpdate(const std::string& arrivingProblem, const std::string& heldProblem,
                                              std::uint64_t arrivingRevision, std::uint64_t heldRevision)
{
    return !arrivingProblem.empty() && arrivingProblem == heldProblem
        && arrivingRevision != 0U && heldRevision != 0U && arrivingRevision < heldRevision;
}

/** The farm's verdict on its worker models once a setup has replaced the model they were loaded from: untried
 *  again. Ready or refused, it is a verdict about the model that is gone. (0 untried, 1 ready, -1 refused.) */
inline int pf_FarmWorkerVerdictAfterSetup(int verdictBefore)
{
    (void)verdictBefore;
    return 0;
}

//---------------------------------------------------------------------------
// A request that failed, and a rider.
//---------------------------------------------------------------------------
/** Do a request's prices stay the leaf's current ones once its solve has failed? No: the request is answered by the
 *  failure record, and nothing may solve its prices again as if they had just arrived. */
inline bool pf_PricesStayCurrentAfterFailure()
{
    return false;
}

/** A certification rider forces the certification whatever the candidate's solve did: a candidate that failed is no
 *  answer, and the certifier, where one is configured, is still owed its solve. */
inline bool pf_CandidateFailureGoesToCertifier(bool riderRequested, bool certifierConfigured)
{
    return riderRequested && certifierConfigured;
}

//---------------------------------------------------------------------------
// A solve a command began.
//---------------------------------------------------------------------------
/**
 * Does this action's failure send the leaf back to idle? The command that begins a solve moves the machine to
 * its running state before the solve runs. Where that solve fails -- there are no prices to solve against --
 * the leaf must not stay there: it returns to idle by the solver-failure event, as a solve begun by prices
 * does from its own path.
 */
inline bool pf_FailedCommandSolveReturnsToIdle(const std::string& actionName, int actionStatus)
{
    return actionStatus != 0 && actionName == "begin_subproblem_solve";
}

#endif
