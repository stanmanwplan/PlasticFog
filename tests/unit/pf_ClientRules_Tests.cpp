//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
// Rules of the application's side (pf_ClientRules.h, pf_Submit_Flow.h,
// pf_RuntimeTopology.h), each a named test on the functions pf_App's flow
// calls:
//
//   console_absent      a value the envelope marks absent is printed `none`
//   console_degraded    the console's account of degraded blocks says what
//                       the entries say, never that every block is priced
//                       locally
//   variable_filter     a declared name keeps the solver's abbreviation of it
//   data_record         a data record does not fail a node's run state
//   updated_placement   after an update, an explicit placement is the
//                       definition's, in the modules and in the snapshot
//   command_all         a command to every node passes over a block priced
//                       in its master's process
//   gate_placed         the submission gate waits for the masters the
//                       problem placed
//   snapshot_newer      a snapshot never replaces a later revision of its
//                       own campaign
//   output_write        an output file that could not be written is not
//                       exit 0

#include "pf_ClientRules.h"
#include "pf_Submit_Flow.h"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace
{

int g_checks = 0;
int g_failures = 0;

void check(bool condition, const std::string& name)
{
    ++g_checks;
    if (condition)
    {
        std::cout << "ok    " << name << "\n";
    }
    else
    {
        ++g_failures;
        std::cout << "FAIL  " << name << "\n";
    }
}

std::string keyOf(const std::string& nodeId, pf_ServiceRole role)
{
    return nodeId + "/" + pf_ProblemInput::toString(role);
}

pf_ProblemNodeSpec nodeWith(const std::string& id, pf_ProblemNodeRole role, pf_ServiceRole serviceRole,
                            const pf_PlacementSpec& placement)
{
    pf_ProblemNodeSpec node;
    node.id = id;
    node.role = role;
    pf_ProblemServiceBindingSpec binding;
    binding.role = serviceRole;
    binding.placement = placement;
    node.services[serviceRole] = binding;
    return node;
}

pf_PlacementSpec explicitAt(std::uint64_t serviceId)
{
    pf_PlacementSpec placement;
    placement.mode = pf_PlacementSpec::Mode::Explicit;
    placement.explicitServiceIds.push_back(serviceId);
    return placement;
}

pf_PlacementSpec byQuery()
{
    pf_PlacementSpec placement;
    placement.mode = pf_PlacementSpec::Mode::Query;
    return placement;
}

pf_PlacementSpec inProcess(std::uint64_t blockId)
{
    pf_PlacementSpec placement;
    placement.mode = pf_PlacementSpec::Mode::Local;
    placement.localBlockId = blockId;
    return placement;
}

//---------------------------------------------------------------------------
void caseConsoleAbsent()
{
    pf_ResultsEnvelope infeasible;
    infeasible.objectiveValue = 0.0;
    infeasible.bestBound = 0.0;
    infeasible.gap = 0.0;
    infeasible.diagnostics.push_back("the problem is reported infeasible");
    infeasible.diagnostics.push_back("absent=objectiveValue,bestBound,gap");
    check(pf_ConsoleNumber(infeasible, "objectiveValue", infeasible.objectiveValue) == "none",
          "an objective the envelope marks absent is printed `none`, not 0");
    check(pf_ConsoleNumber(infeasible, "bestBound", infeasible.bestBound) == "none",
          "a bound the envelope marks absent is printed `none`");
    check(pf_ConsoleNumber(infeasible, "gap", infeasible.gap) == "none",
          "a gap the envelope marks absent is printed `none`");

    pf_ResultsEnvelope zero;
    zero.objectiveValue = 0.0;
    zero.bestBound = 0.0;
    zero.gap = 0.0;
    check(pf_ConsoleNumber(zero, "objectiveValue", zero.objectiveValue) == "0"
              && pf_ConsoleNumber(zero, "bestBound", zero.bestBound) == "0"
              && pf_ConsoleNumber(zero, "gap", zero.gap) == "0",
          "a zero the solve produced is printed 0");

    pf_ResultsEnvelope incumbent;
    incumbent.objectiveValue = 5.5;
    incumbent.bestBound = 0.0;
    incumbent.gap = 0.0;
    incumbent.diagnostics.push_back("absent=bestBound,gap");
    check(pf_ConsoleNumber(incumbent, "objectiveValue", incumbent.objectiveValue) == "5.5",
          "an incumbent without a bound: the objective is printed as the number it is");
    check(pf_ConsoleNumber(incumbent, "bestBound", incumbent.bestBound) == "none"
              && pf_ConsoleNumber(incumbent, "gap", incumbent.gap) == "none",
          "and its absent bound and gap are `none`");

    pf_ResultsEnvelope lookalike;
    lookalike.diagnostics.push_back("absent=gapless");
    lookalike.diagnostics.push_back("note: absent=gap is what a marker looks like");
    check(pf_ConsoleNumber(lookalike, "gap", 0.25) == "0.25",
          "only a whole field name in a marker line marks a field (a longer name and a quoting note do not)");
}

//---------------------------------------------------------------------------
void caseConsoleDegraded()
{
    // Two degraded blocks: the master priced block 1 on its own copy and left block 2 on the columns it held. The
    // master's own notes say which; the entries do not.
    pf_ResultsEnvelope envelope;
    pf_ResultsDegradation one;
    one.blockId = 1;
    one.subproblemServiceId = 10058ULL;
    one.reason = "reply_timeout";
    pf_ResultsDegradation two;
    two.blockId = 2;
    two.subproblemServiceId = 10048ULL;
    two.reason = "reported_failure";
    envelope.degradedBlocks.push_back(one);
    envelope.degradedBlocks.push_back(two);
    envelope.diagnostics.push_back(
        "block 1 was priced locally (degraded) because subproblem service 10058 returned reply_timeout");
    envelope.diagnostics.push_back(
        "block 2's subproblem service 10048 returned reported_failure; the block stayed on the columns this master already held (degraded)");

    const std::string account = pf_ConsoleDegradedAccount(envelope);
    check(account.find("priced locally") == std::string::npos,
          "the account does not say of the blocks that they were priced locally (one of them was not)");
    check(account.find("DEGRADED: 2 block(s) were not answered by their subproblem service") != std::string::npos,
          "it says what the entries record: two blocks were not answered by their subproblem service");
    check(account.find("notes below") != std::string::npos,
          "and it points at the master's notes for what was done for each");
    check(account.find("block 1 (subproblem service 10058): reply_timeout") != std::string::npos
              && account.find("block 2 (subproblem service 10048): reported_failure") != std::string::npos,
          "each block is listed with its service and its reason");

    pf_ResultsEnvelope clean;
    check(pf_ConsoleDegradedAccount(clean).empty(), "an envelope with no degraded block has no account");
}

//---------------------------------------------------------------------------
void caseVariableFilter()
{
    check(pf_VariableFilterKeeps("PATH_L@0", "PATH_LENGTHS"),
          "a declared PATH_LENGTHS keeps the solver's PATH_L@0");
    check(pf_VariableFilterKeeps("PATH_@1f", "PATH_LENGTHS"),
          "and the shorter stem of a later number (PATH_@1f)");
    check(pf_VariableFilterKeeps("x#1#2", "x") && pf_VariableFilterKeeps("x", "x"),
          "a name that begins with the declared name, or is it, is kept as before");
    check(pf_VariableFilterKeeps("PATH_L@0", "PATH"),
          "a declared name shorter than the stem keeps the abbreviation as before");
    check(!pf_VariableFilterKeeps("FLOW_A@0", "PATH_LENGTHS"),
          "an abbreviation of another stem is not kept");
    check(!pf_VariableFilterKeeps("PATH_L@0", "PATH_X"),
          "a declared name that parts from the stem keeps nothing");
    check(!pf_VariableFilterKeeps("PATH_L", "PATH_LENGTHS"),
          "a shorter name that is not an abbreviation (no @number) is not kept");
    check(!pf_VariableFilterKeeps("PATH_L@", "PATH_LENGTHS") && !pf_VariableFilterKeeps("@0", "PATH_LENGTHS")
              && !pf_VariableFilterKeeps("PATH_L@zz", "PATH_LENGTHS"),
          "a name with no stem or no number after the @ is not an abbreviation");
    check(!pf_VariableFilterKeeps("PATH_L@0", ""), "an empty declared name keeps nothing");

    std::vector<pf_ResultsVariable> values;
    values.push_back({"PATH_L@0", 1.48});
    values.push_back({"PATH_L@1", 1.18});
    values.push_back({"FLOW_A@0", 3.0});
    values.push_back({"y", 2.0});
    const std::vector<pf_ResultsVariable> kept = pf_ApplyVariableFilter(values, {"PATH_LENGTHS", "y"});
    check(kept.size() == 3U && kept[0].name == "PATH_L@0" && kept[1].name == "PATH_L@1" && kept[2].name == "y",
          "the document's filter PATH_LENGTHS, y keeps both abbreviated path lengths and y, in the envelope's order");
    check(pf_ApplyVariableFilter(values, {}).size() == 4U, "an empty filter keeps every variable");
}

//---------------------------------------------------------------------------
void caseDataRecord()
{
    check(!pf_StatusRecordFailsNode("data"),
          "a data record (a stale module the service refused) does not fail its node");
    check(!pf_StatusRecordFailsNode("state"), "a state record does not fail its node");
    check(pf_StatusRecordFailsNode("transport") && pf_StatusRecordFailsNode("solver")
              && pf_StatusRecordFailsNode("validation"),
          "a transport, solver or validation record fails its node, as before");
}

//---------------------------------------------------------------------------
void caseUpdatedPlacement()
{
    // The campaign as submitted: an explicit leaf at 10058, a leaf the registry resolved to 10048, a block priced in
    // the root's process. The update moves the explicit leaf to 10077.
    pf_RuntimeTopologySummary snapshot;
    snapshot.problemId = "moved";
    snapshot.revision = 1U;
    snapshot.nodes["root"].nodeId = "root";
    snapshot.nodes["root"].placementServiceIds = {1038ULL};
    snapshot.nodes["leaf_explicit"].nodeId = "leaf_explicit";
    snapshot.nodes["leaf_explicit"].placementServiceIds = {10058ULL};
    snapshot.nodes["leaf_query"].nodeId = "leaf_query";
    snapshot.nodes["leaf_query"].placementServiceIds = {10048ULL};
    snapshot.nodes["leaf_local"].nodeId = "leaf_local";

    pf_ProblemDefinition updated;
    updated.problemId = "moved";
    updated.revision = 2U;
    updated.rootNodeId = "root";
    updated.nodes["root"] = nodeWith("root", pf_ProblemNodeRole::Master, pf_ServiceRole::PriceMaster, explicitAt(1038ULL));
    updated.nodes["leaf_explicit"] =
        nodeWith("leaf_explicit", pf_ProblemNodeRole::Subproblem, pf_ServiceRole::PriceSubproblem, explicitAt(10077ULL));
    updated.nodes["leaf_query"] =
        nodeWith("leaf_query", pf_ProblemNodeRole::Subproblem, pf_ServiceRole::PriceSubproblem, byQuery());
    updated.nodes["leaf_local"] =
        nodeWith("leaf_local", pf_ProblemNodeRole::Subproblem, pf_ServiceRole::PriceSubproblem, inProcess(7ULL));

    const std::map<std::string, std::vector<std::uint64_t> > kept = pf_PlacementsAnUpdateKeeps(snapshot, updated, &keyOf);
    check(kept.count(keyOf("leaf_query", pf_ServiceRole::PriceSubproblem)) == 1U
              && kept.at(keyOf("leaf_query", pf_ServiceRole::PriceSubproblem)) == std::vector<std::uint64_t>{10048ULL},
          "a role the registry resolved keeps the service the snapshot recorded");
    check(kept.count(keyOf("leaf_explicit", pf_ServiceRole::PriceSubproblem)) == 0U
              && kept.count(keyOf("root", pf_ServiceRole::PriceMaster)) == 0U,
          "an explicit role takes nothing from the snapshot");
    check(kept.count(keyOf("leaf_local", pf_ServiceRole::PriceSubproblem)) == 0U,
          "a block priced in its master's process takes nothing from the snapshot");

    check(pf_NodeServiceIds(updated.nodes["leaf_explicit"], kept, &keyOf) == std::vector<std::uint64_t>{10077ULL},
          "the new snapshot records the moved leaf at 10077, the definition's service, not at 10058");
    check(pf_NodeServiceIds(updated.nodes["leaf_query"], kept, &keyOf) == std::vector<std::uint64_t>{10048ULL},
          "the resolved leaf stays at 10048");
    check(pf_NodeServiceIds(updated.nodes["root"], kept, &keyOf) == std::vector<std::uint64_t>{1038ULL},
          "the root stays at its explicit 1038");
    check(pf_NodeServiceIds(updated.nodes["leaf_local"], kept, &keyOf).empty(),
          "the in-process block has no service in the snapshot");

    // A mid's two halves on one service: listed once.
    pf_ProblemNodeSpec mid = nodeWith("mid", pf_ProblemNodeRole::Mid, pf_ServiceRole::PriceMaster, explicitAt(2048ULL));
    pf_ProblemServiceBindingSpec lower;
    lower.role = pf_ServiceRole::PriceSubproblem;
    lower.placement = explicitAt(2048ULL);
    mid.services[pf_ServiceRole::PriceSubproblem] = lower;
    check(pf_NodeServiceIds(mid, kept, &keyOf) == std::vector<std::uint64_t>{2048ULL},
          "a mid whose two halves are on one service is recorded with that service once");
}

//---------------------------------------------------------------------------
void caseCommandAll()
{
    const pf_ProblemNodeSpec root =
        nodeWith("root", pf_ProblemNodeRole::Master, pf_ServiceRole::PriceMaster, explicitAt(1038ULL));
    const pf_ProblemNodeSpec placedLeaf =
        nodeWith("leaf_a", pf_ProblemNodeRole::Subproblem, pf_ServiceRole::PriceSubproblem, explicitAt(10058ULL));
    const pf_ProblemNodeSpec localLeaf =
        nodeWith("leaf_local", pf_ProblemNodeRole::Subproblem, pf_ServiceRole::PriceSubproblem, inProcess(7ULL));
    const pf_ProblemNodeSpec unplacedLeaf =
        nodeWith("leaf_q", pf_ProblemNodeRole::Subproblem, pf_ServiceRole::PriceSubproblem, byQuery());

    check(pf_NodeIsPricedInProcess(localLeaf) && !pf_NodeIsPricedInProcess(placedLeaf) && !pf_NodeIsPricedInProcess(root),
          "a node all of whose bindings are local is priced in its master's process");

    pf_ProblemCommand toAll;
    toAll.commandId = "pause-all";
    toAll.verb = pf_ProblemCommandVerb::Pause;
    toAll.targets.all = true;
    check(pf_CommandTargetRuleFor(toAll, &root, true) == pf_CommandTargetRule::Address
              && pf_CommandTargetRuleFor(toAll, &placedLeaf, true) == pf_CommandTargetRule::Address,
          "a command to every node addresses each placed node");
    check(pf_CommandTargetRuleFor(toAll, &localLeaf, false) == pf_CommandTargetRule::PassOverInProcess,
          "and passes over the block priced in its master's process: the command is not refused");
    check(pf_CommandTargetRuleFor(toAll, &unplacedLeaf, false) == pf_CommandTargetRule::Refuse,
          "a node that should have a service and has none in the snapshot still refuses the command");
    check(pf_CommandTargetRuleFor(toAll, nullptr, false) == pf_CommandTargetRule::Refuse,
          "a node the definition does not hold refuses the command");

    pf_ProblemCommand subtree;
    subtree.commandId = "pause-root-down";
    subtree.verb = pf_ProblemCommandVerb::Pause;
    subtree.targets.nodeIds.push_back("root");
    subtree.applyToChildren = true;
    check(pf_CommandTargetRuleFor(subtree, &localLeaf, false) == pf_CommandTargetRule::PassOverInProcess,
          "a command that reaches the block by applyToChildren passes over it too");

    pf_ProblemCommand named;
    named.commandId = "pause-local";
    named.verb = pf_ProblemCommandVerb::Pause;
    named.targets.nodeIds.push_back("leaf_local");
    check(pf_CommandTargetRuleFor(named, &localLeaf, false) == pf_CommandTargetRule::Refuse,
          "a command that NAMES the in-process block is refused: it has no service to address");
}

//---------------------------------------------------------------------------
// start and request_results reach, by `all` or applyToChildren, only the nodes that take them.
void caseCommandVerb()
{
    const pf_ProblemNodeSpec root =
        nodeWith("root", pf_ProblemNodeRole::Master, pf_ServiceRole::PriceMaster, explicitAt(1038ULL));
    const pf_ProblemNodeSpec mid =
        nodeWith("mid_a", pf_ProblemNodeRole::Mid, pf_ServiceRole::PriceMaster, explicitAt(1048ULL));
    const pf_ProblemNodeSpec leaf =
        nodeWith("leaf_a", pf_ProblemNodeRole::Subproblem, pf_ServiceRole::PriceSubproblem, explicitAt(10058ULL));

    pf_ProblemCommand start;
    start.commandId = "start-all";
    start.verb = pf_ProblemCommandVerb::Start;
    start.targets.all = true;
    check(pf_CommandTargetRuleFor(start, &root, true) == pf_CommandTargetRule::Address,
          "start to every node addresses the root");
    check(pf_CommandTargetRuleFor(start, &mid, true) == pf_CommandTargetRule::PassOverNotItsVerb,
          "and passes over a mid: its solve is driven by its parent's pricing");
    check(pf_CommandTargetRuleFor(start, &leaf, true) == pf_CommandTargetRule::PassOverNotItsVerb,
          "and passes over a leaf: it solves in answer to its master");

    pf_ProblemCommand results;
    results.commandId = "results-down";
    results.verb = pf_ProblemCommandVerb::RequestResults;
    results.targets.nodeIds.push_back("root");
    results.applyToChildren = true;
    check(pf_CommandTargetRuleFor(results, &root, true) == pf_CommandTargetRule::Address
              && pf_CommandTargetRuleFor(results, &mid, true) == pf_CommandTargetRule::Address,
          "request_results by applyToChildren addresses the masters");
    check(pf_CommandTargetRuleFor(results, &leaf, true) == pf_CommandTargetRule::PassOverNotItsVerb,
          "and passes over a leaf, which holds no results envelope of its own");

    pf_ProblemCommand pause;
    pause.commandId = "pause-all";
    pause.verb = pf_ProblemCommandVerb::Pause;
    pause.targets.all = true;
    check(pf_CommandTargetRuleFor(pause, &leaf, true) == pf_CommandTargetRule::Address,
          "control: pause, any node's verb, addresses the leaf");
}

//---------------------------------------------------------------------------
// A query placement never takes a service the document assigns itself.
void caseQueryOwnIds()
{
    pf_ProblemDefinition definition;
    definition.nodes.emplace("root",
        nodeWith("root", pf_ProblemNodeRole::Master, pf_ServiceRole::PriceMaster, explicitAt(1038ULL)));
    definition.nodes.emplace("leaf_local",
        nodeWith("leaf_local", pf_ProblemNodeRole::Subproblem, pf_ServiceRole::PriceSubproblem, inProcess(7ULL)));
    definition.nodes.emplace("leaf_q",
        nodeWith("leaf_q", pf_ProblemNodeRole::Subproblem, pf_ServiceRole::PriceSubproblem, byQuery()));
    const std::map<std::uint64_t, std::string> own = pf_DocumentOwnIds(definition);
    check(own.size() == 2U && own.count(1038ULL) == 1U && own.at(1038ULL) == "root" && own.count(7ULL) == 1U,
          "the document's own ids are its explicit service id and its local block's id");

    std::vector<std::uint64_t> dealt;
    std::vector<std::pair<std::uint64_t, std::string>> taken;
    const bool whole = pf_DealQueryIds({10058ULL, 1038ULL}, own, 2U, dealt, taken);
    check(std::find(dealt.begin(), dealt.end(), 1038ULL) == dealt.end(),
          "a query is not dealt the service the document places on its root");
    check(!whole && dealt.size() == 1U && taken.size() == 1U && taken[0].first == 1038ULL && taken[0].second == "root",
          "and the group is short by it, the id named with its node");

    const bool control = pf_DealQueryIds({10058ULL, 10048ULL, 10048ULL}, own, 2U, dealt, taken);
    check(control && dealt.size() == 2U && dealt[0] == 10048ULL && dealt[1] == 10058ULL && taken.empty(),
          "control: an answer of other services is dealt sorted and unique, as before");
}

//---------------------------------------------------------------------------
void caseGatePlaced()
{
    const std::set<std::uint64_t> placed = {1038ULL};
    const unsigned long long overallProblem = 1025ULL;

    // Master 1038 is this problem's; master 2048 is on the domain for another campaign. Both results writers were
    // seen; 2048's status writer has not matched this application.
    std::set<unsigned long long> namedResults = {1038ULL, 2048ULL};
    std::map<std::string, unsigned long long> keyOfMaster;
    keyOfMaster["key-1038"] = 1038ULL;
    keyOfMaster["key-2048"] = 2048ULL;
    std::set<std::string> statusParticipants = {"key-1038"};

    std::map<unsigned long long, std::string> missing =
        pf_GateMissingLegs(placed, namedResults, keyOfMaster, statusParticipants, true, true, overallProblem);
    check(missing.empty(),
          "a master this problem did not place is none of the gate's legs: nothing is missing, and no restart is asked for it");
    check(pf_GateCountsMaster(placed, 1038ULL) && !pf_GateCountsMaster(placed, 2048ULL),
          "the gate counts the placed master and not the other");

    // The placed master's own legs are still required.
    statusParticipants.clear();
    missing = pf_GateMissingLegs(placed, namedResults, keyOfMaster, statusParticipants, true, true, overallProblem);
    check(missing.size() == 1U && missing.count(1038ULL) == 1U && missing[1038ULL] == "status,",
          "the placed master's unmatched status leg is missing, by its id");
    namedResults.erase(1038ULL);
    keyOfMaster.erase("key-1038");
    missing = pf_GateMissingLegs(placed, namedResults, keyOfMaster, statusParticipants, true, false, overallProblem);
    check(missing.size() == 2U && missing[1038ULL] == "results," && missing[overallProblem] == "overall_problem,",
          "the placed master's unseen results writer and the OverallProblem service are missing; the other master is not");

    // Status not required: only the results legs.
    missing = pf_GateMissingLegs(placed, {1038ULL}, keyOfMaster, statusParticipants, false, false, overallProblem);
    check(missing.empty(), "where status is not required only the placed masters' results legs count");

    // A problem whose placement names no master keeps every master the walk saw.
    const std::set<std::uint64_t> none;
    std::map<std::string, unsigned long long> one;
    one["key-2048"] = 2048ULL;
    missing = pf_GateMissingLegs(none, {2048ULL}, one, statusParticipants, true, true, overallProblem);
    check(missing.size() == 1U && missing[2048ULL] == "status,",
          "with no placed master named, every master seen is counted, as before");
}

//---------------------------------------------------------------------------
pf_RuntimeTopologySummary snapshotOf(const std::string& campaign, std::uint64_t revision, std::uint64_t leafService)
{
    pf_RuntimeTopologySummary summary;
    summary.problemId = "moved";
    summary.revision = revision;
    summary.contentHash = "hash-" + std::to_string(revision);
    summary.correlationId = campaign;
    pf_RuntimeNodeSummary root;
    root.nodeId = "root";
    root.role = pf_ProblemNodeRole::Master;
    root.placementServiceIds.push_back(1038ULL);
    summary.nodes["root"] = root;
    pf_RuntimeNodeSummary leaf;
    leaf.nodeId = "leaf";
    leaf.role = pf_ProblemNodeRole::Subproblem;
    leaf.placementServiceIds.push_back(leafService);
    summary.nodes["leaf"] = leaf;
    return summary;
}

bool readBack(const std::string& file, pf_RuntimeTopologySummary& out)
{
    pf_ProblemInput_Report report;
    return static_cast<bool>(pf_RuntimeTopology::readFile(file, out, report));
}

void caseSnapshotNewer()
{
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "pf_clientrules_tests" / "snapshot_newer";
    std::error_code ignored;
    fs::remove_all(dir, ignored);
    fs::create_directories(dir);
    const std::string file = (dir / "run.json.topology.json").string();

    // The submission's initial snapshot, revision 1; then an update's, revision 2, the leaf moved.
    std::uint64_t standing = 99U;
    check(static_cast<bool>(pf_RuntimeTopology::writeFileUnlessNewer(file, snapshotOf("campaign-A", 1U, 10058ULL), standing))
              && standing == 0U,
          "no file yet: the snapshot is written");
    check(static_cast<bool>(pf_RuntimeTopology::writeFileUnlessNewer(file, snapshotOf("campaign-A", 2U, 10077ULL), standing))
              && standing == 0U,
          "an update's later revision replaces the submission's snapshot");

    // The submitter's answer arrives: its final snapshot is revision 1 again.
    const pf_Status late = pf_RuntimeTopology::writeFileUnlessNewer(file, snapshotOf("campaign-A", 1U, 10058ULL), standing);
    pf_RuntimeTopologySummary onDisk;
    check(readBack(file, onDisk), "the file reads back as a snapshot");
    check(static_cast<bool>(late) && standing == 2U,
          "the submitter's older revision is not written, and the call names the revision that stands");
    check(onDisk.revision == 2U && onDisk.nodes["leaf"].placementServiceIds == std::vector<std::uint64_t>{10077ULL},
          "the file still records revision 2 and the moved leaf: the next command aims at what is running");

    check(pf_RuntimeTopology::standsAgainst(snapshotOf("campaign-A", 2U, 1ULL), snapshotOf("campaign-A", 1U, 1ULL)),
          "a later revision of the same campaign stands");
    check(!pf_RuntimeTopology::standsAgainst(snapshotOf("campaign-A", 2U, 1ULL), snapshotOf("campaign-A", 2U, 1ULL))
              && !pf_RuntimeTopology::standsAgainst(snapshotOf("campaign-A", 1U, 1ULL), snapshotOf("campaign-A", 2U, 1ULL)),
          "the same revision and an earlier one do not");
    check(!pf_RuntimeTopology::standsAgainst(snapshotOf("campaign-A", 5U, 1ULL), snapshotOf("campaign-B", 1U, 1ULL)),
          "a snapshot of another campaign does not stand, whatever its revision");
    check(!pf_RuntimeTopology::standsAgainst(snapshotOf("", 5U, 1ULL), snapshotOf("", 1U, 1ULL)),
          "a snapshot that names no campaign does not stand");

    // A new submission of the document at revision 1: another campaign. It replaces what the earlier one left.
    check(static_cast<bool>(pf_RuntimeTopology::writeFileUnlessNewer(file, snapshotOf("campaign-B", 1U, 10058ULL), standing))
              && standing == 0U && readBack(file, onDisk) && onDisk.correlationId == "campaign-B" && onDisk.revision == 1U,
          "a new campaign's snapshot replaces an earlier campaign's later revision");

    // A file that is not a snapshot is kept: no revision can be compared, so the write returns its read error.
    { std::ofstream garbage(file); garbage << "not json"; }
    {
        const auto refusedRead =
            pf_RuntimeTopology::writeFileUnlessNewer(file, snapshotOf("campaign-C", 1U, 10058ULL), standing);
        std::ifstream kept(file);
        const std::string keptText((std::istreambuf_iterator<char>(kept)), std::istreambuf_iterator<char>());
        check(!static_cast<bool>(refusedRead) && refusedRead.error().has_value() &&
                  !refusedRead.error()->message.empty() && keptText == "not json",
              "a file that is not a snapshot is kept, and the write returns its read error");
    }
}

//---------------------------------------------------------------------------
void caseOutputWrite()
{
    using namespace pf_Submit_Flow;
    check(static_cast<int>(exit_OutputNotWritten) == 14, "the exit of an output file that could not be written is 14");
    check(exitWithOutputs(exit_Ok, false) == 14, "an exit 0 whose output file could not be written is 14, not 0");
    check(exitWithOutputs(exit_Ok, true) == 0, "an exit 0 whose files were written is 0");
    const std::string line = outputsNotWrittenLine({"run.json", "run.json.topology.json"}, exitWithOutputs(exit_Ok, false));
    check(line == "ERROR: not written: 'run.json', 'run.json.topology.json'; exit 14\n",
          "the console names each file that was not written, and the exit it takes");
    check(outputsNotWrittenLine({}, exit_Ok).empty(), "and says nothing when every file was written");
    check(exitWithOutputs(exit_Feasible, false) == 10 && exitWithOutputs(exit_ServiceFailure, false) == 9
              && exitWithOutputs(exit_ResultsTimeout, false) == 3 && exitWithOutputs(exit_CompletedDegraded, false) == 11
              && exitWithOutputs(exit_Halted, false) == 12,
          "every other exit stands: it says what became of the campaign");

    // The write the flow makes: a path that cannot be written is a failure the flow sees.
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "pf_clientrules_tests" / "output_write";
    std::error_code ignored;
    fs::remove_all(dir, ignored);
    fs::create_directories(dir);
    { std::ofstream blocker(dir / "not_a_directory"); blocker << "x"; }
    std::uint64_t standing = 0U;
    const pf_Status written = pf_RuntimeTopology::writeFileUnlessNewer(
        (dir / "not_a_directory" / "run.topology.json").string(), snapshotOf("campaign-A", 1U, 10058ULL), standing);
    check(!written, "a snapshot whose path cannot be written reports the failure to the flow");
}

//---------------------------------------------------------------------------
// The services a document places by id are asked of the Register by id: one request per service type, its ids
// distinct and ascending, each id's placements kept for the report; a mid's id, which carries a subproblem role and a
// master role, is asked as its master's type (the RMP service hosts both); a request holds at most its bound (1024) and
// the rest go in the next; an id the answer does not return is missing, and only that one.
void casePlacedById()
{
    const std::vector<pf_PlacedServices> placed = {
        {"S", {10068ULL}, "node 'leaf_b', role 'priceSubproblem'"},
        {"R", {1038ULL}, "node 'root', role 'priceMaster'", true},
        {"S", {1048ULL}, "node 'line_m', role 'priceSubproblem'"},
        {"S", {10058ULL, 10038ULL}, "node 'leaf_a', role 'priceSubproblem'"},
        {"R", {1048ULL}, "node 'line_m', role 'resourceMaster'", true}};
    const std::vector<pf_PlacedIdRequest> requests = pf_PlacedIdRequests(placed);
    std::cout << "requests " << requests.size() << "\n";
    check(requests.size() == 2U, "the masters' and the leaves' ids go in one request per service type");
    check(requests.size() == 2U && requests[0].typeLetter == "R"
              && requests[0].serviceIds == std::vector<std::uint64_t>({1038ULL, 1048ULL}),
          "the root's id and the mid's in the request of type R: the mid's is asked as its master's type");
    check(requests.size() == 2U && requests[0].namedBy.count(1048ULL) == 1U
              && requests[0].namedBy.at(1048ULL)
                     == std::vector<std::string>({"node 'line_m', role 'priceSubproblem'", "node 'line_m', role 'resourceMaster'"}),
          "the mid's id keeps both its placements, for the shortfall's report");
    check(requests.size() == 2U && requests[1].typeLetter == "S"
              && requests[1].serviceIds == std::vector<std::uint64_t>({10038ULL, 10058ULL, 10068ULL}),
          "the three leaves' ids in the request of type S, ascending");
    check(requests.size() == 2U && requests[1].namedBy.count(10038ULL) == 1U
              && requests[1].namedBy.at(10038ULL) == std::vector<std::string>({"node 'leaf_a', role 'priceSubproblem'"}),
          "each id keeps the placement that names it, for the shortfall's report");
    check(requests.size() == 2U && requests[0].rangeName != requests[1].rangeName,
          "each request has its own reply key");
    if (requests.size() == 2U)
    {
        check(pf_PlacedIdsMissing(requests[1], {10058ULL, 10068ULL}) == std::vector<std::uint64_t>({10038ULL}),
              "an id the answer does not return is missing, and only that one");
        check(pf_PlacedIdsMissing(requests[1], {10068ULL, 10038ULL, 10058ULL}).empty(),
              "an answer that returns every named id, in any order, leaves none missing");
    }
    std::vector<std::uint64_t> wide;
    for (std::uint64_t id = 20001ULL; id <= 21500ULL; ++id) wide.push_back(id);
    const std::vector<pf_PlacedIdRequest> split =
        pf_PlacedIdRequests({pf_PlacedServices{"S", wide, "node 'wide', role 'priceSubproblem'"}});
    check(split.size() == 2U && split[0].serviceIds.size() == 1024U && split[1].serviceIds.size() == 476U
              && split[0].rangeName != split[1].rangeName,
          "1500 ids of one type go in two requests of at most 1024, each with its own reply key");
    check(pf_PlacedIdRequests({}).empty(), "a document that places nothing by id asks nothing by id");
}

} // namespace

int main(int argc, char* argv[])
{
    const std::string which = (argc > 1) ? argv[1] : "all";
    bool known = false;
    if (which == "all" || which == "console_absent") { caseConsoleAbsent(); known = true; }
    if (which == "all" || which == "console_degraded") { caseConsoleDegraded(); known = true; }
    if (which == "all" || which == "variable_filter") { caseVariableFilter(); known = true; }
    if (which == "all" || which == "data_record") { caseDataRecord(); known = true; }
    if (which == "all" || which == "query_own_ids") { caseQueryOwnIds(); known = true; }
    if (which == "all" || which == "command_verb") { caseCommandVerb(); known = true; }
    if (which == "all" || which == "updated_placement") { caseUpdatedPlacement(); known = true; }
    if (which == "all" || which == "command_all") { caseCommandAll(); known = true; }
    if (which == "all" || which == "gate_placed") { caseGatePlaced(); known = true; }
    if (which == "all" || which == "snapshot_newer") { caseSnapshotNewer(); known = true; }
    if (which == "all" || which == "output_write") { caseOutputWrite(); known = true; }
    if (which == "all" || which == "placed_by_id") { casePlacedById(); known = true; }
    if (!known)
    {
        std::cout << "unknown case '" << which << "'\n";
        return 2;
    }
    std::cout << g_checks << " checks, " << g_failures << " failed\n";
    return g_failures == 0 ? 0 : 1;
}
