//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
// Characterization tests for pf_ServicesRepo.
//
// Two properties of the class force the shape of these tests:
//
//   * the database path is the hardcoded relative name "pf_ServicesRepo.db",
//     resolved against the process working directory; and
//   * the constructor DELETES any existing database before recreating it.
//
// So every case runs in its own directory, and constructing a repository is
// itself a destructive act that has to be accounted for.

#include "pf_ServicesRepo.h"

#include <filesystem>
#include <iostream>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{

int g_checks = 0;
int g_failures = 0;

void check(bool condition, const std::string& name)
{
    ++g_checks;
    if (!condition)
    {
        ++g_failures;
        std::cerr << "FAIL: " << name << '\n';
    }
}

template <typename T, typename U>
void checkEqual(const T& actual, const U& expected, const std::string& name)
{
    ++g_checks;
    if (!(actual == static_cast<T>(expected)))
    {
        ++g_failures;
        std::cerr << "FAIL: " << name << " (expected " << expected
                  << ", got " << actual << ")\n";
    }
}

// The exact SQL the app publishes to the register service (App.cpp,
// ACE_TMAIN()).
std::string appQuery(const std::string& type, const std::string& limit)
{
    return "select * from PF_SERVICES where TYPE = '" + type + "' LIMIT " + limit + ";";
}

std::filesystem::path enterCaseDir(const std::filesystem::path& root, const char* name)
{
    const std::filesystem::path dir = root / name;
    std::filesystem::create_directories(dir);
    std::filesystem::current_path(dir);
    return dir;
}

} // namespace

int main()
{
    namespace fs = std::filesystem;

    const fs::path root = fs::temp_directory_path() / "pf_servicesrepo_tests";
    std::error_code cleanupError;
    fs::remove_all(root, cleanupError);
    fs::create_directories(root);

    //----------------------------------------------------------------------
    // Fresh create
    //----------------------------------------------------------------------
    {
        enterCaseDir(root, "fresh");
        check(!fs::exists("pf_ServicesRepo.db"), "no database before construction");
        {
            pf_ServicesRepo repo;
            check(fs::exists("pf_ServicesRepo.db"),
                  "the constructor creates pf_ServicesRepo.db in the working directory");
        }
        check(fs::exists("pf_ServicesRepo.db"),
              "the database survives destruction of the repository object");
    }

    //----------------------------------------------------------------------
    // The constructor deletes an existing database.
    //----------------------------------------------------------------------
    {
        enterCaseDir(root, "ctor_deletes");
        {
            pf_ServicesRepo repo;
            pf_Service service;
            service.setId(1025ULL);
            service.setType("O");
            repo.addService(&service);

            std::unordered_multimap<std::string, unsigned long long> found =
                repo.retrieveServices({appQuery("O", "1")}, {"ovr"});
            checkEqual(found.size(), 1U, "the service is present before reconstruction");
        }
        {
            // A second repository wipes the first one's contents.
            pf_ServicesRepo repo;
            std::unordered_multimap<std::string, unsigned long long> found =
                repo.retrieveServices({appQuery("O", "1")}, {"ovr"});
            checkEqual(found.size(), 0U,
                       "the constructor deletes the previous database (destructive, characterized)");
        }
    }

    //----------------------------------------------------------------------
    // addService and the app's real query shapes
    //----------------------------------------------------------------------
    {
        enterCaseDir(root, "add_and_query");
        pf_ServicesRepo repo;

        struct Row { unsigned long long id; const char* type; };
        const Row rows[] = {
            {1025ULL, "O"},   // overall problem
            {1038ULL, "R"},   // RMP
            {10058ULL, "S"},  // subproblem 1
            {10048ULL, "S"},  // subproblem 2
            {10038ULL, "S"},  // subproblem 3
        };
        for (const Row& row : rows)
        {
            pf_Service service;
            service.setId(row.id);
            service.setType(row.type);
            repo.addService(&service);
        }

        // Exactly the three queries App.cpp sends, in the same order.
        const std::vector<std::string> queries{
            appQuery("O", "1"), appQuery("R", "1"), appQuery("S", "3")};
        const std::vector<std::string> names{
            "My OverallProblem Service", "My RMP Service", "My Subprob Services"};

        std::unordered_multimap<std::string, unsigned long long> found =
            repo.retrieveServices(queries, names);

        checkEqual(found.count("My OverallProblem Service"), 1U,
                   "one overall-problem service is returned");
        checkEqual(found.count("My RMP Service"), 1U, "one RMP service is returned");
        checkEqual(found.count("My Subprob Services"), 3U,
                   "three subproblem services are returned");
        checkEqual(found.size(), 5U, "five services in total");

        const auto ovr = found.find("My OverallProblem Service");
        check(ovr != found.end() && ovr->second == 1025ULL,
              "the overall-problem service ID round-trips");

        // LIMIT is honoured: asking for 1 subproblem returns 1 of the 3.
        std::unordered_multimap<std::string, unsigned long long> limited =
            repo.retrieveServices({appQuery("S", "1")}, {"one sub"});
        checkEqual(limited.count("one sub"), 1U, "LIMIT 1 returns a single subproblem");

        // A type with no rows returns nothing rather than failing.
        std::unordered_multimap<std::string, unsigned long long> none =
            repo.retrieveServices({appQuery("Z", "1")}, {"absent"});
        checkEqual(none.size(), 0U, "an unmatched type returns an empty result");
    }

    //----------------------------------------------------------------------
    // A re-ADD of a held id REPLACES the row -- every column from the new ADD
    // -- and says so, rather than logging a duplicate, keeping the old row and
    // acknowledging nothing.
    //----------------------------------------------------------------------
    {
        enterCaseDir(root, "duplicate");
        pf_ServicesRepo repo;

        pf_Service first;
        first.setId(1038ULL);
        first.setType("R");
        first.setHost("old-host");
        first.setEndpoint("tcp://old-host:1");
        bool replaced = true;
        check(repo.addService(&first, &replaced) && !replaced,
              "a first ADD inserts the row and is not a replacement");

        // Same ID, different type and place: the new ADD replaces the row.
        pf_Service second;
        second.setId(1038ULL);
        second.setType("S");
        second.setHost("new-host");
        second.setEndpoint("tcp://new-host:2");
        replaced = false;
        check(repo.addService(&second, &replaced) && replaced,
              "a re-ADD of a held id is acknowledged as a replacement");

        std::unordered_multimap<std::string, unsigned long long> asRmp =
            repo.retrieveServices({appQuery("R", "5")}, {"rmp"});
        std::unordered_multimap<std::string, unsigned long long> asSub =
            repo.retrieveServices({appQuery("S", "5")}, {"sub"});
        checkEqual(asRmp.count("rmp"), 0U, "the old row is gone");
        checkEqual(asSub.count("sub"), 1U, "the replacement carries the new ADD's type");

        std::string host;
        std::string endpoint;
        sqlite3* database = nullptr;
        if (sqlite3_open("pf_ServicesRepo.db", &database) == SQLITE_OK)
        {
            sqlite3_stmt* statement = nullptr;
            if (sqlite3_prepare_v2(database,
                    "SELECT HOST, ENDPOINT FROM PF_SERVICES_V2 WHERE ID = 1038;", -1,
                    &statement, nullptr) == SQLITE_OK
                && sqlite3_step(statement) == SQLITE_ROW)
            {
                host = reinterpret_cast<const char*>(sqlite3_column_text(statement, 0));
                endpoint = reinterpret_cast<const char*>(sqlite3_column_text(statement, 1));
            }
            sqlite3_finalize(statement);
        }
        sqlite3_close(database);
        check(host == "new-host" && endpoint == "tcp://new-host:2",
              "the old row's host and endpoint are overwritten by the new ADD's");

        // An identical re-ADD -- a restart in place, or the answer to a
        // re-announcement request -- cannot be told from a true duplicate by
        // its content, so it replaces too: one row, acknowledged.
        replaced = false;
        check(repo.addService(&second, &replaced) && replaced,
              "an identical re-ADD is a replacement as well");
        asSub = repo.retrieveServices({appQuery("S", "5")}, {"sub"});
        checkEqual(asSub.count("sub"), 1U, "and leaves exactly one row");
    }

    //----------------------------------------------------------------------
    // Argument validation on retrieveServices.
    //----------------------------------------------------------------------
    {
        enterCaseDir(root, "validation");
        pf_ServicesRepo repo;

        pf_Service service;
        service.setId(1ULL);
        service.setType("G");
        repo.addService(&service);

        // Mismatched query/name counts are rejected outright.
        std::unordered_multimap<std::string, unsigned long long> mismatched =
            repo.retrieveServices({appQuery("G", "1"), appQuery("G", "1")}, {"only one"});
        checkEqual(mismatched.size(), 0U,
                   "mismatched query and name counts return an empty result");

        // A malformed query fails preparation and clears the whole result set,
        // including any rows already gathered from earlier queries.
        std::unordered_multimap<std::string, unsigned long long> malformed =
            repo.retrieveServices({appQuery("G", "1"), "this is not sql;"},
                                  {"good", "bad"});
        checkEqual(malformed.size(), 0U,
                   "one malformed query discards results from the valid queries too");

        // Empty input is a no-op, not an error.
        std::unordered_multimap<std::string, unsigned long long> empty =
            repo.retrieveServices({}, {});
        checkEqual(empty.size(), 0U, "empty query list returns an empty result");
    }

    //----------------------------------------------------------------------
    // The query text is executed verbatim, so anything valid against the
    // schema works -- including statements the app never sends. This is the
    // raw-SQL-over-the-wire surface recorded for the Track B/C owners.
    //----------------------------------------------------------------------
    {
        enterCaseDir(root, "raw_sql");
        pf_ServicesRepo repo;

        pf_Service service;
        service.setId(4242ULL);
        service.setType("R");
        repo.addService(&service);

        std::unordered_multimap<std::string, unsigned long long> arbitrary =
            repo.retrieveServices({"select ID, TYPE from PF_SERVICES order by ID desc;"},
                                  {"arbitrary"});
        checkEqual(arbitrary.count("arbitrary"), 1U,
                   "an arbitrary SELECT is executed verbatim (raw-SQL surface, characterized)");
    }

    //----------------------------------------------------------------------
    // A heartbeat that carries its service's ADD fields
    // recreates the row a restarted Register no longer holds; one that carries
    // only its id cannot, and refreshes nothing.
    //----------------------------------------------------------------------
    {
        enterCaseDir(root, "heartbeat_upsert");
        pf_ServicesRepo repo;

        pf_Service lost;
        lost.setId(10058ULL);
        lost.setType("S");
        repo.heartbeatService(&lost);

        pf_Service bare;
        bare.setId(10048ULL);
        repo.heartbeatService(&bare);

        std::unordered_multimap<std::string, unsigned long long> subs =
            repo.retrieveServices({appQuery("S", "5")}, {"sub"});
        checkEqual(subs.count("sub"), 1U,
                   "a heartbeat with the ADD's fields recreates the row it names");
        check(subs.find("sub") != subs.end() && subs.find("sub")->second == 10058ULL,
              "the recreated row is the heartbeat's own service (10058), not the id-only one");

        repo.heartbeatService(&lost);
        subs = repo.retrieveServices({appQuery("S", "5")}, {"sub"});
        checkEqual(subs.count("sub"), 1U, "a second heartbeat refreshes the held row, it adds none");
    }

    fs::current_path(fs::temp_directory_path());
    fs::remove_all(root, cleanupError);

    if (g_failures != 0)
    {
        std::cerr << "pf_ServicesRepo tests FAILED: " << g_failures
                  << " of " << g_checks << " checks\n";
        return 1;
    }
    std::cout << "pf_ServicesRepo tests passed (" << g_checks << " checks)\n";
    return 0;
}
