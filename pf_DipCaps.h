//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_DipCaps -- the ONE place a DIP campaign's caps are filed.
//
// THE CAPS. Three DIP settings bound a campaign, and each reaches DIP through
// the UtilParameters the algorithm is built from:
//
//   TotalPriceItersLimit  DECOMP section. DIP's cumulative price-call cap for
//                         a node (a DecompParam.h member), compared in
//                         DecompAlgo.cpp, phaseUpdate(). The root's outer cap
//                         (execution.maxIterations) and a mid's inner
//                         cap (innerSolvePolicy) are both this key; the
//                         builder stamps the first on the root alone, so the
//                         two never compete.
//   nodeLimit             ALPS section. 0 with a cap, so a capped node 0 is
//                         left pregnant and Alps exits NodeLimit instead of
//                         re-processing it with a fresh counter (measured
//                         at the root and at a mid; the
//                         evidence is at DecompAuto()).
//   TimeLimit             DECOMP section. execution.timeLimitSeconds,
//                         the root's only; AlpsDecompModel.cpp hands the
//                         residual to Alps.
//
// WHY EVERY KEY ON EVERY CALL. The service builds ONE UtilParameters per
// process (App_Rmp_Service.cpp), and every campaign of that process -- a
// root's every submission, a mid's every inner campaign -- is built from it.
// UtilParameters::Add() overwrites a key and nothing ever removes one, so a
// key filed for a capped campaign stays filed for the next. This function
// therefore files all three keys every time: the requested value when a cap
// is given, and DIP's OWN default when it is not, so an uncapped campaign
// reads exactly what a process that never filed the key would read.
//
// DIP's defaults, as the vendor tree states them (read, never guessed):
//   TotalPriceItersLimit = COIN_INT_MAX   DecompParam.h, setDefaults()
//   TimeLimit            = DecompBigNum   DecompParam.h, setDefaults(); Decomp.h
//                                         `const double DecompBigNum = 1.0e21;`
//   nodeLimit            = ALPS_INT_MAX   AlpsDecompParam.h, getSettings()
//                                         `GetSetting("nodeLimit", ALPS_INT_MAX, sec)`;
//                                         Alps.h `#define ALPS_INT_MAX COIN_INT_MAX`
//
// NOT HERE, ON PURPOSE. DIP's LogLevel / LogDebugLevel (the knobs
// PF_DIP_LOG_LEVEL / PF_DIP_LOG_DEBUG_LEVEL) are filed once per process by
// App_Rmp_Service.cpp and are PROCESS-LIFETIME by design: a measurement run
// raises them for the whole run. They are not caps and are never reset.
//
// HEADER-ONLY and pure: a function of its arguments and the UtilParameters it
// writes, exercised by pf_MidPricing_Tests without a constellation.

#ifndef PF_DIP_CAPS_H
#define PF_DIP_CAPS_H

#include <coin/Alps.h>
#include <coin/Decomp.h>
#include <coin/DecompAlgo.h>
#include <coin/UtilParameters.h>

#include <sstream>
#include <string>

#include "pf_NodeLimit.h"   // a capped campaign's ALPS node limit hook

/** What one campaign asks DIP to stop at. 0 means "no cap" for both. */
struct pf_DipCaps
{
    /** TotalPriceItersLimit: the root's maxIterations or a mid's inner cap. */
    int    priceItersLimit = 0;
    /** TimeLimit, in seconds. */
    double timeLimitSeconds = 0.0;
    /**
     * A MID's inner cap counts from its first feasible incumbent.
     * Set, the price cap is NOT filed here -- TotalPriceItersLimit goes in at
     * DIP's default and the inner app arms it at run time
     * (pf_ArmInnerCapAtIncumbent() below) -- while nodeLimit is still 0,
     * because ALPS reads that key ONCE, when the search starts
     * (AlpsKnowledgeBrokerSerial::rootSearch() passes it to exploreSubTree() by
     * value), so it cannot be armed later. The root's cap never sets it.
     */
    bool   priceCapArmedAtIncumbent = false;
};

/** DIP's own defaults for the three keys; see the header comment. */
inline const int    PF_DIP_DEFAULT_TOTAL_PRICE_ITERS_LIMIT = COIN_INT_MAX;
inline const int    PF_DIP_DEFAULT_ALPS_NODE_LIMIT         = ALPS_INT_MAX;
inline const double PF_DIP_DEFAULT_TIME_LIMIT              = DecompBigNum;

/** Files the campaign's caps into \p utilParam. */
inline void pf_FileDipCaps(UtilParameters& utilParam, const pf_DipCaps& caps)
{
    const bool capped = caps.priceItersLimit > 0;
    const bool filePriceCap = capped && !caps.priceCapArmedAtIncumbent;
    const std::string priceText = std::to_string(
        filePriceCap ? caps.priceItersLimit : PF_DIP_DEFAULT_TOTAL_PRICE_ITERS_LIMIT);
    // THE NODE LIMIT'S TEST HOOK. A capped campaign files 0; with
    // PF_TEST_NODE_LIMIT declared it files that value instead, so the
    // behaviour the tree's comment ascribes to nodeLimit 1 -- the capped root
    // re-processed with fresh counters, ending `Optimal` on a spurious
    // infeasible fathom -- can be SEEN on this build beside what 0 produces.
    // An UNCAPPED campaign is untouched. Unset, this is one comparison
    // against a function-local static and the text is "0" exactly as before.
    const int cappedNodeLimit =
        pf_NodeLimitDeclared() ? pf_NodeLimitValue() : 0;
    const std::string nodeText = std::to_string(
        capped ? cappedNodeLimit : PF_DIP_DEFAULT_ALPS_NODE_LIMIT);
    utilParam.Add(NULL, "TotalPriceItersLimit", priceText.c_str());
    utilParam.Add("ALPS", "nodeLimit", nodeText.c_str());

    // 17 significant digits round-trip a double, so the default 1e+21 reads
    // back as exactly DecompBigNum.
    std::ostringstream timeText;
    timeText.precision(17);
    timeText << ((caps.timeLimitSeconds > 0.0) ? caps.timeLimitSeconds
                                                : PF_DIP_DEFAULT_TIME_LIMIT);
    utilParam.Add(NULL, "TimeLimit", timeText.str().c_str());
}

//---------------------------------------------------------------------------
// THE CAP STARTS AT THE FIRST FEASIBLE INCUMBENT.
//
// innerSolvePolicy's cap is N pricing rounds COUNTED FROM THE FIRST ROUND
// PRICED WITH A FEASIBLE INCUMBENT IN HAND: `single_iteration` is one round
// after the incumbent, `bounded_iterations` N is N after it. Before the
// incumbent the campaign is not capped at all, so a cap can never end an
// inner campaign before it has something to answer.
//
// WHERE THE MID SEES IT. DIP records an incumbent in DecompAlgo::m_xhatIPBest
// (getXhatIPBest(), public) from the master's own IP-feasibility check and from
// solveMasterAsMIP() on the first Phase II solve (DecompAlgo.cpp, processNode()
// and generateInitVars()); the inner app's batch pricing hook
// (solveRelaxedAll()) runs at every pricing round -- RoundRobinInterval 0 keeps
// doAllBlocks true -- AFTER that round's master solve and after processNode()
// in DecompAlgo.cpp has counted the round in priceCallsTotal. So the first hook
// call that sees getXhatIPBest() non-null is the first round priced with an
// incumbent in hand, and the cap is armed there:
//
//     TotalPriceItersLimit = priceCallsTotal + N - 1
//
// which phaseUpdate() (DecompAlgo.cpp, Phase II only) reaches after
// exactly N rounds, this one included. DIP's parameter block is written
// through getParam() -- a const reference to the algorithm's own non-const
// member, the value DIP compares -- once, on this campaign's thread.
//
// The rule is pure (pf_InnerCapArmStep()), so it is unit-tested without DIP;
// pf_ArmInnerCapAtIncumbent() is its one DIP adapter.
//---------------------------------------------------------------------------

/** One inner campaign's arming state. */
struct pf_InnerCapArm
{
    /** The policy's N: rounds after the first incumbent. 0 = no cap. */
    int  roundsAfterIncumbent = 0;
    /** Set on the round that armed the cap. */
    bool armed = false;
    /** DIP's priceCallsTotal in the round that armed it. */
    int  armedAtPriceCall = 0;
    /** The TotalPriceItersLimit filed when armed. */
    int  limit = 0;
};

/**
 * The rule, pure: given whether an incumbent exists in THIS pricing round and
 * DIP's priceCallsTotal for it, arms \p arm once. Returns true on the round
 * it arms (the caller files arm.limit); false before the incumbent, after
 * arming, and when there is no cap.
 */
inline bool pf_InnerCapArmStep(pf_InnerCapArm& arm, bool haveIncumbent, int priceCallsTotal)
{
    if (arm.roundsAfterIncumbent <= 0 || arm.armed || !haveIncumbent) return false;
    arm.armed = true;
    arm.armedAtPriceCall = priceCallsTotal;
    arm.limit = priceCallsTotal + arm.roundsAfterIncumbent - 1;
    return true;
}

/** The DIP adapter: called from an inner app's pricing hook, every round. */
inline bool pf_ArmInnerCapAtIncumbent(DecompAlgo* algo, pf_InnerCapArm& arm)
{
    if (algo == NULL) return false;
    if (!pf_InnerCapArmStep(arm, algo->getXhatIPBest() != NULL, algo->getPriceCallsTotal()))
    {
        return false;
    }
    const_cast<DecompParam&>(algo->getParam()).TotalPriceItersLimit = arm.limit;
    return true;
}

#endif // PF_DIP_CAPS_H
