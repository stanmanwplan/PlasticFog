//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_LeafGates.h -- the LEAF PROCESS gets its
// own `PF_HOOK_SETTINGS` line.
//
// WHY. `PF_TEST_HIGHS_PERSIST` is the
// first switch read in the LEAF's process, and the gates line
// is composed in the MASTER's (pf_RmpService_Solver_Manager.cpp, the
// `gatesAnnounced` block) out of accessors the leaf's engine does not
// export. So a leaf-side switch would appear on NO gates line anywhere, and a reader
// greping `PF_HOOK_SETTINGS` to ask which hooks a run set could not see
// it at all. There is a second leaf-side switch
// (`PF_TEST_FAULT_REPLY_DELAY_MS`), so the convention would break twice.
//
// THE RULE RESTORED: one grep for `PF_HOOK_SETTINGS` over a run's streams names
// every switch that run set, master-side or leaf-side. The master's line is
// unchanged -- it keeps its own field list and its own condition -- and this
// one is announced on the LEAF's stdout, prefixed `side=leaf`, so the two are
// told apart by inspection rather than by which file they came from.
//
// A PROCESS WITH EVERY LEAF-SIDE GATE OFF PRINTS NOTHING, which is the
// property the gate proof rests on: with every switch unset a run's streams
// carry zero `PF_HOOK_SETTINGS` records.
//
// WHY A HEADER AND NOT TWO LINES IN App_Subprob_Service.cpp. The accessors it
// calls live in five headers; putting the composition here keeps the leaf's
// main() to one call and gives the next leaf-side switch one obvious place to
// be added -- which is the thing that failed last time.

#ifndef PF_LEAF_GATES_H
#define PF_LEAF_GATES_H

#include <sstream>
#include <iostream>

#include "pf_Engine_Highs.h"     // the persistent HiGHS model (PF_TEST_HIGHS_PERSIST)
#include "pf_ChildFarm.h"   // the child-side speculative farm and its wire options
#include "pf_RoundExactness.h"     // a round is exact only when every reply is proven; the unproven fault and the bound trace
#include "pf_FarmOnPool.h"    // the farm on top of the pool: alignment, threads, supplier campaigns, the dry-pool condition
#include "pf_MatchProbes.h"    // the writer's match walk and its probe, recreate and repair hooks
#include "pf_ReplyDelay.h"    // the reply-delay fault: a leaf sleeps before each request's first reply
#include "pf_DensePointCheck.h"    // the dense point check against a sender's own rows, and the infeasible-point fault

/**
* Announce every LEAF-SIDE test hook, once per process, on stdout.
*
* Call it once, early, from the leaf application's main(). Safe to call more
* than once: the static makes every call after the first a no-op.
*/
inline void pf_AnnounceLeafGates()
{
    static bool announced = false;
    if (announced) return;
    announced = true;
    if (!(pf_ChildFarmEnabled()
          || pf_ChildFarmAlignEnabled()
          || pf_ChildFarmThreads() > 0UL
          || pf_ExactRoundEnabled()
          || pf_InjectUnprovenTarget().present
          || pf_MatchAuditEnabled()
          || pf_LeafRefreshSeconds() > 0L
          || pf_HighsPersistEnabled()
          || pf_ReplyDelayMs() > 0L
          || pf_InjectInfeasibleTarget().present
          || pf_VerifyPointEnabled()))
    {
        return;
    }
    {
        std::ostringstream pf_record;
        pf_record.copyfmt(std::cout);
        pf_record << "PF_HOOK_SETTINGS side=leaf"
                  << " child_farm=" << (pf_ChildFarmEnabled() ? 1 : 0)
                  << " child_farm_align=" << (pf_ChildFarmAlignEnabled() ? 1 : 0)
                  << " child_farm_threads=" << pf_ChildFarmThreads()
                  << " exact_round=" << (pf_ExactRoundEnabled() ? 1 : 0)
                  << " inject_unproven=" << (pf_InjectUnprovenTarget().present ? 1 : 0)
                  << " matchaudit=" << (pf_MatchAuditEnabled() ? 1 : 0)
                  << " leaf_refresh=" << pf_LeafRefreshSeconds()
                  // the engine's persistence between solves
                  << " highs_persist=" << (pf_HighsPersistEnabled() ? 1 : 0)
                  // the delay a leaf adds to each reply
                  << " reply_delay_ms=" << pf_ReplyDelayMs()
                  // the injected infeasibility and the point check that detects it, each named on its own
                  << " inject_infeasible=" << (pf_InjectInfeasibleTarget().present ? 1 : 0)
                  << " verify_point=" << (pf_VerifyPointEnabled() ? 1 : 0) << "\n";
        std::cout << pf_record.str();
    }
    std::cout.flush();
}

#endif // PF_LEAF_GATES_H
