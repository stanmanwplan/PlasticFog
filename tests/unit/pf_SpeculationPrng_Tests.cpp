//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_SpeculationPrng_Tests -- THE GOLDEN VALUES of the two SF random streams.
//
// WHY THIS TARGET EXISTS, in one sentence:
//
//   THE pfe006 HAND MATHEMATICS QUOTES THE NUMBERS THESE FUNCTIONS PRODUCE, AND
//   THIS FILE ASSERTS THOSE SAME NUMBERS, SO THE FIXTURE'S PREDICTIONS AND THE
//   CODE CANNOT DRIFT APART.
//
// tests/fixtures/pfe006/README.md states, as pinned design values, which
// perturbed exchange makes a different extreme point of the pricing child
// optimal, and which of the early child's interior emptiness claims a sampled
// policy certifies. Both statements are arithmetic over the outputs below. If a
// later pass changed a constant, a shift, a field order or the direction of the
// mix, this target would fail on the exact tuples the fixture consumes -- not
// on some abstract stream nobody reads.
//
// The values are printed at 17 significant digits, which is the shortest
// precision at which every IEEE 754 double round-trips, so a reader can compare
// a printed line with the README without trusting either.
//
// THE COMPARISONS ARE EXACT (==) ON PURPOSE. These are not measurements with an
// error bar: SplitMix64 is integer arithmetic and the scale 2^-53 is a power of
// two, so every value below is reproducible bit for bit on any conforming
// implementation. A tolerance here would hide exactly the drift the target
// exists to catch.

#include "pf_SpeculationPrng.h"

#include <cstdint>
#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

namespace
{

int g_Checks = 0;
int g_Failures = 0;

void check(bool condition, const std::string& what)
{
    g_Checks++;
    if (!condition)
    {
        g_Failures++;
        std::cout << "FAIL  " << what << "\n";
    }
    else
    {
        std::cout << "ok    " << what << "\n";
    }
}

std::string exact(double v)
{
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, "%.17g", v);
    return std::string(buffer);
}

// Asserts one golden and PRINTS it, so the run's stdout is the table the
// report and the README quote.
void golden(const std::string& call, double actual, double expected)
{
    std::cout << "      " << call << " = " << exact(actual) << "\n";
    check(actual == expected, call + " == " + exact(expected));
}

//==========================================================================
// 1 -- THE CORE. The published SplitMix64 reference sequence from state 0.
//==========================================================================

void testTheCoreIsSplitMix64()
{
    std::cout << "\n-- P1: the SplitMix64 core, against the published reference --\n";

    // These three words are the reference output of SplitMix64 seeded with 0,
    // and they are here rather than a self-consistency check because a
    // self-consistent generator with a mistyped constant is still
    // self-consistent. The first is 0xE220A8397B1DCDAF.
    std::uint64_t state = 0;
    const std::uint64_t w1 = pf_SplitMix64Next(state);
    const std::uint64_t w2 = pf_SplitMix64Next(state);
    const std::uint64_t w3 = pf_SplitMix64Next(state);
    std::cout << "      words from state 0: " << w1 << " " << w2 << " " << w3 << "\n";
    check(w1 == UINT64_C(16294208416658607535), "SplitMix64(0) word 1 is the reference value");
    check(w1 == UINT64_C(0xE220A8397B1DCDAF), "SplitMix64(0) word 1 is 0xE220A8397B1DCDAF");
    check(w2 == UINT64_C(7960286522194355700), "SplitMix64(0) word 2 is the reference value");
    check(w3 == UINT64_C(487617019471545679), "SplitMix64(0) word 3 is the reference value");

    // The state is CARRIED, not restarted: three calls give three words.
    check(w1 != w2 && w2 != w3, "the core advances its state");
}

//==========================================================================
// 2 -- THE GOLDEN VALUES. Every tuple the pfe006 hand mathematics consumes.
//==========================================================================

// The pfe006 pinned design values, quoted here so this file and the fixture
// name the same numbers. PFE006_POLICY_SEED is the policy.seed the two sampled
// documents carry, the documents whose draws the fixture's hand mathematics
// consumes.
const std::uint64_t PFE006_PERTURBATION_SEED = 20260815;
const std::uint64_t PFE006_POLICY_SEED = 20260916;
const std::uint64_t PFE006_CHILD_A = 10058;   // the EARLY child
const std::uint64_t PFE006_CHILD_B = 10048;   // the LATE child

void testPerturbationGoldens()
{
    std::cout << "\n-- P5: pf_PerturbationDraw goldens (the tuples pfe006 consumes) --\n";

    // Round 3 is pfe006's FIRST PHASE-II ROUND, the first round at which a
    // farm can move an argmin: rounds 1 and 2 are DIP's phase-I pricing rounds,
    // whose published vectors are the zero vector and the usage vector, and the
    // minimum entry of each is exactly zero, so no multiplicative perturbation
    // can move it. See the README.
    golden("pf_PerturbationDraw(20260815, 10048, 3, 2)",
           pf_PerturbationDraw(PFE006_PERTURBATION_SEED, PFE006_CHILD_B, 3, 2),
           0.68474582143757545);
    golden("pf_PerturbationDraw(20260815, 10048, 3, 3)",
           pf_PerturbationDraw(PFE006_PERTURBATION_SEED, PFE006_CHILD_B, 3, 3),
           0.029985240370940192);
    golden("pf_PerturbationDraw(20260815, 10048, 3, 4)",
           pf_PerturbationDraw(PFE006_PERTURBATION_SEED, PFE006_CHILD_B, 3, 4),
           -0.72302106924680642);

    golden("pf_PerturbationDraw(20260815, 10058, 3, 2)",
           pf_PerturbationDraw(PFE006_PERTURBATION_SEED, PFE006_CHILD_A, 3, 2),
           -0.29465362057287314);
    golden("pf_PerturbationDraw(20260815, 10058, 3, 3)",
           pf_PerturbationDraw(PFE006_PERTURBATION_SEED, PFE006_CHILD_A, 3, 3),
           0.82465363016114268);
    golden("pf_PerturbationDraw(20260815, 10058, 3, 4)",
           pf_PerturbationDraw(PFE006_PERTURBATION_SEED, PFE006_CHILD_A, 3, 4),
           0.81277733425219334);

    // The all-zero tuple, pinned because 0 is the schema default for both seeds
    // and a default that nobody pinned is a default nobody would notice moving.
    golden("pf_PerturbationDraw(0, 0, 1, 1)",
           pf_PerturbationDraw(0, 0, 1, 1),
           0.95819570617068872);
}

void testCertificationGoldens()
{
    std::cout << "\n-- P5: pf_CertificationDraw goldens (the tuples pfe006 consumes) --\n";

    // Rounds 4, 5 and 6 are child A's three INTERIOR emptiness claims in the
    // K = 1 trace. With sampleRate 0.5 the pattern is SKIP, CERTIFY, SKIP,
    // and it is these three numbers that make it so.
    golden("pf_CertificationDraw(20260916, 10058, 4)",
           pf_CertificationDraw(PFE006_POLICY_SEED, PFE006_CHILD_A, 4),
           0.87150164279795583);
    golden("pf_CertificationDraw(20260916, 10058, 5)",
           pf_CertificationDraw(PFE006_POLICY_SEED, PFE006_CHILD_A, 5),
           0.042528866282615985);
    golden("pf_CertificationDraw(20260916, 10058, 6)",
           pf_CertificationDraw(PFE006_POLICY_SEED, PFE006_CHILD_A, 6),
           0.56627762073313936);

    // Round 7 is child A's TERMINAL claim. It is pinned too, because the sampled policy's
    // terminal interception must certify it whatever the draw says -- and a
    // test that never named the number could not show that the draw is
    // overridden rather than absent.
    golden("pf_CertificationDraw(20260916, 10058, 7)",
           pf_CertificationDraw(PFE006_POLICY_SEED, PFE006_CHILD_A, 7),
           0.60551957115715138);

    golden("pf_CertificationDraw(20260916, 10048, 7)",
           pf_CertificationDraw(PFE006_POLICY_SEED, PFE006_CHILD_B, 7),
           0.43680814135176171);

    golden("pf_CertificationDraw(0, 0, 1)",
           pf_CertificationDraw(0, 0, 1),
           0.26913031959045408);

    // THE POLICY DECISION THE FIXTURE PINS, asserted as a decision rather than
    // as three loose numbers: "certify inline iff draw < sampleRate".
    const double p = 0.5;
    check(!(pf_CertificationDraw(PFE006_POLICY_SEED, PFE006_CHILD_A, 4) < p),
          "pfe006 round 4 (interior): SKIPPED -- proof debt");
    check(pf_CertificationDraw(PFE006_POLICY_SEED, PFE006_CHILD_A, 5) < p,
          "pfe006 round 5 (interior): CERTIFIED inline");
    check(!(pf_CertificationDraw(PFE006_POLICY_SEED, PFE006_CHILD_A, 6) < p),
          "pfe006 round 6 (interior): SKIPPED -- proof debt");
}

//==========================================================================
// 3 -- THE PER-COEFFICIENT VECTOR, and its agreement with the scalar draw.
//==========================================================================

void testTheVectorAgreesWithTheScalar()
{
    std::cout << "\n-- the vector's first entry IS pf_PerturbationDraw --\n";

    for (std::uint64_t k = 2; k <= 4; ++k)
    {
        double u[6] = {0, 0, 0, 0, 0, 0};
        pf_PerturbationVector(PFE006_PERTURBATION_SEED, PFE006_CHILD_B, 3, k, u, 6);
        check(u[0] == pf_PerturbationDraw(PFE006_PERTURBATION_SEED, PFE006_CHILD_B, 3, k),
              "u[0] == pf_PerturbationDraw for k = " + std::to_string(k));
    }

    // THE VECTOR pfe006's (c) ARGUMENT IS BUILT ON, printed in full. Child B
    // has six interface columns; these are the multipliers of the k = 4
    // exchange of round 3, the exchange that makes b3 optimal where the true
    // vector makes b2 optimal.
    double u4[6];
    pf_PerturbationVector(PFE006_PERTURBATION_SEED, PFE006_CHILD_B, 3, 4, u4, 6);
    const double expected4[6] = {-0.72302106924680642,
                                 -0.59619609402779483,
                                 0.65533141874966061,
                                 -0.60707932709588963,
                                 -0.18439326626498254,
                                 -0.72796107585031011};
    std::cout << "      pf_PerturbationVector(20260815, 10048, 3, 4, u, 6):\n";
    for (int i = 0; i < 6; ++i)
    {
        std::cout << "        u[" << i << "] = " << exact(u4[i]) << "\n";
        check(u4[i] == expected4[i],
              "vector(10048, round 3, k = 4) u[" + std::to_string(i) + "]");
    }

    // A count of zero writes nothing and does not read u.
    pf_PerturbationVector(PFE006_PERTURBATION_SEED, PFE006_CHILD_B, 2, 3, nullptr, 0);
    check(true, "a count of zero is legal and writes nothing");
}

//==========================================================================
// 4 -- THE PROPERTIES. Ranges, statelessness, and field-order sensitivity.
//==========================================================================

void testRangesAndStatelessness()
{
    std::cout << "\n-- P3/P4: ranges, statelessness, order independence --\n";

    bool inRangeP = true;
    bool inRangeC = true;
    for (std::uint64_t block = 10000; block < 10040; ++block)
    {
        for (std::uint64_t r = 1; r <= 8; ++r)
        {
            const double c = pf_CertificationDraw(PFE006_POLICY_SEED, block, r);
            if (!(c >= 0.0 && c < 1.0)) inRangeC = false;
            for (std::uint64_t k = 1; k <= 4; ++k)
            {
                const double u = pf_PerturbationDraw(PFE006_PERTURBATION_SEED, block, r, k);
                if (!(u >= -1.0 && u < 1.0)) inRangeP = false;
            }
        }
    }
    check(inRangeP, "1280 perturbation draws all lie in [-1, 1)");
    check(inRangeC, "320 certification draws all lie in [0, 1)");

    // STATELESS: the same tuple gives the same value however many other tuples
    // were drawn in between, and in whatever order.
    const double first = pf_PerturbationDraw(PFE006_PERTURBATION_SEED, PFE006_CHILD_B, 2, 3);
    (void)pf_PerturbationDraw(7, 7, 7, 7);
    (void)pf_CertificationDraw(9, 9, 9);
    (void)pf_PerturbationDraw(PFE006_PERTURBATION_SEED, PFE006_CHILD_B, 5, 2);
    const double again = pf_PerturbationDraw(PFE006_PERTURBATION_SEED, PFE006_CHILD_B, 2, 3);
    check(first == again, "the draw for one tuple does not depend on what else was drawn");

    // THE FIELD ORDER IS LOAD-BEARING. If subproblemId and roundIndex were
    // absorbed in the other order, these two would be equal.
    check(pf_PerturbationDraw(PFE006_PERTURBATION_SEED, 3, 5, 2) !=
              pf_PerturbationDraw(PFE006_PERTURBATION_SEED, 5, 3, 2),
          "swapping subproblemId and roundIndex changes the draw");
    check(pf_CertificationDraw(PFE006_POLICY_SEED, 3, 5) !=
              pf_CertificationDraw(PFE006_POLICY_SEED, 5, 3),
          "swapping subproblemId and roundIndex changes the certification draw");

    // THE ABSORB'S AVALANCHE IS LOAD-BEARING. If the absorb did not carry each
    // field through the full mix, neighbouring small-integer tuples would be
    // conflated: one round's k = 3 and the round before's k = 4 would be one
    // exchange, and two children's draws six rounds apart would be one draw.
    check(pf_PerturbationDraw(PFE006_PERTURBATION_SEED, PFE006_CHILD_B, 3, 3) !=
              pf_PerturbationDraw(PFE006_PERTURBATION_SEED, PFE006_CHILD_B, 2, 4),
          "(10048, round 3, k = 3) and (10048, round 2, k = 4) are different exchanges");
    check(pf_CertificationDraw(20260816, PFE006_CHILD_A, 8) !=
              pf_CertificationDraw(20260816, PFE006_CHILD_B, 2),
          "(20260816, 10058, round 8) and (20260816, 10048, round 2) are different draws");

    // Different k, different exchange -- otherwise every perturbed exchange of
    // a round would be the same exchange.
    check(pf_PerturbationDraw(PFE006_PERTURBATION_SEED, PFE006_CHILD_B, 2, 2) !=
              pf_PerturbationDraw(PFE006_PERTURBATION_SEED, PFE006_CHILD_B, 2, 3),
          "k = 2 and k = 3 of one round are different exchanges");

    // NO runId, NO clock: the functions take exactly what the document carries.
    // The property is structural (there is no other argument to pass), and it
    // is asserted the only way a test can -- by calling twice.
    check(pf_CertificationDraw(PFE006_POLICY_SEED, PFE006_CHILD_A, 4) ==
              pf_CertificationDraw(PFE006_POLICY_SEED, PFE006_CHILD_A, 4),
          "two calls of one tuple agree: nothing per-run enters the stream");
}

} // namespace

int main()
{
    std::cout << "pf_SpeculationPrng_Tests\n";

    testTheCoreIsSplitMix64();
    testPerturbationGoldens();
    testCertificationGoldens();
    testTheVectorAgreesWithTheScalar();
    testRangesAndStatelessness();

    std::cout << "----\n";
    if (g_Failures != 0)
    {
        std::cout << "FAIL  pf_SpeculationPrng_Tests: " << g_Failures
                  << " of " << g_Checks << " check(s) failed\n";
        return 1;
    }
    std::cout << "PASS  pf_SpeculationPrng_Tests: " << g_Checks << " check(s)\n";
    return 0;
}
