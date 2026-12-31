//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_SpeculationPrng.h -- THE normative definition of the two random streams
// the SF campaign farms and certifies with, stated exactly once.
//
// pf_DecompApp draws the perturbation stream in the master-driven K-exchange
// loop and the certification stream in the sampled policy. Golden values are
// pinned by pf_SpeculationPrng_Tests and CONSUMED BY THE pfe006 HAND
// MATHEMATICS, so that the fixture's predictions and the code cannot drift
// apart -- the fixture's document quotes the numbers these functions actually
// produce, and the unit test asserts those same numbers.
//
// THIS HEADER SUPERSEDES THE MEMO'S PROSE. docs/design/speculative_farming.md
// s3 says the perturbation is drawn "from a SplitMix64 stream seeded by a
// documented mix of (perturbation.seed, subproblemId, roundIndex, k)". The mix
// is DOCUMENTED HERE, byte for byte, because prose that says "a documented mix"
// without writing the mix down is not a definition -- it is a promise that two
// implementations will agree, and two implementations of an undocumented mix
// never do.
//
// WHY DETERMINISM IS THE WHOLE POINT. Every input below is DOCUMENT-CARRIED or
// STRUCTURALLY DETERMINED. No runId, no wall clock, no process id, no address
// and no thread id enters any stream, which is the rule
// speculative_farming.md s3 states as a rule rather than a hope: two runs of
// one document with one seed must farm identically, because a defect that
// depends on a per-run value is a defect nobody can reproduce.
//
// WHY STATELESS, ONE DRAW PER TUPLE. Each function below mixes a FRESH state
// from its tuple and draws exactly once. There is no stream object, no cursor
// and no ordering requirement between calls: the draw for (seed, block, round,
// k) is the same number whether it is computed first, last, on the master, on
// the child, in a unit test, or by hand from this file. A stateful generator
// would make the k = 3 perturbation depend on whether the k = 2 exchange
// happened, and s3 says a block that answered EMPTY at k = 1 exits the round's
// farm -- so the exchanges actually issued vary with the answers received, and
// a cursor would make the perturbation depend on them.
//
// HEADER-ONLY, std types only, no PlasticFog include. It has to be usable from
// the master, from a child, and from a DDS-free unit target that links nothing,
// and it states arithmetic rather than policy: nothing here reads a document,
// consults a capability, or knows what an engine is.
//
// WHAT THIS HEADER IS NOT. It is not a general random-number facility and must
// not become one. Exactly two draws are defined, because exactly two draws are
// specified by the design -- the rule pf_EngineCapabilityFacts.h states about
// its own single capability, applied to this file.

#ifndef PF_SPECULATION_PRNG_H
#define PF_SPECULATION_PRNG_H

#include <cstddef>
#include <cstdint>

//===========================================================================//
// P1 -- THE CORE. SplitMix64, the standard reference constants, written out.
//
//   next(state):
//       state += 0x9E3779B97F4A7C15
//       z      = state
//       z      = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9
//       z      = (z ^ (z >> 27)) * 0x94D049BB133111EB
//       return   z ^ (z >> 31)
//
// All arithmetic is unsigned 64-bit and therefore WRAPPING, which C++ defines
// for unsigned integer types -- there is no undefined behaviour on overflow
// here and none is relied upon.
//
// SplitMix64 rather than something larger because the requirement is a named,
// portable, trivially re-implementable mixing function that anybody can check
// by hand from these five lines. It is not a cryptographic generator and no
// property of this design needs one.
//===========================================================================//

/**
 * Advances `state` one step and returns the mixed output word.
 *
 * `state` is modified. This is the ONLY function in this header that has an
 * effect on its argument; everything below owns a local state and hands it a
 * value the caller never sees.
 */
inline std::uint64_t pf_SplitMix64Next(std::uint64_t& state)
{
    state += UINT64_C(0x9E3779B97F4A7C15);
    std::uint64_t z = state;
    z = (z ^ (z >> 30)) * UINT64_C(0xBF58476D1CE4E5B9);
    z = (z ^ (z >> 27)) * UINT64_C(0x94D049BB133111EB);
    return z ^ (z >> 31);
}

//===========================================================================//
// P2 -- THE TUPLE MIX, exact.
//
//   mix(seed, v1, v2, ... vn):
//       state = seed
//       for each v in the order given:
//           state ^= v
//           state = next(state)         // state ABSORBS v through the full mix
//       the resulting state is the stream state
//
// The output word of each absorbing step BECOMES the state. Absorbing is still
// not drawing: no caller ever sees that word. The step exists so that each
// field is carried through the full avalanche of the mix rather than sitting
// in the low bits of an xor and an increment, which is what makes nearby
// tuples -- (block 2, round 1) and (block 1, round 2), or one round's k = 4
// and the next round's k = 3 -- different states instead of the same one.
//
// THE FIELD ORDERS ARE SET and are part of the definition:
//
//   perturbation stream   (perturbation.seed, subproblemId, roundIndex, k)
//   certification stream  (policy.seed,       subproblemId, roundIndex)
//
// Reordering the fields is a different generator. A change that needs a
// third stream adds a third function with its own stated order; it does not
// reuse one of these with the arguments swapped.
//
// roundIndex and k are ONE-BASED. Round 1 is the first pricing round of the
// run and k = 1 is the TRUE (unperturbed) exchange -- so a perturbation draw is
// only ever asked for with k >= 2 in practice, and the k = 1 draw is defined
// anyway rather than left as a hole, because a definition with a hole in it is
// a definition somebody will fall into.
//
// subproblemId is THE MODULE ID AS THE DOCUMENT STATES IT, cast to uint64_t --
// the service id the binding's placement names, not a runtime-assigned index.
// A runtime index would be a per-run value and would break the determinism rule
// above the moment placements were resolved in a different order.
//===========================================================================//

/**
 * Absorbs one field into `state` and advances it one step: the body of the
 * mix loop of P2, factored out so the two stream functions below cannot spell
 * it differently.
 */
inline void pf_SpeculationAbsorb(std::uint64_t& state, std::uint64_t field)
{
    state ^= field;
    state = pf_SplitMix64Next(state);
}

//===========================================================================//
// P3 -- THE DRAWS.
//
//   unitDraw(state) = (next(state) >> 11) * 0x1.0p-53      in [0, 1)
//
// The shift takes the top 53 bits, which is exactly the significand of an IEEE
// 754 double, and the scale is exactly 2^-53, which is a power of two and
// therefore EXACT: the multiply introduces no rounding at all. Every value this
// produces is a multiple of 2^-53 in [0, 1), and 1.0 is unreachable because the
// largest input is (2^53 - 1).
//===========================================================================//

/**
 * Draws one double in [0, 1) from `state`, advancing it.
 */
inline double pf_SplitMix64UnitDraw(std::uint64_t& state)
{
    return static_cast<double>(pf_SplitMix64Next(state) >> 11) * 0x1.0p-53;
}

/**
 * THE PERTURBATION DRAW -- one coefficient multiplier's u, in [-1, 1).
 *
 * speculative_farming.md s3 scales the round's reduced-cost vector coefficient
 * by coefficient as
 *
 *     c'_i = c_i * (1 + epsilon * u_i)      u_i uniform in [-1, 1)
 *
 * and this function is u. The interval is HALF-OPEN at +1 for the same reason
 * unitDraw's is: it is the honest image of a 53-bit uniform word, and pinning
 * it here means the fixture's hand arithmetic and the code agree on the last
 * bit rather than to within "about one".
 *
 * The caller supplies i's index nowhere: this draw is per (block, round, k),
 * and the per-coefficient stream built from it is pf_PerturbationVector's,
 * below, documented in the same way. What is set here is the tuple, the
 * order, and the arithmetic.
 */
inline double pf_PerturbationDraw(std::uint64_t seed,
                                  std::uint64_t subproblemId,
                                  std::uint64_t roundIndex,
                                  std::uint64_t k)
{
    std::uint64_t state = seed;
    pf_SpeculationAbsorb(state, subproblemId);
    pf_SpeculationAbsorb(state, roundIndex);
    pf_SpeculationAbsorb(state, k);
    return 2.0 * pf_SplitMix64UnitDraw(state) - 1.0;
}

//===========================================================================//
// THE PER-COEFFICIENT VECTOR, and why this function exists at all.
//
// DECLARED AS AN ADDITION beyond the letter of P1-P4, with its reason, rather
// than slipped in.
//
// THE PROOF THAT THE SCALAR DRAW ALONE CANNOT FARM. A perturbed exchange is
// supposed to make a DIFFERENT extreme point of the block optimal. If one
// scalar u multiplied every coefficient, the perturbed vector would be
//
//     c'_i = c_i * (1 + epsilon * u)      for every i, one u
//
// which is c scaled by a single factor (1 + epsilon*u). That factor is
// STRICTLY POSITIVE for every legal epsilon (0 < epsilon < 1) and every legal
// u (-1 <= u < 1), and multiplying a linear objective by a positive constant
// does not move its minimiser over any feasible set. Every perturbed exchange
// would return the k = 1 column, every farm would be K solves for one distinct
// column, and `distinct` would equal 1 forever. So the perturbation is
// PER COEFFICIENT or it is nothing.
//
// speculative_farming.md s3 already says this, exactly: u_i is drawn "from a
// SplitMix64 stream SEEDED BY a documented mix of (perturbation.seed,
// subproblemId, roundIndex, k)" -- a STREAM seeded by the mix, not a single
// value. P2's "the mixed state is the stream state" is the same sentence from
// the other side. This function is that stream, read in coefficient order.
//
// THE INDEX ORDER IS PART OF THE DEFINITION: u[0] is the multiplier for the
// child's first interface column, u[1] for its second, and so on, in the
// child's own compiled column order. Two implementations that agreed on the
// mix and disagreed on the order would produce different farms from one
// document, which is the drift this header exists to prevent.
//
// pf_PerturbationDraw(seed, b, r, k) IS u[0] of this vector, by construction --
// the same mix, the same first draw. That is asserted in
// pf_SpeculationPrng_Tests rather than merely stated here.
//===========================================================================//

/**
 * Fills `u[0 .. count-1]` with the perturbation multipliers of ONE exchange:
 * successive draws of the stream seeded by (seed, subproblemId, roundIndex, k),
 * each in [-1, 1).
 *
 * `u` must point at `count` doubles. `count == 0` writes nothing and is legal:
 * a block with no published reduced cost has nothing to perturb.
 */
inline void pf_PerturbationVector(std::uint64_t seed,
                                  std::uint64_t subproblemId,
                                  std::uint64_t roundIndex,
                                  std::uint64_t k,
                                  double* u,
                                  std::size_t count)
{
    std::uint64_t state = seed;
    pf_SpeculationAbsorb(state, subproblemId);
    pf_SpeculationAbsorb(state, roundIndex);
    pf_SpeculationAbsorb(state, k);
    for (std::size_t i = 0; i < count; ++i)
    {
        u[i] = 2.0 * pf_SplitMix64UnitDraw(state) - 1.0;
    }
}

/**
 * THE CERTIFICATION DRAW -- the Bernoulli variate of the `sampled` policy, in
 * [0, 1).
 *
 * speculative_farming.md s5.1: under mode `sampled` an unproven emptiness claim
 * is certified inline with probability p = sampleRate. The sampled policy certifies inline IFF
 *
 *     pf_CertificationDraw(policy.seed, subproblemId, roundIndex) < sampleRate
 *
 * and the comparison is STRICTLY LESS THAN, stated here rather than left to the
 * call site, because "< p" and "<= p" are different policies at the boundary
 * and the boundary is exactly where a sampled policy gets checked.
 *
 * There is no k: a certification decision is made once per block per round,
 * about the k = 1 reply, which is the only exchange that carries an emptiness
 * claim at all (speculative_farming.md s3).
 */
inline double pf_CertificationDraw(std::uint64_t seed,
                                   std::uint64_t subproblemId,
                                   std::uint64_t roundIndex)
{
    std::uint64_t state = seed;
    pf_SpeculationAbsorb(state, subproblemId);
    pf_SpeculationAbsorb(state, roundIndex);
    return pf_SplitMix64UnitDraw(state);
}

#endif   // PF_SPECULATION_PRNG_H
