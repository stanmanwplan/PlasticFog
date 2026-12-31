//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_WarmMids.h -- WARM MIDS, behind
// pf.oracle.mid_warm (`auto`: on at an integer node, off at an LP node).
//
// WARM MIDS (pf.oracle.mid_warm).
//
// WHAT IT DOES. A mid builds a FRESH pf_DecompApp per pricing event
// (pf_RmpService_Solver_Manager.cpp, retireDecompApp("inner_campaign") and
// the `new pf_DecompApp` beside it), so every inner campaign re-discovers the
// child columns its predecessors already found. The mid's pool
// (pf_MidPool.h, the mid pool rule) already RETAINS every distinct point
// this mid's children returned in this submission; today it OFFERS at most a
// few of them a round beside the always-made k = 1 call. With this switch on,
// every retained point is SEEDED into each new campaign's master BEFORE its
// first round, through DIP's OWN application hook for initial columns:
//
//     DecompAlgo::initSetup()            DecompAlgo.cpp:296
//       -> DecompAlgo::generateInitVars()  DecompAlgo.cpp:3399
//         -> m_app->generateInitVars()     DecompAlgo.cpp:3423  <- pf_DecompApp
//       -> createMasterProblem(initVars)   DecompAlgo.cpp:325
//
// WHY THIS IS NOT THE PATH pf_MidPool.h FORBIDS. That header's hazard is
// DIP's OWN initial-column strategies (the InitVarsLimit-governed loop that
// answers a remote block from DIP's LOCAL copy -- silent wrong arithmetic).
// InitVarsLimit=0 stays filed (DecompAuto(), pf_MidPricing.cpp), so that loop
// never runs (`nInitVars < limit` is false at limit 0); only the APPLICATION's
// hook runs, and the application hands DIP points its children REALLY
// returned in this submission, each built by the same buildVarForBlock() path
// a pooled reply takes. A point of a block's polyhedron stays a point whatever
// the costs are; the pool is cleared at every model boundary.
//
// WHAT DIP DOES WITH THEM, read from its source: createMasterProblem() appends
// each as a structural column at objective 0 (PHASE I; no duplicate check --
// "TODO: check for duplicates in initVars", so the seed must be distinct,
// which the pool's per-block key set guarantees), then appendVars(initVars)
// puts them in m_vars, which is what addVarsToPool()'s isDuplicate() later
// tests a child's reply against. masterPhaseItoII() later sets each one's
// objective to getOriginalCost(), which buildVarForBlock() computed from THIS
// campaign's injected objective at seeding time.
//
// THE ORDER IS CANONICAL: block index, then the (campaign, round) each point
// is FIRST returned in, then its coordinates (pfPointKey) -- never reply
// arrival -- so a cell run twice seeds the same master in the same order.
//
// THE LEDGER: every seeded point is entered in the campaign's offer ledger
// (pf_DecompApp::m_PoolOffered), so the pool never offers it again in that
// campaign.
//
// REQUIRES the mid pool, which every mid keeps by rule (pf_MidPool.h); the
// RmpService's PF_WARM_MIDS record says both (App_Rmp_Service.cpp).
//
// THE GATE RULE: read once per process; off, pf_DecompApp::generateInitVars()
// calls DIP's own DecompApp::generateInitVars() and nothing else, and no
// record below is written.
//---------------------------------------------------------------------------

#ifndef PF_WARM_MIDS_H
#define PF_WARM_MIDS_H

#include "pf_Oracle.h"   // the keys and the rules this header's readers stand on
#include <cstdlib>
#include <string>

/** THE WARM SEED: the key pf.oracle.mid_warm (pf_Oracle.h), default auto: at a node whose subtree holds an integer column. */
inline bool pf_WarmMidsEnabled() { return pf_OracleMidWarm(); }

/**
* THE PER-CAMPAIGN COUNTERS a warm campaign's app keeps, for the one
* `PF_WARM_MIDS event=campaign` line the solver manager writes when the
* campaign ends. Written only with the gate on.
*/
struct pf_WarmCampaignStats
{
    bool seeded = false;               // generateInitVars() ran the seed
    unsigned long seededTotal = 0UL;   // DecompVars handed to DIP
    std::string seededPerBlock;        // "b:n,b:n,..." in block order
    unsigned long poolPointsTotal = 0UL;  // points the pool held (all blocks)
    unsigned long buildRefused = 0UL;  // pool points buildVarForBlock() declined
    double seedingMs = 0.0;            // wall time of the seed, milliseconds
    unsigned long phase1Rounds = 0UL;  // pricing rounds priced in DIP's PHASE I
    unsigned long pricingRounds = 0UL; // pricing rounds (batch hook calls)
    unsigned long requests = 0UL;      // subproblem requests this campaign SENT
    unsigned long duplicateK1 = 0UL;   // k = 1 replies DIP already held (refused)
    long masterColsStart = -1L;        // master columns at the first pricing round
    long masterColsEnd = -1L;          // ... at the last pricing round
    bool poolFullAny = false;          // some block's pool is at its cap
};

#endif  // PF_WARM_MIDS_H
