//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_CatalogSnapshot_Tests.cpp -- a catalog list or tag search reads one snapshot: a revision committed between its statements never mixes into
// its answer (a commit interleaved at a wrapped step).
//   pf_CatalogSnapshot_Tests <list | search> <a catalog path>
#include "pf_Catalog.h"
#include <sqlite3.h>

#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
sqlite3* pf_Writer = nullptr;
std::string pf_PauseQuery;
bool pf_Armed = false;
int pf_Writes = 0;
int pf_WriteResult = -1;
int pf_Failures = 0;

void pf_Execute(sqlite3* pf_Database, const char* pf_Sql)
{
    if (sqlite3_exec(pf_Database, pf_Sql, nullptr, nullptr, nullptr) != SQLITE_OK)
        throw std::runtime_error(sqlite3_errmsg(pf_Database));
}

template <typename pf_Value>
void pf_Check(const char* pf_Name, const pf_Value& pf_Actual, const pf_Value& pf_Wanted)
{
    std::cout << pf_Name << " actual=" << pf_Actual << " expected=" << pf_Wanted << '\n';
    if (pf_Actual != pf_Wanted) ++pf_Failures;
}

void pf_WriteNextRevision()
{
    ++pf_Writes;
    pf_WriteResult = sqlite3_exec(pf_Writer,
        "BEGIN IMMEDIATE;"
        "UPDATE pf_application SET title='new_title' WHERE app_id='app_a';"
        "INSERT INTO pf_revision(app_id,rev,parent_rev,content_hash,source_hash,canonical_doc)"
        " VALUES('app_a',2,1,'hash_2','source_2','doc_2');"
        "DELETE FROM pf_tag WHERE app_id='app_a';"
        "INSERT INTO pf_tag(app_id,tag) VALUES('app_a','new_tag');"
        "INSERT INTO pf_revision_text(app_id,rev,title,tags,body)"
        " VALUES('app_a',2,'new_title','new_tag','body_2');"
        "COMMIT;", nullptr, nullptr, nullptr);
}

void pf_Seed()
{
    pf_Execute(pf_Writer,
        "PRAGMA journal_mode=WAL;"
        "INSERT INTO pf_application(app_id,title) VALUES('app_a','old_title');"
        "INSERT INTO pf_revision(app_id,rev,content_hash,source_hash,canonical_doc)"
        " VALUES('app_a',1,'hash_1','source_1','doc_1');"
        "INSERT INTO pf_tag(app_id,tag) VALUES('app_a','old_tag');"
        "INSERT INTO pf_revision_text(app_id,rev,title,tags,body)"
        " VALUES('app_a',1,'old_title','old_tag','body_1');");
}

void pf_CheckList(pf_Catalog& pf_Store)
{
    pf_PauseQuery = "SELECT a.app_id, a.title, a.created_utc,";
    pf_Armed = true;
    std::string pf_Error;
    std::vector<pf_CatalogApplicationRecord> pf_Applications;
    pf_Check("list_ok", pf_Store.list(pf_Applications, pf_Error), true);
    pf_Check("application_count", pf_Applications.size(), std::size_t(1));
    if (pf_Applications.size() == 1)
    {
        pf_Check("snapshot_revision", pf_Applications[0].latestRev, std::int64_t(1));
        pf_Check("snapshot_title", pf_Applications[0].title, std::string("old_title"));
        pf_Check("snapshot_tag_count", pf_Applications[0].tags.size(), std::size_t(1));
        if (pf_Applications[0].tags.size() == 1)
            pf_Check("snapshot_tag", pf_Applications[0].tags[0], std::string("old_tag"));
    }
    pf_Check("next_list_ok", pf_Store.list(pf_Applications, pf_Error), true);
    if (pf_Applications.size() == 1)
    {
        pf_Check("next_revision", pf_Applications[0].latestRev, std::int64_t(2));
        pf_Check("next_title", pf_Applications[0].title, std::string("new_title"));
        if (pf_Applications[0].tags.size() == 1)
            pf_Check("next_tag", pf_Applications[0].tags[0], std::string("new_tag"));
    }
}

void pf_CheckSearch(pf_Catalog& pf_Store)
{
    pf_PauseQuery = "SELECT app_id FROM pf_tag WHERE tag IN (";
    pf_Armed = true;
    std::string pf_Error;
    std::vector<pf_CatalogCandidate> pf_Candidates;
    pf_Check("search_ok", pf_Store.search("tag:old_tag", pf_Candidates, pf_Error), true);
    pf_Check("candidate_count", pf_Candidates.size(), std::size_t(1));
    if (pf_Candidates.size() == 1)
    {
        pf_Check("snapshot_revision", pf_Candidates[0].rev, std::int64_t(1));
        pf_Check("snapshot_title", pf_Candidates[0].title, std::string("old_title"));
        pf_Check("snapshot_tag_count", pf_Candidates[0].tags.size(), std::size_t(1));
        if (pf_Candidates[0].tags.size() == 1)
            pf_Check("snapshot_tag", pf_Candidates[0].tags[0], std::string("old_tag"));
    }
    pf_Check("next_old_search_ok", pf_Store.search("tag:old_tag", pf_Candidates, pf_Error), true);
    pf_Check("next_old_count", pf_Candidates.size(), std::size_t(0));
    pf_Check("next_new_search_ok", pf_Store.search("tag:new_tag", pf_Candidates, pf_Error), true);
    pf_Check("next_new_count", pf_Candidates.size(), std::size_t(1));
    if (pf_Candidates.size() == 1)
        pf_Check("next_revision", pf_Candidates[0].rev, std::int64_t(2));
}
}

extern "C" int __real_sqlite3_step(sqlite3_stmt*);
extern "C" int __wrap_sqlite3_step(sqlite3_stmt* pf_Statement)
{
    const int pf_Result = __real_sqlite3_step(pf_Statement);
    const char* pf_Sql = sqlite3_sql(pf_Statement);
    if (pf_Armed && pf_Result == SQLITE_DONE && pf_Sql != nullptr &&
        std::string(pf_Sql).find(pf_PauseQuery) != std::string::npos)
    {
        pf_Armed = false;
        pf_WriteNextRevision();
    }
    return pf_Result;
}

int main(int pf_ArgumentCount, char** pf_Arguments)
{
    if (pf_ArgumentCount != 3) return 2;
    const std::string pf_Mode = pf_Arguments[1];
    const std::filesystem::path pf_Path = pf_Arguments[2];
    if (std::filesystem::exists(pf_Path)) return 2;
    int pf_ExitCode = 1;
    try
    {
        pf_Catalog pf_Store;
        std::string pf_Error;
        if (!pf_Store.open(pf_Path.string(), pf_Error)) throw std::runtime_error(pf_Error);
        if (sqlite3_open(pf_Path.string().c_str(), &pf_Writer) != SQLITE_OK)
            throw std::runtime_error("Could not open the writer connection.");
        pf_Seed();
        if (pf_Mode == "list") pf_CheckList(pf_Store);
        else if (pf_Mode == "search") pf_CheckSearch(pf_Store);
        else throw std::runtime_error("Unknown snapshot test mode.");
        pf_Check("writer_commits", pf_Writes, 1);
        pf_Check("writer_result", pf_WriteResult, SQLITE_OK);
        pf_ExitCode = pf_Failures == 0 ? 0 : 1;
    }
    catch (const std::exception& pf_Error)
    {
        std::cerr << pf_Error.what() << '\n';
    }
    if (pf_Writer) sqlite3_close(pf_Writer);
    std::error_code pf_RemoveError;
    std::filesystem::remove(pf_Path, pf_RemoveError);
    std::filesystem::remove(pf_Path.string() + "-wal", pf_RemoveError);
    std::filesystem::remove(pf_Path.string() + "-shm", pf_RemoveError);
    return pf_ExitCode;
}
