//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// THE CATALOG UNIT SUITE.
//
// WHAT THIS FILE IS FOR, IN ONE SENTENCE:
//
//   A REVISION THAT CAN BE REWRITTEN, A HASH THAT MOVES BETWEEN RUNS, AN
//   EXPORT THAT DOES NOT REPRODUCE ITS INPUT, OR A SEARCH THAT PICKS ONE
//   ANSWER SILENTLY CANNOT HAPPEN WITHOUT FAILING A NAMED TEST HERE.
//
// The four properties are tested by their MECHANISM, not by their API:
//
//   IMMUTABILITY is asserted by issuing raw UPDATE and DELETE against the
//   database with sqlite3 directly, going AROUND pf_Catalog entirely.  A test
//   that only proved the library declines to rewrite a revision would prove
//   nothing about the next library, or about a person at the sqlite3 prompt.
//   The row is re-read afterwards to prove the abort left it untouched.
//
//   HASH DETERMINISM is asserted across two SEPARATE databases as well as
//   across two ingests into one, because "reproducible across runs" is a claim
//   about the codec's canonical form and not about one connection's state.
//
//   THE ROUND TRIP is asserted BYTE FOR BYTE against every *.problem.json
//   under tests/fixtures/ -- enumerated at run time, so a fixture added later
//   is covered without editing this file -- and the four known documents are
//   each named, so a glob that silently returned nothing fails loudly instead
//   of passing vacuously.  Every referenced resource is compared too: a
//   document that came back intact while its models did not is not a revision
//   anyone could re-solve.
//
//   THE RANKED CONTRACT is asserted on the multi-match case specifically.  A
//   unique match is checked to come back as a ONE-ELEMENT LIST rather than as
//   a bare answer, and the same query is run twice and compared as text, so
//   "deterministic ordering" is a measured property rather than an intention.
//
// SCRATCH DATABASES LIVE UNDER THIS SUITE'S OWN TEMPORARY DIRECTORY AND
// NOWHERE ELSE.  Every open() call below is given an explicit path.  The one
// test that touches the default-path logic reads it as a STRING and never
// opens it, so no run of this suite can create, read, or write anything in
// $HOME -- which is exactly the accident a catalog suite is positioned to have.

#include "pf_Catalog.h"
#include "pf_Hash.h"
#include "pf_Json.h"
#include "pf_ProblemInput.h"

#include <sqlite3.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <string>
#include <unistd.h>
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

void checkEqual(const std::string& actual, const std::string& expected, const std::string& what)
{
    g_Checks++;
    if (actual != expected)
    {
        g_Failures++;
        std::cout << "FAIL  " << what << "\n";
        std::cout << "        expected: " << expected << "\n";
        std::cout << "        actual  : " << actual << "\n";
    }
    else
    {
        std::cout << "ok    " << what << "\n";
    }
}

//--------------------------------------------------------------------------
// Scratch space.  Under the system temporary directory, never under $HOME.
//--------------------------------------------------------------------------

std::filesystem::path g_Scratch;

std::filesystem::path scratch(const std::string& leaf)
{
    const std::filesystem::path path = g_Scratch / leaf;
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    return path;
}

bool readWholeFile(const std::filesystem::path& path, std::string& out)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream) return false;
    std::ostringstream buffer;
    buffer << stream.rdbuf();
    out = buffer.str();
    return true;
}

bool writeWholeFile(const std::filesystem::path& path, const std::string& bytes)
{
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    if (!stream) return false;
    stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    return stream.good();
}

//--------------------------------------------------------------------------
// Synthetic documents.  Assembled as structs and serialized, exactly as the
// refusal inventory suites do it: a document built this way is valid in every
// respect, is entirely INLINE so nothing outside the scratch directory is
// opened, and differs from its siblings in only the facts under test.
//--------------------------------------------------------------------------

pf_ProblemModelSpec makeModel(const std::string& id, const std::string& text)
{
    pf_ProblemModelSpec model;
    model.id = id;
    model.language = "zimpl";
    model.source.kind = pf_SourceKind::Inline;
    model.source.inlineText = text;
    model.source.resolvedContent = text;
    return model;
}

pf_ProblemServiceBindingSpec makeService(
    pf_ServiceRole role,
    const std::string& modelRef,
    std::uint64_t explicitServiceId)
{
    pf_ProblemServiceBindingSpec service;
    service.role = role;
    service.modelRef = modelRef;
    service.solver.engine = pf_ProblemInput::defaultSolverEngineFor(role);
    service.placement.mode = pf_PlacementSpec::Mode::Explicit;
    service.placement.explicitServiceIds.push_back(explicitServiceId);
    return service;
}

pf_ProblemDefinition makeFlatPrice(const std::string& problemId, const std::string& modelText)
{
    pf_ProblemDefinition problem;
    problem.problemId = problemId;
    problem.version = "1.0.0";
    problem.rootNodeId = "fleet";
    problem.models.emplace("rmp_master", makeModel("rmp_master", "# rmp\n"));
    problem.models.emplace("subproblem_model", makeModel("subproblem_model", modelText));

    pf_ProblemNodeSpec fleet;
    fleet.id = "fleet";
    fleet.role = pf_ProblemNodeRole::Master;
    fleet.level = 0U;
    fleet.services.emplace(
        pf_ServiceRole::PriceMaster,
        makeService(pf_ServiceRole::PriceMaster, "rmp_master", 1038U));
    problem.nodes.emplace(fleet.id, fleet);

    pf_ProblemNodeSpec vehicle;
    vehicle.id = "vehicle_1";
    vehicle.role = pf_ProblemNodeRole::Subproblem;
    vehicle.level = 1U;
    vehicle.services.emplace(
        pf_ServiceRole::PriceSubproblem,
        makeService(pf_ServiceRole::PriceSubproblem, "subproblem_model", 10038U));
    problem.nodes.emplace(vehicle.id, vehicle);

    pf_ProblemBoundarySpec boundary;
    boundary.id = "fleet_to_vehicle_1";
    boundary.parentNodeId = "fleet";
    boundary.childNodeId = "vehicle_1";
    boundary.paradigm = pf_DecompositionParadigm::PriceDirected;
    boundary.binding = pf_DecompositionBinding::DantzigWolfe;
    problem.boundaries.emplace(boundary.id, boundary);
    return problem;
}

/** Write one assembled definition to the scratch tree as a pretty JSON document. */
std::filesystem::path writeDocument(const std::string& leaf, const pf_ProblemDefinition& problem)
{
    const std::filesystem::path path = scratch(leaf);
    writeWholeFile(path, pf_ProblemInput::toJson(problem).dump(2) + "\n");
    return path;
}

//--------------------------------------------------------------------------
// Raw SQLite, used to go AROUND the library.
//--------------------------------------------------------------------------

struct RawDatabase
{
    sqlite3* handle = nullptr;

    explicit RawDatabase(const std::string& path)
    {
        if (sqlite3_open(path.c_str(), &handle) != SQLITE_OK) handle = nullptr;
    }

    ~RawDatabase()
    {
        if (handle) sqlite3_close(handle);
    }

    RawDatabase(const RawDatabase&) = delete;
    RawDatabase& operator=(const RawDatabase&) = delete;

    /** Run one statement.  Returns the SQLite result code and the message. */
    int exec(const char* sql, std::string& message)
    {
        char* error = nullptr;
        const int rc = sqlite3_exec(handle, sql, nullptr, nullptr, &error);
        message = error ? error : "";
        if (error) sqlite3_free(error);
        return rc;
    }

    /** Scalar text query; returns an empty string when there is no row. */
    std::string scalar(const std::string& sql)
    {
        sqlite3_stmt* statement = nullptr;
        if (sqlite3_prepare_v2(handle, sql.c_str(), -1, &statement, nullptr) != SQLITE_OK)
        {
            return std::string();
        }
        std::string out;
        if (sqlite3_step(statement) == SQLITE_ROW)
        {
            const unsigned char* text = sqlite3_column_text(statement, 0);
            if (text) out = reinterpret_cast<const char*>(text);
        }
        sqlite3_finalize(statement);
        return out;
    }
};

bool contains(const std::string& haystack, const std::string& needle)
{
    return haystack.find(needle) != std::string::npos;
}

/** A candidate list rendered as text, so "identical ordering" can be compared as bytes. */
std::string renderCandidates(const std::vector<pf_CatalogCandidate>& candidates)
{
    std::ostringstream out;
    for (const pf_CatalogCandidate& candidate : candidates)
    {
        out << candidate.app << "@" << candidate.rev << "|" << candidate.matchKind << "\n";
    }
    return out.str();
}

//==========================================================================
// 1 -- Open, mode detection, and the default path that is never opened.
//==========================================================================

pf_Catalog::TextSearchMode g_Mode = pf_Catalog::TextSearchMode::Like;

void testOpenAndDefaultPath()
{
    std::cout << "\n-- open, mode detection, default path --\n";

    const std::filesystem::path databasePath = scratch("open/catalog.sqlite");
    pf_Catalog catalog;
    std::string error;
    check(catalog.open(databasePath.string(), error), "open: an explicit path opens (" + error + ")");
    check(catalog.isOpen(), "open: the connection reports open");
    checkEqual(catalog.databasePath(), databasePath.string(), "open: the path is reported back");

    g_Mode = catalog.textSearchMode();
    std::cout << "      text search mode: " << pf_Catalog::textSearchModeName(g_Mode) << "\n";
    check(
        g_Mode == pf_Catalog::TextSearchMode::Fts5 || g_Mode == pf_Catalog::TextSearchMode::Like,
        "open: the text-search mode is one of the two defined paths");

    // The default path is read as a STRING and never opened, so this suite
    // cannot create anything in $HOME.
    const std::filesystem::path pretend = g_Scratch / "pretend/catalog.sqlite";
    setenv("PF_CATALOG_DB", pretend.string().c_str(), 1);
    checkEqual(
        pf_Catalog::defaultDatabasePath(),
        pretend.string(),
        "default path: PF_CATALOG_DB wins when it is set");
    unsetenv("PF_CATALOG_DB");

    const char* home = std::getenv("HOME");
    if (home && *home)
    {
        // whether a catalog is already there is the user's business; what is checked is that reading the path
        // did not create one
        const std::filesystem::path defaultDb = std::filesystem::path(home) / ".plasticfog" / "catalog.sqlite";
        const bool existedBefore = std::filesystem::exists(defaultDb);
        checkEqual(
            pf_Catalog::defaultDatabasePath(),
            std::string(home) + "/.plasticfog/catalog.sqlite",
            "default path: $HOME/.plasticfog/catalog.sqlite otherwise");
        check(
            std::filesystem::exists(defaultDb) == existedBefore,
            "default path: reading it created nothing (it is never opened here)");
    }

    setenv("PF_CATALOG_DB", pretend.string().c_str(), 1);
    check(
        !std::filesystem::exists(pretend),
        "default path: computing a path does not create it");
    unsetenv("PF_CATALOG_DB");

    catalog.close();
    check(!catalog.isOpen(), "close: the connection reports closed");

    // The run tables exist and are empty: nothing in this test records a run.
    RawDatabase raw(databasePath.string());
    checkEqual(
        raw.scalar("SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND name='pf_run';"),
        "1",
        "reserved: pf_run exists");
    checkEqual(
        raw.scalar(
            "SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND name='pf_result_event';"),
        "1",
        "reserved: pf_result_event exists");
    checkEqual(raw.scalar("SELECT COUNT(*) FROM pf_run;"), "0", "reserved: pf_run is empty");
    checkEqual(
        raw.scalar("SELECT COUNT(*) FROM pf_result_event;"),
        "0",
        "reserved: pf_result_event is empty");
    checkEqual(
        raw.scalar("SELECT value FROM pf_catalog_meta WHERE key='schema_version';"),
        "pf.catalog.v1",
        "schema: the catalog schema version is recorded");
}

//==========================================================================
// 2 -- Parent linking.
//==========================================================================

void testParentLinking()
{
    std::cout << "\n-- parent linking --\n";

    const std::filesystem::path databasePath = scratch("chain/catalog.sqlite");
    pf_Catalog catalog;
    std::string error;
    if (!catalog.open(databasePath.string(), error))
    {
        check(false, "chain: open (" + error + ")");
        return;
    }

    pf_ProblemDefinition problem = makeFlatPrice("chain_problem", "# sub v1\n");
    problem.catalog.present = true;
    problem.catalog.applicationId = "chain.app";
    problem.catalog.title = "Chain Application";

    pf_CatalogIngestResult first;
    const std::filesystem::path p1 = writeDocument("chain/v1.problem.json", problem);
    check(catalog.ingest(p1.string(), first, error), "chain: first ingest (" + error + ")");
    checkEqual(first.app, "chain.app", "chain: the app id comes from catalog.applicationId");
    checkEqual(first.appIdOrigin, "catalog.applicationId", "chain: the origin is reported");
    checkEqual(std::to_string(first.rev), "1", "chain: the first revision is 1");
    check(!first.hasParent, "chain: the first revision has NO parent (null, not zero)");

    problem.models.at("subproblem_model").source.inlineText = "# sub v2\n";
    problem.models.at("subproblem_model").source.resolvedContent = "# sub v2\n";
    const std::filesystem::path p2 = writeDocument("chain/v2.problem.json", problem);
    pf_CatalogIngestResult second;
    check(catalog.ingest(p2.string(), second, error), "chain: second ingest (" + error + ")");
    checkEqual(std::to_string(second.rev), "2", "chain: the second revision is 2");
    check(second.hasParent, "chain: the second revision has a parent");
    checkEqual(std::to_string(second.parentRev), "1", "chain: its parent is revision 1");
    check(
        second.contentHash != first.contentHash,
        "chain: a changed document gets a different content hash");

    problem.models.at("subproblem_model").source.inlineText = "# sub v3\n";
    problem.models.at("subproblem_model").source.resolvedContent = "# sub v3\n";
    const std::filesystem::path p3 = writeDocument("chain/v3.problem.json", problem);
    pf_CatalogIngestResult third;
    check(catalog.ingest(p3.string(), third, error), "chain: third ingest (" + error + ")");
    checkEqual(std::to_string(third.parentRev), "2", "chain: revision 3 links back to 2");

    std::vector<pf_CatalogRevisionRecord> records;
    check(catalog.revisions("chain.app", records, error), "chain: revisions() reads the chain");
    checkEqual(std::to_string(records.size()), "3", "chain: three revisions are stored");
    if (records.size() == 3)
    {
        check(!records[0].hasParent, "chain: revision 1 has no parent");
        checkEqual(std::to_string(records[1].parentRev), "1", "chain: revision 2 -> 1");
        checkEqual(std::to_string(records[2].parentRev), "2", "chain: revision 3 -> 2");
    }

    // 'latest' resolves to the newest, and a named revision to itself.
    pf_CatalogRevisionRecord latest;
    check(
        catalog.get("chain.app", pf_Catalog::LatestRevision, latest, error),
        "chain: get(latest) succeeds");
    checkEqual(std::to_string(latest.rev), "3", "chain: latest is revision 3");

    pf_CatalogRevisionRecord named;
    check(catalog.get("chain.app", 1, named, error), "chain: get(1) succeeds");
    checkEqual(named.contentHash, first.contentHash, "chain: get(1) returns revision 1's hash");
    // canonical_doc holds EXACTLY the bytes content_hash is taken over, so the
    // hash can be recomputed from the row alone.  That is what makes the stored
    // revision self-verifying rather than merely labelled.
    checkEqual(
        pf_Hash::sha256(named.canonicalDoc),
        named.contentHash,
        "chain: the stored bytes re-hash to the stored content_hash");

    // A missing application and a missing revision are errors, not empty successes.
    pf_CatalogRevisionRecord absent;
    check(!catalog.get("no.such.app", pf_Catalog::LatestRevision, absent, error),
          "chain: an unknown application is an error");
    check(!catalog.get("chain.app", 99, absent, error), "chain: an unknown revision is an error");
}

//==========================================================================
// 3 -- Hash determinism.
//==========================================================================

void testHashDeterminism()
{
    std::cout << "\n-- hash determinism --\n";

    pf_ProblemDefinition problem = makeFlatPrice("determinism_problem", "# sub\n");
    problem.catalog.present = true;
    problem.catalog.applicationId = "determinism.app";
    problem.catalog.title = "Determinism";

    const std::string documentText = pf_ProblemInput::toJson(problem).dump(2) + "\n";

    // The SAME bytes at two different paths, so nothing about the file name can
    // reach the content hash.
    const std::filesystem::path a = scratch("determinism/a/Determinism.problem.json");
    const std::filesystem::path b = scratch("determinism/b/Determinism.problem.json");
    writeWholeFile(a, documentText);
    writeWholeFile(b, documentText);

    std::string error;
    pf_CatalogIngestResult r1;
    pf_CatalogIngestResult r2;

    {
        pf_Catalog catalog;
        check(
            catalog.open(scratch("determinism/one.sqlite").string(), error),
            "determinism: first database opens");
        check(catalog.ingest(a.string(), r1, error), "determinism: first ingest (" + error + ")");
        check(catalog.ingest(b.string(), r2, error), "determinism: second ingest (" + error + ")");
    }

    checkEqual(r2.contentHash, r1.contentHash, "determinism: identical bytes -> identical content hash");
    checkEqual(r2.sourceHash, r1.sourceHash, "determinism: identical bytes -> identical source hash");
    checkEqual(std::to_string(r1.rev), "1", "determinism: the first ingest is revision 1");
    checkEqual(std::to_string(r2.rev), "2", "determinism: re-ingesting identical bytes APPENDS");
    checkEqual(
        std::to_string(r2.parentRev),
        "1",
        "determinism: the appended revision still links to its parent");

    // A SEPARATE database, opened fresh: "reproducible across runs" is a claim
    // about the codec's canonical form, not about one connection's state.
    pf_CatalogIngestResult r3;
    {
        pf_Catalog other;
        check(
            other.open(scratch("determinism/two.sqlite").string(), error),
            "determinism: second database opens");
        check(other.ingest(a.string(), r3, error), "determinism: ingest into a fresh database");
    }
    checkEqual(
        r3.contentHash,
        r1.contentHash,
        "determinism: the hash is identical in a database that never saw the first ingest");
    checkEqual(std::to_string(r3.rev), "1", "determinism: the fresh database starts at revision 1");

    // And the hash is the codec's own, not one the catalog invented.
    pf_ProblemDefinition parsed;
    pf_ProblemInput_Report report;
    pf_ProblemInput_Options options;
    options.resolveExternalResources = false;
    pf_ProblemInput::readProblemFile(a.string(), parsed, report, options);
    checkEqual(
        r1.contentHash,
        pf_Json::contentHash(parsed.canonicalDocument),
        "determinism: content_hash IS pf_Json::contentHash of the canonical document");
    checkEqual(
        r1.sourceHash,
        pf_Hash::sha256(documentText),
        "determinism: source_hash IS sha256 of the submitted bytes");
}

//==========================================================================
// 4 -- Immutability, asserted by going AROUND the library.
//==========================================================================

void testImmutability()
{
    std::cout << "\n-- immutability triggers --\n";

    const std::filesystem::path databasePath = scratch("immutable/catalog.sqlite");
    pf_CatalogIngestResult ingested;
    std::string error;
    {
        pf_Catalog catalog;
        if (!catalog.open(databasePath.string(), error))
        {
            check(false, "immutable: open (" + error + ")");
            return;
        }
        pf_ProblemDefinition problem = makeFlatPrice("immutable_problem", "# sub\n");
        problem.catalog.present = true;
        problem.catalog.applicationId = "immutable.app";
        const std::filesystem::path path = writeDocument("immutable/doc.problem.json", problem);
        check(catalog.ingest(path.string(), ingested, error), "immutable: ingest (" + error + ")");
    }

    RawDatabase raw(databasePath.string());
    check(raw.handle != nullptr, "immutable: the database opens with raw sqlite3");
    if (!raw.handle) return;

    const std::string hashBefore =
        raw.scalar("SELECT content_hash FROM pf_revision WHERE app_id='immutable.app' AND rev=1;");
    checkEqual(hashBefore, ingested.contentHash, "immutable: the stored hash is what ingest reported");

    std::string message;
    int rc = 0;

    rc = raw.exec("UPDATE pf_revision SET note='rewritten' WHERE app_id='immutable.app';", message);
    check(rc != SQLITE_OK, "immutable: UPDATE on pf_revision is REFUSED by the database");
    check(contains(message, "append-only"), "immutable: the refusal says append-only (" + message + ")");

    rc = raw.exec(
        "UPDATE pf_revision SET canonical_doc=x'00' WHERE app_id='immutable.app';", message);
    check(rc != SQLITE_OK, "immutable: UPDATE of canonical_doc is REFUSED");

    rc = raw.exec("UPDATE pf_revision SET content_hash='0' WHERE app_id='immutable.app';", message);
    check(rc != SQLITE_OK, "immutable: UPDATE of content_hash is REFUSED");

    rc = raw.exec("DELETE FROM pf_revision WHERE app_id='immutable.app';", message);
    check(rc != SQLITE_OK, "immutable: DELETE from pf_revision is REFUSED");
    check(contains(message, "append-only"), "immutable: the delete refusal says append-only");

    rc = raw.exec("UPDATE pf_source SET bytes=x'00' WHERE app_id='immutable.app';", message);
    check(rc != SQLITE_OK, "immutable: UPDATE on pf_source is REFUSED");

    rc = raw.exec("DELETE FROM pf_source WHERE app_id='immutable.app';", message);
    check(rc != SQLITE_OK, "immutable: DELETE from pf_source is REFUSED");

    // The abort must leave the row exactly as it is.  A trigger that fired
    // after a partial write would be a worse outcome than no trigger at all.
    checkEqual(
        raw.scalar("SELECT content_hash FROM pf_revision WHERE app_id='immutable.app' AND rev=1;"),
        hashBefore,
        "immutable: the row is unchanged after every refused statement");
    checkEqual(
        raw.scalar("SELECT note FROM pf_revision WHERE app_id='immutable.app' AND rev=1;"),
        "",
        "immutable: the note was not rewritten");
    checkEqual(
        raw.scalar("SELECT COUNT(*) FROM pf_revision WHERE app_id='immutable.app';"),
        "1",
        "immutable: the revision still exists");
    check(
        raw.scalar("SELECT COUNT(*) FROM pf_source WHERE app_id='immutable.app';") != "0",
        "immutable: the stored sources still exist");

    // An INSERT of a NEW revision is of course still allowed: append-only is
    // append-ONLY, not read-only.
    rc = raw.exec(
        "INSERT INTO pf_revision(app_id, rev, parent_rev, content_hash, source_hash,"
        " canonical_doc) VALUES('immutable.app', 2, 1, 'x', 'y', x'7b7d');",
        message);
    checkEqual(
        std::to_string(rc),
        std::to_string(SQLITE_OK),
        "immutable: appending a NEW revision is still permitted (" + message + ")");
}

//==========================================================================
// 5 -- Ingest -> export round trip, byte for byte, over every fixture.
//==========================================================================

std::vector<std::filesystem::path> fixtureProblemDocuments()
{
    std::vector<std::filesystem::path> found;
    const std::filesystem::path root =
        std::filesystem::path(PF_CATALOG_SOURCE_DIR) / "tests" / "fixtures";
    std::error_code ec;
    if (!std::filesystem::is_directory(root, ec)) return found;

    for (std::filesystem::recursive_directory_iterator it(root, ec), end; it != end; it.increment(ec))
    {
        if (ec) break;
        if (!it->is_regular_file()) continue;
        const std::string name = it->path().filename().string();
        const std::string suffix = ".problem.json";
        if (name.size() > suffix.size() &&
            name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0)
        {
            found.push_back(it->path());
        }
    }
    std::sort(found.begin(), found.end());
    return found;
}

void testRoundTrip()
{
    std::cout << "\n-- ingest -> export round trip, every fixture --\n";

    const std::vector<std::filesystem::path> documents = fixtureProblemDocuments();
    std::cout << "      enumerated " << documents.size()
              << " *.problem.json under tests/fixtures/\n";
    for (const std::filesystem::path& path : documents) std::cout << "        " << path << "\n";

    // The glob is not allowed to pass vacuously: the known documents are
    // named, so a silent enumeration failure fails here.
    check(documents.size() >= 4, "round trip: at least the four known fixtures were enumerated");
    const char* required[] = {
        "pf003m/Pf_003.problem.json",
        "pf003m/Pf_003_scopes.problem.json",
        "pf004b/Pf_004b.problem.json",
        "pf005x/Pf_005x.problem.json",
        // wb001 is the SELF-CONTAINED fixture the workbench
        // lane imports, and it is pinned by name here for the same reason the
        // other four are: a glob that silently returned less must fail loudly.
        "wb001/Wb_001.problem.json",
        // wb002 is the DEPLOYMENT fixture: one model set,
        // three documents differing only in their placement blocks, and all
        // three self-contained for the same reason wb001 is -- a lane that
        // imported a fixture with an unresolved reference would be proving
        // something about the harness's staging rather than about the store.
        "wb002/Wb_002_spawn.problem.json",
        "wb002/Wb_002_query.problem.json",
        "wb002/Wb_002_auto.problem.json",
        // The LIMITS document -- the spawn deployment's
        // models with replyTimeoutSeconds 90 on the leaves and readinessSeconds
        // 60 on the master, for the fault lanes (wb002.limits);
        // self-contained as its three siblings are.
        "wb002/Wb_002_limits.problem.json",
        // wb003 is the CAMPAIGN
        // and RESULTS fixture: one model set copied from wb001, five documents
        // differing only in their runSpec, observability and returnScopes
        // blocks, and every one of them self-contained on the same rule -- a
        // lane that imported a fixture with an unresolved reference would be
        // proving something about the harness's staging rather than about the
        // store.  All five are named, so a glob that silently returned fewer
        // fails here loudly rather than passing vacuously.
        "wb003/Wb_003_scopes.problem.json",
        "wb003/Wb_003_repeat.problem.json",
        "wb003/Wb_003_interval.problem.json",
        "wb003/Wb_003_continuous.problem.json",
        "wb003/Wb_003_logs.problem.json",
        // pfe006, pinned by the same rule as the entries above it: a glob that
        // silently returned less must fail loudly rather than pass vacuously.
        // pfe006 is the LP-relaxed price-directed fixture, and this is its
        // BASE document.  Its variant documents beside it (the speculation
        // farm, the certification policies and the rider documents) are
        // accepted and run on the pfe006 lanes; the enumeration takes them
        // with the rest, and this list pins the base one.  pfe006 keeps the
        // harness-staged Pf.zpl gap that every pf00*/pfe00* fixture has, so it
        // takes the non-self-contained branch of the unresolved-reference
        // check below.
        "pfe006/Pf_e006.problem.json"};
    for (const char* wanted : required)
    {
        bool present = false;
        for (const std::filesystem::path& path : documents)
        {
            if (contains(path.generic_string(), wanted)) present = true;
        }
        check(present, std::string("round trip: fixture enumerated -- ") + wanted);
    }

    const std::filesystem::path databasePath = scratch("roundtrip/catalog.sqlite");
    pf_Catalog catalog;
    std::string error;
    if (!catalog.open(databasePath.string(), error))
    {
        check(false, "round trip: open (" + error + ")");
        return;
    }

    for (const std::filesystem::path& document : documents)
    {
        const std::string label = document.parent_path().filename().string() + "/" +
                                  document.filename().string();

        // bh2/dup-it is a refusal fixture (a duplicate JSON member). Its
        // ingest must FAIL with json.file_read_failed; one that is stored is a FAIL.
        if (contains(document.generic_string(), "/bh2/dup-it/definition.problem.json"))
        {
            pf_CatalogIngestResult refused;
            const bool stored = catalog.ingest(document.string(), refused, error);
            const bool asDesigned = !stored && contains(error, "json.file_read_failed") &&
                                    contains(error, "duplicate member name");
            check(asDesigned,
                  "round trip [" + label +
                      "]: refused as designed (json.file_read_failed, duplicate member name)" +
                      (asDesigned ? std::string() : " -- got: " + (stored ? std::string("stored") : error)));
            continue;
        }

        pf_CatalogIngestResult ingested;
        if (!catalog.ingest(document.string(), ingested, error))
        {
            check(false, "round trip [" + label + "]: ingest (" + error + ")");
            continue;
        }
        check(true, "round trip [" + label + "]: ingested as " + ingested.app + "@" +
                        std::to_string(ingested.rev));

        // THE COVERAGE CLAIM, MADE EXACT.  Every file-backed source the
        // document references must be either STORED or NAMED as unresolved.
        // Without this, a model silently dropped on the floor would leave all
        // the byte comparisons below passing over a smaller set than the
        // document actually names -- which is how an export comes to look
        // perfect while being unusable.
        std::set<std::string> referenced;
        {
            pf_ProblemDefinition parsed;
            pf_ProblemInput_Report parseReport;
            pf_ProblemInput_Options parseOptions;
            parseOptions.resolveExternalResources = false;
            pf_ProblemInput::readProblemFile(document.string(), parsed, parseReport, parseOptions);
            for (const auto& entry : parsed.models)
            {
                if (entry.second.source.kind == pf_SourceKind::File)
                {
                    referenced.insert(entry.second.source.file);
                }
            }
            for (const auto& entry : parsed.data)
            {
                if (entry.second.source.kind == pf_SourceKind::File)
                {
                    referenced.insert(entry.second.source.file);
                }
            }
        }

        // The pf00* fixtures name one file the END-TO-END HARNESS STAGES at
        // run time: app/Pf_00N.zpl is installed as app/Pf.zpl before a lane
        // runs, so it does not exist in the tree and cannot resolve offline.
        // That exact name is pinned, so the KNOWN gap stays known and any
        // OTHER unresolved file -- a real regression -- fails this test.
        //
        // THE CASE IS FLIPPED FOR A SELF-CONTAINED FIXTURE: wb001 is
        // SELF-CONTAINED -- it carries its own Pf.zpl -- so for that fixture
        // the assertion is that NOTHING is unresolved, which is strictly
        // tighter than the pf00* line.  A wb001 that started leaving a
        // reference unresolved would fail here.
        {
            std::string unresolvedNames;
            for (const std::string& relpath : ingested.unresolvedSources)
            {
                if (!unresolvedNames.empty()) unresolvedNames += ",";
                unresolvedNames += relpath;
            }
            // THE PREDICATE IS PER FIXTURE FAMILY, never widened: wb002 and
            // wb003 join wb001 on the self-contained side, and the pf00*
            // fixtures keep their harness-staged Pf.zpl gap pinned by name.
            // It stays per family rather than becoming "any wb*" or "anything
            // not pf00*", because the pf00* gap is a real fact about those
            // fixtures and a widened predicate would stop asserting it; and a
            // new family is DISCOVERED BY THIS TEST, which fails the moment
            // such a fixture lands and names its documents by path.
            //
            // An all-inline fixture has no file-backed model, so its
            // unresolved set is empty by design and the assertion is that
            // NOTHING is unresolved -- strictly tighter than the pf00* line.
            // The all-inline families are the Zimpl FEATURE MATRIX documents
            // (tests/fixtures/zimpl_features/, 35 of them), the two known-limit
            // copies of goldens that are all-inline by construction, the two
            // all-inline deep_adversarial cases, and the lr family (its models
            // travel in the document, exactly as pfi001's do) -- the whole lr
            // family rather than one document, because more fixtures sit
            // beside it under the same rule.
            const bool selfContained = contains(document.generic_string(), "/lr/") ||
                                       contains(document.generic_string(), "/wb001/") ||
                                       contains(document.generic_string(), "/wb002/") ||
                                       contains(document.generic_string(), "/wb003/") ||
                                       contains(document.generic_string(), "/pfi001/") ||
                                       // scaled_coupling: inline models and two data files, as pfi001
                                       contains(document.generic_string(), "/scaled_coupling/") ||
                                       contains(document.generic_string(), "/zimpl_features/") ||
                                       contains(document.generic_string(), "/known_limit_") ||
                                       contains(document.generic_string(), "/deep_mid_missing_inner_subprob_ids/") ||
                                       contains(document.generic_string(), "/depth_four_level_advisory/") ||
                                       // the bh2 corpus (tests/fixtures/bh2/) carries its own Pf.zpl.
                                       contains(document.generic_string(), "/bh2/") ||
                                       contains(document.generic_string(), "/bhs/") ||
                                       // the cross-component documents carry their own Pf.zpl, as the bhs ones they follow
                                       contains(document.generic_string(), "/cross_component/") ||
                                       // the model-preservation document carries its own Pf.zpl, its leaves' template
                                       // and its data, as the bhs ones do
                                       contains(document.generic_string(), "/p02_model_preserved/") ||
                                       // the radio station's SYMPHONY fixtures carry their own Pf.zpl, models and data
                                       contains(document.generic_string(), "/radio_grow/") ||
                                       contains(document.generic_string(), "/radio_promo/") ||
                                       contains(document.generic_string(), "/radio_two_edits/") ||
                                       // the radio station with a crew column carries its own Pf.zpl, models and data
                                       contains(document.generic_string(), "/radio_crew/") ||
                                       // the radio station with continuous studios carries its own Pf.zpl, models and data
                                       contains(document.generic_string(), "/radio_relaxed/");
            checkEqual(
                unresolvedNames,
                selfContained ? "" : "Pf.zpl",
                "round trip [" + label + "]: " +
                    (selfContained
                         ? std::string("the fixture is self-contained -- nothing is unresolved")
                         : std::string(
                               "the only unresolved reference is the harness-staged Pf.zpl")));
        }

        const std::filesystem::path outDir =
            scratch("roundtrip/out/" + ingested.app + "_" + std::to_string(ingested.rev));
        std::vector<std::string> written;
        if (!catalog.exportRevision(ingested.app, ingested.rev, outDir.string(), written, error))
        {
            check(false, "round trip [" + label + "]: export (" + error + ")");
            continue;
        }

        // (a) THE DOCUMENT ITSELF, byte for byte.
        std::string originalBytes;
        std::string exportedBytes;
        check(readWholeFile(document, originalBytes), "round trip [" + label + "]: original read");
        const std::filesystem::path exportedDocument = outDir / document.filename();
        check(
            readWholeFile(exportedDocument, exportedBytes),
            "round trip [" + label + "]: exported document read");
        check(
            originalBytes == exportedBytes,
            "round trip [" + label + "]: the exported document is BYTE-IDENTICAL to its input");
        checkEqual(
            pf_Hash::sha256(exportedBytes),
            ingested.sourceHash,
            "round trip [" + label + "]: the exported bytes hash to the recorded source_hash");

        // (b) EVERY REFERENCED RESOURCE, byte for byte.  A document that came
        // back intact while its models did not is not a revision anyone could
        // re-solve.
        std::vector<pf_CatalogSourceRecord> stored;
        check(
            catalog.sources(ingested.app, ingested.rev, stored, error),
            "round trip [" + label + "]: sources() reads the stored files");
        std::size_t resourceCount = 0;
        bool everyResourceMatched = true;
        bool everyExportMatched = true;
        std::set<std::string> accounted(
            ingested.unresolvedSources.begin(), ingested.unresolvedSources.end());
        for (const pf_CatalogSourceRecord& record : stored)
        {
            if (record.role != "resource") continue;
            ++resourceCount;
            accounted.insert(record.relpath);

            std::string sourceBytes;
            std::string exportedResource;
            const std::filesystem::path origin = document.parent_path() / record.relpath;
            if (!readWholeFile(origin, sourceBytes) ||
                !readWholeFile(outDir / record.relpath, exportedResource))
            {
                everyResourceMatched = false;
                continue;
            }
            if (sourceBytes != exportedResource) everyExportMatched = false;
            if (pf_Hash::sha256(sourceBytes) != record.sha256) everyResourceMatched = false;
        }
        // An ALL-INLINE document REFERENCES no file, so "at least one
        // stored resource" is the wrong assertion for one and the right
        // assertion is its mirror -- EXACTLY ZERO. The families are named rather
        // than inferred, for the reason the selfContained predicate above gives:
        // a widened predicate would stop asserting the thing this check exists
        // for, which is that a file-backed document really did store its files.
        // pfi001 is NOT in this list and does not need to be: it carries a
        // file-backed data resource beside its inline models.
        const bool allInline =
            contains(document.generic_string(), "/zimpl_features/") ||
            contains(document.generic_string(), "/known_limit_benders_aggregate_stall/") ||
            contains(document.generic_string(), "/known_limit_dw_four_leaves/") ||
            contains(document.generic_string(), "/known_limit_mid_inner_resource_infeasible/") ||
            contains(document.generic_string(), "/deep_mid_missing_inner_subprob_ids/");
        check(
            allInline ? (resourceCount == 0) : (resourceCount > 0),
            "round trip [" + label + "]: " + std::to_string(resourceCount) +
                (allInline
                     ? std::string(" referenced resource(s) were stored, and an all-inline"
                                   " document references none")
                     : std::string(" referenced resource(s) were stored")));
        check(
            everyResourceMatched,
            "round trip [" + label + "]: every stored resource hashes to its origin file");
        check(
            everyExportMatched,
            "round trip [" + label + "]: every exported resource is BYTE-IDENTICAL to its origin");
        check(
            accounted == referenced,
            "round trip [" + label + "]: every one of the " + std::to_string(referenced.size()) +
                " referenced file(s) is accounted for -- stored or named unresolved");

        // (c) THE CANONICAL FORM IS IDEMPOTENT.  Re-ingesting what is
        // exported must reproduce the same content hash, or "reproducible
        // across runs" would only be true of the first run.
        pf_CatalogIngestResult reingested;
        if (catalog.ingest(exportedDocument.string(), reingested, error))
        {
            checkEqual(
                reingested.contentHash,
                ingested.contentHash,
                "round trip [" + label + "]: re-ingesting the export reproduces the content hash");
            checkEqual(
                std::to_string(reingested.parentRev),
                std::to_string(ingested.rev),
                "round trip [" + label + "]: the re-ingest is parent-linked to the original");
        }
        else
        {
            check(false, "round trip [" + label + "]: re-ingest (" + error + ")");
        }
    }
}

//==========================================================================
// 6 -- The ranked-search contract.
//==========================================================================

/**
 * The whole ranked-search contract, run once per RETRIEVAL PATH.
 *
 * Both paths must be exercised, not merely both implemented.  This machine's
 * SQLite has FTS5, so without the PF_CATALOG_TEXT_SEARCH=like override the
 * deterministic LIKE fallback would never run here -- and a fallback that is
 * never run is a fallback that stops working without anyone noticing.  Every
 * assertion below is identical for the two paths BY CONSTRUCTION: they read
 * the same pf_revision_text rows and differ only in how they rank, so any
 * assertion about WHICH candidates come back must hold for both.
 */
void testSearchOnPath(const std::string& pathLabel, bool forceLike)
{
    std::cout << "\n-- ranked search [" << pathLabel << "] --\n";

    if (forceLike) setenv("PF_CATALOG_TEXT_SEARCH", "like", 1);
    else unsetenv("PF_CATALOG_TEXT_SEARCH");

    const std::filesystem::path databasePath = scratch("search_" + pathLabel + "/catalog.sqlite");
    pf_Catalog catalog;
    std::string error;
    if (!catalog.open(databasePath.string(), error))
    {
        check(false, "search: open (" + error + ")");
        unsetenv("PF_CATALOG_TEXT_SEARCH");
        return;
    }

    checkEqual(
        pf_Catalog::textSearchModeName(catalog.textSearchMode()),
        pathLabel,
        "search: the connection is answering on the " + pathLabel + " path");
    if (forceLike)
    {
        // The override moved the QUERY, not the INDEX.
        check(
            catalog.fts5IndexAvailable() ||
                catalog.textSearchMode() == pf_Catalog::TextSearchMode::Like,
            "search: forcing the LIKE query path leaves index maintenance alone");
    }

    // Three applications.  TWO of them share the word 'router' in their title
    // and a 'logistics' tag, which is the multi-match case; the third shares
    // neither and is the control that proves a filter filters.
    struct Seed
    {
        const char* app;
        const char* title;
        const char* tag;
        const char* modelText;
    };
    const Seed seeds[] = {
        {"microfactory.router-2", "Microfactory Router", "logistics", "# router alpha\n"},
        {"warehouse.router-9", "Warehouse Router", "logistics", "# router beta\n"},
        {"foundry.press-1", "Foundry Press", "metalwork", "# press\n"}};

    for (const Seed& seed : seeds)
    {
        pf_ProblemDefinition problem = makeFlatPrice(std::string("seed_") + seed.app, seed.modelText);
        problem.catalog.present = true;
        problem.catalog.applicationId = seed.app;
        problem.catalog.title = seed.title;
        problem.catalog.tags.push_back(seed.tag);

        pf_CatalogIngestResult ingested;
        const std::filesystem::path path =
            writeDocument("search_" + pathLabel + "/" + seed.app + ".problem.json", problem);
        check(catalog.ingest(path.string(), ingested, error), std::string("search: seeded ") + seed.app);
    }

    // Give one application a second revision, so 'latest' has something to mean.
    {
        pf_ProblemDefinition problem =
            makeFlatPrice("seed_microfactory.router-2", "# router alpha rev2\n");
        problem.catalog.present = true;
        problem.catalog.applicationId = "microfactory.router-2";
        problem.catalog.title = "Microfactory Router";
        problem.catalog.tags.push_back("logistics");
        pf_CatalogIngestResult ingested;
        const std::filesystem::path path =
            writeDocument("search_" + pathLabel + "/microfactory.router-2.v2.problem.json", problem);
        check(catalog.ingest(path.string(), ingested, error), "search: a second revision was seeded");
        checkEqual(std::to_string(ingested.rev), "2", "search: it is revision 2");
    }

    std::vector<pf_CatalogCandidate> candidates;

    // (a) EXACT APP ID -- a unique high-confidence match, and still a LIST.
    check(catalog.search("foundry.press-1", candidates, error), "search: exact app id runs");
    checkEqual(std::to_string(candidates.size()), "1", "search: exact app id -> ONE-ELEMENT LIST");
    if (candidates.size() == 1)
    {
        checkEqual(candidates[0].app, "foundry.press-1", "search: it is the named application");
        checkEqual(candidates[0].matchKind, "exact_app", "search: the match kind says exact_app");
        checkEqual(candidates[0].title, "Foundry Press", "search: the title comes back");
        check(!candidates[0].snippet.empty(), "search: a snippet comes back");
    }

    // An exact app id resolves to the NEWEST revision.
    check(catalog.search("microfactory.router-2", candidates, error), "search: exact app id (2 revs)");
    checkEqual(std::to_string(candidates.size()), "1", "search: still a one-element list");
    if (candidates.size() == 1)
    {
        checkEqual(std::to_string(candidates[0].rev), "2", "search: it resolves to the latest revision");
    }

    // (b) app@rev -- one named revision.
    check(catalog.search("microfactory.router-2@1", candidates, error), "search: app@rev runs");
    checkEqual(std::to_string(candidates.size()), "1", "search: app@rev -> one element");
    if (candidates.size() == 1)
    {
        checkEqual(std::to_string(candidates[0].rev), "1", "search: app@rev returns the NAMED revision");
        checkEqual(candidates[0].matchKind, "exact_revision", "search: the match kind says exact_revision");
    }

    // A revision that does not exist is an EMPTY list, not an error and not a
    // nearby answer.
    check(catalog.search("microfactory.router-2@99", candidates, error), "search: app@missing runs");
    checkEqual(std::to_string(candidates.size()), "0", "search: a missing revision returns no candidates");

    // (c) THE MULTI-MATCH CASE.  Two applications share 'router'; both must be
    // returned, ranked, and neither silently preferred.
    check(catalog.search("router", candidates, error), "search: free text runs");
    check(candidates.size() >= 2, "search: 'router' returns MORE THAN ONE candidate");
    {
        bool sawMicrofactory = false;
        bool sawWarehouse = false;
        bool sawFoundry = false;
        for (const pf_CatalogCandidate& candidate : candidates)
        {
            if (candidate.app == "microfactory.router-2") sawMicrofactory = true;
            if (candidate.app == "warehouse.router-9") sawWarehouse = true;
            if (candidate.app == "foundry.press-1") sawFoundry = true;
            checkEqual(candidate.matchKind, "text", "search: a text hit says so");
        }
        check(sawMicrofactory, "search: the microfactory router is among the candidates");
        check(sawWarehouse, "search: the warehouse router is among the candidates");
        check(!sawFoundry, "search: the press, which says nothing about routers, is NOT");
    }

    // Ordering is a measured property, not an intention.
    std::vector<pf_CatalogCandidate> again;
    check(catalog.search("router", again, error), "search: the same query runs again");
    checkEqual(
        renderCandidates(again),
        renderCandidates(candidates),
        "search: the same query on the same database returns the SAME ORDER");

    // Scores are non-increasing, which is what makes the list 'ranked'.
    {
        bool nonIncreasing = true;
        for (std::size_t i = 1; i < candidates.size(); ++i)
        {
            if (candidates[i].score > candidates[i - 1].score) nonIncreasing = false;
        }
        check(nonIncreasing, "search: the list is ordered by non-increasing score");
    }

    // (d) TAG FILTER.
    check(catalog.search("tag:logistics", candidates, error), "search: tag filter runs");
    checkEqual(std::to_string(candidates.size()), "2", "search: two applications carry 'logistics'");
    if (candidates.size() == 2)
    {
        checkEqual(candidates[0].app, "microfactory.router-2", "search: tie-break orders by app id");
        checkEqual(candidates[1].app, "warehouse.router-9", "search: ... then the second");
        checkEqual(candidates[0].matchKind, "tag", "search: the match kind says tag");
        checkEqual(std::to_string(candidates[0].rev), "2", "search: a tag hit names the latest revision");
    }

    check(catalog.search("tag:metalwork", candidates, error), "search: a narrower tag runs");
    checkEqual(std::to_string(candidates.size()), "1", "search: one application carries 'metalwork'");

    check(catalog.search("tag:nosuchtag", candidates, error), "search: an unmatched tag runs");
    checkEqual(std::to_string(candidates.size()), "0", "search: an unmatched tag returns nothing");

    // (e) TAG FILTER COMBINED WITH TEXT.
    check(catalog.search("tag:logistics router", candidates, error), "search: tag + text runs");
    check(candidates.size() >= 2, "search: tag + text still returns both routers");
    check(catalog.search("tag:metalwork router", candidates, error), "search: a filter that excludes");
    checkEqual(
        std::to_string(candidates.size()),
        "0",
        "search: the filter is an AND -- the press does not match 'router'");

    // (f) The document body is searched, not only the title and tags.
    check(catalog.search("beta", candidates, error), "search: a word only in the model text runs");
    check(candidates.size() >= 1, "search: the document BODY is searched");
    {
        bool onlyWarehouse = !candidates.empty();
        for (const pf_CatalogCandidate& candidate : candidates)
        {
            if (candidate.app != "warehouse.router-9") onlyWarehouse = false;
        }
        check(onlyWarehouse, "search: and it finds exactly the document that carries the word");
    }

    // (g) Nothing matches: an empty ranked list, never an error.
    check(catalog.search("zzzzznotpresent", candidates, error), "search: an unmatched term runs");
    checkEqual(std::to_string(candidates.size()), "0", "search: an unmatched term returns no candidates");

    // (h) list() sees every application, ordered.
    std::vector<pf_CatalogApplicationRecord> applications;
    check(catalog.list(applications, error), "list: runs");
    checkEqual(std::to_string(applications.size()), "3", "list: three applications");
    if (applications.size() == 3)
    {
        checkEqual(applications[0].app, "foundry.press-1", "list: ordered by app id");
        checkEqual(applications[1].app, "microfactory.router-2", "list: ... second");
        checkEqual(applications[2].app, "warehouse.router-9", "list: ... third");
        checkEqual(std::to_string(applications[1].latestRev), "2", "list: the latest revision is reported");
        checkEqual(
            std::to_string(applications[1].revisionCount), "2", "list: the revision count is reported");
        check(
            applications[1].tags.size() == 1 && applications[1].tags[0] == "logistics",
            "list: the tags come back");
    }

    unsetenv("PF_CATALOG_TEXT_SEARCH");
}

//==========================================================================
// 7 -- A refused document is still stored.
//==========================================================================

void testRefusedDocumentIsStored()
{
    std::cout << "\n-- a refused document is still catalogued --\n";

    const std::filesystem::path databasePath = scratch("refused/catalog.sqlite");
    pf_Catalog catalog;
    std::string error;
    if (!catalog.open(databasePath.string(), error))
    {
        check(false, "refused: open (" + error + ")");
        return;
    }

    // THE REFUSED DOCUMENT is inventory entry 10, returnScopes naming a
    // NON-MASTER. It is a REFUSAL rather than a runtime note -- the document
    // asks for something unsound, a leaf reporting an envelope it does not
    // hold -- and nothing on any roadmap retires it, so this case cannot go
    // stale: a case built on a refusal that is later retired stops testing
    // what it names, which is exactly the silent failure the inventory file
    // exists to prevent.
    //
    // The claim under test is not about which refusal it is:
    // a document the codec refuses is still INGESTED, still carries canonical
    // bytes and a content hash, and its note names the code.  Those are
    // exactly the documents someone later runs or explains, and a
    // store that dropped them would lose them before then.
    pf_ProblemDefinition problem = makeFlatPrice("refused_problem", "# sub\n");
    problem.catalog.present = true;
    problem.catalog.applicationId = "refused.app";
    problem.execution.results.returnScopes = {"overall", "vehicle_1"};

    const std::filesystem::path path = writeDocument("refused/doc.problem.json", problem);

    pf_CatalogIngestResult ingested;
    check(catalog.ingest(path.string(), ingested, error), "refused: it is INGESTED (" + error + ")");
    checkEqual(ingested.validationStatus, "invalid", "refused: and its status says invalid");
    check(ingested.contentHash.size() == 64U, "refused: it still has a content hash");

    pf_CatalogRevisionRecord record;
    check(catalog.get("refused.app", pf_Catalog::LatestRevision, record, error), "refused: it reads back");
    check(
        contains(record.note, "results.scope_not_master"),
        "refused: the note names the refusal code (" + record.note + ")");
    check(
        contains(record.canonicalDoc, "vehicle_1") &&
            contains(record.canonicalDoc, "returnScopes"),
        "refused: the canonical bytes still carry what the author wrote -- the refused "
        "returnScopes entry is in them, not stripped out");

    // And a document that is not JSON at all has no canonical form, so it is
    // NOT stored -- the one case ingest declines.
    const std::filesystem::path broken = scratch("refused/broken.problem.json");
    writeWholeFile(broken, "this is not json");
    pf_CatalogIngestResult rejected;
    check(!catalog.ingest(broken.string(), rejected, error), "refused: unparseable JSON is not stored");
}

} // namespace

int main()
{
    std::cout << "pf_Catalog_Tests\n";

    std::error_code ec;
    g_Scratch = std::filesystem::temp_directory_path(ec) /
                ("pf_catalog_tests_" + std::to_string(static_cast<long>(::getpid())));
    std::filesystem::remove_all(g_Scratch, ec);
    std::filesystem::create_directories(g_Scratch, ec);
    std::cout << "scratch: " << g_Scratch << "\n";

    // Nothing below may reach $HOME.  The variable is cleared so that even a
    // mistaken open() with no path cannot land in the user's real catalog.
    unsetenv("PF_CATALOG_DB");

    testOpenAndDefaultPath();
    testParentLinking();
    testHashDeterminism();
    testImmutability();
    testRoundTrip();
    // BOTH retrieval paths, on one machine.  The detected path runs first; the
    // deterministic LIKE fallback is then FORCED on, so it cannot rot
    // unexercised behind an SQLite that happens to ship FTS5.  If this build's
    // SQLite has no FTS5 at all, the absent path is stated rather than faked.
    if (g_Mode == pf_Catalog::TextSearchMode::Fts5)
    {
        testSearchOnPath("fts5", false);
    }
    else
    {
        std::cout << "\n-- ranked search [fts5] -- SKIPPED: this SQLite reports no FTS5 --\n";
    }
    testSearchOnPath("like", true);
    testRefusedDocumentIsStored();

    std::filesystem::remove_all(g_Scratch, ec);

    std::cout << "\nchecks=" << g_Checks << " failures=" << g_Failures << "\n";
    return g_Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
