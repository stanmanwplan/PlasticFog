//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// cbcbare33.cpp -- THE BARE TREE, STANDALONE. The same calls, in the same order, that
// pf_OracleMipSolve() makes in pf_OracleMip.cpp at 811b3d4 (a Clp-held model, a fresh CbcModel,
// no cuts or heuristics added, the cap, the allowed gap, cutoff increment 1e-7, allowable gap 1e-9), over an
// MPS file, with a trace of the incumbent and the bound. A tool under tests/, not product code.
//
//   cbcbare33 <file.mps> <cap seconds> <allowed fraction gap> [<trace.tsv>]
//
// One line on stdout, tab separated:
//   file rows cols ints nnz status proven objective bound gap_rel seconds nodes iterations secondary first_s first_obj
// The trace: t_s <TAB> event <TAB> incumbent <TAB> bound <TAB> nodes, one line per incumbent and about one per second.
// The event handler takes no action, so the search is the bare tree's.

#include <coin/CbcEventHandler.hpp>
#include <coin/CbcModel.hpp>
#include <coin/OsiClpSolverInterface.hpp>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace
{
using Clock = std::chrono::steady_clock;

struct TraceState
{
    Clock::time_point t0;
    FILE* f = nullptr;
    double lastPrint = -1.0e9;
    double firstS = -1.0;
    double firstObj = std::nan("");
};

class Trace : public CbcEventHandler
{
public:
    Trace(CbcModel* m, TraceState* st) : CbcEventHandler(m), st_(st) {}
    Trace(const Trace& o) : CbcEventHandler(o), st_(o.st_) {}
    CbcEventHandler* clone() const override { return new Trace(*this); }
    CbcAction event(CbcEvent which) override
    {
        const bool sol = (which == solution || which == heuristicSolution);
        if (!sol && which != treeStatus && which != node) return noAction;
        const double t = std::chrono::duration<double>(Clock::now() - st_->t0).count();
        if (!sol && t - st_->lastPrint < 1.0) return noAction;
        st_->lastPrint = t;
        const double inc = model_->getObjValue();
        if (sol && st_->firstS < 0.0)
        {
            st_->firstS = t;
            st_->firstObj = inc;
        }
        if (st_->f != nullptr)
        {
            std::fprintf(st_->f, "%.3f\t%s\t%.10g\t%.10g\t%d\n", t, sol ? "incumbent" : "tick",
                         model_->bestSolution() != nullptr ? inc : std::nan(""),
                         model_->getBestPossibleObjValue(), model_->getNodeCount());
            std::fflush(st_->f);
        }
        return noAction;
    }

private:
    TraceState* st_;
};
}  // namespace

int main(int argc, char** argv)
{
    if (argc < 4)
    {
        std::fprintf(stderr, "usage: cbcbare33 <file.mps> <cap s> <allowed fraction gap> [<trace.tsv>]\n");
        return 2;
    }
    const double cap = std::atof(argv[2]);
    const double gap = std::atof(argv[3]);
    TraceState st;
    if (argc > 4) st.f = std::fopen(argv[4], "w");

    OsiClpSolverInterface read;
    read.messageHandler()->setLogLevel(0);
    if (read.readMps(argv[1], "") != 0)
    {
        std::fprintf(stderr, "cbcbare33: cannot read %s\n", argv[1]);
        return 3;
    }
    const int nCols = read.getNumCols();
    int ints = 0;
    for (int j = 0; j < nCols; j++) if (read.isInteger(j)) ints++;

    // pf_OracleMipSolve: the same matrix loaded into a fresh Clp-held model, marks set, a fresh tree.
    OsiClpSolverInterface model;
    model.messageHandler()->setLogLevel(0);
    model.loadProblem(*read.getMatrixByCol(), read.getColLower(), read.getColUpper(), read.getObjCoefficients(),
                      read.getRowLower(), read.getRowUpper());
    for (int j = 0; j < nCols; j++) if (read.isInteger(j)) model.setInteger(j);
    CbcModel tree(model);
    tree.setLogLevel(0);
    tree.messageHandler()->setLogLevel(0);
    tree.setUseElapsedTime(true);
    tree.setMaximumSeconds(cap);
    tree.setAllowableFractionGap(gap);
    tree.setCutoffIncrement(1.0e-7);
    tree.setAllowableGap(1.0e-9);
    st.t0 = Clock::now();
    if (st.f != nullptr)
    {
        Trace h(&tree, &st);
        tree.passInEventHandler(&h);
    }
    tree.branchAndBound();
    const double secs = std::chrono::duration<double>(Clock::now() - st.t0).count();

    const bool have = (tree.bestSolution() != nullptr);
    const double obj = have ? tree.getObjValue() : std::nan("");
    const double bound = tree.getBestPossibleObjValue();
    const double rel = have ? (obj - bound) / std::fmax(1.0, std::fabs(obj)) : std::nan("");
    std::string status;
    bool proven = false;
    if (have && tree.isProvenOptimal())
    {
        proven = (tree.secondaryStatus() != 2);
        status = proven ? "optimal" : "feasible_gap";
    }
    else if (have) status = "capped_incumbent";
    else if (tree.isProvenInfeasible()) status = "infeasible";
    else status = tree.isSecondsLimitReached() ? "capped_no_point" : "stopped_no_point";
    std::printf("%s\t%d\t%d\t%d\t%d\t%s\t%d\t%.10f\t%.10f\t%.6e\t%.3f\t%d\t%d\t%d\t%.3f\t%.10g\n",
                argv[1], read.getNumRows(), nCols, ints, read.getNumElements(), status.c_str(), proven ? 1 : 0, obj, bound,
                rel, secs, tree.getNodeCount(), tree.getIterationCount(), tree.secondaryStatus(), st.firstS, st.firstObj);
    if (st.f != nullptr) std::fclose(st.f);
    return 0;
}
