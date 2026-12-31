//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
// Rules of the Register service, each a named test on the service's own
// functions:
//
//   raw_lookup       a raw-SQL lookup reads the registry and cannot change it
//   fresh_database   a repository that could not delete the database an
//                    earlier instance left is not ready, and a Register
//                    that is not ready does not start
//   reply_retry      a lookup reply leaves the outbox when its publish
//                    succeeded; a failed one is offered again
//   reader_lock      a registration waits out another connection's shared
//                    lock on the repository and commits its row
//   lookup_lock      a lookup waits out another connection's exclusive lock
//                    and finds its row; the process says once that it waits
//
// The database path is the relative name "pf_ServicesRepo.db", so every case
// runs in a directory of its own under the working directory.

#include "pf_Clock.h"
#include "pf_RegService_Commands_Listener.h"
#include "pf_ServicesRepo.h"
#include "tests/unit/pf_TestSleep.h"

#include <sqlite3.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace
{

int g_checks = 0;
int g_failures = 0;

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

std::filesystem::path enterCaseDir(const char* name)
{
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "pf_registerrules_tests" / name;
    std::error_code ignored;
    fs::remove_all(dir, ignored);
    fs::create_directories(dir);
    fs::current_path(dir);
    return dir;
}

std::string selectOfType(const std::string& type)
{
    return "select * from PF_SERVICES where TYPE = '" + type + "' LIMIT 8;";
}

std::size_t rowsOfType(pf_ServicesRepo& repo, const std::string& type)
{
    return repo.retrieveServices({selectOfType(type)}, {"rows"}).size();
}

void addRow(pf_ServicesRepo& repo, unsigned long long id, const char* type)
{
    pf_Service service;
    service.setId(id);
    service.setType(type);
    repo.addService(&service);
}

//---------------------------------------------------------------------------
// A RAW LOOKUP READS THE REGISTRY AND CANNOT CHANGE IT.
//---------------------------------------------------------------------------
void caseRawLookup()
{
    enterCaseDir("raw_lookup");
    pf_ServicesRepo repo;
    addRow(repo, 1038ULL, "R");
    addRow(repo, 10058ULL, "S");
    addRow(repo, 10048ULL, "S");
    check(rowsOfType(repo, "S") == 2U && rowsOfType(repo, "R") == 1U,
          "three services registered: a raw SELECT finds two of type S and one of type R");

    const char* const writes[] = {
        "delete from PF_SERVICES_V2;",
        "update PF_SERVICES_V2 set TYPE = 'X';",
        "drop view PF_SERVICES;",
        "drop table PF_SERVICES_V2;",
        "create table PF_PLANTED (ID integer);",
        "insert into PF_SERVICES_V2 (ID, TYPE) values (4242, 'S');",
        "vacuum;",
        "pragma user_version = 7;",
    };
    for (const char* const statement : writes)
    {
        const std::unordered_multimap<std::string, unsigned long long> answer =
            repo.retrieveServices({statement}, {"planted"});
        check(answer.empty(), std::string("a statement that is not a read answers nothing: ") + statement);
        check(rowsOfType(repo, "S") == 2U && rowsOfType(repo, "R") == 1U,
              std::string("and the registry holds the rows it held: ") + statement);
    }
    check(repo.retrieveServices({"select name from sqlite_master where name = 'PF_PLANTED';"}, {"planted"}).empty(),
          "a lookup of a table's name answers nothing: a name is not read as an id, whether or not the table exists");

    // A request of two statements, the second a write: the whole request answers nothing, and nothing is written.
    const std::unordered_multimap<std::string, unsigned long long> mixed =
        repo.retrieveServices({selectOfType("S"), "delete from PF_SERVICES_V2;"}, {"subs", "planted"});
    check(mixed.empty(), "a request whose second statement is a write answers nothing at all");
    check(rowsOfType(repo, "S") == 2U, "and the registry still holds its two services of type S");

    // The lookups the product's own senders make still answer.
    const std::unordered_multimap<std::string, unsigned long long> found =
        repo.retrieveServices({selectOfType("R"), selectOfType("S")}, {"rmp", "subs"});
    check(found.count("rmp") == 1U && found.count("subs") == 2U, "a request of two SELECTs is answered as before");

    // An ADD after the lookups still lands: the read-only connection is the lookup's alone.
    addRow(repo, 10038ULL, "S");
    check(rowsOfType(repo, "S") == 3U, "a registration after a lookup is written as before");
}

//---------------------------------------------------------------------------
// A REGISTER NEEDS ITS OWN NEW DATABASE.
//---------------------------------------------------------------------------
void caseFreshDatabase()
{
    namespace fs = std::filesystem;

    enterCaseDir("fresh_database_new");
    {
        pf_ServicesRepo repo;
        check(repo.ready(), "no database before it: the repository is ready");
        addRow(repo, 1038ULL, "R");
    }
    {
        pf_ServicesRepo again;
        check(again.ready(), "an earlier instance's database, deleted and created anew: ready");
        check(rowsOfType(again, "R") == 0U, "and it holds none of the earlier instance's rows");
    }

    // The name is taken by something that cannot be deleted (a directory that is not empty): the constructor's
    // delete fails, and the file by that name is not this instance's database.
    enterCaseDir("fresh_database_kept");
    fs::create_directories("pf_ServicesRepo.db");
    { std::ofstream inside("pf_ServicesRepo.db/kept"); inside << "x"; }
    {
        pf_ServicesRepo repo;
        check(fs::exists("pf_ServicesRepo.db/kept"), "the old entry could not be deleted (it is still there)");
        check(!repo.ready(), "the repository is NOT ready: it has no database of its own");
    }
}

//---------------------------------------------------------------------------
// A REGISTRATION WAITS OUT ANOTHER CONNECTION'S LOCK. A second connection
// reads the repository and holds its shared lock for a second; the
// registration meanwhile waits the lock out and commits its row. Both sides
// are shown to have run: the reading connection held the lock, and the
// write took the second.
//---------------------------------------------------------------------------
void caseReaderLock()
{
    enterCaseDir("reader_lock");
    pf_ServicesRepo repo;
    check(repo.ready(), "the repository is ready");
    sqlite3* reader = nullptr;
    const bool opened = sqlite3_open_v2("pf_ServicesRepo.db", &reader, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK;
    check(opened, "a second connection opens the repository to read");
    const bool locked = opened
        && sqlite3_exec(reader, "BEGIN; SELECT count(*) FROM sqlite_master;", nullptr, nullptr, nullptr) == SQLITE_OK;
    check(locked, "and holds its shared lock (a read transaction)");
    std::atomic<bool> released(false);
    std::thread releaser([reader, &released]() {
        pf_TestSleepFor(std::chrono::milliseconds(1000));
        released = sqlite3_exec(reader, "COMMIT;", nullptr, nullptr, nullptr) == SQLITE_OK;
    });
    const auto started = pf_RawClock::now();
    pf_Service service;
    service.setId(1038ULL);
    service.setType("R");
    const bool added = repo.addService(&service);
    const long long tookMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(pf_RawClock::now() - started).count();
    releaser.join();
    sqlite3_close(reader);
    std::cout << "      added=" << (added ? 1 : 0) << " after " << tookMs << " ms; the reader released its lock: "
              << (released ? 1 : 0) << "\n";
    check(released, "the reader held the lock for its second and released it");
    check(added && tookMs >= 900, "the registration waited the lock out and committed its row");
    check(rowsOfType(repo, "R") == 1U, "the row is in the repository");
}

//---------------------------------------------------------------------------
// A LOOKUP REPLY LEAVES WHEN ITS PUBLISH SUCCEEDED.
//---------------------------------------------------------------------------
void caseReplyRetry()
{
    typedef std::pair<unsigned long long, int> Sent;   // recipient, reply
    std::vector<Sent> sent;
    std::vector<std::pair<unsigned long long, unsigned> > abandoned;
    const auto abandon = [&](unsigned long long recipient, unsigned attempts)
    {
        abandoned.push_back(std::make_pair(recipient, attempts));
    };

    // One reply whose first publish fails.
    {
        pf_ReplyOutbox<int> outbox;
        outbox.add(700ULL, 1);
        int calls = 0;
        const auto failsOnce = [&](unsigned long long recipient, int& reply) -> bool
        {
            ++calls;
            if (calls == 1) return false;
            sent.push_back(Sent(recipient, reply));
            return true;
        };
        const std::size_t first = outbox.drain(failsOnce, abandon);
        check(first == 0U && outbox.held() == 1U, "a reply whose publish failed is still held: it was not discarded");
        const std::size_t second = outbox.drain(failsOnce, abandon);
        check(second == 1U && outbox.held() == 0U && sent.size() == 1U && sent[0] == Sent(700ULL, 1),
              "the next pass offers it again, and it leaves when its publish succeeds");
        check(abandoned.empty(), "nothing was given up");
    }

    // The order of one recipient's replies, and other recipients not held up.
    {
        sent.clear();
        pf_ReplyOutbox<int> outbox;
        outbox.add(700ULL, 1);
        outbox.add(700ULL, 2);
        outbox.add(800ULL, 3);
        bool refuse700 = true;
        const auto publish = [&](unsigned long long recipient, int& reply) -> bool
        {
            if (recipient == 700ULL && refuse700) return false;
            sent.push_back(Sent(recipient, reply));
            return true;
        };
        outbox.drain(publish, abandon);
        check(sent.size() == 1U && sent[0] == Sent(800ULL, 3) && outbox.held() == 2U,
              "a failed reply holds back the later reply to the SAME recipient and not the reply to another");
        refuse700 = false;
        outbox.drain(publish, abandon);
        check(sent.size() == 3U && sent[1] == Sent(700ULL, 1) && sent[2] == Sent(700ULL, 2) && outbox.held() == 0U,
              "the recipient's replies then leave in the order they were queued");
    }

    // A reply that never leaves is given up after its attempts, once, by name.
    {
        abandoned.clear();
        pf_ReplyOutbox<int> outbox;
        outbox.add(900ULL, 9);
        unsigned offered = 0U;
        const auto never = [&](unsigned long long, int&) -> bool { ++offered; return false; };
        for (unsigned pass = 0U; pass < PF_LOOKUP_REPLY_ATTEMPTS + 3U; ++pass) outbox.drain(never, abandon);
        check(offered == PF_LOOKUP_REPLY_ATTEMPTS, "a reply that never leaves is offered PF_LOOKUP_REPLY_ATTEMPTS times");
        check(abandoned.size() == 1U && abandoned[0].first == 900ULL && abandoned[0].second == PF_LOOKUP_REPLY_ATTEMPTS,
              "then it is given up once, naming its recipient and its attempts");
        check(outbox.held() == 0U, "and it is held no longer");
    }

    // A reply the outbox owns (the service's replies are owned pointers).
    {
        pf_ReplyOutbox<std::unique_ptr<int> > outbox;
        outbox.add(700ULL, std::unique_ptr<int>(new int(5)));
        int seen = 0;
        outbox.drain([&](unsigned long long, std::unique_ptr<int>& reply) -> bool { seen = *reply; return true; }, abandon);
        check(seen == 5 && outbox.held() == 0U, "an owned reply is published from the outbox and released when it left");
    }
}

//---------------------------------------------------------------------------
// A LOOKUP WAITS OUT A WRITER'S LOCK, AND THE PROCESS SAYS ONCE THAT ITS CONNECTIONS WAIT. Another connection holds
// the repository's exclusive lock for a second; the read-only lookup asks for the one row of type R during it and
// returns that row once the lock is released, after the second. The process's stream holds exactly one record of the
// wait it sets on every connection (both connections set it).
//---------------------------------------------------------------------------
void caseLookupLock()
{
    enterCaseDir("lookup_lock");
    std::ostringstream stream;
    std::streambuf* const shown = std::cout.rdbuf(stream.rdbuf());
    pf_ServicesRepo repo;
    const bool ready = repo.ready();
    addRow(repo, 1038ULL, "R");
    sqlite3* writer = nullptr;
    const bool opened = sqlite3_open("pf_ServicesRepo.db", &writer) == SQLITE_OK;
    const bool locked = opened && sqlite3_exec(writer, "BEGIN EXCLUSIVE;", nullptr, nullptr, nullptr) == SQLITE_OK;
    std::atomic<bool> released(false);
    std::thread releaser([writer, locked, &released]() {
        pf_TestSleepFor(std::chrono::milliseconds(1000));
        released = locked && sqlite3_exec(writer, "COMMIT;", nullptr, nullptr, nullptr) == SQLITE_OK;
    });
    const auto started = pf_RawClock::now();
    const std::size_t found = rowsOfType(repo, "R");
    const long long tookMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(pf_RawClock::now() - started).count();
    releaser.join();
    if (writer) sqlite3_close(writer);
    std::cout.rdbuf(shown);
    std::size_t said = 0U;
    std::istringstream lines(stream.str());
    for (std::string line; std::getline(lines, line);)
    {
        if (line == "PF_REGISTRY event=busy_timeout path=pf_ServicesRepo.db ms=5000") ++said;
    }
    std::cout << "      found=" << found << " after " << tookMs << " ms; the writer released its lock: "
              << (released ? 1 : 0) << "; busy_timeout records: " << said << "\n";
    check(ready && opened && locked, "the repository is ready and a second connection holds its exclusive lock");
    check(released, "the writer held the lock for its second and released it");
    check(found == 1U && tookMs >= 900, "the lookup waited the lock out and found its row");
    check(said == 1U, "the process said exactly once that its connections wait out another's lock");
}

} // namespace

int main(int argc, char* argv[])
{
    const std::string which = (argc > 1) ? argv[1] : "all";
    const std::filesystem::path started = std::filesystem::current_path();
    bool known = false;
    if (which == "all" || which == "raw_lookup") { caseRawLookup(); known = true; }
    if (which == "all" || which == "fresh_database") { caseFreshDatabase(); known = true; }
    if (which == "all" || which == "reply_retry") { caseReplyRetry(); known = true; }
    if (which == "all" || which == "reader_lock") { caseReaderLock(); known = true; }
    if (which == "lookup_lock") { caseLookupLock(); known = true; }
    std::error_code ignored;
    std::filesystem::current_path(started, ignored);
    if (!known)
    {
        std::cout << "unknown case '" << which << "'\n";
        return 2;
    }
    std::cout << g_checks << " checks, " << g_failures << " failed\n";
    return g_failures == 0 ? 0 : 1;
}
