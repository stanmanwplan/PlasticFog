//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_ResourceRules.h -- RULES OF THE RESOURCE PATH'S ANSWERS, each a function of exactly what it reads, so that the
// master's manager (pf_RmpService_Solver_Manager.cpp) and a test call the same sentence.

#ifndef PF_RESOURCE_RULES_H
#define PF_RESOURCE_RULES_H

#include "pf_Results_Types.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

//---------------------------------------------------------------------------
// The status word of a resource master's envelope.
//---------------------------------------------------------------------------
enum class pf_ResourceEndRule
{
    None,                   // the loop's own word stands
    GapWithholdsOptimal,    // `optimal` taken back: the objective lies above the bound by more than the stop tolerance
    BudgetEndSaidNothing,   // a limit ended the loop with neither a bound nor an incumbent
    RelaxationUnbounded     // the loop's cut master is unbounded, which is said of a relaxation
};

struct pf_ResourceEnd
{
    pf_SolveStatus     status = pf_SolveStatus::Unknown;
    pf_ResourceEndRule rule = pf_ResourceEndRule::None;
    double             gap = 0.0;          // objective - bound, where the gap rule read them
    double             tolerance = 0.0;    // what it is held against
};

/** Is this a number an envelope has in hand: finite and inside the range a solver's infinity leaves. */
inline bool pf_ResourceValueInHand(double value)
{
    return std::isfinite(value) && std::fabs(value) < 1.0e+30;
}

/**
 * THE STATUS WORD A RESOURCE MASTER PUBLISHES: its loop's own, but for three rules the contract holds every envelope
 * to (docs/configuration/correctness_contract.md).
 *
 *   THE STATUS WORD OBEYS THE GAP. The loop converges on its children's recourse less the epigraph, unscaled; the
 *   published gap is the epigraph's weight times that, and can exceed the stop tolerance. An envelope about to say
 *   `optimal` while its objective lies above its bound by more than stopTol x max(1, |objective|) says `feasible`.
 *
 *   A LIMIT THAT LEFT NOTHING SAYS NOTHING. A limit of time or of rounds that ended the loop with neither a bound nor
 *   an incumbent in hand is `unknown`, whatever kind of limit it is.
 *
 *   AN UNBOUNDED CUT MASTER PROVES NOTHING. The loop's master is the problem without what its children have not yet
 *   said: unbounded, it is a relaxation that is unbounded, and `unbounded` is the word for a PROBLEM proved so. The
 *   envelope says `unknown`; the loop's own sentence stays among its diagnostics.
 */
inline pf_ResourceEnd pf_ResourceEndStatus(pf_SolveStatus loopStatus, double objective, double bound,
                                           bool incumbentStands, double stopTol)
{
    pf_ResourceEnd end;
    end.status = loopStatus;
    if (loopStatus == pf_SolveStatus::Optimal)
    {
        if (pf_ResourceValueInHand(objective) && pf_ResourceValueInHand(bound))
        {
            end.gap = objective - bound;
            end.tolerance = stopTol * std::max(1.0, std::fabs(objective));
            if (end.gap > end.tolerance)
            {
                end.status = pf_SolveStatus::Feasible;
                end.rule = pf_ResourceEndRule::GapWithholdsOptimal;
            }
        }
    }
    else if (loopStatus == pf_SolveStatus::TimeLimit || loopStatus == pf_SolveStatus::IterationLimit)
    {
        if (!pf_ResourceValueInHand(bound) && !incumbentStands)
        {
            end.status = pf_SolveStatus::Unknown;
            end.rule = pf_ResourceEndRule::BudgetEndSaidNothing;
        }
    }
    else if (loopStatus == pf_SolveStatus::Unbounded)
    {
        end.status = pf_SolveStatus::Unknown;
        end.rule = pf_ResourceEndRule::RelaxationUnbounded;
    }
    return end;
}

//---------------------------------------------------------------------------
// The cost a child's answer adds into its parent's incumbent.
//---------------------------------------------------------------------------
/**
 * A feasible answer carries two costs. rowCost is the value its row takes at the allocation: what the parent's
 * loop holds its epigraph against. replyCost is the cost beside the reply: what the child's own point costs.
 * For a leaf they are one number. A child that is itself a master sends its lower bound as the row's and its
 * incumbent's as the reply's, and they differ by that master's own gap.
 *
 * The parent's incumbent is made of costs some point attains, so it adds the reply's cost wherever that stands
 * above the row's by more than arithmetic noise (1e-9 of the row's magnitude); otherwise the row's own, to the
 * bit. A reply's cost below its row's is never taken: the row is a bound on it.
 */
inline double pf_AnswerCostForIncumbent(double rowCost, double replyCost)
{
    if (!std::isfinite(replyCost)) return rowCost;
    return (replyCost - rowCost > 1.0e-9 * std::max(1.0, std::fabs(rowCost))) ? replyCost : rowCost;
}

//---------------------------------------------------------------------------
// The one row that stands for every child's recourse.
//---------------------------------------------------------------------------
/**
 * Is the aggregate optimality row formed this round? The epigraph stands for the SUM of the children's recourse,
 * and the row bounding it is the sum of the children's rows: it is a bound on the sum only when EVERY child gave
 * its term. A child that answered feasible with no row has a cost in the sum and no term in the row -- the row of
 * the others would then bound the whole by a part -- so the row is not formed, and the round cannot close on it.
 */
inline bool pf_AggregateRowStands(int termsGiven, std::size_t children, bool everyChildAnswered, bool everyChildFeasible)
{
    return termsGiven > 0 && static_cast<std::size_t>(termsGiven) == children && everyChildAnswered && everyChildFeasible;
}

#endif
