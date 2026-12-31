//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_ResourceDrive_Tests -- the attribute reader and the .tbl alias table.
//
// WHY THIS IS WORTH A TARGET. Everything here sits on the path between a
// document and a running solver, and every failure mode of it is SILENT at the
// point it occurs: a boundary whose attributes are misread yields a child with
// no coupling names, which the manager then refuses with a message about the
// document rather than about the reading. The pf004b lane proves the whole
// chain; this proves the one link that has no other witness.
//
// It is also the unit that would break FIRST if the graph-map serialization
// changed its separator again -- see the '|' case below, which is a regression
// pin on a measured defect rather than an anticipated one.

#include "pf_ResourceDrive.h"

#include <cstdlib>
#include <iostream>
#include <set>
#include <string>

namespace
{

int g_Checks = 0;
int g_Failures = 0;

void check(bool condition, const std::string& what)
{
    ++g_Checks;
    if (condition) return;
    ++g_Failures;
    std::cout << "FAIL  " << what << "\n";
}

void add(pf_AttributeList& list, const std::string& name, const std::string& value)
{
    list.push_back(std::make_pair(name, value));
}

/** The attributes a pf004b-shaped resource MASTER module actually carries. */
pf_AttributeList masterAttributes()
{
    pf_AttributeList list;
    add(list, "pf.solver.engine", "cbc");
    add(list, "pf.boundary.cell_to_robot_a.paradigm", "resource_directed");
    add(list, "pf.boundary.cell_to_robot_a.binding", "benders");
    add(list, "pf.boundary.cell_to_robot_a.child_node", "robot_a");
    add(list, "pf.boundary.cell_to_robot_a.coupling_mode", "side_declaration");
    add(list, "pf.boundary.cell_to_robot_a.coupling_master_names", "y1|y2");
    add(list, "pf.boundary.cell_to_robot_a.epigraph_symbol", "pf_theta");
    add(list, "pf.boundary.cell_to_robot_a.child_service_ids", "10058");
    add(list, "pf.boundary.cell_to_robot_a.child_subprob_id", "4206988111653140145");
    add(list, "pf.boundary.cell_to_robot_b.paradigm", "resource_directed");
    add(list, "pf.boundary.cell_to_robot_b.binding", "benders");
    add(list, "pf.boundary.cell_to_robot_b.child_node", "robot_b");
    add(list, "pf.boundary.cell_to_robot_b.coupling_master_names", "z1|z2");
    add(list, "pf.boundary.cell_to_robot_b.child_service_ids", "10048");
    return list;
}

void testTheParadigmPredicate()
{
    std::cout << "-- the paradigm predicate\n";

    check(pf_AttributesSayResourceDirected(masterAttributes()),
          "a resource master's attributes say resource_directed");

    pf_AttributeList price;
    add(price, "pf.boundary.plant_to_leaf_l.paradigm", "price_directed");
    add(price, "pf.boundary.plant_to_leaf_l.binding", "dantzig_wolfe");
    check(!pf_AttributesSayResourceDirected(price),
          "a price module's attributes do NOT say resource_directed");

    // The empty case is the one that decides what an UNSTAMPED module does, and
    // it must be "price": every legacy module in the tree carries no boundary
    // attributes at all, and a predicate that defaulted the other way would put
    // the whole existing fleet into the Benders path.
    check(!pf_AttributesSayResourceDirected(pf_AttributeList()),
          "a module with no attributes is not resource-directed");

    // A near-miss spelling must NOT be read as resource. A silent yes here
    // would route a price module into a loop that publishes allocations.
    pf_AttributeList typo;
    add(typo, "pf.boundary.b.paradigm", "resource-directed");
    check(!pf_AttributesSayResourceDirected(typo),
          "a mis-spelled paradigm value is not accepted");
}

void testBoundariesAreReadInOrder()
{
    std::cout << "-- boundary reading\n";

    const std::vector<pf_ResourceBoundaryView> views =
        pf_ReadResourceBoundaries(masterAttributes());

    check(views.size() == 2U, "both resource boundaries are read");
    if (views.size() != 2U) return;

    // ORDER IS LOAD-BEARING: it sets each child's index, which is what the
    // response table arms slots by and what the structured cut lines name. A
    // reader that returned them in attribute order would give a different child
    // index on a different day.
    check(views[0].boundaryId == "cell_to_robot_a" &&
          views[1].boundaryId == "cell_to_robot_b",
          "boundaries come back in boundary-id order");

    check(views[0].binding == "benders", "the binding is read");
    check(views[0].couplingMode == "side_declaration", "the coupling mode is read");
    check(views[0].childNodeId == "robot_a", "the child node is read");
    check(views[0].epigraphSymbol == "pf_theta", "the epigraph symbol is read");
    check(views[1].epigraphSymbol.empty(),
          "a boundary with no epigraph declaration reports none");

    check(views[0].masterNames.size() == 2U &&
          views[0].masterNames[0] == "y1" &&
          views[0].masterNames[1] == "y2",
          "the master-side coupling names are split on '|'");
    check(views[1].masterNames.size() == 2U &&
          views[1].masterNames[0] == "z1" &&
          views[1].masterNames[1] == "z2",
          "the second boundary's own names are kept separate from the first's");

    check(views[0].childServiceIds.size() == 1U &&
          views[0].childServiceIds[0] == 10058ULL,
          "the child service id parses");
    check(views[0].childSubprobId == 4206988111653140145ULL,
          "a full 64-bit subproblem id parses without truncation");

    // A PRICE boundary on the same module is skipped entirely. This is the
    // factory shape's mixed module, and reading a price boundary as a resource one
    // would hand the loop a child with no coupling.
    pf_AttributeList mixed = masterAttributes();
    add(mixed, "pf.boundary.cell_to_legacy.paradigm", "price_directed");
    add(mixed, "pf.boundary.cell_to_legacy.binding", "dantzig_wolfe");
    check(pf_ReadResourceBoundaries(mixed).size() == 2U,
          "a price boundary on the same module is skipped");
}

void testTheChildSideCarriesBothVocabularies()
{
    std::cout << "-- both coupling vocabularies\n";

    pf_AttributeList child;
    add(child, "pf.boundary.cell_to_robot_a.paradigm", "resource_directed");
    add(child, "pf.boundary.cell_to_robot_a.parent_node", "cell");
    add(child, "pf.boundary.cell_to_robot_a.coupling_master_names", "y1|y2");
    add(child, "pf.boundary.cell_to_robot_a.coupling_child_names", "g1|g2");

    const std::vector<pf_ResourceBoundaryView> views = pf_ReadResourceBoundaries(child);
    check(views.size() == 1U, "the child's single boundary is read");
    if (views.empty()) return;

    check(views[0].parentNodeId == "cell", "the parent node is read on the child side");

    // INDEX ALIGNMENT is the whole contract: the child translates by position,
    // so a reader that dropped one entry from either list would pair y1 with g2.
    check(views[0].masterNames.size() == views[0].childNames.size(),
          "the two vocabularies are the same length");
    check(views[0].masterNames[0] == "y1" && views[0].childNames[0] == "g1",
          "the first pair is aligned");
    check(views[0].masterNames[1] == "y2" && views[0].childNames[1] == "g2",
          "the second pair is aligned");
}

void testABoundaryIdMayContainDots()
{
    std::cout << "-- boundary ids with dots\n";

    // Split on the LAST dot, not the first. Taking the first would read
    // "root.child" as a boundary called "root" with a field called
    // "child.paradigm", and every attribute of it would vanish silently.
    pf_AttributeList dotted;
    add(dotted, "pf.boundary.root.child.paradigm", "resource_directed");
    add(dotted, "pf.boundary.root.child.coupling_master_names", "a|b");

    const std::vector<pf_ResourceBoundaryView> views = pf_ReadResourceBoundaries(dotted);
    check(views.size() == 1U, "a dotted boundary id yields one boundary, not two");
    if (views.empty()) return;
    check(views[0].boundaryId == "root.child", "the dotted id is kept whole");
    check(views[0].masterNames.size() == 2U, "its coupling names still resolve");
}

void testTheSeparatorIsNotAComma()
{
    std::cout << "-- the '|' separator (regression pin)\n";

    // MEASURED, NOT ANTICIPATED. pf_GraphMap serializes the graph as a CSV
    // whose entries split on ',' and whose two tokens split on whitespace, so a
    // comma inside a VALUE terminates the entry: the first pf004b run aborted
    // the OverallProblem service with
    //     "The state is st_MOD_SUB, but firstToken = y2"
    // This pins the behaviour. A comma-separated value must come back as ONE name,
    // because that is what would actually reach this code if the separator ever
    // regressed -- the loader would have failed long before, and a reader that
    // quietly re-split on ',' would mask the next such defect.
    const std::vector<std::string> piped = pf_SplitAttributeList("y1|y2|y3");
    check(piped.size() == 3U, "'|' splits into three names");

    const std::vector<std::string> commas = pf_SplitAttributeList("y1,y2");
    check(commas.size() == 1U && commas[0] == "y1,y2",
          "a comma is NOT a separator");

    check(pf_SplitAttributeList("").empty(), "an empty value yields no names");
    check(pf_SplitAttributeList("|").empty(), "a lone separator yields no names");
    check(pf_SplitAttributeList(" y1 | y2 ").size() == 2U,
          "surrounding whitespace is trimmed");
}

void testTblAliases()
{
    std::cout << "-- the .tbl alias table\n";

    // The real shape, tab-separated, taken from tests/fixtures/pf002_Pf.tbl.
    const std::string tbl =
        "zimpl\tv\t0\tPATH_L@0\t\"PATH_LENGTHS$10058\"\n"
        "zimpl\tv\t1\tPATH_L@1\t\"PATH_LENGTHS$10048\"\n"
        "zimpl\tc\t0\trmp_001\t\"rmp_001\"\n"
        "zimpl\tv\t2\ty1\t\"y1\"\n";

    const std::map<std::string, std::string> aliases = pf_TblFullNameToMpsName(tbl);

    check(aliases.size() == 3U, "only the variable records are read (3 of 4 lines)");
    check(aliases.count("PATH_LENGTHS$10058") == 1U &&
          aliases.at("PATH_LENGTHS$10058") == "PATH_L@0",
          "an abbreviated name maps from its full name");
    check(aliases.count("rmp_001") == 0U,
          "a CONSTRAINT record is not read as a variable alias");

    // A short name is its own alias. This is the pf004b case, and it must be
    // harmless: the alias is registered only when it does not shadow a real MPS
    // column, so an identity entry changes nothing.
    check(aliases.count("y1") == 1U && aliases.at("y1") == "y1",
          "a short name maps to itself");

    // A .tbl that cannot be parsed yields an EMPTY map rather than an error:
    // the map is an alias table, and a model whose names are already short is
    // correct with no aliases at all.
    check(pf_TblFullNameToMpsName("").empty(), "an empty tbl yields no aliases");
    check(pf_TblFullNameToMpsName("garbage\n").empty(), "an unparseable tbl yields no aliases");
}

/**
 * THE UPWARD INTERFACE.
 *
 * The .tbl below is the pf005x mid's, in shape: two indexed interface columns
 * under the symbol the parent's stub declares (PICK), the two coupling names
 * this mid holds with its CHILDREN (g1, g2), and the epigraph. The whole point
 * of the rule is that the first two are the reply and the last three are not:
 * the parent has no column for g1, so a reply that names it is discarded whole
 * and the run reports a confident wrong optimum.
 */
void testTheUpwardInterfaceIsTheDeclaredSet()
{
    const std::string tbl =
        "zimpl\tv\t0\tPICK@0\t\"PICK$1048$m1\"\n"
        "zimpl\tv\t1\tPICK@1\t\"PICK$1048$m2\"\n"
        "zimpl\tv\t2\tg1\t\"g1\"\n"
        "zimpl\tv\t3\tg2\t\"g2\"\n"
        "zimpl\tv\t4\tpf_theta\t\"pf_theta\"\n"
        "zimpl\tc\t0\trmp_001\t\"rmp_001\"\n";

    pf_AttributeList stamped;
    add(stamped, "pf.solver.engine", "cbc");
    add(stamped, "pf.upward_interface_symbols", "PICK");

    // (i) the interface columns, and ONLY them.
    const std::set<std::string> names = pf_UpwardInterfaceNames(stamped, tbl);
    check(names.size() == 2U, "the upward interface is the two PICK columns");
    check(names.count("PICK$1048$m1") == 1U && names.count("PICK$1048$m2") == 1U,
          "both indexed columns of a stamped symbol are members");
    check(names.count("g1") == 0U && names.count("g2") == 0U,
          "a DOWNWARD coupling name is NOT in the upward reply: the "
          "parent has no column for it and discards the whole reply");
    check(names.count("pf_theta") == 0U, "the epigraph is not sent upward");
    check(names.count("rmp_001") == 0U, "a row is not a column");

    // (ii) a SCALAR interface symbol -- a full name with no '$' is its own base
    // symbol, so an unindexed interface variable is included like any other.
    pf_AttributeList scalar;
    add(scalar, "pf.upward_interface_symbols", "Q");
    const std::set<std::string> scalarNames =
        pf_UpwardInterfaceNames(scalar, "zimpl\tv\t0\tQ\t\"Q\"\n");
    check(scalarNames.size() == 1U && scalarNames.count("Q") == 1U,
          "a scalar interface symbol is a member of its own interface");

    // (iii) a stamped symbol that compiled to NO column contributes nothing,
    // and does so silently. At depth 4 the mid's master half declares the
    // grandparent's symbol too and Zimpl drops a variable that is in no row and
    // carries no objective coefficient; that is well-formed, not an error.
    pf_AttributeList twoSymbols;
    add(twoSymbols, "pf.upward_interface_symbols", "P0|P1");
    const std::set<std::string> deepNames = pf_UpwardInterfaceNames(
        twoSymbols,
        "zimpl\tv\t0\tP1@0\t\"P1$1058$x1\"\n"
        "zimpl\tv\t1\tP1@1\t\"P1$1058$x2\"\n"
        "zimpl\tv\t2\tg1\t\"g1\"\n");
    check(deepNames.size() == 2U &&
          deepNames.count("P1$1058$x1") == 1U && deepNames.count("P1$1058$x2") == 1U,
          "a stamped symbol this master compiled no column for yields nothing");

    // (iv) a name that is BOTH a coupling name and an interface symbol IS sent.
    // No fixture is shaped that way today, but the rule must not exclude it:
    // the set is defined by what the PARENT holds, and if the mid hands the
    // parent's own interface column down to a child as its allocation, that
    // column is still the one the parent expects an answer about.
    pf_AttributeList shared;
    add(shared, "pf.boundary.b1.paradigm", "resource_directed");
    add(shared, "pf.boundary.b1.coupling_master_names", "g1");
    add(shared, "pf.upward_interface_symbols", "g1");
    const std::set<std::string> sharedNames = pf_UpwardInterfaceNames(
        shared,
        "zimpl\tv\t0\tg1\t\"g1\"\n"
        "zimpl\tv\t1\tpf_theta\t\"pf_theta\"\n");
    check(sharedNames.size() == 1U && sharedNames.count("g1") == 1U,
          "a name that is both an allocation and the interface is sent upward");

    // (v) an ABSENT attribute yields an empty set. The caller refuses on it --
    // a mid with no interface cannot answer its parent -- so this must be
    // distinguishable, and the empty set is what carries that.
    pf_AttributeList bare;
    add(bare, "pf.solver.engine", "cbc");
    check(pf_UpwardInterfaceNames(bare, tbl).empty(),
          "no stamp yields no interface (the caller refuses, it does not reply)");
    check(pf_UpwardInterfaceNames(stamped, "").empty(),
          "a stamp over an empty .tbl yields no interface");

    // (vi) the separator is '|', never ','. pf_GraphMap serializes the graph as
    // a CSV, so a comma inside a value terminates the entry -- the same pin
    // testTheSeparatorIsNotAComma() puts on the coupling lists.
    pf_AttributeList commaJoined;
    add(commaJoined, "pf.upward_interface_symbols", "PICK,g1");
    const std::set<std::string> commaNames = pf_UpwardInterfaceNames(commaJoined, tbl);
    check(commaNames.empty(),
          "a comma-joined value is ONE symbol 'PICK,g1' and matches no column");

    pf_AttributeList pipeJoined;
    add(pipeJoined, "pf.upward_interface_symbols", "PICK|g1");
    const std::set<std::string> pipeNames = pf_UpwardInterfaceNames(pipeJoined, tbl);
    check(pipeNames.size() == 3U && pipeNames.count("g1") == 1U,
          "a '|'-joined value is two symbols");
}

/** The base-symbol reduction the manifest and the interface rule share. */
void testTheBaseSymbol()
{
    check(pf_BaseSymbolOf("PICK$1048$m1") == "PICK", "everything before the first '$'");
    check(pf_BaseSymbolOf("g1") == "g1", "a name with no '$' is its own symbol");
    check(pf_BaseSymbolOf("") == "", "an empty name reduces to nothing");
    check(pf_BaseSymbolOf("$x") == "", "a leading '$' leaves an empty symbol");
}

} // namespace

int main()
{
    std::cout << "pf_ResourceDrive_Tests\n";

    testTheParadigmPredicate();
    testBoundariesAreReadInOrder();
    testTheChildSideCarriesBothVocabularies();
    testABoundaryIdMayContainDots();
    testTheSeparatorIsNotAComma();
    testTblAliases();
    testTheBaseSymbol();
    testTheUpwardInterfaceIsTheDeclaredSet();

    std::cout << "----\n";
    if (g_Failures != 0)
    {
        std::cout << "FAIL  pf_ResourceDrive_Tests: " << g_Failures
                  << " of " << g_Checks << " check(s) failed\n";
        return 1;
    }
    std::cout << "PASS  pf_ResourceDrive_Tests: " << g_Checks << " check(s)\n";
    return 0;
}
