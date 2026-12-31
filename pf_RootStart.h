//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_RootStart.h -- THE ROOT'S START: what the root keeps from one revision to the next, and the rule that decides
// whether the next revision's solve starts from it.
//
// The root keeps three things across revisions and submissions (pf_OracleLP, pf_OraclePlacement.h), under the key
// pf.oracle.root_warm (pf_Config.h):
//   - the fused LP as the seed assembled it (pf_FusedShape): its matrix, column bounds and row sides, before any engine
//     reads it;
//   - its exact engine's object: CLP's solver, which holds its basis, or the HiGHS object (pf_RootHold), which holds its
//     model and its basis;
//   - the point of its last answer, primal and duals (pf_RootHold), which the GPU engine's PDLP is given.
// When a revision's fused LP is assembled it is compared with the one kept (pf_DecideRootStart). The same rows, the same
// columns and the same matrix, entry for entry and bit for bit, make the revision a DATA CHANGE: the column bounds and
// row sides that moved are written into the kept solver in place, by position (pf_PatchFusedLp), the costs are set as
// every campaign sets them, and the solve starts WARM from the last solution's basis (CLP, HiGHS) or point (PDLP). Other
// dimensions, or the same dimensions with any entry of the matrix changed, make it a change of STRUCTURE: what is kept
// is dropped and the solve starts COLD, as a first solve does. A data change that moved nothing -- no column bound, no
// row side, and no cost against the costs the kept answer answers -- is an UNCHANGED revision: no engine runs, and the
// kept answer is carried forward (pf_RootAnswerCarries) through every check a new answer goes through. The record
// PF_ORACLE_START says which and why.
//
// A patched LP is the LP a cold assembly loads, value for value: the arrays the engine reads from the patched solver are
// the arrays it reads from a solver loaded with this revision's (pf_RootWarmStart_Tests).

#ifndef PF_ROOT_START_H
#define PF_ROOT_START_H

#include <memory>
#include <string>
#include <vector>

class CoinPackedMatrix;
class OsiSolverInterface;
class Highs;

/** The fused LP as the seed assembled it: what decides a start. */
struct pf_FusedShape
{
    bool set = false;                 // false: nothing kept
    int rows = 0;
    int cols = 0;
    // the matrix by column, each column's entries in ascending row order: column j's are [start[j], start[j+1])
    std::vector<int> start, index;
    std::vector<double> value;
    std::vector<double> colLower, colUpper, rowLower, rowUpper;
};

/** The shape of an assembled fused LP: `M` in the order it is built, the bounds and sides as they are loaded. */
pf_FusedShape pf_FusedShapeOf(const CoinPackedMatrix& M, const double* colLower, const double* colUpper,
                              const double* rowLower, const double* rowUpper);

/** `si` loaded with the LP `lp` under the objective `objective` (a cold load). */
void pf_LoadFusedLp(OsiSolverInterface& si, const pf_FusedShape& lp, const double* objective);

/** What a revision's solve starts from, and why. */
struct pf_RootStartDecision
{
    bool warm = false;
    std::string why = "first";        // warm: data (the record says unchanged where the answer is carried); cold: first | dimensions | structure
    std::vector<int> movedCols;       // the columns whose bounds the revision moved
    std::vector<int> movedRows;       // the rows whose sides it moved
    double ms = 0.0;                  // the comparison's wall
};

/** The kept LP against this revision's: warm when only bounds and sides differ (or nothing does), cold otherwise. */
pf_RootStartDecision pf_DecideRootStart(const pf_FusedShape& kept, const pf_FusedShape& fresh);

/**
 * A data change written into the solver holding the kept LP: every column's bounds and every row's sides that differ, to
 * the bit, from `fresh`'s are set from it, by position. The solver's own arrays are what is compared, so that it holds
 * `fresh`'s whatever it held. Returns the number of columns and rows written.
 */
long pf_PatchFusedLp(OsiSolverInterface& si, const pf_FusedShape& fresh);

/** The root's engine object and the point of its last answer, kept across revisions (pf_OracleLP). */
struct pf_RootHold
{
    unsigned long lp = 0UL;           // the fused LPs adopted, counted: one more at every adoption (0: none yet)
    unsigned long model = 0UL;        // the kept fused LP's generation: it moves at every cold start (0: none yet)
    std::shared_ptr<Highs> highs;     // HiGHS holding that LP and its basis (pf_OracleEngine.cpp)
    unsigned long highsModel = 0UL;   // the generation it holds
    std::vector<double> costs;        // the objective given to the root's last first solve (the record counts what moved)
    std::vector<double> x, y;         // the last answer's primal by column and duals by row, in CLP's orientation
    unsigned long pointModel = 0UL;   // the generation that answer is of (0: none)
    bool givePoint = false;           // this solve: a GPU engine is given the point (pf.oracle.root_warm=on)
    // why it is not, where givePoint is false: exact (the key names the exact engine alone) | warm_refused | warm_failed
    // (the solve again without the point, after a warm one the check refused or that did not end optimal)
    std::string withheld = "exact";
    bool corruptWarmPoint = false;    // this solve: the test hook moves the warm answer's point before its check
    // THE ANSWER KEPT WHOLE: the point above is the answer of the LP adopted at `answerLp` (0: none) under the costs
    // `answerCosts`, with this objective, given by this engine (after any way back) with this status word; the seed reads
    // it as CLP's solution (`answerClp`) or as an engine's point, and as an inexact engine's (`answerInexact`), which is
    // admitted through the application contract alone
    unsigned long answerLp = 0UL;
    std::vector<double> answerCosts;
    double answerObjective = 0.0;
    std::string answerEngine;
    std::string answerStatus;
    bool answerClp = false;
    bool answerInexact = false;
};

/**
 * AN UNCHANGED REVISION. True where the LP adopted with `start` moved no column bound and no row side against the LP
 * adopted before it (a data change with `movedCols` and `movedRows` empty), the kept answer is that LP's answer (its
 * `answerLp` is the adoption before `hold.lp`, with a primal of `cols` and duals of `rows` entries), and the costs `costs`
 * are, bit for bit, the ones it answers: the root carries that answer forward and no engine solves the revision. False
 * for anything else: the revision is solved.
 */
bool pf_RootAnswerCarries(const pf_RootStartDecision& start, const pf_RootHold& hold, const double* costs, int cols, int rows);

#endif  // PF_ROOT_START_H
