//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_Json.h"

#include "pf_Hash.h"
#include "pf_BoundedInputFile.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <system_error>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <thread>

#include <atomic>
#include <unistd.h>

namespace
{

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

std::string pointerJoin(const std::string& base, std::string_view token)
{
    return base + "/" + pf_Json::escapePointerToken(token);
}

bool fileExists(const std::string& fileName)
{
    std::error_code error;
    const std::filesystem::file_status status =
        std::filesystem::symlink_status(fileName, error);
    if (error) return error != std::errc::no_such_file_or_directory;
    return std::filesystem::exists(status);
}

void appendUtf8(std::uint32_t codePoint, std::string& output)
{
    if (codePoint <= 0x7FU)
    {
        output.push_back(static_cast<char>(codePoint));
    }
    else if (codePoint <= 0x7FFU)
    {
        output.push_back(static_cast<char>(0xC0U | (codePoint >> 6U)));
        output.push_back(static_cast<char>(0x80U | (codePoint & 0x3FU)));
    }
    else if (codePoint <= 0xFFFFU)
    {
        output.push_back(static_cast<char>(0xE0U | (codePoint >> 12U)));
        output.push_back(static_cast<char>(0x80U | ((codePoint >> 6U) & 0x3FU)));
        output.push_back(static_cast<char>(0x80U | (codePoint & 0x3FU)));
    }
    else
    {
        output.push_back(static_cast<char>(0xF0U | (codePoint >> 18U)));
        output.push_back(static_cast<char>(0x80U | ((codePoint >> 12U) & 0x3FU)));
        output.push_back(static_cast<char>(0x80U | ((codePoint >> 6U) & 0x3FU)));
        output.push_back(static_cast<char>(0x80U | (codePoint & 0x3FU)));
    }
}

bool isJsonWhitespace(char ch) noexcept
{
    return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r';
}

bool signedIntegerEqualsDouble(std::int64_t integer, double number) noexcept
{
    // A cast from floating point to integer is only defined when the value is
    // finite and representable.  The powers of two used as bounds are exactly
    // representable in binary64 on every conforming C++ implementation.
    constexpr double minimum = -9223372036854775808.0; // -2^63
    constexpr double limit = 9223372036854775808.0;    //  2^63 (exclusive)
    if (!std::isfinite(number) || std::trunc(number) != number ||
        number < minimum || number >= limit)
    {
        return false;
    }
    return static_cast<std::int64_t>(number) == integer;
}

bool unsignedIntegerEqualsDouble(std::uint64_t integer, double number) noexcept
{
    constexpr double limit = 18446744073709551616.0; // 2^64 (exclusive)
    if (!std::isfinite(number) || std::trunc(number) != number ||
        number < 0.0 || number >= limit)
    {
        return false;
    }
    return static_cast<std::uint64_t>(number) == integer;
}

bool numericEqual(const pf_JsonValue& lhs, const pf_JsonValue& rhs) noexcept
{
    if (!lhs.isNumber() || !rhs.isNumber())
    {
        return false;
    }

    if (lhs.isSignedInteger() && rhs.isSignedInteger())
    {
        return lhs.asSignedInteger() == rhs.asSignedInteger();
    }
    if (lhs.isUnsignedInteger() && rhs.isUnsignedInteger())
    {
        return lhs.asUnsignedInteger() == rhs.asUnsignedInteger();
    }
    if (lhs.isSignedInteger() && rhs.isUnsignedInteger())
    {
        return lhs.asSignedInteger() >= 0 &&
               static_cast<std::uint64_t>(lhs.asSignedInteger()) == rhs.asUnsignedInteger();
    }
    if (lhs.isUnsignedInteger() && rhs.isSignedInteger())
    {
        return rhs.asSignedInteger() >= 0 &&
               lhs.asUnsignedInteger() == static_cast<std::uint64_t>(rhs.asSignedInteger());
    }

    if (lhs.type() == pf_JsonValue::Type::Number &&
        rhs.type() == pf_JsonValue::Type::Number)
    {
        return lhs.asNumber() == rhs.asNumber();
    }

    // Compare the already-rounded binary64 value to the exact integral value;
    // never round the 64-bit integer through double.  This remains correct on
    // platforms where long double has the same precision as double (MSVC).
    if (lhs.type() == pf_JsonValue::Type::Number)
    {
        if (rhs.isSignedInteger())
            return signedIntegerEqualsDouble(rhs.asSignedInteger(), lhs.asNumber());
        return unsignedIntegerEqualsDouble(rhs.asUnsignedInteger(), lhs.asNumber());
    }
    if (lhs.isSignedInteger())
        return signedIntegerEqualsDouble(lhs.asSignedInteger(), rhs.asNumber());
    return unsignedIntegerEqualsDouble(lhs.asUnsignedInteger(), rhs.asNumber());
}

bool isValidUtf8(std::string_view text) noexcept
{
    std::size_t index = 0U;
    while (index < text.size())
    {
        const unsigned char lead = static_cast<unsigned char>(text[index]);
        if (lead <= 0x7FU)
        {
            ++index;
            continue;
        }

        std::size_t continuationCount = 0U;
        std::uint32_t codePoint = 0U;
        std::uint32_t minimum = 0U;
        if (lead >= 0xC2U && lead <= 0xDFU)
        {
            continuationCount = 1U;
            codePoint = lead & 0x1FU;
            minimum = 0x80U;
        }
        else if (lead >= 0xE0U && lead <= 0xEFU)
        {
            continuationCount = 2U;
            codePoint = lead & 0x0FU;
            minimum = 0x800U;
        }
        else if (lead >= 0xF0U && lead <= 0xF4U)
        {
            continuationCount = 3U;
            codePoint = lead & 0x07U;
            minimum = 0x10000U;
        }
        else
        {
            return false;
        }

        if (index + continuationCount >= text.size()) return false;
        for (std::size_t offset = 1U; offset <= continuationCount; ++offset)
        {
            const unsigned char continuation =
                static_cast<unsigned char>(text[index + offset]);
            if ((continuation & 0xC0U) != 0x80U) return false;
            codePoint = (codePoint << 6U) | (continuation & 0x3FU);
        }
        if (codePoint < minimum || codePoint > 0x10FFFFU ||
            (codePoint >= 0xD800U && codePoint <= 0xDFFFU))
        {
            return false;
        }
        index += continuationCount + 1U;
    }
    return true;
}

void dumpString(std::string_view value, std::string& output)
{
    static const char* hex = "0123456789abcdef";
    output.push_back('"');
    for (const unsigned char ch : value)
    {
        switch (ch)
        {
        case '"': output += "\\\""; break;
        case '\\': output += "\\\\"; break;
        case '\b': output += "\\b"; break;
        case '\f': output += "\\f"; break;
        case '\n': output += "\\n"; break;
        case '\r': output += "\\r"; break;
        case '\t': output += "\\t"; break;
        default:
            if (ch < 0x20U)
            {
                output += "\\u00";
                output.push_back(hex[(ch >> 4U) & 0x0FU]);
                output.push_back(hex[ch & 0x0FU]);
            }
            else
            {
                output.push_back(static_cast<char>(ch));
            }
            break;
        }
    }
    output.push_back('"');
}

void appendIndent(std::string& output, int count)
{
    if (count > 0)
    {
        output.append(static_cast<std::size_t>(count), ' ');
    }
}

void dumpValue(const pf_JsonValue& value, std::string& output, int indent, int depth)
{
    switch (value.type())
    {
    case pf_JsonValue::Type::Null:
        output += "null";
        break;
    case pf_JsonValue::Type::Boolean:
        output += value.asBoolean() ? "true" : "false";
        break;
    case pf_JsonValue::Type::SignedInteger:
        output += std::to_string(value.asSignedInteger());
        break;
    case pf_JsonValue::Type::UnsignedInteger:
        output += std::to_string(value.asUnsignedInteger());
        break;
    case pf_JsonValue::Type::Number:
    {
        const double number = value.asNumber();
        if (!std::isfinite(number))
        {
            throw std::runtime_error("JSON cannot serialize a non-finite number");
        }
        std::ostringstream stream;
        stream.imbue(std::locale::classic());
        stream << std::setprecision(std::numeric_limits<double>::max_digits10) << number;
        std::string text = stream.str();
        // Preserve the JSON-number nature of doubles that format as integers.
        if (text.find_first_of(".eE") == std::string::npos)
        {
            text += ".0";
        }
        output += text;
        break;
    }
    case pf_JsonValue::Type::String:
        dumpString(value.asString(), output);
        break;
    case pf_JsonValue::Type::Array:
    {
        const auto& array = value.asArray();
        output.push_back('[');
        if (!array.empty())
        {
            const bool pretty = indent >= 0;
            for (std::size_t index = 0; index < array.size(); ++index)
            {
                if (pretty)
                {
                    output.push_back('\n');
                    appendIndent(output, (depth + 1) * indent);
                }
                dumpValue(array[index], output, indent, depth + 1);
                if (index + 1U < array.size())
                {
                    output.push_back(',');
                }
            }
            if (pretty)
            {
                output.push_back('\n');
                appendIndent(output, depth * indent);
            }
        }
        output.push_back(']');
        break;
    }
    case pf_JsonValue::Type::Object:
    {
        const auto& object = value.asObject();
        output.push_back('{');
        if (!object.empty())
        {
            const bool pretty = indent >= 0;
            std::size_t index = 0;
            for (const auto& item : object)
            {
                if (pretty)
                {
                    output.push_back('\n');
                    appendIndent(output, (depth + 1) * indent);
                }
                dumpString(item.first, output);
                output += pretty ? ": " : ":";
                dumpValue(item.second, output, indent, depth + 1);
                if (++index < object.size())
                {
                    output.push_back(',');
                }
            }
            if (pretty)
            {
                output.push_back('\n');
                appendIndent(output, depth * indent);
            }
        }
        output.push_back('}');
        break;
    }
    }
}

class Parser
{
public:
    Parser(std::string_view input, const pf_JsonParseOptions& options)
        : m_Input(input), m_Options(options)
    {
    }

    pf_Status run(pf_JsonValue& output)
    {
        if (m_Input.size() > m_Options.maxInputBytes)
        {
            return fail(
                pf_ErrorCodes::InvalidData,
                "JSON input exceeds the configured size limit.");
        }
        if (!isValidUtf8(m_Input))
        {
            return fail(
                pf_ErrorCodes::ParseFailed,
                "JSON input is not valid UTF-8.");
        }

        skipWhitespace();
        if (eof())
        {
            return fail(pf_ErrorCodes::ParseFailed, "JSON input is empty.");
        }

        pf_Status status = parseValue(output, 0U);
        if (!status)
        {
            return status;
        }

        skipWhitespace();
        if (!eof())
        {
            return fail(
                pf_ErrorCodes::ParseFailed,
                "Unexpected characters follow the top-level JSON value.");
        }
        return pf_Status::success();
    }

private:
    std::string_view m_Input;
    const pf_JsonParseOptions& m_Options;
    std::size_t m_Position = 0U;
    std::size_t m_Line = 1U;
    std::size_t m_Column = 1U;
    std::size_t m_ContainerEntries = 0U;

    bool eof() const noexcept
    {
        return m_Position >= m_Input.size();
    }

    char current() const noexcept
    {
        return eof() ? '\0' : m_Input[m_Position];
    }

    char advance() noexcept
    {
        if (eof())
        {
            return '\0';
        }
        const char ch = m_Input[m_Position++];
        if (ch == '\n')
        {
            ++m_Line;
            m_Column = 1U;
        }
        else
        {
            ++m_Column;
        }
        return ch;
    }

    void skipWhitespace() noexcept
    {
        while (!eof() && isJsonWhitespace(current()))
        {
            advance();
        }
    }

    pf_Status fail(const char* code, std::string message) const
    {
        pf_ErrorContext context;
        context.details["offset"] = std::to_string(m_Position);
        context.details["line"] = std::to_string(m_Line);
        context.details["column"] = std::to_string(m_Column);
        return pf_Status::failure(makeError(
            pf_ErrorCategory::Data,
            code,
            std::move(message),
            std::move(context)));
    }

    bool consume(char expected) noexcept
    {
        if (!eof() && current() == expected)
        {
            advance();
            return true;
        }
        return false;
    }

    pf_Status parseValue(pf_JsonValue& output, std::size_t depth)
    {
        if (depth > m_Options.maxDepth)
        {
            return fail(
                pf_ErrorCodes::InvalidData,
                "JSON nesting exceeds the configured depth limit.");
        }
        if (eof())
        {
            return fail(pf_ErrorCodes::ParseFailed, "A JSON value was expected.");
        }

        switch (current())
        {
        case 'n': return parseLiteral("null", pf_JsonValue(), output);
        case 't': return parseLiteral("true", pf_JsonValue(true), output);
        case 'f': return parseLiteral("false", pf_JsonValue(false), output);
        case '"':
        {
            std::string value;
            pf_Status status = parseString(value);
            if (status)
            {
                output = pf_JsonValue(std::move(value));
            }
            return status;
        }
        case '[': return parseArray(output, depth + 1U);
        case '{': return parseObject(output, depth + 1U);
        default:
            if (current() == '-' || (current() >= '0' && current() <= '9'))
            {
                return parseNumber(output);
            }
            return fail(
                pf_ErrorCodes::ParseFailed,
                "Invalid character at the start of a JSON value.");
        }
    }

    pf_Status parseLiteral(
        std::string_view literal,
        pf_JsonValue value,
        pf_JsonValue& output)
    {
        if (m_Input.size() - m_Position < literal.size() ||
            m_Input.substr(m_Position, literal.size()) != literal)
        {
            return fail(
                pf_ErrorCodes::ParseFailed,
                "Invalid JSON literal.");
        }
        for (std::size_t index = 0; index < literal.size(); ++index)
        {
            advance();
        }
        output = std::move(value);
        return pf_Status::success();
    }

    static int hexDigit(char ch) noexcept
    {
        if (ch >= '0' && ch <= '9') return ch - '0';
        if (ch >= 'a' && ch <= 'f') return 10 + (ch - 'a');
        if (ch >= 'A' && ch <= 'F') return 10 + (ch - 'A');
        return -1;
    }

    pf_Status parseHexQuad(std::uint32_t& value)
    {
        value = 0U;
        for (int index = 0; index < 4; ++index)
        {
            if (eof())
            {
                return fail(
                    pf_ErrorCodes::ParseFailed,
                    "An incomplete Unicode escape was found in a JSON string.");
            }
            const int digit = hexDigit(current());
            if (digit < 0)
            {
                return fail(
                    pf_ErrorCodes::ParseFailed,
                    "A Unicode escape contains a non-hexadecimal character.");
            }
            value = (value << 4U) | static_cast<std::uint32_t>(digit);
            advance();
        }
        return pf_Status::success();
    }

    pf_Status parseString(std::string& output)
    {
        if (!consume('"'))
        {
            return fail(pf_ErrorCodes::ParseFailed, "A JSON string was expected.");
        }

        output.clear();
        while (!eof())
        {
            const unsigned char ch = static_cast<unsigned char>(advance());
            if (ch == '"')
            {
                return pf_Status::success();
            }
            if (ch == '\\')
            {
                if (eof())
                {
                    return fail(
                        pf_ErrorCodes::ParseFailed,
                        "A JSON string ends with an incomplete escape sequence.");
                }
                const char escape = advance();
                switch (escape)
                {
                case '"': output.push_back('"'); break;
                case '\\': output.push_back('\\'); break;
                case '/': output.push_back('/'); break;
                case 'b': output.push_back('\b'); break;
                case 'f': output.push_back('\f'); break;
                case 'n': output.push_back('\n'); break;
                case 'r': output.push_back('\r'); break;
                case 't': output.push_back('\t'); break;
                case 'u':
                {
                    std::uint32_t codePoint = 0U;
                    pf_Status status = parseHexQuad(codePoint);
                    if (!status)
                    {
                        return status;
                    }
                    if (codePoint >= 0xD800U && codePoint <= 0xDBFFU)
                    {
                        if (eof() || current() != '\\')
                        {
                            return fail(
                                pf_ErrorCodes::ParseFailed,
                                "A high Unicode surrogate is not followed by a low surrogate.");
                        }
                        advance();
                        if (eof() || current() != 'u')
                        {
                            return fail(
                                pf_ErrorCodes::ParseFailed,
                                "A high Unicode surrogate is not followed by a Unicode escape.");
                        }
                        advance();
                        std::uint32_t low = 0U;
                        status = parseHexQuad(low);
                        if (!status)
                        {
                            return status;
                        }
                        if (low < 0xDC00U || low > 0xDFFFU)
                        {
                            return fail(
                                pf_ErrorCodes::ParseFailed,
                                "A high Unicode surrogate is followed by an invalid low surrogate.");
                        }
                        codePoint = 0x10000U +
                            ((codePoint - 0xD800U) << 10U) +
                            (low - 0xDC00U);
                    }
                    else if (codePoint >= 0xDC00U && codePoint <= 0xDFFFU)
                    {
                        return fail(
                            pf_ErrorCodes::ParseFailed,
                            "A lone low Unicode surrogate was found in a JSON string.");
                    }
                    appendUtf8(codePoint, output);
                    break;
                }
                default:
                    return fail(
                        pf_ErrorCodes::ParseFailed,
                        "A JSON string contains an invalid escape sequence.");
                }
            }
            else
            {
                if (ch < 0x20U)
                {
                    return fail(
                        pf_ErrorCodes::ParseFailed,
                        "A JSON string contains an unescaped control character.");
                }
                output.push_back(static_cast<char>(ch));
            }
        }
        return fail(
            pf_ErrorCodes::ParseFailed,
            "A JSON string is missing its closing quotation mark.");
    }

    pf_Status countEntry()
    {
        ++m_ContainerEntries;
        if (m_ContainerEntries > m_Options.maxContainerEntries)
        {
            return fail(
                pf_ErrorCodes::InvalidData,
                "JSON container entries exceed the configured limit.");
        }
        return pf_Status::success();
    }

    pf_Status parseArray(pf_JsonValue& output, std::size_t depth)
    {
        consume('[');
        skipWhitespace();
        pf_JsonValue::Array array;
        if (consume(']'))
        {
            output = pf_JsonValue(std::move(array));
            return pf_Status::success();
        }

        while (true)
        {
            pf_Status countStatus = countEntry();
            if (!countStatus)
            {
                return countStatus;
            }
            pf_JsonValue item;
            pf_Status status = parseValue(item, depth);
            if (!status)
            {
                return status;
            }
            array.push_back(std::move(item));
            skipWhitespace();
            if (consume(']'))
            {
                output = pf_JsonValue(std::move(array));
                return pf_Status::success();
            }
            if (!consume(','))
            {
                return fail(
                    pf_ErrorCodes::ParseFailed,
                    "A JSON array requires a comma or closing bracket.");
            }
            skipWhitespace();
            if (!eof() && current() == ']')
            {
                return fail(
                    pf_ErrorCodes::ParseFailed,
                    "Trailing commas are not permitted in JSON arrays.");
            }
        }
    }

    pf_Status parseObject(pf_JsonValue& output, std::size_t depth)
    {
        consume('{');
        skipWhitespace();
        pf_JsonValue::Object object;
        if (consume('}'))
        {
            output = pf_JsonValue(std::move(object));
            return pf_Status::success();
        }

        while (true)
        {
            pf_Status countStatus = countEntry();
            if (!countStatus)
            {
                return countStatus;
            }
            if (current() != '"')
            {
                return fail(
                    pf_ErrorCodes::ParseFailed,
                    "A JSON object member name must be a string.");
            }
            std::string key;
            pf_Status status = parseString(key);
            if (!status)
            {
                return status;
            }
            skipWhitespace();
            if (!consume(':'))
            {
                return fail(
                    pf_ErrorCodes::ParseFailed,
                    "A JSON object member requires a colon after its name.");
            }
            skipWhitespace();
            pf_JsonValue value;
            status = parseValue(value, depth);
            if (!status)
            {
                return status;
            }
            const auto existing = object.find(key);
            if (existing != object.end())
            {
                if (m_Options.rejectDuplicateObjectKeys)
                {
                    return fail(
                        pf_ErrorCodes::DuplicateData,
                        "A JSON object contains the duplicate member name '" + key + "'.");
                }
                existing->second = std::move(value);
            }
            else
            {
                object.emplace(std::move(key), std::move(value));
            }
            skipWhitespace();
            if (consume('}'))
            {
                output = pf_JsonValue(std::move(object));
                return pf_Status::success();
            }
            if (!consume(','))
            {
                return fail(
                    pf_ErrorCodes::ParseFailed,
                    "A JSON object requires a comma or closing brace.");
            }
            skipWhitespace();
            if (!eof() && current() == '}')
            {
                return fail(
                    pf_ErrorCodes::ParseFailed,
                    "Trailing commas are not permitted in JSON objects.");
            }
        }
    }

    pf_Status parseNumber(pf_JsonValue& output)
    {
        const std::size_t start = m_Position;
        bool negative = consume('-');
        if (eof())
        {
            return fail(pf_ErrorCodes::ParseFailed, "A JSON number is incomplete.");
        }

        if (current() == '0')
        {
            advance();
            if (!eof() && current() >= '0' && current() <= '9')
            {
                return fail(
                    pf_ErrorCodes::ParseFailed,
                    "Leading zeroes are not permitted in JSON numbers.");
            }
        }
        else if (current() >= '1' && current() <= '9')
        {
            do
            {
                advance();
            }
            while (!eof() && current() >= '0' && current() <= '9');
        }
        else
        {
            return fail(
                pf_ErrorCodes::ParseFailed,
                "A JSON number requires an integer component.");
        }

        bool floatingPoint = false;
        if (!eof() && current() == '.')
        {
            floatingPoint = true;
            advance();
            if (eof() || current() < '0' || current() > '9')
            {
                return fail(
                    pf_ErrorCodes::ParseFailed,
                    "A JSON fractional component requires at least one digit.");
            }
            while (!eof() && current() >= '0' && current() <= '9')
            {
                advance();
            }
        }

        if (!eof() && (current() == 'e' || current() == 'E'))
        {
            floatingPoint = true;
            advance();
            if (!eof() && (current() == '+' || current() == '-'))
            {
                advance();
            }
            if (eof() || current() < '0' || current() > '9')
            {
                return fail(
                    pf_ErrorCodes::ParseFailed,
                    "A JSON exponent requires at least one digit.");
            }
            while (!eof() && current() >= '0' && current() <= '9')
            {
                advance();
            }
        }

        const std::string token(m_Input.substr(start, m_Position - start));
        errno = 0;
        char* end = nullptr;
        if (floatingPoint)
        {
            // JSON always uses '.' as its decimal separator.  Parse with the
            // classic locale so a host process that changed the C/C++ locale
            // cannot alter the schema contract.
            std::istringstream stream(token);
            stream.imbue(std::locale::classic());
            stream >> std::noskipws;
            double value = 0.0;
            stream >> value;
            if (!stream || !stream.eof() || !std::isfinite(value))
            {
                return fail(
                    pf_ErrorCodes::InvalidData,
                    "A JSON number is outside the supported finite range.");
            }
            output = pf_JsonValue(value);
            return pf_Status::success();
        }

        if (negative)
        {
            const long long value = std::strtoll(token.c_str(), &end, 10);
            if (errno == ERANGE || !end || *end != '\0')
            {
                return fail(
                    pf_ErrorCodes::InvalidData,
                    "A JSON integer is outside the signed 64-bit range.");
            }
            output = pf_JsonValue(static_cast<std::int64_t>(value));
        }
        else
        {
            const unsigned long long value = std::strtoull(token.c_str(), &end, 10);
            if (errno == ERANGE || !end || *end != '\0')
            {
                return fail(
                    pf_ErrorCodes::InvalidData,
                    "A JSON integer is outside the unsigned 64-bit range.");
            }
            output = pf_JsonValue(static_cast<std::uint64_t>(value));
        }
        return pf_Status::success();
    }
};

struct PointerParent
{
    pf_JsonValue* parent = nullptr;
    std::string token;
};

pf_Status invalidPointer(std::string message, std::string pointer = {})
{
    pf_ErrorContext context;
    if (!pointer.empty())
    {
        context.details["pointer"] = std::move(pointer);
    }
    return pf_Status::failure(makeError(
        pf_ErrorCategory::Validation,
        pf_ErrorCodes::InvalidArgument,
        std::move(message),
        std::move(context)));
}

bool parseArrayIndex(const std::string& token, std::size_t& index, bool allowAppend)
{
    if (allowAppend && token == "-")
    {
        index = std::numeric_limits<std::size_t>::max();
        return true;
    }
    if (token.empty() || (token.size() > 1U && token.front() == '0'))
    {
        return false;
    }
    std::size_t value = 0U;
    for (const char ch : token)
    {
        if (ch < '0' || ch > '9')
        {
            return false;
        }
        const std::size_t digit = static_cast<std::size_t>(ch - '0');
        if (value > (std::numeric_limits<std::size_t>::max() - digit) / 10U)
        {
            return false;
        }
        value = value * 10U + digit;
    }
    index = value;
    return true;
}

pf_Status resolveParent(
    pf_JsonValue& root,
    std::string_view pointer,
    PointerParent& result)
{
    std::vector<std::string> tokens;
    pf_Status status = pf_Json::decodePointer(pointer, tokens);
    if (!status)
    {
        return status;
    }
    if (tokens.empty())
    {
        result.parent = nullptr;
        result.token.clear();
        return pf_Status::success();
    }

    pf_JsonValue* currentValue = &root;
    for (std::size_t position = 0; position + 1U < tokens.size(); ++position)
    {
        const std::string& token = tokens[position];
        if (currentValue->isObject())
        {
            currentValue = currentValue->find(token);
            if (!currentValue)
            {
                return invalidPointer(
                    "A JSON Pointer parent object member does not exist.",
                    std::string(pointer));
            }
        }
        else if (currentValue->isArray())
        {
            std::size_t index = 0U;
            if (!parseArrayIndex(token, index, false) ||
                index >= currentValue->asArray().size())
            {
                return invalidPointer(
                    "A JSON Pointer parent array index is invalid or out of range.",
                    std::string(pointer));
            }
            currentValue = &currentValue->asArray()[index];
        }
        else
        {
            return invalidPointer(
                "A JSON Pointer traverses through a scalar value.",
                std::string(pointer));
        }
    }
    result.parent = currentValue;
    result.token = tokens.back();
    return pf_Status::success();
}

pf_Status patchAdd(pf_JsonValue& root, const std::string& pointer, pf_JsonValue value)
{
    PointerParent location;
    pf_Status status = resolveParent(root, pointer, location);
    if (!status)
    {
        return status;
    }
    if (!location.parent)
    {
        root = std::move(value);
        return pf_Status::success();
    }
    if (location.parent->isObject())
    {
        location.parent->asObject()[location.token] = std::move(value);
        return pf_Status::success();
    }
    if (location.parent->isArray())
    {
        std::size_t index = 0U;
        if (!parseArrayIndex(location.token, index, true))
        {
            return invalidPointer(
                "The JSON Patch add operation uses an invalid array index.",
                pointer);
        }
        auto& array = location.parent->asArray();
        if (location.token == "-")
        {
            array.push_back(std::move(value));
            return pf_Status::success();
        }
        if (index > array.size())
        {
            return invalidPointer(
                "The JSON Patch add array index is greater than the array size.",
                pointer);
        }
        array.insert(array.begin() + static_cast<std::ptrdiff_t>(index), std::move(value));
        return pf_Status::success();
    }
    return invalidPointer(
        "The JSON Patch add operation targets a scalar parent.",
        pointer);
}

pf_Status patchRemove(pf_JsonValue& root, const std::string& pointer, pf_JsonValue* removed)
{
    PointerParent location;
    pf_Status status = resolveParent(root, pointer, location);
    if (!status)
    {
        return status;
    }
    if (!location.parent)
    {
        if (removed)
        {
            *removed = root;
        }
        root = pf_JsonValue();
        return pf_Status::success();
    }
    if (location.parent->isObject())
    {
        auto& object = location.parent->asObject();
        const auto iterator = object.find(location.token);
        if (iterator == object.end())
        {
            return invalidPointer(
                "The JSON Patch remove target does not exist.",
                pointer);
        }
        if (removed)
        {
            *removed = iterator->second;
        }
        object.erase(iterator);
        return pf_Status::success();
    }
    if (location.parent->isArray())
    {
        std::size_t index = 0U;
        auto& array = location.parent->asArray();
        if (!parseArrayIndex(location.token, index, false) || index >= array.size())
        {
            return invalidPointer(
                "The JSON Patch remove array index is invalid or out of range.",
                pointer);
        }
        if (removed)
        {
            *removed = array[index];
        }
        array.erase(array.begin() + static_cast<std::ptrdiff_t>(index));
        return pf_Status::success();
    }
    return invalidPointer(
        "The JSON Patch remove operation targets a scalar parent.",
        pointer);
}

pf_Status patchReplace(pf_JsonValue& root, const std::string& pointer, pf_JsonValue value)
{
    if (pointer.empty())
    {
        root = std::move(value);
        return pf_Status::success();
    }
    if (!root.findPointer(pointer))
    {
        return invalidPointer(
            "The JSON Patch replace target does not exist.",
            pointer);
    }
    pf_Status status = patchRemove(root, pointer, nullptr);
    if (!status)
    {
        return status;
    }
    return patchAdd(root, pointer, std::move(value));
}

bool isPointerDescendant(const std::string& ancestor, const std::string& candidate)
{
    if (ancestor.empty())
    {
        return !candidate.empty();
    }
    return candidate.size() > ancestor.size() &&
           candidate.compare(0U, ancestor.size(), ancestor) == 0 &&
           candidate[ancestor.size()] == '/';
}

std::string requireStringMember(
    const pf_JsonValue::Object& object,
    const std::string& member,
    bool& ok)
{
    const auto iterator = object.find(member);
    if (iterator == object.end() || !iterator->second.isString())
    {
        ok = false;
        return {};
    }
    return iterator->second.asString();
}

pf_Status patchFailure(std::size_t operationIndex, std::string message)
{
    pf_ErrorContext context;
    context.details["operation_index"] = std::to_string(operationIndex);
    return pf_Status::failure(makeError(
        pf_ErrorCategory::Validation,
        pf_ErrorCodes::InvalidData,
        std::move(message),
        std::move(context)));
}

void mergePatchRecursive(
    pf_JsonValue& target,
    const pf_JsonValue& patch,
    const std::string& pointer,
    std::vector<std::string>* changedPointers)
{
    if (!patch.isObject())
    {
        if (target != patch)
        {
            target = patch;
            if (changedPointers)
            {
                changedPointers->push_back(pointer);
            }
        }
        return;
    }

    if (!target.isObject())
    {
        target = pf_JsonValue::object();
        if (changedPointers)
        {
            changedPointers->push_back(pointer);
        }
    }
    auto& targetObject = target.asObject();
    for (const auto& item : patch.asObject())
    {
        const std::string childPointer = pointerJoin(pointer, item.first);
        if (item.second.isNull())
        {
            const auto iterator = targetObject.find(item.first);
            if (iterator != targetObject.end())
            {
                targetObject.erase(iterator);
                if (changedPointers)
                {
                    changedPointers->push_back(childPointer);
                }
            }
        }
        else
        {
            auto iterator = targetObject.find(item.first);
            if (iterator == targetObject.end())
            {
                // a member the target lacks is the patch merged into nothing (RFC 7396): a null inside it
                // removes, so none is kept
                pf_JsonValue added;
                mergePatchRecursive(added, item.second, childPointer, nullptr);
                targetObject.emplace(item.first, std::move(added));
                if (changedPointers)
                {
                    changedPointers->push_back(childPointer);
                }
            }
            else
            {
                mergePatchRecursive(iterator->second, item.second, childPointer, changedPointers);
            }
        }
    }
}

} // namespace

pf_JsonValue::pf_JsonValue() noexcept
    : m_Value(std::monostate{})
{
}

pf_JsonValue::pf_JsonValue(std::nullptr_t) noexcept
    : m_Value(std::monostate{})
{
}

pf_JsonValue::pf_JsonValue(bool value) noexcept
    : m_Value(value)
{
}

pf_JsonValue::pf_JsonValue(std::int64_t value) noexcept
    : m_Value(value)
{
}

pf_JsonValue::pf_JsonValue(std::uint64_t value) noexcept
    : m_Value(value)
{
}

pf_JsonValue::pf_JsonValue(int value) noexcept
    : m_Value(static_cast<std::int64_t>(value))
{
}

pf_JsonValue::pf_JsonValue(unsigned int value) noexcept
    : m_Value(static_cast<std::uint64_t>(value))
{
}

pf_JsonValue::pf_JsonValue(double value) noexcept
    : m_Value(value)
{
}

pf_JsonValue::pf_JsonValue(const char* value)
    : m_Value(std::string(value ? value : ""))
{
}

pf_JsonValue::pf_JsonValue(std::string value)
    : m_Value(std::move(value))
{
}

pf_JsonValue::pf_JsonValue(Array value)
    : m_Value(std::move(value))
{
}

pf_JsonValue::pf_JsonValue(Object value)
    : m_Value(std::move(value))
{
}

pf_JsonValue pf_JsonValue::array()
{
    return pf_JsonValue(Array{});
}

pf_JsonValue pf_JsonValue::object()
{
    return pf_JsonValue(Object{});
}

pf_JsonValue::Type pf_JsonValue::type() const noexcept
{
    switch (m_Value.index())
    {
    case 0U: return Type::Null;
    case 1U: return Type::Boolean;
    case 2U: return Type::SignedInteger;
    case 3U: return Type::UnsignedInteger;
    case 4U: return Type::Number;
    case 5U: return Type::String;
    case 6U: return Type::Array;
    default: return Type::Object;
    }
}

const char* pf_JsonValue::typeName() const noexcept
{
    switch (type())
    {
    case Type::Null: return "null";
    case Type::Boolean: return "boolean";
    case Type::SignedInteger: return "signed integer";
    case Type::UnsignedInteger: return "unsigned integer";
    case Type::Number: return "number";
    case Type::String: return "string";
    case Type::Array: return "array";
    case Type::Object: return "object";
    }
    return "unknown";
}

bool pf_JsonValue::isNull() const noexcept { return std::holds_alternative<std::monostate>(m_Value); }
bool pf_JsonValue::isBoolean() const noexcept { return std::holds_alternative<bool>(m_Value); }
bool pf_JsonValue::isSignedInteger() const noexcept { return std::holds_alternative<std::int64_t>(m_Value); }
bool pf_JsonValue::isUnsignedInteger() const noexcept { return std::holds_alternative<std::uint64_t>(m_Value); }
bool pf_JsonValue::isInteger() const noexcept { return isSignedInteger() || isUnsignedInteger(); }
bool pf_JsonValue::isNumber() const noexcept { return isInteger() || std::holds_alternative<double>(m_Value); }
bool pf_JsonValue::isString() const noexcept { return std::holds_alternative<std::string>(m_Value); }
bool pf_JsonValue::isArray() const noexcept { return std::holds_alternative<Array>(m_Value); }
bool pf_JsonValue::isObject() const noexcept { return std::holds_alternative<Object>(m_Value); }

bool& pf_JsonValue::asBoolean() { return std::get<bool>(m_Value); }
const bool& pf_JsonValue::asBoolean() const { return std::get<bool>(m_Value); }
std::int64_t& pf_JsonValue::asSignedInteger() { return std::get<std::int64_t>(m_Value); }
const std::int64_t& pf_JsonValue::asSignedInteger() const { return std::get<std::int64_t>(m_Value); }
std::uint64_t& pf_JsonValue::asUnsignedInteger() { return std::get<std::uint64_t>(m_Value); }
const std::uint64_t& pf_JsonValue::asUnsignedInteger() const { return std::get<std::uint64_t>(m_Value); }
double& pf_JsonValue::asNumber() { return std::get<double>(m_Value); }
const double& pf_JsonValue::asNumber() const { return std::get<double>(m_Value); }
std::string& pf_JsonValue::asString() { return std::get<std::string>(m_Value); }
const std::string& pf_JsonValue::asString() const { return std::get<std::string>(m_Value); }
pf_JsonValue::Array& pf_JsonValue::asArray() { return std::get<Array>(m_Value); }
const pf_JsonValue::Array& pf_JsonValue::asArray() const { return std::get<Array>(m_Value); }
pf_JsonValue::Object& pf_JsonValue::asObject() { return std::get<Object>(m_Value); }
const pf_JsonValue::Object& pf_JsonValue::asObject() const { return std::get<Object>(m_Value); }

bool pf_JsonValue::tryGetBoolean(bool& value) const noexcept
{
    if (!isBoolean()) return false;
    value = asBoolean();
    return true;
}

bool pf_JsonValue::tryGetInt64(std::int64_t& value) const noexcept
{
    if (isSignedInteger())
    {
        value = asSignedInteger();
        return true;
    }
    if (isUnsignedInteger() &&
        asUnsignedInteger() <= static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))
    {
        value = static_cast<std::int64_t>(asUnsignedInteger());
        return true;
    }
    return false;
}

bool pf_JsonValue::tryGetUInt64(std::uint64_t& value) const noexcept
{
    if (isUnsignedInteger())
    {
        value = asUnsignedInteger();
        return true;
    }
    if (isSignedInteger() && asSignedInteger() >= 0)
    {
        value = static_cast<std::uint64_t>(asSignedInteger());
        return true;
    }
    return false;
}

bool pf_JsonValue::tryGetDouble(double& value) const noexcept
{
    if (std::holds_alternative<double>(m_Value))
    {
        value = asNumber();
        return true;
    }
    if (isSignedInteger())
    {
        value = static_cast<double>(asSignedInteger());
        return true;
    }
    if (isUnsignedInteger())
    {
        value = static_cast<double>(asUnsignedInteger());
        return true;
    }
    return false;
}

bool pf_JsonValue::tryGetString(std::string& value) const
{
    if (!isString()) return false;
    value = asString();
    return true;
}

std::size_t pf_JsonValue::size() const noexcept
{
    if (isArray()) return asArray().size();
    if (isObject()) return asObject().size();
    if (isString()) return asString().size();
    return 0U;
}

bool pf_JsonValue::empty() const noexcept
{
    return size() == 0U;
}

pf_JsonValue* pf_JsonValue::find(const std::string& key) noexcept
{
    if (!isObject()) return nullptr;
    auto& object = asObject();
    const auto iterator = object.find(key);
    return iterator == object.end() ? nullptr : &iterator->second;
}

const pf_JsonValue* pf_JsonValue::find(const std::string& key) const noexcept
{
    if (!isObject()) return nullptr;
    const auto& object = asObject();
    const auto iterator = object.find(key);
    return iterator == object.end() ? nullptr : &iterator->second;
}

pf_JsonValue& pf_JsonValue::operator[](const std::string& key)
{
    if (!isObject())
    {
        m_Value = Object{};
    }
    return asObject()[key];
}

const pf_JsonValue& pf_JsonValue::at(const std::string& key) const { return asObject().at(key); }
pf_JsonValue& pf_JsonValue::at(const std::string& key) { return asObject().at(key); }
const pf_JsonValue& pf_JsonValue::at(std::size_t index) const { return asArray().at(index); }
pf_JsonValue& pf_JsonValue::at(std::size_t index) { return asArray().at(index); }

const pf_JsonValue* pf_JsonValue::findPointer(std::string_view pointer) const noexcept
{
    std::vector<std::string> tokens;
    if (!pf_Json::decodePointer(pointer, tokens))
    {
        return nullptr;
    }
    const pf_JsonValue* currentValue = this;
    for (const auto& token : tokens)
    {
        if (currentValue->isObject())
        {
            currentValue = currentValue->find(token);
            if (!currentValue) return nullptr;
        }
        else if (currentValue->isArray())
        {
            std::size_t index = 0U;
            if (!parseArrayIndex(token, index, false) || index >= currentValue->asArray().size())
            {
                return nullptr;
            }
            currentValue = &currentValue->asArray()[index];
        }
        else
        {
            return nullptr;
        }
    }
    return currentValue;
}

pf_JsonValue* pf_JsonValue::findPointer(std::string_view pointer) noexcept
{
    return const_cast<pf_JsonValue*>(
        static_cast<const pf_JsonValue*>(this)->findPointer(pointer));
}

std::string pf_JsonValue::dump(int indent) const
{
    std::string output;
    output.reserve(256U);
    dumpValue(*this, output, indent, 0);
    return output;
}

bool operator==(const pf_JsonValue& lhs, const pf_JsonValue& rhs) noexcept
{
    if (lhs.isNumber() && rhs.isNumber())
    {
        return numericEqual(lhs, rhs);
    }
    if (lhs.type() != rhs.type())
    {
        return false;
    }
    switch (lhs.type())
    {
    case pf_JsonValue::Type::Null: return true;
    case pf_JsonValue::Type::Boolean: return lhs.asBoolean() == rhs.asBoolean();
    case pf_JsonValue::Type::SignedInteger: return lhs.asSignedInteger() == rhs.asSignedInteger();
    case pf_JsonValue::Type::UnsignedInteger: return lhs.asUnsignedInteger() == rhs.asUnsignedInteger();
    case pf_JsonValue::Type::Number: return lhs.asNumber() == rhs.asNumber();
    case pf_JsonValue::Type::String: return lhs.asString() == rhs.asString();
    case pf_JsonValue::Type::Array: return lhs.asArray() == rhs.asArray();
    case pf_JsonValue::Type::Object: return lhs.asObject() == rhs.asObject();
    }
    return false;
}

pf_Status pf_Json::parse(
    std::string_view input,
    pf_JsonValue& output,
    const pf_JsonParseOptions& options)
{
    try
    {
        Parser parser(input, options);
        pf_JsonValue parsed;
        pf_Status status = parser.run(parsed);
        if (status)
        {
            output = std::move(parsed);
        }
        return status;
    }
    catch (const std::bad_alloc&)
    {
        return pf_Status::failure(makeError(
            pf_ErrorCategory::Data,
            pf_ErrorCodes::InvalidData,
            "Memory allocation failed while parsing JSON."));
    }
    catch (const std::exception& exception)
    {
        pf_ErrorContext context;
        context.native_detail = exception.what();
        return pf_Status::failure(makeError(
            pf_ErrorCategory::Data,
            pf_ErrorCodes::ParseFailed,
            "An unexpected exception occurred while parsing JSON.",
            std::move(context)));
    }
}

pf_Status pf_Json::readFile(
    const std::string& fileName,
    pf_JsonValue& output,
    const pf_JsonParseOptions& options)
{
    // opened without waiting and read only as a regular file within the limit: a FIFO, a device or a NUL-holding name
    // is refused before a byte is read
    std::string text;
    std::uint64_t size = 0U;
    const pf_InputFileOutcome read = pf_ReadBoundedInputFile(fileName, options.maxInputBytes, text, &size);
    if (read != pf_InputFileOutcome::Read)
    {
        pf_ErrorContext context;
        context.details["path"] = fileName;
        if (read == pf_InputFileOutcome::TooLarge)
        {
            context.details["size"] = std::to_string(size);
            return pf_Status::failure(makeError(
                pf_ErrorCategory::Validation,
                pf_ErrorCodes::InvalidData,
                "The JSON file exceeds the configured size limit.",
                std::move(context)));
        }
        if (read == pf_InputFileOutcome::ReadFailed)
        {
            return pf_Status::failure(makeError(
                pf_ErrorCategory::FileSystem,
                pf_ErrorCodes::FileReadFailed,
                "The JSON file could not be read completely.",
                std::move(context)));
        }
        return pf_Status::failure(makeError(
            pf_ErrorCategory::FileSystem,
            pf_ErrorCodes::FileOpenFailed,
            read == pf_InputFileOutcome::NotRegular ? "The JSON input must name a regular file."
                                                    : "The JSON file could not be opened.",
            std::move(context)));
    }
    pf_Status status = parse(text, output, options);
    if (!status && status.error())
    {
        pf_Error error = *status.error();
        error.context.details["path"] = fileName;
        return pf_Status::failure(std::move(error));
    }
    return status;
}

pf_Status pf_Json::writeFile(
    const std::string& fileName,
    const pf_JsonValue& value,
    bool overwrite,
    bool atomicWrite,
    int indent)
{
    if (fileName.empty() || fileName.find('\0') != std::string::npos)
    {
        return pf_Status::failure(makeError(
            pf_ErrorCategory::Validation,
            pf_ErrorCodes::InvalidArgument,
            "A non-empty JSON output file name without NUL bytes is required."));
    }
    if (!overwrite && fileExists(fileName))
    {
        pf_ErrorContext context;
        context.details["path"] = fileName;
        return pf_Status::failure(makeError(
            pf_ErrorCategory::FileSystem,
            pf_ErrorCodes::FileAlreadyExists,
            "The JSON output file already exists.",
            std::move(context)));
    }

    std::string text;
    try
    {
        text = value.dump(indent);
        text.push_back('\n');
    }
    catch (const std::exception& exception)
    {
        pf_ErrorContext context;
        context.native_detail = exception.what();
        context.details["path"] = fileName;
        return pf_Status::failure(makeError(
            pf_ErrorCategory::Data,
            pf_ErrorCodes::InvalidData,
            "The JSON value could not be serialized.",
            std::move(context)));
    }

    std::string destination = fileName;
    std::string temporary = destination;
    if (atomicWrite)
    {
        // THIS WRITE'S OWN SIBLING: the process, the thread and a count name
        // it, so two processes -- or two writes of one thread -- writing one
        // destination never open the same temporary file
        static std::atomic<unsigned long> writes(0UL);
        std::ostringstream suffix;
        suffix << ".tmp." << std::dec << static_cast<long>(::getpid()) << "." << std::hex
               << std::hash<std::thread::id>{}(std::this_thread::get_id()) << "." << ++writes;
        temporary += suffix.str();
    }
    const std::string& writePath = atomicWrite ? temporary : destination;

    {
        // the output is this write's own: created exclusively where it must not exist yet (an atomic write's temporary,
        // a file not to be overwritten), and complete only once written, flushed and closed without an error
        std::FILE* output = std::fopen(writePath.c_str(), atomicWrite || !overwrite ? "wbx" : "wb");
        if (output == nullptr)
        {
            pf_ErrorContext context;
            context.details["path"] = writePath;
            return pf_Status::failure(makeError(
                pf_ErrorCategory::FileSystem,
                pf_ErrorCodes::FileOpenFailed,
                "The JSON output file could not be opened.",
                std::move(context)));
        }
        const bool written = std::fwrite(text.data(), 1U, text.size(), output) == text.size();
        const bool flushed = std::fflush(output) == 0;
        const bool closed = std::fclose(output) == 0;
        if (!written || !flushed || !closed)
        {
            if (atomicWrite) std::remove(temporary.c_str());
            pf_ErrorContext context;
            context.details["path"] = writePath;
            return pf_Status::failure(makeError(
                pf_ErrorCategory::FileSystem,
                pf_ErrorCodes::FileWriteFailed,
                "The JSON output file could not be written completely.",
                std::move(context)));
        }
    }

    if (atomicWrite)
    {
#if defined(_WIN32)
        // The C runtime rename operation on Windows does not replace an
        // existing destination. Keep the unavoidable remove step scoped to
        // that platform; POSIX rename replaces atomically.
        if (overwrite)
        {
            std::remove(destination.c_str());
        }
#endif
        if (std::rename(temporary.c_str(), destination.c_str()) != 0)
        {
            const int nativeError = errno;
            std::remove(temporary.c_str());
            pf_ErrorContext context;
            context.details["path"] = destination;
            context.details["native_errno"] = std::to_string(nativeError);
            return pf_Status::failure(makeError(
                pf_ErrorCategory::FileSystem,
                pf_ErrorCodes::FileWriteFailed,
                "The atomic JSON output file could not be renamed into place.",
                std::move(context)));
        }
    }
    return pf_Status::success();
}

pf_Status pf_Json::decodePointer(
    std::string_view pointer,
    std::vector<std::string>& tokens)
{
    tokens.clear();
    if (pointer.empty())
    {
        return pf_Status::success();
    }
    if (pointer.front() != '/')
    {
        return invalidPointer("A JSON Pointer must be empty or begin with '/'.", std::string(pointer));
    }

    std::size_t start = 1U;
    while (start <= pointer.size())
    {
        const std::size_t slash = pointer.find('/', start);
        const std::size_t end = slash == std::string_view::npos ? pointer.size() : slash;
        std::string token;
        token.reserve(end - start);
        for (std::size_t index = start; index < end; ++index)
        {
            const char ch = pointer[index];
            if (ch != '~')
            {
                token.push_back(ch);
                continue;
            }
            if (index + 1U >= end)
            {
                return invalidPointer(
                    "A JSON Pointer contains an incomplete '~' escape.",
                    std::string(pointer));
            }
            const char escaped = pointer[++index];
            if (escaped == '0') token.push_back('~');
            else if (escaped == '1') token.push_back('/');
            else
            {
                return invalidPointer(
                    "A JSON Pointer contains an invalid '~' escape.",
                    std::string(pointer));
            }
        }
        tokens.push_back(std::move(token));
        if (slash == std::string_view::npos)
        {
            break;
        }
        start = slash + 1U;
    }
    return pf_Status::success();
}

std::string pf_Json::escapePointerToken(std::string_view token)
{
    std::string escaped;
    escaped.reserve(token.size());
    for (const char ch : token)
    {
        if (ch == '~') escaped += "~0";
        else if (ch == '/') escaped += "~1";
        else escaped.push_back(ch);
    }
    return escaped;
}

pf_Status pf_Json::applyPatch(
    pf_JsonValue& target,
    const pf_JsonValue& patch,
    std::vector<std::string>* changedPointers)
{
    if (!patch.isArray())
    {
        return pf_Status::failure(makeError(
            pf_ErrorCategory::Validation,
            pf_ErrorCodes::InvalidData,
            "A JSON Patch document must be an array."));
    }

    pf_JsonValue candidate = target;
    std::vector<std::string> localChanges;
    const auto& operations = patch.asArray();
    for (std::size_t index = 0; index < operations.size(); ++index)
    {
        if (!operations[index].isObject())
        {
            return patchFailure(index, "Each JSON Patch operation must be an object.");
        }
        const auto& object = operations[index].asObject();
        bool valid = true;
        const std::string operation = requireStringMember(object, "op", valid);
        const std::string path = requireStringMember(object, "path", valid);
        if (!valid)
        {
            return patchFailure(index, "A JSON Patch operation requires string 'op' and 'path' members.");
        }
        std::vector<std::string> pathTokens;
        pf_Status status = decodePointer(path, pathTokens);
        if (!status)
        {
            return patchFailure(index, "The JSON Patch operation contains an invalid path pointer.");
        }

        if (operation == "add" || operation == "replace" || operation == "test")
        {
            const auto valueIterator = object.find("value");
            if (valueIterator == object.end())
            {
                return patchFailure(index, "The JSON Patch operation requires a 'value' member.");
            }
            if (operation == "add")
            {
                status = patchAdd(candidate, path, valueIterator->second);
                if (status) localChanges.push_back(path);
            }
            else if (operation == "replace")
            {
                status = patchReplace(candidate, path, valueIterator->second);
                if (status) localChanges.push_back(path);
            }
            else
            {
                const pf_JsonValue* actual = candidate.findPointer(path);
                if (!actual || *actual != valueIterator->second)
                {
                    return patchFailure(index, "A JSON Patch test operation failed.");
                }
                status = pf_Status::success();
            }
        }
        else if (operation == "remove")
        {
            status = patchRemove(candidate, path, nullptr);
            if (status) localChanges.push_back(path);
        }
        else if (operation == "move" || operation == "copy")
        {
            bool fromValid = true;
            const std::string from = requireStringMember(object, "from", fromValid);
            if (!fromValid)
            {
                return patchFailure(index, "A JSON Patch move/copy operation requires a string 'from' member.");
            }
            if (operation == "move" && isPointerDescendant(from, path))
            {
                return patchFailure(index, "A JSON Patch move cannot move a value into its own descendant.");
            }
            const pf_JsonValue* source = candidate.findPointer(from);
            if (!source)
            {
                return patchFailure(index, "The JSON Patch move/copy source does not exist.");
            }
            pf_JsonValue value = *source;
            if (operation == "move")
            {
                status = patchRemove(candidate, from, nullptr);
                if (!status)
                {
                    return patchFailure(index, "The JSON Patch move source could not be removed.");
                }
                localChanges.push_back(from);
            }
            status = patchAdd(candidate, path, std::move(value));
            if (status) localChanges.push_back(path);
        }
        else
        {
            return patchFailure(index, "The JSON Patch operation name is unsupported.");
        }

        if (!status)
        {
            pf_Error error = status.error() ? *status.error() : makeError(
                pf_ErrorCategory::Validation,
                pf_ErrorCodes::InvalidData,
                "A JSON Patch operation failed.");
            error.context.details["operation_index"] = std::to_string(index);
            return pf_Status::failure(std::move(error));
        }
    }

    target = std::move(candidate);
    if (changedPointers)
    {
        *changedPointers = std::move(localChanges);
    }
    return pf_Status::success();
}

pf_Status pf_Json::applyMergePatch(
    pf_JsonValue& target,
    const pf_JsonValue& patch,
    std::vector<std::string>* changedPointers)
{
    try
    {
        pf_JsonValue candidate = target;
        std::vector<std::string> localChanges;
        mergePatchRecursive(candidate, patch, "", &localChanges);
        target = std::move(candidate);
        if (changedPointers)
        {
            *changedPointers = std::move(localChanges);
        }
        return pf_Status::success();
    }
    catch (const std::bad_alloc&)
    {
        return pf_Status::failure(makeError(
            pf_ErrorCategory::Data,
            pf_ErrorCodes::InvalidData,
            "Memory allocation failed while applying JSON Merge Patch."));
    }
}

std::string pf_Json::contentHash(const pf_JsonValue& value)
{
    return pf_Hash::sha256(value.dump(-1));
}
