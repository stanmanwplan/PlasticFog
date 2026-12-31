//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_DualTrace.h -- the DUAL TRACE and DIRECTED
// SPECULATION, behind environment variables, stated exactly once.
//
// TEST HOOKS. They answer two questions
// about depth-4 non-convergence:
//
//
//   (1) WHAT DO THE DUALS DO during the level-1 mid's 974-round plateau?
//       conv1 read the plateau off the master-objective record alone and could
//       say only that the price vectors the mid sent were all distinct. No
//       stream carried the master dual vector, so "dual-degenerate stall"
//       is inferred from the columns, never seen in the duals themselves.
//
//   (2) DOES DIRECTED SPECULATION SHORTEN IT? The speculative farm's
//       exchanges k = 2..K price against vectors the master chooses freely
//       (today: random perturbations of the true reduced costs). Column
//       generation's textbook answer to a degenerate stall is to price
//       against a STEADY or CENTRAL dual vector instead of the arbitrary
//       corner the simplex returns each round (Wentges smoothing; du Merle's
//       stabilized column generation). The farm's shape already admits that:
//       exchange k = 1 carries the TRUE vector and alone decides termination,
//       and every farmed column is re-verified at its TRUE reduced cost
//       before DIP ever sees it.
//
// THE GATE RULE, which both rest on:
//
//     PF_TEST_DUAL_TRACE=1 (the trace), PF_TEST_DUAL_TRACE=2 (the trace plus a
//     per-round dump of the whole dual vector) and PF_TEST_DIRECTED_FARM=1
//     (the directed vectors), read by the MASTER processes alone -- root and
//     mids, both of which run pf_DecompApp. With every variable unset, every
//     code path is exactly today's: no record below is written, no member
//     below is read, and the farm perturbs exactly as it always has.
//
//     PF_TEST_DIP_DUAL_STAB=<alpha> is the third, OPTIONAL arm: it files DIP's
//     OWN Wentges smoothing (DecompParam.h's DualStab and DualStabAlpha) from
//     pf_RmpService_Solver_Manager.cpp's parameter block. Unset, nothing is
//     filed and DIP keeps its default DualStab 0.
//
// Each gate is read ONCE per process, into a function-local static, for the
// reason pf_DecompApp::subprobReplyTimeoutSeconds() reads its own knob once: a
// getenv on a pricing path is a per-round cost and a per-round chance for two
// rounds of one run to disagree about what the run is doing.
//
// WHY BLENDING THE VECTOR IS PRICING AT BLENDED DUALS. The round's reduced
// cost slice is redCostX = c - u'A and the block's convexity dual is
// alpha_b = u[nBaseRows + b]; both are AFFINE in u (redCostX affine, alpha_b
// linear). So for any weight a,
//
//     a * (c - u1'A) + (1 - a) * (c - u2'A) = c - (a*u1 + (1-a)*u2)'A
//     a * alpha_b(u1) + (1 - a) * alpha_b(u2) = alpha_b(a*u1 + (1-a)*u2)
//
// -- the blended slice IS the slice of the blended duals, and the blended alpha
// IS that vector's own alpha. That is why the directed exchanges must send the
// BLENDED alpha and not the true one: the child's "no improving column at
// alpha" test then asks a question about the vector it is actually sent.
// (The momentum vector current + 0.5*(current - previous) is the blend with
// weights 1.5 and -0.5, an extrapolation, and the identity holds there too.)
// NOTHING downstream is blended: pf_VerifyColumn re-verifies every returned
// column against the TRUE dense slice at the TRUE threshold, and DIP's own
// untouched acceptance test is still the final arbiter.

#ifndef PF_DUAL_TRACE_H
#define PF_DUAL_TRACE_H

#include <cstdlib>
#include <string>

/**
* THE TRACE GATE: 0 (off, every inherited run), 1 (one dualtrace record per
* round per master) or 2 (1, plus the whole dual vector dumped per round).
* Read once per process.
*/
inline int pf_DualTraceLevel()
{
    static const int level = []() -> int
    {
        const char* const raw = std::getenv("PF_TEST_DUAL_TRACE");
        if (raw == nullptr) return 0;
        const std::string value(raw);
        if (value == "1") return 1;
        if (value == "2") return 2;
        return 0;
    }();
    return level;
}

/**
* THE DIRECTED-FARM GATE: true iff PF_TEST_DIRECTED_FARM is exactly "1".
* Read once per process.
*/
inline bool pf_DirectedFarmEnabled()
{
    static const bool enabled = []() -> bool
    {
        const char* const raw = std::getenv("PF_TEST_DIRECTED_FARM");
        return (raw != nullptr) && (std::string(raw) == "1");
    }();
    return enabled;
}

/**
* THE DIP-SMOOTHING ARM: the alpha to file as DualStabAlpha, or a NEGATIVE
* value when PF_TEST_DIP_DUAL_STAB is unset or unreadable -- in which case
* nothing is filed and DIP keeps DualStab 0. Read once per process.
*/
inline double pf_DipDualStabAlpha()
{
    static const double alpha = []() -> double
    {
        const char* const raw = std::getenv("PF_TEST_DIP_DUAL_STAB");
        if (raw == nullptr) return -1.0;
        try
        {
            const double parsed = std::stod(std::string(raw));
            if (parsed <= 0.0 || parsed >= 1.0) return -1.0;
            return parsed;
        }
        catch (...)
        {
            return -1.0;
        }
    }();
    return alpha;
}

/**
* THE POLICY of a farmed exchange, for the farm_k record. `random` is today's
* perturbation, which a directed run still uses on a round with no history.
*/
enum class pf_FarmPolicy
{
    Random,
    Smooth,
    Center,
    Momentum
};

inline const char* pf_FarmPolicyName(pf_FarmPolicy policy)
{
    switch (policy)
    {
        case pf_FarmPolicy::Smooth:   return "smooth";
        case pf_FarmPolicy::Center:   return "center";
        case pf_FarmPolicy::Momentum: return "momentum";
        default:                         return "random";
    }
}

/**
* THE DIRECTED POLICY FOR EXCHANGE k, the table of the directed policy:
* k = 2 SMOOTHED, k = 3 CENTER-HEAVY, k = 4 MOMENTUM. An exchange
* beyond k = 4 keeps today's random perturbation, so a directed run at K > 4
* is today's farm from k = 5 on rather than an undefined one.
*/
inline pf_FarmPolicy pf_DirectedPolicyFor(unsigned long k)
{
    switch (k)
    {
        case 2UL: return pf_FarmPolicy::Smooth;
        case 3UL: return pf_FarmPolicy::Center;
        case 4UL: return pf_FarmPolicy::Momentum;
        default:  return pf_FarmPolicy::Random;
    }
}

/**
* THE BLEND WEIGHT ON THE CENTER for a directed policy: v = w*center +
* (1-w)*current for smooth and center, and the momentum vector written as the
* same blend with w = -0.5 (v = 1.5*current - 0.5*previous, where the
* "center" slot carries the PREVIOUS vector rather than the running centre).
*/
inline double pf_DirectedWeight(pf_FarmPolicy policy)
{
    switch (policy)
    {
        case pf_FarmPolicy::Smooth:   return 0.5;
        case pf_FarmPolicy::Center:   return 0.9;
        case pf_FarmPolicy::Momentum: return -0.5;
        default:                         return 0.0;
    }
}

/** The centre's exponential-moving-average decay: center = 0.8*center + 0.2*current. */
inline double pf_CenterDecay() { return 0.8; }

#endif // PF_DUAL_TRACE_H
