//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_Contract_Tests.cpp -- THE CORRECTNESS CONTRACT (pf_Contract.h).
//
// A rule of the contract has no switch and no key: what this test holds is
// that every rule is ON whatever the environment says -- each retired
// variable is set AGAINST its rule before the first read -- that the two
// tolerances are keys with their measured defaults and take a value through
// PF_CONFIG's own parser, that a rule which stands on a path of another group
// follows that path and nothing else, and that every retired variable of the
// group is named once and found when a process still carries it.
//
//   pf_Contract_Tests            the rules and the keys, nothing set: the four
//                                rules that stood on the oracle's paths are in
//                                force (those paths are the oracle's defaults)
//   pf_Contract_Tests --paths    run by ctest with PF_CONFIG placing no master
//                                and naming copies: the two rules that need a
//                                placement and gathered models have nothing to
//                                act on, the other two are in force

#include "pf_Contract.h"
#include "pf_TestFault.h"

#include <cmath>
#include <cstdlib>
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

/** A retired variable's value AGAINST it: unlike its default -- a number moved, a word changed, else 1 -- the value that
 *  would turn its rule off, or move its key, were it read. */
std::string pf_AgainstValue(const pf_ConfigRetired& row)
{
    const std::string fallback = row.defaultValue;
    if (fallback.empty()) return "1";
    char* end = nullptr;
    const double value = std::strtod(fallback.c_str(), &end);
    if (end != fallback.c_str() && *end == '\0') return value == 0.0 ? "1" : "0";
    return fallback + "_against";
}

void testRulesC()
{
    check(pf_ContractPointCheck(), "C: the point check at admission is on (its retired switch set against it in the environment)");
    check(pf_ContractCertGapCheck(), "C: the certificate's gap check is on");
    check(pf_ContractMidRefusedTruncates(), "C: a mid's honest refusal is on");
    check(pf_ContractUnknownCarriesBound(), "C: an unknown carries its valid bound");
    check(pf_ContractRefusedGapUnproven(), "C: a refused close is unproven");
    check(pf_ContractOverrideStopGuard(), "C: the override guard is on");
    check(pf_ContractBoundRefutes(), "C: the refutation guard is on");
    check(pf_ContractStatusObeysGap(), "C: the status word obeys the gap");
    check(pf_ContractLedgerLeastDeviation(), "C: the ledger's least-deviation reading is on");
    check(pf_ContractTerminalClaimNode(), "C: a terminal claim is settled at the node (its retired switch set against it in the environment)");
    check(pf_ContractBudgetEndsNode(), "C: a budget's held rounds end the node");
    check(pf_ContractHeldRoundStop() == 1000L, "C: the held-round detector is 1000 (its retired switch set against it in the environment)");
    check(pf_ContractMipTrust(), "C: a certificate names what it trusts");
    check(pf_ContractCopyRowTol() == 1.0e-6, "the copy row's tolerance is 1e-6 (its retired switch set against it in the environment)");
    check(pf_ContractIntTol() == 1.0e-6, "integrality at the candidate door is 1e-6");
    check(pf_ContractExactClosureEps() == 1.0e-6, "an exact-closure campaign's admission threshold is 1e-6");
}

void testTolerances()
{
    const pf_Config defaults;
    check(defaults.get("pf.contract.row_tol") == "1e-9" && defaults.getDouble("pf.contract.row_tol") == 1.0e-9, "default: pf.contract.row_tol=1e-9");
    check(defaults.get("pf.contract.stop_tol") == "1e-6" && defaults.getDouble("pf.contract.stop_tol") == 1.0e-6, "default: pf.contract.stop_tol=1e-6");
    check(pf_ContractRowTol() == 1.0e-9 && pf_ContractStopTol() == 1.0e-6, "the readers give the defaults in a process given no key");
    check(pf_ContractCandidateRowTolScale() == pf_ContractRowTol(), "the candidate's scale is row_tol where no application contract is in force");
    pf_Config named;
    named.parse("pf.contract.row_tol=1e-8;pf.contract.stop_tol=0.00001");
    check(named.refusals().empty() && named.getDouble("pf.contract.row_tol") == 1.0e-8 && named.getDouble("pf.contract.stop_tol") == 1.0e-5,
          "PF_CONFIG names both tolerances (1e-8, 0.00001)");
    check(named.recordText().find(" cfg.contract.row_tol=1e-8") != std::string::npos && named.recordText().find(" cfg.contract.stop_tol=0.00001") != std::string::npos,
          "the record names both as it was given them");
    pf_Config refused;
    refused.parse("pf.contract.row_tol=tight;pf.contract.stop_tol=0.5;pf.contract.row_tol=-1e-9;pf.contract.stop_tol=1e-6x");
    check(refused.refusals().size() == 4U, "a tolerance that is not a number, or outside its range, is refused by name (4 refusals)");
    check(refused.getDouble("pf.contract.row_tol") == 1.0e-9 && refused.getDouble("pf.contract.stop_tol") == 1.0e-6, "a refused value leaves the default");
    bool sawNotANumber = false, sawOutside = false;
    for (const std::string& r : refused.refusals())
    {
        if (r.find("why=not_a_number") != std::string::npos) sawNotANumber = true;
        if (r.find("why=outside_") != std::string::npos) sawOutside = true;
    }
    check(sawNotANumber && sawOutside, "the refusals say why (not_a_number, outside_<low>_to_<high>)");
}

void testRetired()
{
    const std::vector<std::string> found = pf_Config::retiredFound();
    for (const pf_ConfigRetired& row : pf_ConfigDetail::retired())
    {
        bool named = false;
        for (const std::string& line : found)
        {
            if (line.find(std::string("retired=") + row.variable + " replaced_by=") == 0U) named = true;
        }
        check(named, std::string("retired, refused by name and not read: ") + row.variable);
    }
}

void testKeysH()
{
    const pf_Config defaults;
    check(defaults.get("pf.contract.window_bound_source") == "gathered", "default: pf.contract.window_bound_source=gathered");
    check(defaults.get("pf.contract.copies_are_relaxations") == "0", "default: pf.contract.copies_are_relaxations=0");
    check(defaults.get("pf.contract.model_probe") == "on", "default: pf.contract.model_probe=on");
    check(pf_ContractWindowSourceOf("gathered") == pf_ContractWindowSource::Gathered && pf_ContractWindowSourceOf("copies") == pf_ContractWindowSource::Copies
          && pf_ContractWindowSourceOf("both") == pf_ContractWindowSource::Both && pf_ContractWindowSourceOf("none") == pf_ContractWindowSource::None,
          "the source's four words");
    pf_Config named;
    named.parse("pf.contract.window_bound_source=none;pf.contract.copies_are_relaxations=1;pf.contract.model_probe=off");
    check(named.refusals().empty() && named.get("pf.contract.window_bound_source") == "none" && named.get("pf.contract.copies_are_relaxations") == "1"
          && named.get("pf.contract.model_probe") == "off", "PF_CONFIG names the three keys of section H");
    pf_Config refused;
    refused.parse("pf.contract.window_bound_source=kept;pf.contract.copies_are_relaxations=yes;pf.contract.model_probe=1");
    check(refused.refusals().size() == 3U && refused.get("pf.contract.window_bound_source") == "gathered", "a word a key does not take is refused by name and the default stands");
    check(pf_ContractWindowWording(), "H: an unprobed gathered relaxation is valid_if=shipped_models (its retired switch set against it in the environment)");
    check(pf_ContractWindowProbe(), "H: the window's probe is on where pf.contract.model_probe is on (its retired switch set against it in the environment)");
    check(pf_ContractNoBoundSourceIsUnknown(), "H: an end with no bound source publishes no bound, and `unknown` where there is no incumbent");
    check(!pf_ContractCopiesDeclared(), "H: no document is declared to hold relaxations unless the key says so (its retired switch set against it in the environment)");
}

void testRulesT()
{
    const pf_Config defaults;
    check(defaults.get("pf.contract.model_probe_tol") == "1e-6" && defaults.getDouble("pf.contract.model_probe_tol") == 1.0e-6, "default: pf.contract.model_probe_tol=1e-6");
    check(defaults.get("pf.contract.model_probe_cap_s") == "0", "default: pf.contract.model_probe_cap_s=0 (the oracle's cap at the node)");
    check(pf_ContractModelRevision() && pf_ContractModelRevisionFromDocument(), "T: the revision stamp, from the document's revision (its retired switch set against it in the environment)");
    check(pf_ContractCopyRowRule(), "T: the copy-row rule is on");
    check(pf_ContractModelProbeKey(), "T: the model probe's key is on by default (its retired switch set against it in the environment)");
    check(pf_ContractModelProbeTol() == 1.0e-6 && !pf_ContractModelProbeCapSet(), "T: the probe's tolerance and cap are the keys' (its retired switch set against it, _CAP_S=2 in the environment)");
    check(pf_ContractModelProbeParallel() && pf_ContractProbeFirst() && pf_ContractGatherMarks(), "T: where the probe is on: the comparisons together, the probe before the seed, the integer marks");
    pf_Config named;
    named.parse("pf.contract.model_probe=off;pf.contract.model_probe_tol=1e-7;pf.contract.model_probe_cap_s=2.5");
    check(named.refusals().empty() && named.get("pf.contract.model_probe") == "off" && named.getDouble("pf.contract.model_probe_tol") == 1.0e-7
          && named.getDouble("pf.contract.model_probe_cap_s") == 2.5, "PF_CONFIG names the probe's three keys");
}

void testHooksInert()
{
    // the OLD names are in this process's environment (set against the hooks); the hooks read the new names only
    check(!pf_TestFaultAny() && pf_TestFaultTag() == "none", "the test hooks are inert: no PF_TEST_FAULT_* is set (the retired fault variables are, and are not read)");
    check(!pf_TestFaultModelIs("relax", 1048ULL) && !pf_TestFaultPlanIs("corrupt", 1048ULL) && !pf_TestFaultConfirmIs("lie", 1048ULL),
          "no hook names service 1048 through an old name");
    check(pf_TestFaultAmount() == 1.0 && pf_TestFaultPick() == -1L && pf_TestFaultStaleShip() == 1UL && pf_TestFaultDelayReaderMs() == 0L,
          "the hooks' parameters are at their defaults");
    check(pf_TestFaultMalformed().empty(), "nothing malformed is reported for a hook that is not set");
}

void testRecord()
{
    const std::string record = pf_ContractRecordC();
    check(record.find("contract.point_check=1") != std::string::npos && record.find("contract.terminal_claim=node") != std::string::npos
          && record.find("contract.held_round_stop=1000") != std::string::npos && record.find("contract.override_stop_guard=abs") != std::string::npos,
          "the record names the rules of section C");
    check(record.find("cfg.contract.row_tol=1e-9") != std::string::npos && record.find("cfg.contract.stop_tol=1e-6") != std::string::npos,
          "the record names the two tolerances by their keys");
}

}  // namespace

// THE END'S WORD: one rule for the printed solution block, whatever the path.
void testEndWord()
{
    const auto word = [](const pf_ContractEndFacts& facts) { return std::string(pf_ContractEndWord(facts)); };
    pf_ContractEndFacts f;
    f.searchExit = 0;
    check(word(f) == "Optimal", "the end's word: an optimal exit nothing takes back is Optimal");
    f.standIn = true;
    check(word(f) == "Feasible", "the end's word: over a stand-in an optimal exit is Feasible");
    f = pf_ContractEndFacts(); f.searchExit = 0; f.unguarded = true;
    check(word(f) == "Feasible", "the end's word: an unguarded decision takes Optimal back");
    f = pf_ContractEndFacts(); f.searchExit = 0; f.inexactClaims = true;
    check(word(f) == "Feasible", "the end's word: claims nothing settled take Optimal back");
    f = pf_ContractEndFacts(); f.searchExit = 0; f.bestEffortClaims = true;
    check(word(f) == "Feasible", "the end's word: a best_effort closing claim takes Optimal back");
    f = pf_ContractEndFacts(); f.searchExit = 0; f.gapOpen = true;
    check(word(f) == "Feasible", "the end's word: an open gap takes Optimal back");
    f = pf_ContractEndFacts(); f.searchExit = 0; f.refuted = true;
    check(word(f) == "Unknown", "the end's word: a refuted incumbent is Unknown");
    f = pf_ContractEndFacts(); f.searchExit = 0; f.lostEnded = true;
    check(word(f) == "Failed", "the end's word: a campaign a lost child ended is Failed whatever its search printed");
    f = pf_ContractEndFacts(); f.searchExit = 0; f.budgetEnded = true; f.windowEnded = true;
    check(word(f) == "TimeLimit", "the end's word: the window's end is TimeLimit, never the search's Optimal");
    f.windowEnded = false;
    check(word(f) == "NodeLimit", "the end's word: any other budget's end is NodeLimit");
    f.boundStands = false; f.incumbentStands = false;
    check(word(f) == "Unknown", "the end's word: a limit that left neither a bound nor a checked point is Unknown");
    f.incumbentStands = true;
    check(word(f) == "NodeLimit", "the end's word: a limit with a checked point keeps its word");
    f = pf_ContractEndFacts(); f.searchExit = 5;
    check(word(f) == "Infeasible", "the end's word: an infeasible exit nothing takes back");
    f.refusedPoint = true;
    check(word(f) == "Unknown", "the end's word: infeasible is withheld where a node closed on a refused point");
    f = pf_ContractEndFacts(); f.searchExit = 5; f.unguarded = true;
    check(word(f) == "Unknown", "the end's word: infeasible is withheld after an unguarded decision");
    f = pf_ContractEndFacts(); f.searchExit = 4; f.standIn = true;
    check(word(f) == "Feasible", "the end's word: a feasible exit stays Feasible");
    f = pf_ContractEndFacts(); f.searchExit = 1;
    check(word(f) == "TimeLimit", "the end's word: the search's own time limit");
    f = pf_ContractEndFacts(); f.searchExit = 7;
    check(word(f) == "Failed", "the end's word: the search's own failure");
    f = pf_ContractEndFacts(); f.searchExit = 42;
    check(word(f) == "Unknown", "the end's word: an exit outside the search's words is Unknown");
}

int main(int argc, char* argv[])
{
    const bool paths = (argc > 1 && std::string(argv[1]) == "--paths");
    // every retired variable of the table, set AGAINST its rule or its key, before anything of pf_Contract.h is read
    for (const pf_ConfigRetired& row : pf_ConfigDetail::retired()) ::setenv(row.variable, pf_AgainstValue(row).c_str(), 1);
    if (!paths)
    {
        for (const char* hook : {"PF_TEST_FAULT_MODEL", "PF_TEST_FAULT_PLAN", "PF_TEST_FAULT_CONFIRM", "PF_TEST_FAULT_DELAY_READER_MS",
                                 "PF_TEST_FAULT_AMOUNT", "PF_TEST_FAULT_PICK", "PF_TEST_FAULT_STALE_SHIP"}) ::unsetenv(hook);
        ::unsetenv("PF_CONFIG");
        testRulesC();
        check(pf_ContractReaskExact(), "C: the exact re-ask is in force with nothing set (the inexact guard over honest mids is a rule; its retired switch set against it in the environment)");
        check(pf_ContractRecordC().find("contract.reask_exact=1") != std::string::npos, "the record says so (contract.reask_exact=1)");
        testTolerances();
        testKeysH();
        testRulesT();
        check(pf_ContractModelProbe(), "T: the model probe is in force with nothing set (the models are gathered and the dual step is placed by default)");
        check(pf_ContractRecordT().find("contract.model_probe_in_force=1") != std::string::npos, "the record of section T says so");
        testHooksInert();
        check(pf_ContractWindowBound() && pf_ContractWindowGatheredWanted() && !pf_ContractWindowCopiesWanted() && std::string(pf_ContractWindowSourceName()) == "gathered",
              "H: the window's bound is in force with nothing set and the gathered relaxation stands behind it (the window exit is a rule)");
        check(pf_ContractRecordH().find("contract.window_bound=1 contract.window_source_in_force=gathered") != std::string::npos, "the record of section H says so");
        testRetired();
        testRecord();
    }
    else
    {
        // PF_CONFIG (ctest's): pf.oracle.placement=none; pf.oracle.subtree_model=copy
        testRulesC();
        check(pf_ContractReaskExact(), "C: the exact re-ask is in force whatever the placement (its retired switch set against it in the environment)");
        check(pf_ContractRecordC().find("contract.reask_exact=1") != std::string::npos, "the record says so (contract.reask_exact=1)");
        check(pf_ContractWindowBound(), "H: the window's bound is in force whatever the placement (its retired switch set against it in the environment)");
        check(!pf_ContractWindowGatheredWanted() && !pf_ContractWindowCopiesWanted() && std::string(pf_ContractWindowSourceName()) == "none",
              "H: with pf.oracle.subtree_model=copy no gathered relaxation stands behind the kept bound (the source key still reads gathered)");
        check(pf_ContractRecordH().find("contract.window_bound=1 contract.window_source_in_force=none") != std::string::npos
              && pf_ContractRecordH().find("cfg.contract.window_bound_source=gathered") != std::string::npos, "the record of section H says so");
        check(!pf_ContractModelProbe(), "T: the model probe has nothing to act on where no master is placed and nothing is gathered (its key still reads on)");
        check(pf_ContractRecordT().find("contract.model_probe_in_force=0") != std::string::npos, "the record of section T says so");
        check(pf_TestFaultAny() && pf_TestFaultModelIs("tighten", 1048ULL) && pf_TestFaultTag() == "tighten@1048",
              "a test hook under its own name acts in the service it names (PF_TEST_FAULT_MODEL=tighten@1048; the old its retired switch set against it is not read)");
    }
    testEndWord();
    std::cout << "checks=" << g_Checks << " failures=" << g_Failures << "\n";
    return g_Failures == 0 ? 0 : 1;
}
