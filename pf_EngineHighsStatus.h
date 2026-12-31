//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_EngineHighsStatus.h -- THE HiGHS STATUS MAP: what pf_Engine_Highs reports a HiGHS model status as, in the
// seam's vocabulary (pf_SolverEngine.h).
//
// A header of its own, beside pf_Engine_Highs.h rather than in it, because the map needs HiGHS's status enum and
// pf_Engine_Highs.h keeps HiGHS out of its consumers. Inline, so the HiGHS math gate
// (tests/unit/pf_EngineHighs_MathGate_Tests.cpp) holds this map itself to its table without linking the engine layer.

#ifndef PF_ENGINE_HIGHS_STATUS_H
#define PF_ENGINE_HIGHS_STATUS_H

#include "pf_SolverEngine.h"

#include <Highs.h>

/**
 * The status map. The vocabulary on the left is HiGHS's; the one on the right
 * is the seam's, which is the vocabulary the inventoried call sites branch on.
 *
 * kUnbounded maps to DualInfeasible because that is what "unbounded" means for
 * the site that asks: pf_BendersMaster's LP branch treats an unbounded master
 * before the first optimality cut as a real, reportable outcome via
 * isProvenDualInfeasible(). kUnboundedOrInfeasible is deliberately NOT folded
 * into either one -- the solver is declining to say which, and inventing an
 * answer here is precisely the failure this seam exists to prevent.
 */
inline pf_EngineStatus pf_EngineStatusFromHighs(HighsModelStatus status)
{
    switch (status)
    {
        case HighsModelStatus::kOptimal:     return pf_EngineStatus::Optimal;
        case HighsModelStatus::kInfeasible:  return pf_EngineStatus::PrimalInfeasible;
        case HighsModelStatus::kUnbounded:   return pf_EngineStatus::DualInfeasible;

        case HighsModelStatus::kNotset:
        case HighsModelStatus::kLoadError:
        case HighsModelStatus::kModelError:
        case HighsModelStatus::kPresolveError:
        case HighsModelStatus::kSolveError:
        case HighsModelStatus::kPostsolveError:
            return pf_EngineStatus::NotSolved;

        default:
            // kUnboundedOrInfeasible, every limit, kModelEmpty, kUnknown.
            return pf_EngineStatus::Unknown;
    }
}

#endif   // PF_ENGINE_HIGHS_STATUS_H
