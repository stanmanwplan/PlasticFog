//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_FarkasCertificate_Tests.cpp -- A BENDERS CUT RESTS ON WHAT ITS ARITHMETIC PROVES, held on the product's own
// builders (pf_BendersCuts.h) with a fresh Clp instance solving the Farkas program.
//
// Every weight and reduced cost has its sign from the exact sum of its floating-point products (an exact cancellation
// is zero); every weight, reduced cost, right-hand side, coefficient, support sum and activity is also a compensated
// sum with a rigorous error bound, gamma(2k) times its k terms' magnitudes (u = 2^-53). A sign on an unbounded column
// counts only where it is proven; a finite bound's support is an upper bound for every weight it admits; a
// feasibility cut installs only when its violation exceeds the threshold plus its own error. A delivered ray that
// certifies in neither orientation is replaced by the multipliers of the child's Farkas program where they certify,
// and otherwise travels with certificate=false; duals whose reduced costs are not proven are repaired by raising a
// row's multiplier, or the optimality cut is refused. One case per process:
//
//   constructed           the nested mid's system: Clp's ray carries -1 on g2 - x3 = 0 and fails the box test; the
//                         program's certificate is row 7 alone, 3 g1 >= 1
//   received              a ray that certifies is used as delivered: nothing is constructed
//   residue_sign          0.1 x + y >= 1, 0.2 x >= 0, -0.3 x >= 0 under the ray (1, 1, 1): x's weight is exactly
//                         2^-55, a residue the exact sum proves positive -- the delivered ray certifies nothing,
//                         the constructed certificate y >= 1 does
//   material              a weight proven off its side refuses the delivered ray; the system is certified by
//                         construction; the delivered ray's cut would cut off allocations the child serves
//   not_positive          a feasible system: the program's optimum is 0, certificate=false with both failures named
//   tiny_unbounded        x - z >= 0, -x + z >= 0, 2^-60 x + y >= 1: x's weight 2^-60 is a real coefficient, the
//                         system is feasible at y = 0, and nothing certifies y >= 1
//   enclosed_support      2^-40 x + y >= 1, x in [0, 2^40]: the support is at least 1, the cut at most y >= 0
//   dual_repair           a reduced cost proven below zero on an unbounded column is repaired by raising its
//                         singleton cap row; the cut stays below the recourse it bounds
//   dual_lowered          one proven below zero where no row can be raised: the row's positive multiplier is lowered
//   dual_refused          a reduced cost proven below zero where no multiplier can be moved: refused, named
//   formation_error       three '=' rows at 1e16 scale, feasible at x = 3: 0 >= 4 does not certify
//   program_free_support  x >= 1 under -x >= 0: the multiplier 1, the support -1, the cut 0 >= 1
//   program_free_column   a free column's weight is zero: x + y >= 1 with x free certifies nothing
//   program_original_b    x in [0, 3], x + y >= 5: the cut is y >= 2 at y-hat 0 and at y-hat -1
//   program_margin        1e12 y1 >= 1e12 + 1, y2 >= 1 at (1, 0): the program takes y2 >= 1, which installs
//   program_equality      x + y >= 3, x + 2 y = 2, x >= 0: the certificate (1, -1) and the cut -y >= 1, to the margin
//   construction_limit    the nested mid's system under an engine limit of 1e-9 s: the Farkas program's solve is ended
//                         by the limit and nothing is constructed, the limit named; with no limit it certifies
//   margin_free           y + x1 - x2 >= 1, -x1 + x2 >= 0, x1 and x2 unbounded above: the certificate (1, 1) exists only
//                         by exact cancellation; the ray one rounding off certifies nothing, the margin admits only
//                         zero, and the program with no margin constructs (1, 1), verified exactly: y >= 1
//   senses                a certificate is judged only against a complete, known sense vector
//   n_multiplier          an 'N' row's multiplier is zero before the ray is normalized
//   allocation_complete   a cut's test needs a finite value for every name the cut uses
//   overflow              an overflowed support refuses the ray, named
//   underflow             a multiplier lost to underflow in normalization refuses the delivered ray

#include "pf_BendersCuts.h"
#include "pf_ResourceEnvelope_Types.h"

#include <coin/OsiClpSolverInterface.hpp>

#include <cmath>
#include <iomanip>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

namespace
{

int g_Checks = 0;
int g_Failures = 0;

void check(bool condition, const std::string& what)
{
    g_Checks++;
    if (!condition)
    {
        g_Failures++;
        std::cout << "FAIL  " << what << "\n";
    }
    else
    {
        std::cout << "ok    " << what << "\n";
    }
}

const double kInfinity = std::numeric_limits<double>::infinity();

pf_AllocationPayload allocationOf(const std::string& name, double value)
{
    pf_AllocationPayload allocation;
    pf_AllocationValue entry;
    entry.name = name;
    entry.value = value;
    allocation.values.push_back(entry);
    return allocation;
}

pf_RecourseColumn recourseColumn(const std::vector<std::size_t>& rows, const std::vector<double>& entries,
                                 double lower, double upper, double cost, const std::string& name)
{
    pf_RecourseColumn column;
    column.rowIndex = rows;
    column.rowValue = entries;
    column.lower = lower;
    column.upper = upper;
    column.cost = cost;
    column.name = name;
    return column;
}

// A system over the one linking name y: rows (B_i, b_i) and recourse columns.
pf_LinkingSystem systemOver(const std::vector<double>& B, const std::vector<double>& b)
{
    pf_LinkingSystem system;
    system.linkingNames.push_back("y");
    for (std::size_t i = 0U; i < b.size(); ++i)
    {
        system.rowRhs.push_back(b[i]);
        system.rows.push_back(std::vector<double>(1, B[i]));
    }
    return system;
}

bool coefficientOf(const pf_Cut& cut, const std::string& name, double& value)
{
    for (std::size_t k = 0U; k < cut.coeffs.size(); ++k)
    {
        if (cut.coeffs[k].name == name)
        {
            value = cut.coeffs[k].value;
            return true;
        }
    }
    return false;
}

bool begins(const std::string& text, const std::string& prefix)
{
    return text.compare(0, prefix.size(), prefix) == 0;
}

bool contains(const std::string& text, const std::string& part)
{
    return text.find(part) != std::string::npos;
}

bool hasDiagnosticStarting(const pf_CutPayload& payload, const std::string& prefix)
{
    for (std::size_t k = 0U; k < payload.diagnostics.size(); ++k)
    {
        if (begins(payload.diagnostics[k], prefix)) return true;
    }
    return false;
}

void printDiagnostics(const pf_CutPayload& payload)
{
    for (std::size_t k = 0U; k < payload.diagnostics.size(); ++k)
    {
        std::cout << "      diagnostic: " << payload.diagnostics[k] << "\n";
    }
}

void printOrientation(const pf_RayOrientation& orientation)
{
    std::cout << "      certifies=" << orientation.certifies << " negated=" << orientation.negated
              << " constructed=" << orientation.constructed << " record:" << pf_RayOrientationRecordTail(orientation)
              << "\n      refusal: " << orientation.refusal
              << "\n      as delivered: " << orientation.deliveredFailure
              << "\n      negated: " << orientation.negatedFailure
              << "\n      not certified: " << orientation.notCertified
              << "\n      construction: " << orientation.constructionFailure << "\n";
}

void printMultipliers(double optimum, const std::vector<double>& multipliers)
{
    std::cout << std::setprecision(17) << "      optimum " << optimum << ", multipliers";
    for (std::size_t i = 0U; i < multipliers.size(); ++i) std::cout << " " << multipliers[i];
    std::cout << std::setprecision(6) << "\n";
}

pf_CutPayload stamped(const pf_Cut& cut, const pf_RayOrientation& orientation)
{
    pf_CutPayload payload;
    payload.kind = pf_CutKind::Feasibility;
    payload.cut = cut;
    pf_StampCertificate(payload, orientation);
    printDiagnostics(payload);
    return payload;
}

// The certified cut of a delivered ray, its orientation printed.
bool certifiedCut(const pf_LinkingSystem& system, const std::vector<double>& delivered, const std::vector<char>& sense,
                  const pf_AllocationPayload& allocation, pf_Cut& cut, pf_RayOrientation& orientation)
{
    OsiClpSolverInterface engineKind;
    const bool made = static_cast<bool>(
        pf_MakeCertifiedFeasibilityCut(engineKind, system, delivered, sense, allocation, cut, orientation));
    printOrientation(orientation);
    std::cout << std::setprecision(17) << "      cut rhs " << cut.rhs << ", violation " << orientation.test.violation
              << ", threshold " << orientation.test.threshold << ", error " << orientation.test.error
              << std::setprecision(6) << "\n";
    return made;
}

//----------------------------------------------------------------------
// The nested mid's own master at the root's first allocation g1 = 0, in the >= form pf_BuildLinkingSystem gives it:
// rows mid_pick, x1_cap, x2_cap, x3_cap (<= 1, negated), link_g1 (x2 + x3 - g1 = 0), link_g2 (g2 - x3 = 0),
// theta_floor (theta >= 0) and leaf A's installed cut (3 g1 >= 1); recourse columns x1, x2, x3, g2, theta, each in
// [0, inf) -- their caps are rows.
//----------------------------------------------------------------------
pf_LinkingSystem midSystem()
{
    pf_LinkingSystem system;
    system.linkingNames.push_back("g1");
    system.linkingCosts.push_back(0.0);
    const double b[8] = { -1.0, -1.0, -1.0, -1.0, 0.0, 0.0, 0.0, 1.0 };
    const double B[8] = { 0.0, 0.0, 0.0, 0.0, -1.0, 0.0, 0.0, 3.0 };
    for (int i = 0; i < 8; ++i)
    {
        system.rowRhs.push_back(b[i]);
        system.rows.push_back(std::vector<double>(1, B[i]));
    }
    system.recourseColumns.push_back(recourseColumn({ 0U, 1U }, { -1.0, -1.0 }, 0.0, kInfinity, 0.0, "x1"));
    system.recourseColumns.push_back(recourseColumn({ 0U, 2U, 4U }, { -1.0, -1.0, 1.0 }, 0.0, kInfinity, 8.0, "x2"));
    system.recourseColumns.push_back(
        recourseColumn({ 0U, 3U, 4U, 5U }, { -1.0, -1.0, 1.0, -1.0 }, 0.0, kInfinity, 1.0, "x3"));
    system.recourseColumns.push_back(recourseColumn({ 5U }, { 1.0 }, 0.0, kInfinity, 0.0, "g2"));
    system.recourseColumns.push_back(recourseColumn({ 6U }, { 1.0 }, 0.0, kInfinity, 1.0, "theta"));
    return system;
}

const std::vector<char> kMidSense = { 'L', 'L', 'L', 'L', 'E', 'E', 'G', 'G' };

//----------------------------------------------------------------------
// constructed: Clp's ray for that mid, as pf_FarkasRayFromSolver hands it over, is -1 on link_g2 and +1 on row 7.
// Its weights are x3 +1 and g2 -1, each exact (one term), so each is PROVEN off the side its infinite ceiling needs:
// x3's in this orientation, g2's in the other. The Farkas program at g1 = 0 maximizes -m0 - m1 - m2 - m3 + m7 less
// the supports and 1e-9 S: row 7 alone has no recourse term, so its weights are exactly zero and every margin row
// reads 0 <= 0; m7 = 1, the separation is 1 and S = 1, so the optimum is 1 - 1e-9. Its cut is 3 g1 >= 1 with support
// 0, violated by 1 at g1 = 0 -- the delivered ray's cut, certified.
//----------------------------------------------------------------------
void caseConstructed()
{
    const pf_LinkingSystem system = midSystem();
    const pf_AllocationPayload atZero = allocationOf("g1", 0.0);
    const std::vector<double> delivered = { 0.0, 0.0, 0.0, 0.0, 0.0, -1.0, 0.0, 1.0 };

    pf_Cut deliveredCut;
    pf_RayOrientation deliveredOrientation;
    check(static_cast<bool>(pf_MakeOrientedFeasibilityCut(
              system, delivered, kMidSense, atZero, deliveredCut, deliveredOrientation)),
          "the delivered ray's cut is built");
    printOrientation(deliveredOrientation);
    check(!deliveredOrientation.certifies && deliveredOrientation.inconsistentRows == 0,
          "the delivered ray fails the box test in both orientations, with consistent row signs");
    check(begins(deliveredOrientation.deliveredFailure, "infinite_support (column 'x3'")
              && contains(deliveredOrientation.deliveredFailure, "is proven off <= 0")
              && begins(deliveredOrientation.negatedFailure, "infinite_support (column 'g2'"),
          "each orientation fails on a weight proven off its side: x3 as delivered, g2 negated");

    OsiClpSolverInterface engineKind;
    std::vector<double> multipliers;
    double optimum = -1.0;
    const bool solved = static_cast<bool>(
        pf_ConstructFarkasCertificate(engineKind, system, kMidSense, atZero, multipliers, optimum));
    check(solved, "the Farkas program is solved on a fresh instance of the engine");
    const std::vector<double> rowSeven = { 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0 };
    bool alone = multipliers.size() == rowSeven.size();
    for (std::size_t i = 0U; alone && i < rowSeven.size(); ++i) alone = std::fabs(multipliers[i] - rowSeven[i]) <= 1.0e-12;
    printMultipliers(optimum, multipliers);
    check(alone, "the constructed certificate is row 7 alone");
    check(std::fabs(optimum - (1.0 - 1.0e-9)) <= 1.0e-12, "the program's optimum is 1 - 1e-9: the separation 1 less 1e-9 S");

    pf_Cut cut;
    pf_RayOrientation orientation;
    check(certifiedCut(system, delivered, kMidSense, atZero, cut, orientation), "the certified cut is made");
    double coefficient = 0.0;
    check(orientation.certifies && orientation.constructed, "the certificate is the constructed one, verified");
    check(coefficientOf(cut, "g1", coefficient) && coefficient == 3.0 && cut.rhs == 1.0 && cut.coeffs.size() == 1U,
          "its cut is 3 g1 >= 1: support 0");
    check(orientation.test.violation == 1.0, "violated by 1 at g1 = 0");
    check(begins(orientation.notCertified, "as delivered infinite_support (column 'x3'")
              && contains(orientation.notCertified, "; negated infinite_support (column 'g2'"),
          "the record says why the delivered ray failed, in each orientation");
    check(pf_RayOrientationRecordTail(orientation) == " clamped=0 constructed=1", "the record ends constructed=1");

    const pf_CutPayload payload = stamped(cut, orientation);
    check(payload.certificate, "the payload is a certificate");
    check(hasDiagnosticStarting(payload, "certificate_constructed: the delivered ray certified nothing (as delivered"),
          "and says it was constructed");
}

//----------------------------------------------------------------------
// received: row 7 alone, delivered, certifies as it comes -- the program is never solved, the cut and the payload
// are exactly the delivered ray's.
//----------------------------------------------------------------------
void caseReceived()
{
    const pf_LinkingSystem system = midSystem();
    const pf_AllocationPayload atZero = allocationOf("g1", 0.0);
    const std::vector<double> delivered = { 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0 };

    pf_Cut cut;
    pf_RayOrientation orientation;
    check(certifiedCut(system, delivered, kMidSense, atZero, cut, orientation), "the cut is made");
    double coefficient = 0.0;
    check(orientation.certifies && !orientation.constructed && !orientation.negated, "the delivered ray certifies");
    check(orientation.notCertified.empty() && orientation.constructionFailure.empty(), "nothing is constructed");
    check(coefficientOf(cut, "g1", coefficient) && coefficient == 3.0 && cut.rhs == 1.0, "its cut is 3 g1 >= 1");
    check(pf_RayOrientationRecordTail(orientation) == " clamped=0", "the record is clamped=0 alone");
    const pf_CutPayload payload = stamped(cut, orientation);
    check(payload.certificate && payload.diagnostics.empty(), "the payload is a certificate with no diagnostic");
}

//----------------------------------------------------------------------
// residue_sign: rows 0.1 x + y >= 1, 0.2 x >= 0, -0.3 x >= 0, x in [0, inf), at y = 0. The doubles 0.1, 0.2 and 0.3
// sum, exactly, to 2^-55 under the ray (1, 1, 1): the exact sum proves x's weight positive, a genuine residue of the
// doubles, off the side its infinite ceiling needs; negated, the weight is proven negative and the cut -y >= -1 is
// not violated. No band makes 2^-55 zero. The child is served only at y >= 1 (x = 0 is forced), and the program finds
// it: m0 = 1, m1 = 0 and m2 just above 1/3, so that x's weight 0.1 - 0.3 m2 is negative; the cut is y >= 1, support 0.
//----------------------------------------------------------------------
void caseResidueSign()
{
    pf_LinkingSystem system = systemOver({ 1.0, 0.0, 0.0 }, { 1.0, 0.0, 0.0 });
    system.recourseColumns.push_back(recourseColumn({ 0U, 1U, 2U }, { 0.1, 0.2, -0.3 }, 0.0, kInfinity, 0.0, "x"));
    const std::vector<char> sense = { 'G', 'G', 'G' };
    const pf_AllocationPayload atZero = allocationOf("y", 0.0);
    std::cout << std::setprecision(17) << "      0.1 + 0.2 - 0.3 in doubles, naively: " << ((0.1 + 0.2) - 0.3)
              << std::setprecision(6) << "\n";

    pf_Cut deliveredCut;
    pf_RayOrientation delivered;
    check(static_cast<bool>(pf_MakeOrientedFeasibilityCut(
              system, std::vector<double>{ 1.0, 1.0, 1.0 }, sense, atZero, deliveredCut, delivered)),
          "the delivered ray's cut is built");
    printOrientation(delivered);
    check(!delivered.certifies, "the delivered ray does not certify: x's weight is proven off its side");
    check(begins(delivered.deliveredFailure,
                 "infinite_support (column 'x': its weight 2.7755575615628914e-17 (exactly positive) is proven off <= 0")
              && begins(delivered.negatedFailure, "insufficient_separation (violation -1 "),
          "its weight is exactly 2^-55, a residue proven positive; negated, the cut -y >= -1 is not violated");

    pf_Cut cut;
    pf_RayOrientation orientation;
    check(certifiedCut(system, std::vector<double>{ 1.0, 1.0, 1.0 }, sense, atZero, cut, orientation),
          "the certified cut is made");
    double coefficient = 0.0;
    check(orientation.certifies && orientation.constructed, "the system is certified by construction");
    check(coefficientOf(cut, "y", coefficient) && coefficient == 1.0 && cut.rhs == 1.0, "its cut is y >= 1");
    const pf_CutPayload payload = stamped(cut, orientation);
    check(payload.certificate && payload.diagnostics.size() == 1U
              && begins(payload.diagnostics[0], "certificate_constructed: the delivered ray certified nothing (as delivered infinite_support"),
          "the payload says why the delivered ray failed");
}

//----------------------------------------------------------------------
// material: rows -y + x >= 2 and -x >= -1, x in [0, inf): the child serves y exactly when 2 + y <= 1, i.e. y <= -1.
// The delivered ray (1, 0.5) gives x the exact weight 0.5, proven off the side its infinite ceiling needs; its
// reverse is bounded and violated by -1.5. Its cut over the rows alone would be -y >= 1.5, cutting off the
// serveable -1.5 < y <= -1. The program at y = 0 maximizes 2 m0 - m1 - 1e-9 S with m0 - m1 <= -1e-9 (m0 + m1):
// m1 = 1, m0 = (1 - 1e-9) / (1 + 1e-9), the separation 1 - 4e-9 to first order. Set to their bounds the multipliers
// would read (1, 1) and x's weight 0 +- 4.4e-16 proves nothing, so the engine's own values are verified: after
// normalization the cut is about -(1 - 2e-9) y >= 1 - 4e-9, which holds at every serveable y and cuts off y = 0.
//----------------------------------------------------------------------
void caseMaterial()
{
    pf_LinkingSystem system = systemOver({ -1.0, 0.0 }, { 2.0, -1.0 });
    system.recourseColumns.push_back(recourseColumn({ 0U, 1U }, { 1.0, -1.0 }, 0.0, kInfinity, 0.0, "x"));
    const std::vector<char> sense = { 'G', 'G' };
    const pf_AllocationPayload atZero = allocationOf("y", 0.0);
    const std::vector<double> delivered = { 1.0, 0.5 };

    pf_Cut deliveredCut;
    pf_RayOrientation deliveredOrientation;
    check(static_cast<bool>(pf_MakeOrientedFeasibilityCut(
              system, delivered, sense, atZero, deliveredCut, deliveredOrientation)),
          "the delivered ray's cut is built");
    printOrientation(deliveredOrientation);
    check(!deliveredOrientation.certifies && deliveredOrientation.inconsistentRows == 0,
          "the material weight on an infinite ceiling refuses the delivered ray");
    check(begins(deliveredOrientation.deliveredFailure, "infinite_support (column 'x': its weight 0.5 (exactly positive) is proven off <= 0")
              && begins(deliveredOrientation.negatedFailure, "insufficient_separation (violation -1.5 "),
          "a wrong sign as delivered, an insufficient separation negated -- told apart");

    OsiClpSolverInterface engineKind;
    std::vector<double> multipliers;
    double optimum = -1.0;
    check(static_cast<bool>(pf_ConstructFarkasCertificate(engineKind, system, sense, atZero, multipliers, optimum)),
          "the Farkas program is solved");
    printMultipliers(optimum, multipliers);
    check(multipliers.size() == 2U && std::fabs(multipliers[0] - 1.0) <= 1.0e-8 && std::fabs(multipliers[1] - 1.0) <= 1.0e-8
              && std::fabs(optimum - 1.0) <= 1.0e-8 && optimum < 1.0,
          "the program's optimum is just below 1 at multipliers near (1, 1)");
    pf_Cut cut;
    pf_RayOrientation orientation;
    check(certifiedCut(system, delivered, sense, atZero, cut, orientation), "the certified cut is made");
    const pf_CutPayload payload = stamped(cut, orientation);
    double coefficient = 0.0;
    check(orientation.constructed && payload.certificate, "the infeasible system is certified by construction");
    check(coefficientOf(cut, "y", coefficient) && std::fabs(coefficient + 1.0) <= 1.0e-8 && coefficient > -1.0
              && std::fabs(cut.rhs - 1.0) <= 1.0e-8 && cut.rhs < 1.0,
          "its cut is -y >= 1 to the margin, on the side that admits more");
    check(std::fabs(orientation.test.violation - 1.0) <= 1.0e-8, "violated by 1 at y = 0, to the margin");
    const double serveable[5] = { -3.0, -2.0, -1.5, -1.2, -1.0 };
    bool keepsEvery = true;
    for (int k = 0; k < 5; ++k)
    {
        const double slack = pf_CutSlackAt(cut, allocationOf("y", serveable[k]));
        std::cout << "      at y = " << serveable[k] << " (serveable) the installed cut's slack is " << slack << "\n";
        keepsEvery = keepsEvery && slack >= 0.0;
    }
    check(keepsEvery, "the installed cut keeps every serveable allocation");
    check(pf_CutSlackAt(cut, allocationOf("y", -0.99)) < 0.0, "and cuts off the unserveable y = -0.99");
}

//----------------------------------------------------------------------
// not_positive: the row x - y >= 0 with x in [0, inf) is served at y = 0 (x = 0). The delivered ray (1) gives x the
// weight 1, proven off its side; its reverse is bounded and violated by 0. The program's margin row reads
// m0 <= -1e-9 m0: only m0 = 0, optimum 0, which is not positive. certificate=false, every failure named.
//----------------------------------------------------------------------
void caseNotPositive()
{
    pf_LinkingSystem system = systemOver({ -1.0 }, { 0.0 });
    system.recourseColumns.push_back(recourseColumn({ 0U }, { 1.0 }, 0.0, kInfinity, 0.0, "x"));
    const std::vector<char> sense = { 'G' };
    const pf_AllocationPayload atZero = allocationOf("y", 0.0);

    pf_Cut cut;
    pf_RayOrientation orientation;
    check(certifiedCut(system, std::vector<double>{ 1.0 }, sense, atZero, cut, orientation), "the cut is made");
    check(!orientation.certifies && !orientation.constructed, "nothing certifies");
    check(orientation.constructionFailure
              == "the Farkas program's optimum 0 is not positive: no multipliers separate the allocation beyond the "
                 "install threshold",
          "the program's optimum is 0");
    check(pf_RayOrientationRecordTail(orientation)
              == " clamped=0 not_certified=infinite_support,insufficient_separation constructed=0",
          "the record names each orientation's failure and ends constructed=0");
    const pf_CutPayload payload = stamped(cut, orientation);
    check(!payload.certificate, "certificate=false");
    check(payload.diagnostics.size() == 1U
              && begins(payload.diagnostics[0],
                        "certificate=false reason=no_certificate: neither orientation certifies the allocation -- as "
                        "delivered infinite_support (column 'x': its weight 1 (exactly positive) is proven off <= 0")
              && contains(payload.diagnostics[0], "; negated insufficient_separation (violation 0 against the threshold 0")
              && contains(payload.diagnostics[0],
                          "; and no certificate was constructed: the Farkas program's optimum 0 is not positive"),
          "one diagnostic names every failure");
}

//----------------------------------------------------------------------
// tiny_unbounded: x, z >= 0 without ceilings; rows x - z >= 0, -x + z >= 0 and 2^-60 x + y >= 1. Under the ray
// (1, 1, 1) x's weight is 1 - 1 + 2^-60 = 2^-60 exactly -- a genuine coefficient, not roundoff: the system is
// served at y = 0 by x = z = 2^60. The exact sum proves it positive, off its side, so the delivered orientation
// certifies nothing, and negated the cut -y >= -1 is not violated; the program's margins read r0 - r1 + 2^-60 r2 <= -1e-9 (...) and -r0 + r1 <= -1e-9 (...),
// whose sum leaves only r = 0: optimum 0 -- or, where the engine's own feasibility tolerance (1e-7) admits the
// 2^-60 excess, a candidate the verification refuses, x's weight proven off its side. certificate=false either way:
// y >= 1 is never certified.
//----------------------------------------------------------------------
void caseTinyUnbounded()
{
    const double tiny = std::ldexp(1.0, -60);
    pf_LinkingSystem system = systemOver({ 0.0, 0.0, 1.0 }, { 0.0, 0.0, 1.0 });
    system.recourseColumns.push_back(recourseColumn({ 0U, 1U, 2U }, { 1.0, -1.0, tiny }, 0.0, kInfinity, 0.0, "x"));
    system.recourseColumns.push_back(recourseColumn({ 0U, 1U }, { -1.0, 1.0 }, 0.0, kInfinity, 0.0, "z"));
    const std::vector<char> sense = { 'G', 'G', 'G' };
    const pf_AllocationPayload atZero = allocationOf("y", 0.0);

    pf_Cut cut;
    pf_RayOrientation orientation;
    check(certifiedCut(system, std::vector<double>{ 1.0, 1.0, 1.0 }, sense, atZero, cut, orientation),
          "the cut is made");
    check(!orientation.certifies && !orientation.constructed, "nothing certifies y >= 1");
    check(begins(orientation.deliveredFailure,
                 "infinite_support (column 'x': its weight 8.6736173798840355e-19 (exactly positive) is proven off <= 0"),
          "x's weight is exactly 2^-60: a genuine coefficient, proven positive, never zero");
    check(begins(orientation.constructionFailure, "the Farkas program's optimum 0 is not positive")
              || begins(orientation.constructionFailure, "the Farkas program's multipliers did not certify on verification"),
          "no multipliers the verification accepts separate y = 0, which the child serves");
    const pf_CutPayload payload = stamped(cut, orientation);
    check(!payload.certificate, "certificate=false");
}

//----------------------------------------------------------------------
// enclosed_support: 0 <= x <= 2^40 and 2^-40 x + y >= 1, the ray 1, at y = 0. The weight 2^-40 meets the bound 2^40:
// the support is 1 exactly, and the support's upper bound is 1 + gamma(2)-sized -- never less. The cut is at most
// y >= 0, so y = 0 (served by x = 2^40) is not cut off: an insufficient separation as delivered, and negated, and the
// program's optimum is 0 (s = m0 exactly). certificate=false.
//----------------------------------------------------------------------
void caseEnclosedSupport()
{
    const double small = std::ldexp(1.0, -40);
    pf_LinkingSystem system = systemOver({ 1.0 }, { 1.0 });
    system.recourseColumns.push_back(recourseColumn({ 0U }, { small }, 0.0, std::ldexp(1.0, 40), 0.0, "x"));
    const std::vector<char> sense = { 'G' };
    const pf_AllocationPayload atZero = allocationOf("y", 0.0);

    pf_Cut plain;
    check(static_cast<bool>(pf_MakeFeasibilityCut(system, std::vector<double>{ 1.0 }, plain)), "the plain cut is built");
    std::cout << std::setprecision(17) << "      the plain cut's rhs " << plain.rhs << std::setprecision(6) << "\n";
    check(plain.rhs <= 0.0 && plain.rhs > -1.0e-15, "its rhs is 1 less an upper bound on the support 1: at most 0");

    pf_Cut cut;
    pf_RayOrientation orientation;
    check(certifiedCut(system, std::vector<double>{ 1.0 }, sense, atZero, cut, orientation), "the cut is made");
    check(!orientation.certifies, "y = 0 is not cut off");
    check(begins(orientation.deliveredFailure, "insufficient_separation"), "as delivered: an insufficient separation");
    check(begins(orientation.constructionFailure, "the Farkas program's optimum 0 is not positive"),
          "and the program finds nothing");
    const pf_CutPayload payload = stamped(cut, orientation);
    check(!payload.certificate, "certificate=false");
}

//----------------------------------------------------------------------
// dual_repair: x in [0, inf) costs 1; rows x + y >= 1 and the singleton cap -x >= -5. Duals (1 + 2^-45, 0) leave the
// reduced cost 1 - (1 + 2^-45) = -2^-45, proven below zero (the enclosure is about 8.9e-16): these duals bound nothing
// as given -- the recourse at y = 0 is 1, and theta >= (1 + 2^-45) would exceed it. The cap row's multiplier, raised
// by about twice the shortfall, proves the reduced cost >= 0; the cut's rhs drops by 5 times the raise, so the cut
// at y = 0 is below 1 and the identity still holds there. Exact duals (1, 0) need no repair: their reduced cost
// 1 - 1 is exactly zero, and the cut is the rows' theta + y >= 1, bit for bit.
//----------------------------------------------------------------------
void caseDualRepair()
{
    pf_LinkingSystem system = systemOver({ 1.0, 0.0 }, { 1.0, -5.0 });
    system.recourseColumns.push_back(recourseColumn({ 0U, 1U }, { 1.0, -1.0 }, 0.0, kInfinity, 1.0, "x"));
    const double above = 1.0 + std::ldexp(1.0, -45);

    pf_CutPayload payload;
    check(static_cast<bool>(pf_MakeOptimalityCut(system, std::vector<double>{ above, 0.0 }, 1.0, payload)),
          "the duals, repaired, make their optimality cut");
    printDiagnostics(payload);
    std::cout << std::setprecision(17) << "      rhs " << payload.cut.rhs << std::setprecision(6) << "\n";
    double coefficient = 0.0;
    check(coefficientOf(payload.cut, "y", coefficient) && coefficient == above, "the coefficient on y is the dual's");
    check(payload.cut.rhs < 1.0 && payload.cut.rhs > 1.0 - 1.0e-12,
          "at y = 0 the cut is below the recourse 1, by a few times the shortfall");
    check(payload.diagnostics.size() == 1U && begins(payload.diagnostics[0], "duals_repaired=1 raised=1 lowered=0 rows=1 largest="),
          "one raise, of the cap row");
    check(pf_CheckOptimalityCutIdentity(payload, system, std::vector<double>{ 0.0 }, 1.0e-6),
          "the repaired cut passes the identity at y = 0");

    pf_CutPayload exact;
    check(static_cast<bool>(pf_MakeOptimalityCut(system, std::vector<double>{ 1.0, 0.0 }, 1.0, exact)),
          "exact duals make their cut");
    printDiagnostics(exact);
    check(exact.diagnostics.empty() && exact.cut.rhs == 1.0,
          "a reduced cost of exactly 0 is proven zero by the exact sum: no repair, the cut theta + y >= 1 bit for bit");
}

//----------------------------------------------------------------------
// dual_lowered: x in [0, inf) costs 1 and stands in the one row x + y >= 1, whose entry +1 moves the reduced cost
// DOWN as the row's multiplier rises: no row can be raised for it. The dual 1 + 2^-45 leaves -2^-45, proven below
// zero; the recourse at y = 0 is 1, which theta >= 1 + 2^-45 would exceed. The positive multiplier is lowered toward
// zero by about twice the shortfall: the reduced cost is then proven >= 0, the cut theta + u y >= u has u just below
// 1, and at y = 0 it is below the recourse. The exact dual 1 needs nothing: its reduced cost 1 - 1 is exactly zero.
//----------------------------------------------------------------------
void caseDualLowered()
{
    pf_LinkingSystem system = systemOver({ 1.0 }, { 1.0 });
    system.recourseColumns.push_back(recourseColumn({ 0U }, { 1.0 }, 0.0, kInfinity, 1.0, "x"));
    const double above = 1.0 + std::ldexp(1.0, -45);
    pf_CutPayload payload;
    check(static_cast<bool>(pf_MakeOptimalityCut(system, std::vector<double>{ above }, 1.0, payload)),
          "the duals, repaired, make their optimality cut");
    printDiagnostics(payload);
    double coefficient = 0.0;
    std::cout << std::setprecision(17) << "      rhs " << payload.cut.rhs << std::setprecision(6) << "\n";
    check(coefficientOf(payload.cut, "y", coefficient) && coefficient < 1.0 && coefficient > 1.0 - 1.0e-12
              && payload.cut.rhs == coefficient,
          "the multiplier is lowered just below 1: the cut is theta + u y >= u");
    check(payload.cut.rhs < 1.0, "at y = 0 the cut is below the recourse 1");
    check(payload.diagnostics.size() == 1U && begins(payload.diagnostics[0], "duals_repaired=1 raised=0 lowered=1 rows=0 largest="),
          "one lowering, of the row");
    check(pf_CheckOptimalityCutIdentity(payload, system, std::vector<double>{ 0.0 }, 1.0e-6),
          "the repaired cut passes the identity at y = 0");
    pf_CutPayload exact;
    check(static_cast<bool>(pf_MakeOptimalityCut(system, std::vector<double>{ 1.0 }, 1.0, exact))
              && exact.diagnostics.empty() && exact.cut.rhs == 1.0,
          "the exact dual 1 is proven by the exact sum: no lowering, the cut theta + y >= 1");
}

//----------------------------------------------------------------------
// dual_refused: x in [0, inf) costs -2^-60; the one row x + y >= 1 has the dual 0. The reduced cost -2^-60 is proven
// below zero and no row's multiplier, raised, moves it up (the row's entry is positive): the recourse is unbounded
// below and no cut bounds it. Refused, the column named.
//----------------------------------------------------------------------
void caseDualRefused()
{
    pf_LinkingSystem system = systemOver({ 1.0 }, { 1.0 });
    system.recourseColumns.push_back(recourseColumn({ 0U }, { 1.0 }, 0.0, kInfinity, -std::ldexp(1.0, -60), "x"));
    pf_CutPayload payload;
    const pf_Status made = pf_MakeOptimalityCut(system, std::vector<double>{ 0.0 }, 0.0, payload);
    const std::string message = made.error() ? made.error()->message : std::string();
    std::cout << "      " << message << "\n";
    check(!made, "the optimality cut is refused");
    check(begins(message, "The optimality cut is refused: the reduced cost -8.6736173798840355e-19 (exactly negative) of "
                          "recourse column 'x' is proven off >= 0 where its bound is infinite"),
          "the refusal names the column and its reduced cost");
}

//----------------------------------------------------------------------
// formation_error: three '=' rows 1e16 x = 3e16, x = 3, -1e16 x = -3e16 with x in [0, 3] and y a linking column in no
// row; the system is served at x = 3. Under the ray (1, 1, 1), summed left to right, the weight is
// (1e16 + 1) - 1e16 = 0 and the rhs (3e16 + 3) - 3e16 = 4 in doubles: the row 0 >= 4. Compensated, the weight is 1
// and the rhs 3, each with a bound near 13 -- the support's upper bound is 3 + 3 * 13, the cut's rhs negative, and
// nothing certifies. The install test given the row 0 >= 4 with its rhs's formation error (13.3) refuses it, and
// installs it only when told nothing of its formation.
//----------------------------------------------------------------------
void caseFormationError()
{
    pf_LinkingSystem system = systemOver({ 0.0, 0.0, 0.0 }, { 3.0e16, 3.0, -3.0e16 });
    system.recourseColumns.push_back(recourseColumn({ 0U, 1U, 2U }, { 1.0e16, 1.0, -1.0e16 }, 0.0, 3.0, 0.0, "x"));
    const std::vector<char> sense = { 'E', 'E', 'E' };
    const pf_AllocationPayload atZero = allocationOf("y", 0.0);
    std::cout << std::setprecision(17) << "      naively: weight " << ((1.0e16 + 1.0) - 1.0e16) << ", rhs "
              << ((3.0e16 + 3.0) - 3.0e16) << std::setprecision(6) << "\n";

    pf_Cut cut;
    pf_RayOrientation orientation;
    check(certifiedCut(system, std::vector<double>{ 1.0, 1.0, 1.0 }, sense, atZero, cut, orientation),
          "the cut is made");
    check(!orientation.certifies, "0 >= 4 does not certify");
    const pf_CutPayload payload = stamped(cut, orientation);
    check(!payload.certificate, "certificate=false");
    check(begins(orientation.deliveredFailure, "insufficient_separation"), "as delivered: an insufficient separation");

    pf_Cut zeroFour;
    zeroFour.sense = ">=";
    zeroFour.rhs = 4.0;
    pf_CutCoefficient onY;
    onY.name = "y";
    onY.value = 0.0;
    zeroFour.coeffs.push_back(onY);
    pf_CutFormationError formation;
    formation.rhs = 13.3;
    formation.coefficients.push_back(0.0);
    const pf_FeasibilityCutTest told = pf_TestFeasibilityCut(zeroFour, atZero, formation);
    const pf_FeasibilityCutTest untold = pf_TestFeasibilityCut(zeroFour, atZero);
    std::cout << std::setprecision(17) << "      0 >= 4 with its formation: violation " << told.violation << ", threshold "
              << told.threshold << ", error " << told.error << std::setprecision(6) << "\n";
    check(!told.installable && told.error >= 13.3, "0 >= 4 with its rhs's formation error does not install");
    check(untold.installable, "told nothing of its formation, the same row installs");
}

//----------------------------------------------------------------------
// program_free_support: x >= 1 (a bound) under the row -x >= 0, y in no row, at y = 0. The program's support is free
// in sign: m0 = 1 gives x the weight -1 and the support s >= -1 * 1 = -1, so beta = 0 - (-1) = 1, S = 1 and the
// optimum 1 - 1e-9. Verified, the cut is 0 >= 1 less a few ulps (the support's upper bound is -1 + gamma(2)).
//----------------------------------------------------------------------
void caseProgramFreeSupport()
{
    pf_LinkingSystem system = systemOver({ 0.0 }, { 0.0 });
    system.recourseColumns.push_back(recourseColumn({ 0U }, { -1.0 }, 1.0, kInfinity, 0.0, "x"));
    const std::vector<char> sense = { 'G' };
    const pf_AllocationPayload atZero = allocationOf("y", 0.0);

    OsiClpSolverInterface engineKind;
    std::vector<double> multipliers;
    double optimum = -1.0;
    check(static_cast<bool>(pf_ConstructFarkasCertificate(engineKind, system, sense, atZero, multipliers, optimum)),
          "the program is solved");
    printMultipliers(optimum, multipliers);
    check(multipliers.size() == 1U && multipliers[0] == 1.0, "the multiplier is 1");
    check(std::fabs(optimum - (1.0 - 1.0e-9)) <= 1.0e-12, "the optimum is 1 - 1e-9: the separation 1, the support -1");
    pf_Cut cut;
    pf_RayOrientation orientation;
    check(static_cast<bool>(pf_MakeOrientedFeasibilityCut(system, multipliers, sense, atZero, cut, orientation)),
          "its cut is built");
    std::cout << std::setprecision(17) << "      cut rhs " << cut.rhs << std::setprecision(6) << "\n";
    check(orientation.certifies && cut.rhs <= 1.0 && cut.rhs > 1.0 - 1.0e-15, "and certifies 0 >= 1, to the support's bound");
}

//----------------------------------------------------------------------
// program_free_column: x free under the row x + y >= 1, at y = 0 (served by x = 1). The delivered ray 1 gives the
// free column the weight 1 and its reverse -1, each proven off zero; the program holds x's weight and support at 0,
// so m0 = 0 and the optimum is 0. certificate=false.
//----------------------------------------------------------------------
void caseProgramFreeColumn()
{
    pf_LinkingSystem system = systemOver({ 1.0 }, { 1.0 });
    system.recourseColumns.push_back(recourseColumn({ 0U }, { 1.0 }, -kInfinity, kInfinity, 0.0, "x"));
    const std::vector<char> sense = { 'G' };
    const pf_AllocationPayload atZero = allocationOf("y", 0.0);
    pf_Cut cut;
    pf_RayOrientation orientation;
    check(certifiedCut(system, std::vector<double>{ 1.0 }, sense, atZero, cut, orientation), "the cut is made");
    check(!orientation.certifies, "nothing certifies");
    check(begins(orientation.deliveredFailure, "infinite_support (column 'x': its weight 1 (exactly positive) is proven off = 0"),
          "a free column's weight 1 is proven off zero");
    check(begins(orientation.constructionFailure, "the Farkas program's optimum 0 is not positive"),
          "the program's optimum is 0");
    const pf_CutPayload payload = stamped(cut, orientation);
    check(!payload.certificate, "certificate=false");
}

//----------------------------------------------------------------------
// program_original_b: x in [0, 3] and x + y >= 5. At y-hat = 0 the program takes m0 = 1, s = 3: separation 2, S = 2,
// optimum 2 - 2e-9; at y-hat = -1 the separation is 3 (the side is 6) and S = max(2, 1) = 2, optimum 3 - 2e-9. Both
// cuts are formed from the multipliers and the ORIGINAL b: y >= 5 - 3 = 2, not y >= 6 - 3 = 3.
//----------------------------------------------------------------------
void caseProgramOriginalB()
{
    pf_LinkingSystem system = systemOver({ 1.0 }, { 5.0 });
    system.recourseColumns.push_back(recourseColumn({ 0U }, { 1.0 }, 0.0, 3.0, 0.0, "x"));
    const std::vector<char> sense = { 'G' };
    const double at[2] = { 0.0, -1.0 };
    const double separation[2] = { 2.0, 3.0 };
    for (int k = 0; k < 2; ++k)
    {
        const pf_AllocationPayload allocation = allocationOf("y", at[k]);
        OsiClpSolverInterface engineKind;
        std::vector<double> multipliers;
        double optimum = -1.0;
        check(static_cast<bool>(pf_ConstructFarkasCertificate(engineKind, system, sense, allocation, multipliers, optimum)),
              "the program is solved at y-hat = " + std::to_string(at[k]));
        printMultipliers(optimum, multipliers);
        check(multipliers.size() == 1U && multipliers[0] == 1.0
                  && std::fabs(optimum - (separation[k] - 2.0e-9)) <= 1.0e-12,
              "m0 = 1 and the optimum is the separation less 1e-9 S");
        pf_Cut cut;
        pf_RayOrientation orientation;
        check(static_cast<bool>(pf_MakeOrientedFeasibilityCut(system, multipliers, sense, allocation, cut, orientation)),
              "its cut is built");
        double coefficient = 0.0;
        std::cout << std::setprecision(17) << "      cut rhs " << cut.rhs << std::setprecision(6) << "\n";
        check(orientation.certifies && coefficientOf(cut, "y", coefficient) && coefficient == 1.0
                  && cut.rhs <= 2.0 && cut.rhs > 2.0 - 1.0e-14,
              "the cut is y >= 2, from the original b");
    }
}

//----------------------------------------------------------------------
// program_margin: no recourse columns; rows 1e12 y1 >= 1e12 + 1 and y2 >= 1 at (1, 0). The delivered ray (1, 1)
// forms 1e12 y1 + y2 >= 1e12 + 2, violated by 2 against a threshold near 1000: an insufficient separation (the
// largest-gap program would choose it too). The margin program weighs each candidate's violation against 1e-9 of its
// magnitude: m = (0, 1), the cut y2 >= 1, violated by 1 against 1e-9 -- constructed and installed.
//----------------------------------------------------------------------
void caseProgramMargin()
{
    pf_LinkingSystem system;
    system.linkingNames = { "y1", "y2" };
    system.rowRhs = { 1.0e12 + 1.0, 1.0 };
    system.rows = { { 1.0e12, 0.0 }, { 0.0, 1.0 } };
    const std::vector<char> sense = { 'G', 'G' };
    pf_AllocationPayload allocation = allocationOf("y1", 1.0);
    pf_AllocationValue second;
    second.name = "y2";
    second.value = 0.0;
    allocation.values.push_back(second);

    pf_Cut cut;
    pf_RayOrientation orientation;
    check(certifiedCut(system, std::vector<double>{ 1.0, 1.0 }, sense, allocation, cut, orientation), "the cut is made");
    check(begins(orientation.notCertified, "as delivered insufficient_separation (violation 2 against the threshold 1000"),
          "the delivered ray's separation 2 is insufficient against its own magnitude");
    double first = -1.0, other = -1.0;
    check(orientation.certifies && orientation.constructed, "the constructed certificate installs");
    check(coefficientOf(cut, "y1", first) && coefficientOf(cut, "y2", other) && first == 0.0 && other == 1.0
              && cut.rhs == 1.0 && orientation.test.violation == 1.0,
          "its cut is y2 >= 1, violated by 1");
}

//----------------------------------------------------------------------
// construction_limit: the nested mid's system and Clp's ray as delivered (it certifies in neither orientation), the
// construction under the request's engine limit. Under one nanosecond the Farkas program's solve is ended by the limit
// -- the engine's own verdict, CLP status 3, secondary 9 -- and nothing is constructed: the construction's failure says
// so, with the limit. With no limit (0) the same construction certifies 3 g1 >= 1, as in `constructed`.
//----------------------------------------------------------------------
void caseConstructionLimit()
{
    const pf_LinkingSystem system = midSystem();
    const pf_AllocationPayload atZero = allocationOf("g1", 0.0);
    const std::vector<double> delivered = { 0.0, 0.0, 0.0, 0.0, 0.0, -1.0, 0.0, 1.0 };
    OsiClpSolverInterface engineKind;

    pf_Cut limitedCut;
    pf_RayOrientation limited;
    check(static_cast<bool>(pf_MakeCertifiedFeasibilityCut(engineKind, system, delivered, kMidSense, atZero, limitedCut,
                                                           limited, 1.0e-9)),
          "under the limit the cut is made");
    printOrientation(limited);
    check(!limited.certifies && !limited.constructed && contains(limited.constructionFailure, "limit_s=1.0000000000000001e-09"),
          "under a limit of 1e-9 s the limit ends the Farkas program's solve and nothing is constructed, the limit named");

    pf_Cut freeCut;
    pf_RayOrientation unlimited;
    check(static_cast<bool>(pf_MakeCertifiedFeasibilityCut(engineKind, system, delivered, kMidSense, atZero, freeCut,
                                                           unlimited, 0.0)),
          "with no limit the cut is made");
    check(unlimited.certifies && unlimited.constructed, "with no limit the construction certifies");
}

//----------------------------------------------------------------------
// margin_free: rows y + x1 - x2 >= 1 and -x1 + x2 >= 0, x1 and x2 in [0, inf), at y = 0; served exactly where y >= 1.
// The delivered ray (1, 1 - 2^-53) is one rounding off the certificate (1, 1): x1's weight 2^-53 is exactly positive
// against an infinite ceiling, and the negated ray's x2 weight the same, so neither orientation certifies. The program
// with its margin asks m0 - m1 <= -1e-9 (m0 + m1) and m1 - m0 <= -1e-9 (m0 + m1): only zero, the optimum 0. The
// certificate exists only by the exact cancellation m0 = m1, so the program with no margin is solved next; its
// multipliers are verified as a delivered ray is -- each weight exactly zero -- and its cut is y >= 1, violated by 1.
//----------------------------------------------------------------------
void caseMarginFree()
{
    pf_LinkingSystem system = systemOver({ 1.0, 0.0 }, { 1.0, 0.0 });
    system.recourseColumns.push_back(recourseColumn({ 0U, 1U }, { 1.0, -1.0 }, 0.0, kInfinity, 0.0, "x1"));
    system.recourseColumns.push_back(recourseColumn({ 0U, 1U }, { -1.0, 1.0 }, 0.0, kInfinity, 0.0, "x2"));
    const std::vector<char> sense = { 'G', 'G' };
    const pf_AllocationPayload atZero = allocationOf("y", 0.0);

    pf_Cut cut;
    pf_RayOrientation orientation;
    check(certifiedCut(system, std::vector<double>{ 1.0, 1.0 - std::ldexp(1.0, -53) }, sense, atZero, cut, orientation),
          "the cut is made");
    check(begins(orientation.notCertified,
                 "as delivered infinite_support (column 'x1': its weight 1.1102230246251565e-16 (exactly positive)"),
          "the delivered ray is one rounding off: x1's weight 2^-53 is proven positive against its infinite ceiling");
    check(orientation.certifies && orientation.constructed && orientation.constructedWithoutMargin,
          "the program with no margin constructs the certificate, and the verification certifies it");
    double coefficient = 0.0;
    check(coefficientOf(cut, "y", coefficient) && coefficient > 0.0 && cut.rhs / coefficient == 1.0
              && orientation.test.violation > orientation.test.threshold,
          "its cut is y >= 1, violated at y = 0 beyond the install threshold");
    const pf_CutPayload payload = stamped(cut, orientation);
    check(payload.certificate, "certificate=true");
}

//----------------------------------------------------------------------
// program_equality: x + y >= 3 and x + 2 y = 2 with x >= 0, at y = 0; served exactly at y <= -1 (x = 2 - 2y). The
// certificate the box asks for is (1, -1), whose x weight 1 - 1 is zero -- and unprovable; the margin keeps it at
// m0 - m1+ ... <= -1e-9 (m0 + |m1|): m1 = -1, m0 just below 1. The cut is about -(1 + 2e-9) y >= 1 - 6e-9: it admits
// every y <= -1 and cuts off y = 0 and y = -0.9.
//----------------------------------------------------------------------
void caseProgramEquality()
{
    pf_LinkingSystem system = systemOver({ 1.0, 2.0 }, { 3.0, 2.0 });
    system.recourseColumns.push_back(recourseColumn({ 0U, 1U }, { 1.0, 1.0 }, 0.0, kInfinity, 0.0, "x"));
    const std::vector<char> sense = { 'G', 'E' };
    const pf_AllocationPayload atZero = allocationOf("y", 0.0);

    OsiClpSolverInterface engineKind;
    std::vector<double> multipliers;
    double optimum = -1.0;
    check(static_cast<bool>(pf_ConstructFarkasCertificate(engineKind, system, sense, atZero, multipliers, optimum)),
          "the program is solved");
    printMultipliers(optimum, multipliers);
    check(multipliers.size() == 2U && std::fabs(multipliers[0] - 1.0) <= 1.0e-8 && std::fabs(multipliers[1] + 1.0) <= 1.0e-8
              && std::fabs(optimum - 1.0) <= 1.0e-7,
          "the certificate is (1, -1) and the separation 1, to the margin");
    pf_Cut cut;
    pf_RayOrientation orientation;
    check(certifiedCut(system, std::vector<double>{ 0.0, 1.0 }, sense, atZero, cut, orientation), "the certified cut is made");
    double coefficient = 0.0;
    check(orientation.certifies && coefficientOf(cut, "y", coefficient) && std::fabs(coefficient + 1.0) <= 1.0e-7
              && std::fabs(cut.rhs - 1.0) <= 1.0e-7,
          "its cut is -y >= 1, to the margin");
    const double served[3] = { -1.0, -2.0, -5.0 };
    bool keeps = true;
    for (int k = 0; k < 3; ++k) keeps = keeps && pf_CutSlackAt(cut, allocationOf("y", served[k])) >= 0.0;
    check(keeps, "it admits y = -1, -2 and -5, which the child serves");
    check(pf_CutSlackAt(cut, atZero) < 0.0 && pf_CutSlackAt(cut, allocationOf("y", -0.9)) < 0.0,
          "and cuts off y = 0 and y = -0.9, which it does not");
}

//----------------------------------------------------------------------
// senses: the row y >= 0, the multiplier -1, at y = 1 (served). With the sense vector empty or carrying '?', the
// row's cone is unknown and -y >= 0 would cut off y = 1: the builder refuses, and nothing is certified.
//----------------------------------------------------------------------
void caseSenses()
{
    const pf_LinkingSystem system = systemOver({ 1.0 }, { 0.0 });
    const pf_AllocationPayload atOne = allocationOf("y", 1.0);
    const std::vector<std::vector<char> > senses = { {}, { '?' } };
    for (std::size_t k = 0U; k < senses.size(); ++k)
    {
        pf_Cut cut;
        pf_RayOrientation orientation;
        const pf_Status made =
            pf_MakeOrientedFeasibilityCut(system, std::vector<double>{ -1.0 }, senses[k], atOne, cut, orientation);
        std::cout << "      " << (made.error() ? made.error()->message : std::string("(no error)")) << "\n";
        check(!made && !orientation.certifies,
              k == 0U ? "an empty sense vector is refused" : "an unknown sense is refused");
    }
    pf_Cut cut;
    pf_RayOrientation orientation;
    check(static_cast<bool>(pf_MakeOrientedFeasibilityCut(system, std::vector<double>{ -1.0 }, { 'G' }, atOne, cut, orientation))
              && !orientation.certifies,
          "with the sense known, -1 on a >= row is a wrong sign and certifies nothing");
}

//----------------------------------------------------------------------
// n_multiplier: the row y >= 1 and an 'N' row, the ray (1e-30, 1e300), at y = 0. The 'N' row's multiplier is zero
// before the ray is normalized: the ray is (1, 0) and its cut y >= 1 certifies. Normalized with it, 1e-30 would
// vanish and leave 0 >= 0.
//----------------------------------------------------------------------
void caseNMultiplier()
{
    const pf_LinkingSystem system = systemOver({ 1.0, 0.0 }, { 1.0, 0.0 });
    const pf_AllocationPayload atZero = allocationOf("y", 0.0);
    pf_Cut cut;
    pf_RayOrientation orientation;
    check(static_cast<bool>(pf_MakeOrientedFeasibilityCut(
              system, std::vector<double>{ 1.0e-30, 1.0e300 }, { 'G', 'N' }, atZero, cut, orientation)),
          "the cut is built");
    printOrientation(orientation);
    double coefficient = 0.0;
    check(orientation.certifies && coefficientOf(cut, "y", coefficient) && coefficient == 1.0 && cut.rhs == 1.0,
          "the 'N' multiplier is dropped first: y >= 1 certifies");
}

//----------------------------------------------------------------------
// allocation_complete: the row y >= 1, the ray 1. With an empty allocation the test would invent y = 0; with y NaN it
// has no value. Either way the cut is not installable, the name is given, and nothing is certified or constructed.
//----------------------------------------------------------------------
void caseAllocationComplete()
{
    const pf_LinkingSystem system = systemOver({ 1.0 }, { 1.0 });
    const pf_AllocationPayload empty;
    const pf_AllocationPayload notANumber = allocationOf("y", std::numeric_limits<double>::quiet_NaN());
    const pf_AllocationPayload* allocations[2] = { &empty, &notANumber };
    for (int k = 0; k < 2; ++k)
    {
        pf_Cut cut;
        pf_RayOrientation orientation;
        check(certifiedCut(system, std::vector<double>{ 1.0 }, { 'G' }, *allocations[k], cut, orientation),
              k == 0 ? "the cut is made against an empty allocation" : "the cut is made against y = NaN");
        check(!orientation.certifies && begins(orientation.deliveredFailure, "allocation_incomplete (no finite value for 'y')"),
              "the cut's test lacks a finite y, and says so");
        check(begins(orientation.constructionFailure,
                     "the Farkas program was not solved (The allocation carries no finite value for 'y'"),
              "and the program is not built without it");
        const pf_FeasibilityCutTest test = pf_TestFeasibilityCut(cut, *allocations[k]);
        check(!test.installable && !test.allocationComplete && test.missingName == "y", "the test names the missing y");
        const pf_CutPayload payload = stamped(cut, orientation);
        check(!payload.certificate, "certificate=false");
    }
}

//----------------------------------------------------------------------
// overflow: the row -1e308 x >= -1e308 with x held at 2, y in no row, the ray 1. The support's product -1e308 * 2
// overflows: the ray is refused, non_finite, in both orientations, and the program's support row overflows too.
//----------------------------------------------------------------------
void caseOverflow()
{
    pf_LinkingSystem system = systemOver({ 0.0 }, { -1.0e308 });
    system.recourseColumns.push_back(recourseColumn({ 0U }, { -1.0e308 }, 2.0, 2.0, 0.0, "x"));
    const pf_AllocationPayload atZero = allocationOf("y", 0.0);
    pf_Cut cut;
    pf_RayOrientation orientation;
    check(certifiedCut(system, std::vector<double>{ 1.0 }, { 'G' }, atZero, cut, orientation), "the cut is made");
    check(!orientation.certifies && begins(orientation.deliveredFailure, "non_finite")
              && begins(orientation.negatedFailure, "non_finite"),
          "the overflowed support refuses the ray, named");
    check(contains(orientation.constructionFailure, "not finite in the Farkas program"), "and the program cannot be built");
    check(std::isfinite(cut.rhs), "the row written for the record is finite");
    const pf_CutPayload payload = stamped(cut, orientation);
    check(!payload.certificate && hasDiagnosticStarting(payload, "certificate=false reason=no_certificate"),
          "certificate=false, with the reasons");
}

//----------------------------------------------------------------------
// underflow: the row y >= 1 and the row 0 = 0, the ray (1e-300, 1e300), at y = 0. Normalized by 1e300 the multiplier
// on y >= 1 underflows to zero: the delivered ray is refused, multiplier_underflow, and the program's certificate is
// row 0 alone -- y >= 1, constructed.
//----------------------------------------------------------------------
void caseUnderflow()
{
    const pf_LinkingSystem system = systemOver({ 1.0, 0.0 }, { 1.0, 0.0 });
    const pf_AllocationPayload atZero = allocationOf("y", 0.0);
    pf_Cut cut;
    pf_RayOrientation orientation;
    check(certifiedCut(system, std::vector<double>{ 1.0e-300, 1.0e300 }, { 'G', 'E' }, atZero, cut, orientation),
          "the cut is made");
    double coefficient = 0.0;
    check(orientation.certifies && orientation.constructed && coefficientOf(cut, "y", coefficient) && coefficient == 1.0
              && cut.rhs == 1.0,
          "the constructed certificate is y >= 1");
    check(begins(orientation.notCertified, "multiplier_underflow (the multiplier 1e-300 on row 0 is lost"),
          "the delivered ray was refused for the multiplier it lost");
    const pf_CutPayload payload = stamped(cut, orientation);
    check(payload.certificate, "the payload is a certificate");

    pf_Cut refusedCut;
    pf_RayOrientation refused;
    check(static_cast<bool>(pf_MakeOrientedFeasibilityCut(
              system, std::vector<double>{ 1.0e-300, 1.0e300 }, { 'G', 'E' }, atZero, refusedCut, refused))
              && !refused.certifies && begins(refused.refusal, "multiplier_underflow"),
          "the delivered ray alone is refused, multiplier_underflow");
    const pf_CutPayload refusedPayload = stamped(refusedCut, refused);
    check(!refusedPayload.certificate && hasDiagnosticStarting(refusedPayload, "certificate=false reason=multiplier_underflow: the delivered ray is refused: the multiplier 1e-300 on row 0 is lost"),
          "and its payload says so");
}

} // namespace

int main(int argc, char** argv)
{
    const std::string which = (argc > 1) ? argv[1] : "";
    if (which == "constructed") caseConstructed();
    else if (which == "received") caseReceived();
    else if (which == "residue_sign") caseResidueSign();
    else if (which == "material") caseMaterial();
    else if (which == "not_positive") caseNotPositive();
    else if (which == "tiny_unbounded") caseTinyUnbounded();
    else if (which == "enclosed_support") caseEnclosedSupport();
    else if (which == "dual_repair") caseDualRepair();
    else if (which == "dual_lowered") caseDualLowered();
    else if (which == "dual_refused") caseDualRefused();
    else if (which == "formation_error") caseFormationError();
    else if (which == "program_free_support") caseProgramFreeSupport();
    else if (which == "program_free_column") caseProgramFreeColumn();
    else if (which == "program_original_b") caseProgramOriginalB();
    else if (which == "program_margin") caseProgramMargin();
    else if (which == "program_equality") caseProgramEquality();
    else if (which == "margin_free") caseMarginFree();
    else if (which == "construction_limit") caseConstructionLimit();
    else if (which == "senses") caseSenses();
    else if (which == "n_multiplier") caseNMultiplier();
    else if (which == "allocation_complete") caseAllocationComplete();
    else if (which == "overflow") caseOverflow();
    else if (which == "underflow") caseUnderflow();
    else
    {
        std::cout << "usage: pf_FarkasCertificate_Tests <case> (the cases are listed at the head of the source)\n";
        return 2;
    }
    std::cout << g_Checks << " checks, " << g_Failures << " failed\n";
    return g_Failures == 0 ? 0 : 1;
}
