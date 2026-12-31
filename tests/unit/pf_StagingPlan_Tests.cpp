//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// Unit tests for pf_StagingPlan -- the ASSEMBLY RULES of the staging chain.
//
// The TEXT rules live in pf_ZimplStaging and the ORDER and the per-unit
// assembly in pf_StagingPlan, outside the DDS callback of
// pf_OpService_OverallProblem_Listener, where the only way to reach them would
// be to stand up an eight-process constellation; this file checks them
// without one.
//
// WHAT THIS FILE DOES **NOT** TEST, said out loud so the gap is a decision
// rather than an oversight: the WALK. pf_StagingPlan_Graph turns a pf_Graph
// into the view these tests hand in by hand, and it cannot be reached from a
// light target -- pf_Graph.h pulls pf_Rmp_Module.h, which pulls
// ace/Log_Msg.h, so a target that could construct one would need
// OPENDDS_TARGET_SOURCES, the generated Messenger types and about eleven more
// translation units. The walk is judged END TO END instead, by
// pf_StagingParity (the plan through the real pf_App) and pf_StagingRedump
// (the runtime under PF_ZIMPL_DUMP_DIR), both against the goldens in
// tests/fixtures/staging_parity, and blocks.txt is the artefact that makes its
// ORDER checkable at all.
//
// Two kinds of assertion live here and the difference matters:
//
//   * assertions about what the rules SHOULD do -- a price child is prefaced,
//     a resource child is not, dataFiles resolve last-wins;
//   * assertions that PIN behaviour nobody chose. The master compiles its
//     published source UNSTRIPPED, because the listener's include-stripped
//     `ovrSourceCode` is dead; that is pinned here as it stands and is
//     held by the goldens. A change to it must flip the test rather than
//     delete it.
//
// No DDS, no DIP, no compiler, and no adapter: the link line is the proof that
// the extraction is real.

#include "pf_StagingPlan.h"

#include <cstdlib>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

namespace
{

int g_Checks = 0;

void check(bool condition, const char* what)
{
    g_Checks++;
    if (!condition)
    {
        std::cerr << "FAIL: " << what << "\n";
        std::abort();
    }
}

void checkEqual(const std::string& got, const std::string& want, const char* what)
{
    g_Checks++;
    if (got != want)
    {
        std::cerr << "FAIL: " << what << "\n"
                  << "  got  [" << got << "]\n"
                  << "  want [" << want << "]\n";
        std::abort();
    }
}

void checkEqualULL(unsigned long long got, unsigned long long want, const char* what)
{
    g_Checks++;
    if (got != want)
    {
        std::cerr << "FAIL: " << what << "\n"
                  << "  got  [" << got << "]\n"
                  << "  want [" << want << "]\n";
        std::abort();
    }
}

//---------------------------------------------------------------------------
// A master model in the shape the fixtures use: an include line, a shared
// declaration, one marked constraint region.
//---------------------------------------------------------------------------
const char* const kMasterSource =
    "set S := { 1, 2 };\n"
    "include \"Sub_01.zpl\";\n"
    "var x binary;\n"
    "#@begin_constraints\n"
    "subto rmp_c1: x <= 1;\n"
    "#@end_constraints\n"
    "var y >= 0;\n";

/// What stripIncludes() then stripConstraintRegions() leaves of the above.
const char* const kMasterStub =
    "set S := { 1, 2 };\n"
    "var x binary;\n"
    "var y >= 0;\n";

pf_StagingPlan::DataItem dataItem(
    const std::string& name, const std::string& bytes, bool perServiceId)
{
    pf_StagingPlan::DataItem item;
    item.carriedName  = name;
    item.bytes        = bytes;
    item.perServiceId = perServiceId;
    return item;
}

/// One master with a list of children, all price leaves unless the caller
/// changes a role afterwards.
pf_StagingPlan::pf_StagingInput flatInput()
{
    pf_StagingPlan::pf_StagingInput input;

    pf_StagingPlan::NodeView master;
    master.role        = pf_StagingPlan::NodeRole::RootMaster;
    master.serviceId   = 1038ULL;
    master.moduleId    = 900ULL;
    master.entryName   = "Pf.zpl";
    master.sourceBytes = kMasterSource;
    master.level       = 0U;
    input.nodes.push_back(master);

    input.masterOrder.push_back(0U);
    return input;
}

std::size_t addChild(
    pf_StagingPlan::pf_StagingInput& input,
    unsigned long long               serviceId,
    unsigned long long               moduleId,
    const std::string&               templateName,
    const std::string&               templateBytes)
{
    pf_StagingPlan::NodeView child;
    child.role         = pf_StagingPlan::NodeRole::PriceLeaf;
    child.serviceId    = serviceId;
    child.moduleId     = moduleId;
    child.entryName    = templateName;
    child.sourceBytes  = templateBytes;
    child.rmpModuleId  = input.nodes[0].moduleId;
    child.rmpServiceId = input.nodes[0].serviceId;
    child.level        = 1U;

    input.nodes.push_back(child);
    const std::size_t idx = input.nodes.size() - 1U;
    input.nodes[0].children.push_back(idx);
    return idx;
}

const pf_StagingPlan::pf_StagingUnit* findUnit(
    const pf_StagingPlan::pf_StagingPlanResult& plan,
    unsigned long long                          serviceId)
{
    for (std::size_t i = 0; i < plan.units.size(); ++i)
    {
        if (plan.units[i].serviceId == serviceId) return &plan.units[i];
    }
    return NULL;
}

//---------------------------------------------------------------------------
// The master compiles its source UNSTRIPPED.
//
// The listener builds an include-stripped, child-template-appended
// `ovrSourceCode` and then NEVER READS IT AGAIN; it never calls
// setRmpSourceCode(). What reaches the RMP manager is getRmpSourceCode()
// unchanged, and the golden proves it: nested_pf003m/1038_rmp/sources/Pf.zpl
// still contains `include "Sub_01.zpl";` and Zimpl resolves that name out of
// the associated files the same request carries.
//
// This corrects authoring_survey.md s4.1's carriage table, whose ovrSourceCode
// row said the stripped text "is what the master compiles". It is not.
//---------------------------------------------------------------------------
void testMasterEntryIsUnstripped()
{
    pf_StagingPlan::pf_StagingInput input = flatInput();
    addChild(input, 10058ULL, 500ULL, "Sub_01.zpl", "var s;\n");

    const pf_StagingPlan::pf_StagingPlanResult plan = pf_StagingPlan::build(input);

    const pf_StagingPlan::pf_StagingUnit* const master = findUnit(plan, 1038ULL);
    check(master != NULL, "the master produces a unit");

    checkEqual(master->entryBytes, kMasterSource,
        "the master's entry bytes are its published source AS IS");
    check(master->entryBytes.find("include \"Sub_01.zpl\";") != std::string::npos,
        "the include line survives into what the master compiles");
    check(master->entryBytes.find("#@begin_constraints") != std::string::npos,
        "the constraint markers survive too -- only the CHILD's stub loses them");
    checkEqual(master->entryFileName, "Pf.zpl",
        "the master's entry name is the one the view carries from getRmpSourceCodeFile()");
    check(master->conNameFormatFull,
        "the master compiles with conNameFormat Full (\"-n cf\")");
    check(master->generateTbl && !master->storageModeHybrid,
        "generateTbl true and storageMode MemoryOnly, as the RMP manager sets them");
    checkEqual(master->roleText, "rmp", "the master's role text is rmp");
}

//---------------------------------------------------------------------------
// A PRICE leaf: prefaced with the master's stub, plus Z51's newline.
//---------------------------------------------------------------------------
void testPriceLeafIsPrefaced()
{
    pf_StagingPlan::pf_StagingInput input = flatInput();
    addChild(input, 10058ULL, 500ULL, "Sub_01.zpl", "var s;\nsubto sub_1_c: s <= 1;\n");

    const pf_StagingPlan::pf_StagingPlanResult plan = pf_StagingPlan::build(input);

    const pf_StagingPlan::pf_StagingUnit* const leaf = findUnit(plan, 10058ULL);
    check(leaf != NULL, "the price child produces a unit");

    const std::string want =
        std::string(kMasterStub) + "\n" + "var s;\nsubto sub_1_c: s <= 1;\n";

    checkEqual(leaf->publishedSourceBytes, want,
        "a price child is prefaceChild(stubSourceOf(master), child)");
    checkEqual(leaf->entryBytes, want + "\n",
        "Z51: the subproblem manager appends one trailing newline and the RMP side does not");
    checkEqual(leaf->entryFileName, "10058.zpl",
        "Z50: the subproblem's entry name is <serviceId>.zpl, minted by the service");
    check(!leaf->conNameFormatFull,
        "a subproblem compiles with conNameFormat Default -- it never generated blocks");
    checkEqual(leaf->roleText, "subprob", "the leaf's role text is subprob");
}

//---------------------------------------------------------------------------
// A RESOURCE leaf: UNPREFACED, and still Z51's newline.
//
// A resource child is not a block of anything: it is a separate
// recourse model coupled only through the declared linking variables, and
// prefacing it would import the master's whole variable set.
//---------------------------------------------------------------------------
void testResourceLeafIsNotPrefaced()
{
    pf_StagingPlan::pf_StagingInput input = flatInput();
    const std::size_t idx =
        addChild(input, 10048ULL, 600ULL, "Robot_A.zpl", "var r >= 0;\n");
    input.nodes[idx].role = pf_StagingPlan::NodeRole::ResourceLeaf;

    const pf_StagingPlan::pf_StagingPlanResult plan = pf_StagingPlan::build(input);

    const pf_StagingPlan::pf_StagingUnit* const leaf = findUnit(plan, 10048ULL);
    check(leaf != NULL, "the resource child produces a unit");

    checkEqual(leaf->publishedSourceBytes, "var r >= 0;\n",
        "a resource child carries its OWN source, unprefaced");
    checkEqual(leaf->entryBytes, "var r >= 0;\n\n",
        "Z51 still applies: the resource child's entry is its source plus one newline");
    check(leaf->entryBytes.find("var x binary;") == std::string::npos,
        "the master's declarations do not appear in a resource child");
}

//---------------------------------------------------------------------------
// A MID: the master half is a master, the sub-half produces NO unit and still
// takes a block.
//---------------------------------------------------------------------------
void testMidHalves()
{
    pf_StagingPlan::pf_StagingInput input;

    // The root.
    pf_StagingPlan::NodeView root;
    root.role        = pf_StagingPlan::NodeRole::RootMaster;
    root.serviceId   = 1038ULL;
    root.moduleId    = 900ULL;
    root.entryName   = "Pf.zpl";
    root.sourceBytes = kMasterSource;
    root.level       = 0U;
    input.nodes.push_back(root);

    // The mid's MASTER half, deeper, so it is set up first.
    pf_StagingPlan::NodeView mid;
    mid.role               = pf_StagingPlan::NodeRole::MidMasterHalf;
    mid.serviceId          = 1048ULL;
    mid.moduleId           = 901ULL;
    mid.entryName          = "M_rmp.zpl";
    mid.sourceBytes        = "var m;\n";
    mid.level              = 1U;
    mid.isMid              = true;
    mid.midSubHalfModuleId = 700ULL;
    mid.midSubHalfSource   = "var half;\n";
    mid.parentRmpModuleId  = 900ULL;
    mid.parentRmpServiceId = 1038ULL;
    input.nodes.push_back(mid);

    // The mid's SUB half, as the root sees it.
    pf_StagingPlan::NodeView subHalf;
    subHalf.role         = pf_StagingPlan::NodeRole::MidSubHalf;
    subHalf.serviceId    = 1048ULL;
    subHalf.moduleId     = 700ULL;
    subHalf.entryName    = "Sub_01.zpl";
    subHalf.sourceBytes  = "var half;\n";
    subHalf.rmpModuleId  = 900ULL;
    subHalf.rmpServiceId = 1038ULL;
    input.nodes.push_back(subHalf);
    input.nodes[0].children.push_back(2U);

    // A leaf of the root, after the sub-half.
    pf_StagingPlan::NodeView leaf;
    leaf.role         = pf_StagingPlan::NodeRole::PriceLeaf;
    leaf.serviceId    = 10058ULL;
    leaf.moduleId     = 500ULL;
    leaf.entryName    = "Sub_01.zpl";
    leaf.sourceBytes  = "var s;\n";
    leaf.rmpModuleId  = 900ULL;
    leaf.rmpServiceId = 1038ULL;
    input.nodes.push_back(leaf);
    input.nodes[0].children.push_back(3U);

    // Deepest first, which is the listener's publishOrder.
    input.masterOrder.push_back(1U);
    input.masterOrder.push_back(0U);

    const pf_StagingPlan::pf_StagingPlanResult plan = pf_StagingPlan::build(input);

    check(plan.units.size() == 3U,
        "a mid contributes ONE unit, not two: 1 mid RMP + 1 root RMP + 1 leaf");

    checkEqualULL(plan.units[0].serviceId, 1048ULL,
        "children before parents: the mid's master half is planned first");
    checkEqualULL(plan.units[1].serviceId, 10058ULL,
        "then the root's leaf");
    checkEqualULL(plan.units[2].serviceId, 1038ULL,
        "then the root itself");

    check(plan.units[0].isMid, "the mid's unit is marked as a mid");
    checkEqual(plan.units[0].midSubHalfSource, "var half;\n",
        "the mid carries its sub-half's RAW source for pf.mid.subprob_source");
    checkEqual(plan.units[0].entryBytes, "var m;\n",
        "the mid's master half compiles its OWN source, unstripped like any master");

    const pf_StagingPlan::pf_StagingUnit& rootUnit = plan.units[2];
    check(rootUnit.orderedChildServiceIds.size() == 2U,
        "the sub-half takes a block even though it produces no unit");
    checkEqualULL(rootUnit.orderedChildServiceIds[0], 1048ULL,
        "block 0 is the mid's service -- the sub-half was associated first");
    checkEqualULL(rootUnit.orderedChildServiceIds[1], 10058ULL,
        "block 1 is the leaf");

    check(findUnit(plan, 700ULL) == NULL,
        "no unit is planned for the sub-half MODULE id");
}

//---------------------------------------------------------------------------
// BLOCK ORDER is the association order, and it is NOT sorted.
//
// pf_RmpService_Rmp_Listener::on_data_available() assigns block k to the k-th
// arriving associated subproblem and uses insert(), not operator[], so a
// service id that appears twice keeps its FIRST block.
//---------------------------------------------------------------------------
void testBlockOrderIsAssociationOrder()
{
    pf_StagingPlan::pf_StagingInput input = flatInput();
    addChild(input, 10048ULL, 600ULL, "Sub_01.zpl", "var a;\n");
    addChild(input, 10038ULL, 601ULL, "Sub_01.zpl", "var b;\n");
    addChild(input, 10058ULL, 602ULL, "Sub_01.zpl", "var c;\n");

    const pf_StagingPlan::pf_StagingPlanResult plan = pf_StagingPlan::build(input);
    const pf_StagingPlan::pf_StagingUnit* const master = findUnit(plan, 1038ULL);
    check(master != NULL, "the master produces a unit");

    check(master->orderedChildServiceIds.size() == 3U, "three children, three blocks");
    checkEqualULL(master->orderedChildServiceIds[0], 10048ULL,
        "block 0 is the FIRST associated child, not the lowest id");
    checkEqualULL(master->orderedChildServiceIds[1], 10038ULL, "block 1");
    checkEqualULL(master->orderedChildServiceIds[2], 10058ULL, "block 2");

    check(master->orderedChildren.size() == 3U,
        "one addAssociatedSubprobService() call per (module, service) pair");
    checkEqualULL(master->orderedChildren[0].moduleId, 600ULL,
        "the association names the child MODULE id and its SERVICE id");
}

void testRepeatedServiceIdKeepsItsFirstBlock()
{
    pf_StagingPlan::pf_StagingInput input = flatInput();
    addChild(input, 10048ULL, 600ULL, "A.zpl", "var a;\n");
    addChild(input, 10038ULL, 601ULL, "B.zpl", "var b;\n");
    addChild(input, 10048ULL, 602ULL, "C.zpl", "var c;\n");

    const pf_StagingPlan::pf_StagingPlanResult plan = pf_StagingPlan::build(input);
    const pf_StagingPlan::pf_StagingUnit* const master = findUnit(plan, 1038ULL);
    check(master != NULL, "the master produces a unit");

    check(master->orderedChildServiceIds.size() == 2U,
        "a repeated service id does not take a second block");
    checkEqualULL(master->orderedChildServiceIds[0], 10048ULL,
        "the wire listener's insert() keeps the FIRST block for a repeated id");
    checkEqualULL(master->orderedChildServiceIds[1], 10038ULL,
        "and the next distinct id keeps block 1");
    check(master->orderedChildren.size() == 3U,
        "all three associations are still recorded -- only the BLOCK map collapses");
}

//---------------------------------------------------------------------------
// The master's dataFiles: the child template then the child's data, per child,
// in the walk's order, LAST-WINS.
//---------------------------------------------------------------------------
void testMasterDataOrderAndLastWins()
{
    pf_StagingPlan::pf_StagingInput input = flatInput();

    const std::size_t a = addChild(input, 10048ULL, 600ULL, "Sub_01.zpl", "TEMPLATE-A\n");
    input.nodes[a].masterCarriedData.push_back(dataItem("rmp.data", "RMP-1", false));
    input.nodes[a].masterCarriedData.push_back(dataItem("subprobs.data", "1\n2\n", true));

    const std::size_t b = addChild(input, 10038ULL, 601ULL, "Sub_01.zpl", "TEMPLATE-B\n");
    input.nodes[b].masterCarriedData.push_back(dataItem("rmp.data", "RMP-2", false));

    const pf_StagingPlan::pf_StagingPlanResult plan = pf_StagingPlan::build(input);
    const pf_StagingPlan::pf_StagingUnit* const master = findUnit(plan, 1038ULL);
    check(master != NULL, "the master produces a unit");

    check(master->dataFiles.size() == 3U,
        "two children sharing one template and one data name collapse to three files");
    checkEqual(master->dataFiles[0].logicalName, "Sub_01.zpl",
        "the child TEMPLATE comes first, per child");
    checkEqual(master->dataFiles[0].bytes, "TEMPLATE-B\n",
        "last-wins: the SECOND child's template overwrote the first under one name");
    checkEqual(master->dataFiles[1].logicalName, "rmp.data",
        "then that child's data modules, in the graph's order");
    checkEqual(master->dataFiles[1].bytes, "RMP-2",
        "last-wins again, and the POSITION is the first writer's");
    checkEqual(master->dataFiles[2].logicalName, "subprobs.data",
        "a per_service_id collection keeps its position");

    // Z17: a MASTER receives the collection WHOLE.
    checkEqual(master->dataFiles[2].bytes, "1\n2\n",
        "Z17: the master's per_service_id collection is NOT narrowed");

    check(master->assocSubprobFiles.size() == 5U,
        "setAssociatedSubprobFiles() gets the PRE-collapse vector, duplicates included");
    checkEqualULL(master->assocSubprobFiles[0].subprobId, 600ULL,
        "each entry is tagged with the child module it came from");
}

//---------------------------------------------------------------------------
// A leaf's dataFiles: EXCEPT_SERVICE_IDS first, then SERVICE_IDS narrowed.
//---------------------------------------------------------------------------
void testLeafDataNarrowing()
{
    pf_StagingPlan::pf_StagingInput input = flatInput();
    const std::size_t a = addChild(input, 10058ULL, 500ULL, "Sub_01.zpl", "var s;\n");
    input.nodes[a].leafCarriedData.push_back(dataItem("rmp.data", "RMP", false));
    input.nodes[a].leafCarriedData.push_back(dataItem("choices.data", "CH", false));
    input.nodes[a].leafCarriedData.push_back(
        dataItem("subprobs.data", "10038\n10048\n10058", true));

    const pf_StagingPlan::pf_StagingPlanResult plan = pf_StagingPlan::build(input);
    const pf_StagingPlan::pf_StagingUnit* const leaf = findUnit(plan, 10058ULL);
    check(leaf != NULL, "the child produces a unit");

    check(leaf->dataFiles.size() == 3U, "three collections reach the leaf");
    checkEqual(leaf->dataFiles[0].logicalName, "rmp.data",
        "the non-service-id collections come first, in their own order");
    checkEqual(leaf->dataFiles[1].logicalName, "choices.data", "then the second");
    checkEqual(leaf->dataFiles[2].logicalName, "subprobs.data",
        "and the per_service_id collection is LAST, as every subproblem golden has it");

    // Z16.
    checkEqual(leaf->dataFiles[2].bytes, "10058",
        "Z16: a leaf receives the collection narrowed to its own id");
    check(leaf->narrowedServiceIdData.size() == 1U,
        "the narrowed payload is also reported per collection, for the executor");
    checkEqual(leaf->narrowedServiceIdData[0], "10058",
        "and it is the same value");
}

/// Whole-entry membership through the staging plan. A SUBSTRING search would
/// let an id that is a substring of another id in the same collection narrow
/// to the wrong entry, and the leaf would be staged a file naming an id its
/// collection never held. No fixture id overlaps, so no lane exercises the
/// hazard. Id 38 is NOT a member of {1038, 2038} and the collection narrows to
/// EMPTY -- the same answer any other non-member gets.
void testF5SubstringHazardIsRepaired()
{
    pf_StagingPlan::pf_StagingInput input = flatInput();
    const std::size_t a = addChild(input, 1038ULL, 500ULL, "Sub_01.zpl", "var s;\n");
    input.nodes[a].serviceId = 38ULL;
    input.nodes[a].leafCarriedData.push_back(
        dataItem("subprobs.data", "1038\n2038", true));

    const pf_StagingPlan::pf_StagingPlanResult plan = pf_StagingPlan::build(input);
    const pf_StagingPlan::pf_StagingUnit* const leaf = findUnit(plan, 38ULL);
    check(leaf != NULL, "the child produces a unit");

    checkEqual(leaf->dataFiles[0].bytes, "",
        "id 38 is NOT a member of {1038, 2038} -- it is only a "
        "substring of 1038 -- so the collection narrows to EMPTY rather than to "
        "an entry the collection never held");

    // And the not-found case, which narrows to EMPTY -- unchanged.
    pf_StagingPlan::pf_StagingInput missing = flatInput();
    const std::size_t b = addChild(missing, 99999ULL, 501ULL, "Sub_01.zpl", "var s;\n");
    missing.nodes[b].leafCarriedData.push_back(
        dataItem("subprobs.data", "10038\n10048", true));

    const pf_StagingPlan::pf_StagingPlanResult plan2 = pf_StagingPlan::build(missing);
    const pf_StagingPlan::pf_StagingUnit* const leaf2 = findUnit(plan2, 99999ULL);
    check(leaf2 != NULL, "the child produces a unit");
    checkEqual(leaf2->dataFiles[0].bytes, "",
        "an id that is not present narrows the collection to EMPTY");
}

/// xxb1-idsub's prefix pair through Z16. 1005 is a
/// decimal prefix of 10058; host 1005 is staged exactly `1005` and host 10058
/// exactly `10058`, in either file order, and a collection that lists only
/// 10058 narrows to EMPTY for host 1005.
void testF5PrefixPairNarrowsByWholeEntry()
{
    const char* const orders[] = { "1005\n10058", "10058\n1005\n" };
    for (std::size_t o = 0; o < 2U; ++o)
    {
        pf_StagingPlan::pf_StagingInput input = flatInput();
        const std::size_t a = addChild(input, 1005ULL, 500ULL, "Sub_01.zpl", "var s;\n");
        const std::size_t b = addChild(input, 10058ULL, 501ULL, "Sub_02.zpl", "var s;\n");
        input.nodes[a].leafCarriedData.push_back(dataItem("subprobs.data", orders[o], true));
        input.nodes[b].leafCarriedData.push_back(dataItem("subprobs.data", orders[o], true));

        const pf_StagingPlan::pf_StagingPlanResult plan = pf_StagingPlan::build(input);
        const pf_StagingPlan::pf_StagingUnit* const prefix = findUnit(plan, 1005ULL);
        const pf_StagingPlan::pf_StagingUnit* const longer = findUnit(plan, 10058ULL);
        check(prefix != NULL && longer != NULL, "both children produce a unit");
        checkEqual(prefix->dataFiles[0].bytes, "1005",
            "host 1005 keeps its own line and never 10058's");
        checkEqual(longer->dataFiles[0].bytes, "10058",
            "host 10058 keeps its own line");
    }

    pf_StagingPlan::pf_StagingInput only = flatInput();
    const std::size_t c = addChild(only, 1005ULL, 502ULL, "Sub_01.zpl", "var s;\n");
    only.nodes[c].leafCarriedData.push_back(dataItem("subprobs.data", "10058\n", true));
    const pf_StagingPlan::pf_StagingPlanResult plan = pf_StagingPlan::build(only);
    const pf_StagingPlan::pf_StagingUnit* const leaf = findUnit(plan, 1005ULL);
    check(leaf != NULL, "the child produces a unit");
    checkEqual(leaf->dataFiles[0].bytes, "",
        "a line for 10058 is never kept for host 1005 -- a collection without 1005"
        " narrows to EMPTY");
}

//---------------------------------------------------------------------------
// An unmatched #@begin_constraints is REPORTED, not decided.
//
// The two callers decide differently -- the listener abandons the whole
// distribution, the graph builder carries on with what it has -- and neither
// behaviour is the plan's to choose.
//---------------------------------------------------------------------------
void testUnmatchedMarkerIsReported()
{
    pf_StagingPlan::pf_StagingInput input = flatInput();
    input.nodes[0].sourceBytes =
        "var x binary;\n"
        "#@begin_constraints\n"
        "subto rmp_c1: x <= 1;\n";
    addChild(input, 10058ULL, 500ULL, "Sub_01.zpl", "var s;\n");

    const pf_StagingPlan::pf_StagingPlanResult plan = pf_StagingPlan::build(input);

    check(plan.masterStatus.size() == 1U, "one master, one status");
    check(plan.masterStatus[0] == pf_StagingPlan::MarkerStatus::UnmatchedBegin,
        "an unmatched #@begin_constraints is REPORTED on the master's status");
    checkEqualULL(plan.masterModuleId[0], 900ULL,
        "and the offending master is named, so a caller can say which");

    // The plan still produces its units: it reports, the executor abandons.
    check(!plan.units.empty(),
        "the plan still builds -- deciding what an unmatched marker means is the caller's");

    pf_StagingPlan::pf_StagingInput good = flatInput();
    addChild(good, 10058ULL, 500ULL, "Sub_01.zpl", "var s;\n");
    const pf_StagingPlan::pf_StagingPlanResult ok = pf_StagingPlan::build(good);
    check(ok.masterStatus[0] == pf_StagingPlan::MarkerStatus::Ok,
        "a paired region reports Ok");
}

//---------------------------------------------------------------------------
// The ORDER of the whole plan: masters deepest first, children before their
// master. Every unit is tagged with the master group it belongs to.
//---------------------------------------------------------------------------
void testUnitOrderAndGrouping()
{
    pf_StagingPlan::pf_StagingInput input = flatInput();
    addChild(input, 10048ULL, 600ULL, "A.zpl", "var a;\n");
    addChild(input, 10038ULL, 601ULL, "B.zpl", "var b;\n");

    const pf_StagingPlan::pf_StagingPlanResult plan = pf_StagingPlan::build(input);

    check(plan.units.size() == 3U, "two children and one master");
    checkEqualULL(plan.units[0].serviceId, 10048ULL, "children first, in walk order");
    checkEqualULL(plan.units[1].serviceId, 10038ULL, "then the second child");
    checkEqualULL(plan.units[2].serviceId, 1038ULL, "then the master");

    for (std::size_t i = 0; i < plan.units.size(); ++i)
    {
        check(plan.units[i].masterOrdinal == 0U,
            "every unit of one master shares its masterOrdinal, so the executor can "
            "check that master's marker status before executing any of them");
    }

    checkEqualULL(plan.units[0].rmpServiceId, 1038ULL,
        "a child's rmpServiceId is resolved from the HIERARCHY, not read back off a module");
    checkEqualULL(plan.units[0].level, 1ULL, "a child is recorded one level below its master");
    checkEqualULL(plan.units[2].level, 0ULL, "and the root master at level 0");

    check(plan.units[0].nodeIndex == 1U,
        "each unit names the view node it came from, so the executor can find the "
        "graph objects the adapter kept beside the view");
}

//---------------------------------------------------------------------------
// A LOCAL LEAF IS STAGED TO ITS MASTER.
//
// The one delivery change locality makes, and the one invariant it must not
// break, asserted together because they are the same claim from two sides:
//
//   * the master's unit carries the local child's WHOLE compile unit -- entry
//     name, entry bytes, engine and every data file -- which is what the
//     executor stamps as pf.local.<id>.*, on the pf.mid.subprob_source
//     precedent asserted in testMidHalves() above;
//   * NOT ONE BYTE of either compile unit moves. The child's unit is the unit
//     it would have been staged with remotely, and the master's entry bytes,
//     assocSubprobFiles, block order and data files are untouched.
//
// The CONTROL half is not decoration: a remote sibling in the same plan must
// carry none of it, or an implementation that marked every child would pass.
//---------------------------------------------------------------------------
void testLocalLeafIsStagedToItsMaster()
{
    // The same input twice, differing in ONE bool -- which is exactly the
    // difference between the two documents the fixture pair holds.
    pf_StagingPlan::pf_StagingInput remoteInput = flatInput();
    const std::size_t remoteA = addChild(remoteInput, 10058ULL, 500ULL,
                                         "Sub_01.zpl", "var s;\n");
    addChild(remoteInput, 10048ULL, 501ULL, "Sub_01.zpl", "var s;\n");
    remoteInput.nodes[remoteA].leafCarriedData.push_back(
        dataItem("choices.data", "c1\nc2\n", false));
    remoteInput.nodes[remoteA].leafCarriedData.push_back(
        dataItem("subprobs.data", "10058\n10048\n", true));

    pf_StagingPlan::pf_StagingInput localInput = remoteInput;
    localInput.nodes[remoteA].solveLocal   = true;
    localInput.nodes[remoteA].solverEngine = "highs";

    const pf_StagingPlan::pf_StagingPlanResult remotePlan =
        pf_StagingPlan::build(remoteInput);
    const pf_StagingPlan::pf_StagingPlanResult localPlan =
        pf_StagingPlan::build(localInput);

    //--- the mark ----------------------------------------------------------
    const pf_StagingPlan::pf_StagingUnit* const localLeaf = findUnit(localPlan, 10058ULL);
    const pf_StagingPlan::pf_StagingUnit* const remoteLeaf = findUnit(localPlan, 10048ULL);
    const pf_StagingPlan::pf_StagingUnit* const master = findUnit(localPlan, 1038ULL);

    check(localLeaf != NULL, "a local block STILL produces its own compile unit");
    check(localLeaf->solveLocal, "and that unit is marked local");
    check(remoteLeaf != NULL && !remoteLeaf->solveLocal,
        "the remote sibling in the same plan is NOT marked (the control)");

    //--- the delivery ------------------------------------------------------
    check(master != NULL, "the master produces its unit");
    check(master->localChildren.size() == 1U,
        "the master carries exactly its ONE local child");

    const pf_StagingPlan::LocalUnit& carried = master->localChildren[0];

    checkEqualULL(carried.blockId, 10058ULL,
        "the master names the local block by its id");
    checkEqual(carried.entryName, localLeaf->entryFileName,
        "pf.local.<id>.entry_name is the child unit's own entry name");
    checkEqual(carried.entryBytes, localLeaf->entryBytes,
        "pf.local.<id>.entry is the child unit's own entry BYTES, Z51 newline "
        "included -- the RMP compiles what the subproblem manager would have");
    checkEqual(carried.engineName, "highs",
        "pf.local.<id>.engine is the child module's pf.solver.engine");
    check(carried.dataFiles.size() == localLeaf->dataFiles.size(),
        "every data file of the child unit travels with it");
    for (std::size_t d = 0; d < carried.dataFiles.size(); ++d)
    {
        checkEqual(carried.dataFiles[d].logicalName,
                   localLeaf->dataFiles[d].logicalName,
            "a carried data file keeps the child's logical name");
        checkEqual(carried.dataFiles[d].bytes, localLeaf->dataFiles[d].bytes,
            "and its exact bytes -- Z16-narrowed once, by the child's own rule");
    }
    check(carried.dataFiles.size() == 2U,
        "the fixture's two collections both travelled");
    checkEqual(carried.dataFiles[1].bytes, "10058",
        "the narrowed subprobs.data the CHILD received, not the master's whole one");

    //--- THE INVARIANT: no compile unit moves -------------------------------
    const pf_StagingPlan::pf_StagingUnit* const remoteMaster =
        findUnit(remotePlan, 1038ULL);
    const pf_StagingPlan::pf_StagingUnit* const remoteChildUnit =
        findUnit(remotePlan, 10058ULL);

    check(remoteMaster != NULL && remoteChildUnit != NULL, "the remote plan builds");
    check(remoteMaster->localChildren.empty(),
        "the all-remote plan carries no local child (the control)");

    checkEqual(localLeaf->entryBytes, remoteChildUnit->entryBytes,
        "THE CHILD'S UNIT DOES NOT CHANGE WITH LOCALITY: same entry bytes");
    checkEqual(localLeaf->entryFileName, remoteChildUnit->entryFileName,
        "same entry name");
    check(localLeaf->dataFiles.size() == remoteChildUnit->dataFiles.size(),
        "same data file count");
    for (std::size_t d = 0; d < localLeaf->dataFiles.size(); ++d)
    {
        checkEqual(localLeaf->dataFiles[d].bytes, remoteChildUnit->dataFiles[d].bytes,
            "same data bytes");
    }
    check(localLeaf->conNameFormatFull == remoteChildUnit->conNameFormatFull
          && localLeaf->generateTbl == remoteChildUnit->generateTbl
          && localLeaf->storageModeHybrid == remoteChildUnit->storageModeHybrid,
        "same request flags");

    checkEqual(master->entryBytes, remoteMaster->entryBytes,
        "THE MASTER'S UNIT DOES NOT CHANGE WITH LOCALITY: same entry bytes");
    check(master->assocSubprobFiles.size() == remoteMaster->assocSubprobFiles.size(),
        "the master still carries the local child's template and data as "
        "associated files -- that is what generates its stub and its .block");
    for (std::size_t a = 0; a < master->assocSubprobFiles.size(); ++a)
    {
        checkEqual(master->assocSubprobFiles[a].fileName,
                   remoteMaster->assocSubprobFiles[a].fileName, "same assoc name");
        checkEqual(master->assocSubprobFiles[a].fileContent,
                   remoteMaster->assocSubprobFiles[a].fileContent, "same assoc bytes");
    }
    check(master->orderedChildServiceIds == remoteMaster->orderedChildServiceIds,
        "THE BLOCK ORDER DOES NOT CHANGE: a local block takes its block "
        "exactly where a remote one would");
    check(master->dataFiles.size() == remoteMaster->dataFiles.size(),
        "the master's request data files are unchanged in number");
    for (std::size_t d = 0; d < master->dataFiles.size(); ++d)
    {
        checkEqual(master->dataFiles[d].logicalName,
                   remoteMaster->dataFiles[d].logicalName, "same master data name");
        checkEqual(master->dataFiles[d].bytes,
                   remoteMaster->dataFiles[d].bytes, "same master data bytes");
    }
    check(localPlan.units.size() == remotePlan.units.size(),
        "and the same number of units is staged either way -- locality changes "
        "DELIVERY, not the plan's shape");

    //--- THE STAMP, key for key ---------------------------------------------
    //
    // The executor's whole share is a loop over this vector, so asserting it
    // asserts the attribute names a local block actually arrives under.
    const std::vector<std::pair<std::string, std::string> > stamp =
        pf_StagingPlan::localAttributes(*master);

    check(pf_StagingPlan::localAttributes(*remoteMaster).empty(),
        "an all-remote master is stamped with NOTHING (the control): no "
        "existing document's RMP_MODULE gains an attribute");

    check(stamp.size() == 1U + 3U + carried.dataFiles.size(),
        "one enumeration + entry_name/entry/engine + one per data file");

    checkEqual(stamp[0].first, "pf.local.ids", "the enumeration comes first");
    checkEqual(stamp[0].second, "10058", "and lists this master's one local block");

    checkEqual(stamp[1].first, "pf.local.10058.entry_name", "then the entry name");
    checkEqual(stamp[1].second, "10058.zpl", "which is Z50's minted name");

    checkEqual(stamp[2].first, "pf.local.10058.entry", "then the entry bytes");
    checkEqual(stamp[2].second, localLeaf->entryBytes,
        "which are the CHILD UNIT'S OWN entry bytes, not a re-derivation");

    checkEqual(stamp[3].first, "pf.local.10058.engine", "then the engine");
    checkEqual(stamp[3].second, "highs", "off the child module's pf.solver.engine");

    checkEqual(stamp[4].first, "pf.local.10058.data.choices.data",
        "then one attribute per data file, keyed by the child's logical name");
    checkEqual(stamp[4].second, "c1\nc2\n", "carrying its exact bytes");
    checkEqual(stamp[5].first, "pf.local.10058.data.subprobs.data",
        "in request order");
    checkEqual(stamp[5].second, "10058",
        "narrowed once, by the child's own Z16 pass");
}

//---------------------------------------------------------------------------
// roleText / producesUnit, which the dump and the harness both spell with.
//---------------------------------------------------------------------------
void testRoleHelpers()
{
    checkEqual(pf_StagingPlan::roleText(pf_StagingPlan::NodeRole::RootMaster), "rmp",
        "a root master is an rmp unit");
    checkEqual(pf_StagingPlan::roleText(pf_StagingPlan::NodeRole::MidMasterHalf), "rmp",
        "a mid's master half is an rmp unit too");
    checkEqual(pf_StagingPlan::roleText(pf_StagingPlan::NodeRole::PriceLeaf), "subprob",
        "a price leaf is a subprob unit");
    checkEqual(pf_StagingPlan::roleText(pf_StagingPlan::NodeRole::ResourceLeaf), "subprob",
        "so is a resource leaf");

    check(pf_StagingPlan::producesUnit(pf_StagingPlan::NodeRole::PriceLeaf),
        "a price leaf produces a unit");
    check(!pf_StagingPlan::producesUnit(pf_StagingPlan::NodeRole::MidSubHalf),
        "a mid's sub-half does NOT -- it is carried on the mid's own RMP_MODULE");
}

//---------------------------------------------------------------------------
// data.precision_exceeds_mps's text rule (the fallback:
// the literals as written, since the seam emits no LP form in process).
//---------------------------------------------------------------------------
void testPrecisionBeyondTheMpsWriter()
{
    checkEqualULL(pf_StagingPlan::significantDigits("123456789"), 9ULL, "nine digits");
    checkEqualULL(pf_StagingPlan::significantDigits("123456"), 6ULL, "six");
    checkEqualULL(pf_StagingPlan::significantDigits("1234560"), 6ULL,
        "trailing zeros are not precision");
    checkEqualULL(pf_StagingPlan::significantDigits("0.1234567"), 7ULL,
        "leading zeros are not precision");
    checkEqualULL(pf_StagingPlan::significantDigits("1e30"), 1ULL, "an exponent is scale");
    checkEqualULL(pf_StagingPlan::significantDigits("1.23457e+08"), 6ULL,
        "the writer's own output is six");
    checkEqualULL(pf_StagingPlan::significantDigits("0"), 0ULL, "zero has none");

    const std::vector<pf_StagingPlan::SourceFinding> nine =
        pf_StagingPlan::literalsBeyondMpsPrecision(
            "var q real >= 0;\n"
            "subto need: q >= 123456789;\n");
    checkEqualULL(nine.size(), 1ULL, "123456789 is refused");
    checkEqual(nine[0].text, "123456789", "as written");
    checkEqualULL(nine[0].line, 2ULL, "on the row's line");
    checkEqualULL(nine[0].digits, 9ULL, "with its digit count");

    check(pf_StagingPlan::literalsBeyondMpsPrecision(
              "subto a: x >= 123456;\nsubto b: x <= 1234560;\nsubto c: x <= 1e30;\n"
              "param cap := 1000000000;\nset I := {1 .. 20};\n").empty(),
        "six digits, trailing zeros, an exponent and a range pass");

    const std::vector<pf_StagingPlan::SourceFinding> frac =
        pf_StagingPlan::literalsBeyondMpsPrecision("minimize c: 0.1234567 * x;\n");
    checkEqualULL(frac.size(), 1ULL, "0.1234567 is refused");
    checkEqual(frac[0].text, "0.1234567", "as written");

    check(pf_StagingPlan::literalsBeyondMpsPrecision(
              "# 123456789 in a comment\nset S := { \"1234567\" };\n"
              "var x1234567 real;\nvar P0$20048$x3 real;\nsubto rmp_0010001: x1234567 >= 1;\n").empty(),
        "a comment, a string and a digit run inside a name are never literals");

    check(pf_StagingPlan::literalsBeyondMpsPrecision("minimize c: 1/3 * x;\n").empty(),
        "THE FALLBACK'S LIMIT: a computed coefficient (1/3) is outside"
        " the text rule");

    const std::vector<pf_StagingPlan::SourceFinding> data =
        pf_StagingPlan::literalsBeyondMpsPrecision("# ids and costs\n20048 3.5\n20038 2.123456789\n");
    checkEqualULL(data.size(), 1ULL, "a data file's long number is found, its ids are not");
    checkEqualULL(data[0].line, 3ULL, "on its line");
}

//---------------------------------------------------------------------------
// A SERVICE ID IS NEVER DATA. The id column of a
// per_service_id collection is exempt; nothing else is.
//---------------------------------------------------------------------------
void testServiceIdIsNeverData()
{
    check(pf_StagingPlan::literalsBeyondMpsPrecision("1234567\n7654321\n", true).empty(),
        "bigid-dw: seven-digit ids in a per_service_id collection are not counted");
    check(pf_StagingPlan::literalsBeyondMpsPrecision(
              "9007199254740993\r\n  9007199254740995\n", true).empty(),
        "hugeid-dw: ids beyond 2^53, CRLF and leading blanks, are not counted");
    check(pf_StagingPlan::literalsBeyondMpsPrecision("900000000000000001\n900000000000000002", true).empty(),
        "an eighteen-digit placement placeholder is never counted");

    const std::vector<pf_StagingPlan::SourceFinding> before =
        pf_StagingPlan::literalsBeyondMpsPrecision("1234567\n7654321\n");
    checkEqualULL(before.size(), 2ULL,
        "the RED: the same collection scanned as ordinary data counts both ids");

    const std::vector<pf_StagingPlan::SourceFinding> model =
        pf_StagingPlan::literalsBeyondMpsPrecision(
            "var x real;\nsubto c: 1234567 * x >= 1;\n", false);
    checkEqualULL(model.size(), 1ULL,
        "the same digits as a coefficient in a model are counted -- the column is exempt,"
        " not the number");

    const std::vector<pf_StagingPlan::SourceFinding> beside =
        pf_StagingPlan::literalsBeyondMpsPrecision(
            "# id cost\n1234567 2.123456789\n7654321 3.5\n", true);
    checkEqualULL(beside.size(), 1ULL, "a data column beside the id is counted");
    checkEqual(beside[0].text, "2.123456789", "and it is the data column's literal");
    checkEqualULL(beside[0].line, 2ULL, "on its line");

    check(!pf_StagingPlan::literalsBeyondMpsPrecision("1234567 1234567\n", true).empty(),
        "an id's digits in the SECOND field are data, and counted");
}

//---------------------------------------------------------------------------
// zimpl.maximize_unsupported's text rule.
//---------------------------------------------------------------------------
void testMaximizeIsFound()
{
    const std::vector<pf_StagingPlan::SourceFinding> maximise =
        pf_StagingPlan::maximizeObjectives(
            "var x[I] integer >= 0;\n"
            "maximize profit: sum <i> in I: 3 * x[i];\n"
            "subto cap: sum <i> in I: x[i] <= 3;\n");
    checkEqualULL(maximise.size(), 1ULL, "a maximise statement is found");
    checkEqual(maximise[0].text, "profit", "and its objective is named");
    checkEqualULL(maximise[0].line, 2ULL, "on its own line");

    check(pf_StagingPlan::maximizeObjectives(
              "var x real >= 0;\nminimize cost: 2 * x;\n").empty(),
        "a minimise model is not refused");

    check(pf_StagingPlan::maximizeObjectives(
              "# maximize the margin one day; not today\n"
              "var x real >= 0;\nminimize cost: 2 * x; # we could maximize\n").empty(),
        "a comment containing the word is not a statement");

    check(pf_StagingPlan::maximizeObjectives(
              "set S := { \"maximize\" };\nvar maximized real;\n"
              "minimize cost: maximized;\n").empty(),
        "nor is a string literal, nor an identifier that starts with it");

    const std::vector<pf_StagingPlan::SourceFinding> afterComment =
        pf_StagingPlan::maximizeObjectives(
            "var x real <= 4;\n# the objective:\n  maximize\ttotal :x;\n");
    checkEqualULL(afterComment.size(), 1ULL,
        "a statement after a comment line and leading blanks is still found");
    checkEqual(afterComment[0].text, "total", "with its name");
}

//---------------------------------------------------------------------------
// zimpl.second_objective's TEXT rule: objective statements
// counted over the files a compile unit carries (no compile).
//---------------------------------------------------------------------------
pf_StagingPlan::UnitSourceFile unitFile(const char* modelId, const char* name, const char* text)
{
    pf_StagingPlan::UnitSourceFile file;
    file.modelId = modelId;
    file.name    = name;
    file.text    = text;
    return file;
}

void testSecondObjectiveIsCountedOverTheUnit()
{
    // twoobj-dw's shape: the root includes a child template that carries its
    // own objective.
    const char* const root =
        "var x real >= 1 <= 4;\n"
        "minimize total_cost:\n  5 * x;\n"
        "#@begin_constraints\nsubto rmp_001: x <= 3;\n#@end_constraints\n"
        "include \"L0_sub.zpl\";\n";
    std::vector<pf_StagingPlan::UnitSourceFile> models;
    models.push_back(unitFile("root_master", "Pf.zpl", root));
    models.push_back(unitFile("tmpl_l0", "L0_sub.zpl",
        "subto sub000_001: x >= 1;\n\nminimize leaf_obj: 100 * x;\n"));

    // THE MASTER UNIT: its source, then the include resolved.
    const std::vector<pf_StagingPlan::UnitSourceFile> master =
        pf_StagingPlan::masterFileSet(models[0], models);
    checkEqualULL(master.size(), 2ULL, "the master's set is its source and the included template");
    const std::vector<pf_StagingPlan::UnitObjective> two = pf_StagingPlan::objectivesOfUnit(master);
    checkEqualULL(two.size(), 2ULL, "twoobj-dw's master unit carries TWO objective statements");
    check(two.size() == 2U && two[0].file == 0U && two[0].statement.name == "total_cost" &&
              two[0].statement.line == 2U && two[0].statement.sense == "minimize",
          "the first is the root's, named, on its line");
    check(two.size() == 2U && master[two[1].file].modelId == "tmpl_l0" &&
              two[1].statement.name == "leaf_obj" && two[1].statement.line == 3U,
          "the second is the template's -- the model the refusal points at");

    // THE PRICE LEAF UNIT: the master's stub, then its own source.
    std::vector<pf_StagingPlan::UnitSourceFile> leaf;
    leaf.push_back(unitFile("root_master", "Pf.zpl (the stub)",
                            pf_ZimplStaging::stubSourceOf(root).c_str()));
    leaf.push_back(models[1]);
    checkEqualULL(pf_StagingPlan::objectivesOfUnit(leaf).size(), 2ULL,
                  "the stub keeps the root's objective, so the leaf's unit carries two");

    // The same document with the template's objective removed is accepted.
    models[1].text = "subto sub000_001: x >= 1;\n";
    checkEqualULL(pf_StagingPlan::objectivesOfUnit(
                      pf_StagingPlan::masterFileSet(models[0], models)).size(), 1ULL,
                  "without the template's objective the unit carries one");

    // Two objectives in one model's own text.
    checkEqualULL(pf_StagingPlan::objectiveStatementsOf(
                      "var y real;\nminimize a: y;\nmaximize b : 2 * y;\n").size(), 2ULL,
                  "a model with two objectives in its own text carries two");

    // An include that resolves to no model is skipped (the deep review's).
    {
        const std::vector<pf_StagingPlan::UnitSourceFile> alone = pf_StagingPlan::masterFileSet(
            unitFile("m", "Pf.zpl", "minimize c: 1;\ninclude \"No_Such_Child.zpl\";\n"), models);
        checkEqualULL(alone.size(), 1ULL, "an unresolved include is skipped");
    }

    // A comment or a string mentioning the keyword is never a statement, and
    // neither is an identifier that starts with it.
    check(pf_StagingPlan::objectiveStatementsOf(
              "# minimize old: x;\nset S := { \"minimize z: 1\" };\n"
              "var minimized real;\nsubto c: minimized >= 0;\nminimize cost: minimized; # maximize\n")
              .size() == 1U,
          "comments, strings and identifiers are not objective statements");

    // The include names are read off the original bytes; a transitive include
    // is followed, and a cycle ends.
    {
        std::vector<pf_StagingPlan::UnitSourceFile> chain;
        chain.push_back(unitFile("a", "A.zpl", "minimize a: 1;\n# include \"C.zpl\";\ninclude \"B.zpl\";\n"));
        chain.push_back(unitFile("b", "B.zpl", "include \"C.zpl\";\ninclude \"A.zpl\";\n"));
        chain.push_back(unitFile("c", "C.zpl", "minimize c: 2;\n"));
        const std::vector<pf_StagingPlan::UnitSourceFile> set =
            pf_StagingPlan::masterFileSet(chain[0], chain);
        checkEqualULL(set.size(), 3ULL, "A includes B includes C; A again is not re-entered");
        checkEqualULL(pf_StagingPlan::objectivesOfUnit(set).size(), 2ULL,
                      "and the transitive template's objective is counted");
        checkEqualULL(pf_StagingPlan::includeNamesOf(chain[0].text).size(), 1ULL,
                      "a commented include is not an include");
    }
}

} // namespace

//---------------------------------------------------------------------------
// source.reserved_line: a line that IS one of
// the graph map's twelve markers, judged exactly as the map reader's getline and
// `aLine == "@.."` judge it.
//---------------------------------------------------------------------------
void testReservedLinesAreTheReadersMarkers()
{
    const std::vector<pf_StagingPlan::SourceFinding> em =
        pf_StagingPlan::reservedLines("param cap0 := 1;\n@em\nvar x binary;\n");
    checkEqualULL(em.size(), 1ULL, "a line exactly `@em` is reserved");
    checkEqual(em[0].text, "@em", "and the finding names the marker");
    checkEqualULL(em[0].line, 2ULL, "on its own line");

    check(pf_StagingPlan::reservedLines("x\n@em \n").empty(),
        "`@em ` (a trailing blank) is not a marker to the reader");
    check(pf_StagingPlan::reservedLines("x\n@em\r\ny\n").empty(),
        "`@em\\r` is not a marker to the reader (getline splits at '\\n' only)");
    check(pf_StagingPlan::reservedLines("# @em\n").empty(),
        "a marker in a comment is not a marker");
    check(pf_StagingPlan::reservedLines(" @em\n@emx\nset S := { \"@em\" };\n").empty(),
        "nor a leading blank, a longer line, or a string literal");

    checkEqualULL(pf_StagingPlan::graphMapMarkers().size(), 12ULL, "the reader has twelve markers");
    for (std::size_t m = 0U; m < pf_StagingPlan::graphMapMarkers().size(); ++m)
    {
        const std::string& marker = pf_StagingPlan::graphMapMarkers()[m];
        const std::vector<pf_StagingPlan::SourceFinding> found =
            pf_StagingPlan::reservedLines("1\n" + marker);
        check(found.size() == 1U && found[0].text == marker && found[0].line == 2U,
            "every marker is reserved, the last line without a newline included");
    }
    checkEqualULL(pf_StagingPlan::reservedLines("@bm\n@bs\n@bd").size(), 3ULL,
        "each reserved line is a finding");
}

int main()
{
    testMasterEntryIsUnstripped();
    testPriceLeafIsPrefaced();
    testResourceLeafIsNotPrefaced();
    testMidHalves();
    testBlockOrderIsAssociationOrder();
    testRepeatedServiceIdKeepsItsFirstBlock();
    testMasterDataOrderAndLastWins();
    testLeafDataNarrowing();
    testF5SubstringHazardIsRepaired();
    testF5PrefixPairNarrowsByWholeEntry();
    testUnmatchedMarkerIsReported();
    testUnitOrderAndGrouping();
    testLocalLeafIsStagedToItsMaster();
    testRoleHelpers();
    testPrecisionBeyondTheMpsWriter();
    testServiceIdIsNeverData();
    testMaximizeIsFound();
    testSecondObjectiveIsCountedOverTheUnit();
    testReservedLinesAreTheReadersMarkers();

    std::cout << "pf_StagingPlan tests passed (" << g_Checks << " checks)\n";
    return 0;
}
