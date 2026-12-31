//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_Vocabulary.h -- THE WORDS OF A PUBLISHED ANSWER.
//
// The results document's `status`, its `proofStatus`, the proof names and the
// fields the correctness contract (pf_Contract.h) writes are the product's
// stable interface: a word that changes is a change every reader of a result
// carries. They were string literals beside the code that wrote each; this
// file is the ONE table of them -- each word with where it lands, what it
// means in one sentence and the rule that writes it -- and the writers take
// their words from it (the macros below are the literals they concatenate).
// tests/unit/pf_Vocabulary_Tests.cpp holds the table, the writers and the
// documentation page (docs/configuration/correctness_contract.md) equal.
//
// WHERE A WORD LANDS. `document`: a top-level field of the results document
// (results.json). `envelope`: a field of the overall envelope (the document's
// `overall{}`). `diagnostic`: one of the envelope's free-text diagnostics, as
// `;`-separated tags; a diagnostic can be shed under the payload cap, a
// document or envelope field cannot. `record`: a line on a service's own
// stream. `reply`: a child's answer to its parent on the wire.
//
// DDS-free.

#pragma once

#include <string>
#include <vector>

#include "pf_Results_Types.h"   // pf_SolveStatus: the status vocabulary's enum and its text

//---------------------------------------------------------------------------
// The words the correctness contract's writers concatenate.
//---------------------------------------------------------------------------
#define PF_WORD_PROOF_NONE                 "none"
#define PF_WORD_PROOF_UNPROVEN             "unproven"
#define PF_WORD_PROOF_PROVEN               "proven"
#define PF_WORD_PROOF_UNDER_CONTRACT       "proven_under_contract"
#define PF_WORD_PROOF_CERTIFIED_MIP        "proof=certified_mip"
#define PF_WORD_TRUST_SHIPPED_MODELS       "trust=shipped_models"
#define PF_WORD_CONTRACT_SHIPPED_MODELS    "shipped_models"
#define PF_WORD_PROBE_AGREE_SUFFIX         "_agree_at_ustar"
#define PF_WORD_BOUND_LAGRANGIAN           "bound_lagrangian="
#define PF_WORD_VALID_BY_CONSTRUCTION      "valid_by=construction"
#define PF_WORD_VALID_BY_EXACT_PRICES      "valid_by=children_exact_prices"
#define pf_WORD_VALID_BY_CHILD_BOUNDS      "valid_by=children_valid_bounds"
#define PF_WORD_VALID_IF_SHIPPED_MODELS    "valid_if=shipped_models"
#define PF_WORD_VALID_IF_COPIES            "valid_if=copies_are_relaxations"
#define PF_WORD_BOUND_SOURCE_NONE          "bound_source=none"
#define PF_WORD_WINDOW_PROBE_AGREE_SUFFIX  "_agree_at_window_duals"
#define PF_WORD_WINDOW_PROBE_NONE_ABOVE_SUFFIX  "_none_above_at_window_duals"
#define PF_WORD_WINDOW_CUT                 "pf.window_cut:"
#define PF_WORD_CUT_WINDOW_TAG             ";cut=window"
#define PF_WORD_REFUTED_BY_BOUND           "refuted_by=bound"
#define PF_WORD_STATUS_BY_GAP              "status_by=gap"
#define PF_WORD_UNKNOWN_BOUND              "unknown_bound="
#define PF_WORD_WHY_UNKNOWN                "why_unknown="
#define PF_WORD_STAND_IN                   "stand_in="
#define PF_WORD_PAYLOAD_CAP                "payload_cap:"

/** One word of the vocabulary. */
struct pf_VocabularyWord
{
    const char* kind;      // status | proofStatus | proofStatus (per node) | proof name | honest end | field | ledger reason
    const char* word;      // as written
    const char* lands;     // document | envelope | diagnostic | record | reply
    const char* meaning;   // one sentence
    const char* rule;      // the rule that writes it
};

/** THE TABLE. */
inline const std::vector<pf_VocabularyWord>& pf_Vocabulary()
{
    static const std::vector<pf_VocabularyWord> table = {
        // ---- status: the overall envelope's `status`
        {"status", "optimal", "envelope", "The search ended with an incumbent it proved optimal, and no guard below took the word back.",
         "the search's exit, unless a rule downgrades it to `feasible` or `unknown`"},
        {"status", "feasible", "envelope", "There is a checked incumbent and no proof that it is optimal.",
         "the search's exit; or `optimal` taken back: an unguarded decision, an inexact terminal claim, a refused close, the status word obeys the gap, the stand-in"},
        {"status", "infeasible", "envelope", "The problem was proved empty.",
         "the search's exit; withheld (`unknown`) where a point was refused or a phase-I round stayed inexact"},
        {"status", "unbounded", "envelope", "The problem was proved unbounded.", "the search's exit"},
        {"status", "time_limit", "envelope", "A window ended the search; the bound published, if any, is valid and says what it stands on.",
         "the honest end: a budget of kind `window`"},
        {"status", "iteration_limit", "envelope", "A count or a budget other than a window ended the search; the bound published, if any, is valid.",
         "the honest end: any other budget; the pricing-call ceiling"},
        {"status", "halted", "envelope", "A stop command reached the root.", "the stop command"},
        {"status", "error", "envelope", "The run failed; the failure is named in the diagnostics or the service errors.", "a named failure"},
        {"status", "unknown", "envelope", "The search stopped without a conclusion; it carries a valid bound where it holds one and nothing else.",
         "`infeasible` withheld; an incumbent refuted by a valid bound; an end at a limit with neither a checked point nor a bound; an answer the payload cap could not carry with its markers"},
        // ---- proofStatus: the document's top-level word
        {"proofStatus", PF_WORD_PROOF_NONE, "document", "There is no answer that could be a proof: no final result, a refusal, infeasible, unbounded, halted, error or unknown.",
         "the document's writer, from the overall status"},
        {"proofStatus", PF_WORD_PROOF_UNPROVEN, "document", "There is an answer and no proof of it: a limit, an incumbent without a proof, or a node that says `unproven`.",
         "the document's writer: `feasible`, `time_limit`, `iteration_limit`, or `optimal` with an unproven node"},
        {"proofStatus", PF_WORD_PROOF_PROVEN, "document", "The answer is optimal and was proved so by exact pricing, or by a certificate that the live bound closes: every child priced exactly at u* (the complete trust-price round) and L(u*) within the stop tolerance of the certified value, at the root and at every mid below it that certified.",
         "the document's writer: `optimal`, no unproven node, no contract"},
        {"proofStatus", PF_WORD_PROOF_UNDER_CONTRACT, "document", "The answer is optimal and was proved so under every applicable contract term named in `contract`: `app<tol>`, the application contract (the point is feasible to that tolerance on the row's own scale), and/or `shipped_models`, a certificate the live bound does not close (the complete trust-price round did not run, or its L(u*) lies below the certified value by more than the stop tolerance) at the root or at a mid below it. Multiple terms are separated by semicolons and all apply.",
         "the document's writer: `optimal` and the envelope's `contract` is set"},
        // ---- proofStatus of one node (a vocabulary of its own, with its own spelling)
        {"proofStatus (per node)", "proved", "envelope", "That node's own solve ended optimal.", "a node whose binding declared a solver guarantee"},
        {"proofStatus (per node)", "unproven", "envelope", "That node's own solve ended otherwise.", "a node whose binding declared a solver guarantee"},
        {"proofStatus (per node)", "not_applicable", "envelope", "Reserved: no writer.", "none"},
        // ---- proof names
        {"proof name", PF_WORD_PROOF_CERTIFIED_MIP, "diagnostic", "The root's fused MIP certified the answer at round zero: every plan was confirmed by its child and the seeded master's value is the MIP's.",
         "the certificate, after the certificate's gap check"},
        {"proof name", PF_WORD_TRUST_SHIPPED_MODELS, "diagnostic", "The certificate rests on the models the children shipped.", "the withheld proof's bound (every certificate names what it trusts)"},
        {"proof name", "contract=" PF_WORD_CONTRACT_SHIPPED_MODELS, "envelope", "A fused-MIP certificate is not closed by the live bound: the complete trust-price round did not run (not every child was priced exactly at u*, so L(u*) is `none` or rests on a bound), or its L(u*) lies below the certified value by more than the stop tolerance; at the root or at a mid below it that answered `proven_under_contract`: the optimum is proved under the models the children shipped. The document reads `proven_under_contract`.",
         "the certificate, where its live bound does not close it, at any node"},
        {"bound condition", "contract=" PF_WORD_CONTRACT_SHIPPED_MODELS, "reply", "An inexact price reply's lower bound depends on a certificate or child price under shipped_models; the parent retains that condition without strengthening the reply's proof word.",
         "the trust condition on a bound, at every node"},
        {"proof name", PF_WORD_PROOF_UNDER_CONTRACT, "reply", "A mid proved the price it answers under the contract `shipped_models`: its own certificate is not closed by the live bound of a complete trust-price round, or a price it was answered from below was itself under contract. Its parent prices with it as with `proven` and answers under the same contract.",
         "the trust-price round, at every node"},
        {"proof name", "probe=<a>/<n>" PF_WORD_PROBE_AGREE_SUFFIX, "diagnostic", "Of n mid children, a had a shipped model whose minimum at u* agreed with the child's own exact price; the others' comparisons were not formed.",
         "the model probe, where it is on"},
        {"proof name", PF_WORD_BOUND_LAGRANGIAN "<v>", "diagnostic", "L(u*) from every child's exact price at the fused LP's duals: valid whatever was shipped; filed beside a certificate.",
         "the withheld proof's bound"},
        {"proof name", "proof=at-oracle;contract=app<tol>", "diagnostic", "The root closed its campaign in one round under the application contract at that tolerance.",
         "the application contract (the oracle's group's)"},
        {"proof name", "seeds_close=<way>", "diagnostic", "The root's round zero closed on its incumbent's own value and the valid bound, where the close on the master's value did not: `way` names the incumbent, DIP's own (`incumbent`), the exact point the check validated at node 0 (`exact_point`) or the engine's admitted point (`admitted_point`).",
         "the application contract (the oracle's group's)"},
        {"proof name", "engine_fallback=<engine>", "diagnostic", "An inexact engine's point was refused or its solve failed, and the named exact engine answered: the proof word is that engine's, `proven`, with no contract.",
         "the engines' fallback (the oracle's group's)"},
        {"proof name", "mip_engine_fallback=cbc", "diagnostic", "The GPU engine's point for the root's fused MIP was refused, or its solve failed or gave no point, and CBC answered the same model: the word is the one CBC's answer gives.",
         "the root's integer engine (the oracle's group's)"},
        // ---- the honest end
        {"honest end", "window_bound:", "diagnostic", "The bound's validity condition, including a retained shipped-models condition; at a limit also the stop, its kind and the bound's source.", "the window's bound"},
        {"honest end", "source=phase2_round", "diagnostic", "The bound is the best valid bound a phase-II round earned.", "the window's bound: the kept bound"},
        {"honest end", "source=gathered_relaxation", "diagnostic", "The bound is the optimum of the root's fused LP over its own rows and the models its children shipped.", "the window's bound: the gathered source"},
        {"honest end", "source=window_lagrangian", "diagnostic", "The bound uses the children's exact prices or valid lower bounds at that LP's duals: the gathered optimum was withheld by a probe's mismatch.", "the window's probe"},
        {"honest end", "source=relaxation", "diagnostic", "The bound is the LP over the root's rows and its document's copies.", "the window's bound: the copies source, under the document's declaration"},
        {"honest end", PF_WORD_VALID_BY_CONSTRUCTION, "diagnostic", "A probe ran at that LP's duals and every mid child's exact price agreed with the model it shipped.", "the window's probe"},
        {"honest end", PF_WORD_VALID_BY_EXACT_PRICES, "diagnostic", "The bound is valid for any multipliers, whatever was shipped.", "the window's probe, on a mismatch"},
        {"honest end", pf_WORD_VALID_BY_CHILD_BOUNDS, "diagnostic", "The bound uses at least one valid child lower bound instead of an exact minimum and is valid for any multipliers.", "the window's probe, on a mismatch"},
        {"honest end", PF_WORD_VALID_IF_SHIPPED_MODELS, "diagnostic", "The bound is a relaxation of the document IF the models the children shipped are their own: no probe vouches for it.", "the wording"},
        {"honest end", PF_WORD_VALID_IF_COPIES, "diagnostic", "The bound is valid IF the document's copies are relaxations, as the document declared.", "the copies source"},
        {"honest end", PF_WORD_BOUND_SOURCE_NONE, "diagnostic", "No bound is published: nothing stands behind one; `why=` says what was missing.", "the end with no bound source"},
        {"honest end", "window_probe=<a>/<n>" PF_WORD_WINDOW_PROBE_AGREE_SUFFIX, "diagnostic", "At the window's end, of n mid children a had an exact price at the gathered LP's duals that agreed with the model each shipped.", "the window's probe"},
        {"honest end", "window_probe=<n>/<n>" PF_WORD_WINDOW_PROBE_NONE_ABOVE_SUFFIX, "diagnostic", "At the window's end no shipped minimum lay above its child's price at the gathered LP's duals, and at least one of the n comparisons vouches for nothing (`one_sided=`, `interval=`): the bound keeps `valid_if=shipped_models`.", "the window's probe"},
        {"honest end", "one_sided=<k>", "diagnostic", "At the window's end k comparisons set a shipped LP model against its child's integer price: the shipped minimum may lie below the child's, never above it.", "the window's probe"},
        {"honest end", "lp_below_integer=<k>", "diagnostic", "In k of the one-sided comparisons the shipped LP's minimum did lie below its child's integer price.", "the window's probe"},
        {"honest end", "window_probe=unformed", "diagnostic", "At the window's end the probe formed no verdict (a comparison was missing): it vouches for nothing and the bound keeps `valid_if=shipped_models`.", "the window's probe"},
        {"honest end", "interval=<k>", "diagnostic", "At the window's end k mid children's prices at the gathered LP's duals were intervals (a bound and a feasible value), not exact minima: no shipped minimum lay outside them, and the probe vouches for nothing.",
         "the window's probe"},
        {"honest end", PF_WORD_WINDOW_CUT, "diagnostic", "The root's window or budget had fired and a round left a block with no column: no further round is priced and the campaign ends as a limit ends it.", "the window's bound"},
        {"honest end", PF_WORD_CUT_WINDOW_TAG, "reply", "The window of the mid that sent this reply ended the campaign behind it.", "the window's bound"},
        // ---- fields this group writes
        {"field", PF_WORD_REFUTED_BY_BOUND ":<v>", "diagnostic", "A valid bound formed from the children's own exact prices stands above the incumbent by more than the stop tolerance: the incumbent is not published.", "the refutation guard"},
        {"field", PF_WORD_STATUS_BY_GAP, "diagnostic", "`optimal` was taken back because the objective lies above the envelope's own bound by more than the stop tolerance.", "the status word obeys the gap"},
        {"field", PF_WORD_UNKNOWN_BOUND "<v>", "diagnostic", "The valid bound an `unknown` carries in bestBound, with `source=` and `why_unknown=`; `none` where it holds none.", "an unknown carries its valid bound"},
        {"field", PF_WORD_WHY_UNKNOWN "<why>", "diagnostic", "Why the status is `unknown`: points_refused, unguarded_phase1, bound_refutes, no_bound_source or payload_cap.", "an unknown carries its valid bound; the payload cap"},
        {"field", PF_WORD_PAYLOAD_CAP, "diagnostic", "The answer did not fit under the payload cap with its word, its bound and their markers, and was published as `unknown` with no bound: the cap, the size the envelope had and what was withheld.", "the payload cap"},
        {"field", "contract", "envelope", "The applicable contract terms an optimum was proved under: `app<tol>` (the application contract) and/or `shipped_models` (a certificate the live bound of a complete trust-price round does not close, at the root or at a mid below it); multiple terms are separated by semicolons and all apply; also a top-level field of the document beside `proven_under_contract`.", "the application contract (the oracle's group's); the certificate"},
        {"field", "point_contract=", "diagnostic", "The published point against the contract: its worst residual and how many rows and bounds lie beyond the strict scale and beyond the contract's.", "the application contract (the oracle's group's)"},
        {"field", "cert_gap_refused:", "diagnostic", "A certificate was withheld: the seeded master's value is not the fused MIP's.", "the certificate's gap check"},
        {"field", "copy_row_refused=<n>", "diagnostic", "That many points were refused on an armed copy row, whatever the child said.", "the copy-row rule"},
        {"field", "model_probe:", "diagnostic", "What the probe compared at this root, and the first mismatch if any (`model_mismatch@<child>`).", "the model probe"},
        {"field", "fault=<kind>@<service>", "diagnostic", "The run was made under a test hook.", "the test hooks"},
        {"field", "stand_in=<service>[,...]", "diagnostic", "A master priced each of these services' blocks on its own copy of it, in the service's place: the answer is the document's with those copies, never optimal, and the bound beside it is one that stood before the first of them.",
         "the stand-in"},
        // ---- the ledger's reasons (a mid's answer to a candidate's confirmation)
        {"ledger reason", "why=not_in_replied_hull", "reply", "The candidate's part is not a mix of the points this mid replied with, at the row tolerance on the part's scale.", "the point check, a mid child's side; the least-deviation reading"},
        {"ledger reason", "why=unknown_names", "reply", "The part names a column this mid does not hold.", "the point check, a mid child's side"},
        {"ledger reason", "why=no_model", "reply", "This mid has no model to check the part against.", "the point check, a mid child's side"},
        {"ledger reason", "declined;stale;rev=<n>", "reply", "The question is about a model revision this child no longer holds.", "the revision stamp"},
    };
    return table;
}

/** THE CONTRACT AN OPTIMUM IS PROVED UNDER -- the envelope's `contract`, which the document's proofStatus follows.
 *  appContract: `app<tol>` where the campaign's seed is admitted under the application contract, else empty.
 *  certifiedMip: the answer is a fused-MIP certificate. liveBoundCloses: beside that certificate every child is
 *  priced exactly at u*, L(u*) is formed, and it closes the certificate within the stop tolerance
 *  (pf_LiveBoundCloses, pf_Contract.h). aPriceBelowUnderContract: a mid below answered a price of this
 *  campaign `proven_under_contract`. Applicable terms are separated by semicolons and all apply.
 *  Empty: no contract -- the strict word, `proven`. */
inline std::string pf_EnvelopeContractWord(const std::string& appContract, bool certifiedMip, bool liveBoundCloses,
                                           bool aPriceBelowUnderContract)
{
    const bool shippedModels = (certifiedMip && !liveBoundCloses) || aPriceBelowUnderContract;
    if (!shippedModels) return appContract;
    const std::string modelContract(PF_WORD_CONTRACT_SHIPPED_MODELS);
    if (appContract.empty()) return modelContract;
    // every applicable term is named: the application contract and the shipped models, once each
    std::size_t at = 0U;
    while (at <= appContract.size())
    {
        const std::size_t end = appContract.find(';', at);
        const std::size_t length = (end == std::string::npos ? appContract.size() : end) - at;
        if (appContract.compare(at, length, modelContract) == 0) return appContract;
        if (end == std::string::npos) break;
        at = end + 1U;
    }
    return appContract + ";" + modelContract;
}

/** THE WORD A MID ANSWERS ITS PARENT WITH FOR A PRICE IT PROVED: `proven` where the proof stands on its own, and
 *  `proven_under_contract` where it stands under the contract `shipped_models` -- the mid's own certificate is not
 *  closed by the live bound of a complete trust-price round, or a price it is answered from below is under contract.
 *  An inexact reply carrying a bound retains that condition as `;contract=shipped_models`; the inexact word,
 *  its bound and any other tags retain their meanings. */
inline std::string pf_MidUpwardProofWord(const std::string& word, bool certifiedMip, bool liveBoundCloses,
                                         bool aPriceBelowUnderContract)
{
    const std::string proven(PF_WORD_PROOF_PROVEN);
    const bool isProven = (word == proven) || (word.compare(0, proven.size() + 1U, proven + ";") == 0);
    if (!((certifiedMip && !liveBoundCloses) || aPriceBelowUnderContract)) return word;
    if (isProven) return std::string(PF_WORD_PROOF_UNDER_CONTRACT) + word.substr(proven.size());
    const std::string pf_ContractTag = ";contract=" PF_WORD_CONTRACT_SHIPPED_MODELS;
    const std::string pf_Under(PF_WORD_PROOF_UNDER_CONTRACT);
    if (word == pf_Under || word.compare(0, pf_Under.size() + 1U, pf_Under + ";") == 0) return word;
    if (word.find(";lb=") == std::string::npos || word.find(pf_ContractTag) != std::string::npos) return word;
    return word + pf_ContractTag;
}

/** A CHILD'S WORD AS ITS PARENT READS IT. A price answered `proven_under_contract` is read as `proven` under its
 *  named condition. A bound's `;contract=shipped_models` clause is consumed without changing an inexact word.
 *  True tells the parent to retain the condition on every bound or proof it derives from that reply. */
inline bool pf_TakeUnderContractWord(std::string& word)
{
    bool pf_Conditional = false;
    const std::string pf_ContractTag = ";contract=" PF_WORD_CONTRACT_SHIPPED_MODELS;
    const std::string::size_type pf_At = word.find(pf_ContractTag);
    if (pf_At != std::string::npos
        && (pf_At + pf_ContractTag.size() == word.size() || word[pf_At + pf_ContractTag.size()] == ';'))
    {
        word.erase(pf_At, pf_ContractTag.size());
        pf_Conditional = true;
    }
    const std::string under(PF_WORD_PROOF_UNDER_CONTRACT);
    if (word.compare(0, under.size(), under) != 0) return pf_Conditional;
    if (word.size() > under.size() && word[under.size()] != ';') return pf_Conditional;
    word = std::string(PF_WORD_PROOF_PROVEN) + word.substr(under.size());
    return true;
}

/** THE DOCUMENT'S proofStatus, as its writer decides it. */
inline const char* pf_DocumentProofStatusWord(pf_SolveStatus status, bool gotFinal, bool nacked, bool anyNodeUnproven, bool underContract)
{
    if (!gotFinal || nacked) return PF_WORD_PROOF_NONE;
    switch (status)
    {
    case pf_SolveStatus::Optimal:
        if (anyNodeUnproven) return PF_WORD_PROOF_UNPROVEN;
        return underContract ? PF_WORD_PROOF_UNDER_CONTRACT : PF_WORD_PROOF_PROVEN;
    case pf_SolveStatus::Feasible:
    case pf_SolveStatus::TimeLimit:
    case pf_SolveStatus::IterationLimit:
        return PF_WORD_PROOF_UNPROVEN;
    default:
        return PF_WORD_PROOF_NONE;
    }
}
