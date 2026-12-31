//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_PoolSelect.h -- SELECT FROM THE POOL
// INSTEAD OF FARMING, behind two environment variables, stated exactly once.
//
// TEST HOOKS FOR ONE QUESTION, the one the farm's own mechanism raises
// against its result.
//
// WHAT IS MEASURED. On STALLED (`d4_c224_n200`) the child-side farm gated on
// a dry pool beats the pool alone 1.68x -- 174.274 s against 292.607 s -- and
// the win is SCHEDULING rather than new columns, on two
// independent grounds: raising the pool's offer cap with NO farm reproduces
// the round cut to within 3 % (0.607x against 0.589x), and every leaf answer is
// a single-column point of a 200-column model, so the block's whole repertoire
// is 200 points, `pool_size` saturates at exactly 200 on every arm, and ten
// campaigns of four-wide farming added ZERO new points.
//
// WHAT FOLLOWS IF THAT IS RIGHT. If the farm's columns were already in the
// pool, the farm's K - 1 extra LEAF SOLVES bought nothing that could not have
// been had by CHOOSING better from the pool. The farm's real contribution
// would then be its SELECTION RULE -- the perturbed objectives pick a
// different vertex than "most negative at the true duals" does -- and that
// rule can be applied to the pool with no child, no exchange and no solve.
//
//   PF_TEST_FARM_POOL_TRACE=1  -- THE OFFLINE MEASUREMENT (D1), read by the MASTER
//       processes. One record per FARM PROPOSAL carrying the block, the round,
//       the exchange k, the point (its support, and for a choose-one leaf the
//       single column index that IS the vertex index), whether the round
//       admitted it, and -- the point of the record -- whether that exact
//       point IS ALREADY IN THE POOL AT THAT MOMENT. The pool question is
//       asked BEFORE the proposal is added to the pool, which is what makes it
//       a temporal identity rather than a tautology: a farmed point is pooled
//       a few lines later, so a record taken after the add would say `yes` for
//       every proposal.
//
//   PF_TEST_POOL_SELECT=<K>[:<seed>]  -- THE LIVE LEVER (D2), read by the
//       MASTER processes. When the pool offers for a block it ALSO scores its
//       points under the farm's own seeded perturbed objectives --
//       pf_PerturbationVector over (seed, the child's service id, the master's
//       round, k) for k = 2..K, epsilon 0.2, the vector applied coefficient by
//       coefficient in the block's own column order, which is
//       pf_DecompApp's farm loop verbatim -- and offers the ARGMIN of each,
//       up to K - 1 distinct extra points. NO EXTRA LEAF SOLVE AND NO EXTRA
//       MESSAGE: the points are already in the pool.
//
//       WHAT IS UNCHANGED, and it is everything that decides correctness.
//       True pricing is untouched: the k = 1 exchange still carries the true
//       vector and still alone decides termination. Admission is at TRUE
//       reduced costs: a selected point is re-verified by pf_VerifyColumn
//       against the round's true dense slice at the block's true alpha_b
//       before any DecompVar is built, exactly as a farmed column is, and
//       DIP's own untouched acceptance test is still the final arbiter. No
//       claim changes, because a pooled point carries no claim -- it is a
//       point of the block's polyhedron and the master computes its cost.
//
//       THE SEED, and why the switch carries one. The farm's seed is
//       DOCUMENT-CARRIED (the speculation block's perturbation.seed), and a
//       document derived at `--columns 1` has no speculation block at all --
//       which is precisely the arm this lever is for. So: the seed is the
//       BLOCK'S OWN FARM SPEC'S seed when the document carries one, so that
//       SELECT + BEST perturbs with exactly the seed its farm perturbs with;
//       otherwise it is the switch's optional second field; otherwise 0. The
//       arms pass the instance's manifest seed, which is the seed perf_run.sh
//       hands `gen_perf.py --derive --perturbation-seed`, so a SELECT-only arm
//       draws the stream its farming twin would have drawn.
//
//       EPSILON IS 0.2, and it is also the value
//       perf_run.sh derives every farming document with (gen_perf.py's
//       `--epsilon` default), so the two arms perturb at one magnitude.
//
// Both gates are read ONCE per process, for pf_DualTrace.h's reason.

#ifndef PF_POOL_SELECT_H
#define PF_POOL_SELECT_H

#include <cstdlib>
#include <sstream>
#include <string>

/**
* THE OFFLINE MEASUREMENT'S GATE (D1): true iff PF_TEST_FARM_POOL_TRACE is exactly
* "1". Read once per process.
*/
inline bool pf_FarmPoolLogEnabled()
{
    static const bool enabled = []() -> bool
    {
        const char* const raw = std::getenv("PF_TEST_FARM_POOL_TRACE");
        return (raw != nullptr) && (std::string(raw) == "1");
    }();
    return enabled;
}

/** The selector's settings, parsed from PF_TEST_POOL_SELECT=<K>[:<seed>]. */
struct pf_PoolSelectSpec
{
    unsigned long      columns = 0UL;    // K; 0 is OFF
    unsigned long long seed    = 0ULL;   // the fallback seed (see the header)
};

/**
* THE SELECTOR'S GATE (D2): K and the fallback seed, or columns = 0 when
* PF_TEST_POOL_SELECT is unset or unreadable. K must be at least 2 -- K = 1 is
* "offer nothing extra", which is the gate being off, so it is read as off
* rather than as a no-op that still runs the loop. Read once per process.
*/
inline pf_PoolSelectSpec pf_PoolSelect()
{
    static const pf_PoolSelectSpec spec = []() -> pf_PoolSelectSpec
    {
        pf_PoolSelectSpec parsed;
        const char* const raw = std::getenv("PF_TEST_POOL_SELECT");
        if (raw == nullptr || *raw == '\0') return parsed;
        const std::string value(raw);
        const std::string::size_type colon = value.find(':');
        const std::string head = (colon == std::string::npos)
            ? value : value.substr(0, colon);
        // the width is a field of digits: a stream reads "-1" into an unsigned width as its largest value, and the
        // selector's loop would run to it
        if (head.empty() || head.find_first_not_of("0123456789") != std::string::npos) return pf_PoolSelectSpec();
        unsigned long columns = 0UL;
        {
            std::istringstream parse(head);
            parse >> columns;
            if (!parse || columns < 2UL) return pf_PoolSelectSpec();
        }
        unsigned long long seed = 0ULL;
        if (colon != std::string::npos && colon + 1U < value.size())
        {
            // the seed is a field of digits too: a value that is not <K>[:<seed>] leaves the selector off
            if (value.find_first_not_of("0123456789", colon + 1U) != std::string::npos) return pf_PoolSelectSpec();
            std::istringstream parse(value.substr(colon + 1U));
            parse >> seed;
            if (!parse) seed = 0ULL;
        }
        parsed.columns = columns;
        parsed.seed = seed;
        return parsed;
    }();
    return spec;
}

/**
* THE SELECTOR'S PERTURBATION MAGNITUDE. 0.2 unless the test hook
* PF_TEST_POOL_SELECT_EPS names another value in (0, 2]; 0.2 is gen_perf.py's
* `--derive --epsilon` default, so a SELECT arm and a farming arm perturb at one
* magnitude, and a second magnitude makes the two arms incomparable, which is
* what this selector is measured by.
*/
inline double pf_PoolSelectEpsilon()
{
    // the selector's SECOND free parameter, which
    // no row sweeps. 0.2 unless PF_TEST_POOL_SELECT_EPS names another value,
    // and 0.2 is gen_perf.py's `--derive --epsilon`
    // default, so with the switch unset a SELECT arm and a farming arm still
    // perturb at exactly one magnitude.
    //
    // THE RANGE IS (0, 2]. A non-positive epsilon is not a perturbation (every
    // perturbed view would be the true one and the selector would offer the
    // argmin it already offers), and above 2 the perturbed objective's sign can
    // flip on a coefficient, which makes the view a different problem rather
    // than a view of this one. Out of range, or unreadable, is 0.2 -- the
    // switch never silently becomes a magnitude nobody asked for.
    static const double epsilon = []() -> double
    {
        const char* const raw = std::getenv("PF_TEST_POOL_SELECT_EPS");
        if (raw == nullptr || *raw == '\0') return 0.2;
        char* end = nullptr;
        const double parsed = std::strtod(raw, &end);
        if (end == raw || (end != nullptr && *end != '\0')) return 0.2;
        if (!(parsed > 0.0) || parsed > 2.0) return 0.2;
        return parsed;
    }();
    return epsilon;
}

#endif // PF_POOL_SELECT_H
