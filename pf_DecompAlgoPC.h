//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_DecompAlgoPC.h -- pf_OracleConfirm.h: DIP's
// price-and-cut algorithm with two virtuals overridden (setObjBound(), and phaseUpdate() below), so that DIP's own bound
// for the round priced at u* cannot stand above the bound PlasticFog formed
// there.
//
// WHY. DecompAlgo::updateObjBound() (DecompAlgo.cpp:3711-3758) files
// zDW_LB = masterObj + mostNegRC through setObjBound(), and setObjBound()
// keeps the MAXIMUM of what it is given (DecompAlgo.h:879-887). That formula is
// a valid bound only at the master's own optimal duals (strong duality makes
// masterObj the dual objective there). Under pf.oracle.dual_step=on the first
// pricing round is priced at the fused LP's duals u* instead
// (pf_DecompApp::getDualForGenerateVars()), and masterObj + mostNegRC(u*) is
// then not a bound on anything. PlasticFog forms L(u*) itself
// (pf_DecompApp::solveRelaxedAllRound()) and files it; this subclass clamps
// every bound DIP files for THAT node while the round's clamp is armed to
// L(u*). The app owns the arming (dualStepClamp()); under pf.oracle.dual_step=off
// this class is never constructed and DIP's own DecompAlgoPC runs.
//
// NO VENDOR FILE IS EDITED: setObjBound() is virtual in DecompAlgo and
// DecompAlgoPC, the constructor signature is DecompAlgoPC's, and
// DecompAuto() constructs this class in place of DecompAlgoPC only under the
// key pf.oracle.dual_step=on (pf_RmpService_Solver_Manager.cpp).
//
// WHAT THE OVERRIDE SKIPS, AND WHY THAT IS SAFE HERE. DecompAlgoPC's own
// setObjBound() (DecompAlgoPC.h:122-138) is PRIVATE, as are the stabilized
// dual vectors it copies (m_dualST into m_dual) when m_param.DualStab is on;
// a subclass can override it but can neither call it nor repeat that copy.
// This override therefore chains to the public DecompAlgo::setObjBound(),
// which is everything DecompAlgoPC's version does with DualStab OFF -- the
// only configuration this class runs in: the RMP service refuses
// pf.oracle.dual_step=on together with PF_TEST_DIP_DUAL_STAB=1
// (App_Rmp_Service.cpp), and DIP's DualStab default is off.
//---------------------------------------------------------------------------

#ifndef PF_DECOMP_ALGO_PC_H
#define PF_DECOMP_ALGO_PC_H

#include "pf_DecompApp.h"
#include "pf_OracleConfirm.h"
#include "pf_ConfirmRoute.h"

#include <coin/DecompAlgoPC.h>
#include <coin/UtilParameters.h>

#include <limits>
#include <memory>
#include <vector>

class pf_DecompAlgoPC : public DecompAlgoPC
{
public:
    pf_DecompAlgoPC(DecompApp* app, UtilParameters& utilParam)
        : DecompAlgoPC(app, utilParam)
    {
    }

    virtual ~pf_DecompAlgoPC()
    {
        for (std::size_t i = 0U; i < m_pfRefuted.size(); i++) delete m_pfRefuted[i];
    }

    /** The first override: the app may lower the bound DIP is about to file for the clamped node. */
    virtual void setObjBound(const double thisBound, const double thisBoundUB)
    {
        double bound = thisBound;
        pf_DecompApp* const pfApp = dynamic_cast<pf_DecompApp*>(getDecompAppMutable());
        if (pfApp != nullptr) bound = pfApp->dualStepClamp(thisBound, static_cast<long long>(getNodeIndex()));
        DecompAlgo::setObjBound(bound, thisBoundUB);
    }

    /** pf_CandidateLedger.h: a round priced at u* over an unseeded master never ends the node: DIP's own override, once. */
    virtual void phaseUpdate(DecompPhase& phase, DecompStatus& status)
    {
        pf_DecompApp* const pfApp = dynamic_cast<pf_DecompApp*>(getDecompAppMutable());
        // pf_RootExact.h, PF_BOUND_REFUTES (a rule): an incumbent this node holds BELOW a valid bound by more than the
        // stop tolerance is refuted: taken out of DIP's list, its record and its upper bound here, before DIP's own "the
        // lower bound meets the upper bound" test (DecompAlgo.cpp:1857-1870, right after this call) reads the
        // contradiction as a node that cannot improve on it.
        if (pfApp != nullptr && pf_ContractBoundRefutes()) pfTakeBackRefuted(pfApp);
        if (pfApp != nullptr && pfApp->dualStepForceNext(static_cast<long long>(getNodeIndex()))
            && phase == PHASE_PRICE2 && status == STAT_FEASIBLE)
        {
            m_phaseForce = PHASE_PRICE2;
        }
        // pf_ConfirmRoute.h: a round priced at the master's own duals whose every block replied proven filed a valid
        // Lagrangian bound (DIP's thisBound): the node's own bound, noted for the node-settled terminal claim.
        if (pfApp != nullptr && pf_ContractTerminalClaimNode() && phase == PHASE_PRICE2
            && pfApp->lastRoundExactAt(static_cast<long long>(getNodeIndex())) && !m_nodeStats.objHistoryBound.empty())
        {
            pfApp->noteNodeValidBound(static_cast<long long>(getNodeIndex()), m_nodeStats.getLastBoundThis());
        }
        // pf_ConfirmRoute.h, PF_OVERRIDE_STOP_GUARD (a rule): a round priced at an override vector that admitted nothing
        // ends the node only within the stop tolerance of L(u); else one more round, at the master's own duals.
        if (pfApp != nullptr && pf_ContractOverrideStopGuard()
            && pfApp->overrideRoundEnds(static_cast<long long>(getNodeIndex()), m_nodeStats.varsThisCall,
                                           phase == PHASE_PRICE2 && status == STAT_FEASIBLE))
        {
            m_phaseForce = PHASE_PRICE2;
        }
        // pf_OracleMip.h: what the seeds did, read at the master's first solve.
        if (pfApp != nullptr && pf_OracleIntegerSeeded() && phase == PHASE_PRICE1 && getNodeIndex() == 0
            && m_nodeStats.priceCallsTotal == 0)
        {
            pfApp->noteSeededMaster(m_masterSI->getObjValue(), m_param.PhaseIObjTol);
        }
        DecompAlgo::phaseUpdate(phase, status);
        if (pfApp == nullptr) return;
        // pf_OracleMip.h: THE FIRST PHASE-II STATE OF NODE 0, before any round priced at the master's duals: the
        // master's point goes through DIP's test and the strict point check, the bound is filed, and the node may end here.
        if (pfApp->integerRoundZeroArmed() && phase == PHASE_PRICE2 && status == STAT_FEASIBLE && getNodeIndex() == 0)
        {
            const int n = m_modelCore.getModel()->getNumCols();
            recomposeSolution(getMasterPrimalSolution(), m_xhat);
            const double* const offered = pfApp->roundZeroPoint(m_xhat);   // A2: the fused point; A1: the master's own
            if (isIPFeasible(offered) && m_app->APPisUserFeasible(offered, n, m_param.TolZero))
            {
                DecompSolution* const point = new DecompSolution(n, offered, getOrigObjective());
                m_xhatIPFeas.push_back(point);
                if (point->getQuality() <= m_nodeStats.objBest.second)
                {
                    DecompAlgo::setObjBoundIP(point->getQuality());
                    m_xhatIPBest = point;
                }
            }
            if (pfApp->integerRoundZero(this, getMasterObjValue()))
            {
                phase = PHASE_DONE;
                m_stopCriteria = DecompStopBound;
                return;
            }
            // pf_Contract.h: A LINEAR ROOT'S ROUND ZERO ON ITS INCUMBENT, where the seed opened it
            // (pf_ContractRoundZeroLinear) and the master's close above did not close it: where DIP holds no incumbent,
            // or one above the bound beyond the close's tolerance, a point the check validated is offered, and the node
            // ends here when the incumbent DIP then holds meets the valid bound.
            if (pfApp->roundZeroLinear())
            {
                pfOfferAtRoundZero(pfApp, n);
                if (pfApp->roundZeroLinearClose(this, getMasterObjValue()))
                {
                    phase = PHASE_DONE;
                    m_stopCriteria = DecompStopBound;
                    return;
                }
            }
        }
        // PF_STOP_TOL: a round's end whose master is within the tolerance of the node's valid bound prices no more.
        if (pf_OracleStopTolEnabled() && phase == PHASE_PRICE2 && status == STAT_FEASIBLE && m_nodeStats.priceCallsTotal > 0
            && pfApp->stopTolCheck(static_cast<long long>(getNodeIndex()), getMasterObjValue(), m_nodeStats.objBest.first))
        {
            phase = PHASE_DONE;
            m_stopCriteria = DecompStopGap;
        }
    }

private:
    /** pf_Contract.h, pf_ContractRoundZeroOffer: the points a linear root's round zero offers DIP -- the exact point the
     *  check validated at node 0, else the engine's admitted point, each only where its value meets the bound -- each
     *  through DIP's own test and the hook, as the round's own offer is, and filed as it is. A point refused leaves the
     *  next to be offered; the first one filed is the last. */
    void pfOfferAtRoundZero(pf_DecompApp* pfApp, int n)
    {
        const double pfNone = std::numeric_limits<double>::quiet_NaN();
        std::unique_ptr<DecompSolution> pfPoints[2];   // the exact point, the admitted point
        const std::vector<double>* const pfExact = pfApp->roundZeroExactPoint();
        if (pfExact != nullptr && static_cast<int>(pfExact->size()) == n)
            pfPoints[0].reset(new DecompSolution(n, pfExact->data(), getOrigObjective()));
        const std::vector<double>& pfAdmitted = pfApp->roundZeroAdmittedPoint();
        if (static_cast<int>(pfAdmitted.size()) == n)
            pfPoints[1].reset(new DecompSolution(n, pfAdmitted.data(), getOrigObjective()));
        for (;;)
        {
            const pf_RoundZeroOffer pfWay = pfApp->roundZeroOffer(m_xhatIPBest != nullptr,
                (m_xhatIPBest != nullptr) ? m_xhatIPBest->getQuality() : pfNone,
                pfPoints[0] ? pfPoints[0]->getQuality() : pfNone, pfPoints[1] ? pfPoints[1]->getQuality() : pfNone);
            if (pfWay == pf_RoundZeroOffer::none) return;
            std::unique_ptr<DecompSolution>& pfPoint = pfPoints[(pfWay == pf_RoundZeroOffer::exact_point) ? 0 : 1];
            if (!pfPoint) return;
            const bool pfFiled = isIPFeasible(pfPoint->getValues())
                && m_app->APPisUserFeasible(pfPoint->getValues(), n, m_param.TolZero);
            pfApp->roundZeroOffered(pfWay, pfPoint->getQuality(), pfFiled);
            if (!pfFiled)
            {
                pfPoint.reset();
                continue;
            }
            DecompSolution* const point = pfPoint.release();
            m_xhatIPFeas.push_back(point);
            if (point->getQuality() <= m_nodeStats.objBest.second)
            {
                DecompAlgo::setObjBoundIP(point->getQuality());
                m_xhatIPBest = point;
            }
            return;
        }
    }

    /** the refuted solutions, kept until this algorithm goes (nothing else holds them at the node in process). */
    std::vector<DecompSolution*> m_pfRefuted;

    void pfTakeBackRefuted(pf_DecompApp* pfApp)
    {
        const double ub = m_nodeStats.objBest.second;
        double gap = 0.0, tol = 0.0;
        if (!(std::fabs(ub) < 1.0e+30) || !pfApp->refutes(ub, gap, tol)) return;
        std::vector<DecompSolution*> keep;
        unsigned long taken = 0UL;
        for (std::size_t i = 0U; i < m_xhatIPFeas.size(); i++)
        {
            DecompSolution* const s = m_xhatIPFeas[i];
            double g = 0.0, t = 0.0;
            if (s != NULL && pfApp->refutes(s->getQuality(), g, t))
            {
                m_pfRefuted.push_back(s);
                taken++;
            }
            else keep.push_back(s);
        }
        // the upper bound is this node's own only when one of its solutions explains it; one inherited from the
        // search (a later node) is not DIP's to take back: recorded, and left to the publish's last door
        const bool held = taken > 0UL;
        double ubAfter = ub;
        if (held)
        {
            m_xhatIPFeas.swap(keep);
            m_xhatIPBest = NULL;
            ubAfter = m_infinity;
            for (std::size_t i = 0U; i < m_xhatIPFeas.size(); i++)
            {
                if (m_xhatIPFeas[i] != NULL && m_xhatIPFeas[i]->getQuality() < ubAfter)
                {
                    ubAfter = m_xhatIPFeas[i]->getQuality();
                    m_xhatIPBest = m_xhatIPFeas[i];
                }
            }
            m_nodeStats.objBest.second = ubAfter;
        }
        pfApp->noteIncumbentsTakenBack(static_cast<long long>(getNodeIndex()), taken, ub, ubAfter, held);
    }
};

#endif  // PF_DECOMP_ALGO_PC_H
