//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include "pf_Error.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

/**
 * A small, dependency-free JSON value and codec used by the PlasticFog
 * problem-input API.  It implements strict RFC 8259 parsing, deterministic
 * serialization, JSON Pointer (RFC 6901), JSON Patch (RFC 6902), and JSON
 * Merge Patch (RFC 7396).
 *
 * The implementation is intentionally independent of DDS, COIN-OR, SQLite,
 * and the current application executable so that LLM tooling and future apps
 * can use the schema layer directly in memory.
 */
class pf_JsonValue
{
public:
    using Array = std::vector<pf_JsonValue>;
    using Object = std::map<std::string, pf_JsonValue>;

    enum class Type
    {
        Null,
        Boolean,
        SignedInteger,
        UnsignedInteger,
        Number,
        String,
        Array,
        Object
    };

    pf_JsonValue() noexcept;
    pf_JsonValue(std::nullptr_t) noexcept;
    pf_JsonValue(bool value) noexcept;
    pf_JsonValue(std::int64_t value) noexcept;
    pf_JsonValue(std::uint64_t value) noexcept;
    pf_JsonValue(int value) noexcept;
    pf_JsonValue(unsigned int value) noexcept;
    pf_JsonValue(double value) noexcept;
    pf_JsonValue(const char* value);
    pf_JsonValue(std::string value);
    pf_JsonValue(Array value);
    pf_JsonValue(Object value);

    static pf_JsonValue array();
    static pf_JsonValue object();

    Type type() const noexcept;
    const char* typeName() const noexcept;

    bool isNull() const noexcept;
    bool isBoolean() const noexcept;
    bool isSignedInteger() const noexcept;
    bool isUnsignedInteger() const noexcept;
    bool isInteger() const noexcept;
    bool isNumber() const noexcept;
    bool isString() const noexcept;
    bool isArray() const noexcept;
    bool isObject() const noexcept;

    bool& asBoolean();
    const bool& asBoolean() const;
    std::int64_t& asSignedInteger();
    const std::int64_t& asSignedInteger() const;
    std::uint64_t& asUnsignedInteger();
    const std::uint64_t& asUnsignedInteger() const;
    double& asNumber();
    const double& asNumber() const;
    std::string& asString();
    const std::string& asString() const;
    Array& asArray();
    const Array& asArray() const;
    Object& asObject();
    const Object& asObject() const;

    bool tryGetBoolean(bool& value) const noexcept;
    bool tryGetInt64(std::int64_t& value) const noexcept;
    bool tryGetUInt64(std::uint64_t& value) const noexcept;
    bool tryGetDouble(double& value) const noexcept;
    bool tryGetString(std::string& value) const;

    std::size_t size() const noexcept;
    bool empty() const noexcept;

    pf_JsonValue* find(const std::string& key) noexcept;
    const pf_JsonValue* find(const std::string& key) const noexcept;

    pf_JsonValue& operator[](const std::string& key);
    const pf_JsonValue& at(const std::string& key) const;
    pf_JsonValue& at(const std::string& key);
    const pf_JsonValue& at(std::size_t index) const;
    pf_JsonValue& at(std::size_t index);

    /**
     * Resolve an RFC 6901 JSON Pointer.  An empty pointer addresses this
     * value.  nullptr is returned for malformed pointers or missing targets.
     */
    const pf_JsonValue* findPointer(std::string_view pointer) const noexcept;
    pf_JsonValue* findPointer(std::string_view pointer) noexcept;

    /**
     * Serialize deterministically.  Object keys are emitted in lexical order.
     * indent < 0 produces compact JSON; indent >= 0 produces pretty JSON.
     */
    std::string dump(int indent = 2) const;

    friend bool operator==(const pf_JsonValue& lhs, const pf_JsonValue& rhs) noexcept;
    friend bool operator!=(const pf_JsonValue& lhs, const pf_JsonValue& rhs) noexcept
    {
        return !(lhs == rhs);
    }

private:
    using Storage = std::variant<
        std::monostate,
        bool,
        std::int64_t,
        std::uint64_t,
        double,
        std::string,
        Array,
        Object>;

    Storage m_Value;
};

struct pf_JsonParseOptions
{
    std::size_t maxInputBytes = 16U * 1024U * 1024U;
    std::size_t maxDepth = 128U;
    std::size_t maxContainerEntries = 1000000U;
    bool rejectDuplicateObjectKeys = true;
};

class pf_Json
{
public:
    /** Parse strict JSON from memory. */
    static pf_Status parse(
        std::string_view input,
        pf_JsonValue& output,
        const pf_JsonParseOptions& options = pf_JsonParseOptions());

    /** Parse a JSON file with a bounded size. */
    static pf_Status readFile(
        const std::string& fileName,
        pf_JsonValue& output,
        const pf_JsonParseOptions& options = pf_JsonParseOptions());

    /**
     * Write JSON to a file.  When atomicWrite is true, a temporary sibling
     * file is flushed first and then renamed into place.
     */
    static pf_Status writeFile(
        const std::string& fileName,
        const pf_JsonValue& value,
        bool overwrite = true,
        bool atomicWrite = true,
        int indent = 2);

    /** Apply an RFC 6902 JSON Patch transactionally to target. */
    static pf_Status applyPatch(
        pf_JsonValue& target,
        const pf_JsonValue& patch,
        std::vector<std::string>* changedPointers = nullptr);

    /** Apply RFC 7396 JSON Merge Patch to target. */
    static pf_Status applyMergePatch(
        pf_JsonValue& target,
        const pf_JsonValue& patch,
        std::vector<std::string>* changedPointers = nullptr);

    /** Escape one JSON Pointer token (RFC 6901). */
    static std::string escapePointerToken(std::string_view token);

    /** Decode a JSON Pointer into unescaped tokens. */
    static pf_Status decodePointer(
        std::string_view pointer,
        std::vector<std::string>& tokens);

    /** SHA-256 of deterministic compact JSON, returned as 64 lowercase hex digits. */
    static std::string contentHash(const pf_JsonValue& value);
};
