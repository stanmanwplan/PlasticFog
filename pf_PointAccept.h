//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_PointAccept.h -- a node with nothing to
// branch on whose recomposed point DIP never accepts as an incumbent.
//
// THE POINT CHECK AND ITS DIAGNOSIS: rules and test hooks.
//
//   PF_TEST_POINT_TRACE=1    THE DIAGNOSIS (records only). At such a node
//                          (AlpsNodeStatusEvaluated after
//                          chooseBranchingObject(), status feasible) the node's
//                          recomposed point x (DecompAlgo::getXhat()) is put
//                          through DIP's OWN tests one at a time, with DIP's
//                          own tolerances -- isIPFeasible() is
//                          isLPFeasible(x, false, 1e-6, 1e-5) (the CORE model,
//                          then EVERY BLOCK'S LOCAL model, each
//                          DecompSubModel::isPointFeasible()) and then the
//                          integrality loop at intTol 1e-5 (x10 tolerated) --
//                          and the application's APPisUserFeasible() override;
//                          one record names the first test that refuses, and
//                          for a refusing model its most-violated row.
//   PF_POINT_ACCEPT (a rule)  THE RULE. When DIP has not accepted the point,
//                          PlasticFog checks it ITSELF with the
//                          the outgoing point check machinery (pf_DensePointCheck.h's
//                          pf_VerifyDensePoint(), its 1e-6 relative slack
//                          and integrality test) against every row of the
//                          parent's OWN model -- the CORE rows A'', the rows
//                          this master owns -- and requires every block's part
//                          to be ONE point a child returned (that block's
//                          convexity row carries one structural lambda at 1:
//                          the child's own polyhedron, verified where it is
//                          produced). DIP's LOCAL copy of a remote block is NOT
//                          the child's model (for a mid child it is a
//                          translation of a whole subtree) and is not consulted.
//                          A passing point becomes the incumbent through ALPS's
//                          public AlpsDecompTreeNode::checkIncumbent() (which
//                          adds an AlpsDecompSolution to the knowledge broker)
//                          and the node is solved. A failing point leaves the
//                          node unsolved: it is closed with its bound recorded
//                          in true_lb (the run then cannot end `infeasible`:
//                          the root publishes status `unknown`).
//---------------------------------------------------------------------------

#ifndef PF_POINT_ACCEPT_H
#define PF_POINT_ACCEPT_H

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include <coin/CoinPackedMatrix.hpp>
#include <coin/DecompConstraintSet.h>

#include "pf_CandidateLedger.h"
#include "pf_RowActivity.h"   // a row activity's outward enclosure
#include "pf_RowCheck.h"   // a row judged by its enclosure, and by its exact activity where the enclosure cannot tell

// pf_CandidateLedger.h: the point check at admission comes before acceptance; the door
// below stays open under it.
inline bool pf_PointAcceptEnabled()
{
    return pf_ContractPointCheck();
}

inline bool pf_PointDiagEnabled()
{
    static const bool enabled = []() -> bool
    {
        const char* const raw = std::getenv("PF_TEST_POINT_TRACE");
        return (raw != nullptr) && (std::string(raw) == "1");
    }();
    return enabled;
}

/**
* A DecompConstraintSet seen through the Osi-shaped interface
* pf_VerifyDensePoint() reads (the the outgoing point check machinery), over the
* model's ACTIVE columns in the original column space (DIP's core model is
* dense: every original column, its own rows).
*/
class pf_ConstraintSetView
{
public:
    pf_ConstraintSetView(const DecompConstraintSet* model, int numOrigCols, double infinity)
        : m_model(model), m_numCols(numOrigCols), m_infinity(infinity)
    {
        if (m_model != nullptr && m_model->M != nullptr)
        {
            if (m_model->M->isColOrdered()) m_byRow.reverseOrderedCopyOf(*m_model->M);
            else m_byRow = *m_model->M;
        }
        m_isInt.assign(static_cast<std::size_t>(m_numCols > 0 ? m_numCols : 0), false);
        if (m_model != nullptr)
        {
            for (std::size_t i = 0; i < m_model->integerVars.size(); i++)
            {
                const int c = m_model->integerVars[i];
                if (c >= 0 && c < m_numCols) m_isInt[static_cast<std::size_t>(c)] = true;
            }
        }
    }
    int getNumCols() const { return m_numCols; }
    int getNumRows() const { return m_byRow.getNumRows(); }
    const double* getColLower() const { return m_model->colLB.data(); }
    const double* getColUpper() const { return m_model->colUB.data(); }
    const double* getRowLower() const { return m_model->rowLB.data(); }
    const double* getRowUpper() const { return m_model->rowUB.data(); }
    const CoinPackedMatrix* getMatrixByRow() const { return &m_byRow; }
    bool isInteger(int j) const { return j >= 0 && j < m_numCols && m_isInt[static_cast<std::size_t>(j)]; }
    double getInfinity() const { return m_infinity; }
    bool usable() const
    {
        return m_model != nullptr && m_model->M != nullptr
            && static_cast<int>(m_model->colLB.size()) >= m_numCols
            && static_cast<int>(m_model->colUB.size()) >= m_numCols
            && static_cast<int>(m_model->rowLB.size()) >= m_byRow.getNumRows()
            && static_cast<int>(m_model->rowUB.size()) >= m_byRow.getNumRows();
    }
private:
    const DecompConstraintSet* m_model;
    int m_numCols;
    double m_infinity;
    CoinPackedMatrix m_byRow;
    std::vector<bool> m_isInt;
};

/**
* The most-violated row of a block or core model for x (dense, original
* space; a SPARSE block model maps its columns through getMapSparseToOrig()),
* named, for the diagnosis. Returns "" when nothing is violated beyond tol.
*/
inline std::string pf_WorstRow(const DecompConstraintSet* model, const double* x, double tol)
{
    if (model == nullptr || model->M == nullptr || x == nullptr) return std::string();
    CoinPackedMatrix byRow;
    if (model->M->isColOrdered()) byRow.reverseOrderedCopyOf(*model->M);
    else byRow = *model->M;
    const std::vector<std::string>& names = model->getRowNames();
    const std::map<int, int>& sparseToOrig = model->getMapSparseToOrig();
    const bool sparse = model->isSparse();
    double worst = 0.0;
    int worstRow = -1;
    double worstAct = 0.0;
    pf_RowExactTally exactRows;   // the rows the exact activity settled, for the record
    for (int r = 0; r < byRow.getNumRows(); r++)
    {
        const CoinShallowPackedVector row = byRow.getVector(r);
        const auto eachTerm = [&](const auto& add)
        {
            for (int k = 0; k < row.getNumElements(); k++)
            {
                int c = row.getIndices()[k];
                if (sparse)
                {
                    const std::map<int, int>::const_iterator it = sparseToOrig.find(c);
                    if (it == sparseToOrig.end()) continue;
                    c = it->second;
                }
                add(row.getElements()[k], x[c]);
            }
        };
        const bool hasLower = r < static_cast<int>(model->rowLB.size()) && model->rowLB[r] > -1.0e20;
        const bool hasUpper = r < static_cast<int>(model->rowUB.size()) && model->rowUB[r] < 1.0e20;
        // the activity's outward enclosure decides where it can, the exact activity where it cannot (pf_RowCheck.h)
        const pf_RowJudgement judged = pf_JudgeRow(eachTerm, hasLower, hasLower ? model->rowLB[r] : 0.0, tol,
                                                   hasUpper, hasUpper ? model->rowUB[r] : 0.0, tol);
        if (judged.settledExactly)
        {
            exactRows.add(judged, ((r < static_cast<int>(names.size())) ? names[static_cast<std::size_t>(r)] : std::string("row"))
                                      + "#" + std::to_string(r), tol);
        }
        const double viol = judged.violated ? judged.residual : 0.0;
        if (viol > worst)
        {
            worst = viol;
            worstRow = r;
            worstAct = judged.settledExactly ? judged.exactActivity : (judged.lowerSide ? judged.high : judged.low);
        }
    }
    exactRows.record("worst_row");
    if (worstRow < 0) return std::string();
    std::ostringstream os;
    os << ((worstRow < static_cast<int>(names.size())) ? names[static_cast<std::size_t>(worstRow)] : std::string("row"))
       << "#" << worstRow << ":activity=" << worstAct
       << ":lb=" << model->rowLB[static_cast<std::size_t>(worstRow)]
       << ":ub=" << model->rowUB[static_cast<std::size_t>(worstRow)]
       << ":violation=" << worst;
    return os.str();
}

#endif  // PF_POINT_ACCEPT_H
