//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_RegistryQueryHandler.h"

#include "pf_Error.h"
#include "pf_Heartbeat.h"     // the heartbeat/window check
#include "pf_Json.h"
#include "pf_ProblemInput.h"   // kMaxServiceId, the one spelling of the bound
#include <sqlite3.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <mutex>
#include <sstream>

namespace
{
    /**
     * Scope guard for a prepared statement.  Every mutation path below has
     * several early returns; finalizing by hand at each one is how statement
     * leaks get introduced during later edits.
     */
    class PreparedStatement
    {
    public:
        PreparedStatement() = default;

        PreparedStatement(const PreparedStatement&) = delete;
        PreparedStatement& operator=(const PreparedStatement&) = delete;

        ~PreparedStatement()
        {
            if (m_Statement)
            {
                sqlite3_finalize(m_Statement);
            }
        }

        sqlite3_stmt** address()
        {
            return &m_Statement;
        }

        sqlite3_stmt* get() const
        {
            return m_Statement;
        }

    private:
        sqlite3_stmt* m_Statement = nullptr;
    };

    const char* sqliteErrorMessage(sqlite3* database)
    {
        return database ? sqlite3_errmsg(database) : "SQLite did not provide an error message.";
    }

    std::string columnText(sqlite3_stmt* statement, int column)
    {
        const unsigned char* text = sqlite3_column_text(statement, column);
        return text ? reinterpret_cast<const char*>(text) : std::string();
    }

    /**
     * Read a CAPABILITIES cell.  A cell that is not a JSON array of strings is
     * treated as "no capabilities" rather than failing the whole query: one
     * damaged row must not make the registry unqueryable.
     */
    void readCapabilities(const std::string& json, std::vector<std::string>& capabilities)
    {
        pf_JsonValue document;
        if (!pf_Json::parse(json, document) || !document.isArray())
        {
            return;
        }
        for (const pf_JsonValue& entry : document.asArray())
        {
            std::string capability;
            if (entry.tryGetString(capability))
            {
                capabilities.push_back(capability);
            }
        }
    }

    /** Read an OPTIONS cell, with the same tolerance as readCapabilities(). */
    void readOptions(const std::string& json, std::map<std::string, std::string>& options)
    {
        pf_JsonValue document;
        if (!pf_Json::parse(json, document) || !document.isObject())
        {
            return;
        }
        for (const auto& member : document.asObject())
        {
            std::string value;
            if (member.second.tryGetString(value))
            {
                options[member.first] = value;
            }
        }
    }

    bool checkDatabase(sqlite3* database, std::string& error)
    {
        if (database)
        {
            return true;
        }
        error = "No database connection was supplied to the registry handler.";
        PF_LOG_ERROR(
            pf_ErrorCategory::Persistence,
            pf_ErrorCodes::PersistenceOpenFailed,
            "The registry handler was called without an open database connection.");
        return false;
    }

    /** Execute a parameterless data-definition statement. */
    bool execDdl(sqlite3* database, const char* sql, std::string& error)
    {
        char* sqliteError = nullptr;
        const int rc = sqlite3_exec(database, sql, nullptr, nullptr, &sqliteError);
        if (rc != SQLITE_OK)
        {
            error = sqliteError ? sqliteError : sqliteErrorMessage(database);
            PF_LOG_ERROR_NATIVE(
                pf_ErrorCategory::Persistence,
                pf_ErrorCodes::PersistenceWriteFailed,
                "sqlite_return_code=" << rc << "; sqlite_message=" << error,
                "A registry schema statement could not be executed.");
            sqlite3_free(sqliteError);
            return false;
        }
        sqlite3_free(sqliteError);
        return true;
    }

    /**
     * Run a statement that yields at most one row and report whether it did.
     * Used for the schema probes, which must not reference a table that may
     * not exist -- SQLite resolves table names when a statement is prepared,
     * not when its WHERE clause is evaluated.
     */
    bool probe(sqlite3* database, const char* sql, bool& found, std::string& error)
    {
        PreparedStatement statement;
        if (sqlite3_prepare_v2(database, sql, -1, statement.address(), nullptr) != SQLITE_OK)
        {
            error = sqliteErrorMessage(database);
            PF_LOG_ERROR_NATIVE(
                pf_ErrorCategory::Persistence,
                pf_ErrorCodes::PersistenceQueryFailed,
                "sqlite_message=" << error,
                "A registry schema probe could not be prepared.");
            return false;
        }

        const int rc = sqlite3_step(statement.get());
        if (rc == SQLITE_ROW)
        {
            found = true;
            return true;
        }
        if (rc == SQLITE_DONE)
        {
            found = false;
            return true;
        }

        error = sqliteErrorMessage(database);
        PF_LOG_ERROR_NATIVE(
            pf_ErrorCategory::Persistence,
            pf_ErrorCodes::PersistenceQueryFailed,
            "sqlite_return_code=" << rc << "; sqlite_message=" << error,
            "A registry schema probe failed while reading its result.");
        return false;
    }

    /** Shared field validation for the insert and upsert paths. */
    bool validateRecord(const pf_ServiceRecord& record, std::string& error)
    {
        if (record.id == 0ULL)
        {
            error = "a service registration requires a non-zero ID";
            PF_LOG_ERROR(
                pf_ErrorCategory::Validation,
                pf_ErrorCodes::InvalidData,
                "A service registration supplied no service ID.");
            return false;
        }

        if (!pf_RegistryQueryHandler::isRepresentableId(record.id))
        {
            error = "service ID " + std::to_string(record.id)
                + " exceeds the largest value the registry can store (2^63-1)";
            PF_LOG_ERROR_NATIVE(
                pf_ErrorCategory::Validation,
                pf_ErrorCodes::InvalidData,
                "service_id=" << record.id,
                "A service ID is too large to be stored without corruption.");
            return false;
        }

        if (!pf_RegistryQueryHandler::isValidTypeCode(record.type))
        {
            error = "invalid service type code '" + record.type + "'";
            PF_LOG_ERROR_CONTEXT(
                pf_ErrorCategory::Validation,
                pf_ErrorCodes::InvalidData,
                PF_ERROR_CONTEXT().detail("service_id", std::to_string(record.id)),
                "A service registration supplied an invalid type code.");
            return false;
        }

        for (const std::string& capability : record.capabilities)
        {
            if (!pf_RegistryQueryHandler::isValidCapabilityToken(capability))
            {
                error = "invalid capability token '" + capability + "'";
                PF_LOG_ERROR_CONTEXT(
                    pf_ErrorCategory::Validation,
                    pf_ErrorCodes::InvalidData,
                    PF_ERROR_CONTEXT().detail("service_id", std::to_string(record.id)),
                    "A service registration supplied an invalid capability token.");
                return false;
            }
        }

        for (const auto& option : record.options)
        {
            if (!pf_RegistryQueryHandler::isValidOptionName(option.first))
            {
                error = "invalid user-defined option name '" + option.first + "'";
                PF_LOG_ERROR_CONTEXT(
                    pf_ErrorCategory::Validation,
                    pf_ErrorCodes::InvalidData,
                    PF_ERROR_CONTEXT().detail("service_id", std::to_string(record.id)),
                    "A service registration supplied an invalid user-defined option name.");
                return false;
            }
            if (option.second.size() > pf_RegistryQueryHandler::MaxOptionValueBytes)
            {
                error = "user-defined option '" + option.first + "' exceeds "
                    + std::to_string(pf_RegistryQueryHandler::MaxOptionValueBytes) + " bytes";
                PF_LOG_ERROR_CONTEXT(
                    pf_ErrorCategory::Validation,
                    pf_ErrorCodes::InvalidData,
                    PF_ERROR_CONTEXT().detail("service_id", std::to_string(record.id)),
                    "A user-defined service option value was too large to store.");
                return false;
            }
        }

        return true;
    }

    /**
     * Bind the eight caller-supplied columns shared by the insert and upsert
     * statements.  The two timestamps and the initial status are supplied by
     * SQLite itself so that every row is stamped from one clock.
     */
    bool bindRecord(
        sqlite3* database,
        sqlite3_stmt* statement,
        const pf_ServiceRecord& record,
        const std::string& capabilitiesJson,
        const std::string& optionsJson,
        std::string& error)
    {
        const int rc =
            sqlite3_bind_int64(statement, 1, static_cast<sqlite3_int64>(record.id))
            | sqlite3_bind_text(statement, 2, record.type.c_str(), -1, SQLITE_TRANSIENT)
            | sqlite3_bind_text(statement, 3, record.name.c_str(), -1, SQLITE_TRANSIENT)
            | sqlite3_bind_text(statement, 4, record.host.c_str(), -1, SQLITE_TRANSIENT)
            | sqlite3_bind_text(statement, 5, record.endpoint.c_str(), -1, SQLITE_TRANSIENT)
            | sqlite3_bind_int(statement, 6, record.available ? 1 : 0)
            | sqlite3_bind_text(statement, 7, capabilitiesJson.c_str(), -1, SQLITE_TRANSIENT)
            | sqlite3_bind_text(statement, 8, optionsJson.c_str(), -1, SQLITE_TRANSIENT);

        if (rc != SQLITE_OK)
        {
            error = sqliteErrorMessage(database);
            PF_LOG_ERROR_NATIVE(
                pf_ErrorCategory::Persistence,
                pf_ErrorCodes::PersistenceWriteFailed,
                "service_id=" << record.id << "; sqlite_message=" << error,
                "A service registration value could not be bound to its statement.");
            return false;
        }
        return true;
    }

    /** Prepare, bind a single ID, step to completion, and report row count. */
    bool executeByIdStatement(
        sqlite3* database,
        const char* sql,
        unsigned long long id,
        int& changedRows,
        std::string& error)
    {
        changedRows = 0;

        if (!pf_RegistryQueryHandler::isRepresentableId(id))
        {
            error = "service ID " + std::to_string(id)
                + " exceeds the largest value the registry can store (2^63-1)";
            PF_LOG_ERROR_NATIVE(
                pf_ErrorCategory::Validation,
                pf_ErrorCodes::InvalidData,
                "service_id=" << id,
                "A service ID is too large to address a registry row.");
            return false;
        }

        PreparedStatement statement;
        if (sqlite3_prepare_v2(database, sql, -1, statement.address(), nullptr) != SQLITE_OK)
        {
            error = sqliteErrorMessage(database);
            PF_LOG_ERROR_NATIVE(
                pf_ErrorCategory::Persistence,
                pf_ErrorCodes::PersistenceQueryFailed,
                "service_id=" << id << "; sqlite_message=" << error,
                "A registry mutation statement could not be prepared.");
            return false;
        }

        if (sqlite3_bind_int64(statement.get(), 1, static_cast<sqlite3_int64>(id)) != SQLITE_OK)
        {
            error = sqliteErrorMessage(database);
            PF_LOG_ERROR_NATIVE(
                pf_ErrorCategory::Persistence,
                pf_ErrorCodes::PersistenceWriteFailed,
                "service_id=" << id << "; sqlite_message=" << error,
                "A service ID could not be bound to a registry mutation statement.");
            return false;
        }

        const int rc = sqlite3_step(statement.get());
        if (rc != SQLITE_DONE)
        {
            error = sqliteErrorMessage(database);
            PF_LOG_ERROR_NATIVE(
                pf_ErrorCategory::Persistence,
                pf_ErrorCodes::PersistenceWriteFailed,
                "service_id=" << id << "; sqlite_return_code=" << rc
                    << "; sqlite_message=" << error,
                "A registry mutation statement failed to execute.");
            return false;
        }

        changedRows = sqlite3_changes(database);
        return true;
    }
}

// ---------- validation ----------

bool pf_RegistryQueryHandler::isValidTypeCode(const std::string& type)
{
    if (type.empty() || type.size() > 16U)
    {
        return false;
    }
    return std::all_of(type.begin(), type.end(), [](unsigned char character) {
        return (std::isalnum(character) != 0) || character == '_';
    });
}

bool pf_RegistryQueryHandler::isValidCapabilityToken(const std::string& capability)
{
    if (capability.empty() || capability.size() > 64U)
    {
        return false;
    }
    return std::all_of(capability.begin(), capability.end(), [](unsigned char character) {
        return (std::isalnum(character) != 0)
            || character == '_'
            || character == '.'
            || character == '-';
    });
}

bool pf_RegistryQueryHandler::isValidOptionName(const std::string& optionName)
{
    // Same charset as a capability token: the option name becomes a JSON object
    // key in the OPTIONS column and, later, an rf_service_option.option_name.
    return isValidCapabilityToken(optionName);
}

bool pf_RegistryQueryHandler::isValidStatus(const std::string& status)
{
    return status == StatusRegistered
        || status == StatusActive
        || status == StatusDeactivated;
}

bool pf_RegistryQueryHandler::isRepresentableId(unsigned long long id)
{
    return id <= kMaxServiceId;
}

// ---------- document columns ----------

std::string pf_RegistryQueryHandler::capabilitiesToJson(
    const std::vector<std::string>& capabilities)
{
    pf_JsonValue document = pf_JsonValue::array();
    for (const std::string& capability : capabilities)
    {
        document.asArray().push_back(pf_JsonValue(capability));
    }
    // Compact: pf_JsonValue::dump() defaults to a two-space indent, which would
    // put newlines into a database cell.
    return document.dump(-1);
}

std::string pf_RegistryQueryHandler::optionsToJson(
    const std::map<std::string, std::string>& options)
{
    pf_JsonValue document = pf_JsonValue::object();
    for (const auto& option : options)
    {
        document[option.first] = pf_JsonValue(option.second);
    }
    return document.dump(-1);
}

// ---------- schema ----------

bool pf_RegistryQueryHandler::ensureSchema(sqlite3* database, std::string& error)
{
    if (!checkDatabase(database, error))
    {
        return false;
    }

    if (!execDdl(
            database,
            "CREATE TABLE IF NOT EXISTS PF_SERVICES_V2 ("
            "  ID             INTEGER PRIMARY KEY,"
            "  TYPE           TEXT NOT NULL,"
            "  NAME           TEXT NOT NULL DEFAULT '',"
            "  HOST           TEXT NOT NULL DEFAULT '',"
            "  ENDPOINT       TEXT NOT NULL DEFAULT '',"
            "  AVAILABLE      INTEGER NOT NULL DEFAULT 1,"
            "  CAPABILITIES   TEXT NOT NULL DEFAULT '[]',"
            "  OPTIONS        TEXT NOT NULL DEFAULT '{}',"
            "  REGISTERED_AT  TEXT NOT NULL DEFAULT '',"
            "  LAST_HEARTBEAT TEXT NOT NULL DEFAULT '',"
            "  STATUS         TEXT NOT NULL DEFAULT 'registered'"
            ");"
            "CREATE INDEX IF NOT EXISTS IX_PF_SERVICES_V2_TYPE"
            "  ON PF_SERVICES_V2 (TYPE, AVAILABLE, STATUS);",
            error))
    {
        return false;
    }

    // The legacy table is probed in its own statement.  Folding the probe into
    // the migration statement (as a WHERE EXISTS over sqlite_master) does not
    // work: SQLite resolves "FROM PF_SERVICES" when the statement is prepared,
    // so the migration fails with "no such table" before the guard is ever
    // evaluated.  type='table' also keeps the probe from matching the
    // compatibility view this function creates below.
    bool legacyTableExists = false;
    if (!probe(
            database,
            "SELECT 1 FROM sqlite_master WHERE type = 'table' AND name = 'PF_SERVICES';",
            legacyTableExists,
            error))
    {
        return false;
    }

    if (legacyTableExists)
    {
        bool v2HasRows = false;
        if (!probe(database, "SELECT 1 FROM PF_SERVICES_V2 LIMIT 1;", v2HasRows, error))
        {
            return false;
        }

        // The copy and the drop are one transaction: a failure between them
        // would otherwise destroy the legacy rows while PF_SERVICES_V2 is
        // still empty, which is unrecoverable.  SQLite makes data definition
        // transactional, so DROP TABLE participates.
        if (!execDdl(database, "BEGIN IMMEDIATE;", error))
        {
            return false;
        }

        bool migrated = true;

        // Emptiness is checked outside the statement rather than as a
        // NOT EXISTS clause inside the INSERT ... SELECT, where the subquery
        // would read the same table the statement is writing.
        if (!v2HasRows)
        {
            migrated = execDdl(
                database,
                "INSERT OR IGNORE INTO PF_SERVICES_V2"
                "  (ID, TYPE, REGISTERED_AT, LAST_HEARTBEAT, STATUS)"
                "  SELECT CAST(ID AS INTEGER), TYPE,"
                "         strftime('%Y-%m-%dT%H:%M:%fZ','now'),"
                "         strftime('%Y-%m-%dT%H:%M:%fZ','now'),"
                "         'registered'"
                "    FROM PF_SERVICES;",
                error);
            // Deliberately not logged on success: pf_Error.h's code vocabulary
            // names only failures, so an informational record here would have
            // to be stamped with a failure code.  The migration's effect is
            // observable in PF_SERVICES_V2 and is asserted by the tests.
        }

        // The legacy name is needed for the compatibility view.
        if (migrated)
        {
            migrated = execDdl(database, "DROP TABLE PF_SERVICES;", error);
        }

        if (!migrated || !execDdl(database, "COMMIT;", error))
        {
            std::string rollbackError;
            execDdl(database, "ROLLBACK;", rollbackError);
            return false;
        }
    }

    // Compatibility view.  This is what keeps the frozen client queries
    // working: the first column stays the decimal service ID, which is the
    // only column pf_ServicesRepo::retrieveServices() reads.  Deactivated
    // services are filtered out so that the legacy queries cannot hand back a
    // dead service if the database is ever made to outlive a restart.  The
    // ID >= 0 clause is a second line of defence behind isRepresentableId():
    // a negative ID would render as "-9223372036854775808", which strtoull()
    // accepts and wraps rather than rejecting.
    return execDdl(
        database,
        "CREATE VIEW IF NOT EXISTS PF_SERVICES AS"
        "  SELECT CAST(ID AS TEXT) AS ID, TYPE"
        "    FROM PF_SERVICES_V2"
        "   WHERE STATUS <> 'deactivated' AND ID >= 0;",
        error);
}

// ---------- query ----------

namespace
{
    /**
     * The complete accepted member set.  Anything else is rejected rather than
     * ignored: a misspelled field that is silently dropped becomes a filter the
     * requester believes is being applied and is not.
     */
    const char* const QUERY_MEMBERS[] = {
        "schemaVersion",
        "name",
        "type",
        "count",
        "availableOnly",
        "requireCapabilities",
        "selection",
        "serviceIds"
    };

    bool isKnownQueryMember(const std::string& key)
    {
        for (const char* member : QUERY_MEMBERS)
        {
            if (key == member)
            {
                return true;
            }
        }
        return false;
    }

    /** The service type letters the framework registers today. */
    bool isKnownServiceType(const std::string& type)
    {
        return type == "O" || type == "R" || type == "S";
    }
}

bool pf_RegistryQueryHandler::parseQuery(
    const std::string& queryJson,
    pf_ServiceQuery& query,
    std::string& error)
{
    pf_JsonValue document;
    const pf_Status status = pf_Json::parse(queryJson, document);
    if (!status)
    {
        error = "malformed query JSON: ";
        error += status.error() ? status.error()->message : "the query is not valid JSON";
        PF_LOG_ERROR_NATIVE(
            pf_ErrorCategory::Data,
            pf_ErrorCodes::ParseFailed,
            "detail=" << error,
            "A structured service query could not be parsed.");
        return false;
    }

    if (!document.isObject())
    {
        error = "a service query must be a JSON object";
        PF_LOG_ERROR(
            pf_ErrorCategory::Validation,
            pf_ErrorCodes::InvalidData,
            "A structured service query was not a JSON object.");
        return false;
    }

    for (const auto& member : document.asObject())
    {
        if (!isKnownQueryMember(member.first))
        {
            error = "unknown query field '" + member.first + "'";
            PF_LOG_ERROR_NATIVE(
                pf_ErrorCategory::Validation,
                pf_ErrorCodes::InvalidData,
                "field=" << member.first,
                "A structured service query carried an unrecognized field.");
            return false;
        }
    }

    // schemaVersion
    const pf_JsonValue* schemaVersion = document.find("schemaVersion");
    if (!schemaVersion || !schemaVersion->tryGetString(query.schemaVersion))
    {
        error = "a service query requires a string 'schemaVersion'";
        PF_LOG_ERROR(
            pf_ErrorCategory::Validation,
            pf_ErrorCodes::InvalidData,
            "A structured service query supplied no usable schemaVersion.");
        return false;
    }
    if (query.schemaVersion == LegacyQuerySchemaVersion)
    {
        PF_LOG_WARNING_NATIVE(
            pf_ErrorCategory::Validation,
            pf_ErrorCodes::UnsupportedOperation,
            "schema_version=" << query.schemaVersion
                << "; preferred_schema_version=" << QuerySchemaVersion,
            "A service query used the deprecated rf.* schema version; it is accepted as an alias.");
    }
    else if (query.schemaVersion != QuerySchemaVersion)
    {
        error = "unsupported query schemaVersion '" + query.schemaVersion + "'";
        PF_LOG_ERROR_NATIVE(
            pf_ErrorCategory::Validation,
            pf_ErrorCodes::InvalidData,
            "schema_version=" << query.schemaVersion,
            "A structured service query supplied an unsupported schema version.");
        return false;
    }

    // type
    const pf_JsonValue* type = document.find("type");
    if (!type || !type->tryGetString(query.type))
    {
        error = "a service query requires a string 'type'";
        PF_LOG_ERROR(
            pf_ErrorCategory::Validation,
            pf_ErrorCodes::InvalidData,
            "A structured service query supplied no usable service type.");
        return false;
    }
    if (!isValidTypeCode(query.type))
    {
        error = "invalid service type code '" + query.type + "'";
        PF_LOG_ERROR_NATIVE(
            pf_ErrorCategory::Validation,
            pf_ErrorCodes::InvalidData,
            "service_type=" << query.type,
            "A structured service query supplied an invalid service type code.");
        return false;
    }
    if (!isKnownServiceType(query.type))
    {
        // Accepted, not rejected: the statement is parameterized, so an unknown
        // type is simply a query that matches nothing, and a hard whitelist
        // would have to be edited every time a service type is added.
        PF_LOG_WARNING_NATIVE(
            pf_ErrorCategory::Validation,
            pf_ErrorCodes::LookupFailed,
            "service_type=" << query.type,
            "A service query named a service type that no service currently registers.");
    }

    // count
    const pf_JsonValue* count = document.find("count");
    std::uint64_t requestedCount = 0U;
    if (!count || !count->tryGetUInt64(requestedCount))
    {
        error = "a service query requires an integer 'count'";
        PF_LOG_ERROR(
            pf_ErrorCategory::Validation,
            pf_ErrorCodes::InvalidData,
            "A structured service query supplied no usable count.");
        return false;
    }
    if (requestedCount == 0U || requestedCount > MaxQueryCount)
    {
        error = "'count' must be between 1 and " + std::to_string(MaxQueryCount);
        PF_LOG_ERROR_NATIVE(
            pf_ErrorCategory::Validation,
            pf_ErrorCodes::InvalidData,
            "count=" << requestedCount,
            "A structured service query requested a count outside the supported range.");
        return false;
    }
    query.count = static_cast<unsigned int>(requestedCount);

    // availableOnly (optional)
    if (const pf_JsonValue* availableOnly = document.find("availableOnly"))
    {
        if (!availableOnly->tryGetBoolean(query.availableOnly))
        {
            error = "'availableOnly' must be a boolean";
            PF_LOG_ERROR(
                pf_ErrorCategory::Validation,
                pf_ErrorCodes::InvalidData,
                "A structured service query supplied a non-boolean availableOnly.");
            return false;
        }
    }

    // selection (optional)
    if (const pf_JsonValue* selection = document.find("selection"))
    {
        if (!selection->tryGetString(query.selection))
        {
            error = "'selection' must be a string";
            PF_LOG_ERROR(
                pf_ErrorCategory::Validation,
                pf_ErrorCodes::InvalidData,
                "A structured service query supplied a non-string selection.");
            return false;
        }
        if (query.selection != SelectionAny && query.selection != SelectionNewest)
        {
            error = "unsupported 'selection' value '" + query.selection
                + "'; this registry supports '" + SelectionAny + "' and '"
                + SelectionNewest + "'";
            PF_LOG_ERROR_NATIVE(
                pf_ErrorCategory::Validation,
                pf_ErrorCodes::UnsupportedOperation,
                "selection=" << query.selection,
                "A structured service query requested a selection policy this registry cannot honour.");
            return false;
        }
    }

    // requireCapabilities (optional)
    if (const pf_JsonValue* capabilities = document.find("requireCapabilities"))
    {
        if (!capabilities->isArray())
        {
            error = "'requireCapabilities' must be an array of strings";
            PF_LOG_ERROR(
                pf_ErrorCategory::Validation,
                pf_ErrorCodes::InvalidData,
                "A structured service query supplied a non-array requireCapabilities.");
            return false;
        }
        for (const pf_JsonValue& entry : capabilities->asArray())
        {
            std::string capability;
            if (!entry.tryGetString(capability) || !isValidCapabilityToken(capability))
            {
                error = "invalid capability token in 'requireCapabilities'";
                PF_LOG_ERROR(
                    pf_ErrorCategory::Validation,
                    pf_ErrorCodes::InvalidData,
                    "A structured service query supplied an invalid capability token.");
                return false;
            }
            query.requireCapabilities.push_back(capability);
        }
    }

    // serviceIds (optional): the services the query may return, by id. Each is
    // a distinct id the registry can hold, and the count asks for all of them.
    if (const pf_JsonValue* serviceIds = document.find("serviceIds"))
    {
        if (!serviceIds->isArray() || serviceIds->asArray().empty())
        {
            error = "'serviceIds' must be a non-empty array of service ids";
            PF_LOG_ERROR(
                pf_ErrorCategory::Validation,
                pf_ErrorCodes::InvalidData,
                "A structured service query supplied an unusable serviceIds.");
            return false;
        }
        for (const pf_JsonValue& entry : serviceIds->asArray())
        {
            std::uint64_t id = 0U;
            if (!entry.tryGetUInt64(id) || id == 0U || !isRepresentableId(id)
                || std::find(query.serviceIds.begin(), query.serviceIds.end(), id) != query.serviceIds.end())
            {
                error = "'serviceIds' must hold distinct service ids, each between 1 and 9223372036854775807";
                PF_LOG_ERROR(
                    pf_ErrorCategory::Validation,
                    pf_ErrorCodes::InvalidData,
                    "A structured service query supplied an unusable service id.");
                return false;
            }
            query.serviceIds.push_back(id);
        }
        if (query.serviceIds.size() != query.count)
        {
            error = "'count' must equal the number of 'serviceIds'";
            PF_LOG_ERROR_NATIVE(
                pf_ErrorCategory::Validation,
                pf_ErrorCodes::InvalidData,
                "count=" << query.count << "; service_ids=" << query.serviceIds.size(),
                "A structured service query asked for a count other than the number of services it names.");
            return false;
        }
    }

    // name (optional; the reply grouping label, not a service name)
    if (const pf_JsonValue* name = document.find("name"))
    {
        if (!name->tryGetString(query.name) || query.name.size() > MaxOptionValueBytes)
        {
            error = "'name' must be a string of at most "
                + std::to_string(MaxOptionValueBytes) + " bytes";
            PF_LOG_ERROR(
                pf_ErrorCategory::Validation,
                pf_ErrorCodes::InvalidData,
                "A structured service query supplied an unusable reply name.");
            return false;
        }
    }

    return true;
}

long pf_RegistryQueryHandler::livenessWindowSeconds()
{
    // Resolved once per process and logged. Every query in a run must be judged
    // against the same window, and an out-of-range value must be visible rather
    // than silently taking effect.
    //
    // The default of 30 s is three times pf_Heartbeat's default 10 s period, so
    // a service has to miss three consecutive heartbeats before a query stops
    // seeing it. That margin is what keeps one lost sample from evicting a
    // healthy service.
    static const long seconds = []() -> long
    {
        const long defaultSeconds = 30L;
        const long minimumSeconds = 5L;
        const long maximumSeconds = 3600L;

        const char* const raw = std::getenv("PF_LIVENESS_WINDOW_SECONDS");
        if (raw == nullptr || raw[0] == '\0')
        {
            return defaultSeconds;
        }

        char* end = nullptr;
        const long parsed = std::strtol(raw, &end, 10);
        if (end == raw || (end != nullptr && *end != '\0'))
        {
            PF_LOG_WARNING_NATIVE(
                pf_ErrorCategory::Configuration,
                pf_ErrorCodes::InvalidConfiguration,
                "variable=PF_LIVENESS_WINDOW_SECONDS; value=" << raw
                    << "; default_seconds=" << defaultSeconds,
                "The liveness window could not be parsed; the default is used instead.");
            return defaultSeconds;
        }

        if (parsed < minimumSeconds || parsed > maximumSeconds)
        {
            const long clamped = (parsed < minimumSeconds) ? minimumSeconds : maximumSeconds;
            PF_LOG_WARNING_NATIVE(
                pf_ErrorCategory::Configuration,
                pf_ErrorCodes::InvalidConfiguration,
                "variable=PF_LIVENESS_WINDOW_SECONDS; requested_seconds=" << parsed
                    << "; clamped_seconds=" << clamped,
                "The liveness window was outside the supported range and was clamped.");
            return clamped;
        }

        return parsed;
    }();
    // The Register checks the window it resolved against
    // the heartbeat period its own environment gives, once.
    static const bool heartbeatChecked =
        (pfWarnHeartbeatWindowOnce(pfEnvironmentHeartbeatSeconds(), seconds), true);
    (void)heartbeatChecked;

    return seconds;
}

namespace
{
    // The exclusions recorded by executeQuery() and
    // taken by the request handler, under their own lock.
    std::mutex g_LivenessExclusionsMutex;
    std::vector<pf_RegistryQueryHandler::LivenessExclusion> g_LivenessExclusions;
}

std::vector<pf_RegistryQueryHandler::LivenessExclusion> pf_RegistryQueryHandler::takeLivenessExclusions()
{
    std::vector<LivenessExclusion> taken;
    std::lock_guard<std::mutex> lock(g_LivenessExclusionsMutex);
    taken.swap(g_LivenessExclusions);
    return taken;
}

std::string pf_RegistryQueryHandler::livenessExclusionDetail(
    const LivenessExclusion& exclusion, unsigned long long requester, const std::string& requestId)
{
    std::ostringstream detail;
    detail << "requester=" << requester << "; request_id=" << (requestId.empty() ? std::string("-") : requestId)
           << "; service_type=" << exclusion.serviceType << "; requested=" << exclusion.requested
           << "; granted=" << exclusion.granted << "; excluded=" << exclusion.excludedIds.size()
           << "; excluded_service_ids=";
    const std::size_t shown = exclusion.excludedIds.size() < 16U ? exclusion.excludedIds.size() : 16U;
    for (std::size_t i = 0U; i < shown; ++i)
    {
        if (i > 0U) detail << ",";
        detail << exclusion.excludedIds[i];
    }
    if (exclusion.excludedIds.size() > shown) detail << ",+" << (exclusion.excludedIds.size() - shown);
    detail << "; window_seconds=" << exclusion.windowSeconds << "; oldest_age_ms=" << exclusion.oldestAgeMs;
    // The hosts of the ids above, same order, same bound; at the END so
    // every reader of the fields before it finds them where they are.
    detail << "; hosts=";
    for (std::size_t i = 0U; i < shown; ++i)
    {
        if (i > 0U) detail << ",";
        detail << ((i < exclusion.excludedHosts.size() && !exclusion.excludedHosts[i].empty())
            ? exclusion.excludedHosts[i] : std::string("unknown"));
    }
    if (exclusion.excludedIds.size() > shown) detail << ",+" << (exclusion.excludedIds.size() - shown);
    return detail.str();
}

std::vector<std::pair<std::string, std::string>> pf_RegistryQueryHandler::reportLivenessExclusions(
    unsigned long long requester, const std::string& requestId)
{
    std::map<std::string, std::size_t> excludedByType;
    // Per excluded row, LXR=<id>@<host>:<age_ms>, after the counts.
    std::vector<std::pair<std::string, std::string>> rowOptions;
    for (const LivenessExclusion& exclusion : takeLivenessExclusions())
    {
        PF_LOG_WARNING_NATIVE(
            pf_ErrorCategory::State,
            pf_ErrorCodes::RegistryLivenessExcluded,
            livenessExclusionDetail(exclusion, requester, requestId),
            "A service query left out registered services whose last heartbeat is older than "
            "the liveness window; they are counted on the reply.");
        std::size_t& count = excludedByType[exclusion.serviceType];
        if (exclusion.excludedIds.size() > count) count = exclusion.excludedIds.size();
        const std::size_t rows = exclusion.excludedIds.size() < 16U ? exclusion.excludedIds.size() : 16U;
        for (std::size_t i = 0U; i < rows; ++i)
        {
            const std::string host = (i < exclusion.excludedHosts.size() && !exclusion.excludedHosts[i].empty())
                ? exclusion.excludedHosts[i] : std::string("unknown");
            const long long ageMs = i < exclusion.excludedAgesMs.size() ? exclusion.excludedAgesMs[i] : 0LL;
            rowOptions.emplace_back(LivenessExcludedRowOption,
                std::to_string(exclusion.excludedIds[i]) + "@" + host + ":" + std::to_string(ageMs));
        }
    }
    std::vector<std::pair<std::string, std::string>> options;
    for (const auto& entry : excludedByType)
    {
        options.emplace_back(LivenessExcludedOption, entry.first + "=" + std::to_string(entry.second));
    }
    options.insert(options.end(), rowOptions.begin(), rowOptions.end());
    return options;
}

std::string pf_RegistryQueryHandler::livenessWindowModifier()
{
    // A SQLite date-modifier string, bound as a parameter rather than pasted
    // into the statement. Composed from a long that has already been clamped to
    // [5, 3600], so it can only ever be "-<digits> seconds".
    return "-" + std::to_string(livenessWindowSeconds()) + " seconds";
}

bool pf_RegistryQueryHandler::executeQuery(
    sqlite3* database,
    const pf_ServiceQuery& query,
    std::vector<pf_ServiceRecord>& out,
    std::string& error)
{
    out.clear();

    if (!checkDatabase(database, error))
    {
        return false;
    }

    // The statement text is assembled only from constant fragments chosen by
    // validated flags; the type, the limit and the liveness window are bound,
    // never interpolated.
    std::string sql =
        "SELECT ID, TYPE, NAME, HOST, ENDPOINT, AVAILABLE, CAPABILITIES, OPTIONS,"
        "       REGISTERED_AT, LAST_HEARTBEAT, STATUS"
        "  FROM PF_SERVICES_V2"
        " WHERE TYPE = ?1";
    if (query.availableOnly)
    {
        // availableOnly means AVAILABLE AND ACTIVE AND FRESH.
        //
        // Without the freshness half a dead-but-registered service would be
        // indistinguishable from a live one. pf_Heartbeat is the producer half;
        // this predicate is the consumer half, and neither is useful without
        // the other.
        //
        // STATUS is required to be 'registered' OR 'active' -- NOT 'active'
        // alone, and the difference is load-bearing rather than cosmetic.
        //
        // insertService() writes STATUS 'registered' and a LAST_HEARTBEAT of
        // the current time; a row is only promoted to 'active' by its FIRST heartbeat, which
        // is one PF_HEARTBEAT_SECONDS period (default 10 s) after registration.
        // The submitting application queries the registry as soon as the
        // services have registered, which is well inside that window, so a
        // predicate requiring 'active' would return NOTHING on every healthy
        // startup and the app would fast-fail against a constellation that is
        // perfectly alive.
        //
        // Excluding only 'deactivated' costs nothing, because freshness is what
        // actually establishes liveness here: a service that stops heartbeating
        // ages out of this predicate within PF_LIVENESS_WINDOW_SECONDS whatever
        // its STATUS says. The status test is the operator's kill switch; the
        // heartbeat test is the liveness check.
        //
        // The freshness comparison is a string comparison, and that is sound
        // rather than lucky: LAST_HEARTBEAT is written by
        // `strftime('%Y-%m-%dT%H:%M:%fZ','now')` at every site that writes it
        // (ensureSchema's migration, addService, and heartbeat), which is
        // constant-width, zero-padded, UTC ISO 8601. Lexicographic order and
        // chronological order therefore coincide. The window is bound as a
        // SQLite modifier string ('-30 seconds') rather than interpolated,
        // keeping every value in this file parameterized.
        sql += " AND AVAILABLE = 1 AND STATUS IN ('registered','active')"
               " AND LAST_HEARTBEAT >= strftime('%Y-%m-%dT%H:%M:%fZ','now',?3)";
    }
    if (query.selection == SelectionNewest)
    {
        sql += " ORDER BY REGISTERED_AT DESC, ID DESC";
    }

    // When capabilities must match, the filter runs in C++ over the parsed
    // CAPABILITIES document, so a SQL LIMIT would truncate before filtering and
    // could return fewer services than exist.  The row loop stops as soon as
    // 'count' records have matched, so the unbounded statement is not a scan of
    // the whole table in practice.
    // A query that names its services is filtered the same way, by id.
    const bool limitInSql = query.requireCapabilities.empty() && query.serviceIds.empty();
    if (limitInSql)
    {
        sql += " LIMIT ?2";
    }
    sql += ";";

    PreparedStatement statement;
    if (sqlite3_prepare_v2(database, sql.c_str(), -1, statement.address(), nullptr) != SQLITE_OK)
    {
        error = "the registry could not prepare the service query";
        PF_LOG_ERROR_NATIVE(
            pf_ErrorCategory::Persistence,
            pf_ErrorCodes::PersistenceQueryFailed,
            "sqlite_message=" << sqliteErrorMessage(database),
            "A structured service query could not be prepared.");
        return false;
    }

    int bindResult =
        sqlite3_bind_text(statement.get(), 1, query.type.c_str(), -1, SQLITE_TRANSIENT);
    if (limitInSql)
    {
        bindResult |= sqlite3_bind_int(statement.get(), 2, static_cast<int>(query.count));
    }
    if (query.availableOnly)
    {
        const std::string window = livenessWindowModifier();
        bindResult |=
            sqlite3_bind_text(statement.get(), 3, window.c_str(), -1, SQLITE_TRANSIENT);
    }
    if (bindResult != SQLITE_OK)
    {
        error = "the registry could not bind the service query";
        PF_LOG_ERROR_NATIVE(
            pf_ErrorCategory::Persistence,
            pf_ErrorCodes::PersistenceQueryFailed,
            "sqlite_message=" << sqliteErrorMessage(database),
            "A structured service query value could not be bound.");
        return false;
    }

    int rc = SQLITE_OK;
    while (out.size() < query.count && (rc = sqlite3_step(statement.get())) == SQLITE_ROW)
    {
        pf_ServiceRecord record;
        record.id = static_cast<unsigned long long>(sqlite3_column_int64(statement.get(), 0));
        record.type = columnText(statement.get(), 1);
        record.name = columnText(statement.get(), 2);
        record.host = columnText(statement.get(), 3);
        record.endpoint = columnText(statement.get(), 4);
        record.available = sqlite3_column_int(statement.get(), 5) != 0;
        readCapabilities(columnText(statement.get(), 6), record.capabilities);
        readOptions(columnText(statement.get(), 7), record.options);
        record.registeredAt = columnText(statement.get(), 8);
        record.lastHeartbeat = columnText(statement.get(), 9);
        record.status = columnText(statement.get(), 10);

        bool matchesCapabilities = true;
        for (const std::string& required : query.requireCapabilities)
        {
            if (std::find(record.capabilities.begin(), record.capabilities.end(), required)
                == record.capabilities.end())
            {
                matchesCapabilities = false;
                break;
            }
        }

        const bool named = query.serviceIds.empty()
            || std::find(query.serviceIds.begin(), query.serviceIds.end(), record.id) != query.serviceIds.end();

        if (matchesCapabilities && named)
        {
            out.push_back(std::move(record));
        }
    }

    if (rc != SQLITE_OK && rc != SQLITE_ROW && rc != SQLITE_DONE)
    {
        error = "the registry failed while reading service query results";
        PF_LOG_ERROR_NATIVE(
            pf_ErrorCategory::Persistence,
            pf_ErrorCodes::PersistenceQueryFailed,
            "sqlite_return_code=" << rc << "; sqlite_message=" << sqliteErrorMessage(database),
            "A structured service query failed while reading its results.");
        out.clear();
        return false;
    }

    if (out.size() < query.count)
    {
        // Not an error: the legacy raw-SQL path returns whatever matched and
        // lets the requester judge, and the two paths must agree.  The
        // shortfall is recorded so it is diagnosable from the registry side.
        PF_LOG_WARNING_NATIVE(
            pf_ErrorCategory::Validation,
            pf_ErrorCodes::LookupFailed,
            "service_type=" << query.type << "; requested=" << query.count
                << "; matched=" << out.size(),
            "A service query matched fewer services than were requested.");

        // WHOM THE FRESHNESS PREDICATE
        // LEFT OUT, read by a second statement and recorded for the request
        // handler; the answer above is not changed by it.
        if (query.availableOnly)
        {
            PreparedStatement stale;
            const char* const staleSql =
                "SELECT ID, CAPABILITIES,"
                "       CAST((julianday('now') - julianday(LAST_HEARTBEAT)) * 86400000.0 AS INTEGER),"
                "       HOST"
                "  FROM PF_SERVICES_V2"
                " WHERE TYPE = ?1 AND AVAILABLE = 1 AND STATUS IN ('registered','active')"
                "   AND LAST_HEARTBEAT < strftime('%Y-%m-%dT%H:%M:%fZ','now',?2)"
                " ORDER BY ID;";
            const std::string window = livenessWindowModifier();
            if (sqlite3_prepare_v2(database, staleSql, -1, stale.address(), nullptr) == SQLITE_OK
                && sqlite3_bind_text(stale.get(), 1, query.type.c_str(), -1, SQLITE_TRANSIENT) == SQLITE_OK
                && sqlite3_bind_text(stale.get(), 2, window.c_str(), -1, SQLITE_TRANSIENT) == SQLITE_OK)
            {
                LivenessExclusion exclusion;
                exclusion.serviceType = query.type;
                exclusion.requested = query.count;
                exclusion.granted = out.size();
                exclusion.windowSeconds = livenessWindowSeconds();
                while (sqlite3_step(stale.get()) == SQLITE_ROW)
                {
                    std::vector<std::string> capabilities;
                    readCapabilities(columnText(stale.get(), 1), capabilities);
                    bool matches = true;
                    for (const std::string& required : query.requireCapabilities)
                    {
                        if (std::find(capabilities.begin(), capabilities.end(), required) == capabilities.end())
                        {
                            matches = false;
                            break;
                        }
                    }
                    if (!matches) continue;
                    const unsigned long long staleId =
                        static_cast<unsigned long long>(sqlite3_column_int64(stale.get(), 0));
                    if (!query.serviceIds.empty()
                        && std::find(query.serviceIds.begin(), query.serviceIds.end(), staleId) == query.serviceIds.end())
                    {
                        continue;
                    }
                    exclusion.excludedIds.push_back(staleId);
                    const long long ageMs = static_cast<long long>(sqlite3_column_int64(stale.get(), 2));
                    if (ageMs > exclusion.oldestAgeMs) exclusion.oldestAgeMs = ageMs;
                    // The row's host and age, for the reply and the record.
                    exclusion.excludedHosts.push_back(columnText(stale.get(), 3));
                    exclusion.excludedAgesMs.push_back(ageMs);
                }
                if (!exclusion.excludedIds.empty())
                {
                    std::lock_guard<std::mutex> lock(g_LivenessExclusionsMutex);
                    g_LivenessExclusions.push_back(std::move(exclusion));
                }
            }
        }
    }

    return true;
}

bool pf_RegistryQueryHandler::handleQuery(
    sqlite3* database,
    const std::string& queryJson,
    std::vector<pf_ServiceRecord>& out,
    std::string& error)
{
    out.clear();

    pf_ServiceQuery query;
    if (!parseQuery(queryJson, query, error))
    {
        return false;
    }
    return executeQuery(database, query, out, error);
}

// ---------- mutations ----------

bool pf_RegistryQueryHandler::serviceExists(
    sqlite3* database,
    unsigned long long id,
    bool& exists,
    std::string& error)
{
    exists = false;

    if (!checkDatabase(database, error))
    {
        return false;
    }

    PreparedStatement statement;
    if (sqlite3_prepare_v2(
            database,
            "SELECT 1 FROM PF_SERVICES_V2 WHERE ID = ?1;",
            -1,
            statement.address(),
            nullptr) != SQLITE_OK)
    {
        error = sqliteErrorMessage(database);
        PF_LOG_ERROR_NATIVE(
            pf_ErrorCategory::Persistence,
            pf_ErrorCodes::PersistenceQueryFailed,
            "service_id=" << id << "; sqlite_message=" << error,
            "The registry could not prepare an existing-service probe.");
        return false;
    }

    if (sqlite3_bind_int64(statement.get(), 1, static_cast<sqlite3_int64>(id)) != SQLITE_OK)
    {
        error = sqliteErrorMessage(database);
        PF_LOG_ERROR_NATIVE(
            pf_ErrorCategory::Persistence,
            pf_ErrorCodes::PersistenceQueryFailed,
            "service_id=" << id << "; sqlite_message=" << error,
            "The registry could not bind a service ID to an existing-service probe.");
        return false;
    }

    const int rc = sqlite3_step(statement.get());
    if (rc == SQLITE_ROW)
    {
        exists = true;
        return true;
    }
    if (rc == SQLITE_DONE)
    {
        return true;
    }

    error = sqliteErrorMessage(database);
    PF_LOG_ERROR_NATIVE(
        pf_ErrorCategory::Persistence,
        pf_ErrorCodes::PersistenceQueryFailed,
        "service_id=" << id << "; sqlite_return_code=" << rc << "; sqlite_message=" << error,
        "The registry failed while probing for an existing service ID.");
    return false;
}

bool pf_RegistryQueryHandler::insertService(
    sqlite3* database,
    const pf_ServiceRecord& record,
    std::string& error)
{
    if (!checkDatabase(database, error) || !validateRecord(record, error))
    {
        return false;
    }

    const std::string capabilitiesJson = capabilitiesToJson(record.capabilities);
    const std::string optionsJson = optionsToJson(record.options);

    PreparedStatement statement;
    if (sqlite3_prepare_v2(
            database,
            "INSERT INTO PF_SERVICES_V2"
            "  (ID, TYPE, NAME, HOST, ENDPOINT, AVAILABLE, CAPABILITIES, OPTIONS,"
            "   REGISTERED_AT, LAST_HEARTBEAT, STATUS)"
            "  VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8,"
            "          strftime('%Y-%m-%dT%H:%M:%fZ','now'),"
            "          strftime('%Y-%m-%dT%H:%M:%fZ','now'),"
            "          'registered');",
            -1,
            statement.address(),
            nullptr) != SQLITE_OK)
    {
        error = sqliteErrorMessage(database);
        PF_LOG_ERROR_NATIVE(
            pf_ErrorCategory::Persistence,
            pf_ErrorCodes::PersistenceWriteFailed,
            "service_id=" << record.id << "; sqlite_message=" << error,
            "The registry could not prepare a service insert.");
        return false;
    }

    if (!bindRecord(database, statement.get(), record, capabilitiesJson, optionsJson, error))
    {
        return false;
    }

    const int rc = sqlite3_step(statement.get());
    if (rc != SQLITE_DONE)
    {
        error = sqliteErrorMessage(database);
        PF_LOG_ERROR_NATIVE(
            pf_ErrorCategory::Persistence,
            pf_ErrorCodes::PersistenceWriteFailed,
            "service_id=" << record.id << "; sqlite_return_code=" << rc
                << "; sqlite_message=" << error,
            "The service record could not be inserted into the registry.");
        return false;
    }

    return true;
}

bool pf_RegistryQueryHandler::replaceService(
    sqlite3* database,
    const pf_ServiceRecord& record,
    std::string& error)
{
    if (!checkDatabase(database, error) || !validateRecord(record, error))
    {
        return false;
    }

    const std::string capabilitiesJson = capabilitiesToJson(record.capabilities);
    const std::string optionsJson = optionsToJson(record.options);

    // Every column from the new ADD, and the registration
    // time, heartbeat time and status a first ADD gives a row.
    PreparedStatement statement;
    if (sqlite3_prepare_v2(
            database,
            "INSERT INTO PF_SERVICES_V2"
            "  (ID, TYPE, NAME, HOST, ENDPOINT, AVAILABLE, CAPABILITIES, OPTIONS,"
            "   REGISTERED_AT, LAST_HEARTBEAT, STATUS)"
            "  VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8,"
            "          strftime('%Y-%m-%dT%H:%M:%fZ','now'),"
            "          strftime('%Y-%m-%dT%H:%M:%fZ','now'),"
            "          'registered')"
            "  ON CONFLICT(ID) DO UPDATE SET"
            "    TYPE = ?2, NAME = ?3, HOST = ?4, ENDPOINT = ?5, AVAILABLE = ?6,"
            "    CAPABILITIES = ?7, OPTIONS = ?8,"
            "    REGISTERED_AT = strftime('%Y-%m-%dT%H:%M:%fZ','now'),"
            "    LAST_HEARTBEAT = strftime('%Y-%m-%dT%H:%M:%fZ','now'),"
            "    STATUS = 'registered';",
            -1,
            statement.address(),
            nullptr) != SQLITE_OK)
    {
        error = sqliteErrorMessage(database);
        PF_LOG_ERROR_NATIVE(
            pf_ErrorCategory::Persistence,
            pf_ErrorCodes::PersistenceWriteFailed,
            "service_id=" << record.id << "; sqlite_message=" << error,
            "The registry could not prepare a service replacement.");
        return false;
    }

    if (!bindRecord(database, statement.get(), record, capabilitiesJson, optionsJson, error))
    {
        return false;
    }

    const int rc = sqlite3_step(statement.get());
    if (rc != SQLITE_DONE)
    {
        error = sqliteErrorMessage(database);
        PF_LOG_ERROR_NATIVE(
            pf_ErrorCategory::Persistence,
            pf_ErrorCodes::PersistenceWriteFailed,
            "service_id=" << record.id << "; sqlite_return_code=" << rc
                << "; sqlite_message=" << error,
            "The service record could not be replaced in the registry.");
        return false;
    }

    return true;
}

bool pf_RegistryQueryHandler::upsertService(
    sqlite3* database,
    const pf_ServiceRecord& record,
    std::string& error)
{
    if (!checkDatabase(database, error) || !validateRecord(record, error))
    {
        return false;
    }

    const std::string capabilitiesJson = capabilitiesToJson(record.capabilities);
    const std::string optionsJson = optionsToJson(record.options);

    PreparedStatement statement;
    if (sqlite3_prepare_v2(
            database,
            "INSERT INTO PF_SERVICES_V2"
            "  (ID, TYPE, NAME, HOST, ENDPOINT, AVAILABLE, CAPABILITIES, OPTIONS,"
            "   REGISTERED_AT, LAST_HEARTBEAT, STATUS)"
            "  VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8,"
            "          strftime('%Y-%m-%dT%H:%M:%fZ','now'),"
            "          strftime('%Y-%m-%dT%H:%M:%fZ','now'),"
            "          'registered')"
            "  ON CONFLICT(ID) DO UPDATE SET"
            "    TYPE = ?2, NAME = ?3, HOST = ?4, ENDPOINT = ?5, AVAILABLE = ?6,"
            "    CAPABILITIES = ?7, OPTIONS = ?8,"
            "    LAST_HEARTBEAT = strftime('%Y-%m-%dT%H:%M:%fZ','now');",
            -1,
            statement.address(),
            nullptr) != SQLITE_OK)
    {
        error = sqliteErrorMessage(database);
        PF_LOG_ERROR_NATIVE(
            pf_ErrorCategory::Persistence,
            pf_ErrorCodes::PersistenceWriteFailed,
            "service_id=" << record.id << "; sqlite_message=" << error,
            "The registry could not prepare a service upsert.");
        return false;
    }

    if (!bindRecord(database, statement.get(), record, capabilitiesJson, optionsJson, error))
    {
        return false;
    }

    const int rc = sqlite3_step(statement.get());
    if (rc != SQLITE_DONE)
    {
        error = sqliteErrorMessage(database);
        PF_LOG_ERROR_NATIVE(
            pf_ErrorCategory::Persistence,
            pf_ErrorCodes::PersistenceWriteFailed,
            "service_id=" << record.id << "; sqlite_return_code=" << rc
                << "; sqlite_message=" << error,
            "The service record could not be written to the registry.");
        return false;
    }

    return true;
}

bool pf_RegistryQueryHandler::removeService(
    sqlite3* database,
    unsigned long long id,
    std::string& error)
{
    if (!checkDatabase(database, error))
    {
        return false;
    }

    int changedRows = 0;
    if (!executeByIdStatement(
            database,
            "DELETE FROM PF_SERVICES_V2 WHERE ID = ?1;",
            id,
            changedRows,
            error))
    {
        return false;
    }

    if (changedRows == 0)
    {
        PF_LOG_WARNING_CONTEXT(
            pf_ErrorCategory::Validation,
            pf_ErrorCodes::LookupFailed,
            PF_ERROR_CONTEXT().detail("service_id", std::to_string(id)),
            "A service removal named an ID that is not registered.");
    }

    return true;
}

bool pf_RegistryQueryHandler::heartbeat(
    sqlite3* database,
    unsigned long long id,
    std::string& error)
{
    if (!checkDatabase(database, error))
    {
        return false;
    }

    int changedRows = 0;
    // A heartbeat promotes a newly registered service to active, but never
    // resurrects one that has been deactivated.
    if (!executeByIdStatement(
            database,
            "UPDATE PF_SERVICES_V2"
            "   SET LAST_HEARTBEAT = strftime('%Y-%m-%dT%H:%M:%fZ','now'),"
            "       STATUS = CASE WHEN STATUS = 'registered' THEN 'active' ELSE STATUS END"
            " WHERE ID = ?1;",
            id,
            changedRows,
            error))
    {
        return false;
    }

    if (changedRows == 0)
    {
        PF_LOG_WARNING_CONTEXT(
            pf_ErrorCategory::Validation,
            pf_ErrorCodes::LookupFailed,
            PF_ERROR_CONTEXT().detail("service_id", std::to_string(id)),
            "A heartbeat named a service ID that is not registered.");
    }

    return true;
}

bool pf_RegistryQueryHandler::heartbeatUpsert(
    sqlite3* database,
    const pf_ServiceRecord& record,
    bool& recreated,
    std::string& error)
{
    recreated = false;

    if (!checkDatabase(database, error))
    {
        return false;
    }

    // A heartbeat that carries only its "B": the registrant sends no ADD
    // fields, so there is nothing to recreate a row from.
    if (record.type.empty())
    {
        return heartbeat(database, record.id, error);
    }

    bool exists = false;
    if (!serviceExists(database, record.id, exists, error))
    {
        return false;
    }

    if (!exists)
    {
        // registry.row_recreated: the row comes back from the heartbeat's own
        // fields, and the refresh below promotes it as any heartbeat does.
        if (!insertService(database, record, error))
        {
            return false;
        }
        recreated = true;
        PF_LOG_INFO_NATIVE(
            pf_ErrorCategory::Persistence,
            pf_ErrorCodes::RegistryRowRecreated,
            "service_id=" << record.id << "; service_type=" << record.type
                << "; host=" << record.host << "; endpoint=" << record.endpoint,
            "A heartbeat named a service the registry did not hold; its row was recreated "
            "from the heartbeat's fields.");
    }

    return heartbeat(database, record.id, error);
}

bool pf_RegistryQueryHandler::setStatus(
    sqlite3* database,
    unsigned long long id,
    const std::string& status,
    std::string& error)
{
    if (!checkDatabase(database, error))
    {
        return false;
    }

    if (!isValidStatus(status))
    {
        error = "invalid service status '" + status + "'";
        PF_LOG_ERROR_CONTEXT(
            pf_ErrorCategory::Validation,
            pf_ErrorCodes::InvalidData,
            PF_ERROR_CONTEXT().detail("service_id", std::to_string(id)),
            "A service status change supplied an unsupported status value.");
        return false;
    }

    if (!isRepresentableId(id))
    {
        error = "service ID " + std::to_string(id)
            + " exceeds the largest value the registry can store (2^63-1)";
        PF_LOG_ERROR_NATIVE(
            pf_ErrorCategory::Validation,
            pf_ErrorCodes::InvalidData,
            "service_id=" << id,
            "A service ID is too large to address a registry row.");
        return false;
    }

    PreparedStatement statement;
    if (sqlite3_prepare_v2(
            database,
            "UPDATE PF_SERVICES_V2 SET STATUS = ?1 WHERE ID = ?2;",
            -1,
            statement.address(),
            nullptr) != SQLITE_OK)
    {
        error = sqliteErrorMessage(database);
        PF_LOG_ERROR_NATIVE(
            pf_ErrorCategory::Persistence,
            pf_ErrorCodes::PersistenceWriteFailed,
            "service_id=" << id << "; sqlite_message=" << error,
            "The registry could not prepare a service status update.");
        return false;
    }

    const int bindResult =
        sqlite3_bind_text(statement.get(), 1, status.c_str(), -1, SQLITE_TRANSIENT)
        | sqlite3_bind_int64(statement.get(), 2, static_cast<sqlite3_int64>(id));
    if (bindResult != SQLITE_OK)
    {
        error = sqliteErrorMessage(database);
        PF_LOG_ERROR_NATIVE(
            pf_ErrorCategory::Persistence,
            pf_ErrorCodes::PersistenceWriteFailed,
            "service_id=" << id << "; sqlite_message=" << error,
            "A service status value could not be bound to its statement.");
        return false;
    }

    const int rc = sqlite3_step(statement.get());
    if (rc != SQLITE_DONE)
    {
        error = sqliteErrorMessage(database);
        PF_LOG_ERROR_NATIVE(
            pf_ErrorCategory::Persistence,
            pf_ErrorCodes::PersistenceWriteFailed,
            "service_id=" << id << "; sqlite_return_code=" << rc
                << "; sqlite_message=" << error,
            "A service status update failed to execute.");
        return false;
    }

    if (sqlite3_changes(database) == 0)
    {
        PF_LOG_WARNING_CONTEXT(
            pf_ErrorCategory::Validation,
            pf_ErrorCodes::LookupFailed,
            PF_ERROR_CONTEXT().detail("service_id", std::to_string(id)),
            "A service status change named an ID that is not registered.");
    }

    return true;
}
