//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_Catalog_Persistence_Tests.cpp -- the catalog's writes keep what it advertises: a stored revision is immutable even to INSERT OR REPLACE, a run or an
// event is checked against the application that holds its entry, and an occupied ordinal acknowledges only the same
// envelope.
//   pf_CatalogPersistence_Tests <immutability | ownership | events> <a catalog path>
#include "pf_Catalog.h"
#include <sqlite3.h>

#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
int pf_Failures = 0;

template <typename pf_Value>
void pf_Check(const std::string& pf_Name, const pf_Value& pf_Actual, const pf_Value& pf_Wanted)
{
    std::cout << pf_Name << " actual=" << std::boolalpha << pf_Actual
              << " expected=" << pf_Wanted << '\n';
    if (pf_Actual != pf_Wanted) ++pf_Failures;
}

void pf_Execute(sqlite3* pf_Database, const char* pf_Sql)
{
    if (sqlite3_exec(pf_Database, pf_Sql, nullptr, nullptr, nullptr) != SQLITE_OK)
        throw std::runtime_error(sqlite3_errmsg(pf_Database));
}

std::string pf_ReadText(sqlite3* pf_Database, const char* pf_Sql)
{
    sqlite3_stmt* pf_Statement = nullptr;
    if (sqlite3_prepare_v2(pf_Database, pf_Sql, -1, &pf_Statement, nullptr) != SQLITE_OK)
        throw std::runtime_error(sqlite3_errmsg(pf_Database));
    if (sqlite3_step(pf_Statement) != SQLITE_ROW)
    {
        sqlite3_finalize(pf_Statement);
        throw std::runtime_error("Expected one SQLite row.");
    }
    const unsigned char* pf_Text = sqlite3_column_text(pf_Statement, 0);
    const std::string pf_Result = pf_Text ? reinterpret_cast<const char*>(pf_Text) : "";
    sqlite3_finalize(pf_Statement);
    return pf_Result;
}

void pf_Seed(sqlite3* pf_Database)
{
    pf_Execute(pf_Database,
        "INSERT INTO pf_application(app_id) VALUES('app_a'),('app_b');"
        "INSERT INTO pf_revision(app_id,rev,parent_rev,content_hash,source_hash,canonical_doc)"
        " VALUES('app_a',1,NULL,'hash_a','source_a','old_a'),"
        "       ('app_b',1,NULL,'hash_b','source_b','old_b');"
        "INSERT INTO pf_source(app_id,rev,relpath,bytes,sha256,role)"
        " VALUES('app_a',1,'model.zpl','old_model','model_hash','resource');");
}

pf_CatalogRunRecord pf_Run()
{
    pf_CatalogRunRecord pf_Record;
    pf_Record.runId = "run_1";
    pf_Record.app = "app_a";
    pf_Record.rev = 1;
    pf_Record.contentHash = "hash_a";
    pf_Record.startedUtc = "2026-11-18T00:00:00Z";
    pf_Record.status = "running";
    return pf_Record;
}

pf_CatalogResultEvent pf_Event()
{
    pf_CatalogResultEvent pf_Record;
    pf_Record.runId = "run_1";
    pf_Record.app = "app_a";
    pf_Record.rev = 1;
    pf_Record.seq = 1;
    pf_Record.correlationId = "correlation_1";
    pf_Record.nodePath = "root";
    pf_Record.scope = "overall";
    pf_Record.label = "root_final";
    pf_Record.isFinal = true;
    pf_Record.isRoot = true;
    pf_Record.payload = "{\"objectiveValue\":5}";
    pf_Record.receivedUtc = "2026-11-18T00:00:01Z";
    return pf_Record;
}

void pf_Immutability(sqlite3* pf_Database)
{
    pf_Execute(pf_Database, "PRAGMA recursive_triggers=OFF;");
    pf_Check("replace_revision_rc", sqlite3_exec(pf_Database,
        "INSERT OR REPLACE INTO pf_revision(app_id,rev,content_hash,source_hash,canonical_doc)"
        " VALUES('app_a',1,'changed','changed','changed');", nullptr, nullptr, nullptr),
        SQLITE_CONSTRAINT);
    pf_Check("replace_source_rc", sqlite3_exec(pf_Database,
        "INSERT OR REPLACE INTO pf_source(app_id,rev,relpath,bytes,sha256,role)"
        " VALUES('app_a',1,'model.zpl','changed','changed','resource');", nullptr, nullptr, nullptr),
        SQLITE_CONSTRAINT);
    pf_Check("revision_bytes", pf_ReadText(pf_Database,
        "SELECT canonical_doc FROM pf_revision WHERE app_id='app_a' AND rev=1;"),
        std::string("old_a"));
    pf_Check("source_bytes", pf_ReadText(pf_Database,
        "SELECT bytes FROM pf_source WHERE app_id='app_a' AND rev=1 AND relpath='model.zpl';"),
        std::string("old_model"));
    pf_Check("append_revision_rc", sqlite3_exec(pf_Database,
        "INSERT INTO pf_revision(app_id,rev,parent_rev,content_hash,source_hash,canonical_doc)"
        " VALUES('app_a',2,1,'hash_a2','source_a2','new_a');", nullptr, nullptr, nullptr),
        SQLITE_OK);
    pf_Check("append_source_rc", sqlite3_exec(pf_Database,
        "INSERT INTO pf_source(app_id,rev,relpath,bytes,sha256,role)"
        " VALUES('app_a',2,'model.zpl','new_model','new_model_hash','resource');", nullptr, nullptr, nullptr),
        SQLITE_OK);
}

void pf_Ownership(pf_Catalog& pf_Store)
{
    std::string pf_Error;
    pf_CatalogRunRecord pf_Record = pf_Run();
    pf_Check("start_ok", pf_Store.recordRun(pf_Record, pf_Error), true);
    pf_CatalogResultEvent pf_Envelope = pf_Event();
    bool pf_Inserted = false;
    pf_Check("owned_event_ok", pf_Store.appendResultEvent(pf_Envelope, pf_Inserted, pf_Error), true);
    pf_Check("owned_event_inserted", pf_Inserted, true);

    pf_Record.correlationId = "correlation_1";
    pf_Record.resolvedDocSha256 = "resolved_hash";
    pf_Record.endedUtc = "2026-11-18T00:00:02Z";
    pf_Record.status = "completed";
    pf_Record.hasObjective = true;
    pf_Record.objective = 5.0;
    pf_Check("finish_ok", pf_Store.recordRun(pf_Record, pf_Error), true);

    pf_CatalogRunRecord pf_Changed = pf_Record;
    pf_Changed.app = "app_b";
    pf_Changed.contentHash = "hash_b";
    pf_Check("rebind_run_ok", pf_Store.recordRun(pf_Changed, pf_Error), false);
    pf_Changed = pf_Record;
    pf_Changed.runId = "wrong_hash";
    pf_Changed.contentHash = "not_hash_a";
    pf_Check("wrong_hash_run_ok", pf_Store.recordRun(pf_Changed, pf_Error), false);
    pf_Changed = pf_Record;
    pf_Changed.runId = "missing_revision";
    pf_Changed.rev = 99;
    pf_Check("missing_revision_run_ok", pf_Store.recordRun(pf_Changed, pf_Error), false);

    pf_Envelope.runId = "absent_run";
    pf_Check("orphan_event_ok", pf_Store.appendResultEvent(pf_Envelope, pf_Inserted, pf_Error), false);
    pf_Check("orphan_event_inserted", pf_Inserted, false);
    pf_Envelope = pf_Event();
    pf_Envelope.seq = 2;
    pf_Envelope.app = "app_b";
    pf_Check("wrong_owner_event_ok", pf_Store.appendResultEvent(pf_Envelope, pf_Inserted, pf_Error), false);
    pf_Check("wrong_owner_event_inserted", pf_Inserted, false);

    std::vector<pf_CatalogRunRecord> pf_Runs;
    pf_Check("runs_ok", pf_Store.runs("", "", "", pf_Runs, pf_Error), true);
    pf_Check("run_count", pf_Runs.size(), std::size_t(1));
    if (pf_Runs.size() == 1)
    {
        pf_Check("run_app", pf_Runs[0].app, std::string("app_a"));
        pf_Check("run_revision", pf_Runs[0].rev, std::int64_t(1));
        pf_Check("run_hash", pf_Runs[0].contentHash, std::string("hash_a"));
        pf_Check("run_correlation", pf_Runs[0].correlationId, std::string("correlation_1"));
        pf_Check("run_resolved_hash", pf_Runs[0].resolvedDocSha256, std::string("resolved_hash"));
        pf_Check("run_status", pf_Runs[0].status, std::string("completed"));
        pf_Check("run_objective", pf_Runs[0].objective, 5.0);
    }
}

void pf_EventReplay(pf_Catalog& pf_Store)
{
    std::string pf_Error;
    pf_CatalogRunRecord pf_Record = pf_Run();
    pf_Check("start_ok", pf_Store.recordRun(pf_Record, pf_Error), true);
    pf_CatalogResultEvent pf_Envelope = pf_Event();
    bool pf_Inserted = false;
    pf_Check("first_event_ok", pf_Store.appendResultEvent(pf_Envelope, pf_Inserted, pf_Error), true);
    pf_Check("first_event_inserted", pf_Inserted, true);
    pf_Envelope.receivedUtc = "2026-11-18T00:00:09Z";
    pf_Check("identical_replay_ok", pf_Store.appendResultEvent(pf_Envelope, pf_Inserted, pf_Error), true);
    pf_Check("identical_replay_inserted", pf_Inserted, false);
    pf_Envelope.payload = "{\"objectiveValue\":9}";
    pf_Check("changed_payload_ok", pf_Store.appendResultEvent(pf_Envelope, pf_Inserted, pf_Error), false);
    pf_Check("changed_payload_inserted", pf_Inserted, false);
    pf_Envelope = pf_Event();
    pf_Envelope.nodePath = "mid";
    pf_Check("changed_node_ok", pf_Store.appendResultEvent(pf_Envelope, pf_Inserted, pf_Error), false);
    pf_Check("changed_node_inserted", pf_Inserted, false);
    pf_Envelope = pf_Event();
    pf_Envelope.seq = 2;
    pf_Envelope.nodePath = "mid";
    pf_Envelope.scope = "node:mid";
    pf_Envelope.label = "intermediate_local";
    pf_Envelope.isRoot = false;
    pf_Envelope.isFinal = false;
    pf_Check("new_ordinal_ok", pf_Store.appendResultEvent(pf_Envelope, pf_Inserted, pf_Error), true);
    pf_Check("new_ordinal_inserted", pf_Inserted, true);
    std::vector<pf_CatalogResultEvent> pf_Events;
    std::vector<std::int64_t> pf_RowIds;
    pf_Check("events_ok", pf_Store.resultEvents("", "run_1", 0, pf_Events, pf_RowIds, pf_Error), true);
    pf_Check("event_count", pf_Events.size(), std::size_t(2));
    if (pf_Events.size() == 2)
        pf_Check("first_payload", pf_Events[0].payload, std::string("{\"objectiveValue\":5}"));
}
}

int main(int pf_ArgumentCount, char** pf_Arguments)
{
    if (pf_ArgumentCount != 3) return 2;
    const std::string pf_Mode = pf_Arguments[1];
    const std::filesystem::path pf_Path = pf_Arguments[2];
    if (std::filesystem::exists(pf_Path))
    {
        std::cerr << "Expected a disposable database path that does not exist.\n";
        return 2;
    }
    sqlite3* pf_Database = nullptr;
    int pf_ExitCode = 1;
    try
    {
        pf_Catalog pf_Store;
        std::string pf_Error;
        if (!pf_Store.open(pf_Path.string(), pf_Error)) throw std::runtime_error(pf_Error);
        if (sqlite3_open(pf_Path.string().c_str(), &pf_Database) != SQLITE_OK)
            throw std::runtime_error("Could not open the disposable SQLite database.");
        pf_Seed(pf_Database);
        if (pf_Mode == "immutability") pf_Immutability(pf_Database);
        else if (pf_Mode == "ownership") pf_Ownership(pf_Store);
        else if (pf_Mode == "events") pf_EventReplay(pf_Store);
        else throw std::runtime_error("Unknown test mode.");
        pf_ExitCode = pf_Failures == 0 ? 0 : 1;
    }
    catch (const std::exception& pf_Error)
    {
        std::cerr << pf_Error.what() << '\n';
    }
    if (pf_Database) sqlite3_close(pf_Database);
    std::error_code pf_RemoveError;
    std::filesystem::remove(pf_Path, pf_RemoveError);
    std::filesystem::remove(pf_Path.string() + "-wal", pf_RemoveError);
    std::filesystem::remove(pf_Path.string() + "-shm", pf_RemoveError);
    return pf_ExitCode;
}
