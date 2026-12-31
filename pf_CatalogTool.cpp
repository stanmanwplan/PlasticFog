//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_CatalogTool -- a thin scripting front end for pf_Catalog.
//
// THIN IS THE POINT.  Every subcommand is one pf_Catalog call plus printing.
// No decision this tool makes is one the library could not make, and none of
// the library's answers is narrowed here: `search` prints the whole ranked
// list, including when it holds one element, because choosing among candidates
// is the CALLER's job and this tool is not the caller -- the pf CLI
// is.  A tool that quietly printed the top hit would make the ranking
// unobservable exactly when it matters.
//
// --json emits one machine-readable document per invocation so a script can
// consume the same answers a person reads.

#include "pf_Catalog.h"
#include "pf_Json.h"

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

namespace
{

using Object = pf_JsonValue::Object;
using Array = pf_JsonValue::Array;

const char* USAGE =
    "pf_CatalogTool -- PlasticFog problem-document catalog\n"
    "\n"
    "Usage:\n"
    "  pf_CatalogTool [--db PATH] [--json] ingest <problem.json> [--author NAME] [--note TEXT]\n"
    "  pf_CatalogTool [--db PATH] [--json] show   <app>[@rev]\n"
    "  pf_CatalogTool [--db PATH] [--json] search <query ...>\n"
    "  pf_CatalogTool [--db PATH] [--json] export <app>[@rev] <outDir>\n"
    "  pf_CatalogTool [--db PATH] [--json] list\n"
    "  pf_CatalogTool schema\n"
    "\n"
    "The database is --db, else $PF_CATALOG_DB, else $HOME/.plasticfog/catalog.sqlite.\n"
    "A revision may be a number or the word 'latest'; omitting it means latest.\n"
    "Search accepts: app@rev, an exact app id, tag:NAME filters, and free text.\n"
    "Exit status: 0 success, 1 failure, 2 usage.\n";

struct Target
{
    std::string app;
    std::int64_t rev = pf_Catalog::LatestRevision;
};

/** Split "app@rev" / "app@latest" / "app".  A malformed revision is a usage error. */
bool parseTarget(const std::string& text, Target& target, std::string& error)
{
    const std::size_t at = text.find('@');
    if (at == std::string::npos)
    {
        if (text.empty())
        {
            error = "An application id is required.";
            return false;
        }
        target.app = text;
        target.rev = pf_Catalog::LatestRevision;
        return true;
    }

    target.app = text.substr(0, at);
    const std::string tail = text.substr(at + 1);
    if (target.app.empty())
    {
        error = "An application id is required before '@'.";
        return false;
    }
    if (tail == "latest")
    {
        target.rev = pf_Catalog::LatestRevision;
        return true;
    }
    if (tail.empty())
    {
        error = "A revision is required after '@'.";
        return false;
    }
    for (const char c : tail)
    {
        if (c < '0' || c > '9')
        {
            error = "A revision must be a non-negative integer or 'latest': " + tail;
            return false;
        }
    }
    target.rev = std::strtoll(tail.c_str(), nullptr, 10);
    return true;
}

pf_JsonValue tagsToJson(const std::vector<std::string>& tags)
{
    Array array;
    for (const std::string& tag : tags) array.push_back(pf_JsonValue(tag));
    return pf_JsonValue(std::move(array));
}

/** A parent revision that does not exist is emitted as null, never as zero. */
pf_JsonValue parentToJson(bool hasParent, std::int64_t parentRev)
{
    return hasParent ? pf_JsonValue(parentRev) : pf_JsonValue();
}

int fail(bool json, const std::string& message)
{
    if (json)
    {
        Object object;
        object.emplace("ok", pf_JsonValue(false));
        object.emplace("error", pf_JsonValue(message));
        std::cout << pf_JsonValue(std::move(object)).dump(2) << "\n";
    }
    else
    {
        std::cerr << "pf_CatalogTool: " << message << "\n";
    }
    return 1;
}

} // namespace

int main(int argc, char** argv)
{
    std::string databasePath;
    bool json = false;
    std::vector<std::string> positional;
    std::string author;
    std::string note;

    for (int i = 1; i < argc; ++i)
    {
        const std::string argument = argv[i];
        if (argument == "--json") { json = true; continue; }
        if (argument == "--help" || argument == "-h") { std::cout << USAGE; return 0; }
        if (argument == "--db")
        {
            if (i + 1 >= argc) { std::cerr << USAGE; return 2; }
            databasePath = argv[++i];
            continue;
        }
        if (argument == "--author")
        {
            if (i + 1 >= argc) { std::cerr << USAGE; return 2; }
            author = argv[++i];
            continue;
        }
        if (argument == "--note")
        {
            if (i + 1 >= argc) { std::cerr << USAGE; return 2; }
            note = argv[++i];
            continue;
        }
        if (argument.size() > 2 && argument.compare(0, 2, "--") == 0)
        {
            std::cerr << "pf_CatalogTool: unknown option '" << argument << "'\n" << USAGE;
            return 2;
        }
        positional.push_back(argument);
    }

    if (positional.empty()) { std::cerr << USAGE; return 2; }

    const std::string command = positional[0];

    // 'schema' answers without opening anything: it is what the DDL IS, not
    // what one database happens to hold.
    if (command == "schema")
    {
        std::cout << pf_Catalog::schemaDdl() << "\n";
        return 0;
    }

    pf_Catalog catalog;
    std::string error;
    const bool opened = databasePath.empty() ? catalog.open(error)
                                             : catalog.open(databasePath, error);
    if (!opened) return fail(json, error);

    if (command == "ingest")
    {
        if (positional.size() != 2) { std::cerr << USAGE; return 2; }

        pf_CatalogIngestOptions options;
        options.author = author;
        options.note = note;

        pf_CatalogIngestResult result;
        if (!catalog.ingest(positional[1], options, result, error)) return fail(json, error);

        if (json)
        {
            Array stored;
            for (const std::string& relpath : result.storedSources)
            {
                stored.push_back(pf_JsonValue(relpath));
            }
            Array unresolved;
            for (const std::string& relpath : result.unresolvedSources)
            {
                unresolved.push_back(pf_JsonValue(relpath));
            }

            Object object;
            object.emplace("ok", pf_JsonValue(true));
            object.emplace("app", pf_JsonValue(result.app));
            object.emplace("rev", pf_JsonValue(result.rev));
            object.emplace("parentRev", parentToJson(result.hasParent, result.parentRev));
            object.emplace("contentHash", pf_JsonValue(result.contentHash));
            object.emplace("sourceHash", pf_JsonValue(result.sourceHash));
            object.emplace("schemaVersion", pf_JsonValue(result.schemaVersion));
            object.emplace("validationStatus", pf_JsonValue(result.validationStatus));
            object.emplace("applicationIdFrom", pf_JsonValue(result.appIdOrigin));
            object.emplace("storedSources", pf_JsonValue(std::move(stored)));
            object.emplace("unresolvedSources", pf_JsonValue(std::move(unresolved)));
            std::cout << pf_JsonValue(std::move(object)).dump(2) << "\n";
        }
        else
        {
            std::cout << "ingested " << result.app << "@" << result.rev;
            if (result.hasParent) std::cout << " (parent " << result.parentRev << ")";
            else std::cout << " (first revision)";
            std::cout << "\n  contentHash       " << result.contentHash
                      << "\n  sourceHash        " << result.sourceHash
                      << "\n  validationStatus  " << result.validationStatus
                      << "\n  applicationId     from " << result.appIdOrigin
                      << "\n  storedSources     " << result.storedSources.size() << "\n";
            // Named, not counted: a revision missing a model is one nobody can
            // re-solve, and the caller has to be able to see which file it is.
            for (const std::string& relpath : result.unresolvedSources)
            {
                std::cout << "  UNRESOLVED        " << relpath
                          << "  (referenced but not readable; not stored)\n";
            }
        }
        return 0;
    }

    if (command == "show")
    {
        if (positional.size() != 2) { std::cerr << USAGE; return 2; }
        Target target;
        if (!parseTarget(positional[1], target, error)) { std::cerr << error << "\n"; return 2; }

        pf_CatalogRevisionRecord record;
        if (!catalog.get(target.app, target.rev, record, error)) return fail(json, error);

        if (json)
        {
            Object object;
            object.emplace("ok", pf_JsonValue(true));
            object.emplace("app", pf_JsonValue(record.app));
            object.emplace("rev", pf_JsonValue(record.rev));
            object.emplace("parentRev", parentToJson(record.hasParent, record.parentRev));
            object.emplace("contentHash", pf_JsonValue(record.contentHash));
            object.emplace("sourceHash", pf_JsonValue(record.sourceHash));
            object.emplace("schemaVersion", pf_JsonValue(record.schemaVersion));
            object.emplace("author", pf_JsonValue(record.author));
            object.emplace("createdUtc", pf_JsonValue(record.createdUtc));
            object.emplace("validationStatus", pf_JsonValue(record.validationStatus));
            object.emplace("note", pf_JsonValue(record.note));
            object.emplace("canonicalDocument", pf_JsonValue(record.canonicalDoc));
            std::cout << pf_JsonValue(std::move(object)).dump(2) << "\n";
        }
        else
        {
            // The canonical bytes go to stdout ALONE so the plain form is
            // pipeable; the metadata goes to stderr.
            std::cerr << record.app << "@" << record.rev
                      << "  contentHash=" << record.contentHash
                      << "  status=" << record.validationStatus << "\n";
            std::cout << record.canonicalDoc << "\n";
        }
        return 0;
    }

    if (command == "list")
    {
        std::vector<pf_CatalogApplicationRecord> records;
        if (!catalog.list(records, error)) return fail(json, error);

        if (json)
        {
            Array array;
            for (const pf_CatalogApplicationRecord& record : records)
            {
                Object object;
                object.emplace("app", pf_JsonValue(record.app));
                object.emplace("title", pf_JsonValue(record.title));
                object.emplace("createdUtc", pf_JsonValue(record.createdUtc));
                object.emplace("latestRev", pf_JsonValue(record.latestRev));
                object.emplace("revisionCount", pf_JsonValue(record.revisionCount));
                object.emplace("tags", tagsToJson(record.tags));
                array.push_back(pf_JsonValue(std::move(object)));
            }
            Object object;
            object.emplace("ok", pf_JsonValue(true));
            object.emplace("applications", pf_JsonValue(std::move(array)));
            std::cout << pf_JsonValue(std::move(object)).dump(2) << "\n";
        }
        else
        {
            for (const pf_CatalogApplicationRecord& record : records)
            {
                std::cout << record.app << "@" << record.latestRev << "  (" << record.revisionCount
                          << " revision(s))  " << record.title;
                if (!record.tags.empty())
                {
                    std::cout << "  [";
                    for (std::size_t i = 0; i < record.tags.size(); ++i)
                    {
                        std::cout << (i == 0 ? "" : " ") << record.tags[i];
                    }
                    std::cout << "]";
                }
                std::cout << "\n";
            }
        }
        return 0;
    }

    if (command == "search")
    {
        if (positional.size() < 2) { std::cerr << USAGE; return 2; }
        std::string query;
        for (std::size_t i = 1; i < positional.size(); ++i)
        {
            if (!query.empty()) query += " ";
            query += positional[i];
        }

        std::vector<pf_CatalogCandidate> candidates;
        if (!catalog.search(query, candidates, error)) return fail(json, error);

        if (json)
        {
            Array array;
            for (const pf_CatalogCandidate& candidate : candidates)
            {
                Object object;
                object.emplace("app", pf_JsonValue(candidate.app));
                object.emplace("rev", pf_JsonValue(candidate.rev));
                object.emplace("title", pf_JsonValue(candidate.title));
                object.emplace("tags", tagsToJson(candidate.tags));
                object.emplace("snippet", pf_JsonValue(candidate.snippet));
                object.emplace("score", pf_JsonValue(candidate.score));
                object.emplace("matchKind", pf_JsonValue(candidate.matchKind));
                array.push_back(pf_JsonValue(std::move(object)));
            }
            Object object;
            object.emplace("ok", pf_JsonValue(true));
            object.emplace("query", pf_JsonValue(query));
            object.emplace(
                "textSearchMode",
                pf_JsonValue(pf_Catalog::textSearchModeName(catalog.textSearchMode())));
            object.emplace(
                "candidateCount", pf_JsonValue(static_cast<std::int64_t>(candidates.size())));
            object.emplace("candidates", pf_JsonValue(std::move(array)));
            std::cout << pf_JsonValue(std::move(object)).dump(2) << "\n";
        }
        else
        {
            std::cout << candidates.size() << " candidate(s), ranked ("
                      << pf_Catalog::textSearchModeName(catalog.textSearchMode()) << ")\n";
            for (const pf_CatalogCandidate& candidate : candidates)
            {
                std::cout << "  " << candidate.app << "@" << candidate.rev << "  score="
                          << candidate.score << "  " << candidate.matchKind << "  "
                          << candidate.title << "\n";
                if (!candidate.snippet.empty()) std::cout << "      " << candidate.snippet << "\n";
            }
        }
        return 0;
    }

    if (command == "export")
    {
        if (positional.size() != 3) { std::cerr << USAGE; return 2; }
        Target target;
        if (!parseTarget(positional[1], target, error)) { std::cerr << error << "\n"; return 2; }

        std::vector<std::string> written;
        if (!catalog.exportRevision(target.app, target.rev, positional[2], written, error))
        {
            return fail(json, error);
        }

        if (json)
        {
            Array array;
            for (const std::string& path : written) array.push_back(pf_JsonValue(path));
            Object object;
            object.emplace("ok", pf_JsonValue(true));
            object.emplace("app", pf_JsonValue(target.app));
            object.emplace("outDir", pf_JsonValue(positional[2]));
            object.emplace("written", pf_JsonValue(std::move(array)));
            std::cout << pf_JsonValue(std::move(object)).dump(2) << "\n";
        }
        else
        {
            std::cout << "exported " << written.size() << " file(s) to " << positional[2] << "\n";
            for (const std::string& path : written) std::cout << "  " << path << "\n";
        }
        return 0;
    }

    std::cerr << "pf_CatalogTool: unknown command '" << command << "'\n" << USAGE;
    return 2;
}
