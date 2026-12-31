//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_CatalogMigrationFault.cpp -- a preloaded SQLite stand-in that fails a migration's statement on cue, for pf_CatalogMigration_Tests.py.
#include <sqlite3.h>
#include <dlfcn.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using pf_ExecFunction = int (*)(sqlite3*, const char*,
    int (*)(void*, int, char**, char**), void*, char**);

extern "C" int sqlite3_exec(sqlite3* pf_Database, const char* pf_Sql,
    int (*pf_Callback)(void*, int, char**, char**), void* pf_Argument, char** pf_Error)
{
    static const pf_ExecFunction pf_Next =
        reinterpret_cast<pf_ExecFunction>(dlsym(RTLD_NEXT, "sqlite3_exec"));
    if (!pf_Next)
    {
        std::fputs("pf_persistence_hook_unavailable=1\n", stderr);
        return SQLITE_ERROR;
    }
    const char* pf_Enabled = std::getenv("PF_TEST_CATALOG_MIGRATION_FULL");
    if (pf_Enabled && std::strcmp(pf_Enabled, "1") == 0 && pf_Sql &&
        std::strstr(pf_Sql, "ALTER TABLE pf_run ADD COLUMN exit_code "))
    {
        if (pf_Error) *pf_Error = sqlite3_mprintf("database or disk is full");
        std::fputs("pf_persistence_injected_full=1\n", stderr);
        return SQLITE_FULL;
    }
    return pf_Next(pf_Database, pf_Sql, pf_Callback, pf_Argument, pf_Error);
}
