//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_FarmOnPool.h -- four ways to make the speculative
// farm earn its place ON TOP OF the mid column pool, behind four environment
// variables, stated exactly once.
//
// TEST HOOKS FOR ONE QUESTION: WHERE THE CHILD FARM PAYS BESIDE THE POOL.
// Measured on the same depth-4 configuration, the two levers
// ANTI-COMPOSE:
//
//   COMPLETING-A, pool alone (the mid pool rule, K = 1)   122.550 s
//   COMPLETING-A, pool + child-side farm at K = 4         363.175 s  (2.96x)
//
// and why: with the pool the level-2 inner campaigns are already a
// median ~20 rounds, so there is far less left to farm (1 056 912 proposals
// against 2 246 912 without the pool) while EVERY surviving round still pays
// K exchanges instead of one. The farm's cost is per round; its benefit is in
// the rounds it removes; the pool already removed them.
//
// So the four gates below are four ways to spend the farm ONLY where the pool
// is not already paying, each measured against the pool alone:
//
//   PF_TEST_FARM_WHEN_POOL_DRY=1  -- SPEND IT WHERE THE POOL IS DRY. The master
//       asks a block for K variants only on rounds AFTER one in which the pool
//       offered NOTHING ADMISSIBLE for that block; otherwise that block's
//       effective K is 1 for that round. The signal is the pool's own
//       `phase=pool` arithmetic (admitted == 0), recorded per block in each round
//       that asks the pool, at the offer site, and read at the next round's request. It is the LAST ASKED round's,
//       a signal of an earlier round by construction and not by choice: K rides on
//       the k = 1 REQUEST (pf_ChildFarm.h's wire words), which is built and
//       published before this round's pool offer has run.
//
//       THE FIRST ROUND OF A CAMPAIGN DOES NOT FARM, which is the literal
//       reading of "on rounds AFTER one in which the pool offered nothing":
//       round 1 is after no such round, so the flag starts false. That is also
//       the cheap direction -- a mid at depth 4 runs ~1850 inner campaigns, and
//       farming every campaign's first round unconditionally would pay K
//       exchanges 1850 times for a signal nobody has yet.
//
//       WHAT IT MEANS WITH NO POOL: the flag is only ever written at the pool's
//       offer site, so at a master with no pool attached (only a mid keeps one) nothing writes it, it stays
//       false, and this gate means "never farm".
//
//   PF_TEST_FARM_SUPPLIER=<N>     -- SPEND IT AS A SUPPLIER TO THE POOL. A mid
//       farms only in its first N INNER CAMPAIGNS of a submission; after that
//       every block's effective K is 1. The farm's columns do not die with the
//       campaign that found them -- the pool keeps them for the whole
//       submission (pf_MidPool.h) -- so N campaigns of farming SEED the
//       pool and the remaining ~1800 campaigns spend one exchange a round and
//       live off that seed. The ordinal is the mid's own per-submission inner
//       campaign counter, kept on the solver manager beside the pool for the
//       same reason (it has to outlive the per-event pf_DecompApp) and handed
//       to each app as it is built. It is 0 at a root, which initializes one
//       app and runs no inner campaigns, so this gate never bites there.
//
//   PF_TEST_CHILD_FARM_ALIGN=1    -- DO NOT SOLVE WHAT THE MASTER WILL REFUSE.
//       A CAVEAT: the child farms on a WEAKER trigger than the master
//       drains on -- it farms whenever its true answer is a non-empty column,
//       where the master only farms a block whose k = 1 column its alpha_b gate
//       ADMITS -- so at f1_w32 26 % of the perturbed solves were wasted. With
//       this gate the child applies the master's own test first
//       (pf_NoImprovingColumn on the alpha_b and RedCostEpsilon the request
//       already carries, pf_ClaimStamp.h, the same two numbers the round's
//       `at_alpha` field is computed from) and, when its k = 1 column is NOT
//       improving, sends its K - 1 extra replies EMPTY WITHOUT SOLVING.
//
//       WHY EMPTY REPLIES AND NOT NO REPLIES, which is the hazard the drain's count
//       sets: the master's drain takes exactly K - 1 extra replies per farming
//       block and an empty perturbed reply is a NON-PROPOSAL, which is what it
//       has always been to the master. Sending K - 1 empties keeps the count
//       the drain reads EXACT, so the drain can never spend a reply budget
//       waiting for a reply the child decided not to send. The child and the
//       master may still disagree at the boundary -- they compute the same
//       inequality on the same two numbers, but the master recomputes the
//       reduced cost against its own dense vector -- and that disagreement
//       costs a non-proposal rather than a hang.
//
//   PF_TEST_CHILD_FARM_THREADS=<T> -- PAY THE SOLVES IN PARALLEL. The child
//       solves its K - 1 perturbed copies on up to T threads, each thread with
//       ITS OWN engine instance. THE SEAM'S OWN RULE MAKES THE ENGINE HALF
//       FREE: pf_SolverEngine.h's "the ENGINE is the per-solve factory product
//       (created from the registry, stateless, discarded), and the MODEL keeps
//       the lifetime its call site already gave it", and pf_Engine_Highs holds
//       no Highs member at all. What is NOT free is the MODEL: the price
//       child's path re-stamps ONE OsiSymSolverInterface value member
//       (m_OsiSymph) with each solve's objective and runSubproblemSolve()
//       writes a dozen more manager members around it, so two perturbed solves
//       on two threads would stamp one model; each worker therefore stamps its
//       own (pf_SubprobService_Solver_Manager.cpp, one perturbed solve on a worker thread).
//
// THE GATE RULE, which all four rest on: each variable is read
// ONCE per process into a function-local static, for the reason
// pf_ChildFarmEnabled() and pf_MidPoolEnabled() are -- a getenv on a
// pricing path is a per-round cost and a per-round chance for two rounds of one
// run to disagree about what the run is doing -- and with all four unset every
// code path is the pool's own: the effective K of every block is the K its
// document asked for, no flag is written, no ordinal is handed to an app, and
// the child farms on its own trigger with its own serial solves.

#ifndef PF_FARM_ON_POOL_H
#define PF_FARM_ON_POOL_H

#include <cstdlib>
#include <sstream>
#include <string>

/**
* THE POOL-DRY GATE: true iff PF_TEST_FARM_WHEN_POOL_DRY is exactly "1".
* Read once per process.
*/
inline bool pf_FarmWhenPoolDryEnabled()
{
    static const bool enabled = []() -> bool
    {
        const char* const raw = std::getenv("PF_TEST_FARM_WHEN_POOL_DRY");
        return (raw != nullptr) && (std::string(raw) == "1");
    }();
    return enabled;
}

/**
* THE SUPPLIER GATE: N from PF_TEST_FARM_SUPPLIER, or 0 when the variable is
* unset, unparsable or not positive -- and 0 means the gate is OFF, not "farm
* in no campaign". Read once per process.
*/
inline unsigned long long pf_FarmSupplierCampaigns()
{
    static const unsigned long long campaigns = []() -> unsigned long long
    {
        const char* const raw = std::getenv("PF_TEST_FARM_SUPPLIER");
        if (raw == nullptr) return 0ULL;
        unsigned long long parsed = 0ULL;
        std::istringstream parse(raw);
        parse >> parsed;
        return parse ? parsed : 0ULL;
    }();
    return campaigns;
}

/**
* THE ALIGN GATE: true iff PF_TEST_CHILD_FARM_ALIGN is exactly "1".
* Read once per process, in the CHILD.
*/
inline bool pf_ChildFarmAlignEnabled()
{
    static const bool enabled = []() -> bool
    {
        const char* const raw = std::getenv("PF_TEST_CHILD_FARM_ALIGN");
        return (raw != nullptr) && (std::string(raw) == "1");
    }();
    return enabled;
}

/**
* THE THREADS GATE: T from PF_TEST_CHILD_FARM_THREADS, or 0 when unset,
* unparsable or below 2 -- a T of 0 or 1 is the serial farm, which
* is what the gate being off means. Read once per process, in the CHILD.
*/
inline unsigned long pf_ChildFarmThreads()
{
    static const unsigned long threads = []() -> unsigned long
    {
        const char* const raw = std::getenv("PF_TEST_CHILD_FARM_THREADS");
        if (raw == nullptr) return 0UL;
        unsigned long parsed = 0UL;
        std::istringstream parse(raw);
        parse >> parsed;
        if (!parse || parsed < 2UL) return 0UL;
        return parsed;
    }();
    return threads;
}

/**
* Whether ANY farm gate that can change a block's effective K is set. The one
* place the master asks, so a run with both master-side gates unset keeps the
* document's K by one comparison rather than by a map lookup.
*/
inline bool pf_FarmEffectiveKGated()
{
    return pf_FarmWhenPoolDryEnabled() || (pf_FarmSupplierCampaigns() > 0ULL);
}

#endif  // PF_FARM_ON_POOL_H
