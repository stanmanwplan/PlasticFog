//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// The cut algebra. Every sign here is derived in
// docs/design/benders_cut_algebra.md section 1 and checked against the 2x2 of
// section 2. Do not adjust one to make a lane green.

#include "pf_BendersCuts.h"
#include "pf_ImpliedBounds.h"   // the bounds a free recourse column's rows imply
#include "pf_ExactSum.h"   // the exact sum of products every proven sign rests on

#include <coin/OsiSolverInterface.hpp>
#include <coin/OsiClpSolverInterface.hpp>   // the engine limit on the Farkas program's solves
#include <coin/CoinMessageHandler.hpp>
#include <coin/CoinPackedMatrix.hpp>
#include <coin/CoinPackedVector.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <limits>
#include <memory>
#include <set>
#include <sstream>

namespace
{

// The zero band a Farkas ray's multipliers are judged against when the ray's
// orientation is decided. A multiplier inside it votes on nothing.
const double kSignTolerance = 1.0e-9;

// u, the unit roundoff of IEEE binary64 under rounding to nearest: 2^-53.
const double kUnitRoundoff = 1.1102230246251565e-16;

// The margin the Farkas program keeps between an unbounded column's weight and
// zero, as a fraction of the sum of the magnitudes of the terms that form the
// weight. The enclosure's own bound is gamma(2k) of that same sum, below 1e-9
// for any column of fewer than two million terms, so a weight the program
// keeps on its side is one the verification proves on its side.
const double kSignMargin = 1.0e-9;

// How far past a column's finite bound an allocated value may lie and still be the bound: the primal feasibility
// tolerance the master's engines state (Clp's and HiGHS's 1e-7), relative to the bound past 1. An engine holds a column
// inside its bounds only to that tolerance -- a basic value formed by one subtraction lands one rounding past the
// bound it sits on -- so such a value is taken AT the bound, as the certificate construction sets a multiplier to its
// bound, and the exact test that follows judges the value the column is set to.
const double kAllocationBoundSnap = 1.0e-7;

// gamma(m) = m u / (1 - m u): the classical bound on the relative error m
// rounded operations accumulate (Higham, Accuracy and Stability of Numerical
// Algorithms, 2nd ed., chapter 3).
double gammaOf(double m)
{
    const double mu = m * kUnitRoundoff;
    return mu / (1.0 - mu);
}

/**
 * A SUM OF TERMS, ENCLOSED. Every weight, reduced cost, coefficient,
 * right-hand side, support sum and activity in this file is formed here.
 *
 * Each product is split into its rounded value and its exact rounding error
 * (std::fma), each addition likewise (Knuth's TwoSum), and the errors are
 * summed beside the value: compensated summation, Ogita, Rump and Oishi's Dot2
 * (SIAM J. Sci. Comput. 26(6), 2005). bound() is a rigorous bound on
 * |value() - the exact sum of the exact terms|: gamma(2k) times the sum of the
 * k terms' magnitudes -- above Dot2's own bound, u |sum| + gamma(k)^2 times
 * that sum -- raised by the factor 1 + gamma(k + 8) so that the bound's own
 * evaluation in floating point cannot make it smaller (the k - 1 roundings of
 * the magnitudes' sum, the rounding of each magnitude, and six in the
 * expression), and by 2k times the smallest subnormal for products lost to
 * underflow. A term or a partial sum that overflows marks the sum not finite:
 * nothing it reports is then a number to use.
 */
class EnclosedSum
{
public:
    void addProduct(double a, double b)
    {
        if (a == 0.0 || b == 0.0) return;                  // an exact zero adds nothing and is not a term
        const double product = a * b;
        const double error = std::fma(a, b, -product);     // a * b = product + error exactly, barring underflow
        accumulate(product);
        m_Low += error;
        note(product);
        if (!std::isfinite(error)) m_Finite = false;
    }

    void add(double term)
    {
        if (term == 0.0) return;
        accumulate(term);
        note(term);
    }

    double value() const { return m_High + m_Low; }

    double bound() const
    {
        if (m_Terms == 0U) return 0.0;
        const double k = static_cast<double>(m_Terms);
        return gammaOf(2.0 * k) * m_Magnitude * (1.0 + gammaOf(k + 8.0))
            + 2.0 * k * std::numeric_limits<double>::denorm_min();
    }

    bool finite() const
    {
        return m_Finite && std::isfinite(m_Low) && std::isfinite(value()) && std::isfinite(bound());
    }

    double magnitude() const { return m_Magnitude; }

private:
    void accumulate(double x)
    {
        const double sum = m_High + x;
        const double part = sum - m_High;
        m_Low += (m_High - (sum - part)) + (x - part);
        m_High = sum;
    }

    void note(double term)
    {
        m_Magnitude += std::fabs(term);
        ++m_Terms;
        if (!std::isfinite(term) || !std::isfinite(m_High) || !std::isfinite(m_Magnitude)) m_Finite = false;
    }

    double m_High = 0.0;
    double m_Low = 0.0;
    double m_Magnitude = 0.0;
    std::size_t m_Terms = 0U;
    bool m_Finite = true;
};

// The exact sum of products (pf_ExactSum.h): the sign of every weight and reduced cost below is proven by it.
using ExactSum = pf_ExactSum;

// A computed value, a rigorous bound on its error, and -- where the exact sum decided it -- its exact sign.
struct Enclosure
{
    double value = 0.0;
    double error = 0.0;
    bool finite = true;
    bool signKnown = false;
    int sign = 0;
    bool exactZero() const { return signKnown ? sign == 0 : (value == 0.0 && error == 0.0); }
};

Enclosure enclosureOf(const EnclosedSum& sum)
{
    Enclosure enclosure;
    enclosure.value = sum.value();
    enclosure.error = sum.bound();
    enclosure.finite = sum.finite();
    return enclosure;
}

Enclosure enclosureOf(const EnclosedSum& sum, const ExactSum& exact)
{
    Enclosure enclosure = enclosureOf(sum);
    enclosure.signKnown = exact.known() && enclosure.finite;
    enclosure.sign = exact.sign();
    return enclosure;
}

// An upper bound on a sum, as one number: its value plus its error bound,
// moved up by one representable step so that the addition's own rounding
// cannot leave it below. Zero for a sum of no terms.
double upperOf(const EnclosedSum& sum)
{
    const double raw = sum.value() + sum.bound();
    return (raw == 0.0 && sum.bound() == 0.0) ? 0.0 : std::nextafter(raw, std::numeric_limits<double>::infinity());
}

// A lower bound on a sum, as one number (the mirror of upperOf).
double lowerOf(const EnclosedSum& sum)
{
    const double raw = sum.value() - sum.bound();
    return (raw == 0.0 && sum.bound() == 0.0) ? 0.0 : std::nextafter(raw, -std::numeric_limits<double>::infinity());
}

// A recourse column's weight under a ray, r'a_j: enclosed, and its sign exact.
Enclosure weightOf(const pf_RecourseColumn& column, const std::vector<double>& ray)
{
    EnclosedSum sum;
    ExactSum exact;
    for (std::size_t k = 0U; k < column.rowIndex.size(); ++k)
    {
        sum.addProduct(ray[column.rowIndex[k]], column.rowValue[k]);
        exact.addProduct(ray[column.rowIndex[k]], column.rowValue[k]);
    }
    return enclosureOf(sum, exact);
}

// A recourse column's reduced cost under duals, d_j = c_j - u'a_j: enclosed, and its sign exact.
Enclosure reducedCostOf(const pf_RecourseColumn& column, const std::vector<double>& duals)
{
    EnclosedSum sum;
    ExactSum exact;
    sum.add(column.cost);
    exact.add(column.cost);
    for (std::size_t k = 0U; k < column.rowIndex.size(); ++k)
    {
        sum.addProduct(-duals[column.rowIndex[k]], column.rowValue[k]);
        exact.addProduct(-duals[column.rowIndex[k]], column.rowValue[k]);
    }
    return enclosureOf(sum, exact);
}

// What an infinite bound requires of a value's sign, and what is known of it:
// the exact sign where the exact sum decided it, which is never unresolved;
// otherwise the enclosure, whose comparisons on value +- error are exact (where
// the two are within a factor of two the subtraction is exact, Sterbenz, and
// elsewhere rounding to nearest keeps the sign).
enum class SignNeed { None, NonPositive, NonNegative, Zero };
enum class SignProof { Proven, Wrong, Unresolved };

SignProof proveSign(const Enclosure& value, SignNeed need)
{
    if (need != SignNeed::None && value.signKnown)
    {
        const bool holds = (need == SignNeed::NonPositive) ? value.sign <= 0
                         : (need == SignNeed::NonNegative) ? value.sign >= 0
                                                           : value.sign == 0;
        return holds ? SignProof::Proven : SignProof::Wrong;
    }
    switch (need)
    {
    case SignNeed::NonPositive:
        if (value.value + value.error <= 0.0) return SignProof::Proven;
        return (value.value - value.error > 0.0) ? SignProof::Wrong : SignProof::Unresolved;
    case SignNeed::NonNegative:
        if (value.value - value.error >= 0.0) return SignProof::Proven;
        return (value.value + value.error < 0.0) ? SignProof::Wrong : SignProof::Unresolved;
    case SignNeed::Zero:
        if (value.exactZero()) return SignProof::Proven;
        return (std::fabs(value.value) > value.error) ? SignProof::Wrong : SignProof::Unresolved;
    case SignNeed::None:
        break;
    }
    return SignProof::Proven;
}

// Under a RAY the support max over [l, u] of w x is finite only where w <= 0
// against an infinite upper bound and w >= 0 against an infinite lower one.
SignNeed needUnderRay(const pf_RecourseColumn& column)
{
    const bool upperFinite = std::isfinite(column.upper);
    const bool lowerFinite = std::isfinite(column.lower);
    if (upperFinite && lowerFinite) return SignNeed::None;
    if (!upperFinite && !lowerFinite) return SignNeed::Zero;
    return upperFinite ? SignNeed::NonNegative : SignNeed::NonPositive;
}

// A column's bounds as an optimality cut takes them: its own, and for a FREE column the bounds its rows imply
// (pf_ImplyRecourseBounds), so a free column whose reduced cost is not exactly zero still has a side to take its term at.
double cutLowerOf(const pf_RecourseColumn& column)
{
    return (!std::isfinite(column.lower) && !std::isfinite(column.upper)) ? column.impliedLower : column.lower;
}
double cutUpperOf(const pf_RecourseColumn& column)
{
    return (!std::isfinite(column.lower) && !std::isfinite(column.upper)) ? column.impliedUpper : column.upper;
}

// Under DUALS the least value min over [l, u] of d x is finite only where
// d >= 0 against an infinite upper bound and d <= 0 against an infinite lower one.
SignNeed needUnderDuals(const pf_RecourseColumn& column)
{
    const bool upperFinite = std::isfinite(cutUpperOf(column));
    const bool lowerFinite = std::isfinite(cutLowerOf(column));
    if (upperFinite && lowerFinite) return SignNeed::None;
    if (!upperFinite && !lowerFinite) return SignNeed::Zero;
    return upperFinite ? SignNeed::NonPositive : SignNeed::NonNegative;
}

// The column's name for a diagnostic, or its position where it has none.
std::string columnLabel(const pf_RecourseColumn& column, std::size_t index)
{
    if (!column.name.empty()) return "'" + column.name + "'";
    std::ostringstream label;
    label << "#" << index;
    return label.str();
}

// A value for a diagnostic: its exact sign where the exact sum decided it, else its enclosure.
std::string describedValue(const Enclosure& value)
{
    std::ostringstream text;
    text << std::setprecision(17) << value.value;
    if (value.signKnown) text << (value.sign > 0 ? " (exactly positive)" : value.sign < 0 ? " (exactly negative)" : " (exactly zero)");
    else text << " +- " << value.error;
    return text.str();
}

// The side an infinite bound requires, in words.
const char* sideOf(SignNeed need)
{
    switch (need)
    {
    case SignNeed::NonPositive: return "<= 0";
    case SignNeed::NonNegative: return ">= 0";
    case SignNeed::Zero: return "= 0";
    case SignNeed::None: break;
    }
    return "anything";
}

/**
 * THE RECOURSE COLUMNS' SUPPORT UNDER A RAY: a rigorous upper bound on
 * sum_j max over [l_j, u_j] of (r'a_j) x_j for every weight the enclosures
 * admit -- a finite required bound gives max(w l, w u) + E max(|l|, |u|), a
 * proven sign against an infinite bound gives w times the finite bound plus E
 * times its magnitude -- or the first column whose sign the enclosure does not
 * prove (finite false), or an overflow (nonFinite). A recourse exists at an
 * allocation only where the rows' side of the ray does not exceed it.
 */
struct SupportBound
{
    bool finite = true;
    bool nonFinite = false;
    double upper = 0.0;
    std::size_t column = 0U;
    SignNeed need = SignNeed::None;
    SignProof proof = SignProof::Proven;
    Enclosure weight;
};

SupportBound supportUnderRay(const pf_LinkingSystem& system, const std::vector<double>& ray)
{
    SupportBound support;
    EnclosedSum sum;
    for (std::size_t j = 0U; j < system.recourseColumns.size(); ++j)
    {
        const pf_RecourseColumn& column = system.recourseColumns[j];
        const Enclosure weight = weightOf(column, ray);
        if (!weight.finite)
        {
            support.finite = false;
            support.nonFinite = true;
            support.column = j;
            return support;
        }
        if (weight.exactZero()) continue;
        const SignNeed need = needUnderRay(column);
        const SignProof proof = proveSign(weight, need);
        if (proof != SignProof::Proven)
        {
            support.finite = false;
            support.column = j;
            support.need = need;
            support.proof = proof;
            support.weight = weight;
            return support;
        }
        if (need == SignNeed::Zero) continue;      // proven zero: no nonzero term forms it
        if (need == SignNeed::None)
        {
            sum.addProduct(weight.value, (weight.value >= 0.0) ? column.upper : column.lower);
            sum.addProduct(weight.error, std::max(std::fabs(column.upper), std::fabs(column.lower)));
        }
        else
        {
            const double bound = std::isfinite(column.upper) ? column.upper : column.lower;
            sum.addProduct(weight.value, bound);
            sum.addProduct(weight.error, std::fabs(bound));
        }
    }
    if (!sum.finite())
    {
        support.finite = false;
        support.nonFinite = true;
        return support;
    }
    support.upper = upperOf(sum);
    if (!std::isfinite(support.upper))
    {
        support.finite = false;
        support.nonFinite = true;
    }
    return support;
}

/**
 * THE RECOURSE COLUMNS' TERM UNDER DUALS: a rigorous lower bound on
 * sum_j min over [l_j, u_j] of (d_j - u'a_j) x_j for every reduced cost the
 * enclosures admit -- min(d l, d u) - E max(|l|, |u|) for a finite bound, d
 * times the finite bound less E times its magnitude for a proven sign against
 * an infinite one. Every allocation's recourse is at least the rows' value
 * plus this. false (with the column in `column`) where a reduced cost's sign
 * against an infinite bound is not proven -- the duals must be repaired first
 * -- or where an intermediate overflowed.
 */
bool termUnderDuals(
    const pf_LinkingSystem& system, const std::vector<double>& duals, double& term, std::size_t& column)
{
    term = 0.0;
    column = 0U;
    EnclosedSum sum;
    for (std::size_t j = 0U; j < system.recourseColumns.size(); ++j)
    {
        const pf_RecourseColumn& recourse = system.recourseColumns[j];
        const Enclosure reduced = reducedCostOf(recourse, duals);
        column = j;
        if (!reduced.finite) return false;
        if (reduced.exactZero()) continue;
        const SignNeed need = needUnderDuals(recourse);
        if (proveSign(reduced, need) != SignProof::Proven) return false;
        if (need == SignNeed::Zero) continue;
        const double lower = cutLowerOf(recourse), upper = cutUpperOf(recourse);
        if (need == SignNeed::None)
        {
            sum.addProduct(reduced.value, (reduced.value >= 0.0) ? lower : upper);
            sum.addProduct(-reduced.error, std::max(std::fabs(upper), std::fabs(lower)));
        }
        else
        {
            const double bound = std::isfinite(upper) ? upper : lower;
            sum.addProduct(reduced.value, bound);
            sum.addProduct(-reduced.error, std::fabs(bound));
        }
    }
    if (!sum.finite()) return false;
    term = lowerOf(sum);
    return std::isfinite(term);
}

pf_Error makeCutError(const char* code, std::string message)
{
    pf_Error error;
    error.severity = pf_ErrorSeverity::Error;
    error.category = pf_ErrorCategory::Solver;
    error.code = code ? code : pf_ErrorCodes::GeneralFailure;
    error.message = std::move(message);
    return error;
}

bool allFinite(const std::vector<double>& values)
{
    for (std::size_t i = 0U; i < values.size(); ++i)
    {
        if (!std::isfinite(values[i])) return false;
    }
    return true;
}

/**
 * Scale a multiplier vector by its largest absolute component.
 *
 * Applied to RAYS only. A ray is defined up to positive scaling and the
 * feasibility cut is invariant under it, so normalizing makes two solvers that
 * disagree only about scale produce the same row -- which is what lets the
 * unit test assert exact numbers rather than ratios. Duals are NOT normalized:
 * their scale is not free, it is set by strong duality against the reported
 * recourse cost. `lost` names the first nonzero entry the division takes to
 * zero by underflow: the vector is then not the ray it is meant to be.
 */
bool normalizeByMaxAbs(std::vector<double>& values, bool& lost, std::size_t& lostIndex)
{
    lost = false;
    lostIndex = 0U;
    double largest = 0.0;
    for (std::size_t i = 0U; i < values.size(); ++i)
    {
        const double magnitude = std::fabs(values[i]);
        if (magnitude > largest) largest = magnitude;
    }
    if (!(largest > 0.0)) return false;
    for (std::size_t i = 0U; i < values.size(); ++i)
    {
        const bool nonzero = values[i] != 0.0;
        values[i] /= largest;
        if (nonzero && values[i] == 0.0 && !lost)
        {
            lost = true;
            lostIndex = i;
        }
    }
    return true;
}

/**
 * What a ray (in the >= convention) certifies about the model as
 * it stands: a rigorous LOWER bound on r'b less the held columns'
 * contribution, sum_j (r'A)_j x_j over every column whose bounds are equal,
 * less the most every other column gives within its bounds. Positive when the
 * ray proves the rows infeasible at those columns; its sign is the ray's
 * orientation. Every sum is enclosed as the cut builders' are, and a column
 * whose weight's sign against an infinite bound the enclosure does not prove
 * makes it -infinity: that orientation certifies nothing.
 */
double certificationValue(
    const OsiSolverInterface& solver, const std::vector<char>& rowSense, const std::vector<double>& ray)
{
    const int rows = solver.getNumRows();
    const double* const rhs = solver.getRightHandSide();
    const double* const lower = solver.getColLower();
    const double* const upper = solver.getColUpper();
    const CoinPackedMatrix* const byColumn = solver.getMatrixByCol();
    if (rhs == NULL || lower == NULL || upper == NULL || byColumn == NULL) return 0.0;
    if (static_cast<std::size_t>(rows) != ray.size() || rowSense.size() != ray.size()) return 0.0;

    EnclosedSum value;
    for (int i = 0; i < rows; ++i)
    {
        if (rowSense[i] == 'N') continue;
        value.addProduct(ray[i], (rowSense[i] == 'L') ? -rhs[i] : rhs[i]);
    }
    const double infinity = solver.getInfinity();
    for (int j = 0; j < solver.getNumCols() && j < byColumn->getMajorDim(); ++j)
    {
        const int start = byColumn->getVectorStarts()[j];
        const int length = byColumn->getVectorLengths()[j];
        EnclosedSum weightSum;
        ExactSum weightExact;
        for (int k = start; k < start + length; ++k)
        {
            const int i = byColumn->getIndices()[k];
            if (i < 0 || i >= rows || rowSense[i] == 'N') continue;
            const double entry = ((rowSense[i] == 'L') ? -1.0 : 1.0) * byColumn->getElements()[k];
            weightSum.addProduct(ray[i], entry);
            weightExact.addProduct(ray[i], entry);
        }
        const Enclosure weight = enclosureOf(weightSum, weightExact);
        if (!weight.finite) return -std::numeric_limits<double>::infinity();
        if (weight.exactZero()) continue;
        const bool lowerFinite = lower[j] > -infinity;
        const bool upperFinite = upper[j] < infinity;
        if (lowerFinite && upperFinite && lower[j] == upper[j])
        {
            value.addProduct(-weight.value, lower[j]);
            value.addProduct(-weight.error, std::fabs(lower[j]));
            continue;
        }
        // Every other column gives the most it can within its bounds; where the bound that would give it is
        // infinite, only a sign the enclosure proves leaves this orientation something to certify.
        pf_RecourseColumn column;
        column.lower = lowerFinite ? lower[j] : -std::numeric_limits<double>::infinity();
        column.upper = upperFinite ? upper[j] : std::numeric_limits<double>::infinity();
        const SignNeed need = needUnderRay(column);
        if (proveSign(weight, need) != SignProof::Proven) return -std::numeric_limits<double>::infinity();
        if (need == SignNeed::Zero) continue;
        if (need == SignNeed::None)
        {
            value.addProduct(-weight.value, (weight.value >= 0.0) ? column.upper : column.lower);
            value.addProduct(-weight.error, std::max(std::fabs(column.upper), std::fabs(column.lower)));
        }
        else
        {
            const double bound = upperFinite ? column.upper : column.lower;
            value.addProduct(-weight.value, bound);
            value.addProduct(-weight.error, std::fabs(bound));
        }
    }
    if (!value.finite()) return -std::numeric_limits<double>::infinity();
    return lowerOf(value);
}

} // namespace

//*****************************************************************

bool pf_LinkingSystem::wellFormed() const
{
    if (linkingNames.empty()) return false;
    if (rows.size() != rowRhs.size()) return false;
    for (std::size_t i = 0U; i < rows.size(); ++i)
    {
        if (rows[i].size() != linkingNames.size()) return false;
        if (!allFinite(rows[i])) return false;
    }
    if (!allFinite(rowRhs)) return false;

    std::set<std::string> seen;
    for (std::size_t j = 0U; j < linkingNames.size(); ++j)
    {
        if (linkingNames[j].empty()) return false;
        if (!seen.insert(linkingNames[j]).second) return false;
    }

    if (!linkingCosts.empty() && (linkingCosts.size() != linkingNames.size() || !allFinite(linkingCosts))) return false;
    for (std::size_t j = 0U; j < recourseColumns.size(); ++j)
    {
        const pf_RecourseColumn& column = recourseColumns[j];
        if (column.rowIndex.size() != column.rowValue.size()) return false;
        if (!allFinite(column.rowValue) || !std::isfinite(column.cost)) return false;
        if (std::isnan(column.lower) || std::isnan(column.upper) || column.lower > column.upper) return false;
        for (std::size_t k = 0U; k < column.rowIndex.size(); ++k)
        {
            if (column.rowIndex[k] >= rows.size()) return false;
        }
    }
    return true;
}

//*****************************************************************
//*  Feasibility                                                  *
//*****************************************************************

namespace
{
/**
 * The feasibility cut of one multiplier vector, already normalized, in the
 * orientation given:
 *
 *     (r'B) . y  >=  r'b - (an upper bound on the recourse columns' support under r)
 *
 * with every sum enclosed: `error` bounds the rounding in the right-hand side
 * and in each coefficient, and `support` says whether the support is proven
 * finite. Where it is not, the row is still written, with the rows'
 * right-hand side alone, for a caller that records what it is given; where an
 * intermediate overflowed (`finite` false) the row is written as 0 >= 0.
 */
struct FormedCut
{
    pf_Cut cut;
    pf_CutFormationError error;
    SupportBound support;
    bool finite = true;
    bool certifiable() const { return finite && support.finite; }
};

void formFeasibilityCut(const pf_LinkingSystem& system, const std::vector<double>& ray, FormedCut& formed)
{
    formed = FormedCut();
    formed.cut.sense = ">=";
    EnclosedSum rhs;
    for (std::size_t i = 0U; i < system.rowCount(); ++i) rhs.addProduct(ray[i], system.rowRhs[i]);
    formed.finite = rhs.finite();
    for (std::size_t j = 0U; j < system.linkingCount(); ++j)
    {
        EnclosedSum coefficient;
        for (std::size_t i = 0U; i < system.rowCount(); ++i) coefficient.addProduct(ray[i], system.rows[i][j]);
        formed.finite = formed.finite && coefficient.finite();
        pf_CutCoefficient entry;
        entry.name = system.linkingNames[j];
        entry.value = coefficient.value();
        formed.cut.coeffs.push_back(entry);
        formed.error.coefficients.push_back(coefficient.bound());
    }

    // What the recourse columns can give toward the rows within their bounds comes off the right-hand side. It
    // is taken off only when there is some, so the cut of a system without such columns is r'b, bit for bit.
    formed.support = supportUnderRay(system, ray);
    if (formed.support.nonFinite) formed.finite = false;
    double value = rhs.value();
    double error = rhs.bound();
    if (formed.support.finite && formed.support.upper != 0.0)
    {
        value -= formed.support.upper;
        error += 2.0 * kUnitRoundoff * std::fabs(value);
    }
    formed.cut.rhs = value;
    formed.error.rhs = error;
    if (!formed.finite || !std::isfinite(value) || !std::isfinite(error))
    {
        formed.finite = false;
        formed.cut.rhs = 0.0;
        formed.error.rhs = 0.0;
        for (std::size_t j = 0U; j < formed.cut.coeffs.size(); ++j)
        {
            formed.cut.coeffs[j].value = 0.0;
            formed.error.coefficients[j] = 0.0;
        }
    }
}

/**
 * THE STORED ROW. A cut is formed in floating point: each coefficient and the right-hand side are rounded once, so
 * the row stored is (a~, b~) where the exact cut is (a, b), and the stored row holds wherever the exact one does only
 * if b~ <= b + inf over the domain of (a~ - a)'y. It is made so over the linking columns' declared bounds
 * (pf_LinkingSystem::linkingLower, linkingUpper):
 *   - a coefficient whose stored value is its exact value (the exact sum of its products, less the stored value, is
 *     zero) moves nothing;
 *   - on a column bounded on one side only, a coefficient stored on the side whose infimum is infinite (below its
 *     exact value where the upper bound is infinite, above it where the lower bound is) is moved to the nearest
 *     double on the other side, so that its rounding's infimum is taken at the finite bound;
 *   - a coefficient stored above its exact value then moves the row where its column's lower bound is negative, by
 *     its error bound times that bound's magnitude, and one stored below where the upper bound is positive, by its
 *     error bound times that bound;
 *   - on a column with no finite bound, an inexact coefficient leaves no lowering that makes the row valid: the cut
 *     is refused, the column named; so is one whose exact sum cannot be formed on a column not bounded on both sides;
 *   - a right-hand side stored above its exact value moves by its error bound.
 * The right-hand side is lowered by the sum of these, rounded outward. A cut that needs none is left bit for bit, and
 * a system given without declared bounds (B and b alone) has its cuts stored as formed. \p rhsTerms are the
 * right-hand side's terms beside the multipliers' (the support taken off, the objective constant, the recourse
 * columns' term); \p subtractCosts takes each linking column's own cost off its coefficient. \p coefficients and
 * \p coefficientError are moved where a coefficient moves, its error bound growing by the move.
 */
struct StoredRow
{
    double lowering = 0.0;
    std::size_t rounded = 0U;
    std::size_t moved = 0U;
    bool refused = false;
    std::size_t column = 0U;
    bool storedAbove = false;
};

// The exact value of one coefficient less \p stored: its sign, or 2 where the exact sum cannot be formed.
int exactLessStored(const pf_LinkingSystem& system, const std::vector<double>& multipliers, bool subtractCosts,
                    std::size_t j, double stored)
{
    ExactSum exact;
    for (std::size_t i = 0U; i < system.rowCount(); ++i) exact.addProduct(multipliers[i], system.rows[i][j]);
    if (subtractCosts && !system.linkingCosts.empty()) exact.add(-system.linkingCosts[j]);
    exact.add(-stored);
    return exact.known() ? exact.sign() : 2;
}

StoredRow storeRowOverDomain(
    const pf_LinkingSystem&    system,
    const std::vector<double>& multipliers,
    bool                       subtractCosts,
    const std::vector<double>& rhsTerms,
    std::vector<double>&       coefficients,
    std::vector<double>&       coefficientError,
    double                     rhsError,
    double&                    rhs)
{
    StoredRow row;
    const std::size_t links = system.linkingCount();
    if (system.linkingLower.size() != links || system.linkingUpper.size() != links) return row;
    const double infinity = std::numeric_limits<double>::infinity();
    EnclosedSum lowering;

    ExactSum exactRhs;
    for (std::size_t i = 0U; i < system.rowCount(); ++i) exactRhs.addProduct(multipliers[i], system.rowRhs[i]);
    for (std::size_t k = 0U; k < rhsTerms.size(); ++k) exactRhs.add(rhsTerms[k]);
    exactRhs.add(-rhs);
    if (!exactRhs.known() || exactRhs.sign() < 0) lowering.add(rhsError);

    for (std::size_t j = 0U; j < coefficients.size() && j < links; ++j)
    {
        int sign = exactLessStored(system, multipliers, subtractCosts, j, coefficients[j]);
        if (sign == 0) continue;
        ++row.rounded;
        const double lower = system.linkingLower[j];
        const double upper = system.linkingUpper[j];
        const bool lowerFinite = std::isfinite(lower), upperFinite = std::isfinite(upper);
        if (!lowerFinite && !upperFinite)
        {
            row.refused = true;
            row.column = j;
            row.storedAbove = (sign < 0);
            return row;
        }
        if (sign == 2 && !(lowerFinite && upperFinite))
        {
            row.refused = true;
            row.column = j;
            row.storedAbove = !lowerFinite;
            return row;
        }
        // stored on the side whose infimum is infinite: moved to the nearest double on the other side
        const bool up = (sign > 0 && !upperFinite);      // stored below its exact value, the column unbounded above
        const bool down = (sign < 0 && !lowerFinite);    // stored above it, the column unbounded below
        if (up || down)
        {
            const double before = coefficients[j];
            double moved = before;
            int now = sign;
            for (int step = 0; step < 64 && (up ? now > 0 : now < 0); ++step)
            {
                moved = std::nextafter(moved, up ? infinity : -infinity);
                now = exactLessStored(system, multipliers, subtractCosts, j, moved);
            }
            if (up ? now > 0 : now < 0)
            {
                row.refused = true;
                row.column = j;
                row.storedAbove = down;
                return row;
            }
            coefficients[j] = moved;
            coefficientError[j] = std::nextafter(coefficientError[j] + std::fabs(moved - before), infinity);
            ++row.moved;
            sign = now;
            if (sign == 0) continue;
        }
        const bool above = (sign < 0 || sign == 2);
        const bool below = (sign > 0 || sign == 2);
        if (above && lower < 0.0) lowering.addProduct(coefficientError[j], -lower);
        if (below && upper > 0.0) lowering.addProduct(coefficientError[j], upper);
    }
    const double amount = upperOf(lowering);
    if (amount > 0.0)
    {
        EnclosedSum lowered;
        lowered.add(rhs);
        lowered.add(-amount);
        rhs = lowerOf(lowered);
        row.lowering = amount;
    }
    return row;
}

// Why a stored row is refused, beginning with the word the record carries.
std::string storedRowRefusal(const pf_LinkingSystem& system, const StoredRow& row)
{
    std::ostringstream why;
    why << "unbounded_rounding (linking column '"
        << (row.column < system.linkingNames.size() ? system.linkingNames[row.column] : std::string("?"))
        << "': its coefficient is not its exact value and the column has no finite declared bound on the side its"
        << " rounding needs (" << (row.storedAbove ? "below" : "above")
        << "), so no lowering of the right-hand side keeps the stored row valid over the domain)";
    return why.str();
}

// The senses a certificate is judged against: one per row, each 'G', 'L', 'E' or 'N'.
pf_Status checkRowSenses(const pf_LinkingSystem& system, const std::vector<char>& rowSense)
{
    if (rowSense.size() != system.rowCount())
    {
        std::ostringstream detail;
        detail << "A certificate is judged against one row sense per row: the sense vector has " << rowSense.size()
               << " entries for " << system.rowCount() << " row(s).";
        return pf_Status::failure(makeCutError(pf_ErrorCodes::InvalidData, detail.str()));
    }
    for (std::size_t i = 0U; i < rowSense.size(); ++i)
    {
        const char sense = rowSense[i];
        if (sense != 'G' && sense != 'L' && sense != 'E' && sense != 'N')
        {
            std::ostringstream detail;
            detail << "Row " << i << " carries the sense code " << static_cast<int>(static_cast<unsigned char>(sense))
                   << ": a certificate is judged on 'G', 'L', 'E' and 'N' rows only.";
            return pf_Status::failure(makeCutError(pf_ErrorCodes::InvalidData, detail.str()));
        }
    }
    return pf_Status::success();
}

// Why one orientation's cut certifies nothing, beginning with the word the record carries.
std::string failureOf(const pf_LinkingSystem& system, const FormedCut& formed, const pf_FeasibilityCutTest& test)
{
    std::ostringstream why;
    why << std::setprecision(17);
    if (!formed.finite || !test.finite)
    {
        why << "non_finite (an intermediate of the cut overflowed)";
    }
    else if (!formed.support.finite)
    {
        const std::size_t j = formed.support.column;
        why << "infinite_support (column "
            << (j < system.recourseColumns.size() ? columnLabel(system.recourseColumns[j], j) : std::string("?"))
            << ": its weight " << describedValue(formed.support.weight)
            << (formed.support.proof == SignProof::Wrong ? " is proven off " : " is not proven ")
            << sideOf(formed.support.need) << " where its bound is infinite)";
    }
    else if (!test.allocationComplete)
    {
        why << "allocation_incomplete (no finite value for '" << test.missingName << "')";
    }
    else
    {
        why << "insufficient_separation (violation " << test.violation << " against the threshold " << test.threshold
            << " plus the error bound " << test.error << ")";
    }
    return why.str();
}

// The first word of a failure: what the record carries.
std::string wordOf(const std::string& failure)
{
    return failure.substr(0, failure.find(' '));
}

// What a failure says after its word, without the parentheses around it.
std::string detailOf(const std::string& failure)
{
    const std::size_t open = failure.find(" (");
    if (open == std::string::npos || failure.empty() || failure[failure.size() - 1U] != ')') return failure;
    return failure.substr(open + 2U, failure.size() - open - 3U);
}
} // namespace

pf_Status pf_MakeFeasibilityCut(
    const pf_LinkingSystem&    system,
    const std::vector<double>& farkasRay,
    pf_Cut&                    output)
{
    if (!system.wellFormed())
    {
        return pf_Status::failure(makeCutError(
            pf_ErrorCodes::InvalidData,
            "A feasibility cut cannot be built from a malformed linking system."));
    }
    if (farkasRay.size() != system.rowCount())
    {
        std::ostringstream detail;
        detail << "A Farkas ray has " << farkasRay.size() << " entries but the linking system has "
               << system.rowCount() << " row(s).";
        return pf_Status::failure(makeCutError(pf_ErrorCodes::InvalidData, detail.str()));
    }
    if (!allFinite(farkasRay))
    {
        return pf_Status::failure(makeCutError(
            pf_ErrorCodes::InvalidData, "A Farkas ray carries a non-finite entry."));
    }
    std::vector<double> ray = farkasRay;
    bool lost = false;
    std::size_t lostIndex = 0U;
    if (!normalizeByMaxAbs(ray, lost, lostIndex))
    {
        // An all-zero ray certifies nothing. Refusing is what stops a
        // degenerate infeasible solve producing the row "0 >= 0", which is
        // satisfied everywhere and would let the master loop forever believing
        // it had cut something off.
        return pf_Status::failure(makeCutError(
            pf_ErrorCodes::InvalidData,
            "A Farkas ray of all zeros certifies no infeasibility."));
    }
    if (lost)
    {
        std::ostringstream detail;
        detail << "A Farkas ray loses its nonzero multiplier on row " << lostIndex
               << " to underflow when normalized by its largest entry.";
        return pf_Status::failure(makeCutError(pf_ErrorCodes::InvalidData, detail.str()));
    }
    FormedCut formed;
    formFeasibilityCut(system, ray, formed);
    if (!formed.finite)
    {
        return pf_Status::failure(makeCutError(
            pf_ErrorCodes::InvalidData, "A feasibility cut's intermediate overflowed."));
    }
    if (!formed.support.finite)
    {
        return pf_Status::failure(makeCutError(
            pf_ErrorCodes::InvalidData,
            "A Farkas ray without a finite recourse-column support term certifies no infeasibility."));
    }
    output = formed.cut;
    return pf_Status::success();
}

double pf_FeasibilityCutRelativeThreshold()
{
    return 1.0e-9;
}

pf_FeasibilityCutTest pf_TestFeasibilityCut(const pf_Cut& cut, const pf_AllocationPayload& allocation)
{
    return pf_TestFeasibilityCut(cut, allocation, pf_CutFormationError());
}

pf_FeasibilityCutTest pf_TestFeasibilityCut(
    const pf_Cut& cut, const pf_AllocationPayload& allocation, const pf_CutFormationError& formation)
{
    pf_FeasibilityCutTest test;
    EnclosedSum activity;
    EnclosedSum formed;     // the coefficients' formation errors, each times its |y-hat|
    for (std::size_t i = 0U; i < cut.coeffs.size(); ++i)
    {
        const pf_CutCoefficient& coefficient = cut.coeffs[i];
        if (coefficient.name == pf_BendersThetaName()) continue;
        const double coefficientError = (i < formation.coefficients.size()) ? formation.coefficients[i] : 0.0;
        if (coefficient.value == 0.0 && coefficientError == 0.0) continue;    // a name the cut does not use
        double value = 0.0;
        if (!allocation.find(coefficient.name, value) || !std::isfinite(value))
        {
            if (test.allocationComplete) test.missingName = coefficient.name;
            test.allocationComplete = false;
            continue;
        }
        activity.addProduct(coefficient.value, value);
        formed.addProduct(coefficientError, std::fabs(value));
    }
    test.violation = cut.rhs - activity.value();
    test.negatedRowViolation = -test.violation;
    test.scale = std::max(std::fabs(cut.rhs), activity.magnitude());
    test.threshold = pf_FeasibilityCutRelativeThreshold() * test.scale;

    // THE VIOLATION'S OWN ERROR: its activity's, the subtraction's rounding, and the rounding in forming the cut's
    // right-hand side and coefficients. A violation within it proves nothing about the exact cut.
    EnclosedSum error;
    error.add(activity.bound());
    error.addProduct(2.0 * kUnitRoundoff, std::fabs(test.violation));
    error.add(formation.rhs);
    error.add(upperOf(formed));
    test.error = upperOf(error);
    test.finite = activity.finite() && formed.finite() && error.finite() && std::isfinite(cut.rhs)
        && std::isfinite(test.violation) && std::isfinite(test.error);
    test.installable = test.allocationComplete && test.finite && test.violation > test.threshold + test.error;
    return test;
}

pf_Status pf_MakeOrientedFeasibilityCut(
    const pf_LinkingSystem&     system,
    const std::vector<double>&  farkasRay,
    const std::vector<char>&    rowSense,
    const pf_AllocationPayload& allocation,
    pf_Cut&                     output,
    pf_RayOrientation&          orientation)
{
    orientation = pf_RayOrientation();
    if (!system.wellFormed())
    {
        return pf_Status::failure(makeCutError(
            pf_ErrorCodes::InvalidData,
            "A feasibility cut cannot be built from a malformed linking system."));
    }
    const pf_Status senses = checkRowSenses(system, rowSense);
    if (!senses) return senses;
    if (farkasRay.size() != system.rowCount())
    {
        std::ostringstream detail;
        detail << "A Farkas ray has " << farkasRay.size() << " entries but the linking system has "
               << system.rowCount() << " row(s).";
        return pf_Status::failure(makeCutError(pf_ErrorCodes::InvalidData, detail.str()));
    }
    if (!allFinite(farkasRay))
    {
        return pf_Status::failure(makeCutError(
            pf_ErrorCodes::InvalidData, "A Farkas ray carries a non-finite entry."));
    }

    // AN 'N' ROW CARRIES NO MULTIPLIER, and the ray is normalized once, here: the cut of r, the cut of -r and the
    // clamped cut are all formed from this vector.
    std::vector<double> ray = farkasRay;
    for (std::size_t i = 0U; i < ray.size(); ++i)
    {
        if (rowSense[i] == 'N') ray[i] = 0.0;
    }
    bool lost = false;
    std::size_t lostIndex = 0U;
    if (!normalizeByMaxAbs(ray, lost, lostIndex))
    {
        return pf_Status::failure(makeCutError(
            pf_ErrorCodes::InvalidData,
            "A Farkas ray of all zeros certifies no infeasibility."));
    }

    FormedCut delivered;
    formFeasibilityCut(system, ray, delivered);
    output = delivered.cut;
    orientation.test = pf_TestFeasibilityCut(delivered.cut, allocation, delivered.error);
    // the cut the output holds and the multipliers it is formed from, for its stored row
    FormedCut chosen = delivered;
    std::vector<double> chosenRay = ray;
    if (lost)
    {
        // A MULTIPLIER LOST TO UNDERFLOW: the normalized vector is not the ray delivered, so neither of its
        // orientations is judged.
        std::ostringstream why;
        why << std::setprecision(17) << "multiplier_underflow (the multiplier " << farkasRay[lostIndex]
            << " on row " << lostIndex << " is lost to underflow when the ray is normalized by its largest entry)";
        orientation.refusal = why.str();
        orientation.test.installable = false;
        return pf_Status::success();
    }

    // THE ORIENTATION IS DECIDED BY WHAT THE RAY CERTIFIES. At most one of the
    // cut of r and the cut of -r is violated at y-hat; where neither is, this
    // is not a certificate and the cut is left as delivered for the master to
    // name. The cut of -r is BUILT from -r: over rows alone it is the cut of r
    // negated, but the recourse columns' term of -r is its own.
    if (delivered.certifiable() && orientation.test.installable)
    {
        orientation.certifies = true;
    }
    else
    {
        orientation.deliveredFailure = failureOf(system, delivered, orientation.test);
        std::vector<double> reversed(ray.size(), 0.0);
        for (std::size_t i = 0U; i < ray.size(); ++i) reversed[i] = -ray[i];
        FormedCut negated;
        formFeasibilityCut(system, reversed, negated);
        const pf_FeasibilityCutTest reverseTest = pf_TestFeasibilityCut(negated.cut, allocation, negated.error);
        if (negated.certifiable() && reverseTest.installable)
        {
            output = negated.cut;
            chosen = negated;
            chosenRay = reversed;
            orientation.negated = true;
            orientation.certifies = true;
            orientation.test = reverseTest;
            orientation.deliveredFailure.clear();
        }
        else
        {
            orientation.negatedFailure = failureOf(system, negated, reverseTest);
            // a ray that is bounded in neither orientation's favour certifies nothing, whatever its rows say
            if (!delivered.certifiable()) orientation.test.installable = false;
        }
    }

    // A CERTIFICATE HAS CONSISTENT ROW SIGNS OR IT IS
    // NOT ONE. A wrong-signed multiplier
    // inside kSignTolerance of the largest is noise and is clamped; one
    // beyond it means the ray is not a Farkas certificate, and a cut from it
    // can cut off feasible allocations -- it is recorded and never installed.
    std::vector<double> oriented(ray.size(), 0.0);
    for (std::size_t i = 0U; i < ray.size(); ++i)
    {
        oriented[i] = orientation.negated ? -ray[i] : ray[i];
    }
    for (std::size_t i = 0U; i < ray.size(); ++i)
    {
        if (rowSense[i] != 'G' && rowSense[i] != 'L') continue;
        if (oriented[i] < -kSignTolerance)
        {
            ++orientation.inconsistentRows;
            orientation.inconsistentRowIndices.push_back(i);
        }
        else if (oriented[i] < 0.0)
        {
            oriented[i] = 0.0;
            ++orientation.clampedRows;
        }
    }
    orientation.rowSignsConsistent = (orientation.inconsistentRows == 0);

    if (orientation.inconsistentRows > 0)
    {
        orientation.certifies = false;
    }
    else if (orientation.clampedRows > 0)
    {
        // Re-made from the clamped ray, already oriented; the test is
        // re-measured because the cut it certifies is the clamped one.
        FormedCut clamped;
        formFeasibilityCut(system, oriented, clamped);
        output = clamped.cut;
        chosen = clamped;
        chosenRay = oriented;
        orientation.test = pf_TestFeasibilityCut(clamped.cut, allocation, clamped.error);
        const bool wasCertifying = orientation.certifies;
        orientation.certifies = clamped.certifiable() && orientation.test.installable;
        if (wasCertifying && !orientation.certifies)
        {
            (orientation.negated ? orientation.negatedFailure : orientation.deliveredFailure)
                = failureOf(system, clamped, orientation.test);
        }
    }

    // THE OTHER ORIENTATION, JUDGED AFTER ITS OWN CLAMP. The orientation above is the one whose cut, before any row
    // sign is judged, is violated at y-hat. A multiplier that is material in that orientation can be noise in the
    // other (a wrong-signed entry within kSignTolerance of the largest), and the other orientation's clamped ray can be
    // a certificate where the first is none. Where the first certifies nothing, the other is judged by the same rules
    // -- its row signs, its clamp, its cut's support and install test -- and taken where it certifies; otherwise the
    // record stays the first orientation's.
    if (!orientation.certifies)
    {
        std::vector<double> other(ray.size(), 0.0);
        int otherInconsistent = 0;
        int otherClamped = 0;
        for (std::size_t i = 0U; i < ray.size(); ++i)
        {
            other[i] = orientation.negated ? ray[i] : -ray[i];
            if (rowSense[i] != 'G' && rowSense[i] != 'L') continue;
            if (other[i] < -kSignTolerance)
            {
                ++otherInconsistent;
            }
            else if (other[i] < 0.0)
            {
                other[i] = 0.0;
                ++otherClamped;
            }
        }
        if (otherInconsistent == 0)
        {
            FormedCut candidate;
            formFeasibilityCut(system, other, candidate);
            const pf_FeasibilityCutTest candidateTest = pf_TestFeasibilityCut(candidate.cut, allocation, candidate.error);
            if (candidate.certifiable() && candidateTest.installable)
            {
                output = candidate.cut;
                chosen = candidate;
                chosenRay = other;
                orientation.negated = !orientation.negated;
                orientation.certifies = true;
                orientation.test = candidateTest;
                orientation.clampedRows = otherClamped;
                orientation.inconsistentRows = 0;
                orientation.inconsistentRowIndices.clear();
                orientation.rowSignsConsistent = true;
                orientation.deliveredFailure.clear();
                orientation.negatedFailure.clear();
            }
        }
    }

    // THE STORED ROW of a certificate's cut, made valid over the linking columns' declared bounds (storeRowOverDomain):
    // a right-hand side lowered is re-tested at y-hat, and a row no lowering can make valid certifies nothing.
    if (orientation.certifies)
    {
        std::vector<double> rhsTerms;
        if (chosen.support.finite && chosen.support.upper != 0.0) rhsTerms.push_back(-chosen.support.upper);
        std::vector<double> coefficients(output.coeffs.size(), 0.0);
        for (std::size_t j = 0U; j < output.coeffs.size(); ++j) coefficients[j] = output.coeffs[j].value;
        double rhs = output.rhs;
        const StoredRow stored = storeRowOverDomain(system, chosenRay, false, rhsTerms, coefficients,
                                                    chosen.error.coefficients, chosen.error.rhs, rhs);
        orientation.storedRounded = stored.rounded;
        orientation.storedMoved = stored.moved;
        std::string& failure = orientation.negated ? orientation.negatedFailure : orientation.deliveredFailure;
        if (stored.refused)
        {
            orientation.certifies = false;
            orientation.test.installable = false;
            failure = storedRowRefusal(system, stored);
        }
        else if (stored.lowering > 0.0 || stored.moved > 0U)
        {
            for (std::size_t j = 0U; j < output.coeffs.size(); ++j) output.coeffs[j].value = coefficients[j];
            output.rhs = rhs;
            orientation.storedLowering = stored.lowering;
            orientation.test = pf_TestFeasibilityCut(output, allocation, chosen.error);
            if (!orientation.test.installable)
            {
                orientation.certifies = false;
                chosen.cut = output;
                failure = failureOf(system, chosen, orientation.test);
            }
        }
    }
    return pf_Status::success();
}

std::string pf_RayOrientationRecordTail(const pf_RayOrientation& orientation)
{
    std::ostringstream tail;
    if (orientation.inconsistentRows > 0)
    {
        tail << " reason=inconsistent_rows rows=";
        for (std::size_t k = 0U; k < orientation.inconsistentRowIndices.size(); ++k)
        {
            tail << (k == 0U ? "" : ",") << orientation.inconsistentRowIndices[k];
        }
    }
    tail << " clamped=" << orientation.clampedRows;
    if (!orientation.refusal.empty()) tail << " refused=" << wordOf(orientation.refusal);
    if (!orientation.notCertified.empty() && orientation.inconsistentRows == 0 && orientation.refusal.empty()
        && !orientation.deliveredFailure.empty())
    {
        tail << " not_certified=" << wordOf(orientation.deliveredFailure) << ","
             << (orientation.negatedFailure.empty() ? std::string("-") : wordOf(orientation.negatedFailure));
    }
    if (orientation.constructed) tail << " constructed=1";
    else if (!orientation.constructionFailure.empty()) tail << " constructed=0";
    if (orientation.certifies && (orientation.storedLowering > 0.0 || orientation.storedMoved > 0U))
    {
        tail << std::setprecision(17) << " stored_lowered=" << orientation.storedLowering
             << " moved=" << orientation.storedMoved;
    }
    return tail.str();
}

void pf_StampCertificate(pf_CutPayload& payload, const pf_RayOrientation& orientation)
{
    if (orientation.certifies)
    {
        if (orientation.constructed)
        {
            payload.diagnostics.push_back(
                "certificate_constructed: the delivered ray certified nothing (" + orientation.notCertified
                + "); the multipliers of the child's Farkas program certify the allocation");
        }
        if (orientation.storedLowering > 0.0 || orientation.storedMoved > 0U)
        {
            std::ostringstream note;
            note << std::setprecision(17) << "stored_row_lowered=" << orientation.storedLowering
                 << " rounded=" << orientation.storedRounded << " moved=" << orientation.storedMoved
                 << ": coefficients moved to the side their columns' finite bounds bound and the right-hand side"
                    " lowered, so that the rounded row holds over the declared domain";
            payload.diagnostics.push_back(note.str());
        }
        return;
    }
    payload.certificate = false;
    std::ostringstream note;
    if (orientation.inconsistentRows > 0)
    {
        note << "certificate=false reason=inconsistent_rows rows=";
        for (std::size_t k = 0U; k < orientation.inconsistentRowIndices.size(); ++k)
        {
            note << (k == 0U ? "" : ",") << orientation.inconsistentRowIndices[k];
        }
        note << ": the Farkas ray has a wrong-signed multiplier on an inequality row beyond "
             << kSignTolerance << " of its largest entry, so it is not a certificate";
    }
    else if (!orientation.refusal.empty())
    {
        note << "certificate=false reason=" << wordOf(orientation.refusal) << ": the delivered ray is refused: "
             << detailOf(orientation.refusal);
    }
    else
    {
        note << "certificate=false reason=no_certificate: neither orientation certifies the allocation -- as delivered "
             << (orientation.deliveredFailure.empty() ? std::string("-") : orientation.deliveredFailure)
             << "; negated "
             << (orientation.negatedFailure.empty() ? std::string("-") : orientation.negatedFailure);
    }
    if (!orientation.constructionFailure.empty())
    {
        note << "; and no certificate was constructed: " << orientation.constructionFailure;
    }
    payload.diagnostics.push_back(note.str());
}

namespace
{
const char kSourceEngineNote[] = "source_engine=";
}

void pf_StampSourceEngine(pf_CutPayload& payload, const std::string& engine)
{
    payload.diagnostics.push_back(kSourceEngineNote + engine);
}

std::string pf_CutSourceEngine(const pf_CutPayload& payload)
{
    const std::size_t prefix = sizeof(kSourceEngineNote) - 1U;
    for (const std::string& note : payload.diagnostics)
    {
        if (note.compare(0, prefix, kSourceEngineNote) == 0) return note.substr(prefix);
    }
    return std::string();
}

pf_Status pf_BuildFarkasProgram(
    const pf_LinkingSystem&     system,
    const std::vector<char>&    rowSense,
    const pf_AllocationPayload& allocation,
    pf_FarkasProgram&           output,
    double                      signMargin)
{
    output = pf_FarkasProgram();
    if (!system.wellFormed())
    {
        return pf_Status::failure(makeCutError(
            pf_ErrorCodes::InvalidData, "A Farkas program cannot be built from a malformed linking system."));
    }
    const pf_Status senses = checkRowSenses(system, rowSense);
    if (!senses) return senses;
    const double infinity = std::numeric_limits<double>::infinity();

    // The allocation side of every row, b_i - B_i . y-hat: a row holding a parent column enters through it as any
    // row does. Every linking name a row uses must carry a finite value.
    std::vector<double> allocated(system.linkingCount(), 0.0);
    for (std::size_t j = 0U; j < system.linkingCount(); ++j)
    {
        bool used = false;
        for (std::size_t i = 0U; i < system.rowCount() && !used; ++i)
        {
            used = rowSense[i] != 'N' && system.rows[i][j] != 0.0;
        }
        if (!used) continue;
        double value = 0.0;
        if (!allocation.find(system.linkingNames[j], value) || !std::isfinite(value))
        {
            return pf_Status::failure(makeCutError(
                pf_ErrorCodes::InvalidData,
                "The allocation carries no finite value for '" + system.linkingNames[j] + "', which a row uses."));
        }
        allocated[j] = value;
    }

    const auto addColumn = [&output](double lower, double upper, double cost) -> int
    {
        output.columnLower.push_back(lower);
        output.columnUpper.push_back(upper);
        output.cost.push_back(cost);
        return static_cast<int>(output.cost.size()) - 1;
    };
    const auto addRow = [&output](const std::vector<std::pair<int, double> >& row, double lower, double upper)
    {
        output.rows.push_back(row);
        output.rowLower.push_back(lower);
        output.rowUpper.push_back(upper);
    };

    // THE MULTIPLIERS: in [0, 1] on an inequality row (its >= form), in [-1, 1] on an '=' row as two parts, none on
    // an 'N' row. Each is costed at minus its allocation side (the program is minimized).
    output.multiplierColumn.assign(system.rowCount(), -1);
    output.negativePartColumn.assign(system.rowCount(), -1);
    for (std::size_t i = 0U; i < system.rowCount(); ++i)
    {
        const char sense = rowSense[i];
        if (sense == 'N') continue;
        EnclosedSum side;
        side.add(system.rowRhs[i]);
        for (std::size_t j = 0U; j < system.linkingCount(); ++j) side.addProduct(-system.rows[i][j], allocated[j]);
        if (!side.finite())
        {
            return pf_Status::failure(makeCutError(
                pf_ErrorCodes::InvalidData, "A row's side at the allocation is not finite."));
        }
        output.multiplierColumn[i] = addColumn(0.0, 1.0, -side.value());
        if (sense == 'E') output.negativePartColumn[i] = addColumn(0.0, 1.0, side.value());
    }

    // THE SUPPORTS: one column per recourse column, free in sign, with the rows its bounds give it; an unbounded
    // side keeps the weight off zero by the margin.
    output.supportColumn.assign(system.recourseColumns.size(), -1);
    std::vector<std::pair<int, double> > supportsInRhs;     // -support_j, for beta
    for (std::size_t j = 0U; j < system.recourseColumns.size(); ++j)
    {
        const pf_RecourseColumn& column = system.recourseColumns[j];
        std::map<int, double> weight;           // the weight's terms over the program's columns, each column once
        std::map<int, double> magnitude;        // the margin's terms: |entry| on every part of a multiplier
        for (std::size_t k = 0U; k < column.rowIndex.size(); ++k)
        {
            const std::size_t i = column.rowIndex[k];
            const double entry = column.rowValue[k];
            if (output.multiplierColumn[i] < 0 || entry == 0.0) continue;
            weight[output.multiplierColumn[i]] += entry;
            magnitude[output.multiplierColumn[i]] += std::fabs(entry);
            if (output.negativePartColumn[i] >= 0)
            {
                weight[output.negativePartColumn[i]] -= entry;
                magnitude[output.negativePartColumn[i]] += std::fabs(entry);
            }
        }
        if (weight.empty()) continue;           // in no row the program reads: its weight is zero
        const bool upperFinite = std::isfinite(column.upper);
        const bool lowerFinite = std::isfinite(column.lower);
        const bool free = !upperFinite && !lowerFinite;
        const int support = free ? addColumn(0.0, 0.0, 0.0) : addColumn(-infinity, infinity, 1.0);
        output.supportColumn[j] = support;
        if (!free) supportsInRhs.push_back(std::make_pair(support, -1.0));

        // support >= weight * bound, for each finite bound
        const double finiteBounds[2] = { column.upper, column.lower };
        const bool hasBound[2] = { upperFinite, lowerFinite };
        for (int b = 0; b < 2; ++b)
        {
            if (!hasBound[b]) continue;
            std::vector<std::pair<int, double> > row;
            row.push_back(std::make_pair(support, 1.0));
            for (std::map<int, double>::const_iterator term = weight.begin(); term != weight.end(); ++term)
            {
                const double coefficient = -finiteBounds[b] * term->second;
                if (!std::isfinite(coefficient))
                {
                    return pf_Status::failure(makeCutError(
                        pf_ErrorCodes::InvalidData, "A support row's coefficient is not finite in the Farkas program."));
                }
                if (coefficient != 0.0) row.push_back(std::make_pair(term->first, coefficient));
            }
            addRow(row, 0.0, infinity);
        }

        // an infinite upper bound: weight + margin <= 0; an infinite lower bound: weight - margin >= 0; neither
        // finite: weight = 0
        if (upperFinite && lowerFinite) continue;
        std::vector<std::pair<int, double> > row;
        for (std::map<int, double>::const_iterator term = weight.begin(); term != weight.end(); ++term)
        {
            const double margin = signMargin * magnitude[term->first];
            const double coefficient = free ? term->second : (upperFinite ? term->second - margin : term->second + margin);
            if (coefficient != 0.0) row.push_back(std::make_pair(term->first, coefficient));
        }
        if (row.empty()) continue;
        if (free) addRow(row, 0.0, 0.0);
        else if (upperFinite) addRow(row, 0.0, infinity);
        else addRow(row, -infinity, 0.0);
    }

    // THE CUT'S MAGNITUDE AT THE ALLOCATION, S >= sum_k |a_k y-hat_k| and S >= |beta|, costed at the install
    // threshold so that the objective is the install test's margin.
    output.magnitudeColumn = addColumn(0.0, infinity, pf_FeasibilityCutRelativeThreshold());
    std::vector<std::pair<int, double> > magnitudeRow;      // S - sum_k t_k >= 0
    magnitudeRow.push_back(std::make_pair(output.magnitudeColumn, 1.0));
    for (std::size_t j = 0U; j < system.linkingCount(); ++j)
    {
        if (allocated[j] == 0.0) continue;
        std::map<int, double> activity;         // a_k y-hat_k over the program's columns
        for (std::size_t i = 0U; i < system.rowCount(); ++i)
        {
            const double entry = system.rows[i][j] * allocated[j];
            if (entry == 0.0 || output.multiplierColumn[i] < 0) continue;
            activity[output.multiplierColumn[i]] += entry;
            if (output.negativePartColumn[i] >= 0) activity[output.negativePartColumn[i]] -= entry;
        }
        if (activity.empty()) continue;
        const int bound = addColumn(0.0, infinity, 0.0);
        for (int sign = -1; sign <= 1; sign += 2)
        {
            std::vector<std::pair<int, double> > row;
            row.push_back(std::make_pair(bound, 1.0));
            for (std::map<int, double>::const_iterator term = activity.begin(); term != activity.end(); ++term)
            {
                if (!std::isfinite(term->second))
                {
                    return pf_Status::failure(makeCutError(
                        pf_ErrorCodes::InvalidData, "A coefficient's activity is not finite in the Farkas program."));
                }
                if (term->second != 0.0) row.push_back(std::make_pair(term->first, sign * term->second));
            }
            addRow(row, 0.0, infinity);
        }
        magnitudeRow.push_back(std::make_pair(bound, -1.0));
    }
    addRow(magnitudeRow, 0.0, infinity);
    std::map<int, double> beta;                 // b'r - sum_j support_j over the program's columns
    for (std::size_t i = 0U; i < system.rowCount(); ++i)
    {
        if (output.multiplierColumn[i] < 0 || system.rowRhs[i] == 0.0) continue;
        beta[output.multiplierColumn[i]] += system.rowRhs[i];
        if (output.negativePartColumn[i] >= 0) beta[output.negativePartColumn[i]] -= system.rowRhs[i];
    }
    for (std::size_t k = 0U; k < supportsInRhs.size(); ++k) beta[supportsInRhs[k].first] += supportsInRhs[k].second;
    for (int sign = -1; sign <= 1; sign += 2)
    {
        std::vector<std::pair<int, double> > row;
        row.push_back(std::make_pair(output.magnitudeColumn, 1.0));
        for (std::map<int, double>::const_iterator term = beta.begin(); term != beta.end(); ++term)
        {
            if (term->second != 0.0) row.push_back(std::make_pair(term->first, sign * term->second));
        }
        addRow(row, 0.0, infinity);
    }
    return pf_Status::success();
}

std::vector<double> pf_FarkasProgramMultipliers(
    const pf_FarkasProgram&    program,
    const std::vector<double>& columnValues)
{
    std::vector<double> multipliers(program.multiplierColumn.size(), 0.0);
    for (std::size_t i = 0U; i < multipliers.size(); ++i)
    {
        const int positive = program.multiplierColumn[i];
        if (positive < 0 || static_cast<std::size_t>(positive) >= columnValues.size()) continue;
        multipliers[i] = columnValues[static_cast<std::size_t>(positive)];
        const int negative = program.negativePartColumn[i];
        if (negative >= 0 && static_cast<std::size_t>(negative) < columnValues.size())
        {
            multipliers[i] -= columnValues[static_cast<std::size_t>(negative)];
        }
    }
    return multipliers;
}

//*****************************************************************
//*  Optimality                                                   *
//*****************************************************************

namespace
{
/**
 * THE DUALS' REPAIR BY ROWS. A reduced cost whose sign against an infinite
 * bound the enclosure does not prove is moved onto its side by RAISING the
 * multiplier of a row whose entry on that column moves it the right way when
 * raised (raising u_i by t changes d_j by -a_ij t): a row whose only recourse
 * column it is first, then any such row, the largest entry first. The raise
 * is twice the shortfall the enclosure shows, doubled until the enclosure
 * proves the sign; then every column is proven again, since a row shared with
 * other columns moves their reduced costs too. A raised multiplier keeps the
 * duals feasible -- an inequality row's multiplier only grows, an '=' row's is
 * free -- so the cut they give is valid at every allocation. false, with the
 * column named, where no row can be raised for a column, or where a free
 * column's reduced cost is not proven zero.
 */
struct DualRepair
{
    int raises = 0;
    int lowerings = 0;
    double largest = 0.0;
    std::vector<std::size_t> rows;
    std::string refusal;
};

bool repairDuals(const pf_LinkingSystem& system, std::vector<double>& duals, DualRepair& repair)
{
    std::vector<std::size_t> columnsInRow(system.rowCount(), 0U);
    for (std::size_t j = 0U; j < system.recourseColumns.size(); ++j)
    {
        const pf_RecourseColumn& column = system.recourseColumns[j];
        for (std::size_t k = 0U; k < column.rowIndex.size(); ++k)
        {
            if (column.rowValue[k] != 0.0) ++columnsInRow[column.rowIndex[k]];
        }
    }
    const std::size_t passes = system.recourseColumns.size() + 1U;
    for (std::size_t pass = 0U; pass < passes; ++pass)
    {
        bool everyProven = true;
        for (std::size_t j = 0U; j < system.recourseColumns.size(); ++j)
        {
            const pf_RecourseColumn& column = system.recourseColumns[j];
            const SignNeed need = needUnderDuals(column);
            if (need == SignNeed::None) continue;
            const Enclosure reduced = reducedCostOf(column, duals);
            std::ostringstream why;
            why << std::setprecision(17);
            if (!reduced.finite)
            {
                why << "the reduced cost of recourse column " << columnLabel(column, j) << " is not finite";
                repair.refusal = why.str();
                return false;
            }
            const SignProof proof = proveSign(reduced, need);
            if (proof == SignProof::Proven) continue;
            everyProven = false;
            why << "the reduced cost " << describedValue(reduced) << " of recourse column "
                << columnLabel(column, j) << " is " << (proof == SignProof::Wrong ? "proven off " : "not proven ")
                << sideOf(need) << " where its bound is infinite";
            if (need == SignNeed::Zero)
            {
                why << ", and no raised multiplier proves a free column's reduced cost zero";
                repair.refusal = why.str();
                return false;
            }
            std::size_t chosen = column.rowIndex.size();
            bool chosenAlone = false;
            for (std::size_t k = 0U; k < column.rowIndex.size(); ++k)
            {
                const double entry = column.rowValue[k];
                const bool moves = (need == SignNeed::NonNegative) ? (entry < 0.0) : (entry > 0.0);
                if (!moves) continue;
                const bool alone = columnsInRow[column.rowIndex[k]] == 1U;
                if (chosen == column.rowIndex.size() || (alone && !chosenAlone)
                    || (alone == chosenAlone && std::fabs(entry) > std::fabs(column.rowValue[chosen])))
                {
                    chosen = k;
                    chosenAlone = alone;
                }
            }
            // WHERE NO ROW CAN BE RAISED, A POSITIVE MULTIPLIER IS LOWERED: a row whose entry on the column has the other
            // sign moves the reduced cost the right way as its multiplier falls (lowering u_i by t changes d_j by
            // +a_ij t), and a multiplier lowered toward zero, never past it, keeps the duals feasible whatever the
            // row's sense. A row whose only recourse column it is first, then the largest such multiplier.
            bool lowering = false;
            if (chosen == column.rowIndex.size())
            {
                for (std::size_t k = 0U; k < column.rowIndex.size(); ++k)
                {
                    const double entry = column.rowValue[k];
                    const bool moves = (need == SignNeed::NonNegative) ? (entry > 0.0) : (entry < 0.0);
                    if (!moves || !(duals[column.rowIndex[k]] > 0.0)) continue;
                    const bool alone = columnsInRow[column.rowIndex[k]] == 1U;
                    if (chosen == column.rowIndex.size() || (alone && !chosenAlone)
                        || (alone == chosenAlone && duals[column.rowIndex[k]] > duals[column.rowIndex[chosen]]))
                    {
                        chosen = k;
                        chosenAlone = alone;
                    }
                }
                lowering = chosen != column.rowIndex.size();
            }
            if (chosen == column.rowIndex.size())
            {
                why << ", and no row's multiplier, raised or lowered toward zero, moves it there";
                repair.refusal = why.str();
                return false;
            }
            const std::size_t row = column.rowIndex[chosen];
            const double shortfall = (need == SignNeed::NonNegative) ? reduced.error - reduced.value
                                                                     : reduced.value + reduced.error;
            double raise = std::max(2.0 * shortfall / std::fabs(column.rowValue[chosen]),
                                    std::nextafter(std::fabs(duals[row]), std::numeric_limits<double>::infinity())
                                        - std::fabs(duals[row]));
            bool proven = false;
            for (int attempt = 0; attempt < 64 && !proven; ++attempt, raise *= 2.0)
            {
                std::vector<double> trial = duals;
                if (lowering)
                {
                    if (raise > duals[row]) raise = duals[row];
                    trial[row] -= raise;
                }
                else
                {
                    trial[row] += raise;
                }
                const Enclosure after = reducedCostOf(column, trial);
                if (after.finite && proveSign(after, need) == SignProof::Proven)
                {
                    duals = trial;
                    proven = true;
                    ++(lowering ? repair.lowerings : repair.raises);
                    repair.largest = std::max(repair.largest, raise);
                    if (std::find(repair.rows.begin(), repair.rows.end(), row) == repair.rows.end())
                    {
                        repair.rows.push_back(row);
                    }
                }
                else if (lowering && raise >= duals[row])
                {
                    break;      // lowered to zero and still unproven: this row cannot do it
                }
            }
            if (!proven)
            {
                why << ", and " << (lowering ? "lowering" : "raising") << " row " << row << "'s multiplier did not prove it";
                repair.refusal = why.str();
                return false;
            }
        }
        if (everyProven) return true;
    }
    repair.refusal = "the duals' repair did not settle in as many passes as there are recourse columns";
    return false;
}
} // namespace

pf_Status pf_MakeOptimalityCut(
    const pf_LinkingSystem&    system,
    const std::vector<double>& duals,
    double                     recourseCost,
    pf_CutPayload&             output)
{
    if (!system.wellFormed())
    {
        return pf_Status::failure(makeCutError(
            pf_ErrorCodes::InvalidData,
            "An optimality cut cannot be built from a malformed linking system."));
    }
    if (!std::isfinite(recourseCost))
    {
        return pf_Status::failure(makeCutError(
            pf_ErrorCodes::InvalidData, "A recourse cost must be finite."));
    }
    if (duals.size() != system.rowCount())
    {
        std::ostringstream detail;
        detail << "A cut multiplier has " << duals.size()
               << " entries but the linking system has " << system.rowCount() << " row(s).";
        return pf_Status::failure(makeCutError(pf_ErrorCodes::InvalidData, detail.str()));
    }
    if (!allFinite(duals))
    {
        return pf_Status::failure(makeCutError(
            pf_ErrorCodes::InvalidData, "A cut multiplier carries a non-finite entry."));
    }

    // THE DUALS ARE PROVEN FEASIBLE BEFORE THEY BOUND ANYTHING: repaired by rows where the enclosure does not
    // prove a reduced cost's sign against an infinite bound, refused where no row can be raised for it.
    std::vector<double> repaired = duals;
    DualRepair repair;
    if (!repairDuals(system, repaired, repair))
    {
        return pf_Status::failure(makeCutError(
            pf_ErrorCodes::InvalidData, "The optimality cut is refused: " + repair.refusal + "."));
    }

    // The recourse columns' term: each column's reduced cost at the bound that minimises it, as a lower bound.
    double recourseTerm = 0.0;
    std::size_t failedColumn = 0U;
    if (!termUnderDuals(system, repaired, recourseTerm, failedColumn))
    {
        return pf_Status::failure(makeCutError(
            pf_ErrorCodes::InvalidData,
            "The duals do not yield a finite recourse-column support term over this model's bounds (column "
                + columnLabel(system.recourseColumns[failedColumn], failedColumn) + ")."));
    }

    EnclosedSum rhs;
    for (std::size_t i = 0U; i < system.rowCount(); ++i) rhs.addProduct(repaired[i], system.rowRhs[i]);
    std::vector<double> coefficients(system.linkingCount(), 0.0);
    std::vector<double> coefficientError(system.linkingCount(), 0.0);
    bool finite = rhs.finite();
    for (std::size_t j = 0U; j < system.linkingCount(); ++j)
    {
        EnclosedSum coefficient;
        for (std::size_t i = 0U; i < system.rowCount(); ++i) coefficient.addProduct(repaired[i], system.rows[i][j]);
        // A linking column's coefficient is (u'B)_j less the column's OWN cost in this model: the recourse the
        // engine reports charges that cost at the allocation, so the row bounding theta moves with it.
        if (!system.linkingCosts.empty()) coefficient.add(-system.linkingCosts[j]);
        coefficients[j] = coefficient.value();
        coefficientError[j] = coefficient.bound();
        finite = finite && coefficient.finite();
    }
    if (!finite)
    {
        return pf_Status::failure(makeCutError(
            pf_ErrorCodes::InvalidData, "An optimality cut's intermediate overflowed."));
    }

    output = pf_CutPayload();
    if (repair.raises + repair.lowerings > 0)
    {
        std::ostringstream note;
        note << std::setprecision(17) << "duals_repaired=" << (repair.raises + repair.lowerings) << " raised="
             << repair.raises << " lowered=" << repair.lowerings << " rows=";
        for (std::size_t k = 0U; k < repair.rows.size(); ++k) note << (k == 0U ? "" : ",") << repair.rows[k];
        note << " largest=" << repair.largest
             << ": reduced costs the enclosure did not prove on the side their infinite bounds require, made so by"
                " moving those rows' multipliers";
        output.diagnostics.push_back(note.str());
    }
    output.kind = pf_CutKind::Optimality;
    output.cut.sense = ">=";
    // u'b PLUS the objective's constant PLUS the recourse columns' term: the
    // recourse the engine reports includes all three, so the cut bounding
    // theta by that recourse must too. Each is added only when there is
    // one, so a cut of a system without them carries u'b alone, bit for bit.
    if (system.objectiveConstant != 0.0) rhs.add(system.objectiveConstant);
    output.cut.rhs = rhs.value();
    if (recourseTerm != 0.0) output.cut.rhs += recourseTerm;
    // THE OBJECTIVE'S CONSTANT IS A ROUNDED SUM: where it is not its exact value the right-hand side comes down by its
    // error bound, rounded outward, whatever the domain.
    if (system.objectiveConstantError > 0.0)
    {
        EnclosedSum lowered;
        lowered.add(output.cut.rhs);
        lowered.add(-system.objectiveConstantError);
        output.cut.rhs = lowerOf(lowered);
        std::ostringstream note;
        note << std::setprecision(17) << "constant_lowered=" << system.objectiveConstantError
             << ": the objective's constant is not its exact value, and the right-hand side is lowered by its error bound";
        output.diagnostics.push_back(note.str());
    }

    // THE STORED ROW, made valid over the linking columns' declared bounds (storeRowOverDomain): theta's coefficient
    // is 1 exactly, so the linking coefficients and the right-hand side are all that is rounded.
    {
        std::vector<double> rhsTerms;
        if (system.objectiveConstant != 0.0) rhsTerms.push_back(system.objectiveConstant);
        if (recourseTerm != 0.0) rhsTerms.push_back(recourseTerm);
        double stored = output.cut.rhs;
        const StoredRow row = storeRowOverDomain(system, repaired, true, rhsTerms, coefficients, coefficientError,
                                                 rhs.bound() + 2.0 * kUnitRoundoff * std::fabs(output.cut.rhs), stored);
        if (row.refused)
        {
            return pf_Status::failure(makeCutError(
                pf_ErrorCodes::InvalidData, "The optimality cut is refused: " + storedRowRefusal(system, row) + "."));
        }
        if (row.lowering > 0.0 || row.moved > 0U)
        {
            output.cut.rhs = stored;
            std::ostringstream note;
            note << std::setprecision(17) << "stored_row_lowered=" << row.lowering << " rounded=" << row.rounded
                 << " moved=" << row.moved
                 << ": coefficients moved to the side their columns' finite bounds bound and the right-hand side"
                    " lowered, so that the rounded row holds over the declared domain";
            output.diagnostics.push_back(note.str());
        }
    }

    // pf_theta FIRST, at +1. Its position is not arithmetic, but it is what a
    // reader of the serialized cut sees first, and the epigraph term is what
    // distinguishes this family from the other one.
    pf_CutCoefficient theta;
    theta.name = pf_BendersThetaName();
    theta.value = 1.0;
    output.cut.coeffs.push_back(theta);

    for (std::size_t j = 0U; j < system.linkingCount(); ++j)
    {
        pf_CutCoefficient coefficient;
        coefficient.name = system.linkingNames[j];
        coefficient.value = coefficients[j];
        output.cut.coeffs.push_back(coefficient);
    }

    output.hasRecourseCost = true;
    output.recourseCost = recourseCost;
    return pf_Status::success();
}

pf_Status pf_MakeOptimalityCut(
    const pf_LinkingSystem&    system,
    const std::vector<double>& duals,
    const std::vector<char>&   rowSense,
    double                     recourseCost,
    pf_CutPayload&             output)
{
    if (!system.wellFormed())
    {
        return pf_Status::failure(makeCutError(
            pf_ErrorCodes::InvalidData,
            "An optimality cut cannot be built from a malformed linking system."));
    }
    const pf_Status senses = checkRowSenses(system, rowSense);
    if (!senses) return senses;
    // a length or a value the cut itself refuses is refused there, by name
    if (duals.size() != system.rowCount() || !allFinite(duals)) return pf_MakeOptimalityCut(system, duals, recourseCost, output);

    // THE DUALS ARE FEASIBLE BY ROWS BEFORE THEY BOUND ANYTHING, judged as a ray is: on an inequality row (its >= form)
    // a negative multiplier within kSignTolerance of the largest is noise and is set to zero; one beyond it is not a
    // dual of this model, and the cut it would give lies above the recourse wherever that row is slack.
    double largestMultiplier = 0.0;
    for (std::size_t i = 0U; i < duals.size(); ++i) largestMultiplier = std::max(largestMultiplier, std::fabs(duals[i]));
    const double noise = kSignTolerance * largestMultiplier;
    std::vector<double> feasible = duals;
    int clamped = 0;
    double clampedLargest = 0.0;
    std::ostringstream wrong;
    wrong << std::setprecision(17);
    int wrongRows = 0;
    for (std::size_t i = 0U; i < feasible.size(); ++i)
    {
        if (rowSense[i] == 'N')
        {
            feasible[i] = 0.0;
            continue;
        }
        if (rowSense[i] == 'E' || !(feasible[i] < 0.0)) continue;
        if (feasible[i] < -noise)
        {
            wrong << (wrongRows == 0 ? "" : ", ") << "row " << i << " (" << feasible[i] << ")";
            ++wrongRows;
            continue;
        }
        clampedLargest = std::max(clampedLargest, -feasible[i]);
        feasible[i] = 0.0;
        ++clamped;
    }
    if (wrongRows > 0)
    {
        std::ostringstream detail;
        detail << std::setprecision(17) << "The optimality cut is refused: the multiplier on inequality "
               << (wrongRows == 1 ? "row " : "rows ") << wrong.str().substr(4) << " is negative beyond " << kSignTolerance
               << " of the largest multiplier (" << largestMultiplier << "), so the duals are not this model's and the cut"
               << " they give lies above the recourse wherever that row is slack.";
        return pf_Status::failure(makeCutError(pf_ErrorCodes::InvalidData, detail.str()));
    }
    const pf_Status made = pf_MakeOptimalityCut(system, feasible, recourseCost, output);
    if (made && clamped > 0)
    {
        std::ostringstream note;
        note << std::setprecision(17) << "duals_clamped=" << clamped << " largest=" << clampedLargest
             << ": multipliers negative on an inequality row within " << kSignTolerance
             << " of the largest, set to zero";
        output.diagnostics.push_back(note.str());
    }
    return made;
}

pf_Status pf_SumOptimalityCuts(
    const std::vector<pf_Cut>&      cuts,
    const std::vector<std::string>& columnNames,
    const std::vector<double>&      columnLower,
    const std::vector<double>&      columnUpper,
    pf_Cut&                         sum,
    std::string&                    note)
{
    sum = pf_Cut();
    note.clear();
    const std::size_t columns = columnNames.size();
    if (cuts.empty() || columns == 0U || columnLower.size() != columns || columnUpper.size() != columns)
    {
        return pf_Status::failure(makeCutError(
            pf_ErrorCodes::InvalidData, "A sum of optimality cuts needs its cuts and one pair of bounds per column."));
    }
    // The cuts as a linking system: row k is cut k's coefficients on the named columns and its right-hand side, and
    // the sum is the row of the multipliers (1, ..., 1), so the stored row's rule reads the exact sums.
    pf_LinkingSystem system;
    system.linkingNames = columnNames;
    system.linkingLower = columnLower;
    system.linkingUpper = columnUpper;
    for (std::size_t k = 0U; k < cuts.size(); ++k)
    {
        std::vector<double> row(columns, 0.0);
        std::vector<bool> seen(columns, false);
        bool theta = false;
        for (std::size_t i = 0U; i < cuts[k].coeffs.size(); ++i)
        {
            const pf_CutCoefficient& coefficient = cuts[k].coeffs[i];
            if (coefficient.name == pf_BendersThetaName())
            {
                theta = (coefficient.value == 1.0) && !theta;
                if (!theta) break;
                continue;
            }
            std::size_t j = 0U;
            while (j < columns && columnNames[j] != coefficient.name) ++j;
            if (j == columns || seen[j] || !std::isfinite(coefficient.value))
            {
                return pf_Status::failure(makeCutError(
                    pf_ErrorCodes::InvalidData,
                    "An optimality cut in a sum names '" + coefficient.name
                        + "', which is not one of the sum's columns, is named twice or carries no finite value."));
            }
            seen[j] = true;
            row[j] = coefficient.value;
        }
        if (!theta || cuts[k].sense != ">=" || !std::isfinite(cuts[k].rhs))
        {
            return pf_Status::failure(makeCutError(
                pf_ErrorCodes::InvalidData, "An optimality cut in a sum carries theta at 1 once, the sense >= and a finite right-hand side."));
        }
        system.rows.push_back(row);
        system.rowRhs.push_back(cuts[k].rhs);
    }
    const std::vector<double> ones(cuts.size(), 1.0);
    EnclosedSum rhs;
    for (std::size_t k = 0U; k < cuts.size(); ++k) rhs.addProduct(ones[k], system.rowRhs[k]);
    std::vector<double> coefficients(columns, 0.0);
    std::vector<double> coefficientError(columns, 0.0);
    bool finite = rhs.finite();
    for (std::size_t j = 0U; j < columns; ++j)
    {
        EnclosedSum coefficient;
        for (std::size_t k = 0U; k < cuts.size(); ++k) coefficient.addProduct(ones[k], system.rows[k][j]);
        coefficients[j] = coefficient.value();
        coefficientError[j] = coefficient.bound();
        finite = finite && coefficient.finite();
    }
    if (!finite)
    {
        return pf_Status::failure(makeCutError(
            pf_ErrorCodes::InvalidData, "A sum of optimality cuts overflowed."));
    }
    double stored = rhs.value();
    const StoredRow row = storeRowOverDomain(system, ones, false, std::vector<double>(), coefficients, coefficientError,
                                             rhs.bound(), stored);
    if (row.refused)
    {
        return pf_Status::failure(makeCutError(
            pf_ErrorCodes::InvalidData, "The sum of the optimality cuts is refused: " + storedRowRefusal(system, row) + "."));
    }
    sum.sense = ">=";
    sum.rhs = stored;
    pf_CutCoefficient theta;
    theta.name = pf_BendersThetaName();
    theta.value = 1.0;
    sum.coeffs.push_back(theta);
    for (std::size_t j = 0U; j < columns; ++j)
    {
        pf_CutCoefficient coefficient;
        coefficient.name = columnNames[j];
        coefficient.value = coefficients[j];
        sum.coeffs.push_back(coefficient);
    }
    if (row.lowering > 0.0 || row.moved > 0U)
    {
        std::ostringstream text;
        text << std::setprecision(17) << " stored_lowered=" << row.lowering << " rounded=" << row.rounded
             << " moved=" << row.moved;
        note = text.str();
    }
    return pf_Status::success();
}

//*****************************************************************
//*  Evaluation                                                   *
//*****************************************************************

double pf_CutSlackAt(const pf_Cut& cut, const pf_AllocationPayload& allocation)
{
    double activity = 0.0;
    for (std::size_t i = 0U; i < cut.coeffs.size(); ++i)
    {
        const pf_CutCoefficient& coefficient = cut.coeffs[i];
        if (coefficient.name == pf_BendersThetaName()) continue;
        double value = 0.0;
        if (allocation.find(coefficient.name, value))
        {
            activity += coefficient.value * value;
        }
        // A name the allocation does not carry contributes zero, which is
        // correct rather than lenient: a child's cut names only that child's
        // coupling variables and the rest genuinely do not appear in it.
    }
    return activity - cut.rhs;
}

double pf_CutViolationAt(const pf_Cut& cut, const pf_AllocationPayload& allocation)
{
    return -pf_CutSlackAt(cut, allocation);
}

bool pf_CheckOptimalityCutIdentity(
    const pf_CutPayload&       payload,
    const pf_LinkingSystem&    system,
    const std::vector<double>& allocationValues,
    double                     tolerance)
{
    if (payload.kind != pf_CutKind::Optimality) return false;
    if (!payload.hasRecourseCost) return false;
    if (allocationValues.size() != system.linkingCount()) return false;

    // rhs - (u'B) . y-hat, read straight off the built cut rather than
    // recomputed from the duals: the point is to check the CUT, so
    // recomputing its coefficients here would check nothing.
    double activity = 0.0;
    for (std::size_t i = 0U; i < payload.cut.coeffs.size(); ++i)
    {
        const pf_CutCoefficient& coefficient = payload.cut.coeffs[i];
        if (coefficient.name == pf_BendersThetaName()) continue;
        for (std::size_t j = 0U; j < system.linkingCount(); ++j)
        {
            if (system.linkingNames[j] == coefficient.name)
            {
                activity += coefficient.value * allocationValues[j];
                break;
            }
        }
    }

    // RELATIVE to the recourse's magnitude. At a recourse
    // of magnitude one or less this is the absolute test.
    const double implied = payload.cut.rhs - activity;
    return std::fabs(implied - payload.recourseCost)
        <= tolerance * std::max(1.0, std::fabs(payload.recourseCost));
}

//*****************************************************************
//*  The recourse floor                                           *
//*****************************************************************

// The floor over a model's column bounds (pf_ObjectiveFloorOverBounds) is pf_ObjectiveFloor.h's, the rule the deep gate
// applies too; here it is read off a solver's model.

double pf_ModelObjectiveFloor(
    const OsiSolverInterface&         solver,
    const std::map<std::string, int>& nameToColumn,
    std::string&                      unboundedColumn)
{
    const int columns = solver.getNumCols();
    const double* const objective = solver.getObjCoefficients();
    const double* const lower = solver.getColLower();
    const double* const upper = solver.getColUpper();
    if (columns <= 0 || objective == NULL || lower == NULL || upper == NULL)
    {
        unboundedColumn.clear();
        return 0.0;
    }

    std::vector<std::string> names(static_cast<std::size_t>(columns));
    for (std::map<std::string, int>::const_iterator it = nameToColumn.begin();
         it != nameToColumn.end(); ++it)
    {
        if (it->second < 0 || it->second >= columns) continue;
        std::string& name = names[static_cast<std::size_t>(it->second)];
        if (name.empty()) name = it->first;
    }

    // Osi's infinity is whatever the solver says; anything at or beyond it
    // is infinite, exactly as the MPS reader's 1e30 is.
    const double infinity = solver.getInfinity();
    std::vector<double> cost(objective, objective + columns);
    std::vector<double> lo(lower, lower + columns);
    std::vector<double> up(upper, upper + columns);
    for (int j = 0; j < columns; ++j)
    {
        if (lo[j] <= -infinity) lo[j] = -std::numeric_limits<double>::infinity();
        if (up[j] >=  infinity) up[j] =  std::numeric_limits<double>::infinity();
    }

    // The MPS objective row's RHS is MINUS the constant, and Osi keeps that
    // RHS as OsiObjOffset. Zimpl never writes one (it carries a constant as a
    // pinned column, which the loop above already counts), so this is 0.0 on
    // every model in the tree; it is read so the rule is Z52's in full.
    double offset = 0.0;
    solver.getDblParam(OsiObjOffset, offset);

    return pf_ObjectiveFloorOverBounds(names, cost, lo, up, -offset, unboundedColumn);
}

void pf_StampRecourseFloor(
    pf_CutPayload&     payload,
    double             floor,
    const std::string& unboundedColumn)
{
    payload.hasRecourseFloor = true;
    payload.recourseFloor = floor;
    payload.recourseFloorUnboundedColumn = std::isfinite(floor) ? std::string() : unboundedColumn;
}

//*****************************************************************
//*  The solver-facing half                                       *
//*****************************************************************

double pf_AllocationAtBound(double value, double lower, double upper, double infinity)
{
    if (!std::isfinite(value)) return value;
    if (lower > -infinity && value < lower && lower - value <= kAllocationBoundSnap * std::max(1.0, std::fabs(lower)))
    {
        return lower;
    }
    if (upper < infinity && value > upper && value - upper <= kAllocationBoundSnap * std::max(1.0, std::fabs(upper)))
    {
        return upper;
    }
    return value;
}

pf_Status pf_FixVariablesByAllocation(
    OsiSolverInterface&               solver,
    const pf_AllocationPayload&       allocation,
    const std::map<std::string, int>& nameToColumn,
    std::vector<pf_SavedColumnBound>& saved)
{
    saved.clear();

    const double* const liveLower = solver.getColLower();
    const double* const liveUpper = solver.getColUpper();
    const int columns = solver.getNumCols();
    if (liveLower == NULL || liveUpper == NULL)
    {
        return pf_Status::failure(makeCutError(
            pf_ErrorCodes::InvalidState,
            "The subproblem solver holds no column bounds to fix against."));
    }

    // COPIED, not aliased. This build's OsiClp hands back the model's own
    // array and setColBounds() mutates it in place, so a snapshot taken
    // through the live pointer would read back whatever an earlier iteration
    // of the loop below had already written. That matters because the child's
    // name map is not injective -- a .tbl alias and the MPS spelling of one
    // variable both resolve to one column -- and the second entry would then
    // save the pinned value as if it were the authored bound, pinning the
    // column at it for the life of the model. The restore site's invariant is
    // that the next round's allocation is applied to the model as authored,
    // not to the model as the previous round left it.
    const std::vector<double> lower(liveLower, liveLower + columns);
    const std::vector<double> upper(liveUpper, liveUpper + columns);

    for (std::size_t i = 0U; i < allocation.values.size(); ++i)
    {
        const pf_AllocationValue& value = allocation.values[i];
        const std::map<std::string, int>::const_iterator found =
            nameToColumn.find(value.name);
        if (found == nameToColumn.end())
        {
            // NOT a silent skip. A name the model does not carry means the
            // master and this subproblem disagree about the coupling, and
            // every cut produced under that disagreement is wrong -- so the
            // round fails visibly instead of returning a plausible cut.
            pf_RestoreColumnBounds(solver, saved);
            return pf_Status::failure(makeCutError(
                pf_ErrorCodes::LookupFailed,
                "The allocation fixes '" + value.name
                    + "', which this subproblem's model does not declare."));
        }
        const int column = found->second;
        if (column < 0 || column >= columns)
        {
            pf_RestoreColumnBounds(solver, saved);
            return pf_Status::failure(makeCutError(
                pf_ErrorCodes::InvalidData,
                "The column index for '" + value.name + "' is out of range."));
        }

        const double pf_Infinity = solver.getInfinity();
        // a value past a finite bound by no more than the engines' stated tolerance is that bound
        const double fixedValue = pf_AllocationAtBound(value.value, lower[column], upper[column], pf_Infinity);
        if (!std::isfinite(fixedValue)
            || (lower[column] > -pf_Infinity && fixedValue < lower[column])
            || (upper[column] < pf_Infinity && fixedValue > upper[column]))
        {
            pf_RestoreColumnBounds(solver, saved);
            return pf_Status::failure(makeCutError(
                pf_ErrorCodes::InvalidData,
                "The allocation for '" + value.name
                    + "' lies outside this subproblem's authored column bounds."));
        }

        pf_SavedColumnBound bound;
        bound.column = column;
        bound.lower = lower[column];
        bound.upper = upper[column];
        saved.push_back(bound);

        solver.setColBounds(column, fixedValue, fixedValue);
    }

    return pf_Status::success();
}

pf_Status pf_RestoreColumnBounds(
    OsiSolverInterface&                     solver,
    const std::vector<pf_SavedColumnBound>& saved)
{
    for (std::size_t i = 0U; i < saved.size(); ++i)
    {
        solver.setColBounds(saved[i].column, saved[i].lower, saved[i].upper);
    }
    return pf_Status::success();
}

pf_Status pf_FarkasRayFromSolver(
    OsiSolverInterface&      solver,
    const std::vector<char>& rowSense,
    std::vector<double>&     ray)
{
    ray.clear();

    const int rows = solver.getNumRows();
    if (static_cast<std::size_t>(rows) != rowSense.size())
    {
        return pf_Status::failure(makeCutError(
            pf_ErrorCodes::InvalidData,
            "The row-sense vector does not match the solver's row count."));
    }

    // Osi's contract (OsiSolverInterface.hpp, getDualRays): the solver
    // allocates each ray with new[] and the client frees it with delete[].
    // OsiClp's rays come from ClpSimplex::infeasibilityRay(), which is new[]
    // on both of its arms (ClpCopyOfArray, and the fullRay branch), so free()
    // here would be an alloc-dealloc mismatch.
    std::vector<double*> rays = solver.getDualRays(1);
    if (rays.empty() || rays[0] == NULL)
    {
        for (std::size_t i = 0U; i < rays.size(); ++i) { delete[] rays[i]; }
        return pf_Status::failure(makeCutError(
            pf_ErrorCodes::UnsupportedOperation,
            "The subproblem solver reported infeasibility but produced no Farkas ray."));
    }

    ray.assign(rays[0], rays[0] + rows);
    for (std::size_t i = 0U; i < rays.size(); ++i) { delete[] rays[i]; }

    if (!allFinite(ray))
    {
        ray.clear();
        return pf_Status::failure(makeCutError(
            pf_ErrorCodes::InvalidData, "A Farkas ray carries a non-finite entry."));
    }

    // ORIENTATION. This build's convention wants r >= 0 on >= rows (the
    // memo's orientation section). Osi reports the ray in the solver's own orientation, whose
    // overall sign is not set by the interface contract, so it is measured
    // rather than assumed: tests/unit/pf_BendersCuts_Tests.cpp builds the
    // memo's 2x2 in Clp and requires this function to yield the hand-computed
    // cut. A <= row's multiplier is negated so that the row reads as its
    // negation, which is the form pf_BuildLinkingSystem() already put it in.
    for (std::size_t i = 0U; i < ray.size(); ++i)
    {
        if (rowSense[i] == 'L') ray[i] = -ray[i];
    }

    // THE ORIENTATION IS DECIDED BY WHAT THE RAY
    // CERTIFIES, never by a vote over its signs. A sign vote over the 'G'/'L'
    // rows alone would leave a certificate living on '=' rows with
    // Clp's sign as it comes -- and Clp's raw ray is the NEGATED certificate on
    // every case measured (the memo's 2x2, xxr2, rayscale) -- and would
    // refuse a mixed ray outright. The property that matters is this one:
    // a Farkas ray certifies that the rows cannot hold at the pinned columns,
    //
    //     r'b - sum over PINNED columns j of (r'A)_j x_j  >  0
    //
    // (b and A in the >= convention). At a child the pinned columns are the
    // allocation, so this is exactly "the cut is violated at y-hat", read off
    // the solver for callers that hold no allocation; the child and certify()
    // decide on the cut itself (pf_MakeOrientedFeasibilityCut), for every
    // engine. A ray at zero is left as delivered, and the row-sign consistency
    // a valid ray has is a diagnostic there, never a refusal here.
    if (certificationValue(solver, rowSense, ray) < 0.0)
    {
        for (std::size_t i = 0U; i < ray.size(); ++i) ray[i] = -ray[i];
    }

    return pf_Status::success();
}

namespace
{
// Why the delivered ray certifies nothing, in the words the certificate's diagnostic carries.
std::string notCertifiedBecause(const pf_RayOrientation& orientation)
{
    if (orientation.inconsistentRows > 0)
    {
        std::ostringstream why;
        why << "its row signs are inconsistent on rows ";
        for (std::size_t k = 0U; k < orientation.inconsistentRowIndices.size(); ++k)
        {
            why << (k == 0U ? "" : ",") << orientation.inconsistentRowIndices[k];
        }
        return why.str();
    }
    if (!orientation.refusal.empty()) return orientation.refusal;
    return "as delivered " + (orientation.deliveredFailure.empty() ? std::string("-") : orientation.deliveredFailure)
        + "; negated " + (orientation.negatedFailure.empty() ? std::string("-") : orientation.negatedFailure);
}
} // namespace

pf_Status pf_ConstructFarkasCertificate(
    const OsiSolverInterface&   engineKind,
    const pf_LinkingSystem&     system,
    const std::vector<char>&    rowSense,
    const pf_AllocationPayload& allocation,
    std::vector<double>&        multipliers,
    double&                     optimum,
    std::vector<double>*        unsnapped,
    double                      signMargin,
    double                      limitSeconds)
{
    multipliers.clear();
    optimum = 0.0;
    if (unsnapped != NULL) unsnapped->clear();

    pf_FarkasProgram program;
    const pf_Status built = pf_BuildFarkasProgram(system, rowSense, allocation, program, signMargin);
    if (!built) return built;

    // A FRESH instance of the child's engine: no data, its own defaults, solved and released here.
    const std::unique_ptr<OsiSolverInterface> engine(engineKind.clone(false));
    if (!engine)
    {
        return pf_Status::failure(makeCutError(
            pf_ErrorCodes::UnsupportedOperation, "The engine supplied no fresh instance to solve the Farkas program."));
    }
    engine->messageHandler()->setLogLevel(0);

    // THE MARGIN IS ENFORCED, NOT TOLERATED. A point the engine calls feasible may miss a row by its primal
    // tolerance -- 1e-7 is Clp's default -- and a margin of 1e-9 inside that would decide nothing: the engine would
    // return the cancelling multipliers the margin exists to exclude. The engine's primal tolerance is set two
    // orders below the margin, never raised.
    double primalTolerance = 0.0;
    if (engine->getDblParam(OsiPrimalTolerance, primalTolerance) && primalTolerance > 1.0e-2 * kSignMargin)
    {
        engine->setDblParam(OsiPrimalTolerance, 1.0e-2 * kSignMargin);
    }

    const double infinity = engine->getInfinity();
    const auto toEngine = [infinity](double value)
    {
        if (value >= std::numeric_limits<double>::infinity()) return infinity;
        if (value <= -std::numeric_limits<double>::infinity()) return -infinity;
        return value;
    };
    const std::size_t columns = program.cost.size();
    std::vector<double> columnLower(columns), columnUpper(columns);
    for (std::size_t c = 0U; c < columns; ++c)
    {
        columnLower[c] = toEngine(program.columnLower[c]);
        columnUpper[c] = toEngine(program.columnUpper[c]);
    }
    std::vector<double> rowLower(program.rows.size()), rowUpper(program.rows.size());
    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, static_cast<int>(columns));
    for (std::size_t r = 0U; r < program.rows.size(); ++r)
    {
        CoinPackedVector row;
        for (std::size_t k = 0U; k < program.rows[r].size(); ++k) row.insert(program.rows[r][k].first, program.rows[r][k].second);
        matrix.appendRow(row);
        rowLower[r] = toEngine(program.rowLower[r]);
        rowUpper[r] = toEngine(program.rowUpper[r]);
    }
    engine->loadProblem(matrix, columnLower.data(), columnUpper.data(), program.cost.data(),
                        rowLower.empty() ? NULL : rowLower.data(), rowUpper.empty() ? NULL : rowUpper.data());
    engine->setObjSense(1.0);
    // the request's engine limit on each of the program's solves, read back from the engine's own verdict
    OsiClpSolverInterface* const clp = dynamic_cast<OsiClpSolverInterface*>(engine.get());
    const bool limited = (clp != nullptr && limitSeconds > 0.0);
    if (limited) clp->getModelPtr()->setMaximumWallSeconds(limitSeconds);
    const auto limitEnded = [&]() { return limited && clp->getModelPtr()->status() == 3 && clp->getModelPtr()->secondaryStatus() == 9; };
    engine->initialSolve();
    if (!engine->isProvenOptimal())
    {
        if (limitEnded())
        {
            std::ostringstream detail;
            detail << std::setprecision(17) << "The engine limit ended the Farkas program's solve (limit_s=" << limitSeconds
                   << "): no certificate is constructed.";
            return pf_Status::failure(makeCutError(pf_ErrorCodes::SolverFailed, detail.str()));
        }
        return pf_Status::failure(makeCutError(
            pf_ErrorCodes::SolverFailed, "The engine proved no optimum of the Farkas program."));
    }
    const double* solution = engine->getColSolution();
    if (solution == NULL)
    {
        return pf_Status::failure(makeCutError(
            pf_ErrorCodes::SolverFailed, "The engine reported no solution of the Farkas program."));
    }
    std::vector<double> values(solution, solution + columns);
    const double deepest = -engine->getObjValue();

    // AMONG THE DEEPEST CERTIFICATES, THE ONE WITH THE LEAST MULTIPLIER MASS. The program's optimum is often reached
    // at many points -- a multiplier on a row whose side is zero at the allocation moves nothing -- and an engine may
    // return any of them. A second solve on the same instance keeps the objective within the install threshold's
    // fraction of the optimum and minimizes the multipliers' total magnitude, so that a row the certificate does not
    // need carries none. Where that solve proves no optimum, the first solution stands.
    if (deepest > 0.0 && std::isfinite(deepest))
    {
        CoinPackedVector objectiveRow;
        for (std::size_t c = 0U; c < columns; ++c)
        {
            if (program.cost[c] != 0.0) objectiveRow.insert(static_cast<int>(c), -program.cost[c]);
        }
        engine->addRow(objectiveRow, deepest - pf_FeasibilityCutRelativeThreshold() * deepest, infinity);
        std::vector<bool> multiplierPart(columns, false);
        for (std::size_t i = 0U; i < program.multiplierColumn.size(); ++i)
        {
            if (program.multiplierColumn[i] >= 0) multiplierPart[static_cast<std::size_t>(program.multiplierColumn[i])] = true;
            if (program.negativePartColumn[i] >= 0) multiplierPart[static_cast<std::size_t>(program.negativePartColumn[i])] = true;
        }
        for (std::size_t c = 0U; c < columns; ++c) engine->setObjCoeff(static_cast<int>(c), multiplierPart[c] ? 1.0 : 0.0);
        engine->resolve();
        solution = engine->getColSolution();
        if (engine->isProvenOptimal() && solution != NULL) values.assign(solution, solution + columns);
    }
    // A certificate is defined up to positive scale, and the second solve shrinks the deepest one by up to its
    // allowance: the multipliers are returned normalized by their largest magnitude, as a ray is.
    const auto normalized = [](std::vector<double> multipliers)
    {
        bool lost = false;
        std::size_t index = 0U;
        std::vector<double> copy = multipliers;
        if (normalizeByMaxAbs(copy, lost, index) && !lost) return copy;
        return multipliers;
    };
    if (unsnapped != NULL) *unsnapped = normalized(pf_FarkasProgramMultipliers(program, values));

    // A value the engine leaves within its own primal tolerance of a bound is AT that bound: the tolerance is the
    // engine's statement that it is, and the certificate is then verified as any delivered ray is.
    double tolerance = 0.0;
    if (!engine->getDblParam(OsiPrimalTolerance, tolerance) || !(tolerance >= 0.0)) tolerance = 0.0;
    for (std::size_t c = 0U; c < columns; ++c)
    {
        if (std::fabs(values[c] - program.columnLower[c]) <= tolerance) values[c] = program.columnLower[c];
        else if (std::fabs(values[c] - program.columnUpper[c]) <= tolerance) values[c] = program.columnUpper[c];
    }

    multipliers = normalized(pf_FarkasProgramMultipliers(program, values));
    optimum = deepest + 0.0;   // the program's proven optimum; a zero optimum reads as 0, never -0
    if (!std::isfinite(optimum) || !allFinite(multipliers) || (unsnapped != NULL && !allFinite(*unsnapped)))
    {
        multipliers.clear();
        if (unsnapped != NULL) unsnapped->clear();
        optimum = 0.0;
        return pf_Status::failure(makeCutError(
            pf_ErrorCodes::SolverFailed, "The Farkas program's solution is not finite."));
    }
    return pf_Status::success();
}

pf_Status pf_MakeCertifiedFeasibilityCut(
    const OsiSolverInterface&   engineKind,
    const pf_LinkingSystem&     system,
    const std::vector<double>&  farkasRay,
    const std::vector<char>&    rowSense,
    const pf_AllocationPayload& allocation,
    pf_Cut&                     output,
    pf_RayOrientation&          orientation,
    double                      limitSeconds)
{
    const pf_Status made = pf_MakeOrientedFeasibilityCut(system, farkasRay, rowSense, allocation, output, orientation);
    if (!made || orientation.certifies) return made;

    // THE DELIVERED RAY CERTIFIES NOTHING. A certificate is constructed from the child's own system, and taken only
    // where it passes the same tests a delivered ray passes; otherwise the delivered ray's cut stands, marked.
    const std::string notCertified = notCertifiedBecause(orientation);
    orientation.notCertified = notCertified;

    // The program is solved first with its margin, which keeps an unbounded column's weight off zero so that the
    // engine returns no multipliers that only cancel to within its tolerance. A certificate that exists only by exact
    // cancellation on such a column is excluded by that margin; where the first program certifies nothing, a second
    // with no margin is solved, and its multipliers are taken only where the exact verification a delivered ray passes
    // certifies them: the margin is the engine's guard, the verification is the proof.
    std::string failure;
    for (int attempt = 0; attempt < 2; ++attempt)
    {
        const double signMargin = (attempt == 0) ? kSignMargin : 0.0;
        std::vector<double> multipliers;
        std::vector<double> unsnapped;
        double optimum = 0.0;
        const pf_Status solved = pf_ConstructFarkasCertificate(engineKind, system, rowSense, allocation, multipliers,
                                                               optimum, &unsnapped, signMargin, limitSeconds);
        if (!solved)
        {
            if (failure.empty())
            {
                failure = "the Farkas program was not solved ("
                    + (solved.error() ? solved.error()->message : std::string("no reason given")) + ")";
            }
            continue;
        }
        if (!(optimum > 0.0))
        {
            if (failure.empty())
            {
                std::ostringstream why;
                why << "the Farkas program's optimum " << optimum
                    << " is not positive: no multipliers separate the allocation beyond the install threshold";
                failure = why.str();
            }
            continue;
        }

        // The multipliers as set to their bounds first, then as the engine left them: each is verified exactly as a
        // delivered ray is, and the first that certifies is taken.
        for (int pass = 0; pass < 2; ++pass)
        {
            const std::vector<double>& candidate = (pass == 0) ? multipliers : unsnapped;
            if (pass == 1 && candidate == multipliers) break;
            pf_Cut constructedCut;
            pf_RayOrientation verified;
            const pf_Status remade =
                pf_MakeOrientedFeasibilityCut(system, candidate, rowSense, allocation, constructedCut, verified);
            if (remade && verified.certifies)
            {
                output = constructedCut;
                verified.constructed = true;
                verified.constructedWithoutMargin = (attempt == 1);
                verified.notCertified = notCertified;
                orientation = verified;
                return pf_Status::success();
            }
            if (failure.empty())
            {
                failure = "the Farkas program's multipliers did not certify on verification ("
                    + (remade ? notCertifiedBecause(verified)
                              : (remade.error() ? remade.error()->message : std::string("no reason given"))) + ")";
            }
        }
    }
    orientation.constructionFailure = failure;
    return pf_Status::success();
}

pf_Status pf_RowDualsFromSolver(
    OsiSolverInterface&      solver,
    const std::vector<char>& rowSense,
    std::vector<double>&     duals)
{
    duals.clear();

    const int rows = solver.getNumRows();
    if (static_cast<std::size_t>(rows) != rowSense.size())
    {
        return pf_Status::failure(makeCutError(
            pf_ErrorCodes::InvalidData,
            "The row-sense vector does not match the solver's row count."));
    }

    const double* const rowPrice = solver.getRowPrice();
    if (rowPrice == NULL)
    {
        return pf_Status::failure(makeCutError(
            pf_ErrorCodes::UnsupportedOperation,
            "The subproblem solver produced no row duals."));
    }

    duals.assign(rowPrice, rowPrice + rows);
    if (!allFinite(duals))
    {
        duals.clear();
        return pf_Status::failure(makeCutError(
            pf_ErrorCodes::InvalidData, "A row dual is not finite."));
    }

    // Same orientation rule as the ray: a <= row is negated into >= form when
    // the linking system is built, so its multiplier is negated to match.
    for (std::size_t i = 0U; i < duals.size(); ++i)
    {
        if (rowSense[i] == 'L') duals[i] = -duals[i];
    }
    return pf_Status::success();
}

pf_Status pf_ModelDualBound(
    const OsiSolverInterface&  model,
    const std::vector<double>& duals,
    double&                    bound,
    std::string&               note)
{
    const double unbounded = std::numeric_limits<double>::infinity();
    bound = -unbounded;
    note.clear();
    const int rows = model.getNumRows();
    const int columns = model.getNumCols();
    const char* const senses = model.getRowSense();
    const double* const rowLower = model.getRowLower();
    const double* const rowUpper = model.getRowUpper();
    const double* const columnLower = model.getColLower();
    const double* const columnUpper = model.getColUpper();
    const double* const objective = model.getObjCoefficients();
    const CoinPackedMatrix* const byColumn = model.getMatrixByCol();
    if (static_cast<std::size_t>(rows) != duals.size() || !allFinite(duals)
        || (columns > 0 && (columnLower == NULL || columnUpper == NULL || objective == NULL))
        || (rows > 0 && (senses == NULL || rowLower == NULL || rowUpper == NULL || byColumn == NULL)))
    {
        note = "the model gives no rows, bounds or costs to bound from, or the duals are not one finite number per row";
        return pf_Status::failure(makeCutError(pf_ErrorCodes::InvalidData, "No dual bound: " + note + "."));
    }
    const double infinity = model.getInfinity();

    // THE ROWS IN THEIR >= FORM, each with the side its dual prices: a >= row its lower side, a <= row its upper side
    // negated, an '=' row either (its multiplier is free), a ranged row the side its dual's sign names. A free row
    // carries no multiplier. On an inequality any multiplier >= 0 bounds, so a wrong-signed one is set to zero.
    pf_LinkingSystem system;               // rows, sides and columns only: no linking column is named
    std::vector<double> multipliers(static_cast<std::size_t>(rows), 0.0);
    std::vector<double> scale(static_cast<std::size_t>(rows), 0.0);
    std::vector<char> rowSense(static_cast<std::size_t>(rows), 'N');
    std::size_t zeroed = 0U;
    for (int i = 0; i < rows; ++i)
    {
        const std::size_t r = static_cast<std::size_t>(i);
        double side = 0.0;
        double multiplier = duals[r];
        switch (senses[i])
        {
        case 'G': scale[r] = 1.0; side = rowLower[i]; rowSense[r] = 'G'; break;
        case 'L': scale[r] = -1.0; side = -rowUpper[i]; rowSense[r] = 'G'; break;
        case 'E': scale[r] = 1.0; side = rowLower[i]; rowSense[r] = 'E'; break;
        case 'R':
            if (multiplier >= 0.0) { scale[r] = 1.0; side = rowLower[i]; }
            else { scale[r] = -1.0; side = -rowUpper[i]; multiplier = -multiplier; }
            rowSense[r] = 'G';
            break;
        default: break;
        }
        if (scale[r] != 0.0 && (!std::isfinite(side) || std::fabs(side) >= infinity))
        {
            scale[r] = 0.0;                // a side that is no side prices nothing
            rowSense[r] = 'N';
        }
        if (scale[r] == 0.0) multiplier = 0.0;
        else if (rowSense[r] == 'G' && multiplier < 0.0)
        {
            multiplier = 0.0;
            ++zeroed;
        }
        multipliers[r] = multiplier;
        system.rows.push_back(std::vector<double>());
        system.rowRhs.push_back(scale[r] == 0.0 ? 0.0 : side);
    }

    // EVERY COLUMN, with its entries in the rows' >= form, its bounds as the model carries them and its cost. A column
    // in no row is a column like any other here: its term is its cost at the bound where that is least.
    for (int j = 0; j < columns; ++j)
    {
        pf_RecourseColumn column;
        if (byColumn != NULL && j < byColumn->getMajorDim())
        {
            const int start = byColumn->getVectorStarts()[j];
            const int length = byColumn->getVectorLengths()[j];
            for (int k = start; k < start + length; ++k)
            {
                const int i = byColumn->getIndices()[k];
                if (i < 0 || i >= rows || scale[static_cast<std::size_t>(i)] == 0.0) continue;
                column.rowIndex.push_back(static_cast<std::size_t>(i));
                column.rowValue.push_back(scale[static_cast<std::size_t>(i)] * byColumn->getElements()[k]);
            }
        }
        column.lower = (columnLower[j] <= -infinity) ? -unbounded : columnLower[j];
        column.upper = (columnUpper[j] >= infinity) ? unbounded : columnUpper[j];
        column.cost = objective[j];
        column.name = model.getColName(j);
        if (!std::isfinite(column.cost) || !allFinite(column.rowValue) || std::isnan(column.lower)
            || std::isnan(column.upper) || column.lower > column.upper)
        {
            note = "column " + columnLabel(column, static_cast<std::size_t>(j)) + " carries a cost, an entry or bounds that are not usable numbers";
            return pf_Status::failure(makeCutError(pf_ErrorCodes::InvalidData, "No dual bound: " + note + "."));
        }
        system.recourseColumns.push_back(column);
    }
    (void)pf_ImplyRecourseBounds(system, rowSense, std::vector<double>(), std::vector<double>());

    DualRepair repair;
    if (!repairDuals(system, multipliers, repair))
    {
        note = repair.refusal;
        return pf_Status::failure(makeCutError(pf_ErrorCodes::InvalidData, "No dual bound: " + note + "."));
    }
    double term = 0.0;
    std::size_t failedColumn = 0U;
    if (!termUnderDuals(system, multipliers, term, failedColumn))
    {
        note = "the duals leave no finite term for column "
            + (failedColumn < system.recourseColumns.size()
                   ? columnLabel(system.recourseColumns[failedColumn], failedColumn) : std::string("?"));
        return pf_Status::failure(makeCutError(pf_ErrorCodes::InvalidData, "No dual bound: " + note + "."));
    }
    EnclosedSum total;
    for (std::size_t r = 0U; r < multipliers.size(); ++r) total.addProduct(multipliers[r], system.rowRhs[r]);
    total.add(term);
    if (!total.finite() || !std::isfinite(lowerOf(total)))
    {
        note = "an intermediate of the bound overflowed";
        return pf_Status::failure(makeCutError(pf_ErrorCodes::InvalidData, "No dual bound: " + note + "."));
    }
    bound = lowerOf(total);
    if (zeroed > 0U || repair.raises + repair.lowerings > 0)
    {
        std::ostringstream text;
        text << "duals_zeroed=" << zeroed << " duals_repaired=" << (repair.raises + repair.lowerings);
        note = text.str();
    }
    return pf_Status::success();
}

std::size_t pf_ImplyRecourseBounds(
    pf_LinkingSystem&          system,
    const std::vector<char>&   rowSense,
    const std::vector<double>& linkingLower,
    const std::vector<double>& linkingUpper)
{
    const double infinity = std::numeric_limits<double>::infinity();
    for (std::size_t j = 0U; j < system.recourseColumns.size(); ++j)
    {
        system.recourseColumns[j].impliedLower = -infinity;
        system.recourseColumns[j].impliedUpper = infinity;
    }
    const std::size_t rows = system.rowCount(), links = system.linkingCount(), recourse = system.recourseColumns.size();
    if (rows == 0U || recourse == 0U || rowSense.size() != rows || system.rows.size() != rows) return 0U;
    // the columns by column: the coupling columns (B's) first, then the recourse columns, an 'N' row in none of them
    std::vector<std::size_t> start;
    std::vector<int> length, index;
    std::vector<double> element, lower, upper;
    for (std::size_t k = 0U; k < links; ++k)
    {
        start.push_back(index.size());
        int entries = 0;
        for (std::size_t i = 0U; i < rows; ++i)
        {
            const double a = (k < system.rows[i].size()) ? system.rows[i][k] : 0.0;
            if (a == 0.0 || rowSense[i] == 'N') continue;
            index.push_back(static_cast<int>(i));
            element.push_back(a);
            ++entries;
        }
        length.push_back(entries);
        lower.push_back((k < linkingLower.size()) ? linkingLower[k] : -infinity);
        upper.push_back((k < linkingUpper.size()) ? linkingUpper[k] : infinity);
    }
    for (std::size_t j = 0U; j < recourse; ++j)
    {
        const pf_RecourseColumn& column = system.recourseColumns[j];
        start.push_back(index.size());
        int entries = 0;
        for (std::size_t e = 0U; e < column.rowIndex.size() && e < column.rowValue.size(); ++e)
        {
            const std::size_t i = column.rowIndex[e];
            if (i >= rows || column.rowValue[e] == 0.0 || rowSense[i] == 'N') continue;
            index.push_back(static_cast<int>(i));
            element.push_back(column.rowValue[e]);
            ++entries;
        }
        length.push_back(entries);
        lower.push_back(column.lower);
        upper.push_back(column.upper);
    }
    index.push_back(0);      // an address past the last entry, so an empty matrix still has one
    element.push_back(0.0);
    // the rows' sides in the >= form: an 'E' row holds both ways, an 'N' row neither
    std::vector<double> rowLower(rows), rowUpper(rows);
    for (std::size_t i = 0U; i < rows; ++i)
    {
        rowLower[i] = (rowSense[i] == 'N') ? -infinity : system.rowRhs[i];
        rowUpper[i] = (rowSense[i] == 'E') ? system.rowRhs[i] : infinity;
    }
    pf_ImplyColumnBounds(static_cast<int>(links + recourse), static_cast<int>(rows), start.data(), length.data(),
                         index.data(), element.data(), rowLower.data(), rowUpper.data(), lower.data(), upper.data(), 8);
    std::size_t given = 0U;
    for (std::size_t j = 0U; j < recourse; ++j)
    {
        pf_RecourseColumn& column = system.recourseColumns[j];
        if (std::isfinite(column.lower) || std::isfinite(column.upper)) continue;   // a column with a bound of its own keeps it
        if (!pf_implied_detail::pf_isOpen(lower[links + j])) column.impliedLower = lower[links + j];
        if (!pf_implied_detail::pf_isOpen(upper[links + j])) column.impliedUpper = upper[links + j];
        if (std::isfinite(column.impliedLower) || std::isfinite(column.impliedUpper)) ++given;
    }
    return given;
}

std::size_t pf_RecourseColumnWithNoBound(const pf_LinkingSystem& system)
{
    for (std::size_t j = 0U; j < system.recourseColumns.size(); ++j)
    {
        const pf_RecourseColumn& column = system.recourseColumns[j];
        if (!std::isfinite(cutLowerOf(column)) && !std::isfinite(cutUpperOf(column))) return j;
    }
    return system.recourseColumns.size();
}

pf_Status pf_BuildLinkingSystem(
    const OsiSolverInterface&         solver,
    const std::vector<std::string>&   linkingNames,
    const std::map<std::string, int>& nameToColumn,
    pf_LinkingSystem&                 output,
    std::vector<char>&                rowSense)
{
    output = pf_LinkingSystem();
    rowSense.clear();

    const int rows = solver.getNumRows();
    const char* const senses = solver.getRowSense();
    const double* const rhs = solver.getRightHandSide();
    if (rows > 0 && (senses == NULL || rhs == NULL))
    {
        return pf_Status::failure(makeCutError(
            pf_ErrorCodes::InvalidState,
            "The subproblem solver holds no row senses to build a linking system from."));
    }

    // Column indices for the linking names, resolved once.
    std::vector<int> linkingColumns;
    for (std::size_t j = 0U; j < linkingNames.size(); ++j)
    {
        const std::map<std::string, int>::const_iterator found =
            nameToColumn.find(linkingNames[j]);
        if (found == nameToColumn.end())
        {
            return pf_Status::failure(makeCutError(
                pf_ErrorCodes::LookupFailed,
                "The linking variable '" + linkingNames[j]
                    + "' is not a column of this subproblem's model."));
        }
        linkingColumns.push_back(found->second);
    }
    output.linkingNames = linkingNames;

    const CoinPackedMatrix* const byRow = solver.getMatrixByRow();
    if (byRow == NULL && rows > 0)
    {
        return pf_Status::failure(makeCutError(
            pf_ErrorCodes::InvalidState,
            "The subproblem solver exposes no row-wise matrix."));
    }

    for (int i = 0; i < rows; ++i)
    {
        const char sense = senses[i];
        if (sense != 'G' && sense != 'L' && sense != 'E' && sense != 'N')
        {
            return pf_Status::failure(makeCutError(
                pf_ErrorCodes::UnsupportedOperation,
                "A subproblem row carries a sense this binding does not handle."));
        }
        rowSense.push_back(sense);

        // 'N' is a free row; it constrains nothing and contributes nothing to
        // any cut. It is carried in rowSense so indices stay aligned, and
        // enters the system with a zero row and a zero rhs.
        //
        // A <= row is NEGATED here, once, so every sign downstream can assume
        // the >= convention rather than re-deciding it. An = row needs no
        // negation: its multiplier is free in sign, which is exactly what an
        // equality's dual is.
        const double scale = (sense == 'L') ? -1.0 : 1.0;

        std::vector<double> coefficients(linkingNames.size(), 0.0);
        if (sense != 'N')
        {
            const int start = byRow->getVectorStarts()[i];
            const int length = byRow->getVectorLengths()[i];
            const int* const indices = byRow->getIndices();
            const double* const elements = byRow->getElements();
            for (int k = start; k < start + length; ++k)
            {
                for (std::size_t j = 0U; j < linkingColumns.size(); ++j)
                {
                    if (indices[k] == linkingColumns[j])
                    {
                        coefficients[j] += scale * elements[k];
                        break;
                    }
                }
            }
        }
        output.rows.push_back(coefficients);
        output.rowRhs.push_back(sense == 'N' ? 0.0 : scale * rhs[i]);
    }

    // THE OBJECTIVE'S CONSTANT: every non-linking column
    // that appears in no row contributes its cost at the bound where that cost
    // is least -- which is where the LP puts it, whatever the allocation. That
    // is exactly the term no row dual can carry, and it is how Zimpl writes an
    // objective constant (`10 + ...` compiles to @@ObjOffset, pinned at 1, cost
    // 10, in no row). A column of that kind with an unbounded negative
    // direction makes the LP unbounded, so it contributes nothing here.
    const int columns = solver.getNumCols();
    const double* const objective = solver.getObjCoefficients();
    const double* const columnLower = solver.getColLower();
    const double* const columnUpper = solver.getColUpper();
    const CoinPackedMatrix* const byColumn = solver.getMatrixByCol();
    if (objective != NULL && columnLower != NULL && columnUpper != NULL && byColumn != NULL)
    {
        const double infinity = solver.getInfinity();

        // THE COLUMNS THE CUTS NEED: every linking column's own cost, and every other column that stands in a
        // row with its entries (in the rows' >= scaling), bounds and cost. See the struct's note.
        for (std::size_t k = 0U; k < linkingColumns.size(); ++k)
        {
            const int column = linkingColumns[k];
            output.linkingCosts.push_back((column >= 0 && column < columns) ? objective[column] : 0.0);
        }
        for (int j = 0; j < columns && j < byColumn->getMajorDim(); ++j)
        {
            const int length = byColumn->getVectorLengths()[j];
            if (length <= 0) continue;                      // in no row: the objective's constant, below
            bool linking = false;
            for (std::size_t k = 0U; k < linkingColumns.size(); ++k)
            {
                if (linkingColumns[k] == j) { linking = true; break; }
            }
            if (linking) continue;
            pf_RecourseColumn column;
            const int start = byColumn->getVectorStarts()[j];
            for (int k = start; k < start + length; ++k)
            {
                const int i = byColumn->getIndices()[k];
                if (i < 0 || i >= rows || rowSense[static_cast<std::size_t>(i)] == 'N') continue;
                column.rowIndex.push_back(static_cast<std::size_t>(i));
                column.rowValue.push_back(
                    ((rowSense[static_cast<std::size_t>(i)] == 'L') ? -1.0 : 1.0) * byColumn->getElements()[k]);
            }
            column.lower = (columnLower[j] <= -infinity) ? -std::numeric_limits<double>::infinity() : columnLower[j];
            column.upper = (columnUpper[j] >= infinity) ? std::numeric_limits<double>::infinity() : columnUpper[j];
            column.cost = objective[j];
            column.name = solver.getColName(j);
            output.recourseColumns.push_back(column);
        }

        // formed as every sum in this file is: enclosed, and exact where the exact sum says so
        EnclosedSum constant;
        ExactSum exactConstant;
        for (int j = 0; j < columns; ++j)
        {
            const double c = objective[j];
            if (c == 0.0) continue;
            if (j < byColumn->getMajorDim() && byColumn->getVectorLengths()[j] > 0) continue;
            bool linking = false;
            for (std::size_t k = 0U; k < linkingColumns.size(); ++k)
            {
                if (linkingColumns[k] == j) { linking = true; break; }
            }
            if (linking) continue;
            const double bound = (c > 0.0) ? columnLower[j] : columnUpper[j];
            if (bound <= -infinity || bound >= infinity) continue;
            constant.addProduct(c, bound);
            exactConstant.addProduct(c, bound);
        }
        output.objectiveConstant = constant.value();
        exactConstant.add(-output.objectiveConstant);
        output.objectiveConstantError = (exactConstant.known() && exactConstant.sign() == 0) ? 0.0 : constant.bound();
    }

    if (!output.wellFormed())
    {
        return pf_Status::failure(makeCutError(
            pf_ErrorCodes::InvalidData,
            "The linking system built from this subproblem is malformed."));
    }
    return pf_Status::success();
}
