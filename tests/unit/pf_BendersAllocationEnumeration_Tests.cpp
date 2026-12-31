//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_BendersAllocationEnumeration_Tests -- the Benders cut algebra against
//  an enumeration of every allocation of a small linking system.
//
//  The system: one allocation y in {1, 2, 3}; recourse columns x in [1, 3]
//  (cost 3), z in [1, 2] (cost 4) and f held at 2 (cost 6); rows
//    y + x + f = 6,   2 y + z - f >= 2,   x + z + f <= 7;
//  allocation cost 2 y and constant 5, so the recourse values at y = 1, 2, 3
//  are 36, 31 and 30. Four dual supports give the optimality cuts
//  theta + 12 y >= 48, theta + 15 y >= 51, theta + y >= 33 and
//  theta - 3 y >= 21 (each u'(b - A y) plus each column's reduced cost at
//  the bound it rests on, plus 2 y + 5); every one must be at or below the
//  recourse at every allocation. Two rays give feasibility rows y >= 1 and
//  -y >= -3 that reject the infeasible origins 0 and 4 and keep 1, 2, 3. A cut
//  that is tight at its origin (y = 2, value 31) but lies above the recourse at
//  y = 3 must be told apart from a valid one: a check at the origin alone
//  does not see it. The builders' sums are enclosed (pf_BendersCuts.h): a
//  column's term on a finite bound is a rigorous bound on the side that weakens
//  the cut, so each right-hand side is checked at or below its hand-derived
//  value, within 1e-12 of it.

#include "pf_BendersCuts.h"

#include <iostream>
#include <vector>

namespace
{
bool pf_expect(bool pf_condition, const char* pf_name)
{
    if (!pf_condition) std::cerr << "FAIL " << pf_name << '\n';
    return pf_condition;
}

pf_AllocationPayload pf_allocation(double pf_y)
{
    pf_AllocationPayload pf_result;
    pf_result.values.push_back({"y", pf_y});
    return pf_result;
}

pf_LinkingSystem pf_system()
{
    pf_LinkingSystem pf_result;
    pf_result.linkingNames = {"y"};
    pf_result.rows = {{1.0}, {2.0}, {0.0}};
    pf_result.rowRhs = {6.0, 2.0, -7.0};
    pf_result.linkingCosts = {2.0};
    pf_result.objectiveConstant = 5.0;
    pf_RecourseColumn pf_x;
    pf_x.rowIndex = {0U, 2U};
    pf_x.rowValue = {1.0, -1.0};
    pf_x.lower = 1.0;
    pf_x.upper = 3.0;
    pf_x.cost = 3.0;
    pf_RecourseColumn pf_z;
    pf_z.rowIndex = {1U, 2U};
    pf_z.rowValue = {1.0, -1.0};
    pf_z.lower = 1.0;
    pf_z.upper = 2.0;
    pf_z.cost = 4.0;
    pf_RecourseColumn pf_f;
    pf_f.rowIndex = {0U, 1U, 2U};
    pf_f.rowValue = {1.0, -1.0, -1.0};
    pf_f.lower = 2.0;
    pf_f.upper = 2.0;
    pf_f.cost = 6.0;
    pf_result.recourseColumns = {pf_x, pf_z, pf_f};
    return pf_result;
}

bool pf_enumeratedAllocations()
{
    const pf_LinkingSystem pf_model = pf_system();
    const double pf_y[] = {1.0, 2.0, 3.0};
    const double pf_q[] = {36.0, 31.0, 30.0};
    const std::vector<std::vector<double> > pf_duals = {
        {6.0, 4.0, 0.0}, {5.0, 6.0, 2.0}, {3.0, 0.0, 0.0}, {-1.0, 0.0, 0.0}};
    const double pf_origins[] = {1.0, 1.0, 2.0, 3.0};
    const double pf_originCosts[] = {36.0, 36.0, 31.0, 30.0};
    const double pf_rhs[] = {48.0, 51.0, 33.0, 21.0};
    const double pf_coefficients[] = {12.0, 15.0, 1.0, -3.0};
    bool pf_ok = true;
    for (std::size_t pf_index = 0U; pf_index < pf_duals.size(); ++pf_index)
    {
        pf_CutPayload pf_support;
        const pf_Status pf_made = pf_MakeOptimalityCut(
            pf_model, pf_duals[pf_index], pf_originCosts[pf_index], pf_support);
        pf_ok &= pf_expect(static_cast<bool>(pf_made), "each dual support is built");
        pf_ok &= pf_expect(pf_support.cut.rhs <= pf_rhs[pf_index] && pf_support.cut.rhs >= pf_rhs[pf_index] - 1.0e-12 * pf_rhs[pf_index],
                           "each support has the right-hand side derived from its duals, on the side that weakens it");
        pf_ok &= pf_expect(pf_support.cut.coeffs.size() == 2U
                           && pf_support.cut.coeffs[0].name == "pf_theta"
                           && pf_support.cut.coeffs[0].value == 1.0
                           && pf_support.cut.coeffs[1].value == pf_coefficients[pf_index],
                           "each support has the allocation coefficient derived from its duals");
        pf_ok &= pf_expect(pf_CheckOptimalityCutIdentity(
            pf_support, pf_model, {pf_origins[pf_index]}, 1.0e-12), "each support states the recourse at its origin allocation");
        for (std::size_t pf_point = 0U; pf_point < 3U; ++pf_point)
        {
            const double pf_estimator = -pf_CutSlackAt(pf_support.cut, pf_allocation(pf_y[pf_point]));
            pf_ok &= pf_expect(pf_estimator <= pf_q[pf_point], "each support is at or below the recourse at every allocation");
        }
    }

    const std::vector<std::vector<double> > pf_rays = {{1.0, 0.0, 0.0}, {-1.0, 0.0, 0.0}};
    const double pf_infeasibleOrigins[] = {0.0, 4.0};
    const double pf_feasibilityRhs[] = {1.0, -3.0};
    const double pf_feasibilityCoefficients[] = {1.0, -1.0};
    for (std::size_t pf_index = 0U; pf_index < pf_rays.size(); ++pf_index)
    {
        pf_Cut pf_cut;
        pf_RayOrientation pf_orientation;
        const pf_Status pf_made = pf_MakeOrientedFeasibilityCut(
            pf_model, pf_rays[pf_index], {'E', 'G', 'L'},
            pf_allocation(pf_infeasibleOrigins[pf_index]), pf_cut, pf_orientation);
        pf_ok &= pf_expect(static_cast<bool>(pf_made) && pf_orientation.certifies, "each ray certifies its infeasible origin");
        pf_ok &= pf_expect(pf_cut.rhs <= pf_feasibilityRhs[pf_index] && pf_cut.rhs >= pf_feasibilityRhs[pf_index] - 1.0e-12
                           && pf_cut.coeffs.size() == 1U
                           && pf_cut.coeffs[0].value == pf_feasibilityCoefficients[pf_index],
                           "each feasibility row has the coefficients derived from its ray, its rhs on the side that weakens it");
        const double pf_violation = pf_CutViolationAt(pf_cut, pf_allocation(pf_infeasibleOrigins[pf_index]));
        pf_ok &= pf_expect(pf_violation <= 1.0 && pf_violation >= 1.0 - 1.0e-12,
                           "each feasibility row rejects its infeasible origin, by 1");
        for (double pf_point : pf_y)
        {
            pf_ok &= pf_expect(pf_CutSlackAt(pf_cut, pf_allocation(pf_point)) >= 0.0,
                               "each feasibility row keeps every feasible allocation");
        }
    }

    pf_CutPayload pf_wrong;
    pf_wrong.kind = pf_CutKind::Optimality;
    pf_wrong.cut.sense = ">=";
    pf_wrong.cut.rhs = 31.0;
    pf_wrong.cut.coeffs.push_back({"pf_theta", 1.0});
    pf_wrong.cut.coeffs.push_back({"y", 0.0});
    pf_wrong.hasRecourseCost = true;
    pf_wrong.recourseCost = 31.0;
    const bool pf_wrongTight = pf_CheckOptimalityCutIdentity(pf_wrong, pf_model, {2.0}, 1.0e-12);
    const bool pf_wrongEverywhere = -pf_CutSlackAt(pf_wrong.cut, pf_allocation(3.0)) <= 30.0;
    std::cout << "recourse at y=1,2,3: 36,31,30 wrong_tight_origin=" << pf_wrongTight
              << " wrong_valid_everywhere=" << pf_wrongEverywhere << '\n';
    pf_ok &= pf_expect(pf_wrongTight && !pf_wrongEverywhere, "a cut tight at its origin and above the recourse elsewhere is told apart");
    return pf_ok;
}
}

int main()
{
    return pf_enumeratedAllocations() ? 0 : 1;
}