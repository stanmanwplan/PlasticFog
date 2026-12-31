//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_Catalog.h"
#include "pf_AtomicOutputFile.h"

#include "pf_Hash.h"
#include "pf_Json.h"
#include "pf_ProblemInput.h"
#include "pf_BoundedInputFile.h"

#include <sqlite3.h>

#include <sys/stat.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cerrno>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

namespace
{

// ---------------------------------------------------------------------------
// SQLite plumbing.  Deliberately the same shape pf_RegistryQueryHandler uses:
// a finalizing statement holder, an execDdl, and errors returned as strings.
// ---------------------------------------------------------------------------

class Statement
{
public:
    Statement() = default;

    ~Statement()
    {
        if (m_Statement)
        {
            sqlite3_finalize(m_Statement);
            m_Statement = nullptr;
        }
    }

    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;

    sqlite3_stmt** address() noexcept { return &m_Statement; }
    sqlite3_stmt* get() const noexcept { return m_Statement; }

private:
    sqlite3_stmt* m_Statement = nullptr;
};

std::string sqliteMessage(sqlite3* database)
{
    return database ? sqlite3_errmsg(database) : "SQLite did not provide an error message.";
}

bool execSql(sqlite3* database, const char* sql, std::string& error)
{
    char* sqliteError = nullptr;
    const int rc = sqlite3_exec(database, sql, nullptr, nullptr, &sqliteError);
    if (rc != SQLITE_OK)
    {
        error = sqliteError ? sqliteError : sqliteMessage(database);
        if (sqliteError) sqlite3_free(sqliteError);
        return false;
    }
    if (sqliteError) sqlite3_free(sqliteError);
    return true;
}

bool prepare(sqlite3* database, const std::string& sql, Statement& statement, std::string& error)
{
    if (sqlite3_prepare_v2(database, sql.c_str(), -1, statement.address(), nullptr) != SQLITE_OK)
    {
        error = sqliteMessage(database) + " SQL: " + sql;
        return false;
    }
    return true;
}

std::string columnText(sqlite3_stmt* statement, int index)
{
    const unsigned char* text = sqlite3_column_text(statement, index);
    if (!text) return std::string();
    const int bytes = sqlite3_column_bytes(statement, index);
    return std::string(reinterpret_cast<const char*>(text), static_cast<std::size_t>(bytes));
}

// a catalog whose schema names a version this build does not know is refused by name before anything is changed;
// a catalog without the metadata (a new one) is this build's
bool catalogSchemaVersionSupported(sqlite3* database, std::string& error)
{
    Statement metaTable;
    if (!prepare(database,
                 "SELECT 1 FROM sqlite_master WHERE type='table' AND name='pf_catalog_meta';",
                 metaTable, error)) return false;
    const int metaRc = sqlite3_step(metaTable.get());
    if (metaRc == SQLITE_DONE) return true;
    if (metaRc != SQLITE_ROW)
    {
        error = "The catalog schema metadata could not be read: " + sqliteMessage(database);
        return false;
    }

    Statement version;
    if (!prepare(database,
                 "SELECT value FROM pf_catalog_meta WHERE key='schema_version';",
                 version, error)) return false;
    const int versionRc = sqlite3_step(version.get());
    if (versionRc == SQLITE_DONE) return true;
    if (versionRc != SQLITE_ROW)
    {
        error = "The catalog schema version could not be read: " + sqliteMessage(database);
        return false;
    }
    const std::string storedVersion = columnText(version.get(), 0);
    if (storedVersion != "pf.catalog.v1")
    {
        error = "Unsupported catalog schema version: " + storedVersion +
                   " (supported: pf.catalog.v1).";
        return false;
    }
    return true;
}

std::string columnBlob(sqlite3_stmt* statement, int index)
{
    const void* data = sqlite3_column_blob(statement, index);
    const int bytes = sqlite3_column_bytes(statement, index);
    if (!data || bytes <= 0) return std::string();
    return std::string(static_cast<const char*>(data), static_cast<std::size_t>(bytes));
}

void bindText(sqlite3_stmt* statement, int index, const std::string& value)
{
    sqlite3_bind_text(statement, index, value.c_str(), static_cast<int>(value.size()), SQLITE_TRANSIENT);
}

void bindBlob(sqlite3_stmt* statement, int index, const std::string& value)
{
    // A zero-length blob must still bind as a blob, not as NULL: an empty
    // resource file is a fact about the revision, and NOT NULL would reject it.
    sqlite3_bind_blob(statement, index, value.data(), static_cast<int>(value.size()), SQLITE_TRANSIENT);
}

class pf_CatalogReadSnapshot
{
public:
    explicit pf_CatalogReadSnapshot(sqlite3* pf_Database)
        : pf_Database(pf_Database)
    {
    }

    ~pf_CatalogReadSnapshot()
    {
        if (!pf_Active) return;
        std::string pf_Ignored;
        execSql(pf_Database, "ROLLBACK TO pf_catalog_read_snapshot;", pf_Ignored);
        execSql(pf_Database, "RELEASE pf_catalog_read_snapshot;", pf_Ignored);
    }

    bool pf_Begin(std::string& pf_Error)
    {
        pf_Active = execSql(pf_Database, "SAVEPOINT pf_catalog_read_snapshot;", pf_Error);
        return pf_Active;
    }

    bool pf_Commit(std::string& pf_Error)
    {
        if (!execSql(pf_Database, "RELEASE pf_catalog_read_snapshot;", pf_Error)) return false;
        pf_Active = false;
        return true;
    }

    pf_CatalogReadSnapshot(const pf_CatalogReadSnapshot&) = delete;
    pf_CatalogReadSnapshot& operator=(const pf_CatalogReadSnapshot&) = delete;

private:
    sqlite3* pf_Database;
    bool pf_Active = false;
};

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------

std::string utcNow()
{
    const std::time_t now = std::time(nullptr);
    std::tm parts{};
#if defined(_WIN32)
    gmtime_s(&parts, &now);
#else
    gmtime_r(&now, &parts);
#endif
    char buffer[32];
    const std::size_t length =
        std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", &parts);
    return std::string(buffer, length);
}

std::string toLowerAscii(const std::string& value)
{
    std::string out = value;
    for (char& c : out)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

// the whole file, read only as a regular file of at most maxBytes (opened without waiting; its size checked before
// anything is allocated)
bool readWholeFile(const std::string& path, std::size_t maxBytes, std::string& out)
{
    return pf_ReadBoundedInputFile(path, maxBytes, out) == pf_InputFileOutcome::Read;
}

std::string baseName(const std::string& path)
{
    const std::size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

/**
 * The application id derived from a file name.  ".problem.json" is stripped
 * whole rather than one extension at a time, so Pf_004b.problem.json yields
 * "Pf_004b" and not "Pf_004b.problem".
 */
std::string fileNameStem(const std::string& path)
{
    std::string name = baseName(path);
    const std::string compound = ".problem.json";
    if (name.size() > compound.size() &&
        name.compare(name.size() - compound.size(), compound.size(), compound) == 0)
    {
        return name.substr(0, name.size() - compound.size());
    }
    const std::size_t dot = name.find_last_of('.');
    if (dot != std::string::npos && dot > 0) return name.substr(0, dot);
    return name;
}

/**
 * A relative path safe to write beneath an output directory.  The codec already
 * refuses an unsafe source path at parse time; this is checked AGAIN on export
 * because a database is a file that some other process can have written, and a
 * store that trusts its own rows to be safe is a store that writes wherever the
 * row says.
 */
bool safeRelativePath(const std::string& path)
{
    if (path.empty() || path.find('\0') != std::string::npos) return false;
    if (path.front() == '/' || path.front() == '\\') return false;
    if (path.size() > 1 && path[1] == ':') return false;

    std::size_t start = 0;
    while (start <= path.size())
    {
        const std::size_t end = path.find_first_of("/\\", start);
        const std::string component =
            path.substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (component.empty() || component == "." || component == "..") return false;
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return true;
}

std::string collapseWhitespace(const std::string& value)
{
    std::string out;
    out.reserve(value.size());
    bool pendingSpace = false;
    for (const char c : value)
    {
        if (std::isspace(static_cast<unsigned char>(c)))
        {
            pendingSpace = !out.empty();
            continue;
        }
        if (pendingSpace)
        {
            out.push_back(' ');
            pendingSpace = false;
        }
        out.push_back(c);
    }
    return out;
}

constexpr std::size_t SNIPPET_WIDTH = 140U;

/**
 * A snippet is built HERE, from the stored text, for both retrieval paths --
 * rather than by FTS5's snippet() on one path and by hand on the other.  Two
 * implementations of one output would differ in exactly the case a reader is
 * least able to check.
 */
std::string makeSnippet(const std::string& body, const std::vector<std::string>& terms)
{
    const std::string flat = collapseWhitespace(body);
    if (flat.empty()) return std::string();

    std::size_t at = std::string::npos;
    if (!terms.empty())
    {
        const std::string lowered = toLowerAscii(flat);
        for (const std::string& term : terms)
        {
            const std::size_t found = lowered.find(toLowerAscii(term));
            if (found != std::string::npos && (at == std::string::npos || found < at)) at = found;
        }
    }

    std::size_t begin = 0;
    if (at != std::string::npos && at > SNIPPET_WIDTH / 4U) begin = at - SNIPPET_WIDTH / 4U;

    std::string out = flat.substr(begin, SNIPPET_WIDTH);
    if (begin > 0) out = "..." + out;
    if (begin + SNIPPET_WIDTH < flat.size()) out += "...";
    return out;
}

std::string joinTags(const std::vector<std::string>& tags)
{
    std::string out;
    for (const std::string& tag : tags)
    {
        if (!out.empty()) out += " ";
        out += tag;
    }
    return out;
}

std::vector<std::string> splitTags(const std::string& value)
{
    std::vector<std::string> out;
    std::istringstream stream(value);
    std::string token;
    while (stream >> token) out.push_back(token);
    return out;
}

/** Quote one term for an FTS5 MATCH expression, so no user text can be operator syntax. */
std::string quoteFts5Term(const std::string& term)
{
    std::string out = "\"";
    for (const char c : term)
    {
        if (c == '"') out += "\"\"";
        else out.push_back(c);
    }
    out += "\"";
    return out;
}

// ---------------------------------------------------------------------------
// Query parsing
// ---------------------------------------------------------------------------

struct ParsedQuery
{
    bool hasExactRevision = false;
    std::string exactApp;
    std::int64_t exactRev = 0;

    std::vector<std::string> tags;
    std::vector<std::string> terms;
};

bool parseInteger(const std::string& text, std::int64_t& out)
{
    if (text.empty()) return false;
    for (const char c : text)
    {
        if (!std::isdigit(static_cast<unsigned char>(c))) return false;
    }
    out = std::strtoll(text.c_str(), nullptr, 10);
    return true;
}

ParsedQuery parseQuery(const std::string& query)
{
    ParsedQuery parsed;
    std::istringstream stream(query);
    std::string token;
    while (stream >> token)
    {
        if (token.size() > 4 && token.compare(0, 4, "tag:") == 0)
        {
            // A tag named twice is one tag: the filter counts the distinct tags an application carries.
            const std::string tag = token.substr(4);
            if (std::find(parsed.tags.begin(), parsed.tags.end(), tag) == parsed.tags.end()) parsed.tags.push_back(tag);
            continue;
        }

        const std::size_t at = token.find('@');
        if (at != std::string::npos && at > 0 && at + 1 < token.size())
        {
            std::int64_t rev = 0;
            const std::string tail = token.substr(at + 1);
            if (parseInteger(tail, rev))
            {
                parsed.hasExactRevision = true;
                parsed.exactApp = token.substr(0, at);
                parsed.exactRev = rev;
                continue;
            }
            if (tail == "latest")
            {
                parsed.hasExactRevision = true;
                parsed.exactApp = token.substr(0, at);
                parsed.exactRev = pf_Catalog::LatestRevision;
                continue;
            }
        }

        parsed.terms.push_back(token);
    }
    return parsed;
}

// Scores are constant per match kind so that the ranking a caller sees is a
// property of the query form and not of how many rows happened to be present.
constexpr double SCORE_EXACT_REVISION = 1000.0;
constexpr double SCORE_EXACT_APP = 900.0;
constexpr double SCORE_TAG = 500.0;

/** Deterministic ordering: score descending, then app id, then revision. */
bool candidateLess(const pf_CatalogCandidate& lhs, const pf_CatalogCandidate& rhs)
{
    if (lhs.score != rhs.score) return lhs.score > rhs.score;
    if (lhs.app != rhs.app) return lhs.app < rhs.app;
    return lhs.rev < rhs.rev;
}

class pf_CatalogSchemaTransaction
{
public:
    explicit pf_CatalogSchemaTransaction(sqlite3* pf_Database)
        : pf_Database(pf_Database)
    {
    }

    ~pf_CatalogSchemaTransaction()
    {
        if (!pf_Committed)
        {
            sqlite3_exec(pf_Database, "ROLLBACK;", nullptr, nullptr, nullptr);
        }
    }

    pf_CatalogSchemaTransaction(const pf_CatalogSchemaTransaction&) = delete;
    pf_CatalogSchemaTransaction& operator=(const pf_CatalogSchemaTransaction&) = delete;

    bool pf_Commit(std::string& pf_Error)
    {
        if (!execSql(pf_Database, "COMMIT;", pf_Error)) return false;
        pf_Committed = true;
        return true;
    }

private:
    sqlite3* pf_Database = nullptr;
    bool pf_Committed = false;
};

bool pf_CatalogHasColumn(sqlite3* pf_Database, const char* pf_Table,
                         const char* pf_Column, bool& pf_HasColumn,
                         std::string& pf_Error)
{
    pf_HasColumn = false;
    Statement pf_Columns;
    if (!prepare(pf_Database, std::string("PRAGMA table_info(") + pf_Table + ");",
                 pf_Columns, pf_Error)) return false;
    int pf_Rc = SQLITE_OK;
    while ((pf_Rc = sqlite3_step(pf_Columns.get())) == SQLITE_ROW)
    {
        if (columnText(pf_Columns.get(), 1) == pf_Column) pf_HasColumn = true;
    }
    if (pf_Rc != SQLITE_DONE)
    {
        pf_Error = "The catalog columns could not be read: " + sqliteMessage(pf_Database);
        return false;
    }
    return true;
}

} // namespace

// ---------------------------------------------------------------------------
// Schema
// ---------------------------------------------------------------------------

std::string pf_Catalog::schemaDdl()
{
    return
        "CREATE TABLE IF NOT EXISTS pf_catalog_meta ("
        "  key         TEXT PRIMARY KEY,"
        "  value       TEXT NOT NULL"
        ");"

        "CREATE TABLE IF NOT EXISTS pf_application ("
        "  app_id      TEXT PRIMARY KEY,"
        "  title       TEXT NOT NULL DEFAULT '',"
        "  created_utc TEXT NOT NULL DEFAULT ''"
        ");"

        // A revision is append-only forever.  parent_rev is NULL for the first
        // revision of an application and is the previous revision otherwise, so
        // the chain is walkable in both directions without a separate edge
        // table.  canonical_doc holds EXACTLY the bytes content_hash is taken
        // over, so the hash can be recomputed from the row.
        "CREATE TABLE IF NOT EXISTS pf_revision ("
        "  app_id            TEXT NOT NULL REFERENCES pf_application(app_id),"
        "  rev               INTEGER NOT NULL,"
        "  parent_rev        INTEGER,"
        "  content_hash      TEXT NOT NULL,"
        "  source_hash       TEXT NOT NULL,"
        "  schema_version    TEXT NOT NULL DEFAULT '',"
        "  author            TEXT NOT NULL DEFAULT '',"
        "  created_utc       TEXT NOT NULL DEFAULT '',"
        "  validation_status TEXT NOT NULL DEFAULT '',"
        "  canonical_doc     BLOB NOT NULL,"
        "  note              TEXT NOT NULL DEFAULT '',"
        "  UNIQUE(app_id, rev)"
        ");"
        "CREATE INDEX IF NOT EXISTS ix_pf_revision_hash ON pf_revision (content_hash);"

        // Every file the revision is made of: the submitted document itself
        // (role 'document', stored as the bytes that were submitted) and each
        // file it references (role 'resource').
        "CREATE TABLE IF NOT EXISTS pf_source ("
        "  app_id  TEXT NOT NULL,"
        "  rev     INTEGER NOT NULL,"
        "  relpath TEXT NOT NULL,"
        "  bytes   BLOB NOT NULL,"
        "  sha256  TEXT NOT NULL,"
        "  role    TEXT NOT NULL DEFAULT 'resource',"
        "  UNIQUE(app_id, rev, relpath)"
        ");"

        "CREATE TABLE IF NOT EXISTS pf_tag ("
        "  app_id TEXT NOT NULL REFERENCES pf_application(app_id),"
        "  tag    TEXT NOT NULL,"
        "  UNIQUE(app_id, tag)"
        ");"
        "CREATE INDEX IF NOT EXISTS ix_pf_tag_tag ON pf_tag (tag);"

        // The retrieval text of one revision, snapshotted AT INGEST: the title
        // and tags as they stood then, plus the canonical document rendered
        // readably.  Derived, and deliberately NOT covered by the immutability
        // triggers below -- a later build must be able to rebuild an index, and
        // an index that cannot be rebuilt is a migration waiting to fail.  The
        // authority is always pf_revision.canonical_doc.
        "CREATE TABLE IF NOT EXISTS pf_revision_text ("
        "  app_id TEXT NOT NULL,"
        "  rev    INTEGER NOT NULL,"
        "  title  TEXT NOT NULL DEFAULT '',"
        "  tags   TEXT NOT NULL DEFAULT '',"
        "  body   TEXT NOT NULL DEFAULT '',"
        "  UNIQUE(app_id, rev)"
        ");"

        // THE RUN TABLES.  The reserved shape's columns all survive with their
        // original names and types; the columns below them are ADDITIONS.  A
        // database with only the reserved columns is migrated in place by the
        // ALTER TABLE statements in ensureRunSchema(), never rebuilt.
        //
        // THE PROVENANCE PAIR (content_hash, resolved_doc_sha256) is the reason
        // pf_run has more columns than the reserved shape: a deployed submission
        // submits the RESOLVED copy from the run directory rather than the
        // stored bytes, so a row carrying only one of the two identities
        // describes a run nobody can reproduce.  The catalog stores intent; the
        // run directory holds the resolution.
        "CREATE TABLE IF NOT EXISTS pf_run ("
        "  run_id         TEXT PRIMARY KEY,"
        "  app_id         TEXT NOT NULL,"
        "  rev            INTEGER NOT NULL,"
        "  correlation_id TEXT NOT NULL DEFAULT '',"
        "  started_utc    TEXT NOT NULL DEFAULT '',"
        "  finished_utc   TEXT NOT NULL DEFAULT '',"
        "  status         TEXT NOT NULL DEFAULT '',"
        "  campaign_id    TEXT NOT NULL DEFAULT '',"
        "  run_index      INTEGER NOT NULL DEFAULT 0,"
        "  content_hash   TEXT NOT NULL DEFAULT '',"
        "  resolved_doc_sha256 TEXT NOT NULL DEFAULT '',"
        "  has_objective  INTEGER NOT NULL DEFAULT 0,"
        "  objective      REAL NOT NULL DEFAULT 0.0,"
        "  exit_code      INTEGER NOT NULL DEFAULT 0,"
        "  warm_start     TEXT NOT NULL DEFAULT '',"
        "  document_path  TEXT NOT NULL DEFAULT ''"
        ");"
        // The indexes over this table's later columns (campaign_id) are made by
        // the migration in ensureSchema(), after it adds the columns to a
        // catalog an earlier build made: made here, they would fail on it
        // before the migration could run.

        // node_id and kind are the reserved names: node_id carries the
        // node path and kind carries the label ('root_final' |
        // 'intermediate_local').  Renaming them would be a migration,
        // and the names say what the columns hold.
        //
        // THE DEDUPE KEY IS (run_id, correlation_id, node_path, seq), not
        // (run_id, seq): seq alone is an ordinal inside one ingestion, and the
        // thing that must be unique is the ENVELOPE.  The reserved
        // UNIQUE(run_id, seq) stays because it is true and dropping it would be a rewrite.
        "CREATE TABLE IF NOT EXISTS pf_result_event ("
        "  run_id       TEXT NOT NULL,"
        "  seq          INTEGER NOT NULL,"
        "  observed_utc TEXT NOT NULL DEFAULT '',"
        "  node_id      TEXT NOT NULL DEFAULT '',"
        "  kind         TEXT NOT NULL DEFAULT '',"
        "  payload      TEXT NOT NULL DEFAULT '',"
        "  app_id         TEXT NOT NULL DEFAULT '',"
        "  rev            INTEGER NOT NULL DEFAULT 0,"
        "  correlation_id TEXT NOT NULL DEFAULT '',"
        "  scope          TEXT NOT NULL DEFAULT '',"
        "  is_final       INTEGER NOT NULL DEFAULT 0,"
        "  is_root        INTEGER NOT NULL DEFAULT 0,"
        "  UNIQUE(run_id, seq)"
        ");"
        // Its indexes over the later columns (correlation_id; app_id, rev) are
        // the migration's too.

        "CREATE TRIGGER IF NOT EXISTS pf_run_validate_insert"
        "  BEFORE INSERT ON pf_run"
        "  BEGIN"
        "    SELECT RAISE(ABORT, 'The run does not identify a stored catalog revision.')"
        "      WHERE NEW.rev <= 0 OR NOT EXISTS ("
        "        SELECT 1 FROM pf_revision WHERE app_id = NEW.app_id"
        "          AND rev = NEW.rev AND content_hash = NEW.content_hash);"
        "    SELECT RAISE(ABORT, 'An existing run id cannot change its recorded identity.')"
        "      WHERE EXISTS (SELECT 1 FROM pf_run AS pf_previous"
        "        WHERE pf_previous.run_id = NEW.run_id AND ("
        "          pf_previous.app_id <> NEW.app_id OR pf_previous.rev <> NEW.rev"
        "          OR pf_previous.campaign_id <> NEW.campaign_id"
        "          OR pf_previous.run_index <> NEW.run_index"
        "          OR (pf_previous.content_hash <> '' AND pf_previous.content_hash <> NEW.content_hash)"
        "          OR (pf_previous.correlation_id <> '' AND NEW.correlation_id <> ''"
        "              AND pf_previous.correlation_id <> NEW.correlation_id)"
        "          OR (pf_previous.resolved_doc_sha256 <> '' AND NEW.resolved_doc_sha256 <> ''"
        "              AND pf_previous.resolved_doc_sha256 <> NEW.resolved_doc_sha256)"
        "          OR (pf_previous.started_utc <> '' AND NEW.started_utc <> ''"
        "              AND pf_previous.started_utc <> NEW.started_utc)"
        "          OR (pf_previous.warm_start <> '' AND NEW.warm_start <> ''"
        "              AND pf_previous.warm_start <> NEW.warm_start)));"
        "    SELECT RAISE(ABORT, 'The run identity disagrees with its stored result events.')"
        "      WHERE EXISTS (SELECT 1 FROM pf_result_event AS pf_events"
        "        WHERE pf_events.run_id = NEW.run_id AND (pf_events.app_id <> NEW.app_id"
        "          OR pf_events.rev <> NEW.rev));"
        "  END;"
        "CREATE TRIGGER IF NOT EXISTS pf_result_event_validate_owner"
        "  BEFORE INSERT ON pf_result_event"
        "  BEGIN"
        "    SELECT RAISE(ABORT, 'The result event does not identify its recorded run.')"
        "      WHERE NOT EXISTS (SELECT 1 FROM pf_run WHERE run_id = NEW.run_id"
        "        AND app_id = NEW.app_id AND rev = NEW.rev);"
        "  END;"

        // IMMUTABILITY, IN SQL.  These triggers are the reason a revision
        // is append-only rather than merely intended to be: they fire for this
        // library, for any future library, and for a person at the sqlite3
        // prompt.  Every column is listed in the UPDATE guards -- not only the
        // content columns -- because a revision's author, timestamp, and note
        // are equally a record of what happened.
        "CREATE TRIGGER IF NOT EXISTS pf_revision_no_replace"
        "  BEFORE INSERT ON pf_revision"
        "  WHEN EXISTS (SELECT 1 FROM pf_revision"
        "               WHERE app_id = NEW.app_id AND rev = NEW.rev)"
        "  BEGIN"
        "    SELECT RAISE(ABORT, 'pf_revision is append-only: a revision can never be replaced');"
        "  END;"
        "CREATE TRIGGER IF NOT EXISTS pf_source_no_replace"
        "  BEFORE INSERT ON pf_source"
        "  WHEN EXISTS (SELECT 1 FROM pf_source"
        "               WHERE app_id = NEW.app_id AND rev = NEW.rev AND relpath = NEW.relpath)"
        "  BEGIN"
        "    SELECT RAISE(ABORT, 'pf_source is append-only: a stored source can never be replaced');"
        "  END;"
        "CREATE TRIGGER IF NOT EXISTS pf_revision_no_update"
        "  BEFORE UPDATE OF app_id, rev, parent_rev, content_hash, source_hash,"
        "                   schema_version, author, created_utc, validation_status,"
        "                   canonical_doc, note"
        "  ON pf_revision"
        "  BEGIN"
        "    SELECT RAISE(ABORT, 'pf_revision is append-only: a revision can never be updated');"
        "  END;"
        "CREATE TRIGGER IF NOT EXISTS pf_revision_no_delete"
        "  BEFORE DELETE ON pf_revision"
        "  BEGIN"
        "    SELECT RAISE(ABORT, 'pf_revision is append-only: a revision can never be deleted');"
        "  END;"
        "CREATE TRIGGER IF NOT EXISTS pf_source_no_update"
        "  BEFORE UPDATE OF app_id, rev, relpath, bytes, sha256, role ON pf_source"
        "  BEGIN"
        "    SELECT RAISE(ABORT, 'pf_source is append-only: a stored source can never be updated');"
        "  END;"
        "CREATE TRIGGER IF NOT EXISTS pf_source_no_delete"
        "  BEFORE DELETE ON pf_source"
        "  BEGIN"
        "    SELECT RAISE(ABORT, 'pf_source is append-only: a stored source can never be deleted');"
        "  END;";
}

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------

pf_Catalog::pf_Catalog() = default;

pf_Catalog::~pf_Catalog()
{
    close();
}

std::string pf_Catalog::defaultDatabasePath()
{
    const char* explicitPath = std::getenv("PF_CATALOG_DB");
    if (explicitPath && *explicitPath) return std::string(explicitPath);

    const char* home = std::getenv("HOME");
    if (!home || !*home) return std::string();

    return std::string(home) + "/.plasticfog/catalog.sqlite";
}

const char* pf_Catalog::textSearchModeName(TextSearchMode mode) noexcept
{
    return mode == TextSearchMode::Fts5 ? "fts5" : "like";
}

bool pf_Catalog::isOpen() const noexcept
{
    return m_Database != nullptr;
}

const std::string& pf_Catalog::databasePath() const noexcept
{
    return m_DatabasePath;
}

pf_Catalog::TextSearchMode pf_Catalog::textSearchMode() const noexcept
{
    return m_TextSearchMode;
}

bool pf_Catalog::fts5IndexAvailable() const noexcept
{
    return m_Fts5IndexAvailable;
}

void pf_Catalog::close()
{
    if (m_Database)
    {
        sqlite3_close(m_Database);
        m_Database = nullptr;
    }
    m_DatabasePath.clear();
    m_TextSearchMode = TextSearchMode::Like;
    m_Fts5IndexAvailable = false;
}

bool pf_Catalog::open(std::string& error)
{
    const std::string path = defaultDatabasePath();
    if (path.empty())
    {
        error = "No catalog database path: neither PF_CATALOG_DB nor HOME is set.";
        return false;
    }
    return open(path, error);
}

bool pf_Catalog::open(const std::string& databasePath, std::string& error)
{
    close();

    if (databasePath.empty())
    {
        error = "A catalog database path is required.";
        return false;
    }

    // Create the containing directory at 0700.  The catalog holds a user's
    // problem definitions and the model sources behind them; a world-readable
    // default would be a decision made by omission.  A directory that already
    // exists keeps the mode its owner gave it.
    const std::filesystem::path parent = std::filesystem::path(databasePath).parent_path();
    if (!parent.empty())
    {
        std::error_code ec;
        const bool existed = std::filesystem::is_directory(parent, ec);
        std::filesystem::create_directories(parent, ec);
        if (ec && !std::filesystem::is_directory(parent))
        {
            error = "The catalog directory could not be created: " + parent.string() +
                    " (" + ec.message() + ")";
            return false;
        }
        // create_directories honours the process umask, so the mode of a
        // directory made here is set explicitly rather than hoped for.
        if (!existed && ::chmod(parent.c_str(), S_IRWXU) != 0)
        {
            error = "The catalog directory's mode could not be set to 0700: " + parent.string() +
                    " (" + std::strerror(errno) + ")";
            return false;
        }
    }

    const int rc = sqlite3_open(databasePath.c_str(), &m_Database);
    if (rc != SQLITE_OK)
    {
        error = "The catalog database could not be opened: " + databasePath + " (" +
                sqliteMessage(m_Database) + ")";
        if (m_Database)
        {
            sqlite3_close(m_Database);
            m_Database = nullptr;
        }
        return false;
    }

    m_DatabasePath = databasePath;

    if (!catalogSchemaVersionSupported(m_Database, error))
    {
        close();
        return false;
    }

    std::string ignored;
    // WAL keeps a reader (the CLI listing revisions) from blocking a writer
    // (an ingest), which is the access pattern the tool actually has.
    if (!execSql(m_Database, "PRAGMA journal_mode=WAL;", ignored))
    {
        // A database on a filesystem that cannot do WAL still works in the
        // rollback journal it fell back to; the mode is an optimisation, not a
        // correctness requirement, so this is not fatal.
    }
    execSql(m_Database, "PRAGMA foreign_keys=ON;", ignored);
    execSql(m_Database, "PRAGMA busy_timeout=5000;", ignored);

    // MEASURE, do not assume.  FTS5 is a compile-time option of the linked
    // SQLite, so the only honest answer comes from trying to create one.
    std::string probeError;
    m_Fts5IndexAvailable = execSql(
        m_Database,
        "CREATE VIRTUAL TABLE IF NOT EXISTS temp.pf_fts_probe USING fts5(x);",
        probeError);
    execSql(m_Database, "DROP TABLE IF EXISTS temp.pf_fts_probe;", probeError);

    m_TextSearchMode = m_Fts5IndexAvailable ? TextSearchMode::Fts5 : TextSearchMode::Like;

    // The query-path override.  It moves the QUERY off FTS5 and leaves the
    // INDEX alone, so a database written under it stays correct for a reader
    // that does not use it.
    const char* forced = std::getenv("PF_CATALOG_TEXT_SEARCH");
    if (forced && std::strcmp(forced, "like") == 0) m_TextSearchMode = TextSearchMode::Like;

    if (!ensureSchema(error))
    {
        close();
        return false;
    }

    return true;
}

bool pf_Catalog::ensureSchema(std::string& error)
{
    if (!execSql(m_Database, "BEGIN IMMEDIATE;", error)) return false;
    pf_CatalogSchemaTransaction pf_Transaction(m_Database);
    if (!execSql(m_Database, schemaDdl().c_str(), error)) return false;

    if (m_Fts5IndexAvailable)
    {
        // External-content FTS5 over pf_revision_text: the text is stored once
        // and the index is an accelerator over it, so the LIKE path and the
        // FTS5 path read the SAME rows and can never disagree about what a
        // revision says.
        std::string ftsError;
        if (!execSql(
                m_Database,
                "CREATE VIRTUAL TABLE IF NOT EXISTS pf_revision_fts USING fts5("
                "  title, tags, body,"
                "  content='pf_revision_text', content_rowid='rowid');",
                ftsError))
        {
            // The probe said FTS5 exists and the create failed anyway.  Fall
            // back rather than fail: the LIKE path returns the same candidates
            // from the same table, and a catalog that refuses to open because
            // an index would not build is worse than one that ranks by hand.
            if (sqlite3_get_autocommit(m_Database) != 0)
            {
                error = "The catalog schema transaction ended while creating its text index: " + ftsError;
                return false;
            }
            m_Fts5IndexAvailable = false;
            m_TextSearchMode = TextSearchMode::Like;
        }
    }

    // Existing columns are retained.  Missing columns are added inside the
    // schema transaction, and an error leaves the earlier schema intact.
    struct pf_RunMigration
    {
        const char* pf_Table;
        const char* pf_Column;
        const char* pf_Sql;
    };
    static const pf_RunMigration pf_RunMigrations[] = {
        {"pf_run", "campaign_id", "ALTER TABLE pf_run ADD COLUMN campaign_id TEXT NOT NULL DEFAULT '';"},
        {"pf_run", "run_index", "ALTER TABLE pf_run ADD COLUMN run_index INTEGER NOT NULL DEFAULT 0;"},
        {"pf_run", "content_hash", "ALTER TABLE pf_run ADD COLUMN content_hash TEXT NOT NULL DEFAULT '';"},
        {"pf_run", "resolved_doc_sha256", "ALTER TABLE pf_run ADD COLUMN resolved_doc_sha256 TEXT NOT NULL DEFAULT '';"},
        {"pf_run", "has_objective", "ALTER TABLE pf_run ADD COLUMN has_objective INTEGER NOT NULL DEFAULT 0;"},
        {"pf_run", "objective", "ALTER TABLE pf_run ADD COLUMN objective REAL NOT NULL DEFAULT 0.0;"},
        {"pf_run", "exit_code", "ALTER TABLE pf_run ADD COLUMN exit_code INTEGER NOT NULL DEFAULT 0;"},
        {"pf_run", "warm_start", "ALTER TABLE pf_run ADD COLUMN warm_start TEXT NOT NULL DEFAULT '';"},
        {"pf_run", "document_path", "ALTER TABLE pf_run ADD COLUMN document_path TEXT NOT NULL DEFAULT '';"},
        {"pf_result_event", "app_id", "ALTER TABLE pf_result_event ADD COLUMN app_id TEXT NOT NULL DEFAULT '';"},
        {"pf_result_event", "rev", "ALTER TABLE pf_result_event ADD COLUMN rev INTEGER NOT NULL DEFAULT 0;"},
        {"pf_result_event", "correlation_id", "ALTER TABLE pf_result_event ADD COLUMN correlation_id TEXT NOT NULL DEFAULT '';"},
        {"pf_result_event", "scope", "ALTER TABLE pf_result_event ADD COLUMN scope TEXT NOT NULL DEFAULT '';"},
        {"pf_result_event", "is_final", "ALTER TABLE pf_result_event ADD COLUMN is_final INTEGER NOT NULL DEFAULT 0;"},
        {"pf_result_event", "is_root", "ALTER TABLE pf_result_event ADD COLUMN is_root INTEGER NOT NULL DEFAULT 0;"},
        {nullptr, nullptr, "CREATE UNIQUE INDEX IF NOT EXISTS ux_pf_result_event_envelope"
         "  ON pf_result_event (run_id, correlation_id, node_id, seq);"},
        {nullptr, nullptr, "CREATE INDEX IF NOT EXISTS ix_pf_run_app ON pf_run (app_id, rev);"},
        {nullptr, nullptr, "CREATE INDEX IF NOT EXISTS ix_pf_run_campaign ON pf_run (campaign_id);"},
        {nullptr, nullptr, "CREATE INDEX IF NOT EXISTS ix_pf_result_event_app ON pf_result_event (app_id, rev);"}};
    for (const pf_RunMigration& pf_Migration : pf_RunMigrations)
    {
        if (pf_Migration.pf_Table)
        {
            bool pf_HasColumn = false;
            if (!pf_CatalogHasColumn(m_Database, pf_Migration.pf_Table,
                                     pf_Migration.pf_Column, pf_HasColumn, error)) return false;
            if (pf_HasColumn) continue;
        }
        if (!execSql(m_Database, pf_Migration.pf_Sql, error))
        {
            const std::string pf_Target = pf_Migration.pf_Table
                ? std::string(pf_Migration.pf_Table) + "." + pf_Migration.pf_Column
                : "index";
            error = "Catalog schema migration failed at " + pf_Target + ": " + error;
            return false;
        }
    }

    if (!execSql(
            m_Database,
            "INSERT OR IGNORE INTO pf_catalog_meta(key, value) VALUES('schema_version', 'pf.catalog.v1');",
            error)) return false;

    return pf_Transaction.pf_Commit(error);
}

// ---------------------------------------------------------------------------
// Runs and result events
// ---------------------------------------------------------------------------

bool pf_Catalog::recordRun(const pf_CatalogRunRecord& record, std::string& error)
{
    if (!isOpen())
    {
        error = "The catalog is not open.";
        return false;
    }
    if (record.runId.empty())
    {
        error = "A run row needs a run id.";
        return false;
    }

    // The run outcome is updated without replacing its recorded identity.
    Statement statement;
    if (!prepare(
            m_Database,
            "INSERT INTO pf_run("
            "  run_id, app_id, rev, correlation_id, started_utc, finished_utc, status,"
            "  campaign_id, run_index, content_hash, resolved_doc_sha256,"
            "  has_objective, objective, exit_code, warm_start, document_path)"
            " VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)"
            " ON CONFLICT(run_id) DO UPDATE SET"
            "  correlation_id = CASE WHEN pf_run.correlation_id = ''"
            "    THEN excluded.correlation_id ELSE pf_run.correlation_id END,"
            "  started_utc = CASE WHEN pf_run.started_utc = ''"
            "    THEN excluded.started_utc ELSE pf_run.started_utc END,"
            "  finished_utc = excluded.finished_utc, status = excluded.status,"
            "  content_hash = excluded.content_hash,"
            "  resolved_doc_sha256 = CASE WHEN pf_run.resolved_doc_sha256 = ''"
            "    THEN excluded.resolved_doc_sha256 ELSE pf_run.resolved_doc_sha256 END,"
            "  has_objective = excluded.has_objective, objective = excluded.objective,"
            "  exit_code = excluded.exit_code,"
            "  warm_start = CASE WHEN pf_run.warm_start = ''"
            "    THEN excluded.warm_start ELSE pf_run.warm_start END,"
            "  document_path = excluded.document_path;",
            statement,
            error))
    {
        return false;
    }
    sqlite3_stmt* s = statement.get();
    bindText(s, 1, record.runId);
    bindText(s, 2, record.app);
    sqlite3_bind_int64(s, 3, record.rev);
    bindText(s, 4, record.correlationId);
    bindText(s, 5, record.startedUtc);
    bindText(s, 6, record.endedUtc);
    bindText(s, 7, record.status);
    bindText(s, 8, record.campaignId);
    sqlite3_bind_int64(s, 9, record.runIndex);
    bindText(s, 10, record.contentHash);
    bindText(s, 11, record.resolvedDocSha256);
    sqlite3_bind_int(s, 12, record.hasObjective ? 1 : 0);
    sqlite3_bind_double(s, 13, record.objective);
    sqlite3_bind_int64(s, 14, record.exitCode);
    bindText(s, 15, record.warmStart);
    bindText(s, 16, record.documentPath);

    if (sqlite3_step(s) != SQLITE_DONE)
    {
        error = sqliteMessage(m_Database);
        return false;
    }
    return true;
}

bool pf_Catalog::runs(
    const std::string& app,
    const std::string& runId,
    const std::string& campaignId,
    std::vector<pf_CatalogRunRecord>& records,
    std::string& error) const
{
    records.clear();
    if (!isOpen())
    {
        error = "The catalog is not open.";
        return false;
    }

    // Ordering is DETERMINISTIC and does not depend on the clock: started_utc
    // has one-second resolution, so two runs of one campaign can share it, and
    // run_index is what actually separates them.
    std::string sql =
        "SELECT run_id, app_id, rev, correlation_id, started_utc, finished_utc, status,"
        "       campaign_id, run_index, content_hash, resolved_doc_sha256,"
        "       has_objective, objective, exit_code, warm_start, document_path"
        "  FROM pf_run WHERE 1=1";
    if (!app.empty()) sql += " AND app_id = ?";
    if (!runId.empty()) sql += " AND run_id = ?";
    if (!campaignId.empty()) sql += " AND campaign_id = ?";
    sql += " ORDER BY started_utc ASC, run_index ASC, run_id ASC;";

    Statement statement;
    if (!prepare(m_Database, sql, statement, error)) return false;
    sqlite3_stmt* s = statement.get();
    int index = 1;
    if (!app.empty()) bindText(s, index++, app);
    if (!runId.empty()) bindText(s, index++, runId);
    if (!campaignId.empty()) bindText(s, index++, campaignId);

    int rc = SQLITE_OK;
    while ((rc = sqlite3_step(s)) == SQLITE_ROW)
    {
        pf_CatalogRunRecord record;
        record.runId = columnText(s, 0);
        record.app = columnText(s, 1);
        record.rev = sqlite3_column_int64(s, 2);
        record.correlationId = columnText(s, 3);
        record.startedUtc = columnText(s, 4);
        record.endedUtc = columnText(s, 5);
        record.status = columnText(s, 6);
        record.campaignId = columnText(s, 7);
        record.runIndex = sqlite3_column_int64(s, 8);
        record.contentHash = columnText(s, 9);
        record.resolvedDocSha256 = columnText(s, 10);
        record.hasObjective = sqlite3_column_int(s, 11) != 0;
        record.objective = sqlite3_column_double(s, 12);
        record.exitCode = sqlite3_column_int64(s, 13);
        record.warmStart = columnText(s, 14);
        record.documentPath = columnText(s, 15);
        records.push_back(record);
    }
    if (rc != SQLITE_DONE)
    {
        error = "The catalog's runs could not be read to the end: " + sqliteMessage(m_Database);
        records.clear();
        return false;
    }
    return true;
}

bool pf_Catalog::appendResultEvent(
    const pf_CatalogResultEvent& event,
    bool& inserted,
    std::string& error)
{
    inserted = false;
    if (!isOpen())
    {
        error = "The catalog is not open.";
        return false;
    }
    if (event.runId.empty())
    {
        error = "A result event needs a run id.";
        return false;
    }

    const int before = sqlite3_total_changes(m_Database);

    Statement statement;
    if (!prepare(
            m_Database,
            "INSERT OR IGNORE INTO pf_result_event("
            "  run_id, seq, observed_utc, node_id, kind, payload,"
            "  app_id, rev, correlation_id, scope, is_final, is_root)"
            " VALUES(?,?,?,?,?,?,?,?,?,?,?,?);",
            statement,
            error))
    {
        return false;
    }
    sqlite3_stmt* s = statement.get();
    bindText(s, 1, event.runId);
    sqlite3_bind_int64(s, 2, event.seq);
    bindText(s, 3, event.receivedUtc);
    bindText(s, 4, event.nodePath);
    bindText(s, 5, event.label);
    bindText(s, 6, event.payload);
    bindText(s, 7, event.app);
    sqlite3_bind_int64(s, 8, event.rev);
    bindText(s, 9, event.correlationId);
    bindText(s, 10, event.scope);
    sqlite3_bind_int(s, 11, event.isFinal ? 1 : 0);
    sqlite3_bind_int(s, 12, event.isRoot ? 1 : 0);

    if (sqlite3_step(s) != SQLITE_DONE)
    {
        error = sqliteMessage(m_Database);
        return false;
    }
    inserted = sqlite3_total_changes(m_Database) != before;
    if (inserted) return true;

    Statement storedEvent;
    if (!prepare(
            m_Database,
            "SELECT 1 FROM pf_result_event WHERE run_id = ? AND seq = ?"
            "  AND node_id = ? AND kind = ? AND payload = ?"
            "  AND app_id = ? AND rev = ? AND correlation_id = ?"
            "  AND scope = ? AND is_final = ? AND is_root = ?;",
            storedEvent,
            error))
    {
        return false;
    }
    sqlite3_stmt* storedStatement = storedEvent.get();
    bindText(storedStatement, 1, event.runId);
    sqlite3_bind_int64(storedStatement, 2, event.seq);
    bindText(storedStatement, 3, event.nodePath);
    bindText(storedStatement, 4, event.label);
    bindText(storedStatement, 5, event.payload);
    bindText(storedStatement, 6, event.app);
    sqlite3_bind_int64(storedStatement, 7, event.rev);
    bindText(storedStatement, 8, event.correlationId);
    bindText(storedStatement, 9, event.scope);
    sqlite3_bind_int(storedStatement, 10, event.isFinal ? 1 : 0);
    sqlite3_bind_int(storedStatement, 11, event.isRoot ? 1 : 0);
    const int storedStatus = sqlite3_step(storedStatement);
    if (storedStatus == SQLITE_ROW) return true;
    error = storedStatus == SQLITE_DONE
        ? "The result event ordinal conflicts with a different stored envelope."
        : sqliteMessage(m_Database);
    return false;
}

bool pf_Catalog::resultEvents(
    const std::string& app,
    const std::string& runId,
    std::int64_t afterRowId,
    std::vector<pf_CatalogResultEvent>& events,
    std::vector<std::int64_t>& rowIds,
    std::string& error) const
{
    events.clear();
    rowIds.clear();
    if (!isOpen())
    {
        error = "The catalog is not open.";
        return false;
    }

    // rowid ASC is INGESTION ORDER, and it is the cursor a follower resumes
    // from.  Ordering by (run_id, seq) instead would put a later run's first
    // envelope before an earlier run's second one as soon as two runs
    // interleave, which is exactly what a campaign does.
    std::string sql =
        "SELECT rowid, run_id, seq, observed_utc, node_id, kind, payload,"
        "       app_id, rev, correlation_id, scope, is_final, is_root"
        "  FROM pf_result_event WHERE rowid > ?";
    if (!app.empty()) sql += " AND app_id = ?";
    if (!runId.empty()) sql += " AND run_id = ?";
    sql += " ORDER BY rowid ASC;";

    Statement statement;
    if (!prepare(m_Database, sql, statement, error)) return false;
    sqlite3_stmt* s = statement.get();
    int index = 1;
    sqlite3_bind_int64(s, index++, afterRowId);
    if (!app.empty()) bindText(s, index++, app);
    if (!runId.empty()) bindText(s, index++, runId);

    int rc = SQLITE_OK;
    while ((rc = sqlite3_step(s)) == SQLITE_ROW)
    {
        pf_CatalogResultEvent event;
        rowIds.push_back(sqlite3_column_int64(s, 0));
        event.runId = columnText(s, 1);
        event.seq = sqlite3_column_int64(s, 2);
        event.receivedUtc = columnText(s, 3);
        event.nodePath = columnText(s, 4);
        event.label = columnText(s, 5);
        event.payload = columnText(s, 6);
        event.app = columnText(s, 7);
        event.rev = sqlite3_column_int64(s, 8);
        event.correlationId = columnText(s, 9);
        event.scope = columnText(s, 10);
        event.isFinal = sqlite3_column_int(s, 11) != 0;
        event.isRoot = sqlite3_column_int(s, 12) != 0;
        events.push_back(event);
    }
    if (rc != SQLITE_DONE)
    {
        error = "The catalog's result events could not be read to the end: " + sqliteMessage(m_Database);
        events.clear();
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Ingest
// ---------------------------------------------------------------------------

bool pf_Catalog::ingest(
    const std::string& problemJsonPath,
    pf_CatalogIngestResult& result,
    std::string& error)
{
    return ingest(problemJsonPath, pf_CatalogIngestOptions(), result, error);
}

bool pf_Catalog::ingest(
    const std::string& problemJsonPath,
    const pf_CatalogIngestOptions& options,
    pf_CatalogIngestResult& result,
    std::string& error)
{
    result = pf_CatalogIngestResult();

    if (!isOpen())
    {
        error = "The catalog is not open.";
        return false;
    }

    std::string rawBytes;
    if (!readWholeFile(problemJsonPath, pf_JsonParseOptions().maxInputBytes, rawBytes))
    {
        error = "The problem document could not be read: " + problemJsonPath;
        return false;
    }

    pf_ProblemDefinition definition;
    pf_ProblemInput_Report report;
    pf_ProblemInput_Options codecOptions;
    codecOptions.resolveExternalResources = options.storeSources;

    // The bytes already read are the ones parsed and stored: a second read of the path could meet another document.
    // The source root is the document's directory, as readProblemFile takes it.
    {
        const std::size_t separator = problemJsonPath.find_last_of("/\\");
        codecOptions.sourceRoot = (separator == std::string::npos) ? std::string(".")
            : (separator == 0U) ? problemJsonPath.substr(0U, 1U) : problemJsonPath.substr(0U, separator);
    }
    {
        // reported as readProblemFile reports it: a document that cannot be read as JSON is json.file_read_failed
        pf_JsonValue document;
        if (static_cast<std::uint64_t>(rawBytes.size()) > static_cast<std::uint64_t>(codecOptions.json.maxInputBytes))
        {
            report.error("", "json.file_read_failed", "The JSON file exceeds the configured size limit.");
        }
        else
        {
            const pf_Status parsed = pf_Json::parse(rawBytes, document, codecOptions.json);
            if (!parsed)
            {
                report.error("", "json.file_read_failed",
                             parsed.error() ? parsed.error()->message : "The JSON file could not be read.");
            }
            else
            {
                pf_ProblemInput::parseProblemValue(document, definition, report, codecOptions);
            }
        }
    }

    // A document that the codec REFUSES still has canonical bytes, and those
    // bytes are what the catalog exists to keep.  A document whose JSON never
    // parsed has none, and storing an empty canonical form would record a
    // revision that says nothing.
    if (definition.canonicalDocument.find("schemaVersion") == nullptr)
    {
        error = "The problem document has no canonical form and was not stored. " +
                report.toText();
        return false;
    }

    const std::string canonicalBytes = definition.canonicalDocument.dump(-1);
    const std::string contentHash = pf_Json::contentHash(definition.canonicalDocument);
    const std::string sourceHash = pf_Hash::sha256(rawBytes);

    std::string appId = definition.catalog.applicationId;
    result.appIdOrigin = "catalog.applicationId";
    if (appId.empty())
    {
        appId = fileNameStem(problemJsonPath);
        result.appIdOrigin = "filename";
    }
    // The id is the catalog's key and a part of the name of every directory made for the application: an id the
    // codec's rule refuses is not stored, whatever its origin.
    if (!appId.empty() && !pf_ProblemInput::isStableIdentifier(appId))
    {
        error = "The application id '" + appId + "' (from " + result.appIdOrigin + ") may contain only letters, "
                "digits, underscore, period and hyphen; the document was not stored.";
        return false;
    }
    if (appId.empty())
    {
        error = "No application id could be derived: the document carries no "
                "catalog.applicationId and the file name has no stem.";
        return false;
    }

    const std::string title =
        definition.catalog.title.empty() ? appId : definition.catalog.title;
    const std::vector<std::string>& tags = definition.catalog.tags;

    // The files this revision is made of, keyed by relative path so a resource
    // referenced by two nodes is stored once.  The document is inserted first
    // and wins on a collision: the submitted bytes are the authority.
    std::map<std::string, pf_CatalogSourceRecord> sourceFiles;
    const std::string documentRelpath = baseName(problemJsonPath);
    {
        pf_CatalogSourceRecord record;
        record.relpath = documentRelpath;
        record.bytes = rawBytes;
        record.sha256 = sourceHash;
        record.role = "document";
        sourceFiles[record.relpath] = record;
    }

    std::vector<std::string> missing;
    if (options.storeSources)
    {
        const auto collect = [&](const pf_ProblemTextSource& source)
        {
            // An inline source is already inside the canonical document, so
            // storing it again would record the same bytes twice under two
            // authorities that could later disagree.
            if (source.kind != pf_SourceKind::File) return;
            if (source.file.empty()) return;
            if (sourceFiles.count(source.file) != 0) return;

            std::string bytes = source.resolvedContent;
            if (bytes.empty() && !source.resolvedPath.empty())
            {
                if (!readWholeFile(source.resolvedPath, codecOptions.maxResourceBytes, bytes))
                {
                    missing.push_back(source.file);
                    return;
                }
            }
            else if (bytes.empty() && source.resolvedPath.empty())
            {
                missing.push_back(source.file);
                return;
            }

            pf_CatalogSourceRecord record;
            record.relpath = source.file;
            record.bytes = bytes;
            record.sha256 = pf_Hash::sha256(bytes);
            record.role = "resource";
            sourceFiles[record.relpath] = record;
        };

        for (const auto& entry : definition.models) collect(entry.second.source);
        for (const auto& entry : definition.data) collect(entry.second.source);
    }

    // Three words only.  Which KIND of invalid -- a compatibility-ratchet
    // refusal, an unresolved model file, a malformed field -- is told by the
    // diagnostic codes in the note, so the status never has to guess.
    std::string validationStatus = "valid";
    if (!report.ok()) validationStatus = "invalid";
    else if (report.hasWarnings()) validationStatus = "valid_with_warnings";

    // The note carries the diagnostic codes, so a reader of the row knows WHY a
    // revision is marked refused without having to re-run the codec.
    std::string note = options.note;
    if (!report.diagnostics().empty())
    {
        std::string codes;
        for (const auto& diagnostic : report.diagnostics())
        {
            if (!codes.empty()) codes += ",";
            codes += diagnostic.code;
        }
        if (!note.empty()) note += " ";
        note += "diagnostics=" + codes;
    }
    if (!missing.empty())
    {
        std::string names;
        for (const std::string& relpath : missing)
        {
            if (!names.empty()) names += ",";
            names += relpath;
        }
        if (!note.empty()) note += " ";
        note += "unresolved_sources=" + names;
    }

    const std::string now = utcNow();

    if (!execSql(m_Database, "BEGIN IMMEDIATE;", error)) return false;

    const auto rollback = [&]()
    {
        std::string ignored;
        execSql(m_Database, "ROLLBACK;", ignored);
    };

    // pf_application: created once, then tracking the newest revision's
    // identity metadata.  The application row is a view of the latest
    // revision's catalog block; the revision rows themselves never move.
    {
        Statement statement;
        if (!prepare(
                m_Database,
                "INSERT INTO pf_application(app_id, title, created_utc) VALUES(?, ?, ?) "
                "ON CONFLICT(app_id) DO UPDATE SET title = excluded.title;",
                statement,
                error))
        {
            rollback();
            return false;
        }
        bindText(statement.get(), 1, appId);
        bindText(statement.get(), 2, title);
        bindText(statement.get(), 3, now);
        if (sqlite3_step(statement.get()) != SQLITE_DONE)
        {
            error = sqliteMessage(m_Database);
            rollback();
            return false;
        }
    }

    std::int64_t parentRev = 0;
    bool hasParent = false;
    {
        Statement statement;
        if (!prepare(
                m_Database,
                "SELECT MAX(rev) FROM pf_revision WHERE app_id = ?;",
                statement,
                error))
        {
            rollback();
            return false;
        }
        bindText(statement.get(), 1, appId);
        if (sqlite3_step(statement.get()) == SQLITE_ROW &&
            sqlite3_column_type(statement.get(), 0) != SQLITE_NULL)
        {
            parentRev = sqlite3_column_int64(statement.get(), 0);
            hasParent = true;
        }
    }
    const std::int64_t rev = hasParent ? parentRev + 1 : 1;

    {
        Statement statement;
        if (!prepare(
                m_Database,
                "INSERT INTO pf_revision(app_id, rev, parent_rev, content_hash, source_hash,"
                "                        schema_version, author, created_utc, validation_status,"
                "                        canonical_doc, note)"
                " VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);",
                statement,
                error))
        {
            rollback();
            return false;
        }
        bindText(statement.get(), 1, appId);
        sqlite3_bind_int64(statement.get(), 2, rev);
        if (hasParent) sqlite3_bind_int64(statement.get(), 3, parentRev);
        else sqlite3_bind_null(statement.get(), 3);
        bindText(statement.get(), 4, contentHash);
        bindText(statement.get(), 5, sourceHash);
        bindText(statement.get(), 6, definition.schemaVersion);
        bindText(statement.get(), 7, options.author);
        bindText(statement.get(), 8, now);
        bindText(statement.get(), 9, validationStatus);
        bindBlob(statement.get(), 10, canonicalBytes);
        bindText(statement.get(), 11, note);
        if (sqlite3_step(statement.get()) != SQLITE_DONE)
        {
            error = sqliteMessage(m_Database);
            rollback();
            return false;
        }
    }

    for (const auto& entry : sourceFiles)
    {
        Statement statement;
        if (!prepare(
                m_Database,
                "INSERT INTO pf_source(app_id, rev, relpath, bytes, sha256, role)"
                " VALUES(?, ?, ?, ?, ?, ?);",
                statement,
                error))
        {
            rollback();
            return false;
        }
        bindText(statement.get(), 1, appId);
        sqlite3_bind_int64(statement.get(), 2, rev);
        bindText(statement.get(), 3, entry.second.relpath);
        bindBlob(statement.get(), 4, entry.second.bytes);
        bindText(statement.get(), 5, entry.second.sha256);
        bindText(statement.get(), 6, entry.second.role);
        if (sqlite3_step(statement.get()) != SQLITE_DONE)
        {
            error = sqliteMessage(m_Database);
            rollback();
            return false;
        }
        result.storedSources.push_back(entry.second.relpath);
    }

    // Tags are application-level, and the newest revision states them.
    {
        Statement statement;
        if (!prepare(m_Database, "DELETE FROM pf_tag WHERE app_id = ?;", statement, error))
        {
            rollback();
            return false;
        }
        bindText(statement.get(), 1, appId);
        if (sqlite3_step(statement.get()) != SQLITE_DONE)
        {
            error = sqliteMessage(m_Database);
            rollback();
            return false;
        }
    }
    for (const std::string& tag : tags)
    {
        Statement statement;
        if (!prepare(
                m_Database,
                "INSERT OR IGNORE INTO pf_tag(app_id, tag) VALUES(?, ?);",
                statement,
                error))
        {
            rollback();
            return false;
        }
        bindText(statement.get(), 1, appId);
        bindText(statement.get(), 2, tag);
        if (sqlite3_step(statement.get()) != SQLITE_DONE)
        {
            error = sqliteMessage(m_Database);
            rollback();
            return false;
        }
    }

    // The retrieval text, snapshotted as of this revision.  The body is the
    // canonical document rendered with indentation: the same value that is
    // hashed, serialized readably so a snippet is legible.  Tokens are
    // identical either way, so what is searched does not change.
    const std::string body = definition.canonicalDocument.dump(2);
    std::int64_t textRowId = 0;
    {
        Statement statement;
        if (!prepare(
                m_Database,
                "INSERT INTO pf_revision_text(app_id, rev, title, tags, body)"
                " VALUES(?, ?, ?, ?, ?);",
                statement,
                error))
        {
            rollback();
            return false;
        }
        bindText(statement.get(), 1, appId);
        sqlite3_bind_int64(statement.get(), 2, rev);
        bindText(statement.get(), 3, title);
        bindText(statement.get(), 4, joinTags(tags));
        bindText(statement.get(), 5, body);
        if (sqlite3_step(statement.get()) != SQLITE_DONE)
        {
            error = sqliteMessage(m_Database);
            rollback();
            return false;
        }
        textRowId = sqlite3_last_insert_rowid(m_Database);
    }

    // The index is maintained whenever it EXISTS, even when this connection is
    // answering queries on the LIKE path, so an override cannot leave a stale
    // index behind for the next reader.
    if (m_Fts5IndexAvailable)
    {
        Statement statement;
        if (!prepare(
                m_Database,
                "INSERT INTO pf_revision_fts(rowid, title, tags, body) VALUES(?, ?, ?, ?);",
                statement,
                error))
        {
            rollback();
            return false;
        }
        sqlite3_bind_int64(statement.get(), 1, textRowId);
        bindText(statement.get(), 2, title);
        bindText(statement.get(), 3, joinTags(tags));
        bindText(statement.get(), 4, body);
        if (sqlite3_step(statement.get()) != SQLITE_DONE)
        {
            error = sqliteMessage(m_Database);
            rollback();
            return false;
        }
    }

    if (!execSql(m_Database, "COMMIT;", error))
    {
        rollback();
        return false;
    }

    result.app = appId;
    result.rev = rev;
    result.hasParent = hasParent;
    result.parentRev = parentRev;
    result.contentHash = contentHash;
    result.sourceHash = sourceHash;
    result.schemaVersion = definition.schemaVersion;
    result.validationStatus = validationStatus;
    result.unresolvedSources = missing;
    return true;
}

// ---------------------------------------------------------------------------
// Retrieval by identity
// ---------------------------------------------------------------------------

bool pf_Catalog::resolveRevision(
    const std::string& app,
    std::int64_t rev,
    std::int64_t& resolved,
    std::string& error) const
{
    if (rev != LatestRevision)
    {
        resolved = rev;
        return true;
    }

    Statement statement;
    if (!prepare(m_Database, "SELECT MAX(rev) FROM pf_revision WHERE app_id = ?;", statement, error))
    {
        return false;
    }
    bindText(statement.get(), 1, app);
    if (sqlite3_step(statement.get()) != SQLITE_ROW ||
        sqlite3_column_type(statement.get(), 0) == SQLITE_NULL)
    {
        error = "No revision of application '" + app + "' is in the catalog.";
        return false;
    }
    resolved = sqlite3_column_int64(statement.get(), 0);
    return true;
}

bool pf_Catalog::get(
    const std::string& app,
    std::int64_t rev,
    pf_CatalogRevisionRecord& record,
    std::string& error) const
{
    record = pf_CatalogRevisionRecord();
    if (!isOpen())
    {
        error = "The catalog is not open.";
        return false;
    }

    std::int64_t resolved = 0;
    if (!resolveRevision(app, rev, resolved, error)) return false;

    Statement statement;
    if (!prepare(
            m_Database,
            "SELECT app_id, rev, parent_rev, content_hash, source_hash, schema_version,"
            "       author, created_utc, validation_status, note, canonical_doc"
            "  FROM pf_revision WHERE app_id = ? AND rev = ?;",
            statement,
            error))
    {
        return false;
    }
    bindText(statement.get(), 1, app);
    sqlite3_bind_int64(statement.get(), 2, resolved);

    if (sqlite3_step(statement.get()) != SQLITE_ROW)
    {
        error = "No revision " + std::to_string(resolved) + " of application '" + app +
                "' is in the catalog.";
        return false;
    }

    sqlite3_stmt* s = statement.get();
    record.app = columnText(s, 0);
    record.rev = sqlite3_column_int64(s, 1);
    record.hasParent = sqlite3_column_type(s, 2) != SQLITE_NULL;
    record.parentRev = record.hasParent ? sqlite3_column_int64(s, 2) : 0;
    record.contentHash = columnText(s, 3);
    record.sourceHash = columnText(s, 4);
    record.schemaVersion = columnText(s, 5);
    record.author = columnText(s, 6);
    record.createdUtc = columnText(s, 7);
    record.validationStatus = columnText(s, 8);
    record.note = columnText(s, 9);
    record.canonicalDoc = columnBlob(s, 10);
    return true;
}

bool pf_Catalog::revisions(
    const std::string& app,
    std::vector<pf_CatalogRevisionRecord>& records,
    std::string& error) const
{
    records.clear();
    if (!isOpen())
    {
        error = "The catalog is not open.";
        return false;
    }

    Statement statement;
    if (!prepare(
            m_Database,
            "SELECT app_id, rev, parent_rev, content_hash, source_hash, schema_version,"
            "       author, created_utc, validation_status, note"
            "  FROM pf_revision WHERE app_id = ? ORDER BY rev ASC;",
            statement,
            error))
    {
        return false;
    }
    bindText(statement.get(), 1, app);

    sqlite3_stmt* s = statement.get();
    int rc = SQLITE_OK;
    while ((rc = sqlite3_step(s)) == SQLITE_ROW)
    {
        pf_CatalogRevisionRecord record;
        record.app = columnText(s, 0);
        record.rev = sqlite3_column_int64(s, 1);
        record.hasParent = sqlite3_column_type(s, 2) != SQLITE_NULL;
        record.parentRev = record.hasParent ? sqlite3_column_int64(s, 2) : 0;
        record.contentHash = columnText(s, 3);
        record.sourceHash = columnText(s, 4);
        record.schemaVersion = columnText(s, 5);
        record.author = columnText(s, 6);
        record.createdUtc = columnText(s, 7);
        record.validationStatus = columnText(s, 8);
        record.note = columnText(s, 9);
        records.push_back(record);
    }
    if (rc != SQLITE_DONE)
    {
        error = "The catalog's revisions could not be read to the end: " + sqliteMessage(m_Database);
        records.clear();
        return false;
    }
    return true;
}

bool pf_Catalog::sources(
    const std::string& app,
    std::int64_t rev,
    std::vector<pf_CatalogSourceRecord>& records,
    std::string& error) const
{
    records.clear();
    if (!isOpen())
    {
        error = "The catalog is not open.";
        return false;
    }

    std::int64_t resolved = 0;
    if (!resolveRevision(app, rev, resolved, error)) return false;

    Statement statement;
    if (!prepare(
            m_Database,
            "SELECT relpath, bytes, sha256, role FROM pf_source"
            "  WHERE app_id = ? AND rev = ? ORDER BY relpath ASC;",
            statement,
            error))
    {
        return false;
    }
    bindText(statement.get(), 1, app);
    sqlite3_bind_int64(statement.get(), 2, resolved);

    sqlite3_stmt* s = statement.get();
    int rc = SQLITE_OK;
    while ((rc = sqlite3_step(s)) == SQLITE_ROW)
    {
        pf_CatalogSourceRecord record;
        record.relpath = columnText(s, 0);
        record.bytes = columnBlob(s, 1);
        record.sha256 = columnText(s, 2);
        record.role = columnText(s, 3);
        records.push_back(record);
    }
    if (rc != SQLITE_DONE)
    {
        error = "The catalog's sources could not be read to the end: " + sqliteMessage(m_Database);
        records.clear();
        return false;
    }
    return true;
}

bool pf_Catalog::list(std::vector<pf_CatalogApplicationRecord>& records, std::string& error) const
{
    records.clear();
    if (!isOpen())
    {
        error = "The catalog is not open.";
        return false;
    }

    pf_CatalogReadSnapshot pf_Snapshot(m_Database);
    if (!pf_Snapshot.pf_Begin(error)) return false;

    Statement statement;
    if (!prepare(
            m_Database,
            "SELECT a.app_id, a.title, a.created_utc,"
            "       COALESCE(MAX(r.rev), 0), COUNT(r.rev)"
            "  FROM pf_application a LEFT JOIN pf_revision r ON r.app_id = a.app_id"
            " GROUP BY a.app_id, a.title, a.created_utc"
            " ORDER BY a.app_id ASC;",
            statement,
            error))
    {
        return false;
    }

    sqlite3_stmt* s = statement.get();
    int rc = SQLITE_OK;
    while ((rc = sqlite3_step(s)) == SQLITE_ROW)
    {
        pf_CatalogApplicationRecord record;
        record.app = columnText(s, 0);
        record.title = columnText(s, 1);
        record.createdUtc = columnText(s, 2);
        record.latestRev = sqlite3_column_int64(s, 3);
        record.revisionCount = sqlite3_column_int64(s, 4);
        records.push_back(record);
    }
    if (rc != SQLITE_DONE)
    {
        error = "The catalog's applications could not be read to the end: " + sqliteMessage(m_Database);
        records.clear();
        return false;
    }

    for (pf_CatalogApplicationRecord& record : records)
    {
        Statement tagStatement;
        if (!prepare(
                m_Database,
                "SELECT tag FROM pf_tag WHERE app_id = ? ORDER BY tag ASC;",
                tagStatement,
                error))
        {
            return false;
        }
        bindText(tagStatement.get(), 1, record.app);
        int tagRc = SQLITE_OK;
        while ((tagRc = sqlite3_step(tagStatement.get())) == SQLITE_ROW)
        {
            record.tags.push_back(columnText(tagStatement.get(), 0));
        }
        if (tagRc != SQLITE_DONE)
        {
            error = "The catalog's tags could not be read to the end: " + sqliteMessage(m_Database);
            records.clear();
            return false;
        }
    }

    return pf_Snapshot.pf_Commit(error);
}

// ---------------------------------------------------------------------------
// Retrieval by search
// ---------------------------------------------------------------------------

bool pf_Catalog::search(
    const std::string& query,
    std::vector<pf_CatalogCandidate>& candidates,
    std::string& error) const
{
    candidates.clear();
    if (!isOpen())
    {
        error = "The catalog is not open.";
        return false;
    }

    pf_CatalogReadSnapshot pf_Snapshot(m_Database);
    if (!pf_Snapshot.pf_Begin(error)) return false;

    const ParsedQuery parsed = parseQuery(query);

    const auto pf_searchRevision = [&](const std::string& pf_app, std::int64_t pf_revision,
                                       std::int64_t& pf_resolved, bool& pf_found) -> bool
    {
        pf_found = false;
        Statement pf_statement;
        if (!prepare(
                m_Database,
                "SELECT rev FROM pf_revision WHERE app_id = ?"
                " AND (? = -1 OR rev = ?) ORDER BY rev DESC LIMIT 1;",
                pf_statement,
                error))
        {
            return false;
        }
        bindText(pf_statement.get(), 1, pf_app);
        sqlite3_bind_int64(pf_statement.get(), 2, pf_revision);
        sqlite3_bind_int64(pf_statement.get(), 3, pf_revision);
        const int pf_rc = sqlite3_step(pf_statement.get());
        if (pf_rc == SQLITE_DONE) return true;
        if (pf_rc != SQLITE_ROW)
        {
            error = "The catalog revision could not be read: " + sqliteMessage(m_Database);
            return false;
        }
        pf_resolved = sqlite3_column_int64(pf_statement.get(), 0);
        pf_found = true;
        return true;
    };

    // A candidate's identity metadata, read once and shared by every path.
    const auto fillIdentity = [&](pf_CatalogCandidate& candidate) -> bool
    {
        Statement statement;
        if (!prepare(
                m_Database,
                "SELECT title, tags, body FROM pf_revision_text WHERE app_id = ? AND rev = ?;",
                statement,
                error))
        {
            return false;
        }
        bindText(statement.get(), 1, candidate.app);
        sqlite3_bind_int64(statement.get(), 2, candidate.rev);
        const int pf_rc = sqlite3_step(statement.get());
        if (pf_rc == SQLITE_DONE) return true;
        if (pf_rc != SQLITE_ROW)
        {
            error = "The catalog identity could not be read: " + sqliteMessage(m_Database);
            return false;
        }
        candidate.title = columnText(statement.get(), 0);
        candidate.tags = splitTags(columnText(statement.get(), 1));
        candidate.snippet = makeSnippet(columnText(statement.get(), 2), parsed.terms);
        return true;
    };

    // FORM 1 -- app@rev.  One named revision, returned as a one-element ranked
    // list when it exists and as an empty list when it does not.  Never as a
    // bare answer, and never as an error: "no such revision" is a result.
    if (parsed.hasExactRevision)
    {
        std::int64_t pf_resolved = 0;
        bool pf_found = false;
        if (!pf_searchRevision(parsed.exactApp, parsed.exactRev, pf_resolved, pf_found)) return false;
        if (!pf_found) return pf_Snapshot.pf_Commit(error);

        pf_CatalogCandidate candidate;
        candidate.app = parsed.exactApp;
        candidate.rev = pf_resolved;
        candidate.score = SCORE_EXACT_REVISION;
        candidate.matchKind = "exact_revision";
        if (!fillIdentity(candidate)) return false;
        candidates.push_back(candidate);
        return pf_Snapshot.pf_Commit(error);
    }

    // The tag filter, applied as a set of application ids carrying EVERY tag
    // named.  Two tags mean both, not either: a filter that widened as it is
    // narrowed would be the opposite of a filter.
    std::set<std::string> tagFiltered;
    if (!parsed.tags.empty())
    {
        Statement statement;
        std::string sql =
            "SELECT app_id FROM pf_tag WHERE tag IN (";
        for (std::size_t i = 0; i < parsed.tags.size(); ++i)
        {
            sql += (i == 0 ? "?" : ", ?");
        }
        sql += ") GROUP BY app_id HAVING COUNT(DISTINCT tag) = " +
               std::to_string(parsed.tags.size()) + ";";
        if (!prepare(m_Database, sql, statement, error)) return false;
        for (std::size_t i = 0; i < parsed.tags.size(); ++i)
        {
            bindText(statement.get(), static_cast<int>(i) + 1, parsed.tags[i]);
        }
        int tagRc = SQLITE_OK;
        while ((tagRc = sqlite3_step(statement.get())) == SQLITE_ROW)
        {
            tagFiltered.insert(columnText(statement.get(), 0));
        }
        if (tagRc != SQLITE_DONE)
        {
            error = "The catalog's tags could not be read to the end: " + sqliteMessage(m_Database);
            return false;
        }
        if (tagFiltered.empty()) return pf_Snapshot.pf_Commit(error);
    }

    // FORM 2 -- a single bare token that is exactly an application id, with no
    // tag filter beside it.  The newest revision, as a one-element list.
    if (parsed.tags.empty() && parsed.terms.size() == 1)
    {
        std::int64_t pf_resolved = 0;
        bool pf_found = false;
        if (!pf_searchRevision(parsed.terms[0], LatestRevision, pf_resolved, pf_found)) return false;
        if (pf_found)
        {
            pf_CatalogCandidate candidate;
            candidate.app = parsed.terms[0];
            candidate.rev = pf_resolved;
            candidate.score = SCORE_EXACT_APP;
            candidate.matchKind = "exact_app";
            if (!fillIdentity(candidate)) return false;
            candidates.push_back(candidate);
            return pf_Snapshot.pf_Commit(error);
        }
    }

    // FORM 3 -- tag filter with no text.  The newest revision of every
    // application carrying every named tag.
    if (parsed.terms.empty())
    {
        if (parsed.tags.empty()) return pf_Snapshot.pf_Commit(error);
        for (const std::string& app : tagFiltered)
        {
            std::int64_t pf_resolved = 0;
            bool pf_found = false;
            if (!pf_searchRevision(app, LatestRevision, pf_resolved, pf_found))
            {
                candidates.clear();
                return false;
            }
            if (!pf_found) continue;
            pf_CatalogCandidate candidate;
            candidate.app = app;
            candidate.rev = pf_resolved;
            candidate.score = SCORE_TAG;
            candidate.matchKind = "tag";
            if (!fillIdentity(candidate))
            {
                candidates.clear();
                return false;
            }
            candidates.push_back(candidate);
        }
        std::sort(candidates.begin(), candidates.end(), candidateLess);
        return pf_Snapshot.pf_Commit(error);
    }

    // FORM 4 -- full text over title, tags, and the document body, on whichever
    // of the two paths this SQLite build supports.  BOTH paths read
    // pf_revision_text, so they see the same rows and differ only in ranking.
    if (m_TextSearchMode == TextSearchMode::Fts5)
    {
        std::string match;
        for (const std::string& term : parsed.terms)
        {
            if (!match.empty()) match += " ";
            match += quoteFts5Term(term);
        }

        Statement statement;
        if (!prepare(
                m_Database,
                "SELECT t.app_id, t.rev, bm25(pf_revision_fts, 3.0, 2.0, 1.0)"
                "  FROM pf_revision_fts f"
                "  JOIN pf_revision_text t ON t.rowid = f.rowid"
                " WHERE pf_revision_fts MATCH ?;",
                statement,
                error))
        {
            return false;
        }
        bindText(statement.get(), 1, match);

        sqlite3_stmt* s = statement.get();
        int rc = SQLITE_OK;
        while ((rc = sqlite3_step(s)) == SQLITE_ROW)
        {
            pf_CatalogCandidate candidate;
            candidate.app = columnText(s, 0);
            candidate.rev = sqlite3_column_int64(s, 1);
            if (!tagFiltered.empty() && tagFiltered.count(candidate.app) == 0) continue;
            // bm25() is negative and more negative is a better match, so the
            // sign is flipped to keep "higher score is better" true of every
            // candidate this function returns, whatever produced it.
            candidate.score = -sqlite3_column_double(s, 2);
            candidate.matchKind = "text";
            if (!fillIdentity(candidate))
            {
                candidates.clear();
                return false;
            }
            candidates.push_back(candidate);
        }
        if (rc != SQLITE_DONE)
        {
            // A malformed MATCH expression is a bad query, not a broken store.
            error = "The search query could not be evaluated: " + sqliteMessage(m_Database);
            candidates.clear();
            return false;
        }
    }
    else
    {
        // The deterministic LIKE fallback.  Rows are read from the same table
        // and scored HERE rather than in SQL, so the ranking is one readable
        // rule instead of an expression assembled per query.
        Statement statement;
        if (!prepare(
                m_Database,
                "SELECT app_id, rev, title, tags, body FROM pf_revision_text"
                " ORDER BY app_id ASC, rev ASC;",
                statement,
                error))
        {
            return false;
        }

        sqlite3_stmt* s = statement.get();
        int rc = SQLITE_OK;
        while ((rc = sqlite3_step(s)) == SQLITE_ROW)
        {
            const std::string app = columnText(s, 0);
            if (!tagFiltered.empty() && tagFiltered.count(app) == 0) continue;

            const std::string title = columnText(s, 2);
            const std::string tagText = columnText(s, 3);
            const std::string body = columnText(s, 4);

            const std::string loweredTitle = toLowerAscii(title);
            const std::string loweredTags = toLowerAscii(tagText);
            const std::string loweredBody = toLowerAscii(body);

            double score = 0.0;
            std::size_t matchedTerms = 0;
            for (const std::string& term : parsed.terms)
            {
                const std::string needle = toLowerAscii(term);
                bool matched = false;
                if (loweredTitle.find(needle) != std::string::npos) { score += 3.0; matched = true; }
                if (loweredTags.find(needle) != std::string::npos) { score += 2.0; matched = true; }
                if (loweredBody.find(needle) != std::string::npos) { score += 1.0; matched = true; }
                if (matched) ++matchedTerms;
            }

            // Every term must appear somewhere, matching FTS5's implicit AND,
            // so the two paths agree on WHICH rows match even though they rank
            // them differently.
            if (matchedTerms != parsed.terms.size()) continue;

            pf_CatalogCandidate candidate;
            candidate.app = app;
            candidate.rev = sqlite3_column_int64(s, 1);
            candidate.title = title;
            candidate.tags = splitTags(tagText);
            candidate.snippet = makeSnippet(body, parsed.terms);
            candidate.score = score;
            candidate.matchKind = "text";
            candidates.push_back(candidate);
        }
        if (rc != SQLITE_DONE)
        {
            error = "The catalog could not be searched to the end: " + sqliteMessage(m_Database);
            candidates.clear();
            return false;
        }
    }

    std::sort(candidates.begin(), candidates.end(), candidateLess);
    return pf_Snapshot.pf_Commit(error);
}

// ---------------------------------------------------------------------------
// Export
// ---------------------------------------------------------------------------

bool pf_Catalog::exportRevision(
    const std::string& app,
    std::int64_t rev,
    const std::string& outDir,
    std::vector<std::string>& written,
    std::string& error) const
{
    written.clear();
    if (!isOpen())
    {
        error = "The catalog is not open.";
        return false;
    }

    std::vector<pf_CatalogSourceRecord> records;
    if (!sources(app, rev, records, error)) return false;
    if (records.empty())
    {
        error = "No stored sources for the requested revision of '" + app + "'.";
        return false;
    }

    std::error_code ec;
    if (outDir.empty() || outDir.find('\0') != std::string::npos)
    {
        error = "The export directory is not a valid path.";
        return false;
    }
    const std::filesystem::path exportRoot = std::filesystem::weakly_canonical(outDir, ec);
    if (ec || exportRoot.empty())
    {
        error = "The export directory could not be resolved: " + outDir;
        return false;
    }
    std::map<std::string, std::filesystem::path> exportTargets;
    std::set<std::filesystem::path> exportFiles;
    for (const pf_CatalogSourceRecord& sourceRecord : records)
    {
        if (!safeRelativePath(sourceRecord.relpath))
        {
            error = "A stored source path is not a safe relative path and was not written: " +
                    sourceRecord.relpath;
            return false;
        }
        const std::filesystem::path relativePath(sourceRecord.relpath);
        const std::filesystem::path exportTarget = exportRoot / relativePath;
        std::filesystem::path componentPath = exportRoot;
        for (const std::filesystem::path& component : relativePath)
        {
            componentPath /= component;
            ec.clear();
            const std::filesystem::file_status componentStatus =
                std::filesystem::symlink_status(componentPath, ec);
            if (ec && ec != std::errc::no_such_file_or_directory)
            {
                error = "An export path could not be inspected: " + componentPath.string();
                return false;
            }
            if (!ec && std::filesystem::exists(componentStatus))
            {
                const bool isLeaf = componentPath == exportTarget;
                if (std::filesystem::is_symlink(componentStatus) ||
                    (isLeaf && !std::filesystem::is_regular_file(componentStatus)) ||
                    (!isLeaf && !std::filesystem::is_directory(componentStatus)))
                {
                    error = "An export path is a link or has the wrong file type: " +
                            componentPath.string();
                    return false;
                }
                if (isLeaf)
                {
                    const std::uintmax_t linkCount =
                        std::filesystem::hard_link_count(componentPath, ec);
                    if (ec || linkCount != 1U)
                    {
                        error = "An export file has another owner or could not be inspected: " +
                                componentPath.string();
                        return false;
                    }
                }
            }
        }
        if (!exportFiles.insert(exportTarget).second)
        {
            error = "Stored source paths name the same export file: " + sourceRecord.relpath;
            return false;
        }
        exportTargets.emplace(sourceRecord.relpath, exportTarget);
    }
    for (const auto& item : exportTargets)
    {
        for (std::filesystem::path parentPath = item.second.parent_path();
             parentPath != exportRoot && !parentPath.empty(); parentPath = parentPath.parent_path())
        {
            if (exportFiles.count(parentPath) != 0U)
            {
                error = "An export file is also a source directory: " + parentPath.string();
                return false;
            }
        }
    }
    ec.clear();
    std::filesystem::create_directories(exportRoot, ec);
    if (ec && !std::filesystem::is_directory(exportRoot))
    {
        error = "The export directory could not be created: " + outDir + " (" + ec.message() + ")";
        return false;
    }

    for (const pf_CatalogSourceRecord& record : records)
    {
        if (!safeRelativePath(record.relpath))
        {
            error = "A stored source path is not a safe relative path and was not written: " +
                    record.relpath;
            return false;
        }

        const std::filesystem::path target = exportTargets.at(record.relpath);
        const std::filesystem::path parent = target.parent_path();
        if (!parent.empty())
        {
            std::filesystem::create_directories(parent, ec);
            if (ec && !std::filesystem::is_directory(parent))
            {
                error = "An export subdirectory could not be created: " + parent.string();
                return false;
            }
        }

        std::string writeError;
        const bool fileWritten =
            pf_WriteAtomicFile(target.string(), record.bytes, true, writeError);
        if (!fileWritten)
        {
            error = "An exported file could not be written: " + target.string() + ": " + writeError;
            return false;
        }

        written.push_back(target.string());
    }

    return true;
}
