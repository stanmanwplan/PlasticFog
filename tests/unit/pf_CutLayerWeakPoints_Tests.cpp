//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_CutLayerWeakPoints_Tests.cpp -- four rules of the cut layer, each pinned by a case that fails when its rule is
// taken out.
//
//   bound      a weight whose compensated value is wrong is still covered by its error bound (the enclosure's bound,
//              and the support's error term): entries 2^120, 2^60, 1, -2^60, -2^120 under the ray (1, 1, 1, 1, 1)
//              sum to exactly 1, the compensated value is 0; on [0, 3] the support is 3 and the rows' side is 3, so
//              the exact cut is 0 >= 0 and nothing is certified. Without the bound the support reads 0 and 0 >= 3 is
//              certified.
//   product    the exact sum counts each product's rounding error: a free column with entries -fl(0.1 x 0.3) and 0.3
//              under the ray (1, 0.1) has rounded products that cancel and an exact weight that does not, so the ray
//              is no certificate. Without the product's error the weight reads exactly zero and y >= 1 is certified.
//   lowering   a multiplier is lowered toward zero and never past it: a column with an infinite ceiling, cost 0,
//              entry 1 on two inequality rows whose duals are 0.5 each has the reduced cost -1; lowering one row to
//              zero leaves -0.5, and the optimality cut is refused. Past zero the duals would be (-0.5, 0.5).
//   margin     the Farkas program keeps an unbounded column's weight off zero: for the entry 1 on one inequality row
//              and an infinite ceiling its sign row carries 1 + 1e-9, not 1.
//
//   pf_CutLayerWeakPoints_Tests [bound|product|lowering|margin]     (every case when none is named)

#include "pf_BendersCuts.h"

#include <coin/OsiClpSolverInterface.hpp>

#include <cmath>
#include <iomanip>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

namespace
{
int g_Failures = 0;
const double kInfinity = std::numeric_limits<double>::infinity();

void check(bool condition, const std::string& what)
{
    if (!condition) g_Failures++;
    std::cout << (condition ? "ok    " : "FAIL  ") << what << "\n";
}

pf_AllocationPayload allocationOf(double value)
{
    pf_AllocationPayload allocation;
    pf_AllocationValue entry;
    entry.name = "y";
    entry.value = value;
    allocation.values.push_back(entry);
    return allocation;
}

pf_LinkingSystem systemOver(const std::vector<double>& B, const std::vector<double>& b)
{
    pf_LinkingSystem system;
    system.linkingNames.push_back("y");
    for (std::size_t i = 0U; i < b.size(); ++i)
    {
        system.rowRhs.push_back(b[i]);
        system.rows.push_back(std::vector<double>(1U, B[i]));
    }
    return system;
}

pf_RecourseColumn columnOf(const std::vector<std::size_t>& rows, const std::vector<double>& entries, double lower,
                           double upper, double cost)
{
    pf_RecourseColumn column;
    column.rowIndex = rows;
    column.rowValue = entries;
    column.lower = lower;
    column.upper = upper;
    column.cost = cost;
    column.name = "x";
    return column;
}

void caseBound()
{
    const double big = std::ldexp(1.0, 120), mid = std::ldexp(1.0, 60);
    pf_LinkingSystem system = systemOver({ 0.0, 0.0, 0.0, 0.0, 0.0 }, { 0.0, 0.0, 3.0, 0.0, 0.0 });
    system.recourseColumns.push_back(columnOf({ 0U, 1U, 2U, 3U, 4U }, { big, mid, 1.0, -mid, -big }, 0.0, 3.0, 0.0));
    pf_Cut cut;
    pf_RayOrientation orientation;
    OsiClpSolverInterface engineKind;
    const pf_Status made = pf_MakeCertifiedFeasibilityCut(
        engineKind, system, { 1.0, 1.0, 1.0, 1.0, 1.0 }, { 'E', 'E', 'E', 'E', 'E' }, allocationOf(0.0), cut, orientation);
    std::cout << std::setprecision(17) << "bound: made=" << static_cast<bool>(made) << " certifies=" << orientation.certifies
              << " rhs=" << cut.rhs << " as delivered: " << orientation.deliveredFailure.substr(0, 110) << "\n";
    check(static_cast<bool>(made) && !orientation.certifies,
          "bound: under the ray the rows sum to x = 3, which [0, 3] serves, and nothing is certified (the weight's "
          "error bound covers its value)");
}

void caseProduct()
{
    const double tenth = 0.1, entry = 0.3;
    const double rounded = tenth * entry;       // the rounded product; the exact one is not a double
    pf_LinkingSystem system = systemOver({ 1.0, 0.0 }, { 1.0, 0.0 });
    system.recourseColumns.push_back(columnOf({ 0U, 1U }, { -rounded, entry }, -kInfinity, kInfinity, 0.0));
    pf_Cut cut;
    pf_RayOrientation orientation;
    const pf_Status made =
        pf_MakeOrientedFeasibilityCut(system, { 1.0, tenth }, { 'G', 'G' }, allocationOf(0.0), cut, orientation);
    std::cout << "product: made=" << static_cast<bool>(made) << " certifies=" << orientation.certifies
              << " as delivered: " << orientation.deliveredFailure.substr(0, 140) << "\n";
    check(static_cast<bool>(made) && !orientation.certifies
              && orientation.deliveredFailure.compare(0, 16, "infinite_support") == 0,
          "product: the free column's weight is not exactly zero, so the ray certifies nothing");
}

void caseLowering()
{
    pf_LinkingSystem system = systemOver({ 1.0, 1.0 }, { 1.0, 1.0 });
    system.recourseColumns.push_back(columnOf({ 0U, 1U }, { 1.0, 1.0 }, 0.0, kInfinity, 0.0));
    pf_CutPayload payload;
    const pf_Status made = pf_MakeOptimalityCut(system, { 0.5, 0.5 }, 1.0, payload);
    std::cout << "lowering: made=" << static_cast<bool>(made);
    if (!made) std::cout << " refused: " << (made.error() ? made.error()->message.substr(0, 170) : std::string("-"));
    for (std::size_t k = 0U; made && k < payload.diagnostics.size(); ++k) std::cout << " note: " << payload.diagnostics[k].substr(0, 120);
    std::cout << "\n";
    check(!made, "lowering: one row lowered to zero does not prove the sign, and the cut is refused, not lowered past zero");
}

void caseMargin()
{
    pf_LinkingSystem system = systemOver({ 1.0 }, { 1.0 });
    system.recourseColumns.push_back(columnOf({ 0U }, { 1.0 }, 0.0, kInfinity, 0.0));
    pf_FarkasProgram program;
    const pf_Status built = pf_BuildFarkasProgram(system, { 'G' }, allocationOf(0.0), program);
    bool found = false;
    const int multiplier = built ? program.multiplierColumn[0] : -1;
    for (std::size_t r = 0U; built && r < program.rows.size(); ++r)
    {
        if (program.rows[r].size() == 1U && program.rows[r][0].first == multiplier && program.rowUpper[r] == 0.0
            && program.rowLower[r] == -kInfinity)
        {
            std::cout << std::setprecision(17) << "margin: the sign row carries " << program.rows[r][0].second << "\n";
            found = program.rows[r][0].second == 1.0 + 1.0e-9;
        }
    }
    check(static_cast<bool>(built) && found, "margin: the unbounded column's sign row is weight + 1e-9 x |entry| <= 0");
}
} // namespace

int main(int argc, char** argv)
{
    const std::string only = (argc > 1) ? argv[1] : "";
    if (only.empty() || only == "bound") caseBound();
    if (only.empty() || only == "product") caseProduct();
    if (only.empty() || only == "lowering") caseLowering();
    if (only.empty() || only == "margin") caseMargin();
    std::cout << "failures=" << g_Failures << "\n";
    return g_Failures == 0 ? 0 : 1;
}
