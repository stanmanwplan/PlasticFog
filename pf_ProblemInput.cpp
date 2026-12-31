//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_ProblemInput.h"

// The ONE function the codec and every engine's caps() share.
#include "pf_EngineCapabilityFacts.h"

// HEADER-ONLY, and it brings in <dlfcn.h> and nothing else --
// no COIN-OR, no HiGHS, no engine layer. That is what keeps pf_problem_input
// the dependency-free codec library it is while letting it answer a question
// about a shared object that is never linked. See the we/e block in
// CMakeLists.txt for the two alternatives that were considered and rejected.
#include "pf_CuOptProbe.h"

#include "pf_Hash.h"
#include "pf_BoundedInputFile.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iomanip>
#include <limits>
#include <set>
#include <sstream>
#include <unordered_map>
#include <utility>

#if defined(_WIN32)
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#else
#  include <limits.h>
#  include <unistd.h>
#endif

namespace
{

using Object = pf_JsonValue::Object;
using Array = pf_JsonValue::Array;

pf_Error makeError(
    pf_ErrorCategory category,
    const char* code,
    std::string message,
    pf_ErrorContext context = {})
{
    pf_Error error;
    error.severity = pf_ErrorSeverity::Error;
    error.category = category;
    error.code = code ? code : pf_ErrorCodes::GeneralFailure;
    error.message = std::move(message);
    error.context = std::move(context);
    return error;
}

pf_Status reportStatus(const pf_ProblemInput_Report& report)
{
    if (report.ok())
    {
        return pf_Status::success();
    }

    pf_ErrorContext context;
    context.details["error_count"] = std::to_string(report.errorCount());
    context.details["warning_count"] = std::to_string(report.warningCount());
    for (const auto& diagnostic : report.diagnostics())
    {
        if (diagnostic.level == pf_ProblemInput_DiagnosticLevel::Error)
        {
            context.details["pointer"] = diagnostic.pointer;
            context.details["diagnostic_code"] = diagnostic.code;
            return pf_Status::failure(makeError(
                pf_ErrorCategory::Validation,
                pf_ErrorCodes::InvalidData,
                diagnostic.message,
                std::move(context)));
        }
    }
    return pf_Status::failure(makeError(
        pf_ErrorCategory::Validation,
        pf_ErrorCodes::InvalidData,
        "Problem-input validation failed.",
        std::move(context)));
}

std::string joinPointer(const std::string& base, std::string_view token)
{
    return base + "/" + pf_Json::escapePointerToken(token);
}

bool isStableId(std::string_view value) noexcept
{
    if (value.empty())
    {
        return false;
    }
    for (const unsigned char ch : value)
    {
        if (std::isalnum(ch) == 0 && ch != '_' && ch != '.' && ch != '-')
        {
            return false;
        }
    }
    return true;
}

}  // namespace

bool pf_ProblemInput::isStableIdentifier(std::string_view value) noexcept
{
    return isStableId(value);
}

namespace
{

bool isCapabilityName(std::string_view value) noexcept
{
    return isStableId(value);
}

std::string lowerAscii(std::string value)
{
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return value;
}

void checkAllowedProperties(
    const Object& object,
    std::initializer_list<const char*> allowed,
    const std::string& pointer,
    pf_ProblemInput_Report& report,
    bool rejectUnknown)
{
    if (!rejectUnknown)
    {
        return;
    }
    std::set<std::string> names;
    for (const char* name : allowed)
    {
        names.emplace(name);
    }
    for (const auto& item : object)
    {
        if (names.find(item.first) == names.end())
        {
            report.error(
                joinPointer(pointer, item.first),
                "schema.unknown_property",
                "The property is not defined by this schema version.");
        }
    }
}

const pf_JsonValue* optionalMember(const Object& object, const char* name)
{
    const auto iterator = object.find(name);
    return iterator == object.end() ? nullptr : &iterator->second;
}

const pf_JsonValue* requiredMember(
    const Object& object,
    const char* name,
    const std::string& pointer,
    pf_ProblemInput_Report& report)
{
    const pf_JsonValue* value = optionalMember(object, name);
    if (!value)
    {
        report.error(
            joinPointer(pointer, name),
            "schema.required",
            "A required property is missing.");
    }
    return value;
}

const Object* expectObject(
    const pf_JsonValue* value,
    const std::string& pointer,
    pf_ProblemInput_Report& report,
    bool required = true)
{
    if (!value)
    {
        if (required)
        {
            report.error(pointer, "schema.required", "A required object is missing.");
        }
        return nullptr;
    }
    if (!value->isObject())
    {
        report.error(pointer, "schema.type", "An object is required.");
        return nullptr;
    }
    return &value->asObject();
}

const Array* expectArray(
    const pf_JsonValue* value,
    const std::string& pointer,
    pf_ProblemInput_Report& report,
    bool required = true)
{
    if (!value)
    {
        if (required)
        {
            report.error(pointer, "schema.required", "A required array is missing.");
        }
        return nullptr;
    }
    if (!value->isArray())
    {
        report.error(pointer, "schema.type", "An array is required.");
        return nullptr;
    }
    return &value->asArray();
}

bool readString(
    const pf_JsonValue* value,
    const std::string& pointer,
    std::string& output,
    pf_ProblemInput_Report& report,
    bool required = true,
    bool allowEmpty = false)
{
    if (!value)
    {
        if (required)
        {
            report.error(pointer, "schema.required", "A required string is missing.");
        }
        return false;
    }
    if (!value->isString())
    {
        report.error(pointer, "schema.type", "A string is required.");
        return false;
    }
    output = value->asString();
    if (!allowEmpty && output.empty())
    {
        report.error(pointer, "schema.min_length", "The string must not be empty.");
        return false;
    }
    return true;
}

bool readBool(
    const pf_JsonValue* value,
    const std::string& pointer,
    bool& output,
    pf_ProblemInput_Report& report,
    bool required = true)
{
    if (!value)
    {
        if (required)
        {
            report.error(pointer, "schema.required", "A required Boolean is missing.");
        }
        return false;
    }
    if (!value->isBoolean())
    {
        report.error(pointer, "schema.type", "A Boolean is required.");
        return false;
    }
    output = value->asBoolean();
    return true;
}

bool readUInt64(
    const pf_JsonValue* value,
    const std::string& pointer,
    std::uint64_t& output,
    pf_ProblemInput_Report& report,
    bool required = true)
{
    if (!value)
    {
        if (required)
        {
            report.error(pointer, "schema.required", "A required nonnegative integer is missing.");
        }
        return false;
    }
    if (!value->tryGetUInt64(output))
    {
        report.error(pointer, "schema.type", "A nonnegative 64-bit integer is required.");
        return false;
    }
    return true;
}

bool serviceIdInRange(
    std::uint64_t id,
    const std::string& pointer,
    const std::string& what,
    pf_ProblemInput_Report& report)
{
    if (id <= kMaxServiceId) return true;
    report.error(
        pointer,
        "placement.service_id_out_of_range",
        what + " " + std::to_string(id) + " exceeds 9223372036854775807 (2^63-1), the largest id "
            "the service registry stores: it keeps ids as signed 64-bit SQLite integers, so a "
            "larger one would be negative inside SQL. Choose an id at or below "
            "9223372036854775807.");
    return false;
}

bool readUInt32(
    const pf_JsonValue* value,
    const std::string& pointer,
    std::uint32_t& output,
    pf_ProblemInput_Report& report,
    bool required = true)
{
    std::uint64_t converted = 0U;
    if (!readUInt64(value, pointer, converted, report, required))
    {
        return false;
    }
    if (converted > std::numeric_limits<std::uint32_t>::max())
    {
        report.error(pointer, "schema.maximum", "The integer exceeds the 32-bit unsigned range.");
        return false;
    }
    output = static_cast<std::uint32_t>(converted);
    return true;
}

bool readDouble(
    const pf_JsonValue* value,
    const std::string& pointer,
    double& output,
    pf_ProblemInput_Report& report,
    bool required = true)
{
    if (!value)
    {
        if (required)
        {
            report.error(pointer, "schema.required", "A required number is missing.");
        }
        return false;
    }
    if (!value->tryGetDouble(output) || !std::isfinite(output))
    {
        report.error(pointer, "schema.type", "A finite number is required.");
        return false;
    }
    return true;
}

void readMetadata(
    const pf_JsonValue* value,
    const std::string& pointer,
    pf_JsonValue& output,
    pf_ProblemInput_Report& report)
{
    if (!value)
    {
        output = pf_JsonValue::object();
        return;
    }
    if (!value->isObject())
    {
        report.error(pointer, "schema.type", "Metadata must be an object.");
        output = pf_JsonValue::object();
        return;
    }
    output = *value;
}

bool readStableId(
    const pf_JsonValue* value,
    const std::string& pointer,
    std::string& output,
    pf_ProblemInput_Report& report,
    bool required = true)
{
    if (!readString(value, pointer, output, report, required, false))
    {
        return false;
    }
    if (!isStableId(output))
    {
        report.error(
            pointer,
            "schema.id_pattern",
            "IDs may contain only letters, digits, underscore, period, and hyphen.");
        return false;
    }
    return true;
}

bool isAbsolutePath(std::string_view path) noexcept
{
    if (path.empty()) return false;
    if (path.front() == '/' || path.front() == '\\') return true;
    return path.size() >= 2U && std::isalpha(static_cast<unsigned char>(path[0])) != 0 && path[1] == ':';
}

bool safeRelativePath(std::string_view path) noexcept
{
    if (path.empty() || isAbsolutePath(path))
    {
        return false;
    }
    std::string component;
    for (std::size_t index = 0; index <= path.size(); ++index)
    {
        const char ch = index < path.size() ? path[index] : '/';
        if (ch == '/' || ch == '\\')
        {
            if (component == "..") return false;
            if (component.empty() && index != path.size()) return false;
            component.clear();
        }
        else
        {
            component.push_back(ch);
        }
    }
    return path.find('\0') == std::string_view::npos;
}

std::string normalizePath(std::string path)
{
    std::replace(path.begin(), path.end(), '\\', '/');
    std::vector<std::string> components;
    std::size_t start = 0U;
    const bool leadingSlash = !path.empty() && path.front() == '/';
    while (start <= path.size())
    {
        const std::size_t slash = path.find('/', start);
        const std::size_t end = slash == std::string::npos ? path.size() : slash;
        const std::string component = path.substr(start, end - start);
        if (!component.empty() && component != ".")
        {
            if (component == ".." && !components.empty() && components.back() != "..")
            {
                components.pop_back();
            }
            else
            {
                components.push_back(component);
            }
        }
        if (slash == std::string::npos) break;
        start = slash + 1U;
    }
    std::string result = leadingSlash ? "/" : "";
    for (std::size_t index = 0; index < components.size(); ++index)
    {
        if (!result.empty() && result.back() != '/') result.push_back('/');
        result += components[index];
    }
    if (result.empty()) result = ".";
    return result;
}

std::string joinPath(const std::string& root, const std::string& relative)
{
    if (root.empty() || root == ".") return normalizePath(relative);
    if (root.back() == '/' || root.back() == '\\') return normalizePath(root + relative);
    return normalizePath(root + "/" + relative);
}

std::string parentDirectory(const std::string& path)
{
    const std::size_t separator = path.find_last_of("/\\");
    if (separator == std::string::npos) return ".";
    if (separator == 0U) return path.substr(0U, 1U);
    return path.substr(0U, separator);
}

bool canonicalPath(const std::string& path, std::string& output)
{
#if defined(_WIN32)
    // _fullpath() normalizes text but does not resolve junctions or symbolic
    // links.  Resolve the opened object instead so sourceRoot confinement has
    // the same meaning on Windows as realpath() provides on POSIX systems.
    HANDLE handle = CreateFileA(
        path.c_str(),
        0,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS,
        nullptr);
    if (handle == INVALID_HANDLE_VALUE) return false;

    const DWORD flags = FILE_NAME_NORMALIZED | VOLUME_NAME_DOS;
    const DWORD required = GetFinalPathNameByHandleA(handle, nullptr, 0U, flags);
    if (required == 0U)
    {
        CloseHandle(handle);
        return false;
    }
    std::vector<char> buffer(static_cast<std::size_t>(required) + 1U, '\0');
    const DWORD written = GetFinalPathNameByHandleA(
        handle,
        buffer.data(),
        static_cast<DWORD>(buffer.size()),
        flags);
    CloseHandle(handle);
    if (written == 0U || written >= buffer.size()) return false;

    std::string resolved(buffer.data(), static_cast<std::size_t>(written));
    const std::string longUncPrefix = "\\\\?\\UNC\\";
    const std::string longPathPrefix = "\\\\?\\";
    if (resolved.compare(0U, longUncPrefix.size(), longUncPrefix) == 0)
    {
        resolved = "\\\\" + resolved.substr(longUncPrefix.size());
    }
    else if (resolved.compare(0U, longPathPrefix.size(), longPathPrefix) == 0)
    {
        resolved.erase(0U, longPathPrefix.size());
    }
    output = lowerAscii(normalizePath(std::move(resolved)));
    return true;
#else
    char* resolved = realpath(path.c_str(), nullptr);
    if (!resolved) return false;
    output = normalizePath(resolved);
    std::free(resolved);
    return true;
#endif
}

bool canonicalPathWithinRoot(const std::string& root, const std::string& canonicalFile)
{
    std::string canonicalRoot;
    if (!canonicalPath(root.empty() ? "." : root, canonicalRoot)) return false;
    if (canonicalFile == canonicalRoot) return true;
    if (!canonicalRoot.empty() && canonicalRoot.back() != '/') canonicalRoot.push_back('/');
    return canonicalFile.size() > canonicalRoot.size() &&
           canonicalFile.compare(0U, canonicalRoot.size(), canonicalRoot) == 0;
}

bool readBoundedFile(
    const std::string& path,
    std::size_t maxBytes,
    std::string& output,
    std::string& error)
{
    // opened without waiting and read only as a regular file within the limit
    switch (pf_ReadBoundedInputFile(path, maxBytes, output))
    {
    case pf_InputFileOutcome::Read:
        return true;
    case pf_InputFileOutcome::NotRegular:
        error = "The referenced input must name a regular file.";
        return false;
    case pf_InputFileOutcome::OpenFailed:
        error = "The referenced file could not be opened.";
        return false;
    case pf_InputFileOutcome::TooLarge:
        error = "The referenced file exceeds the configured size limit.";
        return false;
    case pf_InputFileOutcome::ReadFailed:
        break;
    }
    error = "The referenced file could not be read completely.";
    return false;
}

void validateZimplContent(
    const pf_ProblemModelSpec& model,
    const std::string& pointer,
    pf_ProblemInput_Report& report,
    bool checkMarkers)
{
    const std::string& source = model.source.resolvedContent;
    if (source.empty())
    {
        report.error(pointer + "/source", "model.empty", "A model source must not be empty.");
        return;
    }
    if (source.find('\0') != std::string::npos)
    {
        report.error(pointer + "/source", "model.nul_byte", "A model source contains a NUL byte.");
    }
    if (!checkMarkers) return;

    const std::string beginMarker = "#@begin_constraints";
    const std::string endMarker = "#@end_constraints";
    int depth = 0;
    bool foundAny = false;
    bool firstLineReported = false;
    std::size_t lineNumber = 1U;
    std::size_t lineStart = 0U;
    while (lineStart <= source.size())
    {
        const std::size_t newline = source.find('\n', lineStart);
        const std::size_t lineEnd = newline == std::string::npos
            ? source.size()
            : newline;
        std::string_view line(source.data() + lineStart, lineEnd - lineStart);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1U);

        const bool containsBegin = line.find(beginMarker) != std::string_view::npos;
        const bool containsEnd = line.find(endMarker) != std::string_view::npos;
        if ((containsBegin || containsEnd) && lineNumber == 1U &&
            containsBegin && !firstLineReported)
        {
            report.error(
                pointer + "/source",
                "zimpl.marker_first_line",
                "#@begin_constraints must not be the first line because the current OverallProblem listener recognizes it only after a line break.");
            firstLineReported = true;
        }
        if (containsBegin && line != beginMarker)
        {
            report.error(
                pointer + "/source",
                "zimpl.marker_line",
                "Line " + std::to_string(lineNumber) +
                    " contains #@begin_constraints but is not exactly that directive; leading, trailing, or additional characters are not supported by the current listener.");
        }
        if (containsEnd && line != endMarker)
        {
            report.error(
                pointer + "/source",
                "zimpl.marker_line",
                "Line " + std::to_string(lineNumber) +
                    " contains #@end_constraints but is not exactly that directive; leading, trailing, or additional characters are not supported by the current listener.");
        }

        if (line == beginMarker)
        {
            foundAny = true;
            if (depth != 0)
            {
                report.error(
                    pointer + "/source",
                    "zimpl.marker_nested",
                    "Constraint marker regions must not be nested.");
            }
            ++depth;
        }
        else if (line == endMarker)
        {
            foundAny = true;
            if (depth == 0)
            {
                report.error(
                    pointer + "/source",
                    "zimpl.marker_order",
                    "A #@end_constraints marker appears before its matching begin marker.");
            }
            else
            {
                --depth;
            }
        }

        if (newline == std::string::npos) break;
        lineStart = newline + 1U;
        ++lineNumber;
    }
    if (foundAny && depth != 0)
    {
        report.error(
            pointer + "/source",
            "zimpl.marker_pairing",
            "The #@begin_constraints and #@end_constraints markers are not paired.");
    }

    //-----------------------------------------------------------------------
    //  THE INCLUDE RULES (G7/Z10 and G8/Z11).
    //
    //  They are here rather than behind --deep because they are decidable from
    //  the MODEL TEXT ALONE and nothing in the tree violates them: 161 model
    //  bindings across the 59 fixture and golden documents (119 with
    //  resolvable text) and all 130 .zpl files in the tree show ZERO
    //  violations of either rule (measured).
    //
    //  They are gated by the SAME checkMarkers flag the rules above are, for
    //  the same reason: pf_Submit_Flow.cpp, runCommand(), reads a document
    //  embedded in a topology snapshot without resolving its resources, and a
    //  text rule has nothing to say about text it deliberately did not read.
    //
    //  Z10 -- the listener searches for "\ninclude", so an include on line 1
    //  is never found and never stripped, and it survives into EVERY child's
    //  prefix. Each child's compile then tries to include a template that is
    //  not among its staged files.
    //
    //  Z11 -- the listener takes the filename from the NEXT TWO DOUBLE QUOTES,
    //  wherever they are, so an include whose quotes are not on its own line
    //  silently adopts quoted text from further down the file. The convention is
    //  docs/design/zimpl_authoring_conventions.md's, and zimpl.include_line below
    //  enforces it: "Each include statement must specify a file name delimited by
    //  double quotes, and nothing else."
    //-----------------------------------------------------------------------
    {
        std::size_t includeLineNumber = 1U;
        std::size_t includeStart = 0U;
        while (includeStart <= source.size())
        {
            const std::size_t newline = source.find('\n', includeStart);
            const std::size_t lineEnd = newline == std::string::npos
                ? source.size()
                : newline;
            std::string_view raw(source.data() + includeStart, lineEnd - includeStart);
            if (!raw.empty() && raw.back() == '\r') raw.remove_suffix(1U);

            std::size_t firstNonBlank = 0U;
            while (firstNonBlank < raw.size() &&
                   (raw[firstNonBlank] == ' ' || raw[firstNonBlank] == '\t'))
            {
                ++firstNonBlank;
            }
            const std::string_view trimmed = raw.substr(firstNonBlank);

            if (trimmed.rfind("include", 0U) == 0U)
            {
                if (includeLineNumber == 1U)
                {
                    report.error(
                        pointer + "/source",
                        "zimpl.include_first_line",
                        "An include must not be the first line of a model: the current "
                        "OverallProblem listener searches for a NEWLINE followed by "
                        "'include', so a first-line include is never stripped and survives "
                        "into every child's prefixed source.");
                }
                // "include" then whitespace, then exactly one quoted name, then
                // ';' and nothing else. Anything looser is Z11's hole.
                std::size_t cursor = 7U;
                bool wellFormed = cursor < trimmed.size() &&
                    (trimmed[cursor] == ' ' || trimmed[cursor] == '\t');
                while (cursor < trimmed.size() &&
                       (trimmed[cursor] == ' ' || trimmed[cursor] == '\t'))
                {
                    ++cursor;
                }
                if (wellFormed && (cursor >= trimmed.size() || trimmed[cursor] != '"'))
                {
                    wellFormed = false;
                }
                if (wellFormed)
                {
                    const std::size_t closing = trimmed.find('"', cursor + 1U);
                    if (closing == std::string_view::npos || closing == cursor + 1U)
                    {
                        wellFormed = false;
                    }
                    else
                    {
                        std::size_t tail = closing + 1U;
                        while (tail < trimmed.size() &&
                               (trimmed[tail] == ' ' || trimmed[tail] == '\t'))
                        {
                            ++tail;
                        }
                        if (tail >= trimmed.size() || trimmed[tail] != ';') wellFormed = false;
                        ++tail;
                        while (tail < trimmed.size() &&
                               (trimmed[tail] == ' ' || trimmed[tail] == '\t'))
                        {
                            ++tail;
                        }
                        if (tail != trimmed.size()) wellFormed = false;
                    }
                }
                if (!wellFormed)
                {
                    report.error(
                        pointer + "/source",
                        "zimpl.include_line",
                        "Line " + std::to_string(includeLineNumber) +
                            " is an include whose quoted file name is not alone on it. The "
                            "current OverallProblem listener takes the name from the next "
                            "two double quotes WHEREVER THEY ARE, so an include written any "
                            "other way adopts quoted text from further down the file. Write "
                            "it as: include \"<file>.zpl\";");
                }
            }

            if (newline == std::string::npos) break;
            includeStart = newline + 1U;
            ++includeLineNumber;
        }
    }
}

void parseSource(
    const pf_JsonValue* value,
    const std::string& pointer,
    pf_ProblemTextSource& output,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options,
    bool sourceMayBeEmpty)
{
    output = pf_ProblemTextSource();
    const Object* object = expectObject(value, pointer, report);
    if (!object) return;
    checkAllowedProperties(
        *object,
        {"inline", "file", "sha256"},
        pointer,
        report,
        options.rejectUnknownProperties);
    const pf_JsonValue* inlineValue = optionalMember(*object, "inline");
    const pf_JsonValue* fileValue = optionalMember(*object, "file");
    if (const pf_JsonValue* hashValue = optionalMember(*object, "sha256"))
    {
        if (readString(hashValue, pointer + "/sha256", output.sha256, report) &&
            !pf_Hash::isSha256(output.sha256))
        {
            report.error(
                pointer + "/sha256",
                "schema.hash_format",
                "sha256 must contain exactly 64 lowercase hexadecimal characters.");
        }
    }
    if ((inlineValue != nullptr) == (fileValue != nullptr))
    {
        report.error(
            pointer,
            "schema.one_of",
            "A source must contain exactly one of 'inline' or 'file'.");
        return;
    }

    const auto verifyResolvedHash = [&]()
    {
        const std::string computed = pf_Hash::sha256(output.resolvedContent);
        if (!output.sha256.empty() && output.sha256 != computed)
        {
            report.error(
                pointer + "/sha256",
                "source.hash_mismatch",
                "The resolved resource bytes do not match the declared SHA-256 digest.");
        }
        output.sha256 = computed;
    };

    if (inlineValue)
    {
        output.kind = pf_SourceKind::Inline;
        if (readString(inlineValue, pointer + "/inline", output.inlineText, report, true, sourceMayBeEmpty))
        {
            output.resolvedContent = output.inlineText;
            output.resolvedPath.clear();
            verifyResolvedHash();
        }
        return;
    }

    output.kind = pf_SourceKind::File;
    if (!readString(fileValue, pointer + "/file", output.file, report, true, false)) return;
    if (!safeRelativePath(output.file))
    {
        report.error(
            pointer + "/file",
            "source.unsafe_path",
            "A source file path must be relative and must not contain '..', empty components, or an absolute path.");
        return;
    }
    // The graph map writes a module's file
    // name raw into a record the map reader splits on ',' and then on whitespace,
    // so `L0 sub.zpl` reaches the overall service as `L0` and a stray field.
    // Reported without returning: the file still resolves, so every other
    // rule (and the catalog's source coverage) sees the same bytes.
    {
        const std::size_t bad = output.file.find_first_of(" \t\n\r\f\v,");
        if (bad != std::string::npos)
        {
            const char ch = output.file[bad];
            const std::string named =
                ch == ' '  ? "a space" :
                ch == '\t' ? "a tab" :
                ch == ','  ? "a comma" : "a whitespace character";
            report.error(
                pointer + "/file",
                "resource.file_name_invalid",
                "The source file name '" + output.file + "' contains " + named +
                    ". The graph map carries a file name in a record it splits on commas and"
                    " whitespace, so the name would not survive the trip to the services. Rename"
                    " the file without whitespace or commas (for example with '_'); GMAP-1 will"
                    " lift the restriction.");
        }
    }
    if (!options.resolveExternalResources)
    {
        output.resolvedContent.clear();
        output.resolvedPath = joinPath(options.sourceRoot, output.file);
        return;
    }
    if (options.sourceRoot.empty())
    {
        report.error(
            pointer + "/file",
            "source.root_required",
            "A sourceRoot is required when resolving file-backed resources from an in-memory document.");
        return;
    }
    const std::string requestedPath = joinPath(options.sourceRoot, output.file);

    // Resolve and confine the path before reading.  Read the canonical target,
    // rather than the original potentially symlinked path, to close the simple
    // check-then-read escape window.
    std::string canonicalResolvedPath;
    if (!canonicalPath(requestedPath, canonicalResolvedPath))
    {
        report.error(
            pointer + "/file",
            "source.read_failed",
            "The referenced file does not exist or its path could not be resolved. Path: " +
                requestedPath);
        return;
    }
    if (!canonicalPathWithinRoot(options.sourceRoot, canonicalResolvedPath))
    {
        report.error(
            pointer + "/file",
            "source.root_escape",
            "The resolved source path escapes sourceRoot, including through a symbolic link or junction.");
        return;
    }
    output.resolvedPath = canonicalResolvedPath;

    std::string content;
    std::string error;
    if (!readBoundedFile(canonicalResolvedPath, options.maxResourceBytes, content, error))
    {
        report.error(pointer + "/file", "source.read_failed", error + " Path: " + canonicalResolvedPath);
        return;
    }
    output.resolvedContent = std::move(content);
    verifyResolvedHash();
}

bool parseNodeRole(std::string_view text, pf_ProblemNodeRole& output) noexcept
{
    if (text == "master") output = pf_ProblemNodeRole::Master;
    else if (text == "mid") output = pf_ProblemNodeRole::Mid;
    else if (text == "subproblem") output = pf_ProblemNodeRole::Subproblem;
    else return false;
    return true;
}

bool parseParadigm(std::string_view text, pf_DecompositionParadigm& output) noexcept
{
    if (text == "price_directed") output = pf_DecompositionParadigm::PriceDirected;
    else if (text == "resource_directed") output = pf_DecompositionParadigm::ResourceDirected;
    else return false;
    return true;
}

bool parseBinding(std::string_view text, pf_DecompositionBinding& output) noexcept
{
    if (text == "dantzig_wolfe") output = pf_DecompositionBinding::DantzigWolfe;
    else if (text == "lagrangian") output = pf_DecompositionBinding::Lagrangian;
    else if (text == "benders") output = pf_DecompositionBinding::Benders;
    else if (text == "primal_subgradient") output = pf_DecompositionBinding::PrimalSubgradient;
    else return false;
    return true;
}

bool parseDistribution(std::string_view text, pf_DataDistribution& output) noexcept
{
    if (text == "all_nodes") output = pf_DataDistribution::AllNodes;
    else if (text == "per_service_id") output = pf_DataDistribution::PerServiceId;
    else if (text == "local_only") output = pf_DataDistribution::LocalOnly;
    else return false;
    return true;
}

bool parseCouplingMode(std::string_view text, pf_CouplingDiscoveryMode& output) noexcept
{
    if (text == "authoring_convention") output = pf_CouplingDiscoveryMode::AuthoringConvention;
    else if (text == "side_declaration") output = pf_CouplingDiscoveryMode::SideDeclaration;
    else return false;
    return true;
}

bool parseCouplingKind(std::string_view text, pf_CouplingKind& output) noexcept
{
    if (text == "variable") output = pf_CouplingKind::Variable;
    else if (text == "constraint") output = pf_CouplingKind::Constraint;
    else if (text == "resource") output = pf_CouplingKind::Resource;
    else return false;
    return true;
}

bool parsePromotionRole(std::string_view text, pf_PromotionRole& output) noexcept
{
    if (text == "origin") output = pf_PromotionRole::Origin;
    else if (text == "pass_through") output = pf_PromotionRole::PassThrough;
    else if (text == "terminus") output = pf_PromotionRole::Terminus;
    else return false;
    return true;
}

bool parseUpdateMode(std::string_view text, pf_ProblemUpdateMode& output) noexcept
{
    if (text == "json_patch") output = pf_ProblemUpdateMode::JsonPatch;
    else if (text == "merge_patch") output = pf_ProblemUpdateMode::MergePatch;
    else if (text == "replace") output = pf_ProblemUpdateMode::Replace;
    else return false;
    return true;
}

bool parseInterrupt(std::string_view text, pf_InterruptDirective& output) noexcept
{
    if (text == "auto") output = pf_InterruptDirective::Auto;
    else if (text == "always") output = pf_InterruptDirective::Always;
    else if (text == "never") output = pf_InterruptDirective::Never;
    else return false;
    return true;
}

/**
 * Depth-first pre-order child index of one problem.  Boundaries are held in an
 * ordered map, so the vector for a parent is in boundary-ID order and every
 * traversal built on it is deterministic.
 */
std::map<std::string, std::vector<std::string>> childIndex(
    const pf_ProblemDefinition& problem)
{
    std::map<std::string, std::vector<std::string>> children;
    for (const auto& boundaryItem : problem.boundaries)
    {
        children[boundaryItem.second.parentNodeId].push_back(
            boundaryItem.second.childNodeId);
    }
    return children;
}

/**
 * Append nodeId and then its descendants in depth-first pre-order.  'seen'
 * carries across calls so overlapping targets expand once, and also terminates
 * the walk if a malformed definition ever presented a cycle here.
 */
void appendSubtree(
    const std::string& nodeId,
    const std::map<std::string, std::vector<std::string>>& children,
    std::set<std::string>& seen,
    std::vector<std::string>& output)
{
    std::vector<std::string> stack;
    stack.push_back(nodeId);
    while (!stack.empty())
    {
        const std::string current = std::move(stack.back());
        stack.pop_back();
        if (!seen.insert(current).second) continue;
        output.push_back(current);

        const auto childItem = children.find(current);
        if (childItem == children.end()) continue;
        for (auto iterator = childItem->second.rbegin();
             iterator != childItem->second.rend();
             ++iterator)
        {
            stack.push_back(*iterator);
        }
    }
}


bool readStringArray(
    const pf_JsonValue* value,
    const std::string& pointer,
    std::vector<std::string>& output,
    pf_ProblemInput_Report& report,
    bool required,
    bool stableIds,
    bool allowEmptyStrings = false)
{
    output.clear();
    if (!value)
    {
        if (required)
        {
            report.error(pointer, "schema.required", "A required array is missing.");
        }
        return !required;
    }
    const Array* array = expectArray(value, pointer, report);
    if (!array) return false;

    std::set<std::string> unique;
    for (std::size_t index = 0U; index < array->size(); ++index)
    {
        const std::string itemPointer = joinPointer(pointer, std::to_string(index));
        std::string text;
        if (!readString(&(*array)[index], itemPointer, text, report, true, allowEmptyStrings))
        {
            continue;
        }
        if (stableIds && !isStableId(text))
        {
            report.error(
                itemPointer,
                "schema.id_pattern",
                "The value may contain only letters, digits, underscore, period, and hyphen.");
            continue;
        }
        if (!unique.insert(text).second)
        {
            report.error(itemPointer, "schema.unique_items", "The array contains a duplicate value.");
            continue;
        }
        output.push_back(std::move(text));
    }
    return true;
}

/**
 * Read one placement.
 *
 * allowAuto is the ONLY difference between a placement and one of its own
 * alternatives, so both are read by this one function rather than by two that
 * could drift.  At depth 1 (inside an 'auto' list) 'auto' is not a legal
 * member: an alternative list whose entries were themselves alternative lists
 * has no defined try order.  That is refused BY NAME rather than reported as
 * an unknown property, because the author wrote a placement form that exists
 * and the useful diagnostic is the one that says auto may not nest.
 *
 * 'local' follows exactly that rule, twice over.
 *
 *   At depth 1 it is refused by name (placement.local_in_auto) rather than as
 *   an unknown property.  An 'auto' arm means "try this, and if it does not
 *   resolve try the next"; a local placement always resolves, so it could only
 *   ever be the last arm, and "no remote is found at submit, so solve
 *   locally" is a SUBMIT-TIME fallback distinct from the solve-time one the
 *   design records as phase two.  v1 does not state which it would be, so it
 *   refuses rather than picking.
 *
 *   Inside the local body, 'serviceIds' is likewise a KNOWN key in a wrong
 *   place: an author converting a binding from explicit to local writes it out
 *   of habit, and the useful diagnostic says a local block names no service,
 *   not that the property does not exist.  It is therefore admitted to the
 *   allowed set and refused by name (placement.local_service_ids_forbidden).
 *   The SCHEMA keeps localPlacement.additionalProperties false, exactly as
 *   placementAlternative has no 'auto' property while this function admits the
 *   key: the schema states the contract, the codec gives the diagnostic.
 */
void parsePlacementNode(
    const pf_JsonValue* value,
    const std::string& pointer,
    pf_PlacementSpec& output,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options,
    bool allowAuto)
{
    const Object* object = expectObject(value, pointer, report);
    if (!object) return;
    // 'auto' stays in the allowed set at BOTH depths on purpose: at depth 1 it
    // is rejected below with placement.auto_nested, which names what to do,
    // rather than with schema.unknown_property, which would imply the key does
    // not exist.
    // 'local' stays in the allowed set at BOTH depths for the same reason
    // 'auto' does: at depth 1 it is rejected below with placement.local_in_auto.
    checkAllowedProperties(
        *object,
        {"explicit", "query", "spawn", "auto", "local"},
        pointer,
        report,
        options.rejectUnknownProperties);

    const pf_JsonValue* explicitValue = optionalMember(*object, "explicit");
    const pf_JsonValue* queryValue = optionalMember(*object, "query");
    const pf_JsonValue* spawnValue = optionalMember(*object, "spawn");
    const pf_JsonValue* autoValue = optionalMember(*object, "auto");
    const pf_JsonValue* localValue = optionalMember(*object, "local");

    if (!allowAuto && autoValue != nullptr)
    {
        report.error(
            pointer + "/auto",
            "placement.auto_nested",
            "An 'auto' alternative may not itself be an 'auto' list; a list of alternative "
            "lists has no defined try order. Flatten the alternatives into one list.");
        return;
    }
    if (!allowAuto && localValue != nullptr)
    {
        report.error(
            pointer + "/local",
            "placement.local_in_auto",
            "A 'local' placement may not be an 'auto' alternative. An alternative is tried "
            "and may fail to resolve; a local placement always resolves, so it could only be "
            "the last arm, and 'no remote was found, so solve in the parent' is a submit-time "
            "fallback this version does not define. State the placement as 'local' directly.");
        return;
    }

    const int presentCount = (explicitValue != nullptr ? 1 : 0) +
                             (queryValue != nullptr ? 1 : 0) +
                             (spawnValue != nullptr ? 1 : 0) +
                             (allowAuto && localValue != nullptr ? 1 : 0) +
                             (allowAuto && autoValue != nullptr ? 1 : 0);
    if (presentCount != 1)
    {
        report.error(
            pointer,
            "schema.one_of",
            allowAuto
                ? "Placement must contain exactly one of 'explicit', 'query', 'spawn', 'local', or 'auto'."
                : "A placement alternative must contain exactly one of 'explicit', 'query', or 'spawn'.");
        return;
    }

    if (localValue)
    {
        output = pf_PlacementSpec();
        output.mode = pf_PlacementSpec::Mode::Local;
        const std::string localPointer = pointer + "/local";
        const Object* localObject = expectObject(localValue, localPointer, report);
        if (!localObject) return;
        checkAllowedProperties(
            *localObject,
            {"blockId", "serviceIds"},
            localPointer,
            report,
            options.rejectUnknownProperties);

        if (optionalMember(*localObject, "serviceIds") != nullptr)
        {
            report.error(
                localPointer + "/serviceIds",
                "placement.local_service_ids_forbidden",
                "A local placement binds no service, so it names none. Remove 'serviceIds' and "
                "keep 'blockId', which is the integer that names this block in the models; or "
                "state the placement as 'explicit' if the solve is meant to run on a service.");
        }

        const pf_JsonValue* blockIdValue = optionalMember(*localObject, "blockId");
        if (!blockIdValue)
        {
            report.error(
                localPointer + "/blockId",
                "placement.local_missing_block_id",
                "A local placement requires an integer 'blockId': the number that names this "
                "block inside the models and in every report, exactly as a service id names a "
                "remote block. Nothing mints it -- it is the id the author already wrote into "
                "the model text and the per-service-id data.");
            return;
        }
        // A non-integer blockId is a TYPE error and is reported as one by
        // readUInt64 (schema.type), exactly as a non-integer service id is on
        // the explicit arm. The two arms carry the same zero check for the same
        // reason: the schema's minimum is 1, and 0 is the value that would read
        // back as "no id at all".
        if (!readUInt64(blockIdValue, localPointer + "/blockId", output.localBlockId, report)) return;
        if (output.localBlockId == 0U)
        {
            report.error(
                localPointer + "/blockId",
                "schema.minimum",
                "A local block ID must be greater than zero.");
        }
        // A local block id shares the service-id namespace.
        (void)serviceIdInRange(output.localBlockId, localPointer + "/blockId", "The local block ID", report);
        return;
    }

    if (spawnValue)
    {
        output = pf_PlacementSpec();
        output.mode = pf_PlacementSpec::Mode::Spawn;
        const std::string spawnPointer = pointer + "/spawn";
        const Object* spawnObject = expectObject(spawnValue, spawnPointer, report);
        if (!spawnObject) return;
        checkAllowedProperties(
            *spawnObject,
            {"count", "options"},
            spawnPointer,
            report,
            options.rejectUnknownProperties);
        if (const pf_JsonValue* count = optionalMember(*spawnObject, "count"))
        {
            readUInt32(count, spawnPointer + "/count", output.spawn.count, report);
            if (output.spawn.count == 0U)
            {
                report.error(
                    spawnPointer + "/count",
                    "schema.minimum",
                    "A spawn count must be at least one.");
            }
        }
        if (const pf_JsonValue* spawnOptions = optionalMember(*spawnObject, "options"))
        {
            // Opaque by contract, exactly as solver options are: the shape
            // belongs to the launcher, so only the container type is checked.
            if (!spawnOptions->isObject())
            {
                report.error(spawnPointer + "/options", "schema.type", "Spawn options must be an object.");
            }
            else
            {
                output.spawn.options = *spawnOptions;
            }
        }
        return;
    }

    if (allowAuto && autoValue)
    {
        output = pf_PlacementSpec();
        output.mode = pf_PlacementSpec::Mode::Auto;
        const std::string autoPointer = pointer + "/auto";
        const Array* alternatives = expectArray(autoValue, autoPointer, report);
        if (!alternatives) return;
        if (alternatives->empty())
        {
            report.error(
                autoPointer,
                "placement.auto_empty",
                "An 'auto' placement must name at least one alternative; an empty list names "
                "no placement at all.");
            return;
        }
        if (alternatives->size() > 4U)
        {
            report.error(
                autoPointer,
                "schema.max_items",
                "An 'auto' placement may name at most four alternatives; a longer list needs a "
                "search strategy this version does not state.");
        }
        for (std::size_t index = 0U; index < alternatives->size(); ++index)
        {
            pf_PlacementSpec alternative;
            parsePlacementNode(
                &(*alternatives)[index],
                autoPointer + "/" + std::to_string(index),
                alternative,
                report,
                options,
                false);
            output.alternatives.push_back(std::move(alternative));
        }
        return;
    }

    if (explicitValue)
    {
        output = pf_PlacementSpec();
        output.mode = pf_PlacementSpec::Mode::Explicit;
        const std::string explicitPointer = pointer + "/explicit";
        const Object* explicitObject = expectObject(explicitValue, explicitPointer, report);
        if (!explicitObject) return;
        checkAllowedProperties(
            *explicitObject,
            {"serviceIds"},
            explicitPointer,
            report,
            options.rejectUnknownProperties);
        const Array* serviceIds = expectArray(
            requiredMember(*explicitObject, "serviceIds", explicitPointer, report),
            explicitPointer + "/serviceIds",
            report);
        if (!serviceIds) return;
        if (serviceIds->empty())
        {
            report.error(explicitPointer + "/serviceIds", "schema.min_items", "At least one service ID is required.");
        }
        std::set<std::uint64_t> unique;
        for (std::size_t index = 0U; index < serviceIds->size(); ++index)
        {
            const std::string itemPointer = explicitPointer + "/serviceIds/" + std::to_string(index);
            std::uint64_t serviceId = 0U;
            if (!readUInt64(&(*serviceIds)[index], itemPointer, serviceId, report)) continue;
            if (serviceId == 0U)
            {
                report.error(itemPointer, "schema.minimum", "A service ID must be greater than zero.");
                continue;
            }
            if (!serviceIdInRange(serviceId, itemPointer, "The service ID", report)) continue;
            if (!unique.insert(serviceId).second)
            {
                report.error(itemPointer, "schema.unique_items", "The service ID is duplicated.");
                continue;
            }
            output.explicitServiceIds.push_back(serviceId);
        }
        return;
    }

    output = pf_PlacementSpec();
    output.mode = pf_PlacementSpec::Mode::Query;
    const std::string queryPointer = pointer + "/query";
    const Object* queryObject = expectObject(queryValue, queryPointer, report);
    if (!queryObject) return;
    checkAllowedProperties(
        *queryObject,
        {"type", "count", "requireCapabilities", "availableOnly", "selection"},
        queryPointer,
        report,
        options.rejectUnknownProperties);

    readString(requiredMember(*queryObject, "type", queryPointer, report),
               queryPointer + "/type", output.query.type, report);
    readUInt32(requiredMember(*queryObject, "count", queryPointer, report),
               queryPointer + "/count", output.query.count, report);
    if (output.query.count == 0U)
    {
        report.error(queryPointer + "/count", "schema.minimum", "A placement query count must be at least one.");
    }
    readStringArray(optionalMember(*queryObject, "requireCapabilities"),
                    queryPointer + "/requireCapabilities",
                    output.query.requireCapabilities,
                    report,
                    false,
                    true);
    if (const pf_JsonValue* available = optionalMember(*queryObject, "availableOnly"))
    {
        readBool(available, queryPointer + "/availableOnly", output.query.availableOnly, report);
    }
    if (const pf_JsonValue* selection = optionalMember(*queryObject, "selection"))
    {
        readString(selection, queryPointer + "/selection", output.query.selection, report);
        if (output.query.selection != "any" && output.query.selection != "least_loaded" &&
            output.query.selection != "newest")
        {
            report.error(
                queryPointer + "/selection",
                "schema.enum",
                "Selection must be 'any', 'least_loaded', or 'newest'.");
        }
    }
    for (std::size_t index = 0U; index < output.query.requireCapabilities.size(); ++index)
    {
        if (!isCapabilityName(output.query.requireCapabilities[index]))
        {
            report.error(
                queryPointer + "/requireCapabilities/" + std::to_string(index),
                "schema.id_pattern",
                "A capability name has an invalid character.");
        }
    }
}

/** A service binding's placement: the top of the tree, where 'auto' is legal. */
void parsePlacement(
    const pf_JsonValue* value,
    const std::string& pointer,
    pf_PlacementSpec& output,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options)
{
    parsePlacementNode(value, pointer, output, report, options, true);
}

/**
 * The three keys of one limits object, each optional,
 * each a positive whole number inside the bound of the knob it stands in for:
 * replyTimeoutSeconds [1, 86400] (PF_SUBPROB_REPLY_TIMEOUT_SECONDS's clamp),
 * readinessSeconds [1, 3600], innerIterationBound at least 1. The caller has
 * refused unknown keys already. The engine and inner TIME
 * limits, engineTimeLimitSeconds and innerTimeLimitSeconds, each [1, 86400].
 * A master's pricing-call ceiling, pricingCallCeiling, [1, 1000000000].
 */
void parseLimitValues(
    const Object& object,
    const std::string& pointer,
    pf_LimitValues& output,
    pf_ProblemInput_Report& report)
{
    const auto readBounded = [&](const char* name, std::uint64_t maximum, std::uint64_t& value)
    {
        const pf_JsonValue* member = optionalMember(object, name);
        if (member == nullptr) return false;
        const std::string memberPointer = pointer + "/" + name;
        if (!readUInt64(member, memberPointer, value, report)) return false;
        if (value < 1U)
        {
            report.error(memberPointer, "schema.minimum", std::string(name) + " must be at least 1.");
            return false;
        }
        if (value > maximum)
        {
            report.error(
                memberPointer,
                "schema.maximum",
                std::string(name) + " must be at most " + std::to_string(maximum) + ".");
            return false;
        }
        return true;
    };

    std::uint64_t value = 0U;
    if (readBounded("replyTimeoutSeconds", 86400U, value))
    {
        output.hasReplyTimeoutSeconds = true;
        output.replyTimeoutSeconds = static_cast<std::uint32_t>(value);
    }
    value = 0U;
    if (readBounded("readinessSeconds", 3600U, value))
    {
        output.hasReadinessSeconds = true;
        output.readinessSeconds = static_cast<std::uint32_t>(value);
    }
    value = 0U;
    if (readBounded("innerIterationBound", std::numeric_limits<std::uint64_t>::max(), value))
    {
        output.hasInnerIterationBound = true;
        output.innerIterationBound = value;
    }
    value = 0U;
    if (readBounded("engineTimeLimitSeconds", 86400U, value))
    {
        output.hasEngineTimeLimitSeconds = true;
        output.engineTimeLimitSeconds = static_cast<std::uint32_t>(value);
    }
    value = 0U;
    if (readBounded("innerTimeLimitSeconds", 86400U, value))
    {
        output.hasInnerTimeLimitSeconds = true;
        output.innerTimeLimitSeconds = static_cast<std::uint32_t>(value);
    }
    value = 0U;
    if (readBounded("pricingCallCeiling", 1000000000U, value))
    {
        output.hasPricingCallCeiling = true;
        output.pricingCallCeiling = value;
    }
}

/**
 * A binding's solver.limits: the three keys, and perServiceId,
 * the instance override, keyed by a service id in its one decimal spelling (no
 * sign, no leading zero), so two spellings of one override cannot hash apart.
 * Whether the binding is placed on that id is the builder's question: the
 * codec cannot see a query placement resolve.
 */
void parseSolverLimits(
    const pf_JsonValue* value,
    const std::string& pointer,
    pf_SolverLimits& output,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options)
{
    if (!value) return;
    const Object* object = expectObject(value, pointer, report);
    if (!object) return;
    checkAllowedProperties(
        *object,
        {"replyTimeoutSeconds", "readinessSeconds", "innerIterationBound", "engineTimeLimitSeconds",
         "innerTimeLimitSeconds", "pricingCallCeiling", "perServiceId"},
        pointer,
        report,
        options.rejectUnknownProperties);
    output.present = true;
    parseLimitValues(*object, pointer, output.values, report);

    const pf_JsonValue* instances = optionalMember(*object, "perServiceId");
    if (!instances) return;
    const std::string instancesPointer = pointer + "/perServiceId";
    const Object* instancesObject = expectObject(instances, instancesPointer, report);
    if (!instancesObject) return;
    for (const auto& item : *instancesObject)
    {
        const std::string itemPointer = joinPointer(instancesPointer, item.first);
        const std::string& key = item.first;
        const bool digits = !key.empty() && key.size() <= 19U && key[0] != '0' &&
            key.find_first_not_of("0123456789") == std::string::npos;
        if (!digits)
        {
            report.error(
                itemPointer,
                "schema.type",
                "A perServiceId key must be a service id: a positive decimal integer with no sign "
                "and no leading zero.");
            continue;
        }
        const std::uint64_t serviceId = std::strtoull(key.c_str(), nullptr, 10);
        if (!serviceIdInRange(serviceId, itemPointer, "The perServiceId key", report)) continue;
        const Object* valuesObject = expectObject(&item.second, itemPointer, report);
        if (!valuesObject) continue;
        checkAllowedProperties(
            *valuesObject,
            {"replyTimeoutSeconds", "readinessSeconds", "innerIterationBound", "engineTimeLimitSeconds",
             "innerTimeLimitSeconds", "pricingCallCeiling"},
            itemPointer,
            report,
            options.rejectUnknownProperties);
        pf_LimitValues values;
        parseLimitValues(*valuesObject, itemPointer, values, report);
        output.perServiceId[serviceId] = values;
    }
}

void parseModels(
    const pf_JsonValue* value,
    const std::string& pointer,
    std::map<std::string, pf_ProblemModelSpec>& output,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options)
{
    output.clear();
    const Object* object = expectObject(value, pointer, report);
    if (!object) return;
    if (object->empty())
    {
        report.error(pointer, "schema.min_properties", "At least one model is required.");
    }

    for (const auto& item : *object)
    {
        const std::string itemPointer = joinPointer(pointer, item.first);
        if (!isStableId(item.first))
        {
            report.error(itemPointer, "schema.id_pattern", "The model ID contains an invalid character.");
            continue;
        }
        const Object* modelObject = expectObject(&item.second, itemPointer, report);
        if (!modelObject) continue;
        checkAllowedProperties(
            *modelObject,
            {"language", "source", "metadata", "limits"},
            itemPointer,
            report,
            options.rejectUnknownProperties);

        pf_ProblemModelSpec model;
        model.id = item.first;
        if (const pf_JsonValue* language = optionalMember(*modelObject, "language"))
        {
            readString(language, itemPointer + "/language", model.language, report);
            model.language = lowerAscii(model.language);
        }
        if (model.language != "zimpl")
        {
            report.error(
                itemPointer + "/language",
                "model.language_unsupported",
                "This schema implementation currently accepts only the 'zimpl' model language.");
        }
        parseSource(requiredMember(*modelObject, "source", itemPointer, report),
                    itemPointer + "/source", model.source, report, options, false);
        readMetadata(optionalMember(*modelObject, "metadata"),
                     itemPointer + "/metadata", model.metadata, report);
        // The template default. No perServiceId here: a model
        // is placed nowhere, so an instance override on it names nothing.
        if (const pf_JsonValue* limits = optionalMember(*modelObject, "limits"))
        {
            const std::string limitsPointer = itemPointer + "/limits";
            if (const Object* limitsObject = expectObject(limits, limitsPointer, report))
            {
                checkAllowedProperties(
                    *limitsObject,
                    {"replyTimeoutSeconds", "readinessSeconds", "innerIterationBound",
                     "engineTimeLimitSeconds", "innerTimeLimitSeconds", "pricingCallCeiling"},
                    limitsPointer,
                    report,
                    options.rejectUnknownProperties);
                model.limitsPresent = true;
                parseLimitValues(*limitsObject, limitsPointer, model.limits, report);
            }
        }
        // Content validation applies to content that is actually resolved.
        // A non-resolving caller -- the --command path, reading the problem
        // document embedded in a topology snapshot to decide whether a node
        // exists -- deliberately never opens the referenced files, so an
        // externally sourced model has an empty resolvedContent BY REQUEST.
        // Reporting that as model.empty would make "I am reading this document
        // for its topology" indistinguishable from "this model is blank".
        //
        // This is the same deferral pf_ProblemTextSource::sha256 already
        // documents for the byte check ("offline/non-resolving callers defer
        // that byte check"), applied to the content check beside it. An INLINE
        // source is validated either way: nothing is deferred for it.
        const bool sourceWasResolvable =
            options.resolveExternalResources || model.source.kind == pf_SourceKind::Inline;
        if (sourceWasResolvable)
        {
            validateZimplContent(model, itemPointer, report, options.checkZimplMarkers);
        }
        output.emplace(model.id, std::move(model));
    }
}

void parseData(
    const pf_JsonValue* value,
    const std::string& pointer,
    std::map<std::string, pf_ProblemDataSpec>& output,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options)
{
    output.clear();
    if (!value) return;
    const Object* object = expectObject(value, pointer, report);
    if (!object) return;

    for (const auto& item : *object)
    {
        const std::string itemPointer = joinPointer(pointer, item.first);
        if (!isStableId(item.first))
        {
            report.error(itemPointer, "schema.id_pattern", "The data ID contains an invalid character.");
            continue;
        }
        const Object* dataObject = expectObject(&item.second, itemPointer, report);
        if (!dataObject) continue;
        checkAllowedProperties(
            *dataObject,
            {"format", "distribution", "source", "metadata"},
            itemPointer,
            report,
            options.rejectUnknownProperties);

        pf_ProblemDataSpec data;
        data.id = item.first;
        if (const pf_JsonValue* format = optionalMember(*dataObject, "format"))
        {
            readString(format, itemPointer + "/format", data.format, report);
            data.format = lowerAscii(data.format);
        }
        static const std::set<std::string> formats = {
            "zimpl_data", "json", "csv", "text", "opaque"};
        if (formats.find(data.format) == formats.end())
        {
            report.error(
                itemPointer + "/format",
                "schema.enum",
                "Data format must be zimpl_data, json, csv, text, or opaque.");
        }
        if (const pf_JsonValue* distribution = optionalMember(*dataObject, "distribution"))
        {
            std::string text;
            if (readString(distribution, itemPointer + "/distribution", text, report) &&
                !parseDistribution(text, data.distribution))
            {
                report.error(
                    itemPointer + "/distribution",
                    "schema.enum",
                    "Distribution must be all_nodes, per_service_id, or local_only.");
            }
        }
        parseSource(requiredMember(*dataObject, "source", itemPointer, report),
                    itemPointer + "/source", data.source, report, options, true);
        readMetadata(optionalMember(*dataObject, "metadata"),
                     itemPointer + "/metadata", data.metadata, report);
        // A PER_SERVICE_ID RESOURCE LISTS IDS
        // ONLY. The graph builder replaces its bytes with the document's own
        // subproblem ids, one per line (pf_ProblemGraph_Builder.cpp,
        // idsAsLines), so anything else an author wrote there is dropped
        // without a word. Lines are read the way the deep review reads a
        // per-service-id collection (pf_DeepCheck.cpp, subIdLines): split at
        // '\n', blanks, tabs, '\r' and '\n' trimmed, an empty line skipped.
        // Checked only where the content is resolved, as validateZimplContent is.
        if (data.distribution == pf_DataDistribution::PerServiceId &&
            (options.resolveExternalResources || data.source.kind == pf_SourceKind::Inline))
        {
            const std::string& content = data.source.resolvedContent;
            std::size_t start = 0U;
            std::size_t lineNumber = 1U;
            while (start <= content.size())
            {
                const std::size_t newline = content.find('\n', start);
                const std::size_t stop = (newline == std::string::npos) ? content.size() : newline;
                std::size_t a = start;
                std::size_t b = stop;
                while (a < b && (content[a] == ' ' || content[a] == '\t' || content[a] == '\r')) ++a;
                while (b > a && (content[b - 1U] == ' ' || content[b - 1U] == '\t' || content[b - 1U] == '\r')) --b;
                const std::string field = content.substr(a, b - a);
                if (!field.empty())
                {
                    const bool digitsOnly =
                        field.find_first_not_of("0123456789") == std::string::npos;
                    if (!digitsOnly)
                    {
                        report.error(
                            itemPointer + "/source",
                            "data.per_service_id_content",
                            "per_service_id data '" + data.id + "'" +
                                (data.source.file.empty() ? std::string() : " (" + data.source.file + ")") +
                                " line " + std::to_string(lineNumber) + " reads `" + field +
                                "`, which is not a single unsigned integer. The tree replaces a "
                                "per_service_id resource's content with the document's own service "
                                "ids, one per line, so anything else written there is discarded. "
                                "Write one id per line; data belongs in an all_nodes or local_only "
                                "resource.");
                    }
                    else
                    {
                        errno = 0;
                        char* end = nullptr;
                        const unsigned long long value = std::strtoull(field.c_str(), &end, 10);
                        const bool overflow = (errno == ERANGE);
                        if (overflow || !serviceIdInRange(value, itemPointer + "/source",
                                "per_service_id data '" + data.id + "' line " +
                                    std::to_string(lineNumber) + ": the id", report))
                        {
                            if (overflow)
                            {
                                report.error(
                                    itemPointer + "/source",
                                    "placement.service_id_out_of_range",
                                    "per_service_id data '" + data.id + "' line " +
                                        std::to_string(lineNumber) + ": the id " + field +
                                        " exceeds 9223372036854775807 (2^63-1), the largest id "
                                        "the service registry stores.");
                            }
                        }
                    }
                }
                if (newline == std::string::npos) break;
                start = newline + 1U;
                ++lineNumber;
            }
        }
        output.emplace(data.id, std::move(data));
    }
}

//--------------------------------------------------------------------------
// WHERE THE lp CAPABILITY ANSWER COMES FROM, AND WHY IT IS STATED HERE
// RATHER THAN IN pf_EngineCapabilityFacts.h.
//
// THE QUESTION. A solver.speculation block is legal only at a priceSubproblem
// bound to an engine that can solve an LP: a farm perturbs a REDUCED-COST
// VECTOR and asks the child to solve the perturbed view, and the perturbed
// view is an LP. So the codec has to answer "does this engine name have an LP
// path in this build" at validation time, exactly as the dual-ray rule
// answers "does this engine name produce a dual ray".
//
// WHY NOT pf_EngineCapabilityFacts.h. That header is not a copy of the caps
// table; it IS the definition, and what makes it so is that every
// pf_Engine_*::caps() sets its dualRays bit BY CALLING the function in it.
// An lp function added there without the five adapters calling it would be
// a SECOND TABLE that agrees today and drifts silently later -- precisely
// the failure that header exists to prevent, and worse than the local
// statement below because it would wear the header's authority without
// having earned it. So the fact is stated HERE, where it is consumed.
//
// THE VALUES, and the evidence for each, READ FROM THE ADAPTERS:
//
//   clp       TRUE   pf_Engine_Clp.cpp, caps()      caps.lp = true
//   highs     TRUE   pf_Engine_Highs.cpp, caps()    caps.lp = true
//   cbc       FALSE  pf_Engine_Cbc.cpp, caps()      caps.lp = false -- the adapter
//                    overrides solveMip() and nothing else, so an LP solve
//                    reaches the base class's refusal
//   symphony  TRUE   pf_Engine_Symphony.cpp, caps() caps.lp = true -- with a real
//                    solveLp() behind that bit
//   cuopt     TRUE   pf_Engine_CuOpt.cpp, caps()    caps.lp = true
//
// ANY OTHER NAME IS FALSE, and the two that reach this predicate in practice
// are `dip` and `custom`. Neither is an ENGINE in this build at all: dip is the
// coordinator exception (AlpsDecompModel selects its own IP solver and there is
// no adapter to ask), and custom names no adapter. An engine with no adapter
// has no caps(), so its caps do not include lp -- which is the same SAFE
// DIRECTION pf_EngineNameSupportsDualRays chose for the same reason. An unknown
// name treated as lp-capable would be ACCEPTED here and could not execute; an
// unknown name treated as lp-incapable is refused with a message that names the
// capability, which is a diagnosable five-minute correction.
//
// NOT MACHINE-DEPENDENT, deliberately. This asks what an engine CAN DO, never
// whether this machine can run it: cuopt answers TRUE here on a machine with no
// GPU and no library, because installing hardware must not widen or narrow a
// CAPABILITY answer. Availability is pf_ProblemInput::solverEngineIsExecutable()
// and is a different question asked in a different place.
//
// The name is the registry spelling -- lowercase, exactly as
// pf_ProblemInput::toString() emits it.
//--------------------------------------------------------------------------
bool solverEngineNameSupportsLp(const std::string& engineName)
{
    return engineName == "clp" ||
           engineName == "highs" ||
           engineName == "symphony" ||
           engineName == "cuopt";
}

/**
 * The solver.guarantee.certification.riderTimeout rules.
 *
 * WHAT THE BLOCK GOVERNS. A DEFERRING certification policy -- 'terminal_only'
 * or 'sampled' -- settles its proof debt by issuing a CERTIFY RIDER: an
 * ordinary reduced-costs exchange carrying cmd_CERTIFY, published to a child
 * and waited on (docs/design/speculative_farming.md s5.3.1). With no
 * riderTimeout block the master waits ONE full subproblem reply deadline --
 * pf_DecompApp::subprobReplyTimeoutSeconds(), PF_SUBPROB_REPLY_TIMEOUT_SECONDS
 * with a default of 600 seconds -- and when nothing arrives it leaves the claim
 * unsettled, with no retry and no exhaustion response. THAT IS THE ABSENT
 * SEMANTICS, and a document with no riderTimeout block gets exactly that.
 *
 * THE ORDER OF THE THREE STAGES IS PINNED, and it is the order this file
 * applies to speculation and to certification: LEGALITY, then
 * DOMAINS, then CAPABILITY.
 *
 *   (1) PAIRING -- semantic, never retires. A riderTimeout is a deadline on an
 *       exchange only a deferring policy performs. When it is unpaired the
 *       function RETURNS, so THE RATCHET STAYS SILENT: a block that is not
 *       legal here is not a capability this build is withholding, and saying
 *       both at once would tell the author their document would work in a
 *       later build when it would not.
 *   (2) DOMAINS -- semantic, never retires. A deadline of zero, a fractional
 *       or negative retry count and an invented exhaustion word are incomplete
 *       documents rather than withheld capabilities.
 *   (3) THE RATCHET -- entry T2 (onExhaustion 'degrade'), reached only by a
 *       block that passed both.
 *
 * WHY IT TAKES THE CERTIFICATION OBJECT RATHER THAN A MODE STRING. The pairing
 * rule must fire for a certification block that states NO policy at all, and
 * that block is refused (and returned from) before any mode has been read. The
 * function therefore peeks at policy/mode itself and never depends on the
 * caller having got that far. Passing a null certification object is the THIRD
 * pairing case -- a riderTimeout with no certification block around it, which
 * parseSolver checks for at the guarantee level.
 *
 * IT CARRIES WHAT IT VALIDATES.
 *
 * 'carriage' is the pf_SolverCertification an ACCEPTED block is written into,
 * and it is a STAGING object owned by validateSolverCertification() rather
 * than that function's own 'output'. A riderTimeout is read BEFORE the policy
 * is (see the caller, and the paragraph there explaining why), so a block
 * that is itself well formed can sit inside a certification that the policy
 * rules below go on to refuse. Writing straight into 'output' here would
 * carry a member of a REFUSED document, which pf_ProblemInput_Adversarial_Tests'
 * "a REFUSED policy carries NOTHING" case pins. The staging is copied across
 * only where 'present' is set, so the two carriages share ONE accepting path.
 *
 * It is a POINTER because the guarantee-level call site has no certification
 * to carry into: that call is the third pairing case and is always refused.
 */
void validateSolverRiderTimeout(
    const pf_JsonValue* riderTimeout,
    const std::string& pointer,
    const Object* certificationObject,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options,
    pf_SolverCertification* carriage)
{
    // AN ABSENT BLOCK CHANGES NOTHING, ANYWHERE. This is the whole of the
    // defaults-off proof: every document without the block takes this return.
    if (!riderTimeout) return;

    const std::size_t errorsOnEntry = report.errorCount();

    //----------------------------------------------------------------------
    // (1) THE PAIRING RULE. SEMANTIC, and it never retires.
    //
    // Only 'terminal_only' and 'sampled' issue riders. Mode 'always' certifies
    // every unproven claim inline and defers nothing, so it never waits on a
    // rider and has no deadline to state; an absent mode, an absent policy and
    // an absent certification block have nothing to pair with at all.
    //----------------------------------------------------------------------
    std::string pairedMode;
    if (certificationObject)
    {
        if (const pf_JsonValue* policy = optionalMember(*certificationObject, "policy"))
        {
            if (policy->isObject())
            {
                if (const pf_JsonValue* mode = optionalMember(policy->asObject(), "mode"))
                {
                    if (mode->isString()) pairedMode = mode->asString();
                }
            }
        }
    }

    if (pairedMode != "terminal_only" && pairedMode != "sampled")
    {
        report.error(
            pointer,
            "solver.rider_timeout_pairing",
            "A 'riderTimeout' is a deadline on the certify rider, and only a DEFERRING "
            "certification policy issues one. It requires a sibling 'policy' whose mode is "
            "'terminal_only' or 'sampled': beside mode 'always', inside a certification "
            "block that states no policy mode, or with no certification block around it at "
            "all, it times an exchange that never happens.");
        return;
    }

    const Object* object = expectObject(riderTimeout, pointer, report);
    if (!object) return;
    checkAllowedProperties(
        *object,
        {"deadlineSeconds", "retries", "onExhaustion"},
        pointer,
        report,
        options.rejectUnknownProperties);

    //----------------------------------------------------------------------
    // (2) THE DOMAINS. SEMANTIC, and they never retire.
    //
    // All three members are REQUIRED, with no defaults. A timeout contract
    // that left any of them unstated would be a contract the author did not
    // choose -- the grounds certification.policy.mode is required on, applied
    // to three fields with the same property. The reads pass required=false so
    // that requiredMember() is the ONE thing that reports a missing member.
    //----------------------------------------------------------------------
    double deadlineSeconds = 0.0;
    if (readDouble(requiredMember(*object, "deadlineSeconds", pointer, report),
                   pointer + "/deadlineSeconds", deadlineSeconds, report, false))
    {
        if (!(deadlineSeconds > 0.0))
        {
            report.error(
                pointer + "/deadlineSeconds",
                "solver.rider_timeout_domain",
                "A rider deadline must be greater than zero seconds. A deadline of zero or "
                "less names no wait at all, which is a different request rather than a fast "
                "one.");
        }
    }

    // 'retries' is read by hand rather than through readUInt64(), because
    // readUInt64() reports a fractional or negative count as schema.type and
    // the contract names solver.rider_timeout_domain for both. The three
    // branches are the three things a JSON number can be here.
    // At function scope so the ACCEPTING PATH at the foot of this function can
    // carry it -- as 'rate' and 'seedValue' are in
    // validateSolverCertification(), for the same reason.
    std::uint64_t retriesValue = 0U;
    if (const pf_JsonValue* retries = requiredMember(*object, "retries", pointer, report))
    {
        if (retries->isUnsignedInteger())
        {
            // Nonnegative by construction: nothing to refuse.
            retriesValue = retries->asUnsignedInteger();
        }
        else if (retries->isSignedInteger())
        {
            if (retries->asSignedInteger() < 0)
            {
                report.error(
                    pointer + "/retries",
                    "solver.rider_timeout_domain",
                    "A rider retry count must not be negative. Zero is the way to say that "
                    "the first deadline is also the last.");
            }
            else
            {
                // A nonnegative count that the JSON reader happened to type as
                // signed. Carried identically to the unsigned spelling above,
                // because 0 and 0 are one retry count however they were typed.
                retriesValue = static_cast<std::uint64_t>(retries->asSignedInteger());
            }
        }
        else if (retries->isNumber())
        {
            report.error(
                pointer + "/retries",
                "solver.rider_timeout_domain",
                "A rider retry count must be a whole number of attempts; a fractional count "
                "names no number of attempts at all.");
        }
        else
        {
            report.error(
                pointer + "/retries",
                "schema.type",
                "A nonnegative 64-bit integer is required.");
        }
    }

    std::string onExhaustion;
    if (readString(requiredMember(*object, "onExhaustion", pointer, report),
                   pointer + "/onExhaustion", onExhaustion, report, false))
    {
        if (onExhaustion != "fail_run" && onExhaustion != "degrade")
        {
            report.error(
                pointer + "/onExhaustion",
                "solver.rider_timeout_domain",
                "A rider exhaustion response must be fail_run or degrade. Neither of them "
                "may treat a timeout as a certification: silence is not proof.");
        }
    }

    //----------------------------------------------------------------------
    // (3) THE COMPATIBILITY RATCHET -- entry T2.
    //
    // Reached only by a block that is well formed AND well paired, which is
    // what this guard says. A malformed block has already been refused and
    // adding "and this build could not execute it anyway" to that refusal
    // would describe a document that does not exist.
    //
    // BOTH CHILDREN OF A TWO-CHILD DOCUMENT DRAW THEIR OWN ERROR, because this
    // function runs per service binding.
    //----------------------------------------------------------------------
    if (report.errorCount() != errorsOnEntry) return;

    //----------------------------------------------------------------------
    // onExhaustion 'fail_run' IS ACCEPTED: a well-formed, well-paired
    // fail_run block is written into pf_SolverCertification below, stamped
    // onto the master module by pf_ProblemGraph_Builder's boundary loop, read
    // back by pf_DecompApp::pfReadCertPolicies() and acted on by the master's
    // rider detector (lanes pfe006-rider-fail, pfe006-rider-recover and
    // pfe006-rider-departed).
    //
    // 'degrade' (T2) IS REFUSED, below.
    //----------------------------------------------------------------------
    if (onExhaustion == "degrade")
    {
        report.error(
            pointer,
            "solver.rider_timeout_not_executed",
            "The current runtime does not execute a rider-timeout response, and mid-run "
            "substitution on the failure-response machinery is not implemented: there is no "
            "way to swap what a run does on exhaustion once that run has started. The "
            "definition is valid and refused at submit. The refusal retires in a FUTURE "
            "campaign; NO PASS IS SCHEDULED to retire it.");
        return;
    }

    //----------------------------------------------------------------------
    // THE CARRIAGE, on the ACCEPTING PATH ONLY -- reached only after every
    // rule above has passed AND the one surviving ratchet entry has declined
    // to fire, so a refused block carries nothing and 'hasRiderTimeout' stays
    // false for it. This is validateSolverCertification()'s own accepting-path
    // discipline applied to the member that sits beside its policy.
    //
    // It writes into the caller's STAGING object rather than into the parsed
    // definition, because the accepting path for the certification AS A WHOLE
    // is the foot of that function and this rule runs before its policy rules
    // do. See this function's header.
    //----------------------------------------------------------------------
    if (carriage)
    {
        carriage->hasRiderTimeout = true;
        carriage->riderDeadlineSeconds = deadlineSeconds;
        carriage->riderRetries = retriesValue;
        carriage->riderOnExhaustion = onExhaustion;
    }
}

/**
 * The solver.guarantee.certification rules.
 *
 * This function CARRIES WHAT IT VALIDATES: all three modes EXECUTE, so the
 * block reaches the runtime. It is written into pf_SolverCertification on the
 * ACCEPTING PATH ONLY, after every rule below has passed, and emitted
 * canonically only when the document carried one. See
 * docs/design/sf_campaign_schema.md s2.2.
 *
 * None of these rules needs the ROLE or the ENGINE, which is why they live in
 * parseSolver's guarantee block beside the guarantee's own vocabulary rules
 * rather than in validateProblemSemantics.
 */
void validateSolverCertification(
    const pf_JsonValue* certification,
    const std::string& pointer,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options,
    pf_SolverCertification& output)
{
    // THE ACCEPTING PATH IS DEFINED BY THIS COUNT, and it is taken before
    // any rule below has run.
    //
    // The rules in this function REPORT AND CONTINUE rather than returning --
    // deliberately, because an author who got two things wrong should be told
    // about both. That makes "did anything refuse this block?" a question about
    // the report rather than about control flow, and a carriage placed at the
    // foot of the function without this guard would populate the struct for a
    // document that had just been refused, which
    // pf_ProblemInput_Adversarial_Tests' "a REFUSED policy carries NOTHING"
    // case pins.
    const std::size_t errorsOnEntry = report.errorCount();

    const Object* object = expectObject(certification, pointer, report);
    if (!object) return;
    checkAllowedProperties(
        *object, {"policy", "riderTimeout"}, pointer, report, options.rejectUnknownProperties);

    // The riderTimeout block, read HERE.
    //
    // PLACED BEFORE THE 'policy' READ DELIBERATELY, for the reason the
    // certification block itself is placed before 'onUncertified' a few hundred
    // lines below: the read beneath returns early when the policy is missing or
    // is not an object, and a rule that an unrelated document error can skip is
    // a rule that is sometimes not applied. One of the three PAIRING cases is
    // exactly "a certification block with no policy mode", so this rule has to
    // be reachable on the path where that read gives up.
    // THE STAGING OBJECT, and why the carriage is not
    // written straight into 'output' here.
    //
    // The rider rule is deliberately read BEFORE the policy is (the paragraph
    // above says why), and the accepting path for the certification AS A WHOLE
    // is the foot of this function. A block that is itself well formed can
    // therefore sit inside a certification that the policy rules below go on to
    // refuse. Parking the rider's values in a local and copying them across at
    // the foot puts BOTH carriages behind the SAME error-count guard, which is
    // what keeps "a REFUSED policy carries NOTHING" true of the rider member
    // as well as of the policy.
    pf_SolverCertification riderStaging;
    validateSolverRiderTimeout(
        optionalMember(*object, "riderTimeout"),
        pointer + "/riderTimeout",
        object,
        report,
        options,
        &riderStaging);

    const pf_JsonValue* policy = requiredMember(*object, "policy", pointer, report);
    if (!policy) return;
    const std::string policyPointer = pointer + "/policy";
    const Object* policyObject = expectObject(policy, policyPointer, report);
    if (!policyObject) return;
    checkAllowedProperties(
        *policyObject,
        {"mode", "sampleRate", "seed"},
        policyPointer,
        report,
        options.rejectUnknownProperties);

    std::string mode;
    bool modeKnown = false;
    if (readString(requiredMember(*policyObject, "mode", policyPointer, report),
                   policyPointer + "/mode", mode, report))
    {
        modeKnown = (mode == "always" || mode == "terminal_only" || mode == "sampled");
        if (!modeKnown)
        {
            report.error(
                policyPointer + "/mode",
                "schema.enum",
                "A certification policy mode must be always, terminal_only, or sampled.");
        }
    }

    // THE SAMPLE-RATE DOMAIN. A rate of zero is 'terminal_only' spelled a
    // second way and a rate above one is not a probability, so both ends are
    // refused rather than clamped: clamping would silently answer a question
    // the author got wrong.
    const pf_JsonValue* sampleRate = optionalMember(*policyObject, "sampleRate");
    // At function scope so the ACCEPTING PATH at the foot of this
    // function can carry it.
    double rate = 0.0;
    if (sampleRate)
    {
        if (readDouble(sampleRate, policyPointer + "/sampleRate", rate, report))
        {
            if (!(rate > 0.0))
            {
                report.error(
                    policyPointer + "/sampleRate",
                    "schema.minimum",
                    "A certification sampleRate must be greater than zero; a rate of zero "
                    "certifies nothing inline, which is mode 'terminal_only'.");
            }
            else if (!(rate <= 1.0))
            {
                report.error(
                    policyPointer + "/sampleRate",
                    "schema.maximum",
                    "A certification sampleRate must be at most one; a value above one is "
                    "not a probability.");
            }
        }
    }

    // At function scope for the same reason 'rate' is. An omitted
    // seed defaults to 0 and is then materialized, so two spellings of one
    // policy hash alike.
    std::uint64_t seedValue = 0U;
    if (const pf_JsonValue* seed = optionalMember(*policyObject, "seed"))
    {
        readUInt64(seed, policyPointer + "/seed", seedValue, report);

        // The converse of the sampleRate pairing rule is a WARNING rather than
        // an error, on exactly the grounds solver.guarantee_fallback_engine_
        // unused states: a seed beside a mode that never samples is inert
        // rather than unsound, and saying so beats discarding it in silence.
        if (modeKnown && mode == "always")
        {
            report.warning(
                policyPointer + "/seed",
                "solver.certification_seed_unused",
                "Mode 'always' certifies every unproven claim inline and samples nothing, "
                "so the seed is carried through the document and never consulted.");
        }
    }

    // The pairing rules need a mode that means something. An unknown mode has
    // already been refused above; pairing it against a sampleRate would add a
    // second diagnostic about a document error the author has already been told
    // about.
    if (!modeKnown) return;

    //----------------------------------------------------------------------
    // THE PAIRING RULE, both directions. SEMANTIC, and it never retires:
    // 'sampled' with no rate names no probability at all, and a rate beside
    // any other mode is a number nothing will ever read. This is
    // run_spec.count_required / run_spec.count_not_applicable applied to the
    // field with the same shape, and it is stated in both directions for the
    // reason that pair is: a rule asserted in one direction only is satisfied
    // by a predicate that never fires.
    //----------------------------------------------------------------------
    if (mode == "sampled" && !sampleRate)
    {
        report.error(
            policyPointer,
            "solver.certification_sample_rate_required",
            "Certification mode 'sampled' requires a 'sampleRate': a sampling policy with "
            "no rate names no probability at all.");
    }
    if (mode != "sampled" && sampleRate)
    {
        report.error(
            policyPointer + "/sampleRate",
            "solver.certification_sample_rate_not_applicable",
            std::string("Certification mode '") + mode +
                "' never samples, so 'sampleRate' is a rate nothing would read. Remove it, "
                "or select mode 'sampled'.");
    }

    //----------------------------------------------------------------------
    // MODES 'terminal_only' AND 'sampled' ARE ACCEPTED (lanes pfe006-debt,
    // pfe006-sampled and pfe006-escalate), because the runtime they need
    // exists:
    //
    //   * a proof-debt ledger and a candidate-terminal interception -- the
    //     master keeps the ledger per block per round, and the interception in
    //     pf_DecompApp::solveRelaxedAll() refuses to return empty to DIP while
    //     any claim in the round is unproven-uncertified. That is the TERMINAL
    //     INVARIANT and it is structural: no combination of policy values
    //     switches it off.
    //   * an `audit_fail` escalation -- a rider that finds an improving column
    //     where the claim said there is none is an `audit_fail`: the column
    //     enters varsPerBlock and the run's remainder moves to
    //     rider-on-every-claim, with no further draws.
    //
    // Mode 'always' is semantically identical to an absent block: it describes
    // the inline referral of an uncertified round to an exact engine, which
    // executes with or without a policy.
    //
    // THE CARRIAGE, on the ACCEPTING PATH ONLY -- reached only after every
    // rule above has passed, so a document that is refused carries nothing and
    // 'present' stays false for it.
    //----------------------------------------------------------------------
    if (report.errorCount() != errorsOnEntry) return;

    output.present = true;
    output.mode = mode;
    output.hasSampleRate = (sampleRate != nullptr);
    output.sampleRate = rate;
    output.seed = seedValue;

    // The rider block joins the SAME accepting path, one
    // guard and four lines away from the policy's. A certification refused by
    // any rule above carries neither of them, which is what makes
    // "a REFUSED policy carries NOTHING" true of this member too.
    //
    // An ABSENT rider block leaves all four at their defaults, so a document
    // that never named one canonicalizes to exactly the bytes it always did.
    output.hasRiderTimeout = riderStaging.hasRiderTimeout;
    output.riderDeadlineSeconds = riderStaging.riderDeadlineSeconds;
    output.riderRetries = riderStaging.riderRetries;
    output.riderOnExhaustion = riderStaging.riderOnExhaustion;
}

/**
 * The solver.speculation rules.
 *
 * WHY THIS IS CALLED FROM parseServiceBinding RATHER THAN FROM parseSolver.
 * It needs two facts parseSolver does not receive: the binding's ROLE, and the
 * EFFECTIVE engine (the role default seeded by the caller, overridden if the
 * document named one). parseServiceBinding holds the first and owns the second
 * by the time parseSolver returns, so the rule is read where both are already
 * true -- and no existing signature moves.
 *
 * THIS FUNCTION CARRIES WHAT IT VALIDATES. The farm EXECUTES, so the values
 * reach a consumer and must survive canonicalization -- and the consumer is
 * pf_DecompApp::solveRelaxedAll()'s K-exchange loop, which receives them
 * through the pf.solver.speculation.<subprobServiceId>.* attributes that
 * pf_ProblemGraph_Builder stamps on the PARENT master module.
 *
 * The block is written into `output` ONLY on the accepting path, after both
 * semantic rules have passed, so a document refused for role or capability
 * carries nothing and a malformed block cannot half-populate the struct.  An
 * ABSENT block leaves output.present false and is not materialized anywhere,
 * which is what keeps the canonical bytes -- and therefore the contentHash --
 * of a document without the block free of it.
 */
void validateSolverSpeculation(
    const pf_JsonValue* solverValue,
    pf_ServiceRole role,
    pf_SolverEngine engine,
    const std::string& solverPointer,
    pf_SolverSpeculation& output,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options)
{
    if (!solverValue || !solverValue->isObject()) return;
    const pf_JsonValue* speculation = optionalMember(solverValue->asObject(), "speculation");
    if (!speculation) return;

    const std::string pointer = solverPointer + "/speculation";
    const Object* object = expectObject(speculation, pointer, report);
    if (!object) return;
    checkAllowedProperties(
        *object,
        {"columns", "perturbation"},
        pointer,
        report,
        options.rejectUnknownProperties);

    // THE FARM SIZE. Refused at both ends rather than clamped: a farm of one
    // is the absence of this block, and a farm wider than sixteen needs a
    // batching strategy this version does not state.
    // At function scope because these three are CARRIED, not merely checked.
    std::uint32_t columns = 0U;
    double epsilon = 0.0;
    std::uint64_t seed = 0U;
    if (readUInt32(requiredMember(*object, "columns", pointer, report),
                   pointer + "/columns", columns, report))
    {
        if (columns < 2U)
        {
            report.error(
                pointer + "/columns",
                "schema.minimum",
                "A speculative farm must propose at least two columns; a farm of one is the "
                "absence of this block.");
        }
        else if (columns > 16U)
        {
            report.error(
                pointer + "/columns",
                "schema.maximum",
                "A speculative farm may propose at most sixteen columns; a wider farm needs "
                "a batching strategy this version does not state.");
        }
    }

    if (const pf_JsonValue* perturbation = requiredMember(*object, "perturbation", pointer, report))
    {
        const std::string perturbationPointer = pointer + "/perturbation";
        if (const Object* perturbationObject = expectObject(perturbation, perturbationPointer, report))
        {
            checkAllowedProperties(
                *perturbationObject,
                {"epsilon", "seed"},
                perturbationPointer,
                report,
                options.rejectUnknownProperties);

            if (readDouble(requiredMember(*perturbationObject, "epsilon", perturbationPointer, report),
                           perturbationPointer + "/epsilon", epsilon, report))
            {
                if (!(epsilon > 0.0))
                {
                    report.error(
                        perturbationPointer + "/epsilon",
                        "schema.minimum",
                        "A perturbation epsilon must be greater than zero; zero perturbs "
                        "nothing, so every farmed exchange would repeat the k = 1 exchange.");
                }
                else if (!(epsilon < 1.0))
                {
                    report.error(
                        perturbationPointer + "/epsilon",
                        "schema.maximum",
                        "A perturbation epsilon must be less than one; at one a coefficient "
                        "may change sign, which is a different problem rather than a "
                        "neighbouring view of this one.");
                }
            }

            // Document-carried, and that is the whole point: no runId, no
            // wall-clock reading and no process id enters the farm's PRNG, so
            // two runs of one document under one seed farm identically.
            if (const pf_JsonValue* seedValue = optionalMember(*perturbationObject, "seed"))
            {
                readUInt64(seedValue, perturbationPointer + "/seed", seed, report);
            }
        }
    }

    //----------------------------------------------------------------------
    // SEMANTIC LEGALITY -- TWO RULES, NEITHER OF WHICH EVER RETIRES.
    //
    // These are document errors rather than withheld capabilities, and they
    // are decided BEFORE the ratchet for the reason
    // solver.engine_role_incompatible is decided before availability: a
    // document that is wrong is wrong on every machine and in every future
    // build, and telling its author that the feature is merely unbuilt would
    // send them back with the same document once it is built.
    //
    // ROLE. A farm perturbs a REDUCED-COST VECTOR. There is no such vector at
    // either master, and a resource child receives an ALLOCATION rather than
    // prices, so priceSubproblem is not a restriction of the feature -- it is
    // the only place the feature has an input.
    //
    // CAPABILITY. A perturbed price vector is solved as an LP. An engine with
    // no LP path could not answer exchanges k = 2..K at all, so the binding
    // would validate and then fail at the first farmed exchange -- which is
    // exactly the class of defect measured and named for engines (a
    // role-legal binding that cannot execute), moved forward to submit.
    //----------------------------------------------------------------------
    if (role != pf_ServiceRole::PriceSubproblem)
    {
        report.error(
            pointer,
            "solver.speculation_role_incompatible",
            std::string("Speculative farming is legal only at a priceSubproblem, not at "
                        "service role '") +
                pf_ProblemInput::toString(role) +
                "': a farm perturbs the round's reduced-cost vector, and no other role "
                "receives one.");
        return;
    }
    if (!solverEngineNameSupportsLp(pf_ProblemInput::toString(engine)))
    {
        report.error(
            pointer,
            "solver.speculation_lp_capability_required",
            std::string("Engine '") + pf_ProblemInput::toString(engine) +
                "' does not report the lp capability, so it could not solve the perturbed "
                "reduced-cost views a farm is made of. Select an engine that does.");
        return;
    }

    //----------------------------------------------------------------------
    // SPECULATION IS ACCEPTED (lane pfe006-farm).
    // pf_DecompApp::solveRelaxedAll() issues K sequential exchanges per
    // pricing round for every block that carries this object and answered
    // exchange k = 1 with an admissible column, perturbs the block's
    // reduced-cost slice per coefficient from the document-carried seed,
    // dedupes the returned points on (support, values) and re-verifies every
    // k >= 2 survivor against the round's TRUE vector before a DecompVar is
    // built.
    //
    // The two semantic rules above -- role and lp capability -- are document
    // errors and never retire; both fire, and both are pinned on both
    // branches.
    //----------------------------------------------------------------------
    output.present = true;
    output.columns = columns;
    output.epsilon = epsilon;
    output.seed = seed;
}

/**
 * Read the optional 'solver' object of one service binding.
 *
 * The caller has already seeded output.engine with the role default, so an
 * absent object, an object without 'engine', and an object naming the role
 * default all produce the same struct -- and therefore the same canonical
 * bytes.  Role compatibility is NOT decided here: it needs the role in the
 * context of the whole topology and is enforced by validateProblemSemantics.
 */
void parseSolver(
    const pf_JsonValue* value,
    const std::string& pointer,
    pf_SolverSpec& output,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options)
{
    if (!value) return;
    const Object* object = expectObject(value, pointer, report);
    if (!object) return;
    checkAllowedProperties(
        *object,
        {"kind", "engine", "options", "guarantee", "speculation", "limits"},
        pointer,
        report,
        options.rejectUnknownProperties);

    if (const pf_JsonValue* kind = optionalMember(*object, "kind"))
    {
        std::string text;
        if (readString(kind, pointer + "/kind", text, report) &&
            !pf_ProblemInput::solverKindFromString(text, output.kind))
        {
            report.error(pointer + "/kind", "schema.enum", "Solver kind must be cpu or gpu.");
        }
    }
    if (const pf_JsonValue* engine = optionalMember(*object, "engine"))
    {
        std::string text;
        if (readString(engine, pointer + "/engine", text, report) &&
            !pf_ProblemInput::solverEngineFromString(text, output.engine))
        {
            report.error(
                pointer + "/engine",
                "schema.enum",
                "Solver engine must be symphony, dip, clp, cbc, highs, cuopt, or custom.");
        }
    }
    if (const pf_JsonValue* solverOptions = optionalMember(*object, "options"))
    {
        // Opaque by contract: the shape belongs to the engine, not to this
        // schema.  Only the container type is checked.
        if (!solverOptions->isObject())
        {
            report.error(pointer + "/options", "schema.type", "Solver options must be an object.");
        }
        else
        {
            output.options = *solverOptions;

            // OPAQUE, BUT STAMPABLE. The builder stamps
            // every option as ONE graph-map attribute, pf.solver.opt.<key>,
            // with a string's own text or any other value's compact JSON, and
            // the graph-map tokenizer splits on ',' and on whitespace. An
            // object or array value, or a key or value text carrying either
            // separator, would kill `--dump-staging`
            // (terminate called) and truncate the leaf's module record on a
            // live submit. So the SHAPE is the engine's -- but only
            // scalars whose text survives the stamp are accepted.
            for (const auto& option : solverOptions->asObject())
            {
                const std::string optionPointer =
                    pointer + "/options/" + pf_Json::escapePointerToken(option.first);
                const pf_JsonValue& optionValue = option.second;
                if (!optionValue.isString() && !optionValue.isNumber() && !optionValue.isBoolean())
                {
                    report.error(
                        optionPointer,
                        "solver.options_rejected",
                        "Solver option '" + option.first + "' is not a scalar. A solver option"
                        " must be a string, a number or a boolean: it is stamped into the graph"
                        " as one attribute, and an object, an array or null has no single text"
                        " to stamp. Flatten it into scalar keys.");
                    continue;
                }
                const std::string text =
                    optionValue.isString() ? optionValue.asString() : optionValue.dump(0);
                const auto separator = [](const std::string& value)
                {
                    return value.find_first_of(", \t\n\r\f\v") != std::string::npos;
                };
                if (separator(option.first) || separator(text))
                {
                    report.error(
                        optionPointer,
                        "solver.options_rejected",
                        "Solver option '" + option.first + "' carries a ',' or whitespace in its " +
                        std::string(separator(option.first) ? "key" : "value") +
                        ". The option is stamped into the graph map, whose tokenizer splits on"
                        " ',' and whitespace, so the record would be cut at that character."
                        " Remove the separator from the key and the value.");
                }
            }
        }
    }
    // Read BEFORE the guarantee, whose malformed members return
    // early from this function: a rule an unrelated error can skip is a rule
    // that is sometimes not applied.
    parseSolverLimits(optionalMember(*object, "limits"), pointer + "/limits", output.limits, report, options);
    if (const pf_JsonValue* guarantee = optionalMember(*object, "guarantee"))
    {
        const std::string guaranteePointer = pointer + "/guarantee";
        const Object* guaranteeObject = expectObject(guarantee, guaranteePointer, report);
        if (!guaranteeObject) return;
        checkAllowedProperties(
            *guaranteeObject,
            {"requirement", "onUncertified", "certification"},
            guaranteePointer,
            report,
            options.rejectUnknownProperties);
        output.guarantee.present = true;
        if (const pf_JsonValue* requirement = optionalMember(*guaranteeObject, "requirement"))
        {
            readString(requirement, guaranteePointer + "/requirement", output.guarantee.requirement, report);
            if (output.guarantee.requirement != "exact_required" &&
                output.guarantee.requirement != "best_effort")
            {
                report.error(
                    guaranteePointer + "/requirement",
                    "schema.enum",
                    "A solver guarantee requirement must be exact_required or best_effort.");
            }
        }
        // A 'riderTimeout' that is NOT inside a
        // certification block: the THIRD pairing case, and the only one that is
        // unreachable from validateSolverCertification because reaching that
        // function requires the certification block to exist.
        //
        // It draws TWO diagnostics and both are true. checkAllowedProperties()
        // above reports schema.unknown_property, because the guarantee object
        // genuinely does not define this member -- and it reports it only when
        // rejectUnknownProperties is on, which is where the silent hole is:
        // with unknown properties tolerated, a timeout contract written one
        // level too high would have been dropped without a word. The pairing
        // rule closes that hole and says WHY the block is wrong rather than
        // merely that the name is unknown.
        validateSolverRiderTimeout(
            optionalMember(*guaranteeObject, "riderTimeout"),
            guaranteePointer + "/riderTimeout",
            nullptr,
            report,
            options,
            // NO CARRIAGE at this call site, and that is not an omission.
            // This is the THIRD PAIRING CASE -- a riderTimeout written one
            // level too high, on 'guarantee' -- which the pairing rule refuses
            // before a single field of it is read. There is no certification
            // block here to carry it into and there never will be.
            nullptr);
        // The certification block, read here.
        //
        // PLACED BEFORE 'onUncertified' DELIBERATELY. The onUncertified block
        // below returns early when its value is not an object, and a rule that
        // could be skipped by an unrelated document error is a rule that is
        // sometimes not applied. Nothing about the two blocks' meaning depends
        // on this order -- only on the guarantee object being present, which
        // both already require.
        if (const pf_JsonValue* certification = optionalMember(*guaranteeObject, "certification"))
        {
            validateSolverCertification(
                certification, guaranteePointer + "/certification", report, options,
                output.guarantee.certification);
        }
        if (const pf_JsonValue* onUncertified = optionalMember(*guaranteeObject, "onUncertified"))
        {
            const std::string actionPointer = guaranteePointer + "/onUncertified";
            const Object* actionObject = expectObject(onUncertified, actionPointer, report);
            if (!actionObject) return;
            checkAllowedProperties(
                *actionObject,
                {"action", "engine"},
                actionPointer,
                report,
                options.rejectUnknownProperties);
            if (const pf_JsonValue* action = optionalMember(*actionObject, "action"))
            {
                readString(action, actionPointer + "/action", output.guarantee.onUncertifiedAction, report);
                if (output.guarantee.onUncertifiedAction != "fallback" &&
                    output.guarantee.onUncertifiedAction != "refuse")
                {
                    report.error(
                        actionPointer + "/action",
                        "schema.enum",
                        "An onUncertified action must be fallback or refuse.");
                }
            }
            if (const pf_JsonValue* engine = optionalMember(*actionObject, "engine"))
            {
                std::string text;
                if (readString(engine, actionPointer + "/engine", text, report))
                {
                    if (pf_ProblemInput::solverEngineFromString(text, output.guarantee.fallbackEngine))
                    {
                        output.guarantee.hasFallbackEngine = true;
                    }
                    else
                    {
                        report.error(
                            actionPointer + "/engine",
                            "schema.enum",
                            "A fallback engine must be symphony, dip, clp, cbc, highs, cuopt, or custom.");
                    }
                }
            }
            // A fallback with no engine names an action the runtime could not
            // take even if it executed guarantees at all: there is nothing to
            // fall back ONTO. Refused here rather than defaulted, because every
            // candidate default would be this schema choosing an engine the
            // author did not.
            if (output.guarantee.onUncertifiedAction == "fallback" &&
                !output.guarantee.hasFallbackEngine)
            {
                report.error(
                    actionPointer,
                    "solver.guarantee_fallback_engine_required",
                    "onUncertified action 'fallback' requires an 'engine' to fall back onto.");
            }
            // The converse is a WARNING, not an error: an engine beside
            // 'refuse' is inert rather than unsound, and saying so beats
            // silently discarding what the author wrote.
            if (output.guarantee.onUncertifiedAction == "refuse" &&
                output.guarantee.hasFallbackEngine)
            {
                report.warning(
                    actionPointer + "/engine",
                    "solver.guarantee_fallback_engine_unused",
                    "onUncertified action 'refuse' never falls back, so the named engine is "
                    "carried through the document and never consulted.");
            }
        }
    }
}

void parseServiceBinding(
    pf_ServiceRole role,
    const pf_JsonValue& value,
    const std::string& pointer,
    pf_ProblemServiceBindingSpec& output,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options)
{
    const Object* object = expectObject(&value, pointer, report);
    if (!object) return;
    checkAllowedProperties(
        *object,
        {"modelRef", "placement", "dataRefs", "solver", "metadata"},
        pointer,
        report,
        options.rejectUnknownProperties);
    output = pf_ProblemServiceBindingSpec();
    output.role = role;
    output.solver.engine = pf_ProblemInput::defaultSolverEngineFor(role);
    readStableId(requiredMember(*object, "modelRef", pointer, report),
                 pointer + "/modelRef", output.modelRef, report);
    parsePlacement(requiredMember(*object, "placement", pointer, report),
                   pointer + "/placement", output.placement, report, options);
    // THE LOCAL DEFAULT ENGINE.
    //
    // The ROLE default for a price subproblem is SYMPHONY, and SYMPHONY is the
    // one engine a local block cannot use: its container is OsiSym, which the
    // in-process path does not build. So a
    // LOCAL binding that names no engine defaults to highs instead of to the
    // role default -- the only place in the codec where the placement decides
    // the engine, and it decides it only in the ABSENCE of a statement.
    //
    // Seeded HERE, between parsePlacement and parseSolver, so a document that
    // does name an engine still overrides it on the next line and is then
    // judged by placement.local_engine_unsupported like any other statement.
    // The role default is otherwise unchanged: a remote price subproblem
    // defaults to symphony.
    if (output.placement.mode == pf_PlacementSpec::Mode::Local)
    {
        output.solver.engine = pf_SolverEngine::Highs;
    }
    readStringArray(optionalMember(*object, "dataRefs"),
                    pointer + "/dataRefs", output.dataRefs, report, false, true);
    parseSolver(optionalMember(*object, "solver"),
                pointer + "/solver", output.solver, report, options);
    // The speculation rules, which need the ROLE and
    // the EFFECTIVE engine. Both are true here and neither is available inside
    // parseSolver: the role is this function's own argument, and
    // output.solver.engine holds the role default seeded above, overridden
    // if the document named an engine. See validateSolverSpeculation's header.
    validateSolverSpeculation(optionalMember(*object, "solver"),
                              role, output.solver.engine,
                              pointer + "/solver", output.solver.speculation,
                              report, options);
    readMetadata(optionalMember(*object, "metadata"),
                 pointer + "/metadata", output.metadata, report);
}

void parseNodes(
    const pf_JsonValue* value,
    const std::string& pointer,
    std::map<std::string, pf_ProblemNodeSpec>& output,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options)
{
    output.clear();
    const Object* object = expectObject(value, pointer, report);
    if (!object) return;
    if (object->empty())
    {
        report.error(pointer, "schema.min_properties", "At least one topology node is required.");
    }

    for (const auto& item : *object)
    {
        const std::string itemPointer = joinPointer(pointer, item.first);
        if (!isStableId(item.first))
        {
            report.error(itemPointer, "schema.id_pattern", "The node ID contains an invalid character.");
            continue;
        }
        const Object* nodeObject = expectObject(&item.second, itemPointer, report);
        if (!nodeObject) continue;
        checkAllowedProperties(
            *nodeObject,
            {"role", "level", "services", "metadata"},
            itemPointer,
            report,
            options.rejectUnknownProperties);

        pf_ProblemNodeSpec node;
        node.id = item.first;
        std::string role;
        if (readString(requiredMember(*nodeObject, "role", itemPointer, report),
                       itemPointer + "/role", role, report) &&
            !parseNodeRole(role, node.role))
        {
            report.error(itemPointer + "/role", "schema.enum", "Node role must be master, mid, or subproblem.");
        }
        readUInt32(requiredMember(*nodeObject, "level", itemPointer, report),
                   itemPointer + "/level", node.level, report);

        const std::string servicesPointer = itemPointer + "/services";
        const Object* services = expectObject(
            requiredMember(*nodeObject, "services", itemPointer, report),
            servicesPointer,
            report);
        if (services)
        {
            if (services->empty())
            {
                report.error(servicesPointer, "schema.min_properties", "A node requires at least one service role.");
            }
            for (const auto& serviceItem : *services)
            {
                pf_ServiceRole serviceRole;
                const std::string servicePointer = joinPointer(servicesPointer, serviceItem.first);
                if (!pf_ProblemInput::serviceRoleFromString(serviceItem.first, serviceRole))
                {
                    report.error(
                        servicePointer,
                        "schema.enum",
                        "Service role must be priceMaster, priceSubproblem, resourceMaster, or resourceSubproblem.");
                    continue;
                }
                pf_ProblemServiceBindingSpec binding;
                parseServiceBinding(serviceRole, serviceItem.second, servicePointer, binding, report, options);
                node.services.emplace(serviceRole, std::move(binding));
            }
        }
        readMetadata(optionalMember(*nodeObject, "metadata"),
                     itemPointer + "/metadata", node.metadata, report);
        output.emplace(node.id, std::move(node));
    }
}

void parseCouplingDeclaration(
    const pf_JsonValue& value,
    const std::string& pointer,
    pf_CouplingDeclaration& output,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options)
{
    const Object* object = expectObject(&value, pointer, report);
    if (!object) return;
    checkAllowedProperties(
        *object,
        {"couplingKey", "kind", "parentSymbol", "childSymbol", "ownerNodeId", "valueType", "promotion", "metadata"},
        pointer,
        report,
        options.rejectUnknownProperties);

    readStableId(requiredMember(*object, "couplingKey", pointer, report),
                 pointer + "/couplingKey", output.couplingKey, report);
    std::string kind;
    if (readString(requiredMember(*object, "kind", pointer, report),
                   pointer + "/kind", kind, report) &&
        !parseCouplingKind(kind, output.kind))
    {
        report.error(pointer + "/kind", "schema.enum", "Coupling kind must be variable, constraint, or resource.");
    }
    readString(requiredMember(*object, "parentSymbol", pointer, report),
               pointer + "/parentSymbol", output.parentSymbol, report);
    readString(requiredMember(*object, "childSymbol", pointer, report),
               pointer + "/childSymbol", output.childSymbol, report);
    if (const pf_JsonValue* owner = optionalMember(*object, "ownerNodeId"))
    {
        readStableId(owner, pointer + "/ownerNodeId", output.ownerNodeId, report);
    }
    if (const pf_JsonValue* valueType = optionalMember(*object, "valueType"))
    {
        readString(valueType, pointer + "/valueType", output.valueType, report);
        static const std::set<std::string> valueTypes = {"continuous", "integer", "binary", "dual", "cut"};
        if (valueTypes.find(output.valueType) == valueTypes.end())
        {
            report.error(
                pointer + "/valueType",
                "schema.enum",
                "valueType must be continuous, integer, binary, dual, or cut.");
        }
    }
    if (const pf_JsonValue* promotion = optionalMember(*object, "promotion"))
    {
        const Object* promotionObject = expectObject(promotion, pointer + "/promotion", report);
        if (promotionObject)
        {
            checkAllowedProperties(
                *promotionObject,
                {"id", "role"},
                pointer + "/promotion",
                report,
                options.rejectUnknownProperties);
            pf_PromotionSpec specification;
            readStableId(requiredMember(*promotionObject, "id", pointer + "/promotion", report),
                         pointer + "/promotion/id", specification.id, report);
            std::string role;
            if (readString(requiredMember(*promotionObject, "role", pointer + "/promotion", report),
                           pointer + "/promotion/role", role, report) &&
                !parsePromotionRole(role, specification.role))
            {
                report.error(
                    pointer + "/promotion/role",
                    "schema.enum",
                    "Promotion role must be origin, pass_through, or terminus.");
            }
            output.promotion = std::move(specification);
        }
    }
    readMetadata(optionalMember(*object, "metadata"), pointer + "/metadata", output.metadata, report);
}

void parseBoundaries(
    const pf_JsonValue* value,
    const std::string& pointer,
    std::map<std::string, pf_ProblemBoundarySpec>& output,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options)
{
    output.clear();
    const Object* object = expectObject(value, pointer, report);
    if (!object) return;

    for (const auto& item : *object)
    {
        const std::string itemPointer = joinPointer(pointer, item.first);
        if (!isStableId(item.first))
        {
            report.error(itemPointer, "schema.id_pattern", "The boundary ID contains an invalid character.");
            continue;
        }
        const Object* boundaryObject = expectObject(&item.second, itemPointer, report);
        if (!boundaryObject) continue;
        checkAllowedProperties(
            *boundaryObject,
            {"parentNodeId", "childNodeId", "paradigm", "binding", "coupling", "options", "metadata"},
            itemPointer,
            report,
            options.rejectUnknownProperties);

        pf_ProblemBoundarySpec boundary;
        boundary.id = item.first;
        readStableId(requiredMember(*boundaryObject, "parentNodeId", itemPointer, report),
                     itemPointer + "/parentNodeId", boundary.parentNodeId, report);
        readStableId(requiredMember(*boundaryObject, "childNodeId", itemPointer, report),
                     itemPointer + "/childNodeId", boundary.childNodeId, report);
        std::string paradigm;
        if (readString(requiredMember(*boundaryObject, "paradigm", itemPointer, report),
                       itemPointer + "/paradigm", paradigm, report) &&
            !parseParadigm(paradigm, boundary.paradigm))
        {
            report.error(
                itemPointer + "/paradigm",
                "schema.enum",
                "Paradigm must be price_directed or resource_directed.");
        }
        if (const pf_JsonValue* binding = optionalMember(*boundaryObject, "binding"))
        {
            std::string text;
            if (readString(binding, itemPointer + "/binding", text, report) &&
                !parseBinding(text, boundary.binding))
            {
                report.error(
                    itemPointer + "/binding",
                    "schema.enum",
                    "Binding must be dantzig_wolfe, lagrangian, benders, or primal_subgradient.");
            }
        }
        else
        {
            boundary.binding = boundary.paradigm == pf_DecompositionParadigm::PriceDirected
                ? pf_DecompositionBinding::DantzigWolfe
                : pf_DecompositionBinding::Benders;
        }

        const std::string couplingPointer = itemPointer + "/coupling";
        const Object* couplingObject = expectObject(
            requiredMember(*boundaryObject, "coupling", itemPointer, report),
            couplingPointer,
            report);
        if (couplingObject)
        {
            checkAllowedProperties(
                *couplingObject,
                {"mode", "declarations"},
                couplingPointer,
                report,
                options.rejectUnknownProperties);
            std::string mode;
            if (readString(requiredMember(*couplingObject, "mode", couplingPointer, report),
                           couplingPointer + "/mode", mode, report) &&
                !parseCouplingMode(mode, boundary.couplingMode))
            {
                report.error(
                    couplingPointer + "/mode",
                    "schema.enum",
                    "Coupling mode must be authoring_convention or side_declaration.");
            }
            const pf_JsonValue* declarationsValue = optionalMember(*couplingObject, "declarations");
            if (declarationsValue)
            {
                const Array* declarations = expectArray(
                    declarationsValue,
                    couplingPointer + "/declarations",
                    report);
                if (declarations)
                {
                    std::set<std::string> couplingKeys;
                    for (std::size_t index = 0U; index < declarations->size(); ++index)
                    {
                        pf_CouplingDeclaration declaration;
                        const std::string declarationPointer =
                            couplingPointer + "/declarations/" + std::to_string(index);
                        parseCouplingDeclaration(
                            (*declarations)[index],
                            declarationPointer,
                            declaration,
                            report,
                            options);
                        if (!declaration.couplingKey.empty() &&
                            !couplingKeys.insert(declaration.couplingKey).second)
                        {
                            report.error(
                                declarationPointer + "/couplingKey",
                                "coupling.duplicate_key",
                                "A coupling key must be unique within one boundary.");
                        }
                        boundary.couplingDeclarations.push_back(std::move(declaration));
                    }
                }
            }
            if (boundary.couplingMode == pf_CouplingDiscoveryMode::SideDeclaration &&
                boundary.couplingDeclarations.empty())
            {
                report.error(
                    couplingPointer + "/declarations",
                    "coupling.declarations_required",
                    "Side-declaration coupling requires at least one declaration.");
            }
        }
        readMetadata(optionalMember(*boundaryObject, "options"), itemPointer + "/options", boundary.options, report);
        readMetadata(optionalMember(*boundaryObject, "metadata"), itemPointer + "/metadata", boundary.metadata, report);
        output.emplace(boundary.id, std::move(boundary));
    }
}

void parseResults(
    const pf_JsonValue* value,
    const std::string& pointer,
    pf_ProblemResultsSpec& output,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options)
{
    if (!value) return;
    const Object* object = expectObject(value, pointer, report);
    if (!object) return;
    checkAllowedProperties(
        *object,
        {"return", "output", "waitSeconds", "variableFilter", "interimProgress", "returnScopes"},
        pointer,
        report,
        options.rejectUnknownProperties);
    if (const pf_JsonValue* returnMode = optionalMember(*object, "return"))
    {
        readString(returnMode, pointer + "/return", output.returnMode, report);
        if (output.returnMode != "overall" && output.returnMode != "overall_and_subproblems")
        {
            report.error(pointer + "/return", "schema.enum", "Return mode is not supported.");
        }
    }
    if (const pf_JsonValue* file = optionalMember(*object, "output"))
    {
        readString(file, pointer + "/output", output.output, report);
    }
    if (const pf_JsonValue* wait = optionalMember(*object, "waitSeconds"))
    {
        // A window of 0 asks for no
        // answer, which no submission can honour; refused as a limit below 1 is.
        if (readUInt32(wait, pointer + "/waitSeconds", output.waitSeconds, report)
            && output.waitSeconds < 1U)
        {
            report.error(pointer + "/waitSeconds", "schema.minimum", "waitSeconds must be at least 1.");
        }
    }
    readStringArray(optionalMember(*object, "variableFilter"),
                    pointer + "/variableFilter", output.variableFilter, report, false, false);
    if (const pf_JsonValue* progress = optionalMember(*object, "interimProgress"))
    {
        readBool(progress, pointer + "/interimProgress", output.interimProgress, report);
    }
    if (const pf_JsonValue* scopes = optionalMember(*object, "returnScopes"))
    {
        // Entries are stable IDs; "overall" is the reserved one naming the root
        // master.  An explicitly empty array is not the default -- it asks for
        // no results at all, which no caller can act on -- so it is rejected
        // rather than silently repaired.
        std::vector<std::string> parsedScopes;
        if (readStringArray(scopes, pointer + "/returnScopes", parsedScopes, report, false, true))
        {
            if (parsedScopes.empty())
            {
                report.error(
                    pointer + "/returnScopes",
                    "schema.min_items",
                    "returnScopes must name at least one scope; omit it to accept the default [\"overall\"].");
            }
            else
            {
                output.returnScopes = std::move(parsedScopes);
            }
        }
    }
}

void parseExecution(
    const pf_JsonValue* value,
    const std::string& pointer,
    pf_ProblemExecutionSpec& output,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options)
{
    output = pf_ProblemExecutionSpec();
    if (!value) return;
    const Object* object = expectObject(value, pointer, report);
    if (!object) return;
    checkAllowedProperties(
        *object,
        {"maxIterations", "timeLimitSeconds", "convergenceTolerance", "innerSolvePolicy",
         "innerIterationBound", "results", "metadata"},
        pointer,
        report,
        options.rejectUnknownProperties);
    if (const pf_JsonValue* iterations = optionalMember(*object, "maxIterations"))
    {
        readUInt64(iterations, pointer + "/maxIterations", output.maxIterations, report);
    }
    if (const pf_JsonValue* limit = optionalMember(*object, "timeLimitSeconds"))
    {
        readDouble(limit, pointer + "/timeLimitSeconds", output.timeLimitSeconds, report);
        if (output.timeLimitSeconds < 0.0)
        {
            report.error(pointer + "/timeLimitSeconds", "schema.minimum", "The time limit must be nonnegative.");
        }
    }
    if (const pf_JsonValue* tolerance = optionalMember(*object, "convergenceTolerance"))
    {
        readDouble(tolerance, pointer + "/convergenceTolerance", output.convergenceTolerance, report);
        if (output.convergenceTolerance <= 0.0)
        {
            report.error(pointer + "/convergenceTolerance", "schema.exclusive_minimum", "The tolerance must be positive.");
        }
    }
    if (const pf_JsonValue* policy = optionalMember(*object, "innerSolvePolicy"))
    {
        readString(policy, pointer + "/innerSolvePolicy", output.innerSolvePolicy, report);
        if (output.innerSolvePolicy != "converged" && output.innerSolvePolicy != "single_iteration" &&
            output.innerSolvePolicy != "bounded_iterations")
        {
            report.error(
                pointer + "/innerSolvePolicy",
                "schema.enum",
                "innerSolvePolicy must be converged, single_iteration, or bounded_iterations.");
        }
    }
    if (const pf_JsonValue* bound = optionalMember(*object, "innerIterationBound"))
    {
        readUInt64(bound, pointer + "/innerIterationBound", output.innerIterationBound, report);
        if (output.innerIterationBound == 0U)
        {
            report.error(
                pointer + "/innerIterationBound",
                "schema.minimum",
                "innerIterationBound must be at least 1.");
        }
    }
    // A bounded campaign has to say what bounds it.  The bound is what maps
    // onto the solver iteration limit; without it "bounded_iterations" names a
    // policy the runtime cannot apply, so it is refused rather than silently
    // demoted to converged.
    if (output.innerSolvePolicy == "bounded_iterations" && output.innerIterationBound == 0U)
    {
        report.error(
            pointer + "/innerIterationBound",
            "schema.required",
            "innerSolvePolicy bounded_iterations requires a positive innerIterationBound.");
    }
    parseResults(optionalMember(*object, "results"), pointer + "/results", output.results, report, options);
    readMetadata(optionalMember(*object, "metadata"), pointer + "/metadata", output.metadata, report);
}

/**
 * Read the optional top-level 'runSpec' block.
 *
 * Presence is recorded rather than inferred.  An absent block and a present
 * one saying mode 'once' mean the same thing operationally, and they are
 * deliberately NOT the same document: the second is an author stating a
 * choice, and erasing the statement from the canonical form would erase it
 * from the contentHash too.
 */
void parseRunSpec(
    const pf_JsonValue* value,
    const std::string& pointer,
    pf_RunSpec& output,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options)
{
    if (!value) return;
    const Object* object = expectObject(value, pointer, report);
    if (!object) return;
    checkAllowedProperties(
        *object,
        {"mode", "count", "intervalSeconds", "overlap", "warmStart", "stop"},
        pointer,
        report,
        options.rejectUnknownProperties);
    output = pf_RunSpec();
    output.present = true;

    readString(requiredMember(*object, "mode", pointer, report), pointer + "/mode", output.mode, report);
    if (output.mode != "once" && output.mode != "counted" &&
        output.mode != "continuous" && output.mode != "interval")
    {
        report.error(
            pointer + "/mode",
            "schema.enum",
            "A run mode must be once, counted, continuous, or interval. 'cron' and "
            "'event_triggered' are roadmap items and are deliberately not spellable.");
    }

    if (const pf_JsonValue* count = optionalMember(*object, "count"))
    {
        readUInt32(count, pointer + "/count", output.count, report);
        output.hasCount = true;
        if (output.count == 0U)
        {
            report.error(pointer + "/count", "schema.minimum", "A run count must be at least one.");
        }
    }
    if (const pf_JsonValue* interval = optionalMember(*object, "intervalSeconds"))
    {
        readDouble(interval, pointer + "/intervalSeconds", output.intervalSeconds, report);
        output.hasIntervalSeconds = true;
        if (!(output.intervalSeconds > 0.0))
        {
            report.error(
                pointer + "/intervalSeconds",
                "schema.exclusive_minimum",
                "An interval must be positive; zero or less is not a cadence.");
        }
    }

    // Required IF AND ONLY IF. Both directions are checked: a counted run with
    // no count names a repetition the runtime cannot bound, and an interval
    // stated beside 'counted' is a number that would never be read.
    if (output.mode == "counted" && !output.hasCount)
    {
        report.error(
            pointer + "/count",
            "run_spec.count_required",
            "Run mode 'counted' requires 'count'.");
    }
    if (output.mode != "counted" && output.hasCount)
    {
        report.error(
            pointer + "/count",
            "run_spec.count_not_applicable",
            "'count' applies only to run mode 'counted'.");
    }
    if (output.mode == "interval" && !output.hasIntervalSeconds)
    {
        report.error(
            pointer + "/intervalSeconds",
            "run_spec.interval_required",
            "Run mode 'interval' requires 'intervalSeconds'.");
    }
    if (output.mode != "interval" && output.hasIntervalSeconds)
    {
        report.error(
            pointer + "/intervalSeconds",
            "run_spec.interval_not_applicable",
            "'intervalSeconds' applies only to run mode 'interval'.");
    }

    if (const pf_JsonValue* overlap = optionalMember(*object, "overlap"))
    {
        readString(overlap, pointer + "/overlap", output.overlap, report);
        if (output.overlap != "skip" && output.overlap != "queue")
        {
            report.error(pointer + "/overlap", "schema.enum", "Overlap must be skip or queue.");
        }
    }
    if (const pf_JsonValue* warmStart = optionalMember(*object, "warmStart"))
    {
        const std::string warmPointer = pointer + "/warmStart";
        const Object* warmObject = expectObject(warmStart, warmPointer, report);
        if (warmObject)
        {
            checkAllowedProperties(
                *warmObject,
                {"policy", "fallback"},
                warmPointer,
                report,
                options.rejectUnknownProperties);
            if (const pf_JsonValue* policy = optionalMember(*warmObject, "policy"))
            {
                readString(policy, warmPointer + "/policy", output.warmStart.policy, report);
                if (output.warmStart.policy != "carry_when_compatible" &&
                    output.warmStart.policy != "cold")
                {
                    report.error(
                        warmPointer + "/policy",
                        "schema.enum",
                        "A warm-start policy must be carry_when_compatible or cold.");
                }
            }
            if (const pf_JsonValue* fallback = optionalMember(*warmObject, "fallback"))
            {
                readString(fallback, warmPointer + "/fallback", output.warmStart.fallback, report);
                if (output.warmStart.fallback != "cold")
                {
                    report.error(
                        warmPointer + "/fallback",
                        "schema.const",
                        "The only defined warm-start fallback is 'cold'.");
                }
            }
        }
    }
    if (const pf_JsonValue* stop = optionalMember(*object, "stop"))
    {
        const std::string stopPointer = pointer + "/stop";
        const Object* stopObject = expectObject(stop, stopPointer, report);
        if (stopObject)
        {
            checkAllowedProperties(
                *stopObject,
                {"consecutiveFailures", "maxRuns"},
                stopPointer,
                report,
                options.rejectUnknownProperties);
            if (const pf_JsonValue* failures = optionalMember(*stopObject, "consecutiveFailures"))
            {
                readUInt32(failures, stopPointer + "/consecutiveFailures", output.stop.consecutiveFailures, report);
                if (output.stop.consecutiveFailures == 0U)
                {
                    report.error(
                        stopPointer + "/consecutiveFailures",
                        "schema.minimum",
                        "consecutiveFailures must be at least one.");
                }
            }
            if (const pf_JsonValue* maxRuns = optionalMember(*stopObject, "maxRuns"))
            {
                readUInt32(maxRuns, stopPointer + "/maxRuns", output.stop.maxRuns, report);
                output.stop.hasMaxRuns = true;
                if (output.stop.maxRuns == 0U)
                {
                    report.error(
                        stopPointer + "/maxRuns",
                        "schema.minimum",
                        "maxRuns must be at least one; zero runs is not a schedule.");
                }
            }
        }
    }
}

/** Read the optional top-level 'observability' block. */
void parseObservability(
    const pf_JsonValue* value,
    const std::string& pointer,
    pf_ObservabilitySpec& output,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options)
{
    if (!value) return;
    const Object* object = expectObject(value, pointer, report);
    if (!object) return;
    checkAllowedProperties(
        *object,
        {"results", "logs"},
        pointer,
        report,
        options.rejectUnknownProperties);
    output = pf_ObservabilitySpec();
    output.present = true;

    if (const pf_JsonValue* results = optionalMember(*object, "results"))
    {
        const std::string resultsPointer = pointer + "/results";
        const Object* resultsObject = expectObject(results, resultsPointer, report);
        if (resultsObject)
        {
            checkAllowedProperties(
                *resultsObject,
                {"stream", "include"},
                resultsPointer,
                report,
                options.rejectUnknownProperties);
            if (const pf_JsonValue* stream = optionalMember(*resultsObject, "stream"))
            {
                readBool(stream, resultsPointer + "/stream", output.results.stream, report);
            }
            if (const pf_JsonValue* include = optionalMember(*resultsObject, "include"))
            {
                std::vector<std::string> parsed;
                if (readStringArray(include, resultsPointer + "/include", parsed, report, false, true))
                {
                    if (parsed.empty())
                    {
                        report.error(
                            resultsPointer + "/include",
                            "schema.min_items",
                            "'include' must name at least one scope; omit it to accept the "
                            "default [\"overall\"].");
                    }
                    else
                    {
                        for (std::size_t index = 0U; index < parsed.size(); ++index)
                        {
                            if (parsed[index] != "overall" && parsed[index] != "masters" &&
                                parsed[index] != "subproblems")
                            {
                                report.error(
                                    resultsPointer + "/include/" + std::to_string(index),
                                    "schema.enum",
                                    "An include entry must be overall, masters, or subproblems.");
                            }
                        }
                        output.results.include = std::move(parsed);
                    }
                }
            }
        }
    }
    if (const pf_JsonValue* logs = optionalMember(*object, "logs"))
    {
        const std::string logsPointer = pointer + "/logs";
        const Object* logsObject = expectObject(logs, logsPointer, report);
        if (logsObject)
        {
            checkAllowedProperties(
                *logsObject,
                {"display", "persist"},
                logsPointer,
                report,
                options.rejectUnknownProperties);
            if (const pf_JsonValue* display = optionalMember(*logsObject, "display"))
            {
                readString(display, logsPointer + "/display", output.logs.display, report);
                if (output.logs.display != "none" && output.logs.display != "fanin" &&
                    output.logs.display != "per_service" && output.logs.display != "tmux")
                {
                    report.error(
                        logsPointer + "/display",
                        "schema.enum",
                        "A log display must be none, fanin, per_service, or tmux.");
                }
            }
            if (const pf_JsonValue* persist = optionalMember(*logsObject, "persist"))
            {
                readBool(persist, logsPointer + "/persist", output.logs.persist, report);
            }
        }
    }
}

/**
 * Read the optional top-level 'catalog' block.
 *
 * INERT: nothing here reaches the runtime, so nothing here is refused. The one
 * rule is that applicationId is a stable ID, because a catalogue key that
 * cannot be spelled in a path or a topic name is not a key.
 */
void parseCatalog(
    const pf_JsonValue* value,
    const std::string& pointer,
    pf_CatalogSpec& output,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options)
{
    if (!value) return;
    const Object* object = expectObject(value, pointer, report);
    if (!object) return;
    checkAllowedProperties(
        *object,
        {"applicationId", "title", "tags"},
        pointer,
        report,
        options.rejectUnknownProperties);
    output = pf_CatalogSpec();
    output.present = true;

    if (const pf_JsonValue* applicationId = optionalMember(*object, "applicationId"))
    {
        if (readString(applicationId, pointer + "/applicationId", output.applicationId, report) &&
            !isStableId(output.applicationId))
        {
            report.error(
                pointer + "/applicationId",
                "catalog.application_id",
                "A catalog applicationId may contain only letters, digits, underscore, "
                "period, and hyphen.");
        }
    }
    if (const pf_JsonValue* title = optionalMember(*object, "title"))
    {
        readString(title, pointer + "/title", output.title, report, true, true);
    }
    readStringArray(optionalMember(*object, "tags"), pointer + "/tags", output.tags, report, false, true);
}

/**
 * Every explicit service id a placement can resolve to, including the ones
 * inside an `auto` placement's alternatives.
 *
 * A LOCAL BLOCK ID IS COLLECTED HERE TOO, and that is deliberate
 * rather than incidental. A block id and a service id are the same number in
 * the same namespace: both name a block inside the model text, both index
 * subprobs.data, and the graph builder makes ONE physical node per unique id
 * either way. So the existing topology.service_id_duplicate rule enforces
 * uniqueness across BOTH spellings with no new rule, and a document that
 * placed block 10058 locally on one node and service 10058 explicitly on
 * another is refused exactly as two explicit spellings of it would be.
 */
void collectExplicitServiceIds(
    const pf_PlacementSpec& placement,
    std::vector<std::uint64_t>& output)
{
    if (placement.mode == pf_PlacementSpec::Mode::Explicit)
    {
        for (const std::uint64_t id : placement.explicitServiceIds) output.push_back(id);
        return;
    }
    if (placement.mode == pf_PlacementSpec::Mode::Local)
    {
        if (placement.localBlockId != 0U) output.push_back(placement.localBlockId);
        return;
    }
    for (const pf_PlacementSpec& alternative : placement.alternatives)
    {
        collectExplicitServiceIds(alternative, output);
    }
}

void validateProblemSemantics(
    pf_ProblemDefinition& problem,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options)
{
    if (problem.nodes.find(problem.rootNodeId) == problem.nodes.end())
    {
        report.error("/topology/rootNodeId", "topology.root_missing", "rootNodeId does not name a declared node.");
        return;
    }

    std::map<std::string, std::vector<const pf_ProblemBoundarySpec*>> children;
    std::map<std::string, const pf_ProblemBoundarySpec*> parent;
    std::set<std::pair<std::string, std::string>> edgePairs;

    for (const auto& boundaryItem : problem.boundaries)
    {
        const pf_ProblemBoundarySpec& boundary = boundaryItem.second;
        const std::string pointer = "/topology/boundaries/" +
            pf_Json::escapePointerToken(boundary.id);
        const auto parentNode = problem.nodes.find(boundary.parentNodeId);
        const auto childNode = problem.nodes.find(boundary.childNodeId);
        if (parentNode == problem.nodes.end())
        {
            report.error(pointer + "/parentNodeId", "topology.node_ref", "The parent node is not declared.");
        }
        if (childNode == problem.nodes.end())
        {
            report.error(pointer + "/childNodeId", "topology.node_ref", "The child node is not declared.");
        }
        if (boundary.parentNodeId == boundary.childNodeId)
        {
            report.error(pointer, "topology.self_edge", "A boundary cannot connect a node to itself.");
        }
        if (!edgePairs.insert({boundary.parentNodeId, boundary.childNodeId}).second)
        {
            report.error(pointer, "topology.duplicate_edge", "The parent-child edge is duplicated.");
        }
        if (parent.find(boundary.childNodeId) != parent.end())
        {
            report.error(
                pointer + "/childNodeId",
                "topology.multiple_parents",
                "A nested-decomposition node may have only one parent boundary.");
        }
        else
        {
            parent[boundary.childNodeId] = &boundary;
        }
        children[boundary.parentNodeId].push_back(&boundary);

        const bool price = boundary.paradigm == pf_DecompositionParadigm::PriceDirected;
        const bool bindingCompatible = price
            ? (boundary.binding == pf_DecompositionBinding::DantzigWolfe ||
               boundary.binding == pf_DecompositionBinding::Lagrangian)
            : (boundary.binding == pf_DecompositionBinding::Benders ||
               boundary.binding == pf_DecompositionBinding::PrimalSubgradient);
        if (!bindingCompatible)
        {
            report.error(
                pointer + "/binding",
                "boundary.binding_mismatch",
                "The binding is not compatible with the boundary paradigm.");
        }

        if (parentNode != problem.nodes.end())
        {
            const pf_ServiceRole requiredRole = pf_ProblemInput::masterRoleFor(boundary.paradigm);
            if (parentNode->second.services.find(requiredRole) == parentNode->second.services.end())
            {
                report.error(
                    pointer + "/parentNodeId",
                    "boundary.master_service_missing",
                    "The parent node lacks the master service role required by this boundary paradigm.");
            }
        }
        if (childNode != problem.nodes.end())
        {
            const pf_ServiceRole requiredRole = pf_ProblemInput::subproblemRoleFor(boundary.paradigm);
            if (childNode->second.services.find(requiredRole) == childNode->second.services.end())
            {
                report.error(
                    pointer + "/childNodeId",
                    "boundary.subproblem_service_missing",
                    "The child node lacks the subproblem service role required by this boundary paradigm.");
            }
        }

        for (std::size_t index = 0U; index < boundary.couplingDeclarations.size(); ++index)
        {
            const pf_CouplingDeclaration& declaration = boundary.couplingDeclarations[index];
            const std::string declarationPointer = pointer + "/coupling/declarations/" + std::to_string(index);
            if (!declaration.ownerNodeId.empty() &&
                declaration.ownerNodeId != boundary.parentNodeId &&
                declaration.ownerNodeId != boundary.childNodeId)
            {
                report.error(
                    declarationPointer + "/ownerNodeId",
                    "coupling.owner_outside_boundary",
                    "ownerNodeId must name the parent or child of this boundary.");
            }
        }

        // SUBSTITUTE IS INVALID FOR A RESOURCE CHILD.
        //
        // Refused here, in the document, AND asserted again at runtime in the
        // RMP manager -- the two are not redundant. This sees what the
        // definition ASKED FOR; the runtime sees what the precedence chain
        // (attribute, then per-service env, then global env) actually RESOLVED
        // to, which a document cannot know.
        //
        // The reason is ruling P3's distinguishability. Substitute is honest on
        // the price path because DIP's internal CBC fallback is a real, if
        // degraded, way to price a block. There is no surrogate for a CUT: the
        // master holds no copy of the child's recourse model, so a manufactured
        // cut would either exclude feasible allocations or bound nothing -- and
        // BOTH would be reported as optimal rather than as degraded, which is
        // exactly the distinction P3 exists to preserve.
        if (boundary.paradigm == pf_DecompositionParadigm::ResourceDirected &&
            boundary.options.isObject())
        {
            const pf_JsonValue* const onMissing = boundary.options.find("onMissingSubproblem");
            if (onMissing != nullptr && onMissing->isString())
            {
                const std::string requested = onMissing->asString();

                // The compound retry form is checked on its TAIL as well as its
                // head: "retry:3:then=substitute" is a request for Substitute
                // that merely takes three rounds to arrive at.
                const bool namesSubstitute =
                    requested.find("substitute") != std::string::npos;
                if (namesSubstitute)
                {
                    report.error(
                        pointer + "/options/onMissingSubproblem",
                        "boundary.substitute_invalid_for_resource",
                        "Substitute is not a valid missing-subproblem policy for a "
                        "resource-directed boundary: there is no surrogate for a cut, so a "
                        "substituted child would either exclude feasible allocations or bound "
                        "nothing, and both would be reported as optimal. Use abort (the "
                        "default for a resource child) or retry.");
                }
            }
        }

        // THE KEY IS ACCEPTED AND APPLIED BY NOTHING, AND SAYING SO IS
        // THE WHOLE OF THIS RULE.
        //
        // onMissingSubproblem is read in exactly one place in this tree: the
        // refusal directly above, which decides whether the DOCUMENT is
        // valid. Nothing carries the value past validation. The runtime's
        // policy comes from pf_FailurePolicyTable::resolve(), whose four
        // levels are the attribute map, PF_SUBPROB_POLICY_<serviceId>,
        // PF_MISSING_SUBPROB_POLICY and the built-in default -- and the
        // attribute map has exactly one writer, the resource-default force at
        // pf_RmpService_Solver_Manager.cpp (source "resource_default"). There
        // is no member on pf_ProblemServiceBindingSpec for the policy and no
        // code that would fill one. A definition that sets this key is
        // therefore configuring nothing, and this warning tells it so.
        //
        // WHY A WARNING AND NOT A WIRE. Carrying the key to the
        // attribute level would decide substitute-on-a-mid, which is an open
        // policy question: pf_ProblemGraph_Builder.cpp says in full why the
        // mid-child refusal is designed and deliberately not enforced, and
        // tests/fixtures/pf005x argues the other side. Wiring the
        // key would answer that question by deleting one side of it. Making
        // the gap visible answers nothing and hides nothing.
        //
        // WHY NOT AN ERROR. Every document in the tree that sets the key
        // validates, and an error would refuse every one of them.
        if (boundary.options.isObject() &&
            boundary.options.find("onMissingSubproblem") != nullptr)
        {
            report.warning(
                pointer + "/options/onMissingSubproblem",
                "boundary.option_not_applied",
                "onMissingSubproblem is accepted on this boundary and is NOT applied at "
                "runtime: no path carries the key from the definition to the "
                "missing-subproblem policy. That policy is resolved from "
                "PF_SUBPROB_POLICY_<serviceId>, then PF_MISSING_SUBPROB_POLICY, then the "
                "resource-child default -- see docs/design/DESIGN_FAILURE_POLICY.md. The "
                "value written here still decides whether this document is refused as "
                "boundary.substitute_invalid_for_resource, and it decides nothing else.");
        }
    }

    // D12 (v1): a node's DOWNWARD boundaries must all carry one paradigm.
    //
    // A node that masters some children price-directed and others
    // resource-directed is a hybrid master: one module would have to run two
    // decomposition algorithms over one model at once, and neither the graph
    // projection nor the solver managers have a shape for that. It is a roadmap
    // item, not a defect.
    //
    // This says nothing about a mid node's UP direction. A mid may be a
    // resource subproblem to its parent and a price master to its children --
    // that is the nested-mixed example, and it stays legal, because the two
    // directions are two different modules on the same logical node.
    for (const auto& childItem : children)
    {
        const std::vector<const pf_ProblemBoundarySpec*>& outgoing = childItem.second;
        if (outgoing.size() < 2U) continue;
        const pf_DecompositionParadigm first = outgoing.front()->paradigm;
        for (const pf_ProblemBoundarySpec* boundary : outgoing)
        {
            if (boundary->paradigm == first) continue;
            report.error(
                "/topology/nodes/" + pf_Json::escapePointerToken(childItem.first),
                "topology.mixed_downward_paradigms",
                "All child boundaries of one node must share a paradigm in this schema version; "
                "a per-node hybrid master (price-directed and resource-directed children at the "
                "same node) is a roadmap item. A mid node may still differ UP versus DOWN. "
                "Ask `pf capabilities --json` for what this build DOES execute -- its "
                "coordinationMethods and its engine/role table -- rather than inferring it from "
                "this refusal; roadmap: docs/design/ag_campaign_schema.md s11.6, "
                "'the ratchet refusals a document meets'.");
            break;
        }
    }

    if (problem.nodes.size() == 1U)
    {
        if (!problem.boundaries.empty())
        {
            report.error("/topology/boundaries", "topology.single_node_edges", "A single-node topology must have no boundaries.");
        }
    }
    else if (problem.boundaries.size() != problem.nodes.size() - 1U)
    {
        report.error(
            "/topology/boundaries",
            "topology.edge_count",
            "A tree with N nodes must contain exactly N-1 boundaries.");
    }

    if (parent.find(problem.rootNodeId) != parent.end())
    {
        report.error("/topology/rootNodeId", "topology.root_has_parent", "The root node must not have a parent boundary.");
    }
    for (const auto& nodeItem : problem.nodes)
    {
        if (nodeItem.first != problem.rootNodeId && parent.find(nodeItem.first) == parent.end())
        {
            report.error(
                "/topology/nodes/" + pf_Json::escapePointerToken(nodeItem.first),
                "topology.parent_missing",
                "Every non-root node must have exactly one parent boundary.");
        }
    }

    std::set<std::string> visited;
    std::set<std::string> visiting;
    struct TraversalFrame
    {
        std::string nodeId;
        std::size_t expectedLevel = 0U;
        bool exiting = false;
    };

    // Use an explicit stack.  The input topology is network/LLM supplied, so
    // semantic validation must not consume the process call stack even when a
    // caller raises maxTopologyDepth or supplies a very long invalid chain.
    std::vector<TraversalFrame> traversal;
    bool depthLimitReported = false;
    traversal.push_back({problem.rootNodeId, 0U, false});
    while (!traversal.empty())
    {
        TraversalFrame frame = std::move(traversal.back());
        traversal.pop_back();

        if (frame.exiting)
        {
            visiting.erase(frame.nodeId);
            continue;
        }
        if (visiting.find(frame.nodeId) != visiting.end())
        {
            report.error(
                "/topology/nodes/" + pf_Json::escapePointerToken(frame.nodeId),
                "topology.cycle",
                "The topology contains a cycle.");
            continue;
        }
        if (visited.find(frame.nodeId) != visited.end()) continue;

        visiting.insert(frame.nodeId);
        visited.insert(frame.nodeId);

        const auto nodeIterator = problem.nodes.find(frame.nodeId);
        if (nodeIterator == problem.nodes.end())
        {
            visiting.erase(frame.nodeId);
            continue;
        }
        const pf_ProblemNodeSpec& node = nodeIterator->second;
        const std::string nodePointer =
            "/topology/nodes/" + pf_Json::escapePointerToken(node.id);
        if (static_cast<std::size_t>(node.level) != frame.expectedLevel)
        {
            report.error(
                nodePointer + "/level",
                "topology.level_mismatch",
                "The declared level does not equal its tree depth from the root.");
        }
        if (frame.expectedLevel > options.maxTopologyDepth && !depthLimitReported)
        {
            report.error(
                nodePointer + "/level",
                "topology.depth_limit",
                "The topology exceeds the configured maximum depth (" +
                    std::to_string(options.maxTopologyDepth) + " levels). This bound is the "
                    "CODEC'S OWN option and it is not the frontier: a FOUR-level document was "
                    "measured and this build accepts it, so a topology deeper than "
                    "the three the lanes prove is UNPROVEN rather than refused, and `--deep` "
                    "says so as a coverage advisory. Ask `pf capabilities --json` for what this "
                    "build executes; roadmap: docs/design/ag_campaign_schema.md s11.6, "
                    "'the ratchet refusals a document meets'.");
            depthLimitReported = true;
        }

        const auto childIterator = children.find(frame.nodeId);
        const bool hasChildren =
            childIterator != children.end() && !childIterator->second.empty();
        const pf_ProblemNodeRole requiredRole = frame.nodeId == problem.rootNodeId
            ? pf_ProblemNodeRole::Master
            : (hasChildren ? pf_ProblemNodeRole::Mid : pf_ProblemNodeRole::Subproblem);
        if (node.role != requiredRole)
        {
            report.error(
                nodePointer + "/role",
                "topology.role_mismatch",
                "Node role is inconsistent with its root/internal/leaf position in the tree.");
        }

        traversal.push_back({frame.nodeId, frame.expectedLevel, true});
        if (hasChildren)
        {
            // Reverse push preserves the deterministic order of the boundary
            // vector while using a LIFO traversal stack.
            for (auto boundaryIterator = childIterator->second.rbegin();
                 boundaryIterator != childIterator->second.rend();
                 ++boundaryIterator)
            {
                traversal.push_back({
                    (*boundaryIterator)->childNodeId,
                    frame.expectedLevel + 1U,
                    false});
            }
        }
    }
    if (visited.size() != problem.nodes.size())
    {
        report.error("/topology", "topology.disconnected", "The topology is not one connected tree rooted at rootNodeId.");
    }

    std::set<std::string> usedModels;
    std::set<std::string> usedData;

    // EXPLICIT SERVICE IDS ARE UNIQUE ACROSS NODES. Within one placement array
    // the rule already exists (schema.unique_items), and one node's several
    // roles SHARE an id on purpose -- a mid is a single process that is a
    // subproblem to its parent and a master to its children, and every mid
    // fixture in the tree spells it that way. Two different NODES naming one
    // id is the case the runtime cannot represent: the graph builder makes one
    // physical node per globally unique id, so both logical children connect
    // to it, and pf_Rmp_Module::addAssociatedSubprobService() then refuses the
    // second with SUBPROB_EXISTS -- a return value the OverallProblem listener
    // discards. The second child would vanish from the master's routing and
    // block association with no diagnostic anywhere, so the definition is
    // refused here, which is the layer the tree already puts this rule in.
    std::map<std::uint64_t, std::string> nodeByExplicitServiceId;

    for (const auto& nodeItem : problem.nodes)
    {
        const pf_ProblemNodeSpec& node = nodeItem.second;
        const std::string nodePointer = "/topology/nodes/" + pf_Json::escapePointerToken(node.id);
        for (const auto& serviceItem : node.services)
        {
            const pf_ProblemServiceBindingSpec& service = serviceItem.second;
            const std::string servicePointer = nodePointer + "/services/" +
                pf_Json::escapePointerToken(pf_ProblemInput::toString(service.role));

            {
                std::vector<std::uint64_t> placedIds;
                collectExplicitServiceIds(service.placement, placedIds);
                for (const std::uint64_t placedId : placedIds)
                {
                    const auto owner = nodeByExplicitServiceId.find(placedId);
                    if (owner == nodeByExplicitServiceId.end())
                    {
                        nodeByExplicitServiceId.emplace(placedId, node.id);
                    }
                    else if (owner->second != node.id)
                    {
                        report.error(
                            servicePointer +
                                (service.placement.mode == pf_PlacementSpec::Mode::Local
                                     ? "/placement/local/blockId"
                                     : "/placement/explicit/serviceIds"),
                            "topology.service_id_duplicate",
                            "Service ID " + std::to_string(placedId)
                                + " is already placed on node '" + owner->second
                                + "'. Two nodes cannot share one service.");
                    }
                }
            }

            if (problem.models.find(service.modelRef) == problem.models.end())
            {
                report.error(servicePointer + "/modelRef", "resource.model_ref", "The referenced model is not declared.");
            }
            else
            {
                usedModels.insert(service.modelRef);
            }
            for (std::size_t index = 0U; index < service.dataRefs.size(); ++index)
            {
                if (problem.data.find(service.dataRefs[index]) == problem.data.end())
                {
                    report.error(
                        servicePointer + "/dataRefs/" + std::to_string(index),
                        "resource.data_ref",
                        "The referenced data resource is not declared.");
                }
                else
                {
                    usedData.insert(service.dataRefs[index]);
                }
            }

            //--------------------------------------------------------------
            // NO CERTIFICATION OR SPECULATION POLICY ON
            // A MID'S priceSubproblem BINDING.
            //
            // A MID answers its parent by running a whole inner campaign; it
            // executes no certify rider and no farm. The builder stamps a mid binding's policy
            // on the mid's PARENT (pf_ProblemGraph_Builder.cpp, the
            // certification and speculation mirrors), so the parent would owe
            // the mid's claim a rider the mid cannot answer, or farm a child
            // that cannot be perturbed -- a policy honoured by nothing. It is
            // refused HERE, before the builder runs, naming the node and the
            // policy. The repair is the leaves: a policy belongs on the bindings
            // of the engines that make the claims, and the mid's own closing
            // claim carries their proofs up (pf_MidReplyToken).
            //--------------------------------------------------------------
            if (service.role == pf_ServiceRole::PriceSubproblem &&
                children.find(node.id) != children.end())
            {
                const bool certifies = service.solver.guarantee.certification.present;
                const bool speculates = service.solver.speculation.present;
                if (certifies || speculates)
                {
                    report.error(
                        servicePointer + (certifies ? "/solver/guarantee/certification"
                                                    : "/solver/speculation"),
                        pf_ErrorCodes::PolicyMidBinding,
                        std::string("Node '") + node.id + "' is a MID -- a master to its own "
                            "children -- and its priceSubproblem binding carries a " +
                            (certifies ? (speculates ? "certification policy and a speculation "
                                                       "policy"
                                                     : "certification policy")
                                       : "speculation policy") +
                            ". A mid runs an inner campaign; it executes no certify rider "
                            "and no farm, so a policy here is honoured by nothing (the "
                            "builder would stamp it on the mid's parent). Put the policy on "
                            "the priceSubproblem bindings of the mid's LEAVES: a mid's own "
                            "closing claim is `proven` only when every closing claim of its "
                            "inner campaign was, so their proofs carry up. (A mid that "
                            "executes a rider itself is MIDCERT-1, a Phase C item.)");
                }
            }

            //--------------------------------------------------------------
            // THE LOCAL PLACEMENT RULES.
            //
            // Four refusals, and each one names a capability this build does
            // not have rather than a taste it does not share. They are checked
            // here, in the per-service loop, because each needs a fact this
            // loop already holds: the ROLE, the node's CHILDREN (leafness), the
            // PARENT BOUNDARY's paradigm, and the effective ENGINE.
            //
            // The whole block is reached only by a binding that says 'local'.
            //--------------------------------------------------------------
            if (service.placement.mode == pf_PlacementSpec::Mode::Local)
            {
                // LOCAL IS A LEAF, AND NOT A MASTER SIDE OF ANYTHING.
                //
                // THE TWO RULES ARE SPLIT ON THE AXIS THEY ACTUALLY MEASURE,
                // so that each is reachable alone on a document valid in every
                // other respect and a report never carries both for one
                // mistake. This one owns POSITION IN THE TREE:
                //
                //   master-side  a master solves by running a campaign, not by
                //                answering one pricing request.
                //   non-leaf     a MID is a master to its own children, so
                //                solving it in its parent's process would mean
                //                running a whole inner campaign there. It is
                //                also what the provenance argument rests on: a
                //                LEAF's own model IS the whole of its answer
                //                (F'[k] = F[k] at a leaf), and
                //                that is what makes a local column sound.
                //
                // The PARADIGM is the next rule's business, not this one's.
                const bool isLeaf = children.find(node.id) == children.end();
                const bool masterSide = pf_ProblemInput::serviceRoleIsMasterSide(service.role);
                if (masterSide || !isLeaf)
                {
                    report.error(
                        servicePointer + "/placement/local",
                        "placement.local_role_invalid",
                        std::string("A local placement is legal only on a LEAF subproblem "
                                    "node's binding. This binding is role '") +
                            pf_ProblemInput::toString(service.role) + "' on node '" + node.id +
                            (masterSide ? "', which is a master role."
                                        : "', which is a master to its own children.") +
                            " A master and a mid solve by running a campaign, not by answering "
                            "one pricing request, and this version places only the one solve. "
                            "Place it explicitly, or move the designation down to the leaves.");
                }

                // THE BOUNDARY ABOVE IT MUST PRICE.
                //
                // The other axis, and the reason it is a separate code: this is
                // the rule a Benders leaf meets. Such a leaf is a perfectly
                // well-formed resourceSubproblem at a leaf position -- the rule
                // above has nothing to say about it -- and what is wrong is the
                // CORE it would need: a Benders child answers with a cut derived
                // from LP duality, and the in-process path this version adds
                // prices columns. Recorded as phase three.
                const auto parentBoundary = parent.find(node.id);
                if (parentBoundary != parent.end() &&
                    parentBoundary->second->paradigm == pf_DecompositionParadigm::ResourceDirected)
                {
                    report.error(
                        servicePointer + "/placement/local",
                        "placement.local_boundary_invalid",
                        "A local placement is legal only under a price_directed boundary. The "
                        "boundary above this node is resource_directed, so the child answers "
                        "with a Benders cut rather than with a column, and the in-process path "
                        "this version adds prices columns. Place it explicitly, or make the "
                        "boundary price-directed.");
                }

                // THE ENGINE MUST BE ONE THIS BUILD CAN RUN IN PROCESS.
                //
                // RATCHET-SHAPED: a valid definition this build cannot execute,
                // and it names its retirement condition. SYMPHONY is excluded
                // for three reasons, all about the container rather than about
                // the solver: it loads only through OsiSym, it wants a
                // process-lifetime environment sitting beside DIP's on the DIP
                // thread, and its container's cached objective pointer is a
                // use-after-free hazard.
                if (service.solver.engine != pf_SolverEngine::Highs &&
                    service.solver.engine != pf_SolverEngine::Cbc &&
                    service.solver.engine != pf_SolverEngine::Clp)
                {
                    report.error(
                        servicePointer + "/solver/engine",
                        "placement.local_engine_unsupported",
                        std::string("A local placement's engine must be 'highs', 'cbc' or "
                                    "'clp'; this binding names '") +
                            pf_ProblemInput::toString(service.solver.engine) +
                            "'. The in-process solve drives an OsiClp container, which "
                            "SYMPHONY cannot load and cuopt does not target; omit 'solver' "
                            "entirely and a local binding defaults to 'highs'. The refusal "
                            "retires for SYMPHONY when BH3-C closes the C0-001/C0-002 queue "
                            "on the OsiSym container.");
                }

                // NO GUARANTEE, NO SPECULATION, IN PROCESS.
                //
                // Also RATCHET-shaped. The certification, farm and rider
                // machinery lives on the WIRE exchange and on the remote
                // reply's retCode -- a local block has neither, so a guarantee
                // stated here would be carried through the document and
                // honoured by nothing, which is the one outcome a guarantee
                // must never have.
                if (service.solver.guarantee.present || service.solver.speculation.present)
                {
                    report.error(
                        servicePointer + "/solver",
                        "placement.local_guarantee_unsupported",
                        "A local placement cannot carry 'solver.guarantee' or "
                        "'solver.speculation'. Both are answered by the remote reply's return "
                        "code and by the master's ledger over the wire exchange, and a local "
                        "block has no reply and no exchange; honouring neither while accepting "
                        "both is what this refuses. Place the binding explicitly if the "
                        "certificate is required.");
                }
            }

            // D2: engine/role compatibility. DIP drives a Dantzig-Wolfe master
            // and has no meaning anywhere else; SYMPHONY is a subproblem MIP
            // solver; CLP and CBC are general and land on either side of a
            // resource-directed boundary. HIGHS is legal at every role but the
            // price master, CUOPT at the two subproblem roles, CUSTOM at any
            // role. Whether this build can run the engine is a separate answer,
            // solverEngineIsExecutable(): HIGHS runs, CUOPT when its probe
            // passes, CUSTOM never; an engine it cannot run is carried as a
            // runtime note and refused at submit, not rejected here.
            if (!pf_ProblemInput::solverEngineAllowedForRole(service.solver.engine, service.role))
            {
                report.error(
                    servicePointer + "/solver/engine",
                    "solver.engine_role_incompatible",
                    std::string("Solver engine '") +
                        pf_ProblemInput::toString(service.solver.engine) +
                        "' cannot be selected for service role '" +
                        pf_ProblemInput::toString(service.role) + "'.");
            }

            // INTEGER RECOURSE IS REFUSED.
            //
            // A resource subproblem answers with a CUT, and every derivation in
            // docs/design/benders_cut_algebra.md uses LP duality. An integer
            // recourse problem has no such dual: the multipliers a
            // branch-and-bound solve reports certify nothing about the value
            // function, so the cuts would be INVALID rather than merely weak --
            // and an invalid cut is adopted by the master as a constraint and
            // the result reported as optimal.
            //
            // Selecting an integer-capable engine for a resource subproblem is
            // the document DECLARING an integer recourse, and that is what this
            // refuses. It is distinct from solver.engine_role_incompatible
            // above, which answers the mechanical question "can this engine run
            // this role at all" -- Cbc mechanically can; what it cannot do is
            // produce the duals this binding requires.
            //
            // THE AUTHORITATIVE CHECK IS AT RUNTIME, and this does not replace
            // it: a document may select clp and still supply a model with
            // integer columns in it, which only the compiled model can reveal.
            // pf_SubprobService_Solver_Manager::setupResourceSubproblem()
            // refuses that, under this same rule name.
            if (service.role == pf_ServiceRole::ResourceSubproblem &&
                (service.solver.engine == pf_SolverEngine::Cbc ||
                 service.solver.engine == pf_SolverEngine::Symphony ||
                 service.solver.engine == pf_SolverEngine::Dip))
            {
                report.error(
                    servicePointer + "/solver/engine",
                    "problem.integer_resource_recourse",
                    std::string("A resource subproblem's model must be continuous, so engine '") +
                        pf_ProblemInput::toString(service.solver.engine) +
                        "' cannot be selected for it. Benders cuts are derived from LP "
                        "duality, which integer recourse does not provide; the cuts would be "
                        "invalid rather than weak. Use clp.");
            }

            // The guarantee, continued: the fallback engine must itself be
            // legal for THIS role, per the same engine/role table above. A
            // fallback onto an engine the role cannot run is a fallback that
            // would fail the moment it is taken, so it is refused as a
            // document error rather than carried as an unexecutable capability.
            // The check lives here rather than in parseSolver for the reason
            // solver.engine_role_incompatible does: it needs the role.
            if (service.solver.guarantee.present &&
                service.solver.guarantee.onUncertifiedAction == "fallback" &&
                service.solver.guarantee.hasFallbackEngine &&
                !pf_ProblemInput::solverEngineAllowedForRole(
                    service.solver.guarantee.fallbackEngine, service.role))
            {
                report.error(
                    servicePointer + "/solver/guarantee/onUncertified/engine",
                    "solver.guarantee_fallback_engine_role_incompatible",
                    std::string("Fallback engine '") +
                        pf_ProblemInput::toString(service.solver.guarantee.fallbackEngine) +
                        "' cannot be selected for service role '" +
                        pf_ProblemInput::toString(service.role) +
                        "', so it is not a fallback this role could take.");
            }

            // THE CERTIFIER MUST PROVE. On a price
            // child, action 'fallback' names the engine the uncertified round
            // is RE-SOLVED by to certify it (pf_SubprobService_Solver_Manager's
            // certification solve; 'symphony' when no engine is named, which
            // the codec refuses in parseSolver anyway). An engine whose caps()
            // cannot report a PROOF status answers every round unproven, so it
            // certifies nothing, and a document naming one as the certifier
            // would pass `--dry-run --deep` with no refusal. The capability is read
            // from pf_EngineNameProvesStatuses (pf_ProblemInput.h), the table
            // pf_BendersMaster_Tests pins against every registered engine's
            // caps(): the codec cannot link the engine registry.
            if (service.role == pf_ServiceRole::PriceSubproblem &&
                service.solver.guarantee.present &&
                service.solver.guarantee.onUncertifiedAction == "fallback")
            {
                const std::string certifier = service.solver.guarantee.hasFallbackEngine
                    ? std::string(pf_ProblemInput::toString(service.solver.guarantee.fallbackEngine))
                    : std::string("symphony");
                if (!pf_EngineNameProvesStatuses(certifier))
                {
                    report.error(
                        servicePointer + "/solver/guarantee/onUncertified/engine",
                        "solver.certifier_cannot_prove",
                        "Price child '" + node.id + "' names '" + certifier + "' as its"
                        " certifying engine, and '" + certifier + "' cannot report a proof"
                        " status (caps().proofStatuses is false), so every certification solve"
                        " it ran would itself be unproven. Name a certifier that proves:"
                        " symphony, highs, cbc or clp.");
                }
            }

            // A PRICE
            // BINDING THAT COULD NEVER CLOSE. The closing-claim census settles a price
            // child's closing claim only on `proven`. An engine whose caps()
            // cannot report a proof status (cuopt) never says `proven`, so its
            // block closes only if a certifier that proves is bound for it --
            // action 'fallback', or a certification policy other than
            // 'always' (both re-solve with the named engine, else symphony,
            // as the leaf does) -- or the author declared 'best_effort' (the
            // campaign then settles feasible, unproven). Without
            // either, the run's first clean candidate-terminal round would
            // end it unsettled: refused here, before any DDS entity.
            if (service.role == pf_ServiceRole::PriceSubproblem &&
                pf_ProblemInput::solverEngineAllowedForRole(service.solver.engine, service.role) &&
                !pf_EngineNameProvesStatuses(pf_ProblemInput::toString(service.solver.engine)))
            {
                const pf_SolverGuarantee& priceGuarantee = service.solver.guarantee;
                const bool bestEffort = priceGuarantee.present &&
                    priceGuarantee.requirement == "best_effort";
                const bool certifies = priceGuarantee.present &&
                    (priceGuarantee.onUncertifiedAction == "fallback" ||
                     (priceGuarantee.certification.present &&
                      priceGuarantee.certification.mode != "always"));
                const std::string certifier = priceGuarantee.hasFallbackEngine
                    ? std::string(pf_ProblemInput::toString(priceGuarantee.fallbackEngine))
                    : std::string("symphony");
                if (!bestEffort && !(certifies && pf_EngineNameProvesStatuses(certifier)))
                {
                    const std::string engine = pf_ProblemInput::toString(service.solver.engine);
                    report.error(
                        servicePointer + "/solver/engine",
                        "solver.price_engine_cannot_prove",
                        "Price child '" + node.id + "' is bound to '" + engine + "', which cannot"
                        " report a proof status (caps().proofStatuses is false), and no certifier"
                        " is bound for this block and it is not best_effort: its closing claim"
                        " could never be proven or settled, so the run could never close. Bind a"
                        " certifier that proves (solver.guarantee onUncertified action 'fallback',"
                        " or a certification policy, with symphony, highs, cbc or clp), or declare"
                        " solver.guarantee.requirement 'best_effort' to accept an unproven answer.");
                }
            }

            //--------------------------------------------------------------
            // THE RAY-CAPABILITY RULE.
            //
            // A resource child bound to an engine whose caps().dualRays is FALSE
            // cannot produce a feasibility cut (docs/design/engine_cuopt.md s5.1).
            // Accepted, such a binding would fail honestly at run time -- the child
            // reporting that no certificate is obtained, the master seeing a silent
            // child, the campaign aborting -- and far too late: the operator would
            // learn at round one of a live campaign what the document could have
            // been refused for at submit.
            //
            // LEGALITY AND CAPABILITY ARE DIFFERENT QUESTIONS, AND BOTH ARE
            // ASKED. The block immediately above asks whether the ROLE can run
            // the engine at all; this one asks whether the engine can produce
            // the artefact THIS role's whole purpose is to produce. cuopt is
            // legal at a resourceSubproblem (the role table) and cannot certify
            // infeasibility, so it passes the first and fails the second. That
            // exact case -- ROLE-LEGAL, CAPABILITY-REFUSED -- is pinned end to
            // end by tests/e2e/assert_pfe_fallback.sh, which also asserts that
            // the ROLE code is NOT what refused it.
            //
            // WHERE THE CAPABILITY ANSWER COMES FROM. pf_EngineCapabilityFacts.h,
            // which is the SAME function every pf_Engine_*::caps() sets its own
            // dualRays bit from -- not a copy of the caps table. Two agreeing
            // tables would drift silently and validation would then accept a
            // binding the runtime could not certify, or refuse one it could.
            // The codec cannot link the engine layer to ask the registry
            // directly (that header records the measurement), so one shared
            // inline function is what makes the two sides literally the same
            // bytes.
            //
            // THIS ROLE ONLY. A price child needs no certificate and a master
            // consumes cuts rather than producing them, so the rule is stated
            // where the artefact is actually produced and nowhere else. A rule
            // applied more widely than its reason would refuse documents for a
            // capability they never needed.
            //--------------------------------------------------------------
            if (service.role == pf_ServiceRole::ResourceSubproblem)
            {
                const bool primaryHasRays = pf_EngineNameSupportsDualRays(
                    pf_ProblemInput::toString(service.solver.engine));

                const bool namesFallback =
                    service.solver.guarantee.present &&
                    service.solver.guarantee.onUncertifiedAction == "fallback" &&
                    service.solver.guarantee.hasFallbackEngine;

                const bool fallbackHasRays = namesFallback &&
                    pf_EngineNameSupportsDualRays(
                        pf_ProblemInput::toString(service.solver.guarantee.fallbackEngine));

                // (a) A ray-incapable engine with no ray-capable way out.
                if (!primaryHasRays && !(namesFallback && fallbackHasRays))
                {
                    report.error(
                        servicePointer + "/solver/engine",
                        "solver.guarantee_ray_capability_required",
                        std::string("Engine '") +
                            pf_ProblemInput::toString(service.solver.engine) +
                            "' does not report dualRays, so it cannot produce the Farkas "
                            "certificate a resource subproblem's feasibility cut is derived "
                            "from. Bind a solver.guarantee whose onUncertified action is "
                            "'fallback' and whose engine does report dualRays, or select an "
                            "engine that does.");
                }

                // (b) A named fallback that is itself ray-incapable. Separate
                // from (a) because it fails for a different reason and the
                // author needs the diagnostic that says which: a fallback onto
                // an engine that cannot certify either is not a fallback, and
                // it passes the role table cleanly on its way here.
                if (namesFallback && !fallbackHasRays)
                {
                    report.error(
                        servicePointer + "/solver/guarantee/onUncertified/engine",
                        "solver.guarantee_fallback_ray_incapable",
                        std::string("Fallback engine '") +
                            pf_ProblemInput::toString(service.solver.guarantee.fallbackEngine) +
                            "' does not report dualRays, so it could not produce the Farkas "
                            "certificate this role's feasibility cut is derived from. The "
                            "engine is legal for this role; it is the capability that is "
                            "missing.");
                }
            }

            //--------------------------------------------------------------
            // THE COMPATIBILITY RATCHET, workbench and engines entries.
            //
            // These are the standing "valid definition, unexecutable by this
            // build" refusals, carried on the same report.error path every
            // other refusal in this function uses. Each message NAMES ITS
            // RETIREMENT, so a reader who hits one learns both that it is
            // deliberate and when it stops being so.
            //
            // A note on kind. The taxonomy calls a valid-but-unexecutable
            // capability a NOTE (emitted by the graph builder, refused at submit
            // by pf_Submit_Flow) and an unsound request a REFUSAL (a diagnostic
            // code at parse or build). These are NOTE-shaped in nature and land
            // as REFUSALS in mechanism; the substitution is strictly TIGHTER,
            // never looser.
            //--------------------------------------------------------------
            // placement 'spawn' and 'auto' EXECUTE (refusal inventory entries W1
            // and W2, retired). pf_Conductor_Supervisor spawns and OWNS processes
            // per pf_Conductor_DeployPlan, and an auto binding's arms are tried in
            // the document's own order with every skipped arm's reason recorded.
            // The lanes: wb-spawn (a whole constellation started from a document,
            // reaching run_generalized.sh's own pf002g oracle), wb-discover (the
            // same document shape attaching to a constellation it did not start,
            // and spawning nothing) and wb-auto (an empty registry, so the query
            // arm fails and the spawn arm fires);
            // tests/unit/pf_RefusalInventory_Workbench_Tests.cpp W1 and W2 assert
            // ACCEPTANCE plus the round trip. The two SEMANTIC rules beside these
            // -- placement.auto_empty and placement.auto_nested -- are document
            // errors rather than withheld capabilities and are refused.

            //--------------------------------------------------------------
            // THE GUARANTEE EXECUTES. It is ACCEPTED here and EXECUTED at run time
            // -- pf_SubprobService_Solver_Manager runs a certification solve on an
            // uncertified round that would close the pricing loop, and refers a
            // ray-incapable recourse infeasibility to the fallback engine. Proven
            // by tests/e2e/run_engines.sh --lane pfe-certify and --lane
            // pfe-fallback.
            //
            // THE THREE SEMANTIC RULES are document errors rather than withheld
            // capabilities (docs/design/workbench_contract.md s3.3). Each is
            // enforced, and each is asserted on the ACCEPT side by
            // pf_RefusalInventory_Engines_Tests:
            //
            //   requirement vocabulary        parseSolver(), above -- a
            //                                 requirement that is neither
            //                                 exact_required nor best_effort
            //                                 is refused.
            //   onUncertified action          parseSolver(), above -- an action
            //                                 that is neither fallback nor
            //                                 refuse is refused, and
            //                                 fallback with no engine is
            //                                 solver.guarantee_fallback_engine_
            //                                 required.
            //   fallback engine role legality the block ABOVE this one, through
            //                                 solverEngineAllowedForRole() --
            //                                 the SAME table
            //                                 solver.engine_role_incompatible
            //                                 uses, reused and not restated.
            //
            // AND THE RAY-CAPABILITY RULE, in the block above, which is askable
            // because the guarantee executes -- a fallback that could never be
            // taken would need no capability check.
            //--------------------------------------------------------------

            // A GPU selection is an assertion about the machine a placement
            // resolves to, and nothing in this document can settle it: a query
            // that does not require the capability may resolve anywhere, and an
            // explicit service ID is the operator asserting it directly. Both
            // are warnings, so the definition still validates.
            if (service.solver.kind == pf_SolverKind::Gpu)
            {
                const bool queryRequiresGpu =
                    service.placement.mode == pf_PlacementSpec::Mode::Query &&
                    std::find(
                        service.placement.query.requireCapabilities.begin(),
                        service.placement.query.requireCapabilities.end(),
                        std::string("gpu")) !=
                        service.placement.query.requireCapabilities.end();
                if (!queryRequiresGpu)
                {
                    report.warning(
                        servicePointer + "/solver/kind",
                        "solver.gpu_capability_unverified",
                        "A GPU solver is selected but the placement does not require the 'gpu' "
                        "capability, so nothing here verifies that the chosen service can host it.");
                }
            }
        }
    }

    // D4: every non-"overall" results scope must name a node that can report --
    // that is, one carrying a master-side service role. A mid node qualifies:
    // its master half is a real RMP module and reports for its own subtree.
    for (std::size_t index = 0U; index < problem.execution.results.returnScopes.size(); ++index)
    {
        const std::string& scope = problem.execution.results.returnScopes[index];
        const std::string scopePointer =
            "/execution/results/returnScopes/" + std::to_string(index);
        if (scope == "overall") continue;

        const auto scopeNode = problem.nodes.find(scope);
        if (scopeNode == problem.nodes.end())
        {
            report.error(
                scopePointer,
                "results.scope_node_ref",
                "A results scope must be \"overall\" or the ID of a declared node.");
            continue;
        }
        bool hasMasterSide = false;
        for (const auto& serviceItem : scopeNode->second.services)
        {
            if (pf_ProblemInput::serviceRoleIsMasterSide(serviceItem.first)) hasMasterSide = true;
        }
        if (!hasMasterSide)
        {
            report.error(
                scopePointer,
                "results.scope_not_master",
                "A results scope must name a node that carries a master-side service role; "
                "a leaf subproblem has nothing to report on its own.");
        }
    }
    //----------------------------------------------------------------------
    // RUN MODES EXECUTE. pf_Conductor_RunScheduler executes once, counted,
    // continuous and interval, with overlap skip|queue and the stop
    // conditions, and pf_Conductor drives it per campaign. The lanes:
    //
    //   wb-repeat      counted count=3 with warm start carried, then interval
    //                  intervalSeconds=2 with stop.maxRuns=3
    //   wb-continuous  continuous bounded by stop.maxRuns, with an injected
    //                  failing tick proving the consecutiveFailures accounting
    //
    // TWO RULES are about the DOCUMENT and not about the runtime's reach:
    //
    //   * 'cron' and 'event_triggered' are UNSPELLABLE.  parseRunSpec's
    //     mode enum refuses them with schema.enum: a mode
    //     the schema cannot express cannot be authored and then silently
    //     ignored.  They are roadmap items, not withheld capabilities.
    //   * count and intervalSeconds are required IF AND ONLY IF their mode
    //     names them (run_spec.count_required, run_spec.count_not_applicable,
    //     run_spec.interval_required, run_spec.interval_not_applicable).  A
    //     cadence stated beside a count is a number nothing would read.
    //----------------------------------------------------------------------

    //----------------------------------------------------------------------
    // OBSERVABILITY EXECUTES. pf_Conductor_LogRouter fans in over the streams
    // the supervisor captured, labels each line [service|pid|utc], filters
    // structured PF_LOG records by severity while passing everything else
    // through, and presents in tmux panes that TAIL the files. display
    // 'none' is the default and is genuinely silent, and logs.persist=false
    // is honoured with one explicit warning line (lane wb-logs, over a
    // SPAWNED deployment -- the only place captured per-service streams
    // exist at all).
    //
    // The enum checks in parseObservability stay: logs.display is one of
    // none|fanin|per_service|tmux and results.include is one of
    // overall|masters|subproblems, because a value outside those is a
    // document error rather than a capability this runtime withholds.
    //
    // results.stream=false and results.include beyond ["overall"] are
    // ACCEPTED by the codec, and the conductor's results plane persists and
    // serves every scope the run's documents carry -- but the SUBMITTING
    // application's streaming behaviour is pf_Submit_Flow's. See
    // docs/design/run_policies_results_plane.md.
    //----------------------------------------------------------------------

    for (const auto& model : problem.models)
    {
        if (usedModels.find(model.first) == usedModels.end())
        {
            report.warning(
                "/resources/models/" + pf_Json::escapePointerToken(model.first),
                "resource.model_unused",
                "The model is declared but not referenced by any service role.");
        }
    }
    for (const auto& data : problem.data)
    {
        if (usedData.find(data.first) == usedData.end())
        {
            report.warning(
                "/resources/data/" + pf_Json::escapePointerToken(data.first),
                "resource.data_unused",
                "The data resource is declared but not referenced by any service role.");
        }
    }

    struct PromotionUse
    {
        const pf_ProblemBoundarySpec* boundary = nullptr;
        const pf_CouplingDeclaration* declaration = nullptr;
        std::size_t declarationIndex = 0U;
    };
    std::map<std::string, std::vector<PromotionUse>> promotions;
    for (const auto& boundaryItem : problem.boundaries)
    {
        const pf_ProblemBoundarySpec& boundary = boundaryItem.second;
        for (std::size_t index = 0U; index < boundary.couplingDeclarations.size(); ++index)
        {
            const auto& declaration = boundary.couplingDeclarations[index];
            if (declaration.promotion)
            {
                promotions[declaration.promotion->id].push_back({&boundary, &declaration, index});
            }
        }
    }
    for (auto& promotionItem : promotions)
    {
        auto& uses = promotionItem.second;
        std::sort(uses.begin(), uses.end(), [&](const PromotionUse& lhs, const PromotionUse& rhs) {
            const auto leftNode = problem.nodes.find(lhs.boundary->childNodeId);
            const auto rightNode = problem.nodes.find(rhs.boundary->childNodeId);
            const std::uint32_t leftLevel = leftNode == problem.nodes.end() ? 0U : leftNode->second.level;
            const std::uint32_t rightLevel = rightNode == problem.nodes.end() ? 0U : rightNode->second.level;
            if (leftLevel != rightLevel) return leftLevel < rightLevel;
            return lhs.boundary->id < rhs.boundary->id;
        });
        const std::string promotionPointer = "/topology";
        if (uses.size() < 2U)
        {
            report.error(
                promotionPointer,
                "promotion.orphan",
                "Promotion '" + promotionItem.first + "' appears on fewer than two boundaries.");
            continue;
        }
        const pf_CouplingKind expectedKind = uses.front().declaration->kind;
        const std::string expectedValueType = uses.front().declaration->valueType;
        for (std::size_t index = 0U; index < uses.size(); ++index)
        {
            const PromotionUse& use = uses[index];
            const std::string pointer = "/topology/boundaries/" +
                pf_Json::escapePointerToken(use.boundary->id) +
                "/coupling/declarations/" + std::to_string(use.declarationIndex) + "/promotion/role";
            const pf_PromotionRole expectedRole = index == 0U
                ? pf_PromotionRole::Origin
                : (index + 1U == uses.size() ? pf_PromotionRole::Terminus : pf_PromotionRole::PassThrough);
            if (!use.declaration->promotion || use.declaration->promotion->role != expectedRole)
            {
                report.error(
                    pointer,
                    "promotion.role_sequence",
                    "Promotion roles must be origin, zero or more pass_through entries, then terminus from rootward to deepest boundary.");
            }
            if (use.declaration->kind != expectedKind || use.declaration->valueType != expectedValueType)
            {
                report.error(
                    pointer,
                    "promotion.semantic_mismatch",
                    "All entries in a promotion chain must use the same coupling kind and value type.");
            }
            if (index > 0U && uses[index - 1U].boundary->childNodeId != use.boundary->parentNodeId)
            {
                report.error(
                    pointer,
                    "promotion.not_contiguous",
                    "A promotion chain must cross contiguous parent-child boundaries without skipping a level or branching.");
            }
        }
    }

    //-----------------------------------------------------------------------
    //  THE DOCUMENT-DECIDABLE CONFORMANCE ROWS (G10, G11).
    //
    //  A document-decidable rule sits in the CODEC only when every fixture and
    //  every golden satisfies it. Each of these holds over all 59
    //  fixture and golden documents (73 master model bindings, resolved the
    //  way a lane resolves them) with ZERO violations. G9
    //  (zimpl.include_unresolved, Z12) is not here, by the same measurement:
    //  tests/fixtures/deep_adversarial/include_unresolved_master violates it
    //  BY CONSTRUCTION and pins zimpl.compile_failed at --deep, as does the
    //  prompt pack's a09. In the codec G9 would refuse both documents ABOVE
    //  the deep stage, so it is deep-only.
    //-----------------------------------------------------------------------
    for (const auto& boundaryItem : problem.boundaries)
    {
        const pf_ProblemBoundarySpec& boundary = boundaryItem.second;
        const std::string boundaryPointer = "/topology/boundaries/" +
            pf_Json::escapePointerToken(boundary.id);

        // G10/Z39 -- an unserializable coupling symbol.
        //
        // pf_GraphMap serializes the distributed graph as a CSV whose entries
        // split on ',' and whose two tokens split on whitespace, and the
        // builder joins the symbols with '|' (pf_ProblemGraph_Builder::build()).
        // A symbol carrying any of the three terminates the entry and the
        // loader fails MID-MODULE, which is not a diagnostic about the
        // document at all: the first pf004b run aborted the OverallProblem
        // service with "The state is st_MOD_SUB, but firstToken = y2". The
        // schema constrains these strings only to minLength 1.
        for (std::size_t index = 0U; index < boundary.couplingDeclarations.size(); ++index)
        {
            const pf_CouplingDeclaration& declaration = boundary.couplingDeclarations[index];
            const std::string declarationPointer =
                boundaryPointer + "/coupling/declarations/" + std::to_string(index);
            const std::pair<const char*, const std::string*> sides[] = {
                {"parentSymbol", &declaration.parentSymbol},
                {"childSymbol", &declaration.childSymbol}};
            for (const auto& side : sides)
            {
                const std::string& symbol = *side.second;
                std::string offending;
                for (const char character : symbol)
                {
                    if (character == '|' || character == ',' ||
                        character == ' ' || character == '\t' ||
                        character == '\r' || character == '\n' ||
                        character == '\f' || character == '\v')
                    {
                        offending = (character == '|') ? "a pipe"
                            : (character == ',') ? "a comma"
                            : "whitespace";
                        break;
                    }
                }
                if (!offending.empty())
                {
                    report.error(
                        declarationPointer + "/" + side.first,
                        "coupling.symbol_unserializable",
                        std::string("Coupling symbol '") + symbol + "' contains " + offending +
                            ". The distributed graph is serialized as a CSV whose entries "
                            "split on ',' and whose tokens split on whitespace, and coupling "
                            "symbols are joined with '|', so a symbol containing any of the "
                            "three terminates the entry and the graph loader fails mid-module "
                            "rather than reporting anything about this document.");
                }
            }
        }

        // G11 -- an EPIGRAPH-ONLY resource boundary (the Z35/Z41 asymmetry).
        //
        // Z35 is a schema rule: side_declaration requires at least one
        // declaration. Z41 is a RUNTIME rule at the child: a resource
        // subproblem with no coupling variables produces cuts that are
        // constants and bound nothing. The epigraph is not part of the
        // coupling proper -- it is the master's own variable and no child
        // pins it -- so a boundary whose ONLY declaration is the epigraph
        // satisfies the schema and fails at the child's setup. The codec can
        // see the whole of that, and this is where it says so.
        if (boundary.paradigm == pf_DecompositionParadigm::ResourceDirected &&
            boundary.couplingMode == pf_CouplingDiscoveryMode::SideDeclaration &&
            !boundary.couplingDeclarations.empty())
        {
            bool pf_HasCouplingVariable = false;
            for (const pf_CouplingDeclaration& declaration : boundary.couplingDeclarations)
            {
                if (declaration.kind == pf_CouplingKind::Variable &&
                    declaration.couplingKey != "epigraph")
                {
                    pf_HasCouplingVariable = true;
                }
            }
            if (!pf_HasCouplingVariable)
            {
                report.error(
                    boundaryPointer + "/coupling/declarations",
                    "coupling.epigraph_only_boundary",
                    "This resource boundary declares no non-epigraph variable. A coupling "
                    "column requires a declaration of kind 'variable' whose couplingKey is "
                    "not 'epigraph'; constraint and resource declarations do not name "
                    "columns for the child to hold at the master's allocation. Declare at "
                    "least one such coupling variable.");
            }
        }
    }

    //-----------------------------------------------------------------------
    //  G5/Z34 AND G6/Z18 ARE NOT HERE, AND THAT IS A MEASUREMENT RATHER THAN AN
    //  OMISSION.  Both are DOCUMENT-DECIDABLE, but here each would turn
    //  something already in the tree red, and a rule that cannot sit in the
    //  codec goes BEHIND --deep.
    //
    //    G5  zimpl.mid_missing_inner_subprob_ids.  All 11 price-master mids
    //        across the 59 fixture and golden documents satisfy it -- but
    //        pf_ProblemInput_Tests and pf_ProblemInput_Adversarial_Tests BUILD
    //        nested documents IN C++ to exercise topology rules and declare no
    //        data at all, so both targets would go red.
    //
    //    G6  zimpl.data_unreachable.  All 133 documents in this tree satisfy it
    //        except ONE: the prompt pack's a08_data_unresolved, which exists to
    //        be an unresolved data reference and which tests/promptpack/
    //        EXPECTED.tsv pins as a DEEP refusal (zimpl.compile_failed,
    //        cause=data_unresolved).  Here G6 would refuse that document ABOVE
    //        the deep stage and turn its pin -- and the conformance suite's
    //        order-of-authority check -- red.
    //
    //  Both live in pf_DeepCheck::run, over the same document, at the same
    //  pointer, under the same code.  G9 (zimpl.include_unresolved) is
    //  deep-only for a third variant of the same reason.  The measurements are
    //  in reviewer_conformance.md s8.1.
    //-----------------------------------------------------------------------
}

pf_JsonValue makeSourceObject(const pf_JsonValue& sourcePath)
{
    Object source;
    source.emplace("file", sourcePath);
    return pf_JsonValue(std::move(source));
}

pf_JsonValue makeServiceObject(
    const std::string& modelRef,
    const pf_JsonValue& placement,
    const Array& dataRefs)
{
    Object service;
    service.emplace("modelRef", modelRef);
    service.emplace("placement", placement);
    service.emplace("dataRefs", pf_JsonValue(dataRefs));
    return pf_JsonValue(std::move(service));
}

pf_JsonValue convertLegacyProblemPackage(
    const pf_JsonValue& document,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options)
{
    if (!options.allowLegacyProblemPackage)
    {
        report.error("/schemaVersion", "schema.legacy_disabled", "Legacy problem packages are disabled by the input options.");
        return pf_JsonValue::object();
    }
    const Object* root = expectObject(&document, "", report);
    if (!root) return pf_JsonValue::object();
    checkAllowedProperties(
        *root,
        {"schemaVersion", "package", "rmp", "subproblems", "results"},
        "",
        report,
        options.rejectUnknownProperties);

    const Object* package = expectObject(requiredMember(*root, "package", "", report), "/package", report);
    const Object* rmp = expectObject(requiredMember(*root, "rmp", "", report), "/rmp", report);
    const Array* subproblems = expectArray(requiredMember(*root, "subproblems", "", report), "/subproblems", report);
    if (!package || !rmp || !subproblems) return pf_JsonValue::object();

    checkAllowedProperties(*package, {"id", "version", "description"}, "/package", report, options.rejectUnknownProperties);
    checkAllowedProperties(*rmp, {"source", "placement", "data"}, "/rmp", report, options.rejectUnknownProperties);

    std::string packageId;
    readStableId(requiredMember(*package, "id", "/package", report), "/package/id", packageId, report);
    std::string version = "0";
    if (const pf_JsonValue* value = optionalMember(*package, "version"))
    {
        readString(value, "/package/version", version, report, true, true);
    }
    std::string description;
    if (const pf_JsonValue* value = optionalMember(*package, "description"))
    {
        readString(value, "/package/description", description, report, true, true);
    }

    const pf_JsonValue* rmpSource = requiredMember(*rmp, "source", "/rmp", report);
    const pf_JsonValue* rmpPlacement = requiredMember(*rmp, "placement", "/rmp", report);
    if (rmpSource && !rmpSource->isString()) report.error("/rmp/source", "schema.type", "Legacy source must be a string path.");

    Object models;
    if (rmpSource)
    {
        Object model;
        model.emplace("language", "zimpl");
        model.emplace("source", makeSourceObject(*rmpSource));
        models.emplace("legacy.rmp", pf_JsonValue(std::move(model)));
    }
    Object dataResources;
    Array rmpDataRefs;
    const Array* rmpData = nullptr;
    if (const pf_JsonValue* data = optionalMember(*rmp, "data"))
    {
        rmpData = expectArray(data, "/rmp/data", report);
    }
    if (rmpData)
    {
        for (std::size_t index = 0U; index < rmpData->size(); ++index)
        {
            const std::string pointer = "/rmp/data/" + std::to_string(index);
            const Object* dataObject = expectObject(&(*rmpData)[index], pointer, report);
            if (!dataObject) continue;
            checkAllowedProperties(*dataObject, {"file", "distribute"}, pointer, report, options.rejectUnknownProperties);
            const pf_JsonValue* file = requiredMember(*dataObject, "file", pointer, report);
            if (!file) continue;
            const std::string dataId = "legacy.rmp.data." + std::to_string(index);
            Object dataSpec;
            dataSpec.emplace("format", "zimpl_data");
            dataSpec.emplace("distribution", optionalMember(*dataObject, "distribute")
                ? *optionalMember(*dataObject, "distribute")
                : pf_JsonValue("all_nodes"));
            dataSpec.emplace("source", makeSourceObject(*file));
            dataResources.emplace(dataId, pf_JsonValue(std::move(dataSpec)));
            rmpDataRefs.emplace_back(dataId);
        }
    }

    Object nodes;
    Object rootServices;
    if (rmpPlacement)
    {
        rootServices.emplace("priceMaster", makeServiceObject("legacy.rmp", *rmpPlacement, rmpDataRefs));
    }
    Object rootNode;
    rootNode.emplace("role", "master");
    rootNode.emplace("level", static_cast<std::uint64_t>(0U));
    rootNode.emplace("services", pf_JsonValue(std::move(rootServices)));
    nodes.emplace("root", pf_JsonValue(std::move(rootNode)));

    Object boundaries;
    std::set<std::string> seenSubproblemIds;
    for (std::size_t index = 0U; index < subproblems->size(); ++index)
    {
        const std::string pointer = "/subproblems/" + std::to_string(index);
        const Object* subproblem = expectObject(&(*subproblems)[index], pointer, report);
        if (!subproblem) continue;
        checkAllowedProperties(*subproblem, {"id", "source", "placement", "data"}, pointer, report, options.rejectUnknownProperties);
        std::string subproblemId;
        readStableId(requiredMember(*subproblem, "id", pointer, report), pointer + "/id", subproblemId, report);
        if (subproblemId.empty()) continue;
        if (!seenSubproblemIds.insert(subproblemId).second)
        {
            report.error(pointer + "/id", "schema.unique_items", "Legacy subproblem IDs must be unique.");
            continue;
        }
        const pf_JsonValue* source = requiredMember(*subproblem, "source", pointer, report);
        const pf_JsonValue* placement = requiredMember(*subproblem, "placement", pointer, report);
        const std::string modelId = "legacy.subproblem." + subproblemId;
        if (source)
        {
            Object model;
            model.emplace("language", "zimpl");
            model.emplace("source", makeSourceObject(*source));
            models.emplace(modelId, pf_JsonValue(std::move(model)));
        }

        Array dataRefs;
        if (const pf_JsonValue* dataValue = optionalMember(*subproblem, "data"))
        {
            const Array* data = expectArray(dataValue, pointer + "/data", report);
            if (data)
            {
                for (std::size_t dataIndex = 0U; dataIndex < data->size(); ++dataIndex)
                {
                    const std::string dataPointer = pointer + "/data/" + std::to_string(dataIndex);
                    const Object* dataObject = expectObject(&(*data)[dataIndex], dataPointer, report);
                    if (!dataObject) continue;
                    checkAllowedProperties(*dataObject, {"file", "distribute"}, dataPointer, report, options.rejectUnknownProperties);
                    const pf_JsonValue* file = requiredMember(*dataObject, "file", dataPointer, report);
                    if (!file) continue;
                    const std::string dataId = "legacy.subproblem." + subproblemId + ".data." + std::to_string(dataIndex);
                    Object dataSpec;
                    dataSpec.emplace("format", "zimpl_data");
                    dataSpec.emplace("distribution", optionalMember(*dataObject, "distribute")
                        ? *optionalMember(*dataObject, "distribute")
                        : pf_JsonValue("all_nodes"));
                    dataSpec.emplace("source", makeSourceObject(*file));
                    dataResources.emplace(dataId, pf_JsonValue(std::move(dataSpec)));
                    dataRefs.emplace_back(dataId);
                }
            }
        }

        Object services;
        if (placement)
        {
            services.emplace("priceSubproblem", makeServiceObject(modelId, *placement, dataRefs));
        }
        Object node;
        node.emplace("role", "subproblem");
        node.emplace("level", static_cast<std::uint64_t>(1U));
        node.emplace("services", pf_JsonValue(std::move(services)));
        nodes.emplace(subproblemId, pf_JsonValue(std::move(node)));

        Object coupling;
        coupling.emplace("mode", "authoring_convention");
        coupling.emplace("declarations", pf_JsonValue::array());
        Object boundary;
        boundary.emplace("parentNodeId", "root");
        boundary.emplace("childNodeId", subproblemId);
        boundary.emplace("paradigm", "price_directed");
        boundary.emplace("binding", "dantzig_wolfe");
        boundary.emplace("coupling", pf_JsonValue(std::move(coupling)));
        boundaries.emplace("root_to_" + subproblemId, pf_JsonValue(std::move(boundary)));
    }

    Object problemObject;
    problemObject.emplace("id", packageId);
    problemObject.emplace("version", version);
    problemObject.emplace("revision", static_cast<std::uint64_t>(0U));
    problemObject.emplace("description", description);

    Object resources;
    resources.emplace("models", pf_JsonValue(std::move(models)));
    resources.emplace("data", pf_JsonValue(std::move(dataResources)));

    Object topology;
    topology.emplace("rootNodeId", "root");
    topology.emplace("nodes", pf_JsonValue(std::move(nodes)));
    topology.emplace("boundaries", pf_JsonValue(std::move(boundaries)));

    Object execution;
    if (const pf_JsonValue* results = optionalMember(*root, "results"))
    {
        execution.emplace("results", *results);
    }

    Object converted;
    converted.emplace("schemaVersion", PF_PROBLEM_DEFINITION_SCHEMA_VERSION);
    converted.emplace("problem", pf_JsonValue(std::move(problemObject)));
    converted.emplace("resources", pf_JsonValue(std::move(resources)));
    converted.emplace("topology", pf_JsonValue(std::move(topology)));
    converted.emplace("execution", pf_JsonValue(std::move(execution)));

    report.warning(
        "/schemaVersion",
        "schema.legacy_import",
        "The flat legacy Problem Package was imported as a one-level price-directed topology.");
    return pf_JsonValue(std::move(converted));
}

pf_JsonValue sourceToJson(const pf_ProblemTextSource& source)
{
    Object object;
    if (source.kind == pf_SourceKind::Inline) object.emplace("inline", source.inlineText);
    else object.emplace("file", source.file);
    if (!source.sha256.empty()) object.emplace("sha256", source.sha256);
    return pf_JsonValue(std::move(object));
}

/**
 * Serialize one placement.
 *
 * Each branch emits only its own mode's fields, so the Explicit and Query
 * forms canonicalize to the same bytes whatever the Spawn and Auto branches
 * emit.
 */
pf_JsonValue placementToJson(const pf_PlacementSpec& placement)
{
    Object root;
    if (placement.mode == pf_PlacementSpec::Mode::Explicit)
    {
        Array ids;
        for (const std::uint64_t id : placement.explicitServiceIds) ids.emplace_back(id);
        Object explicitObject;
        explicitObject.emplace("serviceIds", pf_JsonValue(std::move(ids)));
        root.emplace("explicit", pf_JsonValue(std::move(explicitObject)));
    }
    else if (placement.mode == pf_PlacementSpec::Mode::Spawn)
    {
        Object spawn;
        spawn.emplace("count", static_cast<std::uint64_t>(placement.spawn.count));
        spawn.emplace("options", placement.spawn.options);
        root.emplace("spawn", pf_JsonValue(std::move(spawn)));
    }
    else if (placement.mode == pf_PlacementSpec::Mode::Auto)
    {
        Array alternatives;
        alternatives.reserve(placement.alternatives.size());
        for (const pf_PlacementSpec& alternative : placement.alternatives)
        {
            alternatives.emplace_back(placementToJson(alternative));
        }
        root.emplace("auto", pf_JsonValue(std::move(alternatives)));
    }
    else if (placement.mode == pf_PlacementSpec::Mode::Local)
    {
        // One branch, reached only by a document that says 'local', so a
        // document without it canonicalizes to bytes without it and its
        // contentHash is unaffected by this mode.
        Object local;
        local.emplace("blockId", placement.localBlockId);
        root.emplace("local", pf_JsonValue(std::move(local)));
    }
    else
    {
        Object query;
        query.emplace("type", placement.query.type);
        query.emplace("count", static_cast<std::uint64_t>(placement.query.count));
        Array capabilities;
        for (const auto& capability : placement.query.requireCapabilities) capabilities.emplace_back(capability);
        query.emplace("requireCapabilities", pf_JsonValue(std::move(capabilities)));
        query.emplace("availableOnly", placement.query.availableOnly);
        query.emplace("selection", placement.query.selection);
        root.emplace("query", pf_JsonValue(std::move(query)));
    }
    return pf_JsonValue(std::move(root));
}

/**
 * One limits object, its declared keys only: an undeclared key
 * resolves through the next level, so materializing a default here would turn
 * "inherit" into "override".
 */
pf_JsonValue limitValuesToJson(const pf_LimitValues& values)
{
    Object object;
    if (values.hasReplyTimeoutSeconds)
    {
        object.emplace("replyTimeoutSeconds", static_cast<std::uint64_t>(values.replyTimeoutSeconds));
    }
    if (values.hasReadinessSeconds)
    {
        object.emplace("readinessSeconds", static_cast<std::uint64_t>(values.readinessSeconds));
    }
    if (values.hasInnerIterationBound)
    {
        object.emplace("innerIterationBound", values.innerIterationBound);
    }
    if (values.hasEngineTimeLimitSeconds)
    {
        object.emplace("engineTimeLimitSeconds", static_cast<std::uint64_t>(values.engineTimeLimitSeconds));
    }
    if (values.hasInnerTimeLimitSeconds)
    {
        object.emplace("innerTimeLimitSeconds", static_cast<std::uint64_t>(values.innerTimeLimitSeconds));
    }
    if (values.hasPricingCallCeiling)
    {
        object.emplace("pricingCallCeiling", values.pricingCallCeiling);
    }
    return pf_JsonValue(std::move(object));
}

pf_JsonValue solverToJson(const pf_SolverSpec& solver)
{
    Object object;
    object.emplace("kind", pf_ProblemInput::toString(solver.kind));
    object.emplace("engine", pf_ProblemInput::toString(solver.engine));
    object.emplace("options", solver.options);
    // Emitted ONLY when the document carried one. A solver that never named a
    // guarantee canonicalizes to exactly the three keys it always did, so no
    // existing definition's contentHash moves.
    if (solver.guarantee.present)
    {
        Object guarantee;
        guarantee.emplace("requirement", solver.guarantee.requirement);
        Object onUncertified;
        onUncertified.emplace("action", solver.guarantee.onUncertifiedAction);
        if (solver.guarantee.hasFallbackEngine)
        {
            onUncertified.emplace("engine", pf_ProblemInput::toString(solver.guarantee.fallbackEngine));
        }
        guarantee.emplace("onUncertified", pf_JsonValue(std::move(onUncertified)));
        // THE CERTIFICATION POLICY'S CARRIAGE, and the ONE
        // way it is narrower than the guarantee's own emitted-only-when-carried
        // rule. It is emitted when the document carried one AND the mode is not
        // 'always'.
        //
        // WHY 'always' IS NOT EMITTED. Mode 'always' is SEMANTICALLY IDENTICAL
        // to the block being absent -- it describes the inline referral, which
        // is what this runtime does with no policy at all -- and that identity is
        // pinned in BYTES: pf_RefusalInventory_Engines_Tests'
        // certificationAlwaysIsAccepted() asserts that a document carrying mode
        // 'always' canonicalizes to the identical bytes and the identical
        // contentHash as the same document without the block. Emitting 'always'
        // here would move the contentHash of every document that carries it,
        // which is the one thing the no-carriage rule exists to prevent.
        //
        // The two modes that DO execute are emitted in full, defaults
        // materialized, for the reason every present block materializes its
        // defaults: two spellings of one policy must hash alike.
        if (solver.guarantee.certification.present &&
            solver.guarantee.certification.mode != "always")
        {
            Object policy;
            policy.emplace("mode", solver.guarantee.certification.mode);
            if (solver.guarantee.certification.hasSampleRate)
            {
                policy.emplace("sampleRate", solver.guarantee.certification.sampleRate);
            }
            policy.emplace("seed", solver.guarantee.certification.seed);
            Object certification;
            certification.emplace("policy", pf_JsonValue(std::move(policy)));
            // THE RIDER TIMEOUT'S CARRIAGE, under exactly
            // the rule the policy above is emitted by: emitted ONLY when the
            // document carried one.
            //
            // All three fields are emitted unconditionally inside a PRESENT
            // block, and here that is not the defaults-materialization rule the
            // policy's 'seed' obeys but something stronger: all three are
            // REQUIRED when the block is present (docs/design/rider_timeouts.md
            // s2), so there is no second spelling of one contract for two
            // documents to hash apart on.
            if (solver.guarantee.certification.hasRiderTimeout)
            {
                Object riderTimeout;
                riderTimeout.emplace(
                    "deadlineSeconds", solver.guarantee.certification.riderDeadlineSeconds);
                riderTimeout.emplace("retries", solver.guarantee.certification.riderRetries);
                riderTimeout.emplace(
                    "onExhaustion", solver.guarantee.certification.riderOnExhaustion);
                certification.emplace("riderTimeout", pf_JsonValue(std::move(riderTimeout)));
            }
            guarantee.emplace("certification", pf_JsonValue(std::move(certification)));
        }
        object.emplace("guarantee", pf_JsonValue(std::move(guarantee)));
    }
    // THE FARM'S CARRIAGE, under exactly the guarantee's
    // rule above: emitted ONLY when the document carried one. A solver that
    // never names a speculation block canonicalizes to keys without it, so its
    // contentHash is unaffected by the farm -- the property
    // sf_campaign_schema.md s2.2 calls the no-carriage rule, intact for
    // every document that is not farming.
    //
    // 'seed' is emitted unconditionally inside a PRESENT block even though the
    // schema defaults it to 0, for the reason every other present block
    // materializes its defaults: two spellings of one farm must hash alike, and
    // a seed the author omitted is a seed the runtime will use.
    if (solver.speculation.present)
    {
        Object speculation;
        speculation.emplace("columns",
                            static_cast<std::uint64_t>(solver.speculation.columns));
        Object perturbation;
        perturbation.emplace("epsilon", solver.speculation.epsilon);
        perturbation.emplace("seed", solver.speculation.seed);
        speculation.emplace("perturbation", pf_JsonValue(std::move(perturbation)));
        object.emplace("speculation", pf_JsonValue(std::move(speculation)));
    }
    // Emitted ONLY when the document carried the block, under the
    // guarantee's rule above, so a document without it hashes as if the key
    // did not exist.
    if (solver.limits.present)
    {
        pf_JsonValue limits = limitValuesToJson(solver.limits.values);
        if (!solver.limits.perServiceId.empty())
        {
            Object instances;
            for (const auto& instance : solver.limits.perServiceId)
            {
                instances.emplace(std::to_string(instance.first), limitValuesToJson(instance.second));
            }
            limits.asObject().emplace("perServiceId", pf_JsonValue(std::move(instances)));
        }
        object.emplace("limits", std::move(limits));
    }
    return pf_JsonValue(std::move(object));
}

/** The canonical form of a present runSpec: every default materialized. */
pf_JsonValue runSpecToJson(const pf_RunSpec& runSpec)
{
    Object object;
    object.emplace("mode", runSpec.mode);
    if (runSpec.hasCount) object.emplace("count", static_cast<std::uint64_t>(runSpec.count));
    if (runSpec.hasIntervalSeconds) object.emplace("intervalSeconds", runSpec.intervalSeconds);
    object.emplace("overlap", runSpec.overlap);
    Object warmStart;
    warmStart.emplace("policy", runSpec.warmStart.policy);
    warmStart.emplace("fallback", runSpec.warmStart.fallback);
    object.emplace("warmStart", pf_JsonValue(std::move(warmStart)));
    Object stop;
    stop.emplace("consecutiveFailures", static_cast<std::uint64_t>(runSpec.stop.consecutiveFailures));
    if (runSpec.stop.hasMaxRuns)
    {
        stop.emplace("maxRuns", static_cast<std::uint64_t>(runSpec.stop.maxRuns));
    }
    object.emplace("stop", pf_JsonValue(std::move(stop)));
    return pf_JsonValue(std::move(object));
}

/** The canonical form of a present observability block. */
pf_JsonValue observabilityToJson(const pf_ObservabilitySpec& observability)
{
    Object results;
    results.emplace("stream", observability.results.stream);
    Array include;
    for (const auto& scope : observability.results.include) include.emplace_back(scope);
    results.emplace("include", pf_JsonValue(std::move(include)));
    Object logs;
    logs.emplace("display", observability.logs.display);
    logs.emplace("persist", observability.logs.persist);
    Object object;
    object.emplace("results", pf_JsonValue(std::move(results)));
    object.emplace("logs", pf_JsonValue(std::move(logs)));
    return pf_JsonValue(std::move(object));
}

/**
 * The canonical form of a present catalog block.
 *
 * Preserved exactly, including an empty title: the block is identity metadata
 * and a reader comparing two catalogues is entitled to see what is written.
 * The applicationId is written where the document gives one: the codec's rule
 * refuses an empty id, so an omitted id stays omitted rather than becoming one
 * the canonical document would itself refuse.
 */
pf_JsonValue catalogToJson(const pf_CatalogSpec& catalog)
{
    Object object;
    if (!catalog.applicationId.empty()) object.emplace("applicationId", catalog.applicationId);
    object.emplace("title", catalog.title);
    Array tags;
    for (const auto& tag : catalog.tags) tags.emplace_back(tag);
    object.emplace("tags", pf_JsonValue(std::move(tags)));
    return pf_JsonValue(std::move(object));
}

Array stringArrayToJson(const std::vector<std::string>& values)
{
    Array array;
    array.reserve(values.size());
    for (const auto& value : values) array.emplace_back(value);
    return array;
}

} // namespace

void pf_ProblemInput_Report::warning(
    std::string pointer,
    std::string code,
    std::string message)
{
    m_Diagnostics.push_back({
        pf_ProblemInput_DiagnosticLevel::Warning,
        std::move(pointer),
        std::move(code),
        std::move(message)});
}

void pf_ProblemInput_Report::error(
    std::string pointer,
    std::string code,
    std::string message)
{
    m_Diagnostics.push_back({
        pf_ProblemInput_DiagnosticLevel::Error,
        std::move(pointer),
        std::move(code),
        std::move(message)});
}

void pf_ProblemInput_Report::advisory(
    std::string pointer,
    std::string code,
    std::string message)
{
    m_Diagnostics.push_back({
        pf_ProblemInput_DiagnosticLevel::Advisory,
        std::move(pointer),
        std::move(code),
        std::move(message)});
}

bool pf_ProblemInput_Report::ok() const noexcept
{
    return errorCount() == 0U;
}

bool pf_ProblemInput_Report::hasWarnings() const noexcept
{
    return warningCount() != 0U;
}

std::size_t pf_ProblemInput_Report::errorCount() const noexcept
{
    return static_cast<std::size_t>(std::count_if(
        m_Diagnostics.begin(),
        m_Diagnostics.end(),
        [](const pf_ProblemInput_Diagnostic& diagnostic) {
            return diagnostic.level == pf_ProblemInput_DiagnosticLevel::Error;
        }));
}

std::size_t pf_ProblemInput_Report::warningCount() const noexcept
{
    return static_cast<std::size_t>(std::count_if(
        m_Diagnostics.begin(),
        m_Diagnostics.end(),
        [](const pf_ProblemInput_Diagnostic& diagnostic) {
            return diagnostic.level == pf_ProblemInput_DiagnosticLevel::Warning;
        }));
}

const std::vector<pf_ProblemInput_Diagnostic>& pf_ProblemInput_Report::diagnostics() const noexcept
{
    return m_Diagnostics;
}

std::string pf_ProblemInput_Report::toText() const
{
    std::ostringstream output;
    for (const auto& diagnostic : m_Diagnostics)
    {
        output << (diagnostic.level == pf_ProblemInput_DiagnosticLevel::Error      ? "error"
                   : diagnostic.level == pf_ProblemInput_DiagnosticLevel::Advisory ? "advisory"
                                                                                   : "warning")
               << " [" << diagnostic.code << "] "
               << (diagnostic.pointer.empty() ? std::string("/") : diagnostic.pointer)
               << ": " << diagnostic.message << '\n';
    }
    return output.str();
}

void pf_ProblemInput_Report::clear() noexcept
{
    m_Diagnostics.clear();
}

const pf_ProblemNodeSpec* pf_ProblemDefinition::findNode(const std::string& nodeId) const noexcept
{
    const auto iterator = nodes.find(nodeId);
    return iterator == nodes.end() ? nullptr : &iterator->second;
}

const pf_ProblemBoundarySpec* pf_ProblemDefinition::findBoundary(const std::string& boundaryId) const noexcept
{
    const auto iterator = boundaries.find(boundaryId);
    return iterator == boundaries.end() ? nullptr : &iterator->second;
}

const pf_ProblemModelSpec* pf_ProblemDefinition::findModel(const std::string& modelId) const noexcept
{
    const auto iterator = models.find(modelId);
    return iterator == models.end() ? nullptr : &iterator->second;
}

const pf_ProblemDataSpec* pf_ProblemDefinition::findData(const std::string& dataId) const noexcept
{
    const auto iterator = data.find(dataId);
    return iterator == data.end() ? nullptr : &iterator->second;
}

std::vector<const pf_ProblemBoundarySpec*> pf_ProblemDefinition::childBoundaries(
    const std::string& nodeId) const
{
    std::vector<const pf_ProblemBoundarySpec*> result;
    for (const auto& item : boundaries)
    {
        if (item.second.parentNodeId == nodeId) result.push_back(&item.second);
    }
    std::sort(result.begin(), result.end(), [](const auto* lhs, const auto* rhs) {
        return lhs->id < rhs->id;
    });
    return result;
}

const pf_ProblemBoundarySpec* pf_ProblemDefinition::parentBoundary(
    const std::string& nodeId) const noexcept
{
    for (const auto& item : boundaries)
    {
        if (item.second.childNodeId == nodeId) return &item.second;
    }
    return nullptr;
}

pf_Status pf_ProblemInput::parseDocumentText(
    std::string_view jsonText,
    pf_ProblemInput_Document& output,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options)
{
    report.clear();
    pf_JsonValue value;
    const pf_Status status = pf_Json::parse(jsonText, value, options.json);
    if (!status)
    {
        const std::string message = status.error() ? status.error()->message : "The input is not valid JSON.";
        report.error("", "json.parse_failed", message);
        return status;
    }
    return parseDocumentValue(value, output, report, options);
}

pf_Status pf_ProblemInput::parseDocumentValue(
    const pf_JsonValue& document,
    pf_ProblemInput_Document& output,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options)
{
    report.clear();
    output = pf_ProblemInput_Document();
    if (!document.isObject())
    {
        report.error("", "schema.type", "The problem-input document must be an object.");
        return reportStatus(report);
    }
    const pf_JsonValue* schemaValue = document.find("schemaVersion");
    std::string schemaVersion;
    if (!readString(schemaValue, "/schemaVersion", schemaVersion, report))
    {
        return reportStatus(report);
    }

    if (schemaVersion == PF_PROBLEM_UPDATE_SCHEMA_VERSION)
    {
        output.kind = pf_ProblemInput_DocumentKind::ProblemUpdate;
        return parseUpdateValue(document, output.update, report, options);
    }
    if (schemaVersion == PF_PROBLEM_COMMAND_SCHEMA_VERSION)
    {
        // A command stands alone: it names its problem by ID and needs no
        // definition in the same document to parse.
        output.kind = pf_ProblemInput_DocumentKind::ProblemCommand;
        return parseCommandValue(document, output.command, report, options);
    }
    if (schemaVersion == PF_PROBLEM_DEFINITION_SCHEMA_VERSION ||
        schemaVersion == PF_LEGACY_RF_PROBLEM_PACKAGE_SCHEMA_VERSION ||
        schemaVersion == PF_LEGACY_PF_PROBLEM_PACKAGE_SCHEMA_VERSION)
    {
        output.kind = pf_ProblemInput_DocumentKind::ProblemDefinition;
        return parseProblemValue(document, output.problem, report, options);
    }
    report.error(
        "/schemaVersion",
        "schema.unsupported_version",
        "The schemaVersion is not supported by this implementation.");
    return reportStatus(report);
}

pf_Status pf_ProblemInput::parseProblemText(
    std::string_view jsonText,
    pf_ProblemDefinition& output,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options)
{
    report.clear();
    pf_JsonValue value;
    const pf_Status status = pf_Json::parse(jsonText, value, options.json);
    if (!status)
    {
        const std::string message = status.error() ? status.error()->message : "The input is not valid JSON.";
        report.error("", "json.parse_failed", message);
        return status;
    }
    return parseProblemValue(value, output, report, options);
}

pf_Status pf_ProblemInput::parseProblemValue(
    const pf_JsonValue& document,
    pf_ProblemDefinition& output,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options)
{
    report.clear();
    output = pf_ProblemDefinition();
    try
    {
        if (!document.isObject())
        {
            report.error("", "schema.type", "A problem definition must be an object.");
            return reportStatus(report);
        }
        std::string schemaVersion;
        readString(document.find("schemaVersion"), "/schemaVersion", schemaVersion, report);
        bool importedLegacy = false;
        pf_JsonValue normalized = document;
        if (schemaVersion == PF_LEGACY_RF_PROBLEM_PACKAGE_SCHEMA_VERSION ||
            schemaVersion == PF_LEGACY_PF_PROBLEM_PACKAGE_SCHEMA_VERSION)
        {
            normalized = convertLegacyProblemPackage(document, report, options);
            importedLegacy = true;
        }
        else if (schemaVersion != PF_PROBLEM_DEFINITION_SCHEMA_VERSION)
        {
            report.error(
                "/schemaVersion",
                "schema.unsupported_version",
                "A full problem definition requires schemaVersion pf.problem_definition.v1.");
            return reportStatus(report);
        }

        const Object* root = expectObject(&normalized, "", report);
        if (!root) return reportStatus(report);
        checkAllowedProperties(
            *root,
            {"schemaVersion", "problem", "resources", "topology", "execution",
             "runSpec", "observability", "catalog"},
            "",
            report,
            options.rejectUnknownProperties);

        const Object* problemObject = expectObject(
            requiredMember(*root, "problem", "", report),
            "/problem",
            report);
        if (problemObject)
        {
            checkAllowedProperties(
                *problemObject,
                {"id", "version", "revision", "description", "metadata"},
                "/problem",
                report,
                options.rejectUnknownProperties);
            readStableId(requiredMember(*problemObject, "id", "/problem", report),
                         "/problem/id", output.problemId, report);
            if (const pf_JsonValue* version = optionalMember(*problemObject, "version"))
            {
                readString(version, "/problem/version", output.version, report, true, true);
            }
            if (const pf_JsonValue* revision = optionalMember(*problemObject, "revision"))
            {
                readUInt64(revision, "/problem/revision", output.revision, report);
            }
            if (const pf_JsonValue* description = optionalMember(*problemObject, "description"))
            {
                readString(description, "/problem/description", output.description, report, true, true);
            }
            readMetadata(optionalMember(*problemObject, "metadata"),
                         "/problem/metadata", output.problemMetadata, report);
        }

        const Object* resources = expectObject(
            requiredMember(*root, "resources", "", report),
            "/resources",
            report);
        if (resources)
        {
            checkAllowedProperties(
                *resources,
                {"models", "data"},
                "/resources",
                report,
                options.rejectUnknownProperties);
            parseModels(requiredMember(*resources, "models", "/resources", report),
                        "/resources/models", output.models, report, options);
            parseData(optionalMember(*resources, "data"),
                      "/resources/data", output.data, report, options);
        }

        const Object* topology = expectObject(
            requiredMember(*root, "topology", "", report),
            "/topology",
            report);
        if (topology)
        {
            checkAllowedProperties(
                *topology,
                {"rootNodeId", "nodes", "boundaries"},
                "/topology",
                report,
                options.rejectUnknownProperties);
            readStableId(requiredMember(*topology, "rootNodeId", "/topology", report),
                         "/topology/rootNodeId", output.rootNodeId, report);
            parseNodes(requiredMember(*topology, "nodes", "/topology", report),
                       "/topology/nodes", output.nodes, report, options);
            parseBoundaries(requiredMember(*topology, "boundaries", "/topology", report),
                            "/topology/boundaries", output.boundaries, report, options);
        }
        parseExecution(optionalMember(*root, "execution"),
                       "/execution", output.execution, report, options);
        parseRunSpec(optionalMember(*root, "runSpec"),
                     "/runSpec", output.runSpec, report, options);
        parseObservability(optionalMember(*root, "observability"),
                           "/observability", output.observability, report, options);
        parseCatalog(optionalMember(*root, "catalog"),
                     "/catalog", output.catalog, report, options);

        output.schemaVersion = PF_PROBLEM_DEFINITION_SCHEMA_VERSION;
        output.sourceRoot = options.sourceRoot;
        output.importedFromLegacyPackage = importedLegacy;
        validateProblemSemantics(output, report, options);
        output.canonicalDocument = toJson(output);
        output.contentHash = pf_Json::contentHash(output.canonicalDocument);
        return reportStatus(report);
    }
    catch (const std::exception& exception)
    {
        report.error("", "input.exception", std::string("Problem-input processing failed: ") + exception.what());
        return reportStatus(report);
    }
}

pf_Status pf_ProblemInput::parseUpdateText(
    std::string_view jsonText,
    pf_ProblemUpdate& output,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options)
{
    report.clear();
    pf_JsonValue value;
    const pf_Status status = pf_Json::parse(jsonText, value, options.json);
    if (!status)
    {
        const std::string message = status.error() ? status.error()->message : "The input is not valid JSON.";
        report.error("", "json.parse_failed", message);
        return status;
    }
    return parseUpdateValue(value, output, report, options);
}

pf_Status pf_ProblemInput::parseUpdateValue(
    const pf_JsonValue& document,
    pf_ProblemUpdate& output,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options)
{
    report.clear();
    output = pf_ProblemUpdate();
    try
    {
        const Object* root = expectObject(&document, "", report);
        if (!root) return reportStatus(report);
        checkAllowedProperties(*root, {"schemaVersion", "update", "payload"}, "", report, options.rejectUnknownProperties);
        std::string schemaVersion;
        readString(requiredMember(*root, "schemaVersion", "", report),
                   "/schemaVersion", schemaVersion, report);
        if (schemaVersion != PF_PROBLEM_UPDATE_SCHEMA_VERSION)
        {
            report.error(
                "/schemaVersion",
                "schema.unsupported_version",
                "A problem update requires schemaVersion pf.problem_update.v1.");
        }

        const Object* updateObject = expectObject(
            requiredMember(*root, "update", "", report),
            "/update",
            report);
        if (updateObject)
        {
            checkAllowedProperties(
                *updateObject,
                {"id", "problemId", "baseRevision", "baseContentHash", "mode", "interrupt", "description"},
                "/update",
                report,
                options.rejectUnknownProperties);
            readStableId(requiredMember(*updateObject, "id", "/update", report),
                         "/update/id", output.updateId, report);
            readStableId(requiredMember(*updateObject, "problemId", "/update", report),
                         "/update/problemId", output.problemId, report);
            readUInt64(requiredMember(*updateObject, "baseRevision", "/update", report),
                       "/update/baseRevision", output.baseRevision, report);
            if (const pf_JsonValue* hash = optionalMember(*updateObject, "baseContentHash"))
            {
                readString(hash, "/update/baseContentHash", output.baseContentHash, report);
                if (!pf_Hash::isSha256(output.baseContentHash))
                {
                    report.error(
                        "/update/baseContentHash",
                        "schema.hash_format",
                        "baseContentHash must be the 64-character lowercase SHA-256 emitted by this API.");
                }
            }
            std::string mode;
            if (readString(requiredMember(*updateObject, "mode", "/update", report),
                           "/update/mode", mode, report) &&
                !parseUpdateMode(mode, output.mode))
            {
                report.error(
                    "/update/mode",
                    "schema.enum",
                    "Update mode must be json_patch, merge_patch, or replace.");
            }
            if (const pf_JsonValue* interrupt = optionalMember(*updateObject, "interrupt"))
            {
                std::string text;
                if (readString(interrupt, "/update/interrupt", text, report) &&
                    !parseInterrupt(text, output.interrupt))
                {
                    report.error(
                        "/update/interrupt",
                        "schema.enum",
                        "Interrupt directive must be auto, always, or never.");
                }
            }
            if (const pf_JsonValue* description = optionalMember(*updateObject, "description"))
            {
                readString(description, "/update/description", output.description, report, true, true);
            }
        }
        const pf_JsonValue* payload = requiredMember(*root, "payload", "", report);
        if (payload) output.payload = *payload;
        if (payload && output.mode == pf_ProblemUpdateMode::JsonPatch && !payload->isArray())
        {
            report.error("/payload", "update.patch_type", "A json_patch payload must be an RFC 6902 operation array.");
        }
        if (payload && output.mode == pf_ProblemUpdateMode::Replace && !payload->isObject())
        {
            report.error("/payload", "update.replace_type", "A replace payload must be a full problem-definition object.");
        }
        output.schemaVersion = PF_PROBLEM_UPDATE_SCHEMA_VERSION;
        output.sourceRoot = options.sourceRoot;
        output.canonicalDocument = toJson(output);
        return reportStatus(report);
    }
    catch (const std::exception& exception)
    {
        report.error("", "input.exception", std::string("Problem-update processing failed: ") + exception.what());
        return reportStatus(report);
    }
}

pf_Status pf_ProblemInput::parseCommandText(
    std::string_view jsonText,
    pf_ProblemCommand& output,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options)
{
    report.clear();
    pf_JsonValue value;
    const pf_Status status = pf_Json::parse(jsonText, value, options.json);
    if (!status)
    {
        const std::string message = status.error() ? status.error()->message : "The input is not valid JSON.";
        report.error("", "json.parse_failed", message);
        return status;
    }
    return parseCommandValue(value, output, report, options);
}

pf_Status pf_ProblemInput::parseCommandValue(
    const pf_JsonValue& document,
    pf_ProblemCommand& output,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options)
{
    report.clear();
    output = pf_ProblemCommand();
    try
    {
        const Object* root = expectObject(&document, "", report);
        if (!root) return reportStatus(report);
        checkAllowedProperties(*root, {"schemaVersion", "command"}, "", report, options.rejectUnknownProperties);
        std::string schemaVersion;
        readString(requiredMember(*root, "schemaVersion", "", report),
                   "/schemaVersion", schemaVersion, report);
        if (schemaVersion != PF_PROBLEM_COMMAND_SCHEMA_VERSION)
        {
            report.error(
                "/schemaVersion",
                "schema.unsupported_version",
                "A control command requires schemaVersion pf.problem_command.v1.");
        }

        const Object* commandObject = expectObject(
            requiredMember(*root, "command", "", report),
            "/command",
            report);
        if (!commandObject) return reportStatus(report);
        checkAllowedProperties(
            *commandObject,
            {"id", "problemId", "baseRevision", "verb", "targets", "applyToChildren", "options", "limits"},
            "/command",
            report,
            options.rejectUnknownProperties);

        readStableId(requiredMember(*commandObject, "id", "/command", report),
                     "/command/id", output.commandId, report);
        readStableId(requiredMember(*commandObject, "problemId", "/command", report),
                     "/command/problemId", output.problemId, report);
        if (const pf_JsonValue* baseRevision = optionalMember(*commandObject, "baseRevision"))
        {
            // Absent and zero are different: absent means "act on whatever is
            // active", zero pins revision zero.  The flag keeps the two apart
            // through the round trip.
            if (readUInt64(baseRevision, "/command/baseRevision", output.baseRevision, report))
            {
                output.hasBaseRevision = true;
            }
        }

        std::string verb;
        if (readString(requiredMember(*commandObject, "verb", "/command", report),
                       "/command/verb", verb, report) &&
            !commandVerbFromString(verb, output.verb))
        {
            report.error(
                "/command/verb",
                "schema.enum",
                "Command verb must be start, pause, resume, stop, halt, request_results, or patch.");
        }

        const std::string targetsPointer = "/command/targets";
        const Object* targets = expectObject(
            requiredMember(*commandObject, "targets", "/command", report),
            targetsPointer,
            report);
        if (targets)
        {
            checkAllowedProperties(
                *targets,
                {"all", "nodeIds", "serviceIds", "modelRefs"},
                targetsPointer,
                report,
                options.rejectUnknownProperties);
            const pf_JsonValue* allValue = optionalMember(*targets, "all");
            const pf_JsonValue* nodeIdsValue = optionalMember(*targets, "nodeIds");
            const pf_JsonValue* serviceIdsValue = optionalMember(*targets, "serviceIds");
            const pf_JsonValue* modelRefsValue = optionalMember(*targets, "modelRefs");
            if (output.verb == pf_ProblemCommandVerb::Patch)
            {
                // A PATCH NAMES ITS TARGETS -- one or more of
                // nodeIds, serviceIds and modelRefs, whose union the client
                // resolves against the snapshot -- and never 'all'.
                if (allValue != nullptr)
                {
                    report.error(
                        targetsPointer + "/all",
                        "schema.one_of",
                        "A patch names its targets (nodeIds, serviceIds or modelRefs); targets.all is not a patch target.");
                }
                if (nodeIdsValue != nullptr)
                {
                    readStringArray(nodeIdsValue, targetsPointer + "/nodeIds",
                                    output.targets.nodeIds, report, true, true);
                }
                if (serviceIdsValue != nullptr)
                {
                    if (const Array* serviceIds = expectArray(
                            serviceIdsValue, targetsPointer + "/serviceIds", report))
                    {
                        for (std::size_t index = 0U; index < serviceIds->size(); ++index)
                        {
                            std::uint64_t serviceId = 0U;
                            if (readUInt64(&(*serviceIds)[index],
                                           targetsPointer + "/serviceIds/" + std::to_string(index),
                                           serviceId, report))
                            {
                                output.targets.serviceIds.push_back(serviceId);
                            }
                        }
                    }
                }
                if (modelRefsValue != nullptr)
                {
                    readStringArray(modelRefsValue, targetsPointer + "/modelRefs",
                                    output.targets.modelRefs, report, true, true);
                }
                if (allValue == nullptr && output.targets.nodeIds.empty()
                    && output.targets.serviceIds.empty() && output.targets.modelRefs.empty())
                {
                    report.error(
                        targetsPointer,
                        "schema.min_items",
                        "A patch must name at least one target in nodeIds, serviceIds or modelRefs.");
                }
            }
            else if (serviceIdsValue != nullptr || modelRefsValue != nullptr)
            {
                report.error(
                    targetsPointer + (serviceIdsValue != nullptr ? "/serviceIds" : "/modelRefs"),
                    "schema.unknown_property",
                    "targets.serviceIds and targets.modelRefs address a patch only; this verb takes all or nodeIds.");
            }
            else if ((allValue != nullptr) == (nodeIdsValue != nullptr))
            {
                report.error(
                    targetsPointer,
                    "schema.one_of",
                    "Targets must contain exactly one of 'all' or 'nodeIds'.");
            }
            else if (allValue)
            {
                if (readBool(allValue, targetsPointer + "/all", output.targets.all, report) &&
                    !output.targets.all)
                {
                    // {"all": false} selects nothing, which no executor can act
                    // on.  The schema states the form as a const true.
                    report.error(
                        targetsPointer + "/all",
                        "schema.const",
                        "targets.all must be true; use nodeIds to address a subset.");
                }
            }
            else
            {
                readStringArray(nodeIdsValue, targetsPointer + "/nodeIds",
                                output.targets.nodeIds, report, true, true);
                if (output.targets.nodeIds.empty())
                {
                    report.error(
                        targetsPointer + "/nodeIds",
                        "schema.min_items",
                        "targets.nodeIds must name at least one node.");
                }
            }
        }

        if (const pf_JsonValue* applyToChildren = optionalMember(*commandObject, "applyToChildren"))
        {
            readBool(applyToChildren, "/command/applyToChildren", output.applyToChildren, report);
        }
        // A patch names its targets, so it takes no
        // applyToChildren; it carries limits in a binding's limits shape and ranges
        // (parseLimitValues()), at least one, never perServiceId -- a patch
        // addresses an instance itself. Every other verb takes no limits.
        const pf_JsonValue* limitsValue = optionalMember(*commandObject, "limits");
        if (output.verb == pf_ProblemCommandVerb::Patch)
        {
            if (output.applyToChildren)
            {
                report.error(
                    "/command/applyToChildren",
                    "schema.const",
                    "A patch names its targets; applyToChildren must be false or absent.");
            }
            if (limitsValue == nullptr)
            {
                report.error(
                    "/command/limits",
                    "schema.required",
                    "A patch requires a limits object naming at least one limit.");
            }
            else if (const Object* limitsObject = expectObject(limitsValue, "/command/limits", report))
            {
                if (optionalMember(*limitsObject, "perServiceId") != nullptr)
                {
                    report.error(
                        "/command/limits/perServiceId",
                        "schema.unknown_property",
                        "perServiceId is a definition's instance override; a patch addresses an instance itself (targets.serviceIds).");
                }
                checkAllowedProperties(
                    *limitsObject,
                    {"replyTimeoutSeconds", "readinessSeconds", "innerIterationBound",
                     "engineTimeLimitSeconds", "innerTimeLimitSeconds", "perServiceId"},
                    "/command/limits",
                    report,
                    options.rejectUnknownProperties);
                parseLimitValues(*limitsObject, "/command/limits", output.limits, report);
                output.limitsPresent = true;
                if (limitsObject->empty())
                {
                    report.error(
                        "/command/limits",
                        "schema.required",
                        "A patch must name at least one limit: replyTimeoutSeconds, readinessSeconds, "
                        "innerIterationBound, engineTimeLimitSeconds or innerTimeLimitSeconds.");
                }
            }
        }
        else if (limitsValue != nullptr)
        {
            report.error(
                "/command/limits",
                "schema.unknown_property",
                "limits is a patch's property; this verb takes none.");
        }
        if (const pf_JsonValue* commandOptions = optionalMember(*commandObject, "options"))
        {
            if (!commandOptions->isObject())
            {
                report.error("/command/options", "schema.type", "Command options must be an object.");
            }
            else
            {
                output.options = *commandOptions;
            }
        }

        output.schemaVersion = PF_PROBLEM_COMMAND_SCHEMA_VERSION;
        output.sourceRoot = options.sourceRoot;
        output.canonicalDocument = toJson(output);
        return reportStatus(report);
    }
    catch (const std::exception& exception)
    {
        report.error("", "input.exception", std::string("Problem-command processing failed: ") + exception.what());
        return reportStatus(report);
    }
}

pf_Status pf_ProblemInput::readDocumentFile(
    const std::string& fileName,
    pf_ProblemInput_Document& output,
    pf_ProblemInput_Report& report,
    pf_ProblemInput_Options options)
{
    report.clear();
    pf_JsonValue document;
    const pf_Status status = pf_Json::readFile(fileName, document, options.json);
    if (!status)
    {
        report.error("", "json.file_read_failed", status.error() ? status.error()->message : "The JSON file could not be read.");
        return status;
    }
    if (options.sourceRoot.empty()) options.sourceRoot = parentDirectory(fileName);
    return parseDocumentValue(document, output, report, options);
}

pf_Status pf_ProblemInput::readProblemFile(
    const std::string& fileName,
    pf_ProblemDefinition& output,
    pf_ProblemInput_Report& report,
    pf_ProblemInput_Options options)
{
    report.clear();
    pf_JsonValue document;
    const pf_Status status = pf_Json::readFile(fileName, document, options.json);
    if (!status)
    {
        report.error("", "json.file_read_failed", status.error() ? status.error()->message : "The JSON file could not be read.");
        return status;
    }
    if (options.sourceRoot.empty()) options.sourceRoot = parentDirectory(fileName);
    return parseProblemValue(document, output, report, options);
}

pf_Status pf_ProblemInput::readUpdateFile(
    const std::string& fileName,
    pf_ProblemUpdate& output,
    pf_ProblemInput_Report& report,
    pf_ProblemInput_Options options)
{
    report.clear();
    pf_JsonValue document;
    const pf_Status status = pf_Json::readFile(fileName, document, options.json);
    if (!status)
    {
        report.error("", "json.file_read_failed", status.error() ? status.error()->message : "The JSON file could not be read.");
        return status;
    }
    if (options.sourceRoot.empty()) options.sourceRoot = parentDirectory(fileName);
    return parseUpdateValue(document, output, report, options);
}

pf_Status pf_ProblemInput::readCommandFile(
    const std::string& fileName,
    pf_ProblemCommand& output,
    pf_ProblemInput_Report& report,
    pf_ProblemInput_Options options)
{
    report.clear();
    pf_JsonValue document;
    const pf_Status status = pf_Json::readFile(fileName, document, options.json);
    if (!status)
    {
        report.error("", "json.file_read_failed", status.error() ? status.error()->message : "The JSON file could not be read.");
        return status;
    }
    if (options.sourceRoot.empty()) options.sourceRoot = parentDirectory(fileName);
    return parseCommandValue(document, output, report, options);
}

pf_JsonValue pf_ProblemInput::toJson(const pf_ProblemDefinition& problem)
{
    Object problemObject;
    problemObject.emplace("id", problem.problemId);
    problemObject.emplace("version", problem.version);
    problemObject.emplace("revision", problem.revision);
    problemObject.emplace("description", problem.description);
    problemObject.emplace("metadata", problem.problemMetadata);

    Object models;
    for (const auto& item : problem.models)
    {
        const pf_ProblemModelSpec& model = item.second;
        Object object;
        object.emplace("language", model.language);
        object.emplace("source", sourceToJson(model.source));
        object.emplace("metadata", model.metadata);
        // The template default, emitted only when carried.
        if (model.limitsPresent) object.emplace("limits", limitValuesToJson(model.limits));
        models.emplace(item.first, pf_JsonValue(std::move(object)));
    }
    Object data;
    for (const auto& item : problem.data)
    {
        const pf_ProblemDataSpec& specification = item.second;
        Object object;
        object.emplace("format", specification.format);
        object.emplace("distribution", toString(specification.distribution));
        object.emplace("source", sourceToJson(specification.source));
        object.emplace("metadata", specification.metadata);
        data.emplace(item.first, pf_JsonValue(std::move(object)));
    }
    Object resources;
    resources.emplace("models", pf_JsonValue(std::move(models)));
    resources.emplace("data", pf_JsonValue(std::move(data)));

    Object nodes;
    for (const auto& item : problem.nodes)
    {
        const pf_ProblemNodeSpec& node = item.second;
        Object services;
        for (const auto& serviceItem : node.services)
        {
            const pf_ProblemServiceBindingSpec& service = serviceItem.second;
            Object serviceObject;
            serviceObject.emplace("modelRef", service.modelRef);
            serviceObject.emplace("placement", placementToJson(service.placement));
            serviceObject.emplace("dataRefs", pf_JsonValue(stringArrayToJson(service.dataRefs)));
            serviceObject.emplace("solver", solverToJson(service.solver));
            serviceObject.emplace("metadata", service.metadata);
            services.emplace(toString(serviceItem.first), pf_JsonValue(std::move(serviceObject)));
        }
        Object nodeObject;
        nodeObject.emplace("role", toString(node.role));
        nodeObject.emplace("level", static_cast<std::uint64_t>(node.level));
        nodeObject.emplace("services", pf_JsonValue(std::move(services)));
        nodeObject.emplace("metadata", node.metadata);
        nodes.emplace(item.first, pf_JsonValue(std::move(nodeObject)));
    }

    Object boundaries;
    for (const auto& item : problem.boundaries)
    {
        const pf_ProblemBoundarySpec& boundary = item.second;
        Array declarations;
        for (const auto& declaration : boundary.couplingDeclarations)
        {
            Object declarationObject;
            declarationObject.emplace("couplingKey", declaration.couplingKey);
            declarationObject.emplace("kind", toString(declaration.kind));
            declarationObject.emplace("parentSymbol", declaration.parentSymbol);
            declarationObject.emplace("childSymbol", declaration.childSymbol);
            if (!declaration.ownerNodeId.empty())
            {
                declarationObject.emplace("ownerNodeId", declaration.ownerNodeId);
            }
            declarationObject.emplace("valueType", declaration.valueType);
            if (declaration.promotion)
            {
                Object promotion;
                promotion.emplace("id", declaration.promotion->id);
                promotion.emplace("role", toString(declaration.promotion->role));
                declarationObject.emplace("promotion", pf_JsonValue(std::move(promotion)));
            }
            declarationObject.emplace("metadata", declaration.metadata);
            declarations.emplace_back(pf_JsonValue(std::move(declarationObject)));
        }
        Object coupling;
        coupling.emplace("mode", toString(boundary.couplingMode));
        coupling.emplace("declarations", pf_JsonValue(std::move(declarations)));

        Object boundaryObject;
        boundaryObject.emplace("parentNodeId", boundary.parentNodeId);
        boundaryObject.emplace("childNodeId", boundary.childNodeId);
        boundaryObject.emplace("paradigm", toString(boundary.paradigm));
        boundaryObject.emplace("binding", toString(boundary.binding));
        boundaryObject.emplace("coupling", pf_JsonValue(std::move(coupling)));
        boundaryObject.emplace("options", boundary.options);
        boundaryObject.emplace("metadata", boundary.metadata);
        boundaries.emplace(item.first, pf_JsonValue(std::move(boundaryObject)));
    }
    Object topology;
    topology.emplace("rootNodeId", problem.rootNodeId);
    topology.emplace("nodes", pf_JsonValue(std::move(nodes)));
    topology.emplace("boundaries", pf_JsonValue(std::move(boundaries)));

    Object results;
    results.emplace("return", problem.execution.results.returnMode);
    results.emplace("output", problem.execution.results.output);
    results.emplace("waitSeconds", static_cast<std::uint64_t>(problem.execution.results.waitSeconds));
    results.emplace("variableFilter", pf_JsonValue(stringArrayToJson(problem.execution.results.variableFilter)));
    results.emplace("interimProgress", problem.execution.results.interimProgress);
    results.emplace("returnScopes", pf_JsonValue(stringArrayToJson(problem.execution.results.returnScopes)));

    Object execution;
    execution.emplace("maxIterations", problem.execution.maxIterations);
    execution.emplace("timeLimitSeconds", problem.execution.timeLimitSeconds);
    execution.emplace("convergenceTolerance", problem.execution.convergenceTolerance);
    execution.emplace("innerSolvePolicy", problem.execution.innerSolvePolicy);
    // Emitted only when set.  An unset bound is absent rather than zero so a
    // document that predates this field canonicalizes to the same bytes it
    // always did, which is what keeps contentHash stable for every existing
    // definition.
    if (problem.execution.innerIterationBound != 0U)
    {
        execution.emplace("innerIterationBound", problem.execution.innerIterationBound);
    }
    execution.emplace("results", pf_JsonValue(std::move(results)));
    execution.emplace("metadata", problem.execution.metadata);

    Object root;
    root.emplace("schemaVersion", PF_PROBLEM_DEFINITION_SCHEMA_VERSION);
    root.emplace("problem", pf_JsonValue(std::move(problemObject)));
    root.emplace("resources", pf_JsonValue(std::move(resources)));
    root.emplace("topology", pf_JsonValue(std::move(topology)));
    root.emplace("execution", pf_JsonValue(std::move(execution)));
    // The three additive top-level blocks, each emitted ONLY when the document
    // carried it.  This is the same rule innerIterationBound already follows
    // and the reason a definition written before they existed canonicalizes to
    // the bytes it always did -- which the fixture-wide canonical-bytes
    // comparison is the standing proof of.
    if (problem.runSpec.present)
    {
        root.emplace("runSpec", runSpecToJson(problem.runSpec));
    }
    if (problem.observability.present)
    {
        root.emplace("observability", observabilityToJson(problem.observability));
    }
    if (problem.catalog.present)
    {
        root.emplace("catalog", catalogToJson(problem.catalog));
    }
    return pf_JsonValue(std::move(root));
}

pf_JsonValue pf_ProblemInput::toJson(const pf_ProblemUpdate& update)
{
    Object updateObject;
    updateObject.emplace("id", update.updateId);
    updateObject.emplace("problemId", update.problemId);
    updateObject.emplace("baseRevision", update.baseRevision);
    if (!update.baseContentHash.empty())
    {
        updateObject.emplace("baseContentHash", update.baseContentHash);
    }
    updateObject.emplace("mode", toString(update.mode));
    updateObject.emplace("interrupt", toString(update.interrupt));
    updateObject.emplace("description", update.description);

    Object root;
    root.emplace("schemaVersion", PF_PROBLEM_UPDATE_SCHEMA_VERSION);
    root.emplace("update", pf_JsonValue(std::move(updateObject)));
    root.emplace("payload", update.payload);
    return pf_JsonValue(std::move(root));
}

pf_JsonValue pf_ProblemInput::toJson(const pf_ProblemCommand& command)
{
    Object commandObject;
    commandObject.emplace("id", command.commandId);
    commandObject.emplace("problemId", command.problemId);
    // Emitted only when pinned: an absent baseRevision is a distinct meaning
    // from a pinned zero, and materializing a default would erase it.
    if (command.hasBaseRevision)
    {
        commandObject.emplace("baseRevision", command.baseRevision);
    }
    commandObject.emplace("verb", toString(command.verb));

    Object targets;
    if (command.targets.all)
    {
        targets.emplace("all", true);
    }
    else if (command.verb != pf_ProblemCommandVerb::Patch || !command.targets.nodeIds.empty())
    {
        targets.emplace("nodeIds", pf_JsonValue(stringArrayToJson(command.targets.nodeIds)));
    }
    // A patch's other target forms, emitted only when named.
    if (!command.targets.serviceIds.empty())
    {
        Array serviceIds;
        for (const std::uint64_t serviceId : command.targets.serviceIds)
        {
            serviceIds.emplace_back(serviceId);
        }
        targets.emplace("serviceIds", pf_JsonValue(std::move(serviceIds)));
    }
    if (!command.targets.modelRefs.empty())
    {
        targets.emplace("modelRefs", pf_JsonValue(stringArrayToJson(command.targets.modelRefs)));
    }
    commandObject.emplace("targets", pf_JsonValue(std::move(targets)));
    commandObject.emplace("applyToChildren", command.applyToChildren);
    commandObject.emplace("options", command.options);
    if (command.limitsPresent)
    {
        commandObject.emplace("limits", limitValuesToJson(command.limits));
    }

    Object root;
    root.emplace("schemaVersion", PF_PROBLEM_COMMAND_SCHEMA_VERSION);
    root.emplace("command", pf_JsonValue(std::move(commandObject)));
    return pf_JsonValue(std::move(root));
}

pf_Status pf_ProblemInput::validateCommand(
    const pf_ProblemCommand& command,
    const pf_ProblemDefinition& problem,
    pf_ProblemInput_Report& report)
{
    report.clear();

    if (command.problemId != problem.problemId)
    {
        report.error(
            "/command/problemId",
            "command.problem_mismatch",
            "The command names a different problem from the definition it is validated against.");
    }
    if (command.hasBaseRevision && command.baseRevision != problem.revision)
    {
        report.error(
            "/command/baseRevision",
            "command.base_revision_mismatch",
            "The pinned baseRevision does not match the revision of the problem being addressed.");
    }
    if (command.targets.all && command.applyToChildren)
    {
        // Not an error: targets.all already selects every node, so the flag
        // adds nothing. Saying so beats silently accepting an author's
        // misunderstanding of what 'all' covers.
        report.warning(
            "/command/applyToChildren",
            "command.redundant_apply_to_children",
            "applyToChildren has no effect when targets.all is set; every node is already addressed.");
    }

    // Only the explicitly named targets are role-checked. Descendants pulled in
    // by applyToChildren are not: a subtree legitimately contains leaves, and
    // demanding a master role of every one of them would make the flag unusable
    // for exactly the case it exists to serve.
    for (std::size_t index = 0U; index < command.targets.nodeIds.size(); ++index)
    {
        const std::string& nodeId = command.targets.nodeIds[index];
        const std::string pointer = "/command/targets/nodeIds/" + std::to_string(index);
        const pf_ProblemNodeSpec* node = problem.findNode(nodeId);
        if (!node)
        {
            report.error(pointer, "command.node_ref", "The command targets a node that is not declared.");
            continue;
        }

        bool hasMasterSide = false;
        for (const auto& serviceItem : node->services)
        {
            if (serviceRoleIsMasterSide(serviceItem.first)) hasMasterSide = true;
        }

        // start and request_results both require a master-side service role,
        // for the same underlying reason: in this schema version only a master
        // drives a solve and only a master publishes a results envelope. They
        // carry distinct codes because they are distinct operator errors and
        // the two rules would diverge if a subproblem gained a standalone solve.
        if (command.verb == pf_ProblemCommandVerb::Start && !hasMasterSide)
        {
            report.error(
                pointer,
                "command.start_requires_master_role",
                "'start' must address a node carrying a master-side service role; a subproblem "
                "solves in response to its master, not on its own command.");
        }
        if (command.verb == pf_ProblemCommandVerb::RequestResults && !hasMasterSide)
        {
            report.error(
                pointer,
                "command.results_requires_master_role",
                "'request_results' must address a master; a leaf subproblem holds no results "
                "envelope of its own.");
        }
        // The mid ruling: a MID master carries no
        // app-attached cmd_SOLVE. Its solve is EVENT-DRIVEN -- the parent
        // prices it as a subproblem, and each pricing request is what starts
        // the inner campaign over its own children
        // (pf_ProblemGraph_Builder's solvesOnCommand, and the
        // pf.mid.is_subprob runtime path). There is therefore nothing for a
        // 'start' to start: the verb would publish a cmd_SOLVE that the mid's
        // master half is not built to receive.
        //
        // Checked AFTER the master-role rule rather than instead of it,
        // because a mid does carry a master-side role -- it would otherwise
        // sail past the check above -- and reported with its own code so an
        // operator learns the actual reason rather than a role complaint that
        // is not true of this node.
        if (command.verb == pf_ProblemCommandVerb::Start
            && node->role == pf_ProblemNodeRole::Mid)
        {
            report.error(
                pointer,
                "command.start_on_mid",
                "'start' cannot address a mid node: a mid master carries no cmd_SOLVE and is "
                "driven by its parent's pricing, so there is no campaign for this verb to begin. "
                "Start the root instead.");
        }

        // pause, resume, stop, and halt are legal against any node: they act on
        // a service's state machine, which every role has.
    }

    if (command.targets.all && problem.nodes.empty())
    {
        report.error(
            "/command/targets/all",
            "command.node_ref",
            "The command targets every node of a problem that declares none.");
    }

    return reportStatus(report);
}

std::vector<std::string> pf_ProblemInput::expandTargets(
    const pf_ProblemCommand& command,
    const pf_ProblemDefinition& problem)
{
    const std::map<std::string, std::vector<std::string>> children = childIndex(problem);
    std::vector<std::string> ordered;
    std::set<std::string> seen;

    if (command.targets.all)
    {
        // Whole tree, depth-first from the root. applyToChildren cannot add to
        // this, which is exactly why validateCommand calls the combination
        // redundant.
        appendSubtree(problem.rootNodeId, children, seen, ordered);
        // A malformed or partially built definition may hold nodes the root
        // does not reach. 'all' means all, so they follow in ID order.
        for (const auto& nodeItem : problem.nodes)
        {
            if (seen.insert(nodeItem.first).second) ordered.push_back(nodeItem.first);
        }
        return ordered;
    }

    for (const std::string& nodeId : command.targets.nodeIds)
    {
        if (problem.findNode(nodeId) == nullptr) continue;
        if (command.applyToChildren)
        {
            appendSubtree(nodeId, children, seen, ordered);
        }
        else if (seen.insert(nodeId).second)
        {
            ordered.push_back(nodeId);
        }
    }
    return ordered;
}

std::string pf_ProblemInput::writeProblemText(const pf_ProblemDefinition& problem, int indent)
{
    return toJson(problem).dump(indent);
}

std::string pf_ProblemInput::writeUpdateText(const pf_ProblemUpdate& update, int indent)
{
    return toJson(update).dump(indent);
}

std::string pf_ProblemInput::writeCommandText(const pf_ProblemCommand& command, int indent)
{
    return toJson(command).dump(indent);
}

pf_Status pf_ProblemInput::writeProblemFile(
    const std::string& fileName,
    const pf_ProblemDefinition& problem,
    bool overwrite,
    bool atomicWrite,
    int indent)
{
    return pf_Json::writeFile(fileName, toJson(problem), overwrite, atomicWrite, indent);
}

pf_Status pf_ProblemInput::writeUpdateFile(
    const std::string& fileName,
    const pf_ProblemUpdate& update,
    bool overwrite,
    bool atomicWrite,
    int indent)
{
    return pf_Json::writeFile(fileName, toJson(update), overwrite, atomicWrite, indent);
}

pf_Status pf_ProblemInput::writeCommandFile(
    const std::string& fileName,
    const pf_ProblemCommand& command,
    bool overwrite,
    bool atomicWrite,
    int indent)
{
    return pf_Json::writeFile(fileName, toJson(command), overwrite, atomicWrite, indent);
}

std::uint64_t pf_ProblemInput::stableId(
    const std::string& problemId,
    const std::string& elementKind,
    const std::string& elementId) noexcept
{
    std::uint64_t hash = 14695981039346656037ULL;
    const auto add = [&hash](std::string_view value) {
        for (const unsigned char ch : value)
        {
            hash ^= static_cast<std::uint64_t>(ch);
            hash *= 1099511628211ULL;
        }
        hash ^= 0xFFU;
        hash *= 1099511628211ULL;
    };
    add(problemId);
    add(elementKind);
    add(elementId);
    hash &= 0x7FFFFFFFFFFFFFFFULL;
    return hash == 0U ? 1U : hash;
}

pf_ResolvedLimits pf_ProblemInput::resolveLimits(
    const pf_ProblemDefinition& problem,
    const pf_ProblemServiceBindingSpec& binding,
    std::uint64_t serviceId) noexcept
{
    pf_ResolvedLimits resolved;
    // The defaults of last resort: the two waits take their environment knob,
    // and a mid's inner bound is the document's execution.innerSolvePolicy.
    // An undeclared pricing-call ceiling leaves the module's own default.
    resolved.innerIterationBound.source = pf_LimitSource::Document;

    const auto apply = [&](const pf_LimitValues& values, pf_LimitSource source)
    {
        if (values.hasReplyTimeoutSeconds && !resolved.replyTimeoutSeconds.declared)
        {
            resolved.replyTimeoutSeconds = {true, values.replyTimeoutSeconds, source};
        }
        if (values.hasReadinessSeconds && !resolved.readinessSeconds.declared)
        {
            resolved.readinessSeconds = {true, values.readinessSeconds, source};
        }
        if (values.hasInnerIterationBound && !resolved.innerIterationBound.declared)
        {
            resolved.innerIterationBound = {true, values.innerIterationBound, source};
        }
        if (values.hasEngineTimeLimitSeconds && !resolved.engineTimeLimitSeconds.declared)
        {
            resolved.engineTimeLimitSeconds = {true, values.engineTimeLimitSeconds, source};
        }
        if (values.hasInnerTimeLimitSeconds && !resolved.innerTimeLimitSeconds.declared)
        {
            resolved.innerTimeLimitSeconds = {true, values.innerTimeLimitSeconds, source};
        }
        if (values.hasPricingCallCeiling && !resolved.pricingCallCeiling.declared)
        {
            resolved.pricingCallCeiling = {true, values.pricingCallCeiling, source};
        }
    };

    // Most specific first; each key takes the first level that declares it.
    if (serviceId != 0U && binding.solver.limits.present)
    {
        const auto instance = binding.solver.limits.perServiceId.find(serviceId);
        if (instance != binding.solver.limits.perServiceId.end())
        {
            apply(instance->second, pf_LimitSource::Instance);
        }
    }
    if (binding.solver.limits.present) apply(binding.solver.limits.values, pf_LimitSource::Binding);
    const auto model = problem.models.find(binding.modelRef);
    if (model != problem.models.end() && model->second.limitsPresent)
    {
        apply(model->second.limits, pf_LimitSource::Model);
    }
    return resolved;
}

const char* pf_ProblemInput::toString(pf_LimitSource value) noexcept
{
    switch (value)
    {
    case pf_LimitSource::Instance:    return "instance";
    case pf_LimitSource::Binding:     return "binding";
    case pf_LimitSource::Model:       return "model";
    case pf_LimitSource::Document:    return "document";
    case pf_LimitSource::Environment:
    default:                          return "environment";
    }
}

const char* pf_ProblemInput::toString(pf_ProblemNodeRole value) noexcept
{
    switch (value)
    {
    case pf_ProblemNodeRole::Master: return "master";
    case pf_ProblemNodeRole::Mid: return "mid";
    case pf_ProblemNodeRole::Subproblem: return "subproblem";
    }
    return "subproblem";
}

const char* pf_ProblemInput::toString(pf_DecompositionParadigm value) noexcept
{
    switch (value)
    {
    case pf_DecompositionParadigm::PriceDirected: return "price_directed";
    case pf_DecompositionParadigm::ResourceDirected: return "resource_directed";
    }
    return "price_directed";
}

const char* pf_ProblemInput::toString(pf_DecompositionBinding value) noexcept
{
    switch (value)
    {
    case pf_DecompositionBinding::DantzigWolfe: return "dantzig_wolfe";
    case pf_DecompositionBinding::Lagrangian: return "lagrangian";
    case pf_DecompositionBinding::Benders: return "benders";
    case pf_DecompositionBinding::PrimalSubgradient: return "primal_subgradient";
    }
    return "dantzig_wolfe";
}

const char* pf_ProblemInput::toString(pf_ServiceRole value) noexcept
{
    switch (value)
    {
    case pf_ServiceRole::PriceMaster: return "priceMaster";
    case pf_ServiceRole::PriceSubproblem: return "priceSubproblem";
    case pf_ServiceRole::ResourceMaster: return "resourceMaster";
    case pf_ServiceRole::ResourceSubproblem: return "resourceSubproblem";
    }
    return "priceMaster";
}

const char* pf_ProblemInput::toString(pf_DataDistribution value) noexcept
{
    switch (value)
    {
    case pf_DataDistribution::AllNodes: return "all_nodes";
    case pf_DataDistribution::PerServiceId: return "per_service_id";
    case pf_DataDistribution::LocalOnly: return "local_only";
    }
    return "all_nodes";
}

const char* pf_ProblemInput::toString(pf_CouplingDiscoveryMode value) noexcept
{
    switch (value)
    {
    case pf_CouplingDiscoveryMode::AuthoringConvention: return "authoring_convention";
    case pf_CouplingDiscoveryMode::SideDeclaration: return "side_declaration";
    }
    return "authoring_convention";
}

const char* pf_ProblemInput::toString(pf_CouplingKind value) noexcept
{
    switch (value)
    {
    case pf_CouplingKind::Variable: return "variable";
    case pf_CouplingKind::Constraint: return "constraint";
    case pf_CouplingKind::Resource: return "resource";
    }
    return "variable";
}

const char* pf_ProblemInput::toString(pf_PromotionRole value) noexcept
{
    switch (value)
    {
    case pf_PromotionRole::Origin: return "origin";
    case pf_PromotionRole::PassThrough: return "pass_through";
    case pf_PromotionRole::Terminus: return "terminus";
    }
    return "pass_through";
}

const char* pf_ProblemInput::toString(pf_ProblemUpdateMode value) noexcept
{
    switch (value)
    {
    case pf_ProblemUpdateMode::JsonPatch: return "json_patch";
    case pf_ProblemUpdateMode::MergePatch: return "merge_patch";
    case pf_ProblemUpdateMode::Replace: return "replace";
    }
    return "json_patch";
}

const char* pf_ProblemInput::toString(pf_InterruptDirective value) noexcept
{
    switch (value)
    {
    case pf_InterruptDirective::Auto: return "auto";
    case pf_InterruptDirective::Always: return "always";
    case pf_InterruptDirective::Never: return "never";
    }
    return "auto";
}

const char* pf_ProblemInput::toString(pf_SolverKind value) noexcept
{
    switch (value)
    {
    case pf_SolverKind::Cpu: return "cpu";
    case pf_SolverKind::Gpu: return "gpu";
    }
    return "cpu";
}

const char* pf_ProblemInput::toString(pf_SolverEngine value) noexcept
{
    switch (value)
    {
    case pf_SolverEngine::Symphony: return "symphony";
    case pf_SolverEngine::Dip: return "dip";
    case pf_SolverEngine::Clp: return "clp";
    case pf_SolverEngine::Cbc: return "cbc";
    case pf_SolverEngine::Highs: return "highs";
    case pf_SolverEngine::CuOpt: return "cuopt";
    case pf_SolverEngine::Custom: return "custom";
    }
    return "dip";
}

const char* pf_ProblemInput::toString(pf_ProblemCommandVerb value) noexcept
{
    switch (value)
    {
    case pf_ProblemCommandVerb::Start: return "start";
    case pf_ProblemCommandVerb::Pause: return "pause";
    case pf_ProblemCommandVerb::Resume: return "resume";
    case pf_ProblemCommandVerb::Stop: return "stop";
    case pf_ProblemCommandVerb::Halt: return "halt";
    case pf_ProblemCommandVerb::RequestResults: return "request_results";
    case pf_ProblemCommandVerb::Patch: return "patch";
    }
    return "start";
}

bool pf_ProblemInput::solverKindFromString(std::string_view text, pf_SolverKind& value) noexcept
{
    if (text == "cpu") value = pf_SolverKind::Cpu;
    else if (text == "gpu") value = pf_SolverKind::Gpu;
    else return false;
    return true;
}

bool pf_ProblemInput::solverEngineFromString(std::string_view text, pf_SolverEngine& value) noexcept
{
    if (text == "symphony") value = pf_SolverEngine::Symphony;
    else if (text == "dip") value = pf_SolverEngine::Dip;
    else if (text == "clp") value = pf_SolverEngine::Clp;
    else if (text == "cbc") value = pf_SolverEngine::Cbc;
    else if (text == "highs") value = pf_SolverEngine::Highs;
    else if (text == "cuopt") value = pf_SolverEngine::CuOpt;
    else if (text == "custom") value = pf_SolverEngine::Custom;
    else return false;
    return true;
}

bool pf_ProblemInput::commandVerbFromString(std::string_view text, pf_ProblemCommandVerb& value) noexcept
{
    if (text == "start") value = pf_ProblemCommandVerb::Start;
    else if (text == "pause") value = pf_ProblemCommandVerb::Pause;
    else if (text == "resume") value = pf_ProblemCommandVerb::Resume;
    else if (text == "stop") value = pf_ProblemCommandVerb::Stop;
    else if (text == "halt") value = pf_ProblemCommandVerb::Halt;
    else if (text == "request_results") value = pf_ProblemCommandVerb::RequestResults;
    else if (text == "patch") value = pf_ProblemCommandVerb::Patch;
    else return false;
    return true;
}

pf_SolverEngine pf_ProblemInput::defaultSolverEngineFor(pf_ServiceRole role) noexcept
{
    switch (role)
    {
    case pf_ServiceRole::PriceMaster: return pf_SolverEngine::Dip;
    case pf_ServiceRole::ResourceMaster: return pf_SolverEngine::Cbc;
    case pf_ServiceRole::PriceSubproblem: return pf_SolverEngine::Symphony;
    case pf_ServiceRole::ResourceSubproblem: return pf_SolverEngine::Clp;
    }
    return pf_SolverEngine::Dip;
}

bool pf_ProblemInput::solverEngineIsExecutable(pf_SolverEngine engine) noexcept
{
    // highs IS EXECUTABLE: per-binding engine dispatch through the engine
    // seam runs it, proven on three lanes: pfe001 (price subproblems),
    // pfe004h (resource master + recourse, against pf004b's own oracle of
    // 40.0) and pfe-mixed (one campaign, two different engines at two
    // children). See docs/design/engine_highs.md section 6.
    //
    // THE ROLE QUESTION IS ANSWERED SEPARATELY, by
    // solverEngineAllowedForRole() below. Executable means "this build can
    // run it somewhere"; legal-at-a-role means "here". Highs is executable
    // and is refused at a PRICE MASTER, because dip is pinned there.
    //
    // cuopt IS CONDITIONAL. Every other engine is a CONSTANT: whether this
    // build can run clp is decided at compile time and cannot change under
    // it. cuopt's adapter is compiled in on every machine -- there is NO
    // build-time dependency on cuOpt anywhere in this tree -- and whether it
    // can actually solve depends on a shared library and a CUDA device that
    // may or may not be there. So for that one name this predicate is a
    // MEASUREMENT, taken by pf_CuOptProbe: on a machine with no GPU the
    // answer is FALSE and the standing refusal applies, and a machine WITH
    // cuOpt gets a true answer.
    //
    // ONE PROBE, BOTH SIDES. pf_SolverEngineRegistry::isExecutable() consults
    // the same pf_CuOptProbe. The engine-side and codec-side answers must be
    // EQUAL, and for cuopt equality is only achievable because there is
    // literally one implementation behind both.
    //
    // WHY THE PROBE IS HEADER-ONLY AND LIVES OUTSIDE THE ENGINE LAYER:
    // pf_problem_input links Threads and dl, and nothing else. pf_App --
    // where submit actually refuses -- links pf_problem_input and NOT the
    // engine layer, so the answer has to be reachable from here without
    // dragging COIN-OR into the codec. See the we/e block in CMakeLists.txt,
    // which records the two alternatives and why both were worse.
    //
    // CUSTOM is refused: it names no adapter at all, so there is nothing to
    // probe for.
    if (engine == pf_SolverEngine::CuOpt)
    {
        return pf_CuOptProbe::available();
    }
    return engine == pf_SolverEngine::Symphony ||
           engine == pf_SolverEngine::Dip ||
           engine == pf_SolverEngine::Clp ||
           engine == pf_SolverEngine::Cbc ||
           engine == pf_SolverEngine::Highs;
}

bool pf_ProblemInput::solverKindIsExecutable(pf_SolverKind kind) noexcept
{
    // `kind: gpu` IS CONDITIONAL, by the same probe.
    //
    // It is a predicate HERE, beside the engine one, for a reason worth
    // stating: the two questions have the same answer for the same reason --
    // this build's only GPU-capable adapter is cuopt, and a `gpu` kind is a
    // request for it by capability rather than by name (pf_EngineCaps::gpu).
    // Keeping them in one file keeps the two answers together.
    //
    // A CPU kind is always executable.
    if (kind == pf_SolverKind::Gpu)
    {
        return pf_CuOptProbe::available();
    }
    return true;
}

bool pf_ProblemInput::solverEngineAllowedForRole(
    pf_SolverEngine engine,
    pf_ServiceRole role) noexcept
{
    // CUSTOM is deliberately unconstrained: it is a forward-looking selection
    // whose role semantics are not this version's to settle, and the
    // compatibility ratchet refuses it at submit. That last clause is the
    // load-bearing one.
    //
    // THE PAIRING RULE: an executable engine carries its role-legality
    // entries. An engine that is executable AND role-unconstrained would be
    // ACCEPTED at a price master, carry no note, and then be silently
    // rerouted, because AlpsDecompModel::solve() is a coordinator that picks
    // its own IP solver and no dispatch site exists there -- precisely the
    // lie the refusal inventory exists to prevent. So highs and cuopt fall
    // through to the table below, where they are spelled out per role.
    //
    // highs is legal at the three roles the engine seam dispatches on, and
    // refused at PriceMaster by the SAME `engine == Dip` rule that refuses
    // cbc, clp and symphony there -- through the standing
    // solver.engine_role_incompatible code.
    //
    // cuopt v1 ROLE LEGALITY: priceSubproblem and resourceSubproblem ONLY.
    //
    //   resourceMaster  REFUSED because caps().mip is FALSE. That master's
    //                   integral branch performs a MIP solve through the engine
    //                   seam, which takes the engine's status as its answer, and
    //                   cuOpt's claim of optimality for an integer model is not
    //                   taken. The refusal is DERIVED from the capability
    //                   rather than asserted beside it, which is the shape
    //                   engine_seam.md s8.5 argues for.
    //   priceMaster     REFUSED because dip is pinned there, the same rule
    //                   that already refuses cbc, clp, symphony and highs.
    //
    // ORDERING, asserted both ways in
    // pf_EngineCuOpt_Loader_Tests: THE ROLE CHECK FIRES FIRST. This function
    // does not consult the probe at all -- an illegal role refuses with the
    // standing solver.engine_role_incompatible code whatever the machine has
    // installed, and only a LEGAL role goes on to be gated on availability by
    // solverEngineIsExecutable(). Legality is not availability, and collapsing
    // the two would mean a GPU box got different VALIDATION answers than a CI
    // box for a document that is wrong on both.
    //
    // Refusal is through the STANDING code: no new code string and no new
    // message.
    //
    // CUSTOM stays here as the sole unconstrained name. Its own
    // executability refusal is what guards it -- it names no adapter, so
    // there is nothing to probe for and nothing to dispatch to.
    if (engine == pf_SolverEngine::Custom)
    {
        return true;
    }

    switch (role)
    {
    case pf_ServiceRole::PriceMaster:
        // Neither highs nor cuopt is added here, and that omission is the
        // point: dip is pinned at a price master and nothing dispatches there.
        return engine == pf_SolverEngine::Dip;
    case pf_ServiceRole::ResourceMaster:
        // cuopt is NOT added: caps().mip is false, so it cannot perform this
        // master's integral solve. See the MIP-beta refusal.
        return engine == pf_SolverEngine::Cbc || engine == pf_SolverEngine::Clp ||
               engine == pf_SolverEngine::Highs;      // lane pfe004h
    case pf_ServiceRole::PriceSubproblem:
        return engine == pf_SolverEngine::Symphony ||
               engine == pf_SolverEngine::Clp ||
               engine == pf_SolverEngine::Cbc ||
               engine == pf_SolverEngine::Highs ||    // lanes pfe001, pfe-mixed
               engine == pf_SolverEngine::CuOpt;      // lane pfe-cuopt-stub
    case pf_ServiceRole::ResourceSubproblem:
        return engine == pf_SolverEngine::Clp || engine == pf_SolverEngine::Cbc ||
               engine == pf_SolverEngine::Highs ||    // lane pfe004h
               engine == pf_SolverEngine::CuOpt;      // lane pfe-cuopt-stub
    }
    return false;
}

//--------------------------------------------------------------------------
// DOES THIS ENGINE SOLVE A MIP.
//
// THE CODEC'S OWN TABLE, and a second one. The first is the adapters' caps(),
// which pf_App cannot ask: it links pf_problem_input and NOT the engine layer
// (see solverEngineIsExecutable() above for why). So this states the fact where
// it is consumed, exactly as solverEngineNameSupportsLp() does in the
// anonymous namespace near the speculation rules, and it is PINNED against the
// adapters rather than trusted: pf_EngineCuOpt_Loader_Tests asks the registry
// for every name it lists and asserts caps().mip equals this answer, so a sixth
// engine, or an adapter that flips its bit, fails a named test the day it lands.
//
// THE VALUES, READ FROM THE ADAPTERS:
//
//   cbc       TRUE   pf_Engine_Cbc.cpp       caps.mip = true  (the integral Benders master)
//   highs     TRUE   pf_Engine_Highs.cpp     caps.mip = true
//   symphony  TRUE   pf_Engine_Symphony.cpp  caps.mip = true  (the price child's block is integral)
//   clp       FALSE  pf_Engine_Clp.cpp       caps.mip = false (an integral master is handed to cbc instead)
//   cuopt     FALSE  pf_Engine_CuOpt.cpp     caps.mip = false (the seam's MIP solve is refused; the integer solve is a root's alone)
//
// ANY OTHER NAME IS FALSE. dip is the coordinator exception and custom names no
// adapter, so neither has a caps() -- the same safe direction the lp and
// dual-ray predicates take.
//
// NOT MACHINE-DEPENDENT: cuopt answers false with or without a GPU, because a
// library and a device make it RUNNABLE and do not give the adapter a MIP.
//--------------------------------------------------------------------------
bool pf_ProblemInput::solverEngineNameSupportsMip(const std::string& engineName) noexcept
{
    return engineName == "cbc" ||
           engineName == "highs" ||
           engineName == "symphony";
}

bool pf_ProblemInput::serviceRoleIsMasterSide(pf_ServiceRole role) noexcept
{
    return role == pf_ServiceRole::PriceMaster || role == pf_ServiceRole::ResourceMaster;
}

bool pf_ProblemInput::serviceRoleFromString(std::string_view text, pf_ServiceRole& value) noexcept
{
    if (text == "priceMaster") value = pf_ServiceRole::PriceMaster;
    else if (text == "priceSubproblem") value = pf_ServiceRole::PriceSubproblem;
    else if (text == "resourceMaster") value = pf_ServiceRole::ResourceMaster;
    else if (text == "resourceSubproblem") value = pf_ServiceRole::ResourceSubproblem;
    else return false;
    return true;
}

pf_ServiceRole pf_ProblemInput::masterRoleFor(pf_DecompositionParadigm paradigm) noexcept
{
    return paradigm == pf_DecompositionParadigm::PriceDirected
        ? pf_ServiceRole::PriceMaster
        : pf_ServiceRole::ResourceMaster;
}

pf_ServiceRole pf_ProblemInput::subproblemRoleFor(pf_DecompositionParadigm paradigm) noexcept
{
    return paradigm == pf_DecompositionParadigm::PriceDirected
        ? pf_ServiceRole::PriceSubproblem
        : pf_ServiceRole::ResourceSubproblem;
}
