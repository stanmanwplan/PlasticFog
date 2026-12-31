//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_ServicesRepo.h"

#include "pf_Error.h"
#include "pf_RegistryQueryHandler.h"

#include <iostream>
#include <mutex>
#include <sstream>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

namespace
{
    constexpr const char* SERVICES_REPO_FILE = "pf_ServicesRepo.db";

    // Registration options beginning with "u_" are the wire's user-defined
    // extension namespace.  One of them is reserved: "u_capabilities" carries a
    // comma-separated capability token list into the CAPABILITIES column.  All
    // the others are persisted verbatim, with the prefix removed, into the
    // OPTIONS document column.
    constexpr const char* USER_OPTION_PREFIX = "u_";
    constexpr const char* CAPABILITIES_OPTION_NAME = "u_capabilities";

    const char* sqliteErrorMessage(sqlite3* database)
    {
        return database ? sqlite3_errmsg(database) : "SQLite did not provide an error message.";
    }

    // A statement on the repository waits up to this long for a lock another connection holds (a reader's shared lock
    // while this Register writes its schema, a writer's while it reads) before it reports the database busy.
    constexpr int REPOSITORY_BUSY_TIMEOUT_MS = 5000;

    // Every connection to the repository waits out another's lock for REPOSITORY_BUSY_TIMEOUT_MS; the process says so
    // once.
    void waitOutOtherLocks(sqlite3* database)
    {
        sqlite3_busy_timeout(database, REPOSITORY_BUSY_TIMEOUT_MS);
        static std::once_flag said;
        std::call_once(said, []()
        {
            std::ostringstream line;
            line << "PF_REGISTRY event=busy_timeout path=" << SERVICES_REPO_FILE << " ms=" << REPOSITORY_BUSY_TIMEOUT_MS
                 << "\n";
            std::cout << line.str();
            std::cout.flush();
        });
    }

    bool openRepository(sqlite3*& database, const char* purpose)
    {
        const int rc = sqlite3_open(SERVICES_REPO_FILE, &database);
        if (rc != SQLITE_OK)
        {
            const std::string sqliteMessage = sqliteErrorMessage(database);
            if (database)
            {
                sqlite3_close(database);
                database = nullptr;
            }
            PF_LOG_ERROR_NATIVE(
                pf_ErrorCategory::Persistence,
                pf_ErrorCodes::PersistenceOpenFailed,
                "path=" << SERVICES_REPO_FILE << "; purpose=" << purpose
                    << "; sqlite_return_code=" << rc
                    << "; sqlite_message=" << sqliteMessage,
                "The services repository database could not be opened.");
            return false;
        }
        waitOutOtherLocks(database);
        return true;
    }

    void closeRepository(sqlite3*& database)
    {
        if (database)
        {
            sqlite3_close(database);
            database = nullptr;
        }
    }

    void splitCapabilityList(const std::string& value, std::vector<std::string>& capabilities)
    {
        std::string token;
        for (std::size_t i = 0; i <= value.size(); ++i)
        {
            if (i == value.size() || value[i] == ',')
            {
                const std::size_t first = token.find_first_not_of(" \t");
                const std::size_t last = token.find_last_not_of(" \t");
                if (first != std::string::npos)
                {
                    capabilities.push_back(token.substr(first, last - first + 1));
                }
                token.clear();
            }
            else
            {
                token.push_back(value[i]);
            }
        }
    }

    pf_ServiceRecord makeServiceRecord(pf_Service& service)
    {
        pf_ServiceRecord record;
        record.id = service.getId();
        record.type = service.getType();
        record.name = service.getName();
        record.host = service.getHost();
        record.endpoint = service.getEndpoint();
        record.available = service.getAvailability();
        record.status = pf_RegistryQueryHandler::StatusRegistered;

        const std::string userOptionPrefix = USER_OPTION_PREFIX;
        for (const auto& serviceOption : service.getServiceOptions())
        {
            if (serviceOption.first == CAPABILITIES_OPTION_NAME)
            {
                splitCapabilityList(serviceOption.second, record.capabilities);
            }
            else if (serviceOption.first.compare(0, userOptionPrefix.size(), userOptionPrefix) == 0)
            {
                record.options[serviceOption.first.substr(userOptionPrefix.size())] =
                    serviceOption.second;
            }
        }

        return record;
    }
}

bool dbExists(const std::string& Filename)
{
    return access(Filename.c_str(), 0) == 0;
}

pf_ServicesRepo::pf_ServicesRepo()
{
    pf_RepositoryLockFd = ::open("pf_ServicesRepo.db.lock", O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (pf_RepositoryLockFd < 0 || ::flock(pf_RepositoryLockFd, LOCK_EX | LOCK_NB) != 0)
    {
        const int pf_LockError = errno;
        if (pf_RepositoryLockFd >= 0)
        {
            ::close(pf_RepositoryLockFd);
            pf_RepositoryLockFd = -1;
        }
        PF_LOG_ERROR_NATIVE(
            pf_ErrorCategory::Persistence,
            pf_ErrorCodes::PersistenceOpenFailed,
            "path=" << SERVICES_REPO_FILE << "; operation=claim_repository; reason="
                << ((pf_LockError == EWOULDBLOCK || pf_LockError == EAGAIN)
                        ? "repository_busy" : "repository_lock_failed")
                << "; errno=" << pf_LockError,
            "The Register could not acquire exclusive ownership of its services repository; it does not start.");
        return;
    }

    if (dbExists(SERVICES_REPO_FILE))
    {
        const int retCode = std::remove(SERVICES_REPO_FILE);
        if (retCode != 0)
        {
            PF_LOG_ERROR_NATIVE(
                pf_ErrorCategory::FileSystem,
                pf_ErrorCodes::FileDeleteFailed,
                "path=" << SERVICES_REPO_FILE << "; return_code=" << retCode,
                "The existing services repository database could not be deleted.");
            return;
        }
    }

    if (!openRepository(m_ServicesRepo, "creating the schema"))
    {
        return;
    }

#if Debug_Output >= 1
    fprintf(stdout, "Opened pf_ServicesRepo.db successfully\n");
#endif

    // The schema, the legacy migration, and the PF_SERVICES compatibility view
    // all live in pf_RegistryQueryHandler::ensureSchema().  The view is what
    // keeps the frozen client queries working against the widened table.
    std::string schemaError;
    if (!pf_RegistryQueryHandler::ensureSchema(m_ServicesRepo, schemaError))
    {
        PF_LOG_ERROR_NATIVE(
            pf_ErrorCategory::Persistence,
            pf_ErrorCodes::PersistenceWriteFailed,
            "path=" << SERVICES_REPO_FILE << "; detail=" << schemaError,
            "The services repository schema could not be created.");
        closeRepository(m_ServicesRepo);
        return;
    }

#if Debug_Output >= 1
    fprintf(stdout, "Table PF_SERVICES_V2 and view PF_SERVICES successfully created in pf_ServicesRepo.db\n");
#endif

    closeRepository(m_ServicesRepo);
    m_Ready = true;
}

pf_ServicesRepo::~pf_ServicesRepo()
{
    if (m_ServicesRepo)
    {
        sqlite3_close(m_ServicesRepo);
        m_ServicesRepo = nullptr;
    }
    if (pf_RepositoryLockFd >= 0)
    {
        ::close(pf_RepositoryLockFd);
        pf_RepositoryLockFd = -1;
    }
}

bool pf_ServicesRepo::addService(pf_Service* pfService_ptr, bool* replaced_ptr)
{
    if (replaced_ptr)
    {
        *replaced_ptr = false;
    }

    if (!pfService_ptr)
    {
        PF_LOG_ERROR(
            pf_ErrorCategory::Validation,
            pf_ErrorCodes::InvalidArgument,
            "Cannot add a null service to the services repository.");
        return false;
    }

    if (!openRepository(m_ServicesRepo, "adding a service"))
    {
        return false;
    }

    const unsigned long long serviceId = pfService_ptr->getId();
    std::string error;

    bool alreadyRegistered = false;
    if (!pf_RegistryQueryHandler::serviceExists(
            m_ServicesRepo, serviceId, alreadyRegistered, error))
    {
        closeRepository(m_ServicesRepo);
        return false;
    }

    const pf_ServiceRecord record = makeServiceRecord(*pfService_ptr);

    if (alreadyRegistered)
    {
        // The row is REPLACED by the new ADD and acknowledged
        // as a first ADD is (the caller adds replaced=1). replaceService()
        // logs its own structured diagnostic on failure.
        const bool replaced = pf_RegistryQueryHandler::replaceService(m_ServicesRepo, record, error);
        closeRepository(m_ServicesRepo);
        if (replaced && replaced_ptr)
        {
            *replaced_ptr = true;
        }
        return replaced;
    }

    // insertService() logs its own structured diagnostic on failure.
    const bool inserted = pf_RegistryQueryHandler::insertService(m_ServicesRepo, record, error);

    closeRepository(m_ServicesRepo);

    // The caller acknowledges the registration on this value, so it is
    // the INSERT's own answer and is returned after the database is closed --
    // the acknowledgement follows the committed row, never precedes it.
    return inserted;
}

void pf_ServicesRepo::modifyService(pf_Service* pfService_ptr)
{
    if (!pfService_ptr)
    {
        PF_LOG_ERROR(
            pf_ErrorCategory::Validation,
            pf_ErrorCodes::InvalidArgument,
            "Cannot update a null service in the services repository.");
        return;
    }

    if (!openRepository(m_ServicesRepo, "updating a service"))
    {
        return;
    }

    const pf_ServiceRecord record = makeServiceRecord(*pfService_ptr);
    std::string error;
    pf_RegistryQueryHandler::upsertService(m_ServicesRepo, record, error);

    closeRepository(m_ServicesRepo);
}

void pf_ServicesRepo::deleteService(pf_Service* pfService_ptr)
{
    if (!pfService_ptr)
    {
        PF_LOG_ERROR(
            pf_ErrorCategory::Validation,
            pf_ErrorCodes::InvalidArgument,
            "Cannot remove a null service from the services repository.");
        return;
    }

    deleteService(pfService_ptr->getId());
}

void pf_ServicesRepo::deleteService(unsigned long long serviceId)
{
    if (!openRepository(m_ServicesRepo, "removing a service"))
    {
        return;
    }

    std::string error;
    pf_RegistryQueryHandler::removeService(m_ServicesRepo, serviceId, error);

    closeRepository(m_ServicesRepo);
}

void pf_ServicesRepo::heartbeatService(unsigned long long serviceId)
{
    if (!openRepository(m_ServicesRepo, "recording a service heartbeat"))
    {
        return;
    }

    std::string error;
    pf_RegistryQueryHandler::heartbeat(m_ServicesRepo, serviceId, error);

    closeRepository(m_ServicesRepo);
}

void pf_ServicesRepo::heartbeatService(pf_Service* pfService_ptr)
{
    if (!pfService_ptr)
    {
        PF_LOG_ERROR(
            pf_ErrorCategory::Validation,
            pf_ErrorCodes::InvalidArgument,
            "Cannot record a heartbeat for a null service.");
        return;
    }

    if (!openRepository(m_ServicesRepo, "recording a service heartbeat"))
    {
        return;
    }

    // heartbeatUpsert() logs registry.row_recreated itself when it recreates.
    const pf_ServiceRecord record = makeServiceRecord(*pfService_ptr);
    bool recreated = false;
    std::string error;
    pf_RegistryQueryHandler::heartbeatUpsert(m_ServicesRepo, record, recreated, error);

    closeRepository(m_ServicesRepo);
}

void pf_ServicesRepo::setServiceStatus(unsigned long long serviceId, const std::string& status)
{
    if (!openRepository(m_ServicesRepo, "changing a service status"))
    {
        return;
    }

    std::string error;
    pf_RegistryQueryHandler::setStatus(m_ServicesRepo, serviceId, status, error);

    closeRepository(m_ServicesRepo);
}

std::unordered_multimap<std::string, unsigned long long> pf_ServicesRepo::retrieveServicesByQuery(
    vector<string> structuredQueries,
    vector<string> userDefinedNames)
{
    std::unordered_multimap<std::string, unsigned long long> retrievedServices;

    if (structuredQueries.size() != userDefinedNames.size())
    {
        PF_LOG_ERROR_NATIVE(
            pf_ErrorCategory::Validation,
            pf_ErrorCodes::InvalidData,
            "query_count=" << structuredQueries.size()
                << "; name_count=" << userDefinedNames.size(),
            "Each structured service query must have exactly one user-defined result name.");
        return retrievedServices;
    }

    if (structuredQueries.empty())
    {
        return retrievedServices;
    }

    if (!openRepository(m_ServicesRepo, "running a structured service query"))
    {
        return retrievedServices;
    }

    for (std::size_t i = 0; i < structuredQueries.size(); ++i)
    {
        std::vector<pf_ServiceRecord> records;
        std::string error;

        // A query that fails to parse or execute is skipped rather than
        // discarding the whole reply: the requester then sees that one name
        // resolved to nothing, which is a far more diagnosable outcome than an
        // empty reply, and the handler has already logged why.
        if (!pf_RegistryQueryHandler::handleQuery(
                m_ServicesRepo, structuredQueries[i], records, error))
        {
            continue;
        }

        for (const pf_ServiceRecord& record : records)
        {
            retrievedServices.insert({userDefinedNames[i], record.id});
        }
    }

    closeRepository(m_ServicesRepo);
    return retrievedServices;
}

std::unordered_multimap<std::string, unsigned long long> pf_ServicesRepo::retrieveServices(
    vector<string> sqlQueries,
    vector<string> userDefinedNames)
{
#if Debug_Output >= 1
    fprintf(stdout, "In pf_ServicesRepo::retrieveServices()\n");
#endif

    std::unordered_multimap<std::string, unsigned long long> retrievedServices;
    if (sqlQueries.size() != userDefinedNames.size())
    {
        PF_LOG_ERROR_NATIVE(
            pf_ErrorCategory::Validation,
            pf_ErrorCodes::InvalidData,
            "query_count=" << sqlQueries.size() << "; name_count=" << userDefinedNames.size(),
            "Each service lookup query must have exactly one user-defined result name.");
        return retrievedServices;
    }

    // read-only: whatever a statement of the request says, this connection cannot change the registry
    int rc = sqlite3_open_v2(SERVICES_REPO_FILE, &m_ServicesRepo, SQLITE_OPEN_READONLY, nullptr);
    if (rc != SQLITE_OK)
    {
        const std::string sqliteMessage = sqliteErrorMessage(m_ServicesRepo);
        if (m_ServicesRepo)
        {
            sqlite3_close(m_ServicesRepo);
            m_ServicesRepo = nullptr;
        }
        PF_LOG_ERROR_NATIVE(
            pf_ErrorCategory::Persistence,
            pf_ErrorCodes::PersistenceOpenFailed,
            "path=" << SERVICES_REPO_FILE << "; sqlite_return_code=" << rc
                << "; sqlite_message=" << sqliteMessage,
            "The services repository database could not be opened for retrieval.");
        return retrievedServices;
    }
    waitOutOtherLocks(m_ServicesRepo);

#if Debug_Output >= 1
    fprintf(stdout, "Opened pf_ServicesRepo.db successfully\n");
#endif

    for (unsigned int i = 0; i < sqlQueries.size(); ++i)
    {
        sqlite3_stmt* statement = nullptr;
        rc = sqlite3_prepare_v2(
            m_ServicesRepo,
            sqlQueries[i].c_str(),
            -1,
            &statement,
            nullptr);
        if (rc != SQLITE_OK)
        {
            PF_LOG_ERROR_NATIVE(
                pf_ErrorCategory::Persistence,
                pf_ErrorCodes::PersistenceQueryFailed,
                "query_index=" << i << "; sqlite_return_code=" << rc
                    << "; sqlite_message=" << sqliteErrorMessage(m_ServicesRepo),
                "A service repository query could not be prepared.");
            retrievedServices.clear();
            if (statement)
            {
                sqlite3_finalize(statement);
            }
            sqlite3_close(m_ServicesRepo);
            m_ServicesRepo = nullptr;
            return retrievedServices;
        }

        // A LOOKUP IS A READ. A statement that would write (or one that is empty: nothing to step) is refused here,
        // before its first step, and the request is answered with nothing.
        if (statement == nullptr || sqlite3_stmt_readonly(statement) == 0)
        {
            PF_LOG_ERROR_NATIVE(
                pf_ErrorCategory::Validation,
                pf_ErrorCodes::UnsupportedOperation,
                "query_index=" << i << "; statement=" << (statement == nullptr ? "empty" : "not_read_only"),
                "A raw service lookup may only read the registry; the statement was refused and nothing was run.");
            retrievedServices.clear();
            if (statement)
            {
                sqlite3_finalize(statement);
            }
            sqlite3_close(m_ServicesRepo);
            m_ServicesRepo = nullptr;
            return retrievedServices;
        }

        while ((rc = sqlite3_step(statement)) == SQLITE_ROW)
        {
            const char* id = reinterpret_cast<const char*>(sqlite3_column_text(statement, 0));
            if (!id)
            {
                PF_LOG_ERROR_NATIVE(
                    pf_ErrorCategory::Persistence,
                    pf_ErrorCodes::PersistenceQueryFailed,
                    "query_index=" << i,
                    "A service repository query returned a null service ID.");
                retrievedServices.clear();
                sqlite3_finalize(statement);
                sqlite3_close(m_ServicesRepo);
                m_ServicesRepo = nullptr;
                return retrievedServices;
            }

            errno = 0;
            char* end = nullptr;
            const unsigned long long serviceId = std::strtoull(id, &end, 10);
            if (errno == ERANGE || end == id || !end || *end != '\0')
            {
                PF_LOG_ERROR_NATIVE(
                    pf_ErrorCategory::Data,
                    pf_ErrorCodes::ParseFailed,
                    "query_index=" << i << "; service_id_text=" << id,
                    "A service repository query returned an invalid numeric service ID.");
                retrievedServices.clear();
                sqlite3_finalize(statement);
                sqlite3_close(m_ServicesRepo);
                m_ServicesRepo = nullptr;
                return retrievedServices;
            }
            retrievedServices.insert({userDefinedNames[i], serviceId});
        }

        if (rc != SQLITE_DONE)
        {
            PF_LOG_ERROR_NATIVE(
                pf_ErrorCategory::Persistence,
                pf_ErrorCodes::PersistenceQueryFailed,
                "query_index=" << i << "; sqlite_return_code=" << rc
                    << "; sqlite_message=" << sqliteErrorMessage(m_ServicesRepo),
                "A service repository query failed while reading results.");
            retrievedServices.clear();
            sqlite3_finalize(statement);
            sqlite3_close(m_ServicesRepo);
            m_ServicesRepo = nullptr;
            return retrievedServices;
        }
        sqlite3_finalize(statement);

#if Debug_Output >= 1
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cout);
            pf_record << "pf_ServicesRepo.db performed SQL query " << i << " successfully\n";
            std::cout << pf_record.str();
        }
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cout);
            pf_record << "sqlQueries[" << i << "] = " << sqlQueries[i];
            std::cout << pf_record.str();
        }
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cout);
            pf_record << "Size of retrievedServices = " << retrievedServices.size() << "\n";
            std::cout << pf_record.str();
        }
#endif
    }

    sqlite3_close(m_ServicesRepo);
    m_ServicesRepo = nullptr;
    return retrievedServices;
}
