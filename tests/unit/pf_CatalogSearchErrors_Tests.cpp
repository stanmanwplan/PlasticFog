//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_CatalogSearchErrors_Tests.cpp -- catalog search reports a SQLite failure as a failure, never as an empty or partial answer: prepare and step
// faults injected at each statement of the search (the calls wrapped at link time) on a real catalog.
#include "pf_Catalog.h"
#include <sqlite3.h>

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
#include <unistd.h>

namespace
{
enum class pf_FaultKind { pf_None, pf_Prepare, pf_Step };
pf_FaultKind pf_faultKind = pf_FaultKind::pf_None;
std::string pf_queryNeedle;
int pf_countdown = 0;
int pf_faults = 0;
int pf_faultCode = SQLITE_OK;

bool pf_shouldFail(const char* pf_sql, pf_FaultKind pf_kind)
{
    return pf_faultKind == pf_kind && pf_sql &&
        std::strstr(pf_sql, pf_queryNeedle.c_str()) && --pf_countdown == 0;
}

int pf_denyQuery(void*, int, const char*, const char*, const char*, const char*)
{
    return SQLITE_DENY;
}

int pf_interruptQuery(void*)
{
    return 1;
}

void pf_require(bool pf_condition, const std::string& pf_message)
{
    if (!pf_condition) throw std::runtime_error(pf_message);
}

void pf_sql(sqlite3* pf_database, const char* pf_text)
{
    char* pf_error = nullptr;
    const int pf_rc = sqlite3_exec(pf_database, pf_text, nullptr, nullptr, &pf_error);
    const std::string pf_message = pf_error ? pf_error : "";
    sqlite3_free(pf_error);
    pf_require(pf_rc == SQLITE_OK, pf_message);
}

bool pf_check(
    pf_Catalog& pf_catalog, const std::string& pf_label, const std::string& pf_query,
    pf_FaultKind pf_kind, const std::string& pf_needle, int pf_at,
    bool pf_expectedSuccess, std::size_t pf_expectedCount)
{
    pf_faultKind = pf_kind;
    pf_queryNeedle = pf_needle;
    pf_countdown = pf_at;
    pf_faults = 0;
    pf_faultCode = SQLITE_OK;
    std::vector<pf_CatalogCandidate> pf_candidates(1);
    std::string pf_error;
    const bool pf_success = pf_catalog.search(pf_query, pf_candidates, pf_error);
    pf_faultKind = pf_FaultKind::pf_None;
    const bool pf_expectedError = !pf_expectedSuccess;
    const int pf_expectedFaults = pf_kind == pf_FaultKind::pf_None ? 0 : 1;
    const int pf_expectedCode = pf_kind == pf_FaultKind::pf_None ? SQLITE_OK :
        pf_kind == pf_FaultKind::pf_Prepare ? SQLITE_AUTH : SQLITE_INTERRUPT;
    bool pf_valid = pf_success == pf_expectedSuccess &&
        pf_candidates.size() == pf_expectedCount &&
        !pf_error.empty() == pf_expectedError &&
        pf_faults == pf_expectedFaults && pf_faultCode == pf_expectedCode;
    if (pf_expectedSuccess && pf_expectedCount > 0)
    {
        for (const auto& pf_candidate : pf_candidates)
        {
            pf_valid = pf_valid && pf_candidate.rev == 1 &&
                !pf_candidate.title.empty() && pf_candidate.tags.size() == 1 &&
                pf_candidate.tags[0] == "common" && !pf_candidate.snippet.empty();
        }
    }
    std::cout << pf_label << " ok=" << (pf_success ? 1 : 0)
              << " count=" << pf_candidates.size()
              << " error=" << (!pf_error.empty() ? 1 : 0)
              << " faults=" << pf_faults << " sqlite=" << pf_faultCode << '\n';
    return pf_valid;
}
}

extern "C" int __real_sqlite3_prepare_v2(
    sqlite3*, const char*, int, sqlite3_stmt**, const char**);
extern "C" int __real_sqlite3_step(sqlite3_stmt*);

extern "C" int __wrap_sqlite3_prepare_v2(
    sqlite3* pf_database, const char* pf_sqlText, int pf_bytes,
    sqlite3_stmt** pf_statement, const char** pf_tail)
{
    if (!pf_shouldFail(pf_sqlText, pf_FaultKind::pf_Prepare))
    {
        return __real_sqlite3_prepare_v2(
            pf_database, pf_sqlText, pf_bytes, pf_statement, pf_tail);
    }
    ++pf_faults;
    sqlite3_set_authorizer(pf_database, pf_denyQuery, nullptr);
    const int pf_rc = __real_sqlite3_prepare_v2(
        pf_database, pf_sqlText, pf_bytes, pf_statement, pf_tail);
    sqlite3_set_authorizer(pf_database, nullptr, nullptr);
    pf_faultCode = pf_rc;
    return pf_rc;
}

extern "C" int __wrap_sqlite3_step(sqlite3_stmt* pf_statement)
{
    if (!pf_shouldFail(sqlite3_sql(pf_statement), pf_FaultKind::pf_Step))
    {
        return __real_sqlite3_step(pf_statement);
    }
    ++pf_faults;
    sqlite3* pf_database = sqlite3_db_handle(pf_statement);
    sqlite3_progress_handler(pf_database, 1, pf_interruptQuery, nullptr);
    const int pf_rc = __real_sqlite3_step(pf_statement);
    sqlite3_progress_handler(pf_database, 0, nullptr, nullptr);
    pf_faultCode = pf_rc;
    return pf_rc;
}

int main()
{
    const auto pf_directory = std::filesystem::temp_directory_path() /
        ("pf_catalog_search_" + std::to_string(::getpid()));
    const auto pf_path = pf_directory / "catalog.sqlite";
    std::filesystem::remove_all(pf_directory);
    bool pf_ok = true;
    try
    {
        ::setenv("PF_CATALOG_TEXT_SEARCH", "like", 1);
        pf_Catalog pf_catalog;
        std::string pf_error;
        pf_require(pf_catalog.open(pf_path.string(), pf_error), pf_error);
        sqlite3* pf_database = nullptr;
        pf_require(sqlite3_open(pf_path.c_str(), &pf_database) == SQLITE_OK,
                   "fixture_open=0");
        pf_sql(pf_database,
            "INSERT INTO pf_application(app_id) VALUES('app_a'),('app_b');"
            "INSERT INTO pf_revision(app_id,rev,content_hash,source_hash,canonical_doc)"
            " VALUES('app_a',1,'h','s','{}'),('app_b',1,'h','s','{}');"
            "INSERT INTO pf_tag(app_id,tag) VALUES('app_a','common'),('app_b','common');"
            "INSERT INTO pf_revision_text(app_id,rev,title,tags,body)"
            " VALUES('app_a',1,'Alpha','common','needle'),"
            "       ('app_b',1,'Beta','common','needle');");
        if (pf_catalog.fts5IndexAvailable())
        {
            pf_sql(pf_database,
                "INSERT INTO pf_revision_fts(pf_revision_fts) VALUES('rebuild');");
        }
        sqlite3_close(pf_database);
        const std::string pf_revision = "FROM pf_revision WHERE";
        const std::string pf_identity = "SELECT title, tags, body FROM pf_revision_text";
        for (const auto pf_kind : {pf_FaultKind::pf_Prepare, pf_FaultKind::pf_Step})
        {
            const std::string pf_prefix = pf_kind == pf_FaultKind::pf_Prepare ? "prepare_" : "step_";
            pf_ok = pf_check(pf_catalog, pf_prefix + "exact", "app_a@1", pf_kind,
                pf_revision, 1, false, 0) && pf_ok;
            pf_ok = pf_check(pf_catalog, pf_prefix + "latest", "app_a", pf_kind,
                pf_revision, 1, false, 0) && pf_ok;
            pf_ok = pf_check(pf_catalog, pf_prefix + "tags_revision", "tag:common", pf_kind,
                pf_revision, 2, false, 0) && pf_ok;
            pf_ok = pf_check(pf_catalog, pf_prefix + "exact_identity", "app_a@1", pf_kind,
                pf_identity, 1, false, 0) && pf_ok;
            pf_ok = pf_check(pf_catalog, pf_prefix + "latest_identity", "app_a", pf_kind,
                pf_identity, 1, false, 0) && pf_ok;
            pf_ok = pf_check(pf_catalog, pf_prefix + "tags_identity", "tag:common", pf_kind,
                pf_identity, 2, false, 0) && pf_ok;
        }
        pf_ok = pf_check(pf_catalog, "absent", "app_a@2", pf_FaultKind::pf_None,
            "", 0, true, 0) && pf_ok;
        pf_ok = pf_check(pf_catalog, "present", "app_a@1", pf_FaultKind::pf_None,
            "", 0, true, 1) && pf_ok;
        pf_ok = pf_check(pf_catalog, "latest", "app_a", pf_FaultKind::pf_None,
            "", 0, true, 1) && pf_ok;
        pf_ok = pf_check(pf_catalog, "tags", "tag:common", pf_FaultKind::pf_None,
            "", 0, true, 2) && pf_ok;
        pf_ok = pf_check(pf_catalog, "like", "needle", pf_FaultKind::pf_None,
            "", 0, true, 2) && pf_ok;
        const bool pf_hasFts = pf_catalog.fts5IndexAvailable();
        pf_catalog.close();
        if (pf_hasFts)
        {
            ::unsetenv("PF_CATALOG_TEXT_SEARCH");
            pf_require(pf_catalog.open(pf_path.string(), pf_error), pf_error);
            pf_ok = pf_check(pf_catalog, "fts_identity", "needle", pf_FaultKind::pf_Prepare,
                pf_identity, 2, false, 0) && pf_ok;
            pf_ok = pf_check(pf_catalog, "fts", "needle", pf_FaultKind::pf_None,
                "", 0, true, 2) && pf_ok;
        }
    }
    catch (const std::exception& pf_exception)
    {
        std::cerr << pf_exception.what() << '\n';
        pf_ok = false;
    }
    std::filesystem::remove_all(pf_directory);
    return pf_ok ? 0 : 1;
}
