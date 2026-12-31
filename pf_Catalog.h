//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// THE CATALOG.
//
// SQLite-backed persistence of problem documents as IMMUTABLE, CONTENT-HASHED,
// PARENT-LINKED revisions, with exact-ID, tag, and full-text retrieval that
// returns RANKED CANDIDATES.
//
// Three properties are the whole point of the file, and each is enforced by a
// mechanism rather than by convention:
//
//   IMMUTABILITY is enforced in SQL, not in C++.  INSERT guards reject an
//   existing immutable key, and UPDATE and DELETE guards RAISE(ABORT), so a revision
//   cannot be rewritten by this library, by a future library, or by a person
//   holding the file open in the sqlite3 shell.  A guard that lives only in
//   the accessor is a guard that the next accessor forgets.
//
//   THE CONTENT HASH IS THE CODEC'S.  content_hash is pf_Json::contentHash of
//   the canonical document -- SHA-256 over the codec's own deterministic
//   compact serialization -- and canonical_doc stores exactly the bytes that
//   were hashed.  The catalog does not canonicalize anything itself, so it
//   cannot drift from the form the rest of the system agrees on, and a hash
//   recomputed on any later build of the same codec reproduces.
//
//   RETRIEVAL NEVER PICKS SILENTLY.  search() always returns a ranked list.  A
//   unique high-confidence match comes back as a one-element list rather than
//   as a bare answer, because the difference between "one candidate" and "the
//   answer" is a presentation decision that belongs to the caller (the pf
//   CLI) and not to the store.
//
// NOT ON THE RUNTIME PATH.  Nothing here is linked into the five service
// executables or into pf_App.  The catalog is a library, a scripting tool, and
// a unit target.
//
// THE RUN TABLES.  pf_run and pf_result_event hold the runs and their result
// events.  Their columns only ever grow: NOTHING IS RENAMED, RETYPED OR
// DROPPED, and a database with fewer columns is migrated in place by ALTER
// TABLE at open() rather than by a rebuild.  See pf_CatalogRunRecord and
// pf_CatalogResultEvent below, and docs/design/run_policies_results_plane.md.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

struct sqlite3;

/** One stored file belonging to a revision: the document itself, or a resource it references. */
struct pf_CatalogSourceRecord
{
    std::string relpath;
    std::string bytes;
    std::string sha256;

    // "document" for the submitted problem document, "resource" for a file the
    // document references.  The distinction is what lets exportRevision() say
    // which of the files it wrote is the document.
    std::string role;
};

/** A revision row.  canonicalDoc is empty unless the record is read with content. */
struct pf_CatalogRevisionRecord
{
    std::string app;
    std::int64_t rev = 0;

    // parent_rev is NULL for the first revision of an application.  Absent and
    // zero are different facts, so the flag is carried rather than encoding
    // "no parent" as a reserved number.
    bool hasParent = false;
    std::int64_t parentRev = 0;

    std::string contentHash;
    std::string sourceHash;
    std::string schemaVersion;
    std::string author;
    std::string createdUtc;
    std::string validationStatus;
    std::string note;
    std::string canonicalDoc;
};

/** An application row, with the tags and the latest revision number joined in. */
struct pf_CatalogApplicationRecord
{
    std::string app;
    std::string title;
    std::string createdUtc;
    std::int64_t latestRev = 0;
    std::int64_t revisionCount = 0;
    std::vector<std::string> tags;
};

/** One ranked retrieval candidate.  Never a bare answer -- always an element of a list. */
struct pf_CatalogCandidate
{
    std::string app;
    std::int64_t rev = 0;
    std::string title;
    std::vector<std::string> tags;
    std::string snippet;
    double score = 0.0;

    // Which retrieval form produced this candidate.  A caller that needs to
    // know whether it is looking at an exact identity match or at a text hit
    // should not have to infer it from the score.
    std::string matchKind;
};

/** What ingest() decided, reported back rather than left to be re-derived. */
struct pf_CatalogIngestResult
{
    std::string app;
    std::int64_t rev = 0;
    bool hasParent = false;
    std::int64_t parentRev = 0;

    std::string contentHash;
    std::string sourceHash;
    std::string schemaVersion;

    // "valid", "valid_with_warnings", or "invalid".  The WHY is in the note,
    // which names the codec's diagnostic codes: a document refused by the
    // compatibility ratchet and one whose model file is not found are both
    // "invalid" here and are told apart by their codes, because collapsing
    // them into one word would lose the distinction that matters.
    std::string validationStatus;

    // Where the application id came from: "catalog.applicationId" or "filename".
    std::string appIdOrigin;

    std::vector<std::string> storedSources;

    // File-backed sources the document references that could NOT be read, and
    // so were not stored.  Reported as a LIST rather than a count, and rather
    // than only as a note, because a revision that is missing a model is one
    // nobody can re-solve and the caller has to be able to see which.
    //
    // Some fixtures in this tree name files the end-to-end harness STAGES at
    // run time (app/Pf_00N.zpl installed as app/Pf.zpl), so an offline ingest
    // of one of them legitimately reports the staged name here.
    std::vector<std::string> unresolvedSources;
};

struct pf_CatalogIngestOptions
{
    std::string author;
    std::string note;

    // Resolve and store the bytes behind every file-backed source.  Left on:
    // a revision whose referenced models are not stored is not a revision that
    // can be exported and re-solved, which is what the catalog is for.
    bool storeSources = true;
};

/**
 * One RUN: a single submit cycle with its own runId and correlation ID.
 *
 * THE PROVENANCE PAIR IS THE POINT OF THIS ROW.  A deployed submission does not
 * submit the stored bytes: `run.submit` rewrites the exported copy in the run
 * directory into the form the deployment resolved, so what actually reached
 * pf_App is not what the catalog holds.  The row therefore records BOTH -- the
 * STORED identity (app, rev, contentHash) and the sha256 of the RESOLVED
 * document that is actually submitted -- because a run whose provenance can
 * only be stated as one of the two is a run nobody can reproduce.
 *
 *   The catalog stores intent; the run directory holds the resolution.
 *
 * An UNDEPLOYED run submits the exported bytes unchanged, so the two hashes
 * describe the same document and resolvedDocSha256 is still recorded -- absent
 * would mean "not observed", and it is.
 */
struct pf_CatalogRunRecord
{
    std::string runId;
    std::string app;
    std::int64_t rev = 0;

    // Empty for a one-off run.submit.  A campaign is the activation of one
    // app@rev on one deployment, and runIndex is this run's ordinal inside it.
    std::string campaignId;
    std::int64_t runIndex = 0;

    std::string correlationId;

    // The stored identity: pf_revision.content_hash of the revision submitted.
    std::string contentHash;

    // The sha256 of the document bytes that were actually handed to pf_App.
    std::string resolvedDocSha256;

    std::string startedUtc;
    std::string endedUtc;
    std::string status;

    // hasObjective is carried rather than encoding "no objective" as 0.0: a
    // run that never produced one and a run that produced zero are different
    // facts, and a reader that cannot tell them apart has invented evidence.
    bool hasObjective = false;
    double objective = 0.0;

    std::int64_t exitCode = 0;

    // "carried" | "cold" | "" (not a scheduled run).  What the scheduler
    // DECIDED, recorded beside what happened, so a warm-start claim can be
    // checked against the constellation's own cacheHit evidence.
    std::string warmStart;

    std::string documentPath;
};

/**
 * One results ENVELOPE, persisted exactly once.
 *
 * INGESTION IS EXEC-BASED, and that is a measurement rather than a preference:
 * the conductor holds no DDS participant (the
 * status channel is silent on healthy paths, and TheServiceParticipant pins the
 * first InfoRepo endpoint for process life).  So the envelopes come from the
 * run directory's results-document set -- the documents the run itself wrote --
 * and not from a reader on the wire.
 *
 * THE LABEL IS NOT DECORATION.  Only the ROOT's "overall" envelope is the
 * campaign's answer.  Every non-root scope is a master reporting on its own
 * subtree, which is an INTERMEDIATE, LOCAL result -- a mid that answered first
 * is not the picture -- and a reader that treated one as the other would read a
 * subtree's optimum as the problem's.
 */
struct pf_CatalogResultEvent
{
    std::string runId;
    std::string app;
    std::int64_t rev = 0;

    // Ordinal within this run's ingested document set.  Deterministic: the same
    // document set re-ingested produces the same sequence, which is what makes
    // (correlationId, nodePath, seq) a dedupe key rather than a hope.
    std::int64_t seq = 0;

    std::string correlationId;
    std::string nodePath;
    std::string scope;

    // "root_final" | "intermediate_local".
    std::string label;

    bool isFinal = false;
    bool isRoot = false;

    // The envelope's CANONICAL BYTES, exactly as pf_Json serialized them.
    std::string payload;

    std::string receivedUtc;
};

/**
 * The catalog store.  One instance owns one open SQLite connection.
 *
 * Errors are reported the way the tree's other SQLite component reports them
 * (pf_RegistryQueryHandler): a bool return plus an out-parameter string, so a
 * caller gets the sqlite message rather than a category it has to map back.
 */
class pf_Catalog
{
public:
    /** Which text-retrieval implementation this connection resolved at open(). */
    enum class TextSearchMode
    {
        Fts5,
        Like
    };

    /** Passed as the revision number to address the newest revision of an application. */
    static constexpr std::int64_t LatestRevision = -1;

    pf_Catalog();
    ~pf_Catalog();

    pf_Catalog(const pf_Catalog&) = delete;
    pf_Catalog& operator=(const pf_Catalog&) = delete;

    /**
     * $PF_CATALOG_DB when it is set and non-empty, otherwise
     * $HOME/.plasticfog/catalog.sqlite.  Returns an empty string only when
     * neither is available, which open() reports as an error rather than
     * silently writing into the working directory.
     */
    static std::string defaultDatabasePath();

    /** Open (creating if needed) at an explicit path.  The schema is ensured here. */
    bool open(const std::string& databasePath, std::string& error);

    /** Open at defaultDatabasePath(), creating $HOME/.plasticfog with mode 0700. */
    bool open(std::string& error);

    void close();
    bool isOpen() const noexcept;

    const std::string& databasePath() const noexcept;

    /**
     * Which text path this connection QUERIES on.  Probed at open() by
     * attempting a temporary FTS5 virtual table: the answer is a property of
     * the linked SQLite build, so it is measured rather than assumed.
     *
     * Setting PF_CATALOG_TEXT_SEARCH=like forces the deterministic LIKE path
     * even where FTS5 exists.  That override is what lets BOTH paths be tested
     * on one machine: an SQLite that has FTS5 would otherwise leave the
     * fallback permanently unexercised, which is the state a fallback is in
     * when it stops working without anyone noticing.  The override changes
     * only how a query is answered -- see fts5IndexAvailable().
     */
    TextSearchMode textSearchMode() const noexcept;

    /**
     * Whether the FTS5 INDEX is maintained on this connection, which is the
     * probe result alone and is NOT affected by the query-path override.  A
     * connection forced onto the LIKE path still keeps the index current, so a
     * database written under the override is not left stale for the next
     * reader that uses FTS5.
     */
    bool fts5IndexAvailable() const noexcept;

    /** Human-readable form of textSearchMode(), for the tool's report line. */
    static const char* textSearchModeName(TextSearchMode mode) noexcept;

    /**
     * Read, canonicalize, hash, and append one problem document as a new
     * revision.  The application is the document's catalog.applicationId when
     * it carries one, and the file name stem otherwise; rev is the previous
     * revision plus one, or 1.
     *
     * A document that the codec REFUSES is still stored, and its
     * validationStatus says so.  That is deliberate: the compatibility ratchet
     * refuses valid documents this build cannot execute, and the canonical
     * bytes are populated regardless of the refusal, so a catalog that dropped
     * them would lose exactly the documents a later build exists to run.
     * A document whose JSON does not parse at all has no canonical form and is
     * NOT stored.
     */
    bool ingest(
        const std::string& problemJsonPath,
        pf_CatalogIngestResult& result,
        std::string& error);

    bool ingest(
        const std::string& problemJsonPath,
        const pf_CatalogIngestOptions& options,
        pf_CatalogIngestResult& result,
        std::string& error);

    /** Canonical bytes of one revision.  rev may be LatestRevision. */
    bool get(
        const std::string& app,
        std::int64_t rev,
        pf_CatalogRevisionRecord& record,
        std::string& error) const;

    /** Every application, ordered by app id. */
    bool list(std::vector<pf_CatalogApplicationRecord>& records, std::string& error) const;

    /** Every revision of one application, oldest first.  Metadata only. */
    bool revisions(
        const std::string& app,
        std::vector<pf_CatalogRevisionRecord>& records,
        std::string& error) const;

    /** Every stored file of one revision, ordered by relpath. */
    bool sources(
        const std::string& app,
        std::int64_t rev,
        std::vector<pf_CatalogSourceRecord>& records,
        std::string& error) const;

    /**
     * Ranked retrieval.  The query accepts, in this order of precedence:
     *
     *   app@rev        one named revision
     *   app            the newest revision of an exactly matching application
     *   tag:NAME       filter; combinable, and combinable with free text
     *   free text      matched over title, tags, and the canonical document
     *
     * Ordering is deterministic: score descending, then app id ascending, then
     * revision ascending.  The same query against the same database returns the
     * same list in the same order.
     */
    bool search(
        const std::string& query,
        std::vector<pf_CatalogCandidate>& candidates,
        std::string& error) const;

    /**
     * Write every stored file of one revision under outDir at its relative
     * path.  The problem document is written with the BYTES THAT WERE
     * SUBMITTED, so an export reproduces its input byte for byte rather than
     * reproducing a canonical restatement of it.
     */
    bool exportRevision(
        const std::string& app,
        std::int64_t rev,
        const std::string& outDir,
        std::vector<std::string>& written,
        std::string& error) const;

    //----------------------------------------------------------------------
    // RUNS AND RESULT EVENTS.
    //----------------------------------------------------------------------

    /**
     * Upsert one run row.  A run is written twice -- once when it starts and
     * once when it ends -- because a conductor that died mid-run would
     * otherwise leave no trace of the run at all, and "there is no row" and
     * "the row says it never finished" are different answers.
     */
    bool recordRun(const pf_CatalogRunRecord& record, std::string& error);

    /**
     * Runs, newest first.  An empty app and an empty runId mean "every run";
     * either one filters.  campaignId filters further when non-empty.
     */
    bool runs(
        const std::string& app,
        const std::string& runId,
        const std::string& campaignId,
        std::vector<pf_CatalogRunRecord>& records,
        std::string& error) const;

    /**
     * Append one envelope.  IDEMPOTENT: the unique index over
     * (run_id, correlation_id, node_path, seq) is what makes re-ingesting a
     * run's document set a no-op, so an ingest that is interrupted can simply
     * be run again.  'inserted' reports which happened -- a caller counting
     * envelopes must not count a duplicate that is correctly ignored.
     */
    bool appendResultEvent(
        const pf_CatalogResultEvent& event,
        bool& inserted,
        std::string& error);

    /**
     * Events in INGESTION ORDER (run, then seq), which is the order a follower
     * streamed them in and therefore the order an export replays them in.
     */
    bool resultEvents(
        const std::string& app,
        const std::string& runId,
        std::int64_t afterRowId,
        std::vector<pf_CatalogResultEvent>& events,
        std::vector<std::int64_t>& rowIds,
        std::string& error) const;

    /** The DDL this build creates, as one string.  Reported by the tool and pinned by the tests. */
    static std::string schemaDdl();

private:
    bool ensureSchema(std::string& error);
    bool resolveRevision(const std::string& app, std::int64_t rev, std::int64_t& resolved, std::string& error) const;

    sqlite3* m_Database = nullptr;
    std::string m_DatabasePath;
    TextSearchMode m_TextSearchMode = TextSearchMode::Like;
    bool m_Fts5IndexAvailable = false;
};
