//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
// Tests for pf_ServiceId_Manager.
//
// readServiceId() used to return unsigned long long and signal every failure
// with EXIT_FAILURE (1), which is indistinguishable from the Register
// service's legitimate ID of 1: a service that could not read its ID file
// would silently adopt the registry's identity; it returns bool and writes the
// parsed value through an out parameter, so the two cases cannot be confused.
// A CR is also tolerated, because the repository is edited across a
// WSL/Windows bridge that produces CRLF line endings.
//
// These tests assert the intended contract:
//
//   * true is returned only for a first line that is entirely decimal digits
//     and in range for unsigned long long.
//   * A trailing CR, space, or tab is stripped; a LEADING one is rejected,
//     because a non-digit at the front means a corrupt file far more often
//     than it means deliberate formatting.
//   * On any failure the out parameter is left exactly as the caller set it.

#include "pf_ServiceId_Manager.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

namespace
{

int g_checks = 0;
int g_failures = 0;

// A value no test file can produce, used to prove the out parameter is not
// touched on a failed read.
const unsigned long long kUntouched = 0xDEADBEEFDEADBEEFULL;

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

// Writes raw bytes so that CR/LF handling can be exercised exactly.
void writeRaw(const std::filesystem::path& path, const std::string& bytes)
{
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output << bytes;
}

void checkAccepted(
    pf_ServiceId_Manager& manager,
    const std::string& path,
    unsigned long long expected,
    const std::string& name)
{
    unsigned long long id = kUntouched;
    check(manager.readServiceId(path, id), name + " (returns true)");
    checkEqual(id, expected, name);
}

void checkRejected(
    pf_ServiceId_Manager& manager,
    const std::string& path,
    const std::string& name)
{
    unsigned long long id = kUntouched;
    check(!manager.readServiceId(path, id), name + " (returns false)");
    checkEqual(id, kUntouched, name + " (leaves idOut untouched)");
}

// Writes `bytes` to a scratch file and asserts the parse outcome.
void checkContent(
    pf_ServiceId_Manager& manager,
    const std::filesystem::path& root,
    const std::string& fileName,
    const std::string& bytes,
    bool expectAccepted,
    unsigned long long expected,
    const std::string& name)
{
    const std::string path = (root / fileName).string();
    writeRaw(path, bytes);
    if (expectAccepted)
    {
        checkAccepted(manager, path, expected, name);
    }
    else
    {
        checkRejected(manager, path, name);
    }
}

} // namespace

int main()
{
    namespace fs = std::filesystem;

    const fs::path root = fs::temp_directory_path() / "pf_serviceid_manager_tests";
    std::error_code cleanupError;
    fs::remove_all(root, cleanupError);
    fs::create_directories(root);

    pf_ServiceId_Manager manager;

    //----------------------------------------------------------------------
    // Round trip through setServiceId
    //----------------------------------------------------------------------
    {
        const std::string path = (root / "roundtrip.ini").string();
        manager.setServiceId(path, 1038ULL);
        check(fs::exists(path), "setServiceId creates the file");
        checkAccepted(manager, path, 1038ULL, "round trip 1038");
    }

    // The five real service IDs used by the demo constellation.
    {
        const unsigned long long ids[] = {1012ULL, 1025ULL, 1038ULL, 10058ULL, 10038ULL};
        for (unsigned long long id : ids)
        {
            const std::string path = (root / ("id_" + std::to_string(id) + ".ini")).string();
            manager.setServiceId(path, id);
            checkAccepted(manager, path, id, "round trip " + std::to_string(id));
        }
    }

    // setServiceId writes no trailing newline; a bare value at EOF still parses.
    {
        const std::string path = (root / "nonewline.ini").string();
        manager.setServiceId(path, 42ULL);
        std::ifstream input(path, std::ios::binary);
        const std::string contents((std::istreambuf_iterator<char>(input)),
                                   std::istreambuf_iterator<char>());
        checkEqual(contents, std::string("42"), "setServiceId writes no trailing newline");
        checkAccepted(manager, path, 42ULL, "value with no trailing newline");
    }

    //----------------------------------------------------------------------
    // Accepted line shapes
    //----------------------------------------------------------------------
    checkContent(manager, root, "plain.ini", "1038\n", true, 1038ULL,
                 "LF-terminated value");
    checkContent(manager, root, "crlf.ini", "1038\r\n", true, 1038ULL,
                 "CRLF line ending tolerated");
    checkContent(manager, root, "cr_only.ini", "999\r", true, 999ULL,
                 "bare CR with no LF tolerated");
    checkContent(manager, root, "trailing_pad.ini", "1038  \t\n", true, 1038ULL,
                 "trailing spaces and tabs stripped");
    checkContent(manager, root, "second_line.ini", "7\n9999\n", true, 7ULL,
                 "content after the first line ignored");
    checkContent(manager, root, "max.ini", "18446744073709551615\n", true,
                 18446744073709551615ULL, "ULLONG_MAX accepted");
    checkContent(manager, root, "register_id.ini", "1\n", true, 1ULL,
                 "register service ID 1 reads as a success");
    checkContent(manager, root, "leading_zeros.ini", "0001038\n", true, 1038ULL,
                 "leading zeros accepted");

    //----------------------------------------------------------------------
    // Rejected line shapes -- none of these may hand a caller a usable ID
    //----------------------------------------------------------------------
    checkContent(manager, root, "empty.ini", "", false, 0ULL,
                 "empty file rejected");
    checkContent(manager, root, "lf_only.ini", "\n", false, 0ULL,
                 "newline-only file rejected");
    checkContent(manager, root, "crlf_only.ini", "\r\n", false, 0ULL,
                 "CRLF-only file rejected");
    checkContent(manager, root, "alpha.ini", "abc\n", false, 0ULL,
                 "non-numeric content rejected");
    checkContent(manager, root, "trailing_alpha.ini", "1038x\n", false, 0ULL,
                 "digits followed by a letter rejected");
    checkContent(manager, root, "leading_space.ini", " 1038\n", false, 0ULL,
                 "leading space rejected");
    checkContent(manager, root, "padded_both.ini", "  1038  \n", false, 0ULL,
                 "leading space rejected even with trailing padding stripped");
    checkContent(manager, root, "negative.ini", "-1\n", false, 0ULL,
                 "negative value rejected");
    checkContent(manager, root, "plus.ini", "+1038\n", false, 0ULL,
                 "explicit plus sign rejected");
    checkContent(manager, root, "hex.ini", "0x40E\n", false, 0ULL,
                 "hexadecimal notation rejected");
    checkContent(manager, root, "inner_space.ini", "10 38\n", false, 0ULL,
                 "embedded space rejected");
    checkContent(manager, root, "overflow_by_one.ini", "18446744073709551616\n",
                 false, 0ULL, "ULLONG_MAX + 1 rejected (ERANGE)");
    checkContent(manager, root, "overflow_big.ini", "99999999999999999999999999\n",
                 false, 0ULL, "grossly out-of-range value rejected");

    {
        const std::string missing = (root / "does_not_exist.ini").string();
        checkRejected(manager, missing, "missing file rejected");
    }

    //----------------------------------------------------------------------
    // The old EXIT_FAILURE sentinel collided with the Register service's real
    // ID of 1. Failure and "the ID really is 1" must be distinguishable.
    //----------------------------------------------------------------------
    {
        const std::string good = (root / "register_id.ini").string();
        const std::string bad = (root / "no_such_file.ini").string();

        unsigned long long goodId = kUntouched;
        unsigned long long badId = kUntouched;
        const bool goodResult = manager.readServiceId(good, goodId);
        const bool badResult = manager.readServiceId(bad, badId);

        check(goodResult && !badResult,
              "success and failure are distinguishable by return value");
        checkEqual(goodId, 1ULL, "the legitimate ID 1 is still delivered");
        checkEqual(badId, kUntouched, "a failed read never delivers 1");
    }

    //----------------------------------------------------------------------
    // setServiceId against an unwritable path logs and returns without
    // throwing; the file must not appear.
    //----------------------------------------------------------------------
    {
        const std::string path = (root / "no_such_dir" / "x.ini").string();
        manager.setServiceId(path, 5ULL);
        check(!fs::exists(path), "setServiceId on an unwritable path creates nothing");
    }

    fs::remove_all(root, cleanupError);

    if (g_failures != 0)
    {
        std::cerr << "pf_ServiceId_Manager tests FAILED: " << g_failures
                  << " of " << g_checks << " checks\n";
        return 1;
    }
    std::cout << "pf_ServiceId_Manager tests passed (" << g_checks << " checks)\n";
    return 0;
}
