//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_MonolithAssembler_Tests -- the assembly rules, over HAND-BUILT units.
//
//  tests/tools/monolith_oracle.sh is the end-to-end pin: it runs the real
//  binary over every document in the tree with a recorded oracle, compiles the
//  assembled model and solves it. What it CANNOT do is fail informatively --
//  an `agree=no` there says a number is wrong, not which rule broke.
//
//  So this target judges the four rules one at a time, over units built by
//  hand in a few lines each. It constructs no plan, compiles nothing, opens no
//  file and needs no solver, which is what keeps it in the unit;fast;public
//  class.
//
//  THE UNITS HERE ARE MINIATURES OF REAL ONES, and each names the fixture it
//  is a miniature of, so a reader can check the shape against something that
//  actually runs.
//

#include "pf_MonolithAssembler.h"

#include <cassert>
#include <cstdlib>
#include <cstdio>
#include <string>
#include <vector>

namespace
{

int g_Checks = 0;

void check(bool condition, const char* what)
{
    ++g_Checks;
    if (!condition)
    {
        std::fprintf(stderr, "pf_MonolithAssembler_Tests FAILED: %s\n", what);
        std::exit(1);   // a failed check ends the run with a failing status, whatever NDEBUG says
    }
}

bool contains(const std::string& haystack, const std::string& needle)
{
    return haystack.find(needle) != std::string::npos;
}

//---------------------------------------------------------------------------
//  Builders.
//---------------------------------------------------------------------------
// `parentService` is what pf_StagingPlan::build() copies into
// `parentRmpServiceId` for every MID master half (pf_StagingPlan.cpp, build(),
// from the graph walk's `node.parentServiceId`). It is LOAD-BEARING: the
// interface exemption walks UP from it, so a mid fixture that leaves it 0
// describes a mid with no parent, and its interface columns are namespaced. It
// is 0 for the root, which has none.
pf_StagingPlan::pf_StagingUnit makeUnit(
    pf_StagingPlan::NodeRole role,
    unsigned long long       serviceId,
    unsigned int             level,
    const std::string&       entryName,
    const std::string&       entryBytes,
    unsigned long long       parentService = 0ULL)
{
    pf_StagingPlan::pf_StagingUnit unit;
    unit.role               = role;
    unit.roleText           = pf_StagingPlan::roleText(role);
    unit.serviceId          = serviceId;
    unit.moduleId           = serviceId;
    unit.level              = level;
    unit.entryFileName      = entryName;
    unit.entryBytes         = entryBytes;
    unit.parentRmpServiceId = parentService;
    return unit;
}

void addFile(pf_StagingPlan::pf_StagingUnit& unit,
             const std::string& name, const std::string& bytes)
{
    pf_StagingPlan::UnitFile file;
    file.logicalName = name;
    file.bytes       = bytes;
    unit.dataFiles.push_back(file);
}

void addNode(pf_ProblemDefinition& problem,
             const std::string&    nodeId,
             pf_ServiceRole        role,
             unsigned long long    serviceId)
{
    pf_ProblemNodeSpec& node = problem.nodes[nodeId];
    node.id = nodeId;

    pf_ProblemServiceBindingSpec binding;
    binding.role = role;
    binding.placement.mode = pf_PlacementSpec::Mode::Explicit;
    binding.placement.explicitServiceIds.push_back(serviceId);
    node.services[role] = binding;
}

pf_ProblemBoundarySpec& addBoundary(
    pf_ProblemDefinition&     problem,
    const std::string&        id,
    const std::string&        parent,
    const std::string&        child,
    pf_DecompositionParadigm  paradigm,
    pf_DecompositionBinding   binding)
{
    pf_ProblemBoundarySpec& spec = problem.boundaries[id];
    spec.id           = id;
    spec.parentNodeId = parent;
    spec.childNodeId  = child;
    spec.paradigm     = paradigm;
    spec.binding      = binding;
    return spec;
}

void addCoupling(pf_ProblemBoundarySpec& boundary,
                 const std::string&      key,
                 const std::string&      parentSymbol,
                 const std::string&      childSymbol)
{
    pf_CouplingDeclaration declaration;
    declaration.couplingKey  = key;
    declaration.parentSymbol = parentSymbol;
    declaration.childSymbol  = childSymbol;
    boundary.couplingDeclarations.push_back(declaration);
}

//---------------------------------------------------------------------------
//  1. THE TEXT RULES, which everything else stands on.
//---------------------------------------------------------------------------
void testTheSplitterIsStringAware()
{
    // MEASURED, not invented: every per-child data read in this tree carries
    // `comment "#"`, so a splitter that treated '#' as a comment start
    // unconditionally would cut this statement in half and lose the read.
    const std::string source =
        "# a comment; with a semicolon in it\n"
        "set choices := {read \"choices.data\" as \"<1s,2s>\" comment \"#\"};\n"
        "var PICK[choices] binary;\n";

    const std::vector<std::string> statements =
        pf_MonolithAssembler::splitStatements(source);

    check(statements.size() == 2U, "the splitter found two statements");
    check(contains(statements[0], "comment \"#\""),
          "a '#' inside a string literal did not start a comment");
    check(!contains(statements[0], "a comment"),
          "a real comment line was dropped");
    check(statements[1] == "var PICK[choices] binary",
          "the second statement is the var declaration, trimmed");
}

void testRenamingSkipsStringLiterals()
{
    // A data file name lives inside a string. Renaming a COLUMN must never
    // retarget a read, and renaming is token-wise rather than substring-wise:
    // `PICKED` must survive a rename of `PICK`.
    const std::string source =
        "set s := {read \"PICK.data\" as \"<1s>\"};\n"
        "var PICK[s] binary;\n"
        "var PICKED[s] binary;\n";

    std::map<std::string, std::string> renames;
    renames["PICK"] = "s99_PICK";

    const std::string out = pf_MonolithAssembler::rewriteIdentifiers(source, renames);

    check(contains(out, "\"PICK.data\""), "the data file name inside the string is untouched");
    check(contains(out, "var s99_PICK[s] binary"), "the column was renamed");
    check(contains(out, "var PICKED[s] binary"), "PICKED was NOT renamed -- tokens, not substrings");
}

void testIncludesAreInlinedOnceAndReported()
{
    std::vector<pf_StagingPlan::UnitFile> files;
    {
        pf_StagingPlan::UnitFile file;
        file.logicalName = "Sub_01.zpl";
        file.bytes       = "subto sub000_001: X == 1;\n";
        files.push_back(file);
    }

    std::vector<std::string> unresolved;
    const std::string out = pf_MonolithAssembler::inlineIncludes(
        "var X binary;\ninclude \"Sub_01.zpl\";\ninclude \"Sub_01.zpl\";\n",
        files, unresolved);

    check(unresolved.empty(), "every include resolved");
    check(contains(out, "subto sub000_001"), "the template was spliced in");
    std::size_t occurrences = 0;
    for (std::size_t at = out.find("sub000_001"); at != std::string::npos;
         at = out.find("sub000_001", at + 1)) ++occurrences;
    check(occurrences == 1U, "a name included twice is spliced ONCE");

    std::vector<std::string> missing;
    pf_MonolithAssembler::inlineIncludes("include \"Nope.zpl\";\n", files, missing);
    check(missing.size() == 1U && missing[0] == "Nope.zpl",
          "an include the unit does not carry is REPORTED rather than dropped");
}

//---------------------------------------------------------------------------
//  2. RULE (a) -- FLAT AND NESTED PRICE / DANTZIG-WOLFE.
//
//  A miniature of pf003m: a root master over one MID, the mid over one leaf.
//  It reproduces the three things the real fixture proves -- the mid's unit
//  MUST be merged, the mid's own objective must NOT be, and the interface
//  column PICK must stay ONE column across the two levels.
//---------------------------------------------------------------------------
void testNestedPriceMergesTheMidAndKeepsOneObjective()
{
    pf_ProblemDefinition problem;
    problem.problemId = "mini_nested";
    problem.rootNodeId = "root";
    addNode(problem, "root", pf_ServiceRole::PriceMaster,     1038ULL);
    addNode(problem, "mid",  pf_ServiceRole::PriceMaster,     1048ULL);
    addNode(problem, "mid",  pf_ServiceRole::PriceSubproblem, 1048ULL);
    addNode(problem, "leaf", pf_ServiceRole::PriceSubproblem, 10058ULL);
    addBoundary(problem, "root_to_mid", "root", "mid",
                pf_DecompositionParadigm::PriceDirected,
                pf_DecompositionBinding::DantzigWolfe);
    addBoundary(problem, "mid_to_leaf", "mid", "leaf",
                pf_DecompositionParadigm::PriceDirected,
                pf_DecompositionBinding::DantzigWolfe);

    std::vector<pf_StagingPlan::pf_StagingUnit> units;

    // Plan order is masters DEEPEST first, so the mid is listed before the
    // root here exactly as pf_StagingPlan::build() emits them.
    pf_StagingPlan::pf_StagingUnit mid = makeUnit(
        pf_StagingPlan::NodeRole::MidMasterHalf, 1048ULL, 1U, "Pf.zpl",
        "var PICK[mid_options] binary;\n"
        "var CPICK[inner] binary;\n"
        "minimize mid_inner: 10 * CPICK[1];\n"
        "subto rmp_001: CPICK[1] <= 1;\n"
        "include \"Inner_Sub_01.zpl\";\n",
        1038ULL);
    addFile(mid, "Inner_Sub_01.zpl", "subto sub000_001: CPICK[1] == 1;\n");
    addFile(mid, "shared.data", "MID\n");
    units.push_back(mid);

    pf_StagingPlan::pf_StagingUnit root = makeUnit(
        pf_StagingPlan::NodeRole::RootMaster, 1038ULL, 0U, "Pf.zpl",
        "var PICK[mid_options] binary;\n"
        "minimize total_cost: 2 * PICK[1];\n"
        "subto rmp_001: PICK[1] <= 1;\n");
    addFile(root, "shared.data", "ROOT\n");
    units.push_back(root);

    const pf_MonolithAssembler::Result result =
        pf_MonolithAssembler::assemble(units, problem);

    check(result.ok, "the nested price document assembled");

    // The mid's rows are there, namespaced.
    check(contains(result.zimplText, "subto s1048_rmp_001"),
          "the mid's own coupling row is merged, namespaced by its service id");
    check(contains(result.zimplText, "subto s1048_sub000_001"),
          "the mid's per-child template is merged through its include");
    check(contains(result.zimplText, "subto rmp_001"),
          "the root's row keeps its own spelling");

    // ONE objective, and it is the root's.
    check(contains(result.zimplText, "2 * PICK[1]"), "the root's objective survived");
    check(!contains(result.zimplText, "10 * CPICK"),
          "the MID's own objective did NOT: an inner campaign replaces it with the"
          " reduced costs arriving from above");
    std::size_t objectives = 0;
    for (std::size_t at = result.zimplText.find("minimize"); at != std::string::npos;
         at = result.zimplText.find("minimize", at + 1)) ++objectives;
    check(objectives == 1U, "the monolith declares exactly ONE objective");

    // The interface column is ONE column.
    check(!contains(result.zimplText, "s1048_PICK"),
          "PICK is INTERFACE -- an ancestor declared it, so the mid's redeclaration"
          " is dropped rather than namespaced");
    check(contains(result.zimplText, "var s1048_CPICK"),
          "the mid's private column IS namespaced");

    // The data collision.
    bool sawRoot = false, sawMid = false;
    for (std::size_t i = 0; i < result.dataFiles.size(); ++i)
    {
        if (result.dataFiles[i].name == "shared.data" &&
            result.dataFiles[i].bytes == "ROOT\n") sawRoot = true;
        if (result.dataFiles[i].name == "s1048_shared.data" &&
            result.dataFiles[i].bytes == "MID\n") sawMid = true;
    }
    check(sawRoot && sawMid,
          "two units carrying DIFFERENT bytes under one name both survive, the"
          " second under a namespaced name");
    check(contains(result.zimplText, "monolith of mini_nested"),
          "the header names the document");
}

//---------------------------------------------------------------------------
//  THE SENSE IS THE AUTHOR'S.
//
//  A miniature of tests/fixtures/bh2/max-dw: a flat price root whose objective
//  is MAXIMIZE.  The monolith is the document as written, so it maximizes; a
//  monolith that minimized a maximize document would report its MINIMUM as the
//  oracle.  The minimize twin is unchanged, byte for byte in its objective line.
//---------------------------------------------------------------------------
std::string assembleFlatPriceRoot(const std::string& keyword)
{
    pf_ProblemDefinition problem;
    problem.problemId  = "mini_sense";
    problem.rootNodeId = "root";
    addNode(problem, "root", pf_ServiceRole::PriceMaster,     1038ULL);
    addNode(problem, "leaf", pf_ServiceRole::PriceSubproblem, 10058ULL);
    addBoundary(problem, "root_to_leaf", "root", "leaf",
                pf_DecompositionParadigm::PriceDirected,
                pf_DecompositionBinding::DantzigWolfe);

    std::vector<pf_StagingPlan::pf_StagingUnit> units;
    units.push_back(makeUnit(
        pf_StagingPlan::NodeRole::RootMaster, 1038ULL, 0U, "Pf.zpl",
        "var P0[choices] binary;\n" +
        keyword + " total_value: 5 * P0[1] + 4 * P0[2];\n"
        "subto rmp_001: P0[1] + P0[2] <= 1;\n"));

    const pf_MonolithAssembler::Result result =
        pf_MonolithAssembler::assemble(units, problem);
    check(result.ok, "the flat price root assembled");
    return result.zimplText;
}

void testTheAuthoredSenseIsEmitted()
{
    const std::string maximized = assembleFlatPriceRoot("maximize");
    check(contains(maximized, "\nmaximize pf_monolith_objective:\n"),
          "a maximize root assembles into a MAXIMIZE monolith");
    check(!contains(maximized, "minimize"),
          "and nothing in it minimizes");
    check(contains(maximized, "(5 * P0[1] + 4 * P0[2])"),
          "the objective expression is the author's, unchanged");

    const std::string minimized = assembleFlatPriceRoot("minimize");
    check(contains(minimized, "\nminimize pf_monolith_objective:\n"),
          "a minimize root is unchanged");
    check(!contains(minimized, "maximize"),
          "and nothing in it maximizes");
}

//---------------------------------------------------------------------------
//  3. RULE (b) -- RESOURCE / BENDERS: the epigraph and the rename.
//
//  A miniature of pf004b, including its deliberate vocabulary difference: the
//  child calls the shared column g1 and the master calls it y1.
//---------------------------------------------------------------------------
void testBendersDropsTheEpigraphAndRenamesTheLinkingColumn()
{
    pf_ProblemDefinition problem;
    problem.problemId  = "mini_benders";
    problem.rootNodeId = "cell";
    addNode(problem, "cell",  pf_ServiceRole::ResourceMaster,     1038ULL);
    addNode(problem, "robot", pf_ServiceRole::ResourceSubproblem, 10058ULL);
    pf_ProblemBoundarySpec& boundary =
        addBoundary(problem, "cell_to_robot", "cell", "robot",
                    pf_DecompositionParadigm::ResourceDirected,
                    pf_DecompositionBinding::Benders);
    addCoupling(boundary, "slot_1",   "y1",       "g1");
    addCoupling(boundary, "epigraph", "pf_theta", "pf_theta");

    std::vector<pf_StagingPlan::pf_StagingUnit> units;
    units.push_back(makeUnit(
        pf_StagingPlan::NodeRole::RootMaster, 1038ULL, 0U, "Pf.zpl",
        "var y1 binary;\n"
        "var pf_theta real >= 0;\n"
        "minimize cell_cost: y1 + pf_theta;\n"
        "subto shared_slot: y1 <= 1;\n"
        "subto theta_floor: pf_theta >= 0;\n"));
    units.push_back(makeUnit(
        pf_StagingPlan::NodeRole::ResourceLeaf, 10058ULL, 1U, "10058.zpl",
        "var xa1 real >= 0;\n"
        "var g1 real >= 0;\n"
        "minimize robot_cost: 3 * xa1;\n"
        "subto a_need: xa1 + 2 * g1 >= 4;\n"));

    const pf_MonolithAssembler::Result result =
        pf_MonolithAssembler::assemble(units, problem);

    check(result.ok, "the flat Benders document assembled");
    check(!contains(result.zimplText, "var pf_theta"),
          "the epigraph COLUMN is dropped: a monolith sees the recourse and pays it");
    check(!contains(result.zimplText, "theta_floor"),
          "a row that mentions the epigraph goes with it");
    check(contains(result.zimplText, "(y1 + 0)"),
          "the epigraph is substituted by 0 in the objective, which keeps the"
          " author's expression shape, sign and coefficient");
    check(contains(result.zimplText, "3 * s10058_xa1"),
          "the child's recourse cost is ADDED -- benders_binding.md s2.2's"
          " UB = (master objective - theta) + sum of recourse costs");
    check(contains(result.zimplText, "xa1 + 2 * y1 >= 4"),
          "the child's linking column g1 was renamed to the master's y1 through"
          " the boundary's declarations");
    check(!contains(result.zimplText, "var g1"),
          "and its redeclaration was dropped, because y1 is already declared");
    check(contains(result.zimplText, "subto s10058_a_need"),
          "the child's row is namespaced by its service id");
}

//---------------------------------------------------------------------------
//  AN AUTHORED EPIGRAPH ROW IS TRANSLATED, NOT DROPPED.
//
//  A miniature of tests/fixtures/bh2/thetarow-ben: a Benders root over two
//  cells whose master carries `pf_theta <= 38.5`.  The loop enforces that row
//  against the children's recourse, so the monolith must too: in the row the
//  symbol stands for the TOTAL recourse, the sum of the two children's
//  objective expressions, multiplied by the row's own coefficient on it.  The
//  root's c_theta (2 here) weights the OBJECTIVE only -- theta IS the total.
//  The floor `pf_theta >= 0` is still dropped (see isEpigraphFloor).
//---------------------------------------------------------------------------
void testAnAuthoredEpigraphRowIsTranslatedOverBothChildren()
{
    pf_ProblemDefinition problem;
    problem.problemId  = "mini_thetarow";
    problem.rootNodeId = "cell";
    addNode(problem, "cell", pf_ServiceRole::ResourceMaster,     1038ULL);
    addNode(problem, "ra",   pf_ServiceRole::ResourceSubproblem, 10058ULL);
    addNode(problem, "rb",   pf_ServiceRole::ResourceSubproblem, 10068ULL);
    pf_ProblemBoundarySpec& toA =
        addBoundary(problem, "cell_to_ra", "cell", "ra",
                    pf_DecompositionParadigm::ResourceDirected,
                    pf_DecompositionBinding::Benders);
    addCoupling(toA, "slot_1",   "y1",       "g1");
    addCoupling(toA, "epigraph", "pf_theta", "pf_theta");
    pf_ProblemBoundarySpec& toB =
        addBoundary(problem, "cell_to_rb", "cell", "rb",
                    pf_DecompositionParadigm::ResourceDirected,
                    pf_DecompositionBinding::Benders);
    addCoupling(toB, "slot_1",   "y1",       "h1");
    addCoupling(toB, "epigraph", "pf_theta", "pf_theta");

    std::vector<pf_StagingPlan::pf_StagingUnit> units;
    units.push_back(makeUnit(
        pf_StagingPlan::NodeRole::RootMaster, 1038ULL, 0U, "Pf.zpl",
        "var y1 binary;\n"
        "var pf_theta real >= 0;\n"
        "minimize cell_cost: y1 + 2 * pf_theta;\n"
        "subto theta_cap: pf_theta <= 38.5;\n"
        "subto theta_mix: 2*pf_theta + y1 <= 40;\n"
        "subto theta_floor: pf_theta >= 0;\n"
        "subto shared_slot: y1 <= 1;\n"));
    units.push_back(makeUnit(
        pf_StagingPlan::NodeRole::ResourceLeaf, 10058ULL, 1U, "10058.zpl",
        "var xa1 real >= 0;\n"
        "var g1 real >= 0;\n"
        "minimize a_cost: 3 * xa1;\n"
        "subto a_need: xa1 + 2 * g1 >= 4;\n"));
    units.push_back(makeUnit(
        pf_StagingPlan::NodeRole::ResourceLeaf, 10068ULL, 1U, "10068.zpl",
        "var xb1 real >= 0;\n"
        "var h1 real >= 0;\n"
        "minimize b_cost: 5 * xb1;\n"
        "subto b_need: xb1 + 2 * h1 >= 4;\n"));

    const pf_MonolithAssembler::Result result =
        pf_MonolithAssembler::assemble(units, problem, 2.0);
    const std::string& text = result.zimplText;

    check(result.ok, "the two-cell Benders document assembled");
    check(contains(text,
              "subto theta_cap: ((3 * s10058_xa1) + (5 * s10068_xb1)) <= 38.5;"),
          "pf_theta <= 38.5 becomes a row over BOTH children's objective"
          " expressions");
    check(contains(text,
              "subto theta_mix: 2*((3 * s10058_xa1) + (5 * s10068_xb1)) + y1 <= 40;"),
          "2*pf_theta + y1 <= 40 becomes the DOUBLED sum plus y1: the row's own"
          " coefficient multiplies the total, c_theta does not");
    check(!contains(text, "theta_floor"),
          "the floor pf_theta >= 0 is dropped, as before");
    check(!contains(text, "pf_theta"),
          "no mention of the epigraph symbol survives anywhere");
    check(text.find("subto theta_cap") > text.find("var s10068_xb1"),
          "the translated row comes after the columns it names");
    check(contains(text, "2 * (3 * s10058_xa1)") && contains(text, "2 * (5 * s10068_xb1)"),
          "the OBJECTIVE still pays each child at the root's c_theta");
    check(contains(text, "subto shared_slot: y1 <= 1;"),
          "a row with no symbol is untouched");
}

//---------------------------------------------------------------------------
//  4. RULE (c) -- MIXED IS NOT A THIRD RULE.
//
//  A miniature of pf005x: a price ROOT over a MID, the mid a resource master
//  over one cell. The mid's objective is dropped by rule (a); the cell's
//  recourse cost goes with it, because the epigraph it stood for is the mid's.
//---------------------------------------------------------------------------
void testMixedDropsRecourseCostWithItsParentsObjective()
{
    pf_ProblemDefinition problem;
    problem.problemId  = "mini_mixed";
    problem.rootNodeId = "plant";
    addNode(problem, "plant", pf_ServiceRole::PriceMaster,        1038ULL);
    addNode(problem, "line",  pf_ServiceRole::PriceSubproblem,    1048ULL);
    addNode(problem, "line",  pf_ServiceRole::ResourceMaster,     1048ULL);
    addNode(problem, "cell",  pf_ServiceRole::ResourceSubproblem, 10048ULL);
    addBoundary(problem, "plant_to_line", "plant", "line",
                pf_DecompositionParadigm::PriceDirected,
                pf_DecompositionBinding::DantzigWolfe);
    pf_ProblemBoundarySpec& inner =
        addBoundary(problem, "line_to_cell", "line", "cell",
                    pf_DecompositionParadigm::ResourceDirected,
                    pf_DecompositionBinding::Benders);
    addCoupling(inner, "gate", "g_r1", "g_r1");

    std::vector<pf_StagingPlan::pf_StagingUnit> units;
    units.push_back(makeUnit(
        pf_StagingPlan::NodeRole::MidMasterHalf, 1048ULL, 1U, "Pf.zpl",
        "var RUN[o] binary;\n"
        "var g_r1 binary;\n"
        "var pf_theta real >= 0;\n"
        "minimize line_alloc: 0 * pf_theta;\n"
        "subto rmp_002: g_r1 == RUN[1];\n",
        1038ULL));
    units.push_back(makeUnit(
        pf_StagingPlan::NodeRole::RootMaster, 1038ULL, 0U, "Pf.zpl",
        "var RUN[o] binary;\n"
        "minimize plant_cost: 4 * RUN[1];\n"
        "subto rmp_001: RUN[1] <= 1;\n"));
    units.push_back(makeUnit(
        pf_StagingPlan::NodeRole::ResourceLeaf, 10048ULL, 2U, "10048.zpl",
        "var x1 real >= 0;\n"
        "var g_r1 real >= 0;\n"
        "minimize r1_cost: 7 * x1;\n"
        "subto r1_need: x1 + 2 * g_r1 >= 3;\n"));

    const pf_MonolithAssembler::Result result =
        pf_MonolithAssembler::assemble(units, problem);

    check(result.ok, "the mixed document assembled");
    check(contains(result.zimplText, "4 * RUN[1]"), "the ROOT's objective survived");
    check(!contains(result.zimplText, "7 * x1"),
          "the cell's recourse cost did NOT: its parent's objective was dropped, and"
          " the epigraph that cost stood for went with it (Z46, from the other side)");
    check(contains(result.zimplText, "x1 + 2 * g_r1 >= 3"),
          "the cell still contributes its FEASIBILITY rows, with the gate column"
          " spelled the mid's way");
    check(!contains(result.zimplText, "s1048_g_r1"),
          "g_r1 is a parentSymbol of a boundary the MID parents, so it is interface"
          " downward and is NOT namespaced -- namespacing it severs the link");
    check(contains(result.zimplText, "var s10048_x1"),
          "the cell's own private column IS namespaced");
}

//---------------------------------------------------------------------------
//  5. RULE (d) -- THE REFUSAL.
//---------------------------------------------------------------------------
void testAnUnsupportedBindingIsRefusedAtTheBoundary()
{
    pf_ProblemDefinition problem;
    problem.problemId  = "mini_lagrangian";
    problem.rootNodeId = "root";
    addNode(problem, "root", pf_ServiceRole::PriceMaster,     1038ULL);
    addNode(problem, "leaf", pf_ServiceRole::PriceSubproblem, 10058ULL);
    addBoundary(problem, "root_to_leaf", "root", "leaf",
                pf_DecompositionParadigm::PriceDirected,
                pf_DecompositionBinding::Lagrangian);

    std::vector<pf_StagingPlan::pf_StagingUnit> units;
    units.push_back(makeUnit(
        pf_StagingPlan::NodeRole::RootMaster, 1038ULL, 0U, "Pf.zpl",
        "var X binary;\nminimize c: X;\nsubto r: X <= 1;\n"));

    const pf_MonolithAssembler::Result result =
        pf_MonolithAssembler::assemble(units, problem);

    check(!result.ok, "a lagrangian binding is REFUSED, not approximated");
    check(result.zimplText.empty(), "and no partial monolith is produced");
    check(result.refusals.size() == 1U, "one refusal, one boundary");
    check(result.refusals[0].code == "monolith.unsupported_shape",
          "the code is the one the ratchet row names");
    check(result.refusals[0].pointer == "/topology/boundaries/root_to_leaf/binding",
          "the pointer names the smallest document node that decides the shape");
    check(contains(result.refusals[0].message, "lagrangian"),
          "the message names the binding it has no rule for");

    std::string error;
    check(!pf_MonolithAssembler::write(result, "/dev/null", error),
          "write() refuses to write a refused result");
    check(!error.empty(), "and says why");
}

void testARootlessPlanIsRefused()
{
    pf_ProblemDefinition problem;
    problem.problemId = "mini_rootless";

    std::vector<pf_StagingPlan::pf_StagingUnit> units;
    units.push_back(makeUnit(
        pf_StagingPlan::NodeRole::PriceLeaf, 10058ULL, 1U, "10058.zpl",
        "var X binary;\nsubto r: X <= 1;\n"));

    const pf_MonolithAssembler::Result result =
        pf_MonolithAssembler::assemble(units, problem);

    check(!result.ok, "a plan with no root master is refused");
    check(result.refusals.size() == 1U &&
          result.refusals[0].code == "monolith.unsupported_shape",
          "under the same code, because it is the same statement: no assembly rule");
}


//---------------------------------------------------------------------------
//  2b. THE INTERFACE IS UNIFIED AT EVERY LEVEL, NOT ONLY UNDER THE
//  ROOT.
//
//  THE DEFECT THIS PINS, stated as arithmetic rather than as text: an
//  exemption that looks up the AUTHORED name in a ledger whose keys
//  are EMITTED names breaks.  The root has no prefix, so one level down the two
//  spellings coincide and the lookup works; two levels down the level-1 mid
//  is recorded as `s1048_P1` while the level-2 unit asks about `P1`, the
//  lookup misses, and `P1` becomes a SECOND, UNRELATED variable `s1058_P1`.
//  The two mids then share no column, the deep subtree stops constraining the
//  shallow one, and the assembled model is a RELAXATION that always solves
//  cheaper: d4-dwdw-symphony 5.0 against a hand oracle of 7.0, d5 5.0 against
//  6.0, d6 4.0 against 5.0.
//
//  A three-master plan is the smallest shape that shows it: at two masters
//  every case is the root's.
//---------------------------------------------------------------------------
void testDeepNestUnifiesTheInterfaceAtEveryLevel()
{
    pf_ProblemDefinition problem;
    problem.problemId  = "mini_deep";
    problem.rootNodeId = "root";
    addNode(problem, "root", pf_ServiceRole::PriceMaster,     1038ULL);
    addNode(problem, "mid1", pf_ServiceRole::PriceMaster,     1048ULL);
    addNode(problem, "mid1", pf_ServiceRole::PriceSubproblem, 1048ULL);
    addNode(problem, "mid2", pf_ServiceRole::PriceMaster,     1058ULL);
    addNode(problem, "mid2", pf_ServiceRole::PriceSubproblem, 1058ULL);
    addNode(problem, "leaf", pf_ServiceRole::PriceSubproblem, 10058ULL);
    addBoundary(problem, "root_to_mid1", "root", "mid1",
                pf_DecompositionParadigm::PriceDirected,
                pf_DecompositionBinding::DantzigWolfe);
    addBoundary(problem, "mid1_to_mid2", "mid1", "mid2",
                pf_DecompositionParadigm::PriceDirected,
                pf_DecompositionBinding::DantzigWolfe);
    addBoundary(problem, "mid2_to_leaf", "mid2", "leaf",
                pf_DecompositionParadigm::PriceDirected,
                pf_DecompositionBinding::DantzigWolfe);

    std::vector<pf_StagingPlan::pf_StagingUnit> units;

    // Plan order is masters DEEPEST first; the assembly re-orders by level.
    // mid2 is the level-2 master.  P1 is its INTERFACE with mid1 -- mid1
    // authored it -- and P2 is its own inner column.  It also re-declares P0,
    // which the interface-closure rule makes every mid below level 1 carry.
    units.push_back(makeUnit(
        pf_StagingPlan::NodeRole::MidMasterHalf, 1058ULL, 2U, "Pf.zpl",
        "var P0[choices] binary;\n"
        "var P1[lv2_opts] binary;\n"
        "var P2[lv2_ch] binary;\n"
        "minimize lv2_inner: 9 * P2[1];\n"
        "subto rmp_003: P1[1] <= P2[1];\n",
        1048ULL));

    // mid1 is the level-1 master.  P0 is its interface with the ROOT, P1 its
    // own inner columns -- and the level below calls those P1 too.
    units.push_back(makeUnit(
        pf_StagingPlan::NodeRole::MidMasterHalf, 1048ULL, 1U, "Pf.zpl",
        "var P0[choices] binary;\n"
        "var P1[lv1_ch] binary;\n"
        "minimize lv1_inner: 8 * P1[1];\n"
        "subto rmp_002: P0[1] <= P1[1];\n",
        1038ULL));

    units.push_back(makeUnit(
        pf_StagingPlan::NodeRole::RootMaster, 1038ULL, 0U, "Pf.zpl",
        "var P0[choices] binary;\n"
        "minimize total_cost: 2 * P0[1];\n"
        "subto rmp_001: P0[1] <= 1;\n"));

    const pf_MonolithAssembler::Result result =
        pf_MonolithAssembler::assemble(units, problem);

    check(result.ok, "the three-master plan assembled");

    // P0: declared by the ROOT, exempted at BOTH mids, so it appears once and
    // never namespaced.  This is the part that already worked.
    check(contains(result.zimplText, "var P0[choices]"),
          "P0 is declared once, by the root");
    check(!contains(result.zimplText, "s1048_P0"),
          "the level-1 mid's P0 is the root's column, not a new one");
    check(!contains(result.zimplText, "s1058_P0"),
          "and so is the level-2 mid's -- the ancestor walk reaches the root"
          " from TWO levels down, which the old emitted-name lookup also did"
          " only because the root carries no prefix");

    // P1: declared by MID1, so mid2's redeclaration must be DROPPED and mid2's
    // rows must speak mid1's emitted spelling.  This is the defect.
    check(contains(result.zimplText, "var s1048_P1[lv1_ch]"),
          "mid1's own inner column IS namespaced -- the root never declared P1");
    check(!contains(result.zimplText, "var s1058_P1"),
          "mid2's P1 is INTERFACE with mid1, so it is NOT re-namespaced into a"
          " second unrelated variable");
    check(contains(result.zimplText, "subto s1058_rmp_003: s1048_P1[1]"),
          "and mid2's row references mid1's EMITTED spelling, which is what"
          " actually joins the two levels: leaving P1 merely unprefixed would"
          " name a variable no unit declares");

    // P2: mid2's own, and no ancestor authored it.
    check(contains(result.zimplText, "var s1058_P2[lv2_ch]"),
          "mid2's private column IS namespaced");

    // One objective, the root's, at three levels as at two.
    check(contains(result.zimplText, "2 * P0[1]"), "the root's objective survived");
    check(!contains(result.zimplText, "8 * ") && !contains(result.zimplText, "9 * "),
          "neither mid's objective did");
}

//---------------------------------------------------------------------------
//  2c. THE OTHER SIDE -- ANCESTORS ONLY, NEVER SIBLINGS.
//
//  Two mids in DIFFERENT branches may each author `P1` for their own inner
//  columns; they are two variables and unifying them would merge two
//  unrelated subtrees into one, which is a defect of exactly the same kind as
//  the one above and in the opposite direction.  The rule is therefore "the
//  declaring ANCESTOR, direct parent preferred", not "any unit that declared
//  the name" -- and this case is what makes the difference observable.
//---------------------------------------------------------------------------
void testTwoSiblingMidsKeepTheirOwnInnerColumnsApart()
{
    pf_ProblemDefinition problem;
    problem.problemId  = "mini_siblings";
    problem.rootNodeId = "root";
    addNode(problem, "root", pf_ServiceRole::PriceMaster,     1038ULL);
    addNode(problem, "midA", pf_ServiceRole::PriceMaster,     1048ULL);
    addNode(problem, "midA", pf_ServiceRole::PriceSubproblem, 1048ULL);
    addNode(problem, "midB", pf_ServiceRole::PriceMaster,     1058ULL);
    addNode(problem, "midB", pf_ServiceRole::PriceSubproblem, 1058ULL);
    addBoundary(problem, "root_to_midA", "root", "midA",
                pf_DecompositionParadigm::PriceDirected,
                pf_DecompositionBinding::DantzigWolfe);
    addBoundary(problem, "root_to_midB", "root", "midB",
                pf_DecompositionParadigm::PriceDirected,
                pf_DecompositionBinding::DantzigWolfe);

    std::vector<pf_StagingPlan::pf_StagingUnit> units;

    // BOTH mids are level 1 and BOTH are children of the ROOT: neither is an
    // ancestor of the other.
    units.push_back(makeUnit(
        pf_StagingPlan::NodeRole::MidMasterHalf, 1058ULL, 1U, "Pf.zpl",
        "var P0[choices] binary;\n"
        "var P1[b_ch] binary;\n"
        "minimize b_inner: 5 * P1[1];\n"
        "subto rmp_003: P0[2] <= P1[1];\n",
        1038ULL));
    units.push_back(makeUnit(
        pf_StagingPlan::NodeRole::MidMasterHalf, 1048ULL, 1U, "Pf.zpl",
        "var P0[choices] binary;\n"
        "var P1[a_ch] binary;\n"
        "minimize a_inner: 4 * P1[1];\n"
        "subto rmp_002: P0[1] <= P1[1];\n",
        1038ULL));
    units.push_back(makeUnit(
        pf_StagingPlan::NodeRole::RootMaster, 1038ULL, 0U, "Pf.zpl",
        "var P0[choices] binary;\n"
        "minimize total_cost: 2 * P0[1];\n"
        "subto rmp_001: P0[1] <= 1;\n"));

    const pf_MonolithAssembler::Result result =
        pf_MonolithAssembler::assemble(units, problem);

    check(result.ok, "the two-branch plan assembled");
    check(contains(result.zimplText, "var s1048_P1[a_ch]"),
          "branch A's inner columns keep their own namespace");
    check(contains(result.zimplText, "var s1058_P1[b_ch]"),
          "and so do branch B's: a SIBLING is not an ancestor, so the two P1s"
          " stay two variables over two different index sets");
    check(contains(result.zimplText, "subto s1048_rmp_002: P0[1] <= s1048_P1[1]"),
          "branch A's row speaks A's spelling");
    check(contains(result.zimplText, "subto s1058_rmp_003: P0[2] <= s1058_P1[1]"),
          "branch B's row speaks B's, and P0 -- the ROOT's column, an ancestor's"
          " -- is shared by both, which is the whole distinction");
}

//---------------------------------------------------------------------------
//  AN EPIGRAPH'S CEILING WRITTEN IN ITS DECLARATION IS KEPT.
//
//  The epigraph column is dropped: the children's cost stands in its place. An
//  upper bound written in the column's own declaration limits that cost as the
//  row `pf_theta <= bound` would, and the row form is translated; the bound
//  must not go with the column.
//---------------------------------------------------------------------------
void testTheEpigraphsCeilingIsKept()
{
    for (int withCeiling = 1; withCeiling >= 0; --withCeiling)
    {
        pf_ProblemDefinition problem;
        problem.problemId  = "mini_benders_ceiling";
        problem.rootNodeId = "cell";
        addNode(problem, "cell",  pf_ServiceRole::ResourceMaster,     1038ULL);
        addNode(problem, "robot", pf_ServiceRole::ResourceSubproblem, 10058ULL);
        pf_ProblemBoundarySpec& boundary =
            addBoundary(problem, "cell_to_robot", "cell", "robot",
                        pf_DecompositionParadigm::ResourceDirected,
                        pf_DecompositionBinding::Benders);
        addCoupling(boundary, "slot_1",   "y1",       "g1");
        addCoupling(boundary, "epigraph", "pf_theta", "pf_theta");

        std::vector<pf_StagingPlan::pf_StagingUnit> units;
        units.push_back(makeUnit(
            pf_StagingPlan::NodeRole::RootMaster, 1038ULL, 0U, "Pf.zpl",
            std::string("var y1 binary;\n")
                + (withCeiling ? "var pf_theta real >= 0 <= 1;\n" : "var pf_theta real >= 0;\n")
                + "minimize cell_cost: y1 + pf_theta;\n"
                  "subto theta_floor: pf_theta >= 0;\n"));
        units.push_back(makeUnit(
            pf_StagingPlan::NodeRole::ResourceLeaf, 10058ULL, 1U, "10058.zpl",
            "var xa1 real >= 0;\n"
            "var g1 real >= 0;\n"
            "minimize robot_cost: 3 * xa1;\n"
            "subto a_need: xa1 + 2 * g1 >= 4;\n"));

        const pf_MonolithAssembler::Result result = pf_MonolithAssembler::assemble(units, problem);
        check(result.ok, withCeiling ? "the document whose epigraph is declared `<= 1` assembled"
                                     : "the same document without the ceiling assembled (the control)");
        check(!contains(result.zimplText, "var pf_theta"), "the epigraph column is dropped either way");
        if (withCeiling)
        {
            check(contains(result.zimplText, "subto pf_theta_ceiling: ((3 * s10058_xa1)) <= 1;"),
                  "the ceiling is kept as a row on the child's recourse: the cost the epigraph stood for may not pass 1");
        }
        else
        {
            check(!contains(result.zimplText, "pf_theta_ceiling"), "a declaration with no ceiling adds no row");
        }
    }
}

//---------------------------------------------------------------------------
//  A DECLARATION THAT ALLOWS LESS THAN THE ONE KEPT IS NOT DROPPED.
//
//  A column two units share is declared once in the monolith: the level
//  above's. The level below's declaration of it is dropped -- which loses
//  nothing where it allows no less. Where it alone states a tighter bound or
//  an integer mark, dropping it changes the problem, and the shape is refused.
//---------------------------------------------------------------------------
pf_MonolithAssembler::Result assembleSharedColumn(const std::string& rootDeclaration, const std::string& midDeclaration)
{
    pf_ProblemDefinition problem;
    problem.problemId  = "mini_shared_column";
    problem.rootNodeId = "root";
    addNode(problem, "root", pf_ServiceRole::PriceMaster,     1038ULL);
    addNode(problem, "mid",  pf_ServiceRole::PriceMaster,     1048ULL);
    addNode(problem, "mid",  pf_ServiceRole::PriceSubproblem, 1048ULL);
    addBoundary(problem, "root_to_mid", "root", "mid",
                pf_DecompositionParadigm::PriceDirected,
                pf_DecompositionBinding::DantzigWolfe);
    std::vector<pf_StagingPlan::pf_StagingUnit> units;
    units.push_back(makeUnit(
        pf_StagingPlan::NodeRole::MidMasterHalf, 1048ULL, 1U, "Pf.zpl",
        midDeclaration + "\nminimize mid_cost: 0 * x;\nsubto rmp_002: x <= 10;\n", 1038ULL));
    units.push_back(makeUnit(
        pf_StagingPlan::NodeRole::RootMaster, 1038ULL, 0U, "Pf.zpl",
        rootDeclaration + "\nminimize total_cost: x;\nsubto rmp_001: x >= 0.5;\n"));
    return pf_MonolithAssembler::assemble(units, problem);
}

void testADroppedDeclarationMayNotAllowLess()
{
    {
        const pf_MonolithAssembler::Result result =
            assembleSharedColumn("var x real >= 0 <= 10;", "var x integer >= 0 <= 10;");
        check(!result.ok, "a column the level below alone marks integer is refused: one declaration cannot carry both");
        check(!result.refusals.empty() && contains(result.refusals[0].message, "allows less")
                  && contains(result.refusals[0].message, "'x'"),
              "and the refusal names the column and says why");
        if (!result.refusals.empty()) std::printf("      %s\n", result.refusals[0].message.c_str());
    }
    {
        const pf_MonolithAssembler::Result result =
            assembleSharedColumn("var x real >= 0 <= 10;", "var x real >= 1 <= 10;");
        check(!result.ok, "a column the level below alone holds at 1 or more is refused: the floor would be lost");
    }
    {
        const pf_MonolithAssembler::Result result =
            assembleSharedColumn("var x real >= 0 <= 10;", "var x real >= 0 <= 4;");
        check(!result.ok, "... or under a lower ceiling");
    }
    {
        const pf_MonolithAssembler::Result result =
            assembleSharedColumn("var x real >= 0 <= 10;", "var x real >= 0 <= 10;");
        check(result.ok && contains(result.zimplText, "var x real >= 0 <= 10;"),
              "the same domain at both levels assembles, declared once (the control)");
    }
    {
        const pf_MonolithAssembler::Result result =
            assembleSharedColumn("var x integer >= 1 <= 10;", "var x real >= 0;");
        check(result.ok && contains(result.zimplText, "var x integer >= 1 <= 10;"),
              "a level below that allows MORE loses nothing by the drop: the tighter declaration above is the one kept");
    }
    {
        const pf_MonolithAssembler::Result result =
            assembleSharedColumn("var x binary;", "var x integer >= 0 <= 1;");
        check(result.ok, "binary and integer over [0, 1] are one domain");
    }
}

//---------------------------------------------------------------------------
//  ONE DOWNWARD COUPLING NAME IN TWO BRANCHES IS REFUSED.
//
//  A symbol a node couples downward keeps its authored spelling. Two sibling
//  masters that each couple a column of their own, called the same, would be
//  given ONE column -- an equality nobody wrote.
//---------------------------------------------------------------------------
pf_MonolithAssembler::Result assembleTwoBranches(const std::string& symbolA, const std::string& symbolB)
{
    pf_ProblemDefinition problem;
    problem.problemId  = "mini_two_branches";
    problem.rootNodeId = "plant";
    addNode(problem, "plant", pf_ServiceRole::PriceMaster,        1038ULL);
    addNode(problem, "lineA", pf_ServiceRole::PriceSubproblem,    1048ULL);
    addNode(problem, "lineA", pf_ServiceRole::ResourceMaster,     1048ULL);
    addNode(problem, "lineB", pf_ServiceRole::PriceSubproblem,    1058ULL);
    addNode(problem, "lineB", pf_ServiceRole::ResourceMaster,     1058ULL);
    addNode(problem, "cellA", pf_ServiceRole::ResourceSubproblem, 10048ULL);
    addNode(problem, "cellB", pf_ServiceRole::ResourceSubproblem, 10058ULL);
    addBoundary(problem, "plant_to_lineA", "plant", "lineA",
                pf_DecompositionParadigm::PriceDirected, pf_DecompositionBinding::DantzigWolfe);
    addBoundary(problem, "plant_to_lineB", "plant", "lineB",
                pf_DecompositionParadigm::PriceDirected, pf_DecompositionBinding::DantzigWolfe);
    pf_ProblemBoundarySpec& innerA =
        addBoundary(problem, "lineA_to_cellA", "lineA", "cellA",
                    pf_DecompositionParadigm::ResourceDirected, pf_DecompositionBinding::Benders);
    addCoupling(innerA, "gate", symbolA, symbolA);
    pf_ProblemBoundarySpec& innerB =
        addBoundary(problem, "lineB_to_cellB", "lineB", "cellB",
                    pf_DecompositionParadigm::ResourceDirected, pf_DecompositionBinding::Benders);
    addCoupling(innerB, "gate", symbolB, symbolB);

    std::vector<pf_StagingPlan::pf_StagingUnit> units;
    units.push_back(makeUnit(
        pf_StagingPlan::NodeRole::MidMasterHalf, 1048ULL, 1U, "Pf.zpl",
        "var RUN[o] binary;\nvar " + symbolA + " real >= 0 <= 10;\nvar pf_theta real >= 0;\n"
        "minimize lineA_alloc: 0 * pf_theta;\nsubto rmp_002: " + symbolA + " >= 1;\n", 1038ULL));
    units.push_back(makeUnit(
        pf_StagingPlan::NodeRole::MidMasterHalf, 1058ULL, 1U, "Pf.zpl",
        "var RUN[o] binary;\nvar " + symbolB + " real >= 0 <= 10;\nvar pf_theta real >= 0;\n"
        "minimize lineB_alloc: 0 * pf_theta;\nsubto rmp_003: " + symbolB + " >= 2;\n", 1038ULL));
    units.push_back(makeUnit(
        pf_StagingPlan::NodeRole::RootMaster, 1038ULL, 0U, "Pf.zpl",
        "var RUN[o] binary;\nminimize plant_cost: 4 * RUN[1];\nsubto rmp_001: RUN[1] <= 1;\n"));
    units.push_back(makeUnit(
        pf_StagingPlan::NodeRole::ResourceLeaf, 10048ULL, 2U, "10048.zpl",
        "var xa real >= 0;\nvar " + symbolA + " real >= 0;\nminimize a_cost: 0 * xa;\nsubto a_need: xa + " + symbolA + " >= 1;\n"));
    units.push_back(makeUnit(
        pf_StagingPlan::NodeRole::ResourceLeaf, 10058ULL, 2U, "10058.zpl",
        "var xb real >= 0;\nvar " + symbolB + " real >= 0;\nminimize b_cost: 0 * xb;\nsubto b_need: xb + " + symbolB + " >= 2;\n"));
    return pf_MonolithAssembler::assemble(units, problem);
}

void testTwoBranchesDoNotShareACouplingName()
{
    {
        const pf_MonolithAssembler::Result result = assembleTwoBranches("P1", "P1");
        check(!result.ok, "two sibling masters that each couple a column called P1 downward are refused");
        check(!result.refusals.empty() && contains(result.refusals[0].message, "'P1'")
                  && contains(result.refusals[0].message, "not on one line of descent"),
              "and the refusal names the symbol and the two nodes");
        if (!result.refusals.empty()) std::printf("      %s\n", result.refusals[0].message.c_str());
    }
    {
        const pf_MonolithAssembler::Result result = assembleTwoBranches("P1_A", "P1_B");
        check(result.ok, "the same two branches with a name each assemble (the control)");
        check(contains(result.zimplText, "P1_A >= 1") && contains(result.zimplText, "P1_B >= 2"),
              "each branch's row speaks its own column");
    }
}

} // namespace

int main(int argc, char** argv)
{
    // An argument runs one named case alone.
    if (argc > 1)
    {
        const std::string which = argv[1];
        if (which == "epigraph_ceiling") testTheEpigraphsCeilingIsKept();
        else if (which == "tighter_domain") testADroppedDeclarationMayNotAllowLess();
        else if (which == "sibling_coupling") testTwoBranchesDoNotShareACouplingName();
        else { std::printf("usage: pf_MonolithAssembler_Tests [epigraph_ceiling|tighter_domain|sibling_coupling]\n"); return 2; }
        std::printf("pf_MonolithAssembler_Tests %s: %d checks\n", which.c_str(), g_Checks);
        return 0;
    }
    testTheSplitterIsStringAware();
    testRenamingSkipsStringLiterals();
    testIncludesAreInlinedOnceAndReported();
    testNestedPriceMergesTheMidAndKeepsOneObjective();
    testDeepNestUnifiesTheInterfaceAtEveryLevel();
    testTwoSiblingMidsKeepTheirOwnInnerColumnsApart();
    testTheAuthoredSenseIsEmitted();
    testBendersDropsTheEpigraphAndRenamesTheLinkingColumn();
    testAnAuthoredEpigraphRowIsTranslatedOverBothChildren();
    testMixedDropsRecourseCostWithItsParentsObjective();
    testAnUnsupportedBindingIsRefusedAtTheBoundary();
    testARootlessPlanIsRefused();
    testTheEpigraphsCeilingIsKept();
    testADroppedDeclarationMayNotAllowLess();
    testTwoBranchesDoNotShareACouplingName();

    std::printf("pf_MonolithAssembler tests passed (%d checks)\n", g_Checks);
    return 0;
}
