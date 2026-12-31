//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_Vocabulary_Tests.cpp -- THE WORDS OF A PUBLISHED ANSWER (pf_Vocabulary.h).
//
// The vocabulary is the product's stable interface. This test holds four
// things equal: the table; the writers (the status text of the envelope's own
// enum, the document's proofStatus as its writer decides it, the words the
// correctness contract's writers concatenate); and the documentation page,
// whose vocabulary table must name every word of the table.
//
//   pf_Vocabulary_Tests [<path to docs/configuration/correctness_contract.md>]

#include "pf_Vocabulary.h"

#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <string>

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

std::set<std::string> wordsOf(const char* kind)
{
    std::set<std::string> words;
    for (const pf_VocabularyWord& w : pf_Vocabulary()) if (std::string(w.kind) == kind) words.insert(w.word);
    return words;
}

void testTable()
{
    std::set<std::string> seen;
    bool complete = true, unique = true;
    for (const pf_VocabularyWord& w : pf_Vocabulary())
    {
        if (std::string(w.kind).empty() || std::string(w.word).empty() || std::string(w.lands).empty()
            || std::string(w.meaning).empty() || std::string(w.rule).empty()) complete = false;
        if (!seen.insert(std::string(w.kind) + "|" + w.word).second) unique = false;
        const std::string lands(w.lands);
        if (lands != "document" && lands != "envelope" && lands != "diagnostic" && lands != "record" && lands != "reply") complete = false;
    }
    check(complete, "every word has a kind, a place it lands, one sentence of meaning and the rule that writes it");
    check(unique, "no word is in the table twice under one kind");
}

void testStatus()
{
    // the envelope's own enum, word for word: nine, and the table names exactly those
    const pf_SolveStatus all[] = {pf_SolveStatus::Unknown, pf_SolveStatus::Optimal, pf_SolveStatus::Feasible, pf_SolveStatus::Infeasible,
                                  pf_SolveStatus::Unbounded, pf_SolveStatus::TimeLimit, pf_SolveStatus::IterationLimit, pf_SolveStatus::Halted,
                                  pf_SolveStatus::Error};
    std::set<std::string> written;
    for (pf_SolveStatus s : all) written.insert(pf_SolveStatusToString(s));
    const std::set<std::string> table = wordsOf("status");
    check(written.size() == 9U, "the status writer has nine words");
    check(written == table, "the table's status words are the writer's, word for word");
    bool roundTrip = true;
    for (const std::string& w : table) if (std::string(pf_SolveStatusToString(pf_SolveStatusFromString(w))) != w) roundTrip = false;
    check(roundTrip, "every status word of the table reads back to itself");
    check(pf_SolveStatusFromString("proven") == pf_SolveStatus::Unknown, "a word that is not a status decodes to unknown");
}

void testProofStatus()
{
    const std::set<std::string> table = wordsOf("proofStatus");
    check(table == std::set<std::string>({"none", "unproven", "proven", "proven_under_contract"}), "the document's proofStatus has four words: none | unproven | proven | proven_under_contract");
    check(std::string(pf_DocumentProofStatusWord(pf_SolveStatus::Optimal, true, false, false, false)) == "proven", "optimal, no unproven node, no contract: proven");
    check(std::string(pf_DocumentProofStatusWord(pf_SolveStatus::Optimal, true, false, false, true)) == "proven_under_contract", "optimal under the application contract: proven_under_contract");
    check(std::string(pf_DocumentProofStatusWord(pf_SolveStatus::Optimal, true, false, true, false)) == "unproven", "optimal with a node that says unproven: unproven");
    check(std::string(pf_DocumentProofStatusWord(pf_SolveStatus::Optimal, true, false, true, true)) == "unproven", "an unproven node withdraws the proof under a contract too");
    for (pf_SolveStatus s : {pf_SolveStatus::Feasible, pf_SolveStatus::TimeLimit, pf_SolveStatus::IterationLimit})
        check(std::string(pf_DocumentProofStatusWord(s, true, false, false, false)) == "unproven", std::string(pf_SolveStatusToString(s)) + ": unproven");
    for (pf_SolveStatus s : {pf_SolveStatus::Unknown, pf_SolveStatus::Infeasible, pf_SolveStatus::Unbounded, pf_SolveStatus::Halted, pf_SolveStatus::Error})
        check(std::string(pf_DocumentProofStatusWord(s, true, false, false, false)) == "none", std::string(pf_SolveStatusToString(s)) + ": none");
    check(std::string(pf_DocumentProofStatusWord(pf_SolveStatus::Optimal, false, false, false, false)) == "none", "no final result: none");
    check(std::string(pf_DocumentProofStatusWord(pf_SolveStatus::Optimal, true, true, false, false)) == "none", "a refusal (NACK): none");
    bool inTable = true;
    for (const char* word : {PF_WORD_PROOF_NONE, PF_WORD_PROOF_UNPROVEN, PF_WORD_PROOF_PROVEN, PF_WORD_PROOF_UNDER_CONTRACT}) if (table.count(word) == 0U) inTable = false;
    check(inTable, "the four words the writer returns are the table's");
    check(wordsOf("proofStatus (per node)") == std::set<std::string>({"proved", "unproven", "not_applicable"}), "the per-node vocabulary is its own: proved | unproven | not_applicable");
}

void testWritersWords()
{
    // the literals the contract's writers concatenate are words of the table
    std::set<std::string> all;
    for (const pf_VocabularyWord& w : pf_Vocabulary()) all.insert(w.word);
    const auto has = [&all](const std::string& word) { return all.count(word) != 0U; };
    check(has(PF_WORD_PROOF_CERTIFIED_MIP) && has(PF_WORD_TRUST_SHIPPED_MODELS), "proof=certified_mip and trust=shipped_models");
    check(has(std::string("probe=<a>/<n>") + PF_WORD_PROBE_AGREE_SUFFIX) && has(std::string(PF_WORD_BOUND_LAGRANGIAN) + "<v>"), "probe=<a>/<n>_agree_at_ustar and bound_lagrangian=<v>");
    check(has(PF_WORD_VALID_BY_CONSTRUCTION) && has(PF_WORD_VALID_BY_EXACT_PRICES) && has(PF_WORD_VALID_IF_SHIPPED_MODELS) && has(PF_WORD_VALID_IF_COPIES),
          "the honest end's four validity words");
    check(has(PF_WORD_BOUND_SOURCE_NONE), "bound_source=none");
    check(has(std::string("window_probe=<a>/<n>") + PF_WORD_WINDOW_PROBE_AGREE_SUFFIX) && has(PF_WORD_WINDOW_CUT) && has(PF_WORD_CUT_WINDOW_TAG),
          "window_probe=<a>/<n>_agree_at_window_duals, pf.window_cut: and ;cut=window");
    check(has(std::string("window_probe=<n>/<n>") + PF_WORD_WINDOW_PROBE_NONE_ABOVE_SUFFIX) && has("window_probe=unformed")
          && has("one_sided=<k>") && has("lp_below_integer=<k>") && has("interval=<k>"),
          "the window probe's words where it vouches for nothing");
    check(has(std::string(PF_WORD_REFUTED_BY_BOUND) + ":<v>") && has(PF_WORD_STATUS_BY_GAP), "refuted_by=bound:<v> and status_by=gap");
    check(has(std::string(PF_WORD_UNKNOWN_BOUND) + "<v>") && has(std::string(PF_WORD_WHY_UNKNOWN) + "<why>"), "unknown_bound=<v> and why_unknown=<why>");
    check(std::string(PF_WORD_PROOF_CERTIFIED_MIP) == "proof=certified_mip" && std::string(PF_WORD_STATUS_BY_GAP) == "status_by=gap"
          && std::string(PF_WORD_REFUTED_BY_BOUND) == "refuted_by=bound" && std::string(PF_WORD_VALID_IF_SHIPPED_MODELS) == "valid_if=shipped_models"
          && std::string(PF_WORD_VALID_BY_CONSTRUCTION) == "valid_by=construction" && std::string(PF_WORD_BOUND_SOURCE_NONE) == "bound_source=none"
          && std::string(PF_WORD_PROOF_UNDER_CONTRACT) == "proven_under_contract"
          && std::string(PF_WORD_WINDOW_PROBE_AGREE_SUFFIX) == "_agree_at_window_duals" && std::string(PF_WORD_WINDOW_CUT) == "pf.window_cut:"
          && std::string(PF_WORD_CUT_WINDOW_TAG) == ";cut=window",
          "the spellings measured rows and fixtures carry are unchanged");
}

void testPage(const std::string& path)
{
    std::ifstream file(path);
    if (!file)
    {
        check(false, "the documentation page is readable: " + path);
        return;
    }
    std::ostringstream text;
    text << file.rdbuf();
    const std::string page = text.str();
    unsigned missing = 0U;
    std::string firstMissing;
    // a ROW of the page's vocabulary table names the word -- | <kind> | `<word>` | -- not merely a mention of it
    // anywhere on the page, where the common words appear in the prose whatever the table holds
    for (const pf_VocabularyWord& w : pf_Vocabulary())
    {
        if (page.find("\n| " + std::string(w.kind) + " | `" + std::string(w.word) + "` |") == std::string::npos)
        {
            missing++;
            if (firstMissing.empty()) firstMissing = w.word;
        }
    }
    check(missing == 0U, "the page's table has a row for every word of the table (" + std::to_string(pf_Vocabulary().size()) + " words"
          + (missing ? "; missing " + std::to_string(missing) + ", first `" + firstMissing + "`" : std::string()) + ")");
}

}  // namespace

int main(int argc, char* argv[])
{
    if (argc > 1 && std::string(argv[1]) == "--table")
    {
        // the page's vocabulary table, generated: | kind | word | where it lands | what it means | the rule that writes it |
        for (const pf_VocabularyWord& w : pf_Vocabulary())
            std::cout << "| " << w.kind << " | `" << w.word << "` | " << w.lands << " | " << w.meaning << " | " << w.rule << " |\n";
        return 0;
    }
    testTable();
    testStatus();
    testProofStatus();
    testWritersWords();
    if (argc > 1) testPage(argv[1]);
    std::cout << "checks=" << g_Checks << " failures=" << g_Failures << "\n";
    return g_Failures == 0 ? 0 : 1;
}
