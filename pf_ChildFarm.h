//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_ChildFarm.h -- a CHILD-SIDE speculative farm,
// behind one environment variable, stated exactly once.
//
// A TEST HOOK. It measures one question that
// docs/design/speculative_farming.md s3 answers by design rather than by
// measurement: the farm is MASTER-DRIVEN, so a farm of K costs K-1 EXTRA
// MESSAGE ROUND TRIPS per round, and the SF campaign measured that on one host
// those round trips cost more than the rounds they save. A child that solves
// all K variants itself needs ONE exchange per round. This header holds the
// gate and the wire words that let both halves agree on it; nothing here is
// reached on a run that does not set the variable.
//
// THE GATE RULE, which the farm rests on:
//
//     PF_TEST_CHILD_FARM=1, read by the master AND by every child. With the
//     variable unset or set to anything else, every code path is exactly
//     today's: the master publishes exchanges k = 2..K as it always has, the
//     child answers one request with one reply, and no option, no reply and no
//     record below exists.
//
// The gate is read ONCE per process, into a function-local static, for the
// reason pf_DecompApp::subprobReplyTimeoutSeconds() reads its own knob once:
// a getenv on a pricing path is a per-round cost and a per-round chance for two
// rounds of one run to disagree about what the run is doing.
//
// THE WIRE WORDS. The farm's settings travel to the child as OPTIONS OF THE
// REQUEST'S cmd_SOLVE COMMAND -- the carrier pf_ClaimStamp.h already uses for
// alpha_b and the master's RedCostEpsilon, for the reasons stated there: the
// field exists on every REDUCED_COSTS sample, the listener copies it through,
// it carries a double exactly as text, and it cannot be confused with a price
// (a price is an entry of the request's `prices` list, never a command option).
// Messenger.idl is untouched by the farm, as it must be: it is
// byte-frozen for every live struct.
//
// The child's EXTRA replies travel back over the reply topic the k = 1 reply
// uses, each naming its k as an option of the reply's cmd_UTILIZE -- the one
// command a reply already carries (it names the reply's campaign). So an extra
// reply is distinguishable from the k = 1 reply by inspection, on a field that
// already exists, and a master that is not farming child-side (gate off) never
// looks at it.
//
// WHAT IS NOT EQUIVALENT, said out loud. The master perturbs the block's
// MODEL-COLUMN vector and then applies the publish rule's nonzero filter
// (speculative_farming.md s3.1). A child receives only the FILTERED entries, so
// a child-side perturbation is applied over the received entries in order and
// is a DIFFERENT function of the same seed. The columns a child-side farm
// proposes can therefore differ from the master-driven farm's, which is why the
// record reports both round counts side by side instead of asserting they
// match. The stream is the same stream -- pf_SpeculationPrng.h's
// pf_PerturbationVector, the same tuple and the same order -- so one document
// still farms identically on two runs.

#ifndef PF_CHILD_FARM_H
#define PF_CHILD_FARM_H

#include <cstdlib>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

/**
* THE GATE: true iff PF_TEST_CHILD_FARM is exactly "1" in this process's
* environment. Read once per process.
*/
inline bool pf_ChildFarmEnabled()
{
    static const bool enabled = []() -> bool
    {
        const char* const raw = std::getenv("PF_TEST_CHILD_FARM");
        return (raw != nullptr) && (std::string(raw) == "1");
    }();
    return enabled;
}

/** The cmd_SOLVE option that carries K, the farm width the document asked for. */
inline const char* const PF_FARM_COLUMNS_OPTION = "pf.child_farm.columns";

/** The cmd_SOLVE option that carries epsilon, the perturbation magnitude. */
inline const char* const PF_FARM_EPSILON_OPTION = "pf.child_farm.epsilon";

/** The cmd_SOLVE option that carries the document-carried perturbation seed. */
inline const char* const PF_FARM_SEED_OPTION = "pf.child_farm.seed";

/** The cmd_SOLVE option that carries the master's own pricing-round ordinal. */
inline const char* const PF_FARM_ROUND_OPTION = "pf.child_farm.round";

/** The cmd_UTILIZE option an EXTRA (k >= 2) reply names its k with. */
inline const char* const PF_FARM_K_OPTION = "pf.child_farm.k";

/**
* What a child knows of the farm the master wants of it this round.
*
* `present` is true only when the request carried a usable K >= 2 and a
* positive epsilon: a half-stated farm is NO farm, the same refusal
* pfReadFarmSpecs() makes on the master's attributes.
*/
struct pf_FarmRequest
{
    bool               present = false;
    unsigned long      columns = 0UL;      // K
    double             epsilon = 0.0;
    unsigned long long seed    = 0ULL;
    unsigned long long round   = 0ULL;     // the master's m_BatchRound, 1-based
};

/**
* Reads the farm request off ONE command's options (the request's cmd_SOLVE).
* An absent or unparsable field leaves its default, and the result is `present`
* only if K >= 2 and epsilon > 0.
*/
inline pf_FarmRequest pf_ReadFarmRequest(
    const std::vector<std::pair<std::string, std::string>>& options)
{
    pf_FarmRequest read;
    for (std::size_t i = 0; i < options.size(); ++i)
    {
        const std::string& name = options[i].first;
        const std::string& value = options[i].second;
        if (value.empty()) continue;
        std::istringstream parse(value);
        if (name == PF_FARM_COLUMNS_OPTION)      parse >> read.columns;
        else if (name == PF_FARM_EPSILON_OPTION) parse >> read.epsilon;
        else if (name == PF_FARM_SEED_OPTION)    parse >> read.seed;
        else if (name == PF_FARM_ROUND_OPTION)   parse >> read.round;
    }
    read.present = (read.columns >= 2UL) && (read.epsilon > 0.0);
    return read;
}

/**
* The k an extra reply names, off ONE command's options (the reply's
* cmd_UTILIZE), or 0 when it names none -- which is what every k = 1 reply and
* every reply of a run with the gate off does.
*/
inline unsigned long pf_ReadFarmReplyK(
    const std::vector<std::pair<std::string, std::string>>& options)
{
    for (std::size_t i = 0; i < options.size(); ++i)
    {
        if (options[i].first != PF_FARM_K_OPTION) continue;
        unsigned long k = 0UL;
        std::istringstream parse(options[i].second);
        parse >> k;
        return k;
    }
    return 0UL;
}

#endif   // PF_CHILD_FARM_H
