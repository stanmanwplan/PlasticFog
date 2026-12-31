//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include <cmath>

/**
 * THE ENVELOPE'S RELATIVE GAP, defined once.
 *
 *     gap = |UB - LB| / max(1.0, |UB|)   when both the incumbent and the bound exist
 *     gap = 0.0                          when either is absent
 *
 * pf_Results_Types.h documents `gap` as "the relative gap; 0.0 when either the
 * objective or the bound is absent". A ZERO incumbent is a legal objective,
 * not a missing one, so the division is not guarded by |UB| > 1e-12 -- that
 * would read incumbent 0 with bound -5 as a closed gap, 0.0. The
 * max(1.0, |UB|) denominator is the usual MIP convention: it is the plain
 * relative gap whenever |UB| >= 1, and below 1 it degrades to the absolute gap
 * instead of dividing by a number near zero.
 *
 * Used at both envelopes pf_RmpService_Solver_Manager publishes: the
 * price-directed one (the root's and a mid's node envelope, the DIP publish)
 * and the resource-directed one, which passes the Benders loop's
 * upper and lower bound with their own presence facts. pf_BendersOutcome::gap,
 * the difference the loop converges on, is not published.
 */
inline double pf_RelativeGap(double incumbent, double bound, bool haveIncumbent, bool haveBound)
{
    if (!haveIncumbent || !haveBound) return 0.0;
    return std::fabs(incumbent - bound) / std::fmax(1.0, std::fabs(incumbent));
}
