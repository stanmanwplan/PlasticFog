//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// Unit tests for pf_ZimplSource_Registry (ruling ZD3) and
// pf_ZimplArtifact_Cache (rulings ZD3/ZD4).
//
// What is being asserted, and why each assertion exists:
//
//   * ingestion really does derive identity from the problem-input layer.  A
//     definition assembled in memory -- the VerbAttachment pattern -- never
//     went through the codec, so the registry has to compute the SAME sha256
//     the codec would have computed.  If it minted anything of its own
//     the key it produced would not match pf_Hash::sha256 of the
//     bytes, and testIngestFromDefinition would fail.
//   * relations are DERIVED.  The test mutates nothing and asks twice; a
//     stored index would be the thing that could disagree with the topology.
//   * the pinning lifecycle is the whole of ZD3's temporary-vs-permanent
//     semantics, so it is exercised through the commit observer itself, in
//     commit order, and the source that revision 2 dropped is shown to become
//     evictable while the source it carried forward is shown not to.
//   * single flight is asserted twice: once deterministically, with a gated
//     producer that is provably still in flight when the second caller
//     arrives, and once against the REAL bridge, counting actual compile()
//     calls under two concurrent identical requests.
//   * the ZD4 default is asserted as an absence: the whole run happens with
//     HOME, TMPDIR and the XDG directories pointed at a sandbox this test
//     owns, and main() fails if a single byte lands in it.
//
// The compile fixtures are the committed parity goldens, so this test and
// tests/tools/zimpl_parity.sh assert against the same bytes.

#include "tests/unit/pf_TestSleep.h"
#include "pf_ZimplArtifact_Cache.h"
#include "pf_ZimplCompiler.h"
#include "pf_ZimplSource_Registry.h"

#include "pf_Hash.h"
#include "pf_Json.h"
#include "pf_ProblemInput.h"
#include "pf_ProblemInput_Manager.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>
#include <thread>
#include <unistd.h>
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

const char* const kFixtures = PF_ZIMPL_FIXTURE_DIR;

std::string g_SandboxRoot;   ///< must stay empty: the ZD4 default-never proof
std::string g_WorkRoot;      ///< where an explicit persistSnapshot() may write

std::string readFile(const std::string& path)
{
    std::string bytes;

    FILE* const file = std::fopen(path.c_str(), "rb");

    if (file == NULL)
        return bytes;

    char        buffer[8192];
    std::size_t read = 0U;

    while ((read = std::fread(buffer, 1, sizeof(buffer), file)) > 0U)
        bytes.append(buffer, read);

    (void)std::fclose(file);

    return bytes;
}

std::size_t countTree(const std::string& path)
{
    std::size_t entries = 0U;

    DIR* const dir = ::opendir(path.c_str());

    if (dir == NULL)
        return 0U;

    struct dirent* item = NULL;

    while ((item = ::readdir(dir)) != NULL)
    {
        const std::string name = item->d_name;

        if (name == "." || name == "..")
            continue;

        entries++;

        struct stat info;

        if (::stat((path + "/" + name).c_str(), &info) == 0 && S_ISDIR(info.st_mode))
            entries += countTree(path + "/" + name);
    }

    (void)::closedir(dir);

    return entries;
}

void removeTree(const std::string& path)
{
    DIR* const dir = ::opendir(path.c_str());

    if (dir != NULL)
    {
        struct dirent* item = NULL;

        while ((item = ::readdir(dir)) != NULL)
        {
            const std::string name = item->d_name;

            if (name == "." || name == "..")
                continue;

            const std::string child = path + "/" + name;

            struct stat info;

            if (::stat(child.c_str(), &info) == 0 && S_ISDIR(info.st_mode))
                removeTree(child);
            else
                (void)::unlink(child.c_str());
        }

        (void)::closedir(dir);
    }

    (void)::rmdir(path.c_str());
}

// -------------------------------------------------------------------------
// in-memory definitions, built the way pf_VerbAttachment_Tests builds them
// -------------------------------------------------------------------------

pf_ProblemServiceBindingSpec makeService(
    pf_ServiceRole                  role,
    const std::string&              modelRef,
    const std::vector<std::string>& dataRefs,
    std::uint64_t                   serviceId)
{
    pf_ProblemServiceBindingSpec service;

    service.role     = role;
    service.modelRef = modelRef;
    service.dataRefs = dataRefs;

    service.placement.mode = pf_PlacementSpec::Mode::Explicit;
    service.placement.explicitServiceIds.push_back(serviceId);

    return service;
}

pf_ProblemModelSpec makeModel(const std::string& id, const std::string& text)
{
    pf_ProblemModelSpec model;

    model.id                     = id;
    model.language               = "zimpl";
    model.source.kind            = pf_SourceKind::Inline;
    model.source.inlineText      = text;
    model.source.resolvedContent = text;

    return model;
}

pf_ProblemDataSpec makeData(const std::string& id, const std::string& text)
{
    pf_ProblemDataSpec data;

    data.id                     = id;
    data.format                 = "zimpl_data";
    data.source.kind            = pf_SourceKind::Inline;
    data.source.inlineText      = text;
    data.source.resolvedContent = text;

    return data;
}

pf_ProblemBoundarySpec makeBoundary(
    const std::string& id,
    const std::string& parent,
    const std::string& child)
{
    pf_ProblemBoundarySpec boundary;

    boundary.id           = id;
    boundary.parentNodeId = parent;
    boundary.childNodeId  = child;
    boundary.paradigm     = pf_DecompositionParadigm::PriceDirected;
    boundary.binding      = pf_DecompositionBinding::DantzigWolfe;

    return boundary;
}

/// The three-node tree the relation test needs: one price master over two
/// price subproblems, two boundaries.
pf_ProblemDefinition makeTree(
    std::uint64_t      revision,
    const std::string& masterText,
    const std::string& subText,
    const std::string& dataText)
{
    pf_ProblemDefinition problem;

    problem.problemId  = "zimpl_registry_tree";
    problem.version    = "1.0.0";
    problem.revision   = revision;
    problem.rootNodeId = "fleet";

    problem.models.emplace("rmp_master", makeModel("rmp_master", masterText));
    problem.models.emplace("subproblem_model", makeModel("subproblem_model", subText));
    problem.data.emplace("shared_data", makeData("shared_data", dataText));

    pf_ProblemNodeSpec fleet;

    fleet.id    = "fleet";
    fleet.role  = pf_ProblemNodeRole::Master;
    fleet.level = 0U;
    fleet.services.emplace(
        pf_ServiceRole::PriceMaster,
        makeService(
            pf_ServiceRole::PriceMaster,
            "rmp_master",
            std::vector<std::string>(1U, "shared_data"),
            1038U));

    problem.nodes.emplace(fleet.id, fleet);

    const std::uint64_t serviceIds[2] = { 10038U, 10048U };

    for (int index = 0; index < 2; ++index)
    {
        pf_ProblemNodeSpec vehicle;

        vehicle.id    = "vehicle_" + std::to_string(index + 1);
        vehicle.role  = pf_ProblemNodeRole::Subproblem;
        vehicle.level = 1U;
        vehicle.services.emplace(
            pf_ServiceRole::PriceSubproblem,
            makeService(
                pf_ServiceRole::PriceSubproblem,
                "subproblem_model",
                std::vector<std::string>(1U, "shared_data"),
                serviceIds[index]));

        problem.nodes.emplace(vehicle.id, vehicle);

        problem.boundaries.emplace(
            "fleet_to_" + vehicle.id,
            makeBoundary("fleet_to_" + vehicle.id, "fleet", vehicle.id));
    }

    return problem;
}

/// Deliver one commit to an observer without going through the manager's
/// submission path: ZD3's pinning contract is about commit ORDER, and the
/// order is what is under test.
void deliverCommit(
    const pf_ProblemInput_Manager::Observer& observer,
    const pf_ProblemDefinition&              problem,
    std::uint64_t                            previousRevision)
{
    pf_ProblemInput_Commit commit;

    commit.snapshot         = std::make_shared<const pf_ProblemDefinition>(problem);
    commit.previousRevision = previousRevision;
    commit.newRevision      = problem.revision;

    observer(commit);
}

// -------------------------------------------------------------------------
// a compile request built from the committed parity fixture
// -------------------------------------------------------------------------

pf_ZimplCompileRequest makeFixtureRequest(const std::string& caseName, const std::string& entry)
{
    pf_ZimplCompileRequest request;

    request.entryFileName      = entry;
    request.conNameFormat      = pf_ZimplConNameForm::Full;
    request.context.problemId  = "pf002";
    request.context.serviceId  = "pf_ZimplRegistry_Tests";
    request.context.requestId  = caseName;

    const std::string inputs = std::string(kFixtures) + "/" + caseName + "/inputs";

    DIR* const dir = ::opendir(inputs.c_str());

    check(dir != NULL, "the fixture inputs directory can be opened");

    struct dirent* item = NULL;

    while ((item = ::readdir(dir)) != NULL)
    {
        const std::string name = item->d_name;

        if (name == "." || name == "..")
            continue;

        pf_ZimplVirtualFile file;

        file.logicalName = name;
        file.bytes       = readFile(inputs + "/" + name);

        if (name.size() > 4U && name.compare(name.size() - 4U, 4U, ".zpl") == 0)
            request.sourceFiles.push_back(file);
        else
            request.dataFiles.push_back(file);
    }

    (void)::closedir(dir);

    return request;
}

/// A registry holding the fixture's own model text, so a compile request's
/// files attribute to registered sources by content hash.
void registerFixtureSources(pf_ZimplSource_Registry& registry, std::uint64_t revision)
{
    const std::string masterText =
        readFile(std::string(kFixtures) + "/rmp_pf002/inputs/Pf.zpl");
    const std::string subText =
        readFile(std::string(kFixtures) + "/rmp_pf002/inputs/Sub_01.zpl");
    const std::string dataText =
        readFile(std::string(kFixtures) + "/rmp_pf002/inputs/rmp.data");

    check(!masterText.empty(), "the fixture model text is readable");

    (void)registry.registerProblem(makeTree(revision, masterText, subText, dataText));
}

/// A pf_ZimplCompiler that counts what reaches the backend.  This is the test
/// hook the single-flight assertion needs, and it is a DECORATOR: the compile
/// it counts is a real one, so the count is a bridge-invocation count and not
/// a stub's tally.
class CountingCompiler : public pf_ZimplCompiler
{
public:
    explicit CountingCompiler(std::unique_ptr<pf_ZimplCompiler> inner)
        : m_Inner(std::move(inner))
    {
    }

    pf_ZimplCompileResult compile(const pf_ZimplCompileRequest& request) override
    {
        m_Count.fetch_add(1);

        return m_Inner->compile(request);
    }

    pf_ZimplBackendKind kind() const override
    {
        return m_Inner->kind();
    }

    int count() const
    {
        return m_Count.load();
    }

private:
    std::unique_ptr<pf_ZimplCompiler> m_Inner;
    std::atomic<int>                  m_Count{0};
};

// -------------------------------------------------------------------------
// 1. ingest from an in-memory definition
// -------------------------------------------------------------------------

void testIngestFromDefinition()
{
    pf_ZimplSource_Registry registry(1024U * 1024U);

    const pf_ProblemDefinition problem = makeTree(1U, "# master", "# sub", "1 2 3");

    const pf_ZimplRegistryIngest ingest = registry.registerProblem(problem);

    check(ingest.revision == 1U, "the ingest reports the definition's revision");
    check(ingest.sourcesSeen == 3U, "two models and one data source are seen");
    check(ingest.sourcesAdded == 3U, "all three are new");
    check(ingest.sourcesSkipped == 0U, "nothing is skipped when bytes are present");
    check(registry.residentCount() == 3U, "three sources are resident");

    const std::size_t expectedBytes =
        std::string("# master").size() + std::string("# sub").size() + std::string("1 2 3").size();

    check(registry.residentBytes() == expectedBytes, "the resident byte count is the source bytes");

    // The identity half is the problem-input layer's function over the
    // problem-input layer's bytes.  Nothing else would match.
    const std::string masterSha = pf_Hash::sha256("# master");

    const std::optional<pf_ZimplSourceView> view = registry.get("rmp_master", masterSha);

    check(view.has_value(), "the model is found under (modelId, sha256)");
    check(view->kind == pf_ZimplSourceKind::Model, "a model is ingested as a model");
    check(view->language == "zimpl", "the model's language is carried");
    check(view->content && *view->content == "# master", "the resolved bytes are carried");
    check(view->firstRevision == 1U && view->lastRevision == 1U, "the revision window is recorded");
    check(!view->pinned, "ingestion alone does not pin");
    check(view->byteSize == std::string("# master").size(), "the byte size is the content size");

    check(view->usages.size() == 1U, "the master model is used once");
    check(view->usages[0].nodeId == "fleet", "the master model is used at the root node");
    check(view->usages[0].role == pf_ServiceRole::PriceMaster, "under the price-master role");

    const std::optional<pf_ZimplSourceView> data =
        registry.get("shared_data", pf_Hash::sha256("1 2 3"));

    check(data.has_value(), "the data source is found under its own identity");
    check(data->kind == pf_ZimplSourceKind::Data, "a data spec is ingested as data");
    check(data->language == "zimpl_data", "the data format is carried in place of a language");
    check(data->usages.size() == 3U, "the shared data source is used at all three nodes");

    // A source with neither bytes nor a supplied hash cannot be given an
    // identity without inventing one, so it is skipped and counted.
    pf_ProblemDefinition empty;

    empty.problemId = "zimpl_registry_empty";
    empty.revision  = 2U;
    empty.models.emplace("hollow", pf_ProblemModelSpec());

    const pf_ZimplRegistryIngest second = registry.registerProblem(empty);

    check(second.sourcesSeen == 1U, "the hollow source is seen");
    check(second.sourcesSkipped == 1U, "the hollow source is skipped, not invented");
    check(second.sourcesAdded == 0U, "nothing is added for it");
}

// -------------------------------------------------------------------------
// 2. (modelId, sha256) hit and miss
// -------------------------------------------------------------------------

void testHitAndMiss()
{
    pf_ZimplSource_Registry registry(1024U * 1024U);

    (void)registry.registerProblem(makeTree(1U, "# master", "# sub", "1 2 3"));

    const std::string masterSha = pf_Hash::sha256("# master");
    const std::string subSha    = pf_Hash::sha256("# sub");

    check(registry.get("rmp_master", masterSha).has_value(), "a matching pair hits");
    check(registry.contains("rmp_master", masterSha), "contains() agrees with get()");

    check(!registry.get("rmp_master", subSha).has_value(),
        "the right id with the wrong hash misses -- identity is the PAIR");
    check(!registry.get("subproblem_model", masterSha).has_value(),
        "the wrong id with the right hash misses");
    check(!registry.get("no_such_model", masterSha).has_value(), "an unknown id misses");
    check(!registry.get("rmp_master", std::string()).has_value(), "an empty hash misses");
    check(!registry.contains("no_such_model", masterSha), "contains() agrees on a miss");

    const std::vector<pf_ZimplSourceKey> byContent = registry.keysForContent(masterSha);

    check(byContent.size() == 1U, "content lookup finds the one key holding those bytes");
    check(byContent[0].modelId == "rmp_master", "and it is the right key");
    check(registry.keysForContent(pf_Hash::sha256("nothing here")).empty(),
        "content lookup on unknown bytes finds nothing");
}

// -------------------------------------------------------------------------
// 3. relation derivation on a three-node tree
// -------------------------------------------------------------------------

void testRelationDerivation()
{
    pf_ZimplSource_Registry registry(1024U * 1024U);

    (void)registry.registerProblem(makeTree(1U, "# master", "# sub", "1 2 3"));

    const std::vector<pf_ZimplSourceRelation> fromMaster = registry.related("rmp_master");

    check(fromMaster.size() == 2U, "the master model relates across both boundaries");
    check(fromMaster[0].boundaryId == "fleet_to_vehicle_1", "relations are sorted by boundary");
    check(fromMaster[1].boundaryId == "fleet_to_vehicle_2", "and the second follows");

    check(fromMaster[0].parentNodeId == "fleet", "the parent side is the master node");
    check(fromMaster[0].childNodeId == "vehicle_1", "the child side is the subproblem node");
    check(fromMaster[0].parentModelId == "rmp_master", "the parent's master-role model is named");
    check(fromMaster[0].childModelId == "subproblem_model",
        "the child's subproblem-role model is named");
    check(fromMaster[0].parentModelSha == pf_Hash::sha256("# master"),
        "the parent model's hash comes from the revision's own source set");
    check(fromMaster[0].childModelSha == pf_Hash::sha256("# sub"),
        "and so does the child model's");
    check(fromMaster[0].paradigm == pf_DecompositionParadigm::PriceDirected,
        "the boundary's paradigm is carried");
    check(fromMaster[0].binding == pf_DecompositionBinding::DantzigWolfe,
        "the boundary's binding is carried");
    check(fromMaster[0].revision == 1U, "the relation names the revision it was derived from");

    const std::vector<pf_ZimplSourceRelation> fromSub = registry.related("subproblem_model");

    check(fromSub.size() == 2U, "the subproblem model relates across both boundaries too");

    check(registry.related("shared_data").empty(),
        "a data source participates in no master/subproblem relation");
    check(registry.related("no_such_model").empty(), "an unknown model relates to nothing");

    // Derived, not stored: asking again after eviction of the BYTES still
    // answers, because a relation is a statement about topology.
    check(registry.remove("rmp_master", pf_Hash::sha256("# master")),
        "the master's bytes can be removed");
    check(registry.related("rmp_master").size() == 2U,
        "relations survive the removal of the source bytes -- they are derived");
}

// -------------------------------------------------------------------------
// 4. pin and unpin across two simulated commits
// -------------------------------------------------------------------------

void testPinAcrossCommits()
{
    pf_ZimplSource_Registry registry(1024U * 1024U);

    const pf_ProblemInput_Manager::Observer observer = registry.registerCommitObserver();

    // Revision 1: master A, sub A.  Revision 2 keeps the master and replaces
    // the subproblem model's text, so exactly one source is carried forward
    // and exactly one is dropped.
    const pf_ProblemDefinition first  = makeTree(1U, "# master", "# sub A", "1 2 3");
    const pf_ProblemDefinition second = makeTree(2U, "# master", "# sub B", "1 2 3");

    deliverCommit(observer, first, 0U);

    const std::string masterSha = pf_Hash::sha256("# master");
    const std::string subASha   = pf_Hash::sha256("# sub A");
    const std::string subBSha   = pf_Hash::sha256("# sub B");

    check(registry.isPinned("rmp_master", masterSha), "the commit pins the master model");
    check(registry.isPinned("subproblem_model", subASha), "and the subproblem model");
    check(registry.pinnedRevisions().size() == 1U, "one revision is pinned after one commit");
    check(registry.pinnedRevisions()[0] == 1U, "and it is revision 1");
    check(registry.pinnedCount() == 3U, "all three of the revision's sources are pinned");

    deliverCommit(observer, second, 1U);

    check(registry.pinnedRevisions().size() == 1U, "still exactly one revision is pinned");
    check(registry.pinnedRevisions()[0] == 2U, "and it is now revision 2");

    check(registry.isPinned("rmp_master", masterSha),
        "a source carried forward is still pinned -- it was pinned by the new revision "
        "BEFORE the old revision's pin was dropped");
    check(registry.isPinned("subproblem_model", subBSha), "the new subproblem model is pinned");
    check(!registry.isPinned("subproblem_model", subASha),
        "the source revision 2 dropped is no longer pinned: temporary, not permanent");

    check(registry.contains("subproblem_model", subASha),
        "the dropped source is still resident -- unpinned means evictable, not evicted");

    // Prove that "evictable" is real: squeeze the budget and watch the
    // unpinned entry go while the pinned ones stay.
    pf_ZimplSource_Registry tight(1U);

    const pf_ProblemInput_Manager::Observer tightObserver = tight.registerCommitObserver();

    deliverCommit(tightObserver, first, 0U);
    deliverCommit(tightObserver, second, 1U);

    check(!tight.contains("subproblem_model", subASha),
        "under a one-byte budget the unpinned source is evicted");
    check(tight.contains("rmp_master", masterSha), "the pinned master survives the budget");
    check(tight.contains("subproblem_model", subBSha), "so does the pinned subproblem model");
    check(tight.residentCount() == 3U, "exactly the pinned working set stays resident");
}

// -------------------------------------------------------------------------
// 5. eviction under budget, with pinned survivors
// -------------------------------------------------------------------------

void testEvictionUnderBudget()
{
    const std::string bigA(4096U, 'a');
    const std::string bigB(4096U, 'b');
    const std::string bigC(4096U, 'c');

    // Budget for roughly two of the three large sources.
    pf_ZimplSource_Registry registry(9000U);

    (void)registry.registerProblem(makeTree(1U, bigA, bigB, bigC));

    check(registry.byteBudget() == 9000U, "the explicit budget is taken literally, in bytes");
    check(registry.residentBytes() <= 9000U, "ingestion evicts back within budget");
    check(registry.evictionCount() >= 1U, "at least one entry was evicted");
    check(registry.residentCount() == 2U, "two of the three large sources fit");

    // Eviction is LRU, not arbitrary.  Ingest three sources under a budget
    // that fits all three, USE one of them, then bring in a fourth from a
    // definition that shares nothing -- so the only thing separating the three
    // originals is that one of them is used.
    pf_ZimplSource_Registry ordered(13000U);

    (void)ordered.registerProblem(makeTree(1U, bigA, bigB, bigC));

    check(ordered.residentCount() == 3U, "all three fit under the larger budget");
    check(ordered.evictionCount() == 0U, "and nothing was evicted");

    // Ingest order made rmp_master the least recently touched of the three.
    check(ordered.get("rmp_master", pf_Hash::sha256(bigA)).has_value(),
        "the least recently touched source can be used");

    pf_ProblemDefinition late;

    late.problemId = "zimpl_registry_late";
    late.revision  = 2U;
    late.models.emplace("late_model", makeModel("late_model", std::string(4096U, 'd')));

    (void)ordered.registerProblem(late);

    check(ordered.contains("late_model", pf_Hash::sha256(std::string(4096U, 'd'))),
        "the new source is resident");
    check(ordered.contains("rmp_master", pf_Hash::sha256(bigA)),
        "the source that was USED survives -- eviction is LRU, not arbitrary");
    check(!ordered.contains("subproblem_model", pf_Hash::sha256(bigB)),
        "and the one that was not used since ingestion is the one that went");
    check(ordered.residentBytes() <= 13000U, "the budget is back in force");

    // A pinned working set larger than the budget stays resident: the budget
    // is a target, and dropping a source a live revision needs would be worse.
    // The pin has to be in force during ingestion, which is what the
    // pinRevision argument is for.
    pf_ZimplSource_Registry pinned(1U);

    (void)pinned.registerProblem(makeTree(1U, bigA, bigB, bigC), true);

    check(pinned.evict() == 0U, "nothing unpinned is left to evict");
    check(pinned.residentCount() == 3U, "the pinned working set survives an impossible budget");
    check(pinned.residentBytes() > pinned.byteBudget(),
        "and the registry reports honestly that it is over budget");
}

// -------------------------------------------------------------------------
// 6. remove semantics
// -------------------------------------------------------------------------

void testRemoveSemantics()
{
    pf_ZimplSource_Registry registry(1024U * 1024U);

    (void)registry.registerProblem(makeTree(1U, "# master", "# sub", "1 2 3"));

    registry.pin(1U);

    const std::string masterSha = pf_Hash::sha256("# master");

    check(registry.isPinned("rmp_master", masterSha), "the source is pinned before removal");

    check(registry.remove("rmp_master", masterSha), "remove() reports that it was resident");

    check(!registry.contains("rmp_master", masterSha), "remove() evicts now, whatever the budget");
    check(!registry.isPinned("rmp_master", masterSha), "remove() unpins as well as evicts");
    check(registry.residentCount() == 2U, "only the removed entry went");

    check(!registry.remove("rmp_master", masterSha), "removing it twice reports absent");
    check(!registry.remove("no_such_model", masterSha), "removing an unknown source reports absent");

    // A later pin of the same revision must not resurrect it.
    registry.pin(1U);

    check(!registry.isPinned("rmp_master", masterSha),
        "re-pinning the revision does not resurrect a removed source");

    // The manifest is a statement about the DEFINITION, so it still reports
    // what revision 1 used.
    const std::string manifest = registry.modelsUsedManifest(1U);

    check(manifest.find("rmp_master") != std::string::npos,
        "the manifest still reports the removed model: it describes the definition, "
        "not what happens to be in memory");
}

// -------------------------------------------------------------------------
// 7. manifest content
// -------------------------------------------------------------------------

void testManifestContent()
{
    pf_ZimplSource_Registry registry(1024U * 1024U);

    (void)registry.registerProblem(makeTree(7U, "# master", "# sub", "1 2 3"));

    const std::string text = registry.modelsUsedManifest(7U);

    pf_JsonValue manifest;

    check(pf_Json::parse(text, manifest).ok(), "the manifest is valid JSON");
    check(manifest.isArray(), "the manifest is an array of used sources");

    // fleet: rmp_master + shared_data.  Each vehicle: subproblem_model +
    // shared_data.  Six rows.
    check(manifest.size() == 6U, "one row per (source, node, role)");

    const pf_JsonValue& first = manifest.at(std::size_t(0));

    check(first.isObject(), "each row is an object");
    check(first.find("modelId") != NULL, "each row names modelId");
    check(first.find("sha256") != NULL, "each row names sha256");
    check(first.find("nodeId") != NULL, "each row names nodeId");
    check(first.find("role") != NULL, "each row names role");
    check(first.find("kind") != NULL, "each row names kind");
    check(first.size() == 5U, "and carries nothing else");

    // Sorted by (modelId, nodeId, role, kind): rmp_master, then shared_data x3,
    // then subproblem_model x2.
    check(first.at("modelId").asString() == "rmp_master", "rows are sorted by modelId");
    check(first.at("nodeId").asString() == "fleet", "the master model is used at the root");
    check(first.at("role").asString() == "priceMaster", "under the price-master role");
    check(first.at("kind").asString() == "model", "and it is a model source");
    check(first.at("sha256").asString() == pf_Hash::sha256("# master"),
        "the manifest's hash is the problem-input layer's hash of the same bytes");

    std::size_t dataRows  = 0U;
    std::size_t modelRows = 0U;

    for (std::size_t index = 0U; index < manifest.size(); ++index)
    {
        const pf_JsonValue& row = manifest.at(index);

        if (row.at("kind").asString() == "data")
            dataRows++;
        else
            modelRows++;

        check(pf_Hash::isSha256(row.at("sha256").asString()),
            "every row carries a canonical content hash");
    }

    check(dataRows == 3U, "the shared data source is reported at all three nodes");
    check(modelRows == 3U, "and the two models across their three bindings");

    check(registry.modelsUsedManifest(999U) == "[]", "an unknown revision yields an empty array");

    // Deterministic: the same revision serialises to the same bytes.
    check(registry.modelsUsedManifest(7U) == text, "the manifest is byte-stable");

    // The emitted file is the same bytes, and it only ever lands where it is
    // told to land.
    const std::string path = g_WorkRoot + "/models_used.json";

    check(registry.writeModelsUsedManifest(7U, path).ok(), "the manifest can be emitted");
    check(readFile(path) == text + "\n", "the emitted file is the manifest bytes");
    check(!registry.writeModelsUsedManifest(7U, std::string()).ok(),
        "an empty path is refused rather than guessed at");

    (void)::unlink(path.c_str());
}

// -------------------------------------------------------------------------
// 8. single flight
// -------------------------------------------------------------------------

void testSingleFlightDeterministic()
{
    pf_ZimplArtifact_Cache cache(NULL, 1024U * 1024U);

    const std::string digest(64U, 'a');

    std::mutex              gate;
    std::condition_variable started;
    bool                    inProducer = false;
    std::atomic<int>        producerCalls(0);

    // The producer holds the flight open long enough that the second caller
    // provably arrives while it is still running.
    const pf_ZimplArtifact_Cache::Producer slow = [&]()
    {
        producerCalls.fetch_add(1);

        {
            std::lock_guard<std::mutex> guard(gate);
            inProducer = true;
        }

        started.notify_all();

        pf_TestSleepFor(std::chrono::milliseconds(200));

        pf_ZimplCompileResult result;

        result.ok            = true;
        result.requestDigest = digest;

        pf_ZimplArtifact artifact;

        artifact.kind        = pf_ZimplArtifact::Kind::Mps;
        artifact.logicalName = "Pf.mps";
        artifact.bytes       = "NAME Pf\n";

        result.artifacts.push_back(artifact);

        return result;
    };

    pf_ZimplCompileResult firstResult;
    pf_ZimplCompileResult secondResult;

    std::thread producer([&]()
    {
        firstResult = cache.putIfAbsent(digest, slow);
    });

    {
        std::unique_lock<std::mutex> lock(gate);

        started.wait(lock, [&]() { return inProducer; });
    }

    // The flight is open at this moment, so this call cannot become a second
    // producer without breaking the contract.
    std::thread waiter([&]()
    {
        secondResult = cache.putIfAbsent(digest, slow);
    });

    producer.join();
    waiter.join();

    const pf_ZimplCacheStats stats = cache.stats();

    check(producerCalls.load() == 1, "two concurrent callers produce ONE result");
    check(stats.producerCalls == 1U, "and the cache agrees it ran one producer");
    check(stats.waits == 1U, "the second caller blocked on the first's flight");
    check(stats.misses == 1U, "exactly one miss");
    check(firstResult.ok && secondResult.ok, "both callers get a result");
    check(firstResult.artifacts.size() == 1U, "the producer's artifact is returned");
    check(secondResult.artifacts.size() == 1U, "and the waiter gets it too");
    check(firstResult.artifacts[0].bytes == secondResult.artifacts[0].bytes,
        "both callers get the SAME bytes");

    std::cout << "  single-flight (gated producer): producerCalls="
              << stats.producerCalls << " waits=" << stats.waits
              << " misses=" << stats.misses << " hits=" << stats.hits << "\n";

    pf_ZimplCompileResult peeked;

    check(cache.get(digest, peeked), "the result is retained");
    check(peeked.artifacts[0].bytes == firstResult.artifacts[0].bytes, "and it is the same result");
    check(cache.stats().producerCalls == 1U, "a hit runs no producer");

    // A failure collapses the flight but is not retained.
    pf_ZimplArtifact_Cache failing(NULL, 1024U * 1024U);

    const std::string failDigest(64U, 'b');

    const pf_ZimplArtifact_Cache::Producer bad = [&]()
    {
        pf_ZimplCompileResult result;

        result.ok = false;

        result.diagnostics.push_back("*** Error: something");

        return result;
    };

    const pf_ZimplCompileResult failed = failing.putIfAbsent(failDigest, bad);

    check(!failed.ok, "a failing producer's result reaches the caller");

    pf_ZimplCompileResult unused;

    check(!failing.get(failDigest, unused), "a failure is not retained");
    check(failing.residentCount() == 0U, "and occupies no cache space");
}

void testSingleFlightAgainstTheBridge()
{
    pf_ZimplSource_Registry registry(1024U * 1024U);

    registerFixtureSources(registry, 1U);
    registry.pin(1U);

    pf_ZimplArtifact_Cache cache(&registry, 1024U * 1024U);

    CountingCompiler compiler(pf_ZimplCompiler::create(pf_ZimplBackendKind::InProcess));

    const pf_ZimplCompileRequest request = makeFixtureRequest("rmp_pf002", "Pf.zpl");

    pf_ZimplCompileResult first;
    pf_ZimplCompileResult second;

    std::thread a([&]() { first  = cache.compileCached(compiler, request); });
    std::thread b([&]() { second = cache.compileCached(compiler, request); });

    a.join();
    b.join();

    check(compiler.count() == 1,
        "two concurrent identical requests reach the bridge exactly ONCE");
    check(cache.stats().producerCalls == 1U, "the cache ran one producer");

    std::cout << "  single-flight (real bridge): 2 concurrent identical requests -> "
              << "bridge invocations=" << compiler.count()
              << " producerCalls=" << cache.stats().producerCalls
              << " waits=" << cache.stats().waits
              << " hits=" << cache.stats().hits << "\n";
    check(first.ok && second.ok, "both callers get a successful compile");
    check(first.requestDigest == second.requestDigest, "both name the same request digest");

    const std::string* const firstMps = first.artifact(pf_ZimplArtifact::Kind::Mps);
    const std::string* const secondMps = second.artifact(pf_ZimplArtifact::Kind::Mps);

    check(firstMps != NULL && secondMps != NULL, "both carry the .mps");
    check(*firstMps == *secondMps, "and it is byte-identical");

    const std::string golden =
        readFile(std::string(kFixtures) + "/rmp_pf002/golden/Pf.mps");

    check(!golden.empty(), "the golden .mps is readable");
    check(*firstMps == golden, "the cached artifact is the committed golden, byte for byte");

    // A third, sequential request is a hit and reaches the bridge not at all.
    const pf_ZimplCompileResult third = cache.compileCached(compiler, request);

    check(compiler.count() == 1, "a repeat request does not reach the bridge");
    check(third.ok, "and still returns a result");
    check(*third.artifact(pf_ZimplArtifact::Kind::Mps) == golden, "the same golden bytes");
    check(third.stagingPath.empty(),
        "a cached result carries no staging path: that directory belonged to one compile");

    // A Hybrid request bypasses the cache: its contract is a directory the
    // caller owns, and a cached result has none to give.
    pf_ZimplCompileRequest hybrid = request;

    hybrid.storageMode = pf_ZimplStorageMode::Hybrid;

    const std::size_t before = cache.residentCount();

    const pf_ZimplCompileResult hybridResult = cache.compileCached(compiler, hybrid);

    check(hybridResult.ok, "a Hybrid request through the cache still compiles");
    check(!hybridResult.stagingPath.empty(), "and still gets its own staging directory");
    check(compiler.count() == 2, "it reached the bridge: Hybrid is never served from the cache");
    check(cache.residentCount() == before, "and it was not cached either");

    const pf_ZimplCompileResult hybridAgain = cache.compileCached(compiler, hybrid);

    check(compiler.count() == 3, "a second Hybrid request compiles again");
    check(hybridAgain.stagingPath != hybridResult.stagingPath,
        "and owns a directory of its own");

    removeTree(hybridResult.stagingPath);
    removeTree(hybridAgain.stagingPath);
}

// -------------------------------------------------------------------------
// 9. invalidateByModel
// -------------------------------------------------------------------------

void testInvalidateByModel()
{
    pf_ZimplSource_Registry registry(1024U * 1024U);

    registerFixtureSources(registry, 1U);
    registry.pin(1U);

    pf_ZimplArtifact_Cache cache(&registry, 1024U * 1024U);

    CountingCompiler compiler(pf_ZimplCompiler::create(pf_ZimplBackendKind::InProcess));

    const pf_ZimplCompileRequest request = makeFixtureRequest("rmp_pf002", "Pf.zpl");

    const std::vector<pf_ZimplSourceKey> sources = cache.attributeSources(request);

    check(!sources.empty(),
        "the request's files attribute to registered sources by content hash");

    bool sawMaster = false;

    for (const pf_ZimplSourceKey& key : sources)
    {
        if (key.modelId == "rmp_master")
            sawMaster = true;

        check(pf_Hash::isSha256(key.sha256), "every attributed key carries a canonical hash");
    }

    check(sawMaster, "the entry model attributes to the registered master source");

    (void)cache.compileCached(compiler, request);

    check(compiler.count() == 1, "the first request compiles");
    check(cache.residentCount() == 1U, "and is cached");

    (void)cache.compileCached(compiler, request);

    check(compiler.count() == 1, "the second request is a hit");

    check(cache.invalidateByModel("rmp_master") == 1U, "invalidation drops the entry");
    check(cache.residentCount() == 0U, "and the cache is empty");
    check(cache.residentBytes() == 0U, "and its byte accounting is back to zero");

    (void)cache.compileCached(compiler, request);

    check(compiler.count() == 2, "after invalidation the request compiles again");

    check(cache.invalidateByModel("no_such_model") == 0U,
        "invalidating an unrelated model drops nothing");
    check(cache.residentCount() == 1U, "and leaves the cache alone");
}

// -------------------------------------------------------------------------
// 10. digest-pin coupling
// -------------------------------------------------------------------------

void testDigestPinCoupling()
{
    pf_ZimplSource_Registry registry(1024U * 1024U);

    registerFixtureSources(registry, 1U);

    // A tiny budget, so anything unpinned goes at once.
    pf_ZimplArtifact_Cache cache(&registry, 1U);

    CountingCompiler compiler(pf_ZimplCompiler::create(pf_ZimplBackendKind::InProcess));

    const pf_ZimplCompileRequest request = makeFixtureRequest("rmp_pf002", "Pf.zpl");

    // Unpinned sources: the artifact is an ordinary LRU candidate and a
    // one-byte budget takes it immediately.
    (void)cache.compileCached(compiler, request);

    check(cache.residentCount() == 0U,
        "an artifact whose sources are unpinned is evicted under a one-byte budget");

    // Pin the sources, and the SAME artifact is pinned by association.
    registry.pin(1U);

    (void)cache.compileCached(compiler, request);

    check(cache.residentCount() == 1U, "with its sources pinned the artifact survives");
    check(cache.pinnedCount() == 1U, "and the cache reports it as pinned");
    check(cache.evict() == 0U, "an explicit evict() cannot take it either");

    // Unpin the sources and the artifact loses its protection.
    registry.unpin(1U);

    check(cache.pinnedCount() == 0U, "unpinning the sources unpins the artifact");
    check(cache.evict() == 1U, "and it becomes evictable at once");
    check(cache.residentCount() == 0U, "the artifact is gone");

    // An artifact with no attributed sources is never pinned.
    pf_ZimplArtifact_Cache unattributed(&registry, 1024U * 1024U);

    registry.pin(1U);

    const std::string digest(64U, 'c');

    (void)unattributed.putIfAbsent(digest, []()
    {
        pf_ZimplCompileResult result;

        result.ok = true;

        return result;
    });

    check(unattributed.residentCount() == 1U, "the unattributed artifact is cached");
    check(unattributed.pinnedCount() == 0U,
        "but an artifact with no attributed sources is never pinned, however many "
        "sources happen to be pinned elsewhere");
}

// -------------------------------------------------------------------------
// 11. persistence: the ZD4 default, and the explicit round trip
// -------------------------------------------------------------------------

void testPersistenceDefaultNever()
{
    check(::getenv(pf_ZimplArtifact_Cache::kPersistEnvVar) == NULL,
        "the run starts with PF_ZIMPL_PERSIST unset");
    check(pf_ZimplArtifact_Cache::persistMode() == pf_ZimplPersistMode::Never,
        "unset means Never");

    pf_ZimplArtifact_Cache cache(NULL, 1024U * 1024U);

    const std::string digest(64U, 'd');

    (void)cache.putIfAbsent(digest, []()
    {
        pf_ZimplCompileResult result;

        result.ok = true;

        pf_ZimplArtifact artifact;

        artifact.kind        = pf_ZimplArtifact::Kind::Mps;
        artifact.logicalName = "Pf.mps";
        artifact.bytes       = "NAME Pf\n";

        result.artifacts.push_back(artifact);

        return result;
    });

    const std::string target = g_SandboxRoot + "/refused_snapshot";

    const pf_Status refused = cache.persistSnapshot(target);

    check(!refused.ok(), "persistSnapshot() refuses with PF_ZIMPL_PERSIST unset");
    check(refused.error()->code == pf_ErrorCodes::UnsupportedOperation,
        "and says why: persistence is not enabled");
    check(::access(target.c_str(), F_OK) != 0,
        "and creates nothing -- not even the directory it was pointed at");

    const pf_Status notLoaded = cache.loadSnapshot(target);

    check(!notLoaded.ok(), "loadSnapshot() refuses too: never means no persistence at all");

    // "never" is spelled out as well as defaulted.
    (void)::setenv(pf_ZimplArtifact_Cache::kPersistEnvVar, "never", 1);

    check(pf_ZimplArtifact_Cache::persistMode() == pf_ZimplPersistMode::Never,
        "an explicit 'never' is Never");
    check(!cache.persistSnapshot(target).ok(), "and still refuses");

    (void)::setenv(pf_ZimplArtifact_Cache::kPersistEnvVar, "yes please", 1);

    check(pf_ZimplArtifact_Cache::persistMode() == pf_ZimplPersistMode::Never,
        "anything that is not exactly 'api' is Never -- a typo does not enable writes");
    check(!cache.persistSnapshot(target).ok(), "and still refuses");

    (void)::unsetenv(pf_ZimplArtifact_Cache::kPersistEnvVar);

    check(countTree(g_SandboxRoot) == 0U,
        "nothing was written anywhere in the sandbox while persistence was off");

    std::cout << "  persistence default: PF_ZIMPL_PERSIST unset -> persistSnapshot() refused, "
              << countTree(g_SandboxRoot) << " filesystem entries under HOME/TMPDIR/XDG\n";
}

void testPersistRoundTrip()
{
    pf_ZimplSource_Registry registry(1024U * 1024U);

    registerFixtureSources(registry, 1U);
    registry.pin(1U);

    pf_ZimplArtifact_Cache cache(&registry, 1024U * 1024U);

    CountingCompiler compiler(pf_ZimplCompiler::create(pf_ZimplBackendKind::InProcess));

    const pf_ZimplCompileRequest request = makeFixtureRequest("rmp_pf002", "Pf.zpl");

    const pf_ZimplCompileResult compiled = cache.compileCached(compiler, request);

    check(compiled.ok, "there is something to persist");

    const std::string directory = g_WorkRoot + "/snapshot";

    check(!cache.persistSnapshot(directory).ok(), "still refused before the mode is set");

    (void)::setenv(pf_ZimplArtifact_Cache::kPersistEnvVar, "api", 1);

    check(pf_ZimplArtifact_Cache::persistMode() == pf_ZimplPersistMode::Api,
        "'api' is the one value that enables persistence");

    const pf_Status wrote = cache.persistSnapshot(directory);

    check(wrote.ok(), "an explicit persistSnapshot() writes");
    check(::access((directory + "/" + pf_ZimplArtifact_Cache::kManifestName).c_str(), F_OK) == 0,
        "the manifest is there");
    check(::access((directory + "/artifacts").c_str(), F_OK) == 0, "and the artifacts directory");

    // No .tmp file survives: every write is rename-into-place.
    check(::access((std::string(directory) + "/" + pf_ZimplArtifact_Cache::kManifestName +
                    ".tmp").c_str(), F_OK) != 0,
        "no temporary manifest is left behind");

    pf_JsonValue manifest;

    check(pf_Json::parse(readFile(directory + "/" + pf_ZimplArtifact_Cache::kManifestName),
                         manifest).ok(),
        "the manifest is valid JSON");
    check(manifest.at("schemaVersion").asString() == pf_ZimplArtifact_Cache::kSnapshotSchema,
        "and names its schema");
    check(manifest.at("entries").size() == 1U, "with one entry");

    // Round trip into a cold cache.
    pf_ZimplArtifact_Cache restored(&registry, 1024U * 1024U);

    check(restored.residentCount() == 0U, "the cold cache starts empty");
    check(restored.loadSnapshot(directory).ok(), "the snapshot loads");
    check(restored.residentCount() == 1U, "and brings back the entry");

    pf_ZimplCompileResult reloaded;

    check(restored.get(compiled.requestDigest, reloaded), "under the same request digest");
    check(reloaded.ok == compiled.ok, "with the same outcome");
    check(reloaded.backendUsed == compiled.backendUsed, "the same backend");
    check(reloaded.artifacts.size() == compiled.artifacts.size(), "and the same artifact count");

    for (std::size_t index = 0U; index < compiled.artifacts.size(); ++index)
    {
        check(reloaded.artifacts[index].kind == compiled.artifacts[index].kind,
            "each artifact's kind survives the round trip");
        check(reloaded.artifacts[index].logicalName == compiled.artifacts[index].logicalName,
            "each artifact's logical name survives the round trip");
        check(reloaded.artifacts[index].bytes == compiled.artifacts[index].bytes,
            "each artifact's BYTES survive the round trip");
    }

    check(restored.pinnedCount() == 1U,
        "a loaded artifact's sources are re-attributed, so it is pinned again");

    // A corrupted artifact fails the load and leaves the cache untouched.
    pf_JsonValue entries = manifest.at("entries");

    const std::string relative =
        entries.at(std::size_t(0)).at("artifacts").at(std::size_t(0)).at("file").asString();

    std::string corrupted = readFile(directory + "/" + relative);

    corrupted.push_back('!');

    FILE* const file = std::fopen((directory + "/" + relative).c_str(), "wb");

    check(file != NULL, "the artifact file can be reopened");
    check(std::fwrite(corrupted.data(), 1, corrupted.size(), file) == corrupted.size(),
        "and corrupted");
    (void)std::fclose(file);

    pf_ZimplArtifact_Cache rejects(&registry, 1024U * 1024U);

    const pf_Status corruptLoad = rejects.loadSnapshot(directory);

    check(!corruptLoad.ok(), "a snapshot whose bytes do not match their hash is rejected");
    check(rejects.residentCount() == 0U, "and nothing is published from it");

    (void)::unsetenv(pf_ZimplArtifact_Cache::kPersistEnvVar);

    check(pf_ZimplArtifact_Cache::persistMode() == pf_ZimplPersistMode::Never,
        "the mode is back to the default");

    removeTree(directory);
}

// -------------------------------------------------------------------------
// the sandbox that makes the default-never proof an assertion
// -------------------------------------------------------------------------

void createSandbox()
{
    const char* const outer = ::getenv("TMPDIR");

    const std::string base = (outer != NULL && outer[0] != '\0') ? outer : "/tmp";

    const std::string root =
        base + "/pf_zimpl_registry_tests." + std::to_string(static_cast<long>(::getpid()));

    removeTree(root);

    check(::mkdir(root.c_str(), 0700) == 0, "the test root can be created");

    g_SandboxRoot = root + "/sandbox";
    g_WorkRoot    = root + "/work";

    check(::mkdir(g_SandboxRoot.c_str(), 0700) == 0, "the sandbox can be created");
    check(::mkdir(g_WorkRoot.c_str(), 0700) == 0, "the work directory can be created");

    // Everything a component might reasonably decide to write to on its own
    // points into a directory that must still be empty at the end.
    (void)::setenv("HOME", g_SandboxRoot.c_str(), 1);
    (void)::setenv("TMPDIR", g_SandboxRoot.c_str(), 1);
    (void)::setenv("XDG_CACHE_HOME", g_SandboxRoot.c_str(), 1);
    (void)::setenv("XDG_DATA_HOME", g_SandboxRoot.c_str(), 1);
    (void)::setenv("XDG_CONFIG_HOME", g_SandboxRoot.c_str(), 1);
    (void)::setenv("XDG_STATE_HOME", g_SandboxRoot.c_str(), 1);

    // The budgets and the persistence mode are what this test is about, so
    // none of them may be inherited from whoever ran ctest.
    (void)::unsetenv("PF_ZIMPL_PERSIST");
    (void)::unsetenv("PF_ZIMPL_REGISTRY_MB");
    (void)::unsetenv("PF_ZIMPL_CACHE_MB");
}

void testEnvironmentBudgets()
{
    pf_ZimplSource_Registry registryDefault;

    check(registryDefault.byteBudget() ==
              pf_ZimplSource_Registry::kDefaultBudgetMb * 1024U * 1024U,
        "the registry's default budget is 64 MB");

    pf_ZimplArtifact_Cache cacheDefault;

    check(cacheDefault.byteBudget() ==
              pf_ZimplArtifact_Cache::kDefaultBudgetMb * 1024U * 1024U,
        "the cache's default budget is 128 MB");

    (void)::setenv(pf_ZimplSource_Registry::kBudgetEnvVar, "7", 1);
    (void)::setenv(pf_ZimplArtifact_Cache::kBudgetEnvVar, "9", 1);

    pf_ZimplSource_Registry registryFromEnv;
    pf_ZimplArtifact_Cache  cacheFromEnv;

    check(registryFromEnv.byteBudget() == 7U * 1024U * 1024U,
        "PF_ZIMPL_REGISTRY_MB is read in megabytes");
    check(cacheFromEnv.byteBudget() == 9U * 1024U * 1024U,
        "PF_ZIMPL_CACHE_MB is read in megabytes");

    (void)::setenv(pf_ZimplSource_Registry::kBudgetEnvVar, "not a number", 1);
    (void)::setenv(pf_ZimplArtifact_Cache::kBudgetEnvVar, "0", 1);

    pf_ZimplSource_Registry registryFromJunk;
    pf_ZimplArtifact_Cache  cacheFromJunk;

    check(registryFromJunk.byteBudget() ==
              pf_ZimplSource_Registry::kDefaultBudgetMb * 1024U * 1024U,
        "a malformed budget falls back to the default rather than failing construction");
    check(cacheFromJunk.byteBudget() ==
              pf_ZimplArtifact_Cache::kDefaultBudgetMb * 1024U * 1024U,
        "and so does a zero");

    (void)::unsetenv(pf_ZimplSource_Registry::kBudgetEnvVar);
    (void)::unsetenv(pf_ZimplArtifact_Cache::kBudgetEnvVar);
}

} // namespace

int main()
{
    createSandbox();

    const std::size_t sandboxAtStart = countTree(g_SandboxRoot);

    testEnvironmentBudgets();
    testIngestFromDefinition();
    testHitAndMiss();
    testRelationDerivation();
    testPinAcrossCommits();
    testEvictionUnderBudget();
    testRemoveSemantics();
    testManifestContent();
    testSingleFlightDeterministic();
    testSingleFlightAgainstTheBridge();
    testInvalidateByModel();
    testDigestPinCoupling();
    testPersistenceDefaultNever();
    testPersistRoundTrip();

    // Ruling ZD4's default, asserted as an absence across the WHOLE run:
    // HOME, TMPDIR and every XDG directory point here, and nothing in this
    // run is allowed to set PF_ZIMPL_PERSIST=api except the round-trip test,
    // which writes under work/ because it is told to.
    const std::size_t sandboxAtEnd = countTree(g_SandboxRoot);

    check(sandboxAtStart == 0U, "the sandbox started empty");
    check(sandboxAtEnd == 0U,
        "PF_ZIMPL_PERSIST unset means ZERO filesystem entries under HOME/TMPDIR/XDG "
        "across the entire run");

    std::cout << "pf_ZimplRegistry tests passed (" << g_Checks << " checks; "
              << "sandbox entries at end: " << sandboxAtEnd << ")\n";

    const std::string base = g_SandboxRoot.substr(0, g_SandboxRoot.rfind('/'));

    removeTree(base);

    return 0;
}
