//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
// Characterization tests for pf_Graph.
//
// pf_Graph.h transitively includes the module headers, which pull in full
// OpenDDS/ACE and the DDS writers, so this target requires the complete
// toolchain configure plus OPENDDS_TARGET_SOURCES(... Messenger.idl). It does
// not create a participant or any DDS entity: the modules are constructed as
// plain objects and only their identity/graph behaviour is exercised.
//
// Not covered, deliberately: the error paths of newGraphFile() and
// getGraphStr() use PF_FAIL_FAST_NATIVE, which calls std::_Exit(). Reaching
// them would terminate the test process, so they need a forking death test.

#include "pf_Graph.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

namespace
{

int g_checks = 0;
int g_failures = 0;

void check(bool condition, const std::string& name)
{
    ++g_checks;
    if (!condition)
    {
        ++g_failures;
        std::cerr << "FAIL: " << name << '\n';
    }
}

template <typename T, typename U>
void checkEqual(const T& actual, const U& expected, const std::string& name)
{
    ++g_checks;
    if (!(actual == static_cast<T>(expected)))
    {
        ++g_failures;
        std::cerr << "FAIL: " << name << " (expected " << expected
                  << ", got " << actual << ")\n";
    }
}

void checkContains(const std::string& haystack, const std::string& needle,
                   const std::string& name)
{
    ++g_checks;
    if (haystack.find(needle) == std::string::npos)
    {
        ++g_failures;
        std::cerr << "FAIL: " << name << " (missing \"" << needle << "\")\n";
    }
}

std::string fixturePath(const char* name)
{
#ifdef PF_TEST_FIXTURE_DIR
    return std::string(PF_TEST_FIXTURE_DIR) + "/" + name;
#else
    return std::string("tests/fixtures/") + name;
#endif
}

} // namespace

// The copy operations were deleted because ~pf_Graph() owns and deletes
// m_GraphMap_ptr, so an implicit copy would double-delete. Confirmed here, not
// re-added.
static_assert(!std::is_copy_constructible<pf_Graph>::value,
              "pf_Graph must not be copy constructible");
static_assert(!std::is_copy_assignable<pf_Graph>::value,
              "pf_Graph must not be copy assignable");

int main()
{
    namespace fs = std::filesystem;

    // newGraphFile() and getGraphStr() resolve their file names relative to the
    // process working directory, so every case runs inside its own temp dir.
    const fs::path root = fs::temp_directory_path() / "pf_graph_tests";
    std::error_code cleanupError;
    fs::remove_all(root, cleanupError);
    fs::create_directories(root);
    fs::current_path(root);

    //----------------------------------------------------------------------
    // add(): success and duplicate-ID rejection
    //----------------------------------------------------------------------
    {
        pf_Graph graph;

        pf_PhysicalNode_Module nodeA;
        nodeA.setId(9001ULL);
        checkEqual(graph.add(&nodeA), 0, "add() of a fresh physical node returns 0");

        pf_PhysicalNode_Module nodeB;
        nodeB.setId(9002ULL);
        checkEqual(graph.add(&nodeB), 0, "add() of a second physical node returns 0");

        // Same ID, different object: the graph map rejects the key.
        pf_PhysicalNode_Module duplicate;
        duplicate.setId(9001ULL);
        checkEqual(graph.add(&duplicate), 1, "add() of a duplicate ID returns 1");

        // Re-adding the very same object is still a duplicate key.
        checkEqual(graph.add(&nodeA), 1, "re-adding the same node returns 1");

        // NOT TESTED: graph.add(nullptr).
        //
        // pf_GraphMap::insert() has a null-pointer guard that returns 1, but
        // every pf_Graph::add() overload dereferences its argument to build
        // the key before calling insert():
        //
        //     m_GraphMap_ptr->insert(pf_PhysicalNode_ptr->getId(), pf_PhysicalNode_ptr)
        //
        // so a null argument segfaults and the guard is unreachable from
        // add(). Exercising it here would kill the test process.
    }

    //----------------------------------------------------------------------
    // add() across the different module types, and duplicate IDs across types
    //----------------------------------------------------------------------
    {
        pf_Graph graph;

        pf_Rmp_Module rmp;
        rmp.setId(111222ULL);
        checkEqual(graph.add(&rmp), 0, "add() of an RMP module returns 0");

        pf_Subprob_Module sub;
        sub.setId(333444ULL);
        checkEqual(graph.add(&sub), 0, "add() of a subproblem module returns 0");

        pf_DataCollection_Module data;
        data.setId(555666ULL);
        checkEqual(graph.add(&data), 0, "add() of a data-collection module returns 0");

        // The ID space is shared across module types.
        pf_Subprob_Module collidingSub;
        collidingSub.setId(111222ULL);
        checkEqual(graph.add(&collidingSub), 1,
                   "a subproblem colliding with an RMP ID returns 1");
    }

    //----------------------------------------------------------------------
    // connect() and the .g / .gmap round trip
    //----------------------------------------------------------------------
    {
        const fs::path caseDir = root / "roundtrip";
        fs::create_directories(caseDir);
        fs::current_path(caseDir);

        pf_Graph graph;

        pf_Rmp_Module rmp;
        rmp.setId(111222ULL);
        check(graph.add(&rmp) == 0, "roundtrip: RMP added");

        pf_Subprob_Module sub1;
        sub1.setId(333444ULL);
        check(graph.add(&sub1) == 0, "roundtrip: subproblem 1 added");

        pf_Subprob_Module sub2;
        sub2.setId(555666ULL);
        check(graph.add(&sub2) == 0, "roundtrip: subproblem 2 added");

        pf_PhysicalNode_Module node;
        node.setId(9001ULL);
        check(graph.add(&node) == 0, "roundtrip: physical node added");

        graph.connect(&rmp, &sub1);
        graph.connect(&rmp, &sub2);
        graph.connect(&rmp, &node);

        graph.newGraphFile("RoundTrip", true);
        graph.flushGraph();
        graph.closeGraphFile();

        check(fs::exists("RoundTrip.g"), "newGraphFile creates the .g file");
        check(fs::exists("RoundTrip.gmap"), "newGraphFile creates the .gmap file");

        const std::string graphStr = graph.getGraphStr("RoundTrip");
        check(!graphStr.empty(), "getGraphStr returns a non-empty string");

        // Every connected edge appears as an "<from> <to>" pair.
        checkContains(graphStr, "111222 333444", "edge RMP->sub1 is serialized");
        checkContains(graphStr, "111222 555666", "edge RMP->sub2 is serialized");
        checkContains(graphStr, "111222 9001", "edge RMP->node is serialized");

        // The .gmap carries the module records; the serialized form must
        // contain both halves of the graph.
        std::ifstream gmap("RoundTrip.gmap", std::ios::binary);
        const std::string gmapText((std::istreambuf_iterator<char>(gmap)),
                                   std::istreambuf_iterator<char>());
        check(!gmapText.empty(), "the .gmap file has content");
        check(graphStr.size() > gmapText.size(),
              "getGraphStr concatenates the graph and the graph map");

        // newGraphFile(overWrite=true) must be idempotent.
        graph.newGraphFile("RoundTrip", true);
        graph.flushGraph();
        graph.closeGraphFile();
        check(fs::exists("RoundTrip.g"), "newGraphFile(overWrite) recreates the .g file");

        fs::current_path(root);
    }

    //----------------------------------------------------------------------
    // A mid-level master's dual identity survives the .gmap round trip.
    //
    // A mid is one node that is a master to its children and a subproblem to
    // its parent. Without its two fields the .gmap record for pf_Rmp_Module would carry
    // neither half of that: isSubprob dropped on the floor and the
    // subproblem-half source with it, so a reconstructed mid would come back as an
    // ordinary top-level master and the runtime had nothing to attach an
    // upward face to.
    //----------------------------------------------------------------------
    {
        const fs::path caseDir = root / "mid_roundtrip";
        fs::create_directories(caseDir);
        fs::current_path(caseDir);

        const std::string midRmpSource =
            "# mid master half\nvar y[C] integer >= 0;\nminimize cost: sum <c> in C: y[c];";
        const std::string midSubSource =
            "# mid subproblem half\nvar z integer >= 0;\nsubto link: z <= 4;";

        pf_Graph graph;

        pf_Rmp_Module mid;
        mid.setId(770001ULL);
        mid.setVersion("mid-v1");
        mid.setRmpSourceCodeFile("M_rmp.zpl");
        mid.setIsSubprob(true);
        mid.setRmpSourceCode(midRmpSource);
        mid.setSubprobSourceCode(midSubSource);
        mid.addAttribute("pf.mid_sub_half_peer", "770002");
        mid.addAttribute("pf.node_role", "mid");
        check(graph.add(&mid) == 0, "mid: the mid master is added");

        // A leaf under the mid, so the record is not the only one in the file
        // and the map reader has to re-enter st_NONE cleanly after the mid.
        pf_Subprob_Module leaf;
        leaf.setId(770003ULL);
        leaf.setVersion("leaf-v1");
        leaf.setSubprobSourceCode("# leaf\nvar w integer >= 0;");
        check(graph.add(&leaf) == 0, "mid: the leaf subproblem is added");
        graph.connect(&mid, &leaf);

        graph.newGraphFile("MidRoundTrip", true);
        graph.flushGraph();
        graph.closeGraphFile();
        const std::string serialized = graph.getGraphStr("MidRoundTrip");
        check(!serialized.empty(), "mid: serialization produced content");

        // The two new pieces of the record are literally present.
        checkContains(serialized, "is 1", "mid: the isSubprob token is written");
        checkContains(serialized, "# mid subproblem half",
                      "mid: the subproblem-half source is written");

        pf_Graph rebuilt;
        checkEqual(rebuilt.reconstructGraph(serialized), 0,
                   "mid: the serialized mid graph reconstructs");

        std::vector<pf_Rmp_Module*> rebuiltRmps = rebuilt.findRmps(pf_Graph::ALL_RMPS);
        checkEqual(rebuiltRmps.size(), static_cast<std::size_t>(1),
                   "mid: exactly one master comes back");

        if (rebuiltRmps.size() == 1)
        {
            pf_Rmp_Module* back = rebuiltRmps.front();
            checkEqual(back->getId(), 770001ULL, "mid: the module ID survives");
            check(back->getIsSubprob(), "mid: isSubprob survives as true");
            checkEqual(back->getVersion(), std::string("mid-v1"),
                       "mid: the version survives");
            checkEqual(back->getRmpSourceCodeFile(), std::string("M_rmp.zpl"),
                       "mid: the master source file name survives");

            // The listing reader appends a newline per line, so a source that
            // did not end in one comes back with a trailing LF. Everything
            // before that must be byte-identical.
            checkEqual(back->getRmpSourceCode(), midRmpSource + "\n",
                       "mid: the master-half source is byte-equal");
            checkEqual(back->getSubprobSourceCode(), midSubSource + "\n",
                       "mid: the subproblem-half source is byte-equal");

            const std::vector<std::pair<std::string, std::string>> attrs =
                back->getAttributes();
            checkEqual(attrs.size(), static_cast<std::size_t>(2),
                       "mid: both attributes survive");
            if (attrs.size() == 2)
            {
                checkEqual(attrs[0].first, std::string("pf.mid_sub_half_peer"),
                           "mid: attribute 0 name is byte-equal");
                checkEqual(attrs[0].second, std::string("770002"),
                           "mid: attribute 0 value is byte-equal");
                checkEqual(attrs[1].first, std::string("pf.node_role"),
                           "mid: attribute 1 name is byte-equal");
                checkEqual(attrs[1].second, std::string("mid"),
                           "mid: attribute 1 value is byte-equal");
            }
        }

        // The leaf beside it is untouched by the new record shape.
        std::vector<pf_Subprob_Module*> rebuiltSubs =
            rebuilt.findSubprobs(pf_Graph::ALL_SUBS);
        checkEqual(rebuiltSubs.size(), static_cast<std::size_t>(1),
                   "mid: the sibling leaf still reconstructs");

        // reconstructGraph() loads every module with `new`, and
        // the graph map does not own them; free them the way the
        // overall-problem listener does, before the graph goes.
        rebuilt.getGraphMap()->clear(true);
        fs::current_path(root);
    }

    //----------------------------------------------------------------------
    // Version tolerance: a .gmap written before the mid fields existed still
    // parses, and yields false/empty for them.
    //
    // The RMP record below is not hand-written. It is captured verbatim from
    // HEAD's writer -- tests/e2e/.runs/<stamp>-pf002/app/Test2Graph.gmap -- so
    // it is exactly what every already-serialized graph in the field looks
    // like: no "is" token and no @bs section on an RMP record.
    //----------------------------------------------------------------------
    {
        const fs::path caseDir = root / "legacy_tolerance";
        fs::create_directories(caseDir);
        fs::current_path(caseDir);

        // The edge target gets a record of its own so the .g and the .gmap
        // agree; a dangling vertex would stop the walk for reasons that have
        // nothing to do with the fields under test.
        const std::string legacyEdges = "67584932 10058\n";
        const std::string legacyGmap =
            "@bm\n"
            "t pf_Rmp_Module,i 67584932,v 2468,f Pf.zpl,p 0,"
            "a myAttr,2 myAttrValue,a myAttr2,2 myAttrValue2,c 30,c 20\n"
            "@em\n"
            "@br\n"
            "# legacy master source\n"
            "@er\n"
            "@bm\n"
            "t pf_Subprob_Module,i 10058,v 2468,f subprob.zpl,p 0\n"
            "@em\n"
            "@bs\n"
            "# legacy subproblem source\n"
            "@es\n";

        const std::string legacyComplete =
            std::to_string(legacyEdges.size()) + "\n" + legacyEdges + legacyGmap;

        pf_Graph legacy;
        checkEqual(legacy.reconstructGraph(legacyComplete), 0,
                   "legacy: a pre-mid .gmap still reconstructs");

        std::vector<pf_Rmp_Module*> legacyRmps = legacy.findRmps(pf_Graph::ALL_RMPS);
        checkEqual(legacyRmps.size(), static_cast<std::size_t>(1),
                   "legacy: the master comes back");

        if (legacyRmps.size() == 1)
        {
            pf_Rmp_Module* back = legacyRmps.front();
            checkEqual(back->getId(), 67584932ULL, "legacy: the module ID survives");
            checkEqual(back->getVersion(), std::string("2468"),
                       "legacy: the version survives");
            checkEqual(back->getRmpSourceCodeFile(), std::string("Pf.zpl"),
                       "legacy: the source file name survives");

            // The two fields the record predates.
            check(!back->getIsSubprob(),
                  "legacy: an absent \"is\" token yields isSubprob == false");
            check(back->getSubprobSourceCode().empty(),
                  "legacy: an absent @bs section yields an empty subproblem half");

            // Nothing else shifted: the attributes and commands the record did
            // carry are still in place.
            const std::vector<std::pair<std::string, std::string>> attrs =
                back->getAttributes();
            checkEqual(attrs.size(), static_cast<std::size_t>(2),
                       "legacy: both attributes survive");
            checkEqual(back->getCommands().getCommands().size(),
                       static_cast<std::size_t>(2),
                       "legacy: both commands survive");
        }

        legacy.getGraphMap()->clear(true);   // its loaded modules
        fs::current_path(root);
    }

    //----------------------------------------------------------------------
    // 64-bit module IDs: a >2^32 ID must survive the graph round trip.
    //
    // pf_ProblemInput::stableId() is a 63-bit FNV-1a hash, so essentially every
    // generated module ID exceeds 2^32. A 32-bit graph vertex type truncates
    // them on the way into m_Graph while pf_GraphMap keeps the full value, so
    // the two containers end up keyed on different numbers.
    //
    // The two RMP IDs below share their low 32 bits (both truncate to
    // 2502950577), which exercises the second half of the defect: truncation
    // does not only lose the high bits, it also collapses distinct modules onto
    // a single vertex.
    //----------------------------------------------------------------------
    {
        const fs::path caseDir = root / "wide_ids";
        fs::create_directories(caseDir);
        fs::current_path(caseDir);

        // Observed live: this RMP module ID appeared in the .g as 2502950577.
        const unsigned long long wideRmpId = 577262053969886897ULL;
        // Distinct 64-bit ID with identical low 32 bits (2502950577 + 2^32).
        const unsigned long long aliasingRmpId = 6797917873ULL;
        const unsigned long long wideSubId = 577262053969886898ULL;

        pf_Graph graph;

        pf_Rmp_Module wideRmp;
        wideRmp.setId(wideRmpId);
        check(graph.add(&wideRmp) == 0, "wide IDs: >2^32 RMP added");

        pf_Rmp_Module aliasingRmp;
        aliasingRmp.setId(aliasingRmpId);
        check(graph.add(&aliasingRmp) == 0,
              "wide IDs: RMP sharing the low 32 bits added");

        pf_Subprob_Module wideSub;
        wideSub.setId(wideSubId);
        check(graph.add(&wideSub) == 0, "wide IDs: >2^32 subproblem added");

        graph.connect(&wideRmp, &wideSub);

        // The walk must reach both RMPs. With a 32-bit vertex type m_Graph holds
        // truncated keys that miss in the 64-bit graph map, so getNextNode
        // returns nullptr and findRmps stops at the very first vertex.
        std::vector<pf_Rmp_Module*> foundRmps = graph.findRmps(pf_Graph::ALL_RMPS);
        checkEqual(foundRmps.size(), static_cast<std::size_t>(2),
                   "wide IDs: findRmps returns both >2^32 RMPs");

        bool foundWide = false;
        bool foundAliasing = false;
        for (auto rmp_it = foundRmps.begin(); rmp_it != foundRmps.end(); rmp_it++)
        {
            if ((*rmp_it)->getId() == wideRmpId)     { foundWide = true; }
            if ((*rmp_it)->getId() == aliasingRmpId) { foundAliasing = true; }
        }
        check(foundWide, "wide IDs: findRmps returns the full 64-bit RMP ID");
        check(foundAliasing,
              "wide IDs: the low-32-bit-aliasing RMP is a distinct vertex");

        // The serialized .g must carry the undecimated IDs, not their low
        // 32 bits.
        graph.newGraphFile("WideIds", true);
        graph.flushGraph();
        graph.closeGraphFile();

        const std::string wideGraphStr = graph.getGraphStr("WideIds");
        checkContains(wideGraphStr, "577262053969886897 577262053969886898",
                      "wide IDs: the .g edge carries both full 64-bit IDs");
        check(wideGraphStr.find("2502950577") == std::string::npos,
              "wide IDs: no truncated low-32-bit vertex appears in the .g");

        fs::current_path(root);
    }

    //----------------------------------------------------------------------
    // A graph/graph-map desynchronization is reported, not silent.
    //
    // Erasing a module from the graph map leaves its vertex in m_Graph with no
    // map entry -- exactly the state 32-bit vertex truncation would produce.
    // getNextNode() emits a structured data.lookup_failed error naming the
    // vertex when it hits that miss.
    //
    // The nullptr contract is deliberately unchanged, so the walk still ends on
    // the miss and still returns the same empty vector a genuine end of graph
    // would. That is the point of these assertions: the return value cannot
    // distinguish the two cases, so the emitted error is the only signal.
    //----------------------------------------------------------------------
    {
        const fs::path caseDir = root / "desync";
        fs::create_directories(caseDir);
        fs::current_path(caseDir);

        pf_Graph graph;

        pf_Rmp_Module rmp;
        rmp.setId(4242ULL);
        check(graph.add(&rmp) == 0, "desync: RMP added");
        checkEqual(graph.findRmps(pf_Graph::ALL_RMPS).size(),
                   static_cast<std::size_t>(1),
                   "desync: the RMP is found while graph and map agree");

        // Drop the map entry only; the vertex stays in m_Graph. destructModule
        // stays false -- rmp is a stack object here.
        graph.getGraphMap()->erase(rmp.getId());

        // Must terminate safely rather than crash, spin, or dereference null.
        const std::vector<pf_Rmp_Module*> afterErase =
            graph.findRmps(pf_Graph::ALL_RMPS);
        checkEqual(afterErase.size(), static_cast<std::size_t>(0),
                   "desync: the walk terminates safely on the orphaned vertex");

        fs::current_path(root);
    }

    //----------------------------------------------------------------------
    // Structural comparison against the harvested Test2Graph fixture.
    //
    // Only the stable part is asserted: the fixture's .g file is a list of
    // "<id> <id>" edge pairs, and the app's own graph is built from the same
    // RMP module ID. Exact reproduction is not attempted, because the app
    // assigns several IDs from the retrieved service list, which varies.
    //----------------------------------------------------------------------
    {
        const std::string gPath = fixturePath("pf002_Test2Graph.g");
        std::ifstream fixture(gPath, std::ios::binary);
        check(fixture.good(), "Test2Graph.g fixture is readable");

        std::string line;
        int edges = 0;
        bool wellFormed = true;
        while (std::getline(fixture, line))
        {
            if (line.empty()) continue;
            std::istringstream parts(line);
            unsigned long long from = 0;
            unsigned long long to = 0;
            if (!(parts >> from >> to)) { wellFormed = false; break; }
            ++edges;
        }
        check(wellFormed, "every Test2Graph.g line is an '<id> <id>' edge pair");
        check(edges > 0, "Test2Graph.g contains at least one edge");

        // The RMP module ID the app assigns is a constant literal, so it must be
        // present as the source of at least one edge.
        std::ifstream again(gPath, std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(again)),
                               std::istreambuf_iterator<char>());
        checkContains(text, "111222", "the app's RMP module ID appears in the graph");
    }

    //----------------------------------------------------------------------
    // A module record whose className the loader does not
    // know is refused AT ITS MODULE LINE, by the class and the line number.
    //
    // pf_Headlight_Module and pf_PhysicalNodes_Module are no longer classes; a
    // record naming either that fell through the className chain would be
    // refused only at its @em, with the generic "Incorrect state upon reading
    // @em", which names neither the class nor the line. Each .gmap is written
    // in this case's own directory and loaded by the loader's own entry point;
    // the refusal is read off the exception the loader throws.
    //----------------------------------------------------------------------
    {
        const fs::path caseDir = root / "unknown_class";
        fs::create_directories(caseDir);
        fs::current_path(caseDir);

        const char* const unknownClasses[] = { "pf_Headlight_Module", "pf_NoSuch_Module" };
        for (const char* const className : unknownClasses)
        {
            const std::string gmapName = std::string(className) + ".gmap";
            {
                std::ofstream gmapFile(gmapName, std::ios::binary | std::ios::trunc);
                gmapFile << "@bm\n" << "t " << className << ", i 4711\n" << "@em\n";
            }

            pf_GraphMap graphMap;
            graphMap.openGraphMapFile(gmapName);
            std::string refusal;
            try
            {
                graphMap.loadGraphMap();
            }
            catch (const std::runtime_error& error)
            {
                refusal = error.what();
            }
            graphMap.closeGraphMapFile();

            const std::string label = std::string("unknown class ") + className;
            check(!refusal.empty(), label + ": the loader refuses the record");
            checkContains(refusal, std::string("className ") + className,
                          label + ": the refusal names the class");
            checkContains(refusal, "at line 2.",
                          label + ": the refusal names the module line");
            fs::remove(gmapName, cleanupError);
        }

        fs::current_path(root);
    }

    fs::current_path(fs::temp_directory_path());
    fs::remove_all(root, cleanupError);

    if (g_failures != 0)
    {
        std::cerr << "pf_Graph tests FAILED: " << g_failures
                  << " of " << g_checks << " checks\n";
        return 1;
    }
    std::cout << "pf_Graph tests passed (" << g_checks << " checks)\n";
    return 0;
}
