//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
// Rules of the catalog's reads and writes (pf_Catalog.h), each a named test:
//
//   repeated_tag     a tag named twice in a query is one tag: the application
//                    carrying it is found
//   read_to_the_end  a read that stops before its scan's end fails; it is never
//                    a complete answer with the rows it did not reach left out
//   export_close     an exported file is counted only once its stream closed
//                    without error: a write that fails at the flush fails the
//                    export
//   single_read      ingest opens its document once, and stores the bytes it
//                    parsed

#include "pf_Catalog.h"
#include "pf_ProblemInput.h"

#include <sqlite3.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include <sys/inotify.h>
#include <unistd.h>

namespace
{

int g_checks = 0;
int g_failures = 0;
std::filesystem::path g_scratch;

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

std::filesystem::path scratch(const std::string& leaf)
{
    const std::filesystem::path path = g_scratch / leaf;
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    return path;
}

pf_ProblemModelSpec model(const std::string& id, const std::string& text)
{
    pf_ProblemModelSpec spec;
    spec.id = id;
    spec.language = "zimpl";
    spec.source.kind = pf_SourceKind::Inline;
    spec.source.inlineText = text;
    spec.source.resolvedContent = text;
    return spec;
}

pf_ProblemServiceBindingSpec service(pf_ServiceRole role, const std::string& modelRef, std::uint64_t id)
{
    pf_ProblemServiceBindingSpec spec;
    spec.role = role;
    spec.modelRef = modelRef;
    spec.solver.engine = pf_ProblemInput::defaultSolverEngineFor(role);
    spec.placement.mode = pf_PlacementSpec::Mode::Explicit;
    spec.placement.explicitServiceIds.push_back(id);
    return spec;
}

// A price-directed master and one leaf, entirely inline, carrying a catalog block.
pf_ProblemDefinition document(const std::string& app, const std::vector<std::string>& tags, const std::string& leafText)
{
    pf_ProblemDefinition problem;
    problem.problemId = app + "_problem";
    problem.version = "1.0.0";
    problem.rootNodeId = "fleet";
    problem.models.emplace("rmp_master", model("rmp_master", "# rmp\n"));
    problem.models.emplace("subproblem_model", model("subproblem_model", leafText));
    pf_ProblemNodeSpec fleet;
    fleet.id = "fleet";
    fleet.role = pf_ProblemNodeRole::Master;
    fleet.level = 0U;
    fleet.services.emplace(pf_ServiceRole::PriceMaster, service(pf_ServiceRole::PriceMaster, "rmp_master", 1038U));
    problem.nodes.emplace(fleet.id, fleet);
    pf_ProblemNodeSpec vehicle;
    vehicle.id = "vehicle_1";
    vehicle.role = pf_ProblemNodeRole::Subproblem;
    vehicle.level = 1U;
    vehicle.services.emplace(pf_ServiceRole::PriceSubproblem,
                             service(pf_ServiceRole::PriceSubproblem, "subproblem_model", 10038U));
    problem.nodes.emplace(vehicle.id, vehicle);
    pf_ProblemBoundarySpec boundary;
    boundary.id = "fleet_to_vehicle_1";
    boundary.parentNodeId = "fleet";
    boundary.childNodeId = "vehicle_1";
    boundary.paradigm = pf_DecompositionParadigm::PriceDirected;
    boundary.binding = pf_DecompositionBinding::DantzigWolfe;
    problem.boundaries.emplace(boundary.id, boundary);
    problem.catalog.present = true;
    problem.catalog.applicationId = app;
    problem.catalog.title = "the " + app + " document";
    problem.catalog.tags = tags;
    return problem;
}

std::string text(const pf_ProblemDefinition& problem)
{
    return pf_ProblemInput::toJson(problem).dump(2) + "\n";
}

std::string write(const std::string& leaf, const std::string& bytes)
{
    const std::filesystem::path path = scratch(leaf);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << bytes;
    out.close();
    return path.string();
}

bool found(const std::vector<pf_CatalogCandidate>& candidates, const std::string& app)
{
    for (const pf_CatalogCandidate& candidate : candidates)
    {
        if (candidate.app == app) return true;
    }
    return false;
}

void caseRepeatedTag()
{
    pf_Catalog catalog;
    std::string error;
    if (!catalog.open(scratch("tags/catalog.sqlite").string(), error))
    {
        check(false, "open (" + error + ")");
        return;
    }
    const std::string path = write("tags/doc.problem.json", text(document("tagged.app", {"routing"}, "# leaf\n")));
    pf_CatalogIngestResult ingested;
    check(catalog.ingest(path, ingested, error), "the tagged application is ingested (" + error + ")");
    std::vector<pf_CatalogCandidate> once;
    check(catalog.search("tag:routing", once, error) && found(once, "tagged.app"), "control: tag:routing finds it");
    std::vector<pf_CatalogCandidate> twice;
    check(catalog.search("tag:routing tag:routing", twice, error) && found(twice, "tagged.app"),
          "a tag named twice is one tag: tag:routing tag:routing finds it");
}

void caseReadToTheEnd()
{
    const std::string database = scratch("corrupt/catalog.sqlite").string();
    {
        pf_Catalog catalog;
        std::string error;
        if (!catalog.open(database, error))
        {
            check(false, "open (" + error + ")");
            return;
        }
        // a leaf model large enough that the stored document lies on overflow pages
        const std::string large = "# leaf\n" + std::string(96 * 1024, '#') + "\n";
        const std::string path = write("corrupt/doc.problem.json", text(document("large.app", {}, large)));
        pf_CatalogIngestResult ingested;
        check(catalog.ingest(path, ingested, error), "the large document is ingested (" + error + ")");
        std::vector<pf_CatalogSourceRecord> records;
        check(catalog.sources("large.app", pf_Catalog::LatestRevision, records, error) && records.size() == 1U,
              "control: its source reads back whole");
    }
    // the closed file: every overflow page of the stored sources zeroed
    std::vector<long long> pages;
    long long pageSize = 0;
    {
        sqlite3* raw = nullptr;
        if (sqlite3_open(database.c_str(), &raw) != SQLITE_OK)
        {
            check(false, "the closed catalog opens raw");
            sqlite3_close(raw);
            return;
        }
        sqlite3_stmt* statement = nullptr;
        if (sqlite3_prepare_v2(raw, "SELECT pageno FROM dbstat WHERE name = 'pf_source' AND pagetype = 'overflow';", -1,
                               &statement, nullptr) == SQLITE_OK)
        {
            while (sqlite3_step(statement) == SQLITE_ROW) pages.push_back(sqlite3_column_int64(statement, 0));
        }
        sqlite3_finalize(statement);
        if (sqlite3_prepare_v2(raw, "PRAGMA page_size;", -1, &statement, nullptr) == SQLITE_OK
            && sqlite3_step(statement) == SQLITE_ROW)
        {
            pageSize = sqlite3_column_int64(statement, 0);
        }
        sqlite3_finalize(statement);
        sqlite3_close(raw);
    }
    check(!pages.empty() && pageSize > 0, "the stored document lies on overflow pages (" + std::to_string(pages.size()) + ")");
    if (pages.empty() || pageSize <= 0) return;
    {
        std::fstream file(database, std::ios::binary | std::ios::in | std::ios::out);
        const std::string zeros(static_cast<std::size_t>(pageSize), '\0');
        for (long long page : pages)
        {
            file.seekp((page - 1) * pageSize);
            file.write(zeros.data(), static_cast<std::streamsize>(zeros.size()));
        }
        file.close();
    }
    pf_Catalog catalog;
    std::string error;
    if (!catalog.open(database, error))
    {
        check(false, "the damaged catalog opens (" + error + ")");
        return;
    }
    std::vector<pf_CatalogSourceRecord> records;
    const bool read = catalog.sources("large.app", pf_Catalog::LatestRevision, records, error);
    check(!read, "a read that could not reach the end of its rows fails (" + std::to_string(records.size())
                     + " record(s) returned)");
    check(error.find("could not be read to the end") != std::string::npos, "and says so (" + error + ")");
}

void caseExportClose()
{
    if (!std::filesystem::exists("/dev/full"))
    {
        check(false, "this host has /dev/full, a device on which every write fails");
        return;
    }
    pf_Catalog catalog;
    std::string error;
    if (!catalog.open(scratch("export/catalog.sqlite").string(), error))
    {
        check(false, "open (" + error + ")");
        return;
    }
    const std::string path = write("export/doc.problem.json", text(document("export.app", {}, "# leaf\n")));
    pf_CatalogIngestResult ingested;
    check(catalog.ingest(path, ingested, error), "the application is ingested (" + error + ")");
    std::vector<std::string> plain;
    check(catalog.exportRevision("export.app", pf_Catalog::LatestRevision, scratch("export/plain/x").parent_path().string(),
                                 plain, error)
              && plain.size() == 1U,
          "control: an export to a plain directory writes the document");
    // the export directory already names the document's file as a link to /dev/full; the export refuses a link at its
    // path before it writes anything, so no byte reaches the device
    const std::filesystem::path out = scratch("export/full/x").parent_path();
    std::error_code ec;
    std::filesystem::create_symlink("/dev/full", out / "doc.problem.json", ec);
    check(!ec, "the link to /dev/full is made");
    std::vector<std::string> written;
    error.clear();
    const bool exported = catalog.exportRevision("export.app", pf_Catalog::LatestRevision, out.string(), written, error);
    check(!exported, "an export whose file could not be written fails");
    check(written.empty(), "and counts no file written (" + std::to_string(written.size()) + ")");
}

void caseSingleRead()
{
    pf_Catalog catalog;
    std::string error;
    if (!catalog.open(scratch("once/catalog.sqlite").string(), error))
    {
        check(false, "open (" + error + ")");
        return;
    }
    const std::string path = write("once/doc.problem.json", text(document("once.app", {}, "# leaf\n")));
    // every open of the document's file, counted by the kernel while ingest runs; its closes are watched too, so that
    // two opens are never one coalesced event
    const int watch = ::inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (watch < 0 || ::inotify_add_watch(watch, path.c_str(), IN_OPEN | IN_CLOSE_NOWRITE | IN_CLOSE_WRITE) < 0)
    {
        check(false, "the document's opens are watched (inotify)");
        if (watch >= 0) ::close(watch);
        return;
    }
    pf_CatalogIngestResult ingested;
    const bool stored = catalog.ingest(path, ingested, error);
    int opens = 0;
    alignas(inotify_event) char events[4096];
    for (;;)
    {
        const ssize_t got = ::read(watch, events, sizeof(events));
        if (got <= 0) break;
        for (ssize_t at = 0; at < got;)
        {
            const inotify_event* event = reinterpret_cast<const inotify_event*>(events + at);
            if ((event->mask & IN_OPEN) != 0) ++opens;
            at += static_cast<ssize_t>(sizeof(inotify_event) + event->len);
        }
    }
    ::close(watch);
    check(stored && ingested.app == "once.app", "the document is ingested (" + (stored ? ingested.app : error) + ")");
    check(opens == 1, "ingest opens its document once (" + std::to_string(opens) + " open(s))");
}

} // namespace

// An application id the codec's rule refuses is not stored, from the document or from its file name.
void caseUnstableApplicationId()
{
    std::cout << "\n-- an application id the rule refuses --\n";
    pf_Catalog catalog;
    std::string error;
    if (!catalog.open(scratch("unstable/catalog.sqlite").string(), error))
    {
        check(false, "open (" + error + ")");
        return;
    }
    const std::string bodies[2] = {
        "{\"schemaVersion\":\"pf.problem_definition.v1\",\"catalog\":{\"applicationId\":\"x/../../victim\"},"
        "\"problem\":{\"id\":\"victim\",\"version\":\"1.0.0\"},\"topology\":{\"rootNodeId\":\"root\"}}\n",
        "{\"schemaVersion\":\"pf.problem_definition.v1\","
        "\"problem\":{\"id\":\"named\",\"version\":\"1.0.0\"},\"topology\":{\"rootNodeId\":\"root\"}}\n"};
    const std::string names[2] = {"unstable/doc/victim.problem.json", "unstable/doc/a@b c.problem.json"};
    for (int i = 0; i < 2; ++i)
    {
        const std::filesystem::path path = scratch(names[i]);
        std::ofstream(path) << bodies[i];
        pf_CatalogIngestResult ingested;
        error.clear();
        const bool stored = catalog.ingest(path.string(), ingested, error);
        std::cout << "      " << names[i] << ": " << (stored ? "stored as " + ingested.app : "refused: " + error) << "\n";
        check(!stored, std::string(i == 0 ? "an applicationId with '/' and '..'" : "a file name with '@' and a space")
                           + " is not stored as an application id");
    }
}

int main(int argc, char* argv[])
{
    const std::string which = (argc > 1) ? argv[1] : "all";
    std::error_code ec;
    g_scratch = std::filesystem::temp_directory_path(ec) / ("pf_catalog_rules_" + std::to_string(static_cast<long>(::getpid())));
    std::filesystem::remove_all(g_scratch, ec);
    std::filesystem::create_directories(g_scratch, ec);
    unsetenv("PF_CATALOG_DB");
    bool known = false;
    if (which == "all" || which == "repeated_tag") { caseRepeatedTag(); known = true; }
    if (which == "all" || which == "read_to_the_end") { caseReadToTheEnd(); known = true; }
    if (which == "all" || which == "export_close") { caseExportClose(); known = true; }
    if (which == "all" || which == "single_read") { caseSingleRead(); known = true; }
    if (which == "all" || which == "unstable_id") { caseUnstableApplicationId(); known = true; }
    std::filesystem::remove_all(g_scratch, ec);
    if (!known)
    {
        std::cout << "unknown case '" << which << "'\n";
        return 2;
    }
    std::cout << g_checks << " checks, " << g_failures << " failed\n";
    return g_failures == 0 ? 0 : 1;
}
