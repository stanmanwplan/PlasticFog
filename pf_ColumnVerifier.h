//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_ColumnVerifier.h -- THE master-side re-verification of a proposed column,
// stated exactly once, as pure arithmetic over plain std types.
//
// pf_DecompApp calls it on every candidate a farm proposes, before a DecompVar
// is built, and pf_ColumnVerifier_Tests pins it with a golden boundary table,
// because the arithmetic that decides whether a speculative column may become
// a variable is exactly the arithmetic that must be right before anything
// speculative is switched on.
//
// WHY THIS EXISTS AT ALL -- speculative_farming.md s2, in one sentence:
//
//     "SPECULATIVE" DESCRIBES THE GENERATOR, NEVER THE DATA.
//
// A farmed column comes out of a process the master does not trust -- a
// perturbed reduced-cost vector, an inexact solve, a heuristic, a device whose
// arithmetic has never been measured against this problem class. What makes it
// admissible is not that the process is trustworthy. It is that the column is
// re-verified master-side against the round's TRUE reduced-cost vector before a
// DecompVar is ever built. This header is that re-verification.
//
// IT IS THE SAME ARITHMETIC DIP ALREADY DOES, and that is the point. In
// pf_DecompApp::buildVarForBlock the accepted column's reduced cost is
//
//     varRedCost = sum over the column's support of redCostX[ind] * elem
//
// DecompAlgo::solveRelaxed then subtracts the block's convexity dual alpha for
// a DecompVar_Point column, and DecompAlgo::generateVars admits it iff the
// result is < -m_param.RedCostEpsilon. Written as this header's contract, that
// is: value = the dot product; ADMIT iff value < alpha - RedCostEpsilon. So
// `threshold` is the convexity dual and `tolerance` is RedCostEpsilon, and a
// call site that passed anything else would be verifying a different question
// from the one DIP will ask about the same column.
//
// WHY THE CALLER OWNS THE THRESHOLD. The convexity dual is a property of the
// ROUND and of the BLOCK, and it lives on the master where the RMP is solved.
// A verifier that fetched it would need to know what a block is, what a round
// is, and which master it belongs to. This one does pure arithmetic on numbers
// it is handed, which is what makes it testable without a constellation, a
// solver, a document or a DDS domain -- and what makes its boundary table a
// table of numbers rather than a scenario.
//
// WHY IT IS NOT COUPLED TO ANY ENGINE TYPE. Deliberately plain
// std::vector<int> / std::vector<double> / double, and NOT
// pf_EngineSolveResult, pf_SubprobSolution or any Osi type. The verifier's
// whole job is to be independent of whatever produced the column: a verifier
// that took the producer's own result type would be one refactor away from
// reading the producer's own claim about itself.
//
// WHY IT DOES NOT CONSULT A CAPABILITY. The verifier is
// forward: the verifier is CAPABILITY-AGNOSTIC. Whether the engine that
// produced the column reports lp, proofStatuses or anything else changes
// nothing about whether this column, on this vector, improves. Capability
// decides who may make the NEGATIVE claim (speculative_farming.md s1); it
// decides nothing about a positive proposal, which is checkable.
//
// HEADER-ONLY, std types only, no PlasticFog include -- the same reason
// pf_SpeculationPrng.h is: usable from the master, from a DDS-free unit target
// that links nothing, and hand-checkable from the source.
//
// WHAT THIS HEADER IS NOT. It is not a column pool, a distinctness hash, a
// feasibility check or a stamp emitter. It answers one question about one
// candidate. In particular it does NOT re-check the column's feasibility for
// the block: v1 trusts the child's block feasibility because the child solved
// the block's own constraints and the master does not hold them
// (speculative_farming.md s7 item 8), and a header that pretended otherwise
// would be claiming a check it does not perform.

#ifndef PF_COLUMN_VERIFIER_H
#define PF_COLUMN_VERIFIER_H

#include <cmath>
#include <cstddef>
#include <vector>

/**
 * The outcome of verifying one proposed column.
 *
 * THE TWO REJECTION KINDS ARE DISTINCT VALUES AND ARE NEVER CONFLATED. This is
 * the D2 rule of speculative_farming.md s2 expressed in the type system, and
 * collapsing them would be the single most damaging simplification available
 * here: a farm whose engine had an indexing defect would report a plausible-looking
 * rejection rate and nothing would ever fail.
 *
 *   REJECT_NONIMPROVING   benign and EXPECTED. The candidate is a real column
 *                         of the block whose reduced cost against the TRUE
 *                         vector does not improve -- a perturbed view found a
 *                         vertex the true view does not want. This is the
 *                         normal cost of farming. It is counted, not hidden.
 *
 *   REJECT_COST_MISMATCH  MUST BE 0 IN-SYSTEM. The child's own claim about the
 *                         candidate's reduced cost disagrees with the master's
 *                         recomputation against the true vector. That is a
 *                         defect in transport, in indexing, or in an engine's
 *                         arithmetic -- not a fact about the problem. It is an
 *                         alarm, not a statistic.
 *
 *   REJECT_MALFORMED      DECLARED AS AN ADDITION beyond the specification, with
 *                         its reason, rather than slipped in. The point arrives
 *                         from a process the master does not trust; a verifier
 *                         that indexed out of bounds on a mis-sized or
 *                         mis-indexed reply would be the one component in the
 *                         system that could be made to misbehave by the very
 *                         data it exists to distrust. So a support whose index
 *                         and value arrays differ in length, or that names an
 *                         index outside the round's reduced-cost vector, is
 *                         REJECTED as malformed rather than read. It is a third
 *                         distinct value for the same reason the other two are
 *                         distinct: a malformed reply and a non-improving one
 *                         are different events and must not share a counter.
 */
enum class pf_ColumnVerdict
{
    ADMIT,
    REJECT_NONIMPROVING,
    REJECT_COST_MISMATCH,
    REJECT_MALFORMED
};

/**
 * What the verifier computed, carried out alongside the verdict so that a
 * rejection can be reported with its evidence rather than as a bare word.
 *
 *   trueReducedCost   the master's own recomputation over the true vector
 *   discrepancy       claimed - trueReducedCost, or 0.0 when nothing is
 *                     claimed. Signed on purpose: the direction of a mismatch
 *                     is the first thing anybody diagnosing one wants
 *   claimChecked      whether a claimed value is supplied and compared
 */
struct pf_ColumnVerification
{
    pf_ColumnVerdict verdict = pf_ColumnVerdict::REJECT_MALFORMED;
    double trueReducedCost = 0.0;
    double discrepancy = 0.0;
    bool claimChecked = false;
};

/**
 * Verifies one proposed column against the round's TRUE reduced-cost vector.
 *
 * @param indices        the point's support, as column indices into
 *                       `reducedCost`. Must be the same length as `values`.
 * @param values         the point's coefficients, positionally paired with
 *                       `indices`.
 * @param reducedCost    the round's TRUE reduced-cost vector, DENSE and indexed
 *                       the same way -- the vector the master published at
 *                       exchange k = 1, never a perturbed one.
 * @param threshold      the improvement threshold exactly as the call site
 *                       supplies it. At a DIP price subproblem this is the
 *                       block's convexity dual alpha; see the header comment.
 * @param tolerance      the improvement tolerance. At a DIP price subproblem
 *                       this is m_param.RedCostEpsilon (0.0001 by default).
 *                       A LARGER tolerance TIGHTENS the test (the limit moves
 *                       down); a NEGATIVE tolerance LOOSENS it (the limit moves
 *                       up, and a column that does not beat the threshold at
 *                       all can be admitted). Both are legal and neither is
 *                       forbidden here: the direction is the caller's policy,
 *                       and it is stated so that a call site choosing one knows
 *                       which way it moved.
 * @param claimedValue   the child's own claim about this column's reduced cost
 *                       against the true vector, if it made one.
 * @param claimTolerance how far the claim may differ from the recomputation
 *                       before it is a REJECT_COST_MISMATCH. Ignored unless
 *                       `hasClaim`.
 * @param hasClaim       whether `claimedValue` is supplied at all. A child
 *                       that claims nothing is not thereby suspect: at k = 1
 *                       today's replies carry no reduced cost and the master
 *                       computes it, which is the frozen path.
 *
 * THE ARITHMETIC:
 *
 *     trueReducedCost = sum over the support of reducedCost[i] * value[i]
 *
 * THE ORDER OF THE TESTS IS PART OF THE CONTRACT. The cost-mismatch test is
 * evaluated FIRST whenever a claim is supplied, BEFORE the improvement test.
 * A column whose claim disagrees with the recomputation is evidence of a defect
 * whether or not it happens to improve, and a mismatch that improved would
 * otherwise be silently admitted -- which is exactly the column an indexing defect
 * produces.
 *
 * DUPLICATE SUPPORT ACCUMULATES. An index that appears twice contributes twice:
 * the sum is taken over the arrays as given, with no de-duplication. That is
 * the arithmetic of the dense point the indices and values DESCRIBE, and it is
 * what DIP's own fillDenseArr would produce. It is stated here because the
 * alternative -- silently keeping the last value for a repeated index -- is a
 * defensible choice that would make this function disagree with DIP about the
 * same reply, and a verifier that disagrees with the thing it verifies for is
 * worse than no verifier.
 *
 * THE EMPTY POINT is legal and has a defined outcome: an empty support sums to
 * exactly 0.0, so it is ADMITTED iff 0.0 < threshold - tolerance and rejected
 * as non-improving otherwise. It is NOT special-cased into a rejection, because
 * an empty support means "the zero point", and whether the zero point improves
 * is a question about the threshold rather than about the point. A child that
 * meant "I have nothing" made an emptiness CLAIM, which is a different message
 * on a different path and is not this function's subject.
 */
inline pf_ColumnVerification pf_VerifyColumn(const std::vector<int>& indices,
                                             const std::vector<double>& values,
                                             const std::vector<double>& reducedCost,
                                             double threshold,
                                             double tolerance,
                                             double claimedValue = 0.0,
                                             double claimTolerance = 0.0,
                                             bool hasClaim = false)
{
    pf_ColumnVerification out;

    if (indices.size() != values.size())
    {
        out.verdict = pf_ColumnVerdict::REJECT_MALFORMED;
        return out;
    }

    double sum = 0.0;
    for (std::size_t k = 0; k < indices.size(); ++k)
    {
        const int index = indices[k];
        if (index < 0 || static_cast<std::size_t>(index) >= reducedCost.size())
        {
            out.verdict = pf_ColumnVerdict::REJECT_MALFORMED;
            return out;
        }
        sum += reducedCost[static_cast<std::size_t>(index)] * values[k];
    }

    out.trueReducedCost = sum;

    // A sum that is not a number says nothing about the point (its terms overflowed, or one of them is not
    // finite): it is not compared with the threshold, and the point is refused as malformed.
    if (!std::isfinite(sum))
    {
        out.verdict = pf_ColumnVerdict::REJECT_MALFORMED;
        return out;
    }

    if (hasClaim)
    {
        out.claimChecked = true;
        out.discrepancy = claimedValue - sum;
        const double magnitude = out.discrepancy < 0.0 ? -out.discrepancy : out.discrepancy;
        // a claim that is not a number agrees with nothing: the comparison is written so that NaN refuses
        if (!(magnitude <= claimTolerance))
        {
            out.verdict = pf_ColumnVerdict::REJECT_COST_MISMATCH;
            return out;
        }
    }

    // the algorithm's own form -- (reduced cost - alpha) < -epsilon -- so the two cannot part in the last bit
    out.verdict = ((sum - threshold) < -tolerance)
                      ? pf_ColumnVerdict::ADMIT
                      : pf_ColumnVerdict::REJECT_NONIMPROVING;
    return out;
}

/**
 * The verdict's spelling, for a stamp or a test message. One place, so two
 * emitters cannot name the same outcome differently -- the drift
 * we_campaign_close.md s5.3 calls the campaign's sharpest lesson.
 */
inline const char* pf_ColumnVerdictName(pf_ColumnVerdict verdict)
{
    switch (verdict)
    {
    case pf_ColumnVerdict::ADMIT:                return "admitted";
    case pf_ColumnVerdict::REJECT_NONIMPROVING:  return "rejected_nonimproving";
    case pf_ColumnVerdict::REJECT_COST_MISMATCH: return "rejected_cost";
    case pf_ColumnVerdict::REJECT_MALFORMED:     return "rejected_malformed";
    }
    return "rejected_malformed";
}

#endif   // PF_COLUMN_VERIFIER_H
