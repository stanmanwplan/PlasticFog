//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// Unit tests for pf_HarnessMarks.h -- the three harness marks the test harness
// reads in place of thirteen Debug_Output-only strings.
//
// WHY THIS TEST EXISTS. Thirteen strings the harness needs are written only
// under Debug_Output, so at Debug_Output 0 a harness reading them would time
// out at the app gate, read every participation count as zero and find no
// price vector for the farm lane -- while the run itself did everything
// right. The three marks here replace all thirteen, and the
// shell reads them through tests/e2e/marks.sh, pinned to this header by
// tests/tools/harness_marks_parity.sh.
//
// WHAT THIS PINS THAT A LANE CANNOT. A lane proves the marks are EMITTED. It
// cannot prove the bytes: field order, the mark being name + first key, and
// above all the FINGERPRINT -- that `fp` is the vector as printed at six
// significant digits (so the farm's "productive 5, repeats 1" survives the
// -2.84217e-14 noise of rounds 5 and 6), that `fpx` separates what `fp` ties,
// and that `%g` comes from snprintf rather than from whatever flag state a
// caller left on std::cout.
//
// This target links NOTHING: pf_HarnessMarks.h is std-types-only. Same shape as
// pf_RegistrationAck_Tests and pf_TerminalSettle_Tests.

#include "pf_HarnessMarks.h"

#include <cstdlib>
#include <iostream>
#include <sstream>
#include <string>

namespace
{

int g_Checks = 0;

void check(bool condition, const char* what)
{
    g_Checks++;
    if (!condition)
    {
        std::cout << "FAILED: " << what << "\n";
        std::exit(1);
    }
}

std::size_t occurrences(const std::string& text, const std::string& needle)
{
    if (needle.empty()) return 0U;

    std::size_t count = 0U;
    std::size_t at = text.find(needle);
    while (at != std::string::npos)
    {
        ++count;
        at = text.find(needle, at + needle.size());
    }
    return count;
}

// 1. THE EXACT RECORDS. Field order is constant and the separator is a single
//    space, because every consumer reads the line with a literal-string grep, an
//    unanchored sed or a python re.search, and a human reads it in a tail.
void testFormatsAreExact()
{
    check(pf_HarnessMarks::formatAppServicesRetrieved(4U) ==
            "PF_APP_SERVICES_RETRIEVED n=4",
        "formatAppServicesRetrieved() is name + n=<count>");

    check(pf_HarnessMarks::formatSubprobPublishBegin(1ULL, 1025ULL, 2ULL, 1031ULL, 7LL) ==
            "PF_SUBPROB_PUBLISH_BEGIN rmp_module=1 rmp_service=1025 "
            "subprob_module=2 subprob_service=1031 iter=7",
        "formatSubprobPublishBegin() carries the correlation quadruple then iter=");

    check(pf_HarnessMarks::formatPricePublishBegin(
            1031ULL, 7LL, 5U, "cbf29ce484222325", "af63dc4c8601ec8c") ==
            "PF_PRICE_PUBLISH_BEGIN service_id=1031 iter=7 n=5 "
            "fp=cbf29ce484222325 fpx=af63dc4c8601ec8c",
        "formatPricePublishBegin() is service_id, iter, n, fp, fpx in that order");
}

// 2. EACH MARK IS NAME + FIRST KEY. That is what makes a count honest: a future
//    PF_PRICE_PUBLISH_BEGIN_X cannot satisfy a count of PF_PRICE_PUBLISH_BEGIN,
//    because the constant carries the ' service_id=' that the longer name would
//    not be followed by.
void testEachMarkIsNamePlusFirstKey()
{
    const std::string app(pf_HarnessMarks::kAppServicesRetrievedMark);
    const std::string sub(pf_HarnessMarks::kSubprobPublishBeginMark);
    const std::string price(pf_HarnessMarks::kPricePublishBeginMark);

    check(app == "PF_APP_SERVICES_RETRIEVED n=", "the app mark is name + ' n='");
    check(sub == "PF_SUBPROB_PUBLISH_BEGIN rmp_module=", "the subprob mark is name + ' rmp_module='");
    check(price == "PF_PRICE_PUBLISH_BEGIN service_id=", "the price mark is name + ' service_id='");

    check(pf_HarnessMarks::formatAppServicesRetrieved(0U).compare(0U, app.size(), app) == 0,
        "the app record begins with the app mark");
    check(pf_HarnessMarks::formatSubprobPublishBegin(0ULL, 0ULL, 0ULL, 0ULL, 0LL)
            .compare(0U, sub.size(), sub) == 0,
        "the subprob record begins with the subprob mark");
    check(pf_HarnessMarks::formatPricePublishBegin(0ULL, 0LL, 0U, "0", "0")
            .compare(0U, price.size(), price) == 0,
        "the price record begins with the price mark");

    // The name alone, with a suffix in its place, is NOT the mark.
    check(std::string("PF_PRICE_PUBLISH_BEGIN_X service_id=1").find(price) == std::string::npos,
        "a longer name does not satisfy a count of the price mark");
}

// 3. FNV-1a-64, against the algorithm's published vectors. The empty string is
//    the offset basis, which is why an empty price vector has a perfectly good
//    identity rather than none.
void testFnv1a64MatchesTheKnownVectors()
{
    check(pf_HarnessMarks::fnv1a64("") == "cbf29ce484222325",
        "fnv1a64(\"\") is the offset basis");
    check(pf_HarnessMarks::fnv1a64("a") == "af63dc4c8601ec8c",
        "fnv1a64(\"a\") is the published vector");
    check(pf_HarnessMarks::fnv1a64("").size() == 16U,
        "a fingerprint is exactly sixteen hex digits");
    check(pf_HarnessMarks::fnv1a64("a") != pf_HarnessMarks::fnv1a64("b"),
        "different bytes give different fingerprints");
}

// 4. %g IS SIX SIGNIFICANT DIGITS, AND IT COMES FROM snprintf. This is the
//    number that made two fingerprints necessary: rounds 5 and 6 of pfe006-farm
//    publish entries equal to six digits and different in the bits.
void testSixDigitFormatIsWhatTheStreamWouldHavePrinted()
{
    check(pf_HarnessMarks::formatSixDigits(-2.8421709430404007e-14) == "-2.84217e-14",
        "%g of -2.8421709430404007e-14 is -2.84217e-14");
    check(pf_HarnessMarks::formatFullPrecision(-2.8421709430404007e-14) ==
            "-2.8421709430404007e-14",
        "%.17g keeps every bit that distinguishes the value");
    check(pf_HarnessMarks::formatSixDigits(1.0) == "1",
        "%g of 1.0 is 1, as operator<< prints it");
    check(pf_HarnessMarks::formatSixDigits(0.0) == "0", "%g of 0.0 is 0");

    // The stream's flag state cannot reach the fingerprint: this is snprintf.
    std::cout.precision(17);
    check(pf_HarnessMarks::formatSixDigits(-2.8421709430404007e-14) == "-2.84217e-14",
        "the fingerprint's %g does not follow std::cout's precision");
    std::cout.precision(6);
}

// 5. THE FINGERPRINT'S COMPOSITION -- sanitize(name) + "=" + number + "\n" per
//    REAL entry, in index order. Spelled as a literal here, so the bytes are
//    pinned rather than merely described.
void testFingerprintHashesTheDocumentedBytes()
{
    pf_HarnessMarks::PriceFingerprint one;
    one.addReal("x", 1.0);
    check(one.fp() == pf_HarnessMarks::fnv1a64("x=1\n"),
        "one REAL entry hashes exactly name=%g plus LF");
    check(one.fpx() == pf_HarnessMarks::fnv1a64("x=1\n"),
        "%.17g of 1.0 is also 1, so both fingerprints agree here");
    check(one.realCount() == 1U, "one REAL entry was folded in");

    pf_HarnessMarks::PriceFingerprint two;
    two.addReal("a", 1.0);
    two.addReal("b", 2.0);
    check(two.fp() == pf_HarnessMarks::fnv1a64("a=1\nb=2\n"),
        "entries are folded in index order, each terminated");

    // Order is part of the identity: the same entries transposed are a
    // different vector, and the farm's productive-round count depends on it.
    pf_HarnessMarks::PriceFingerprint transposed;
    transposed.addReal("b", 2.0);
    transposed.addReal("a", 1.0);
    check(transposed.fp() != two.fp(), "index order changes the fingerprint");

    // The name is sanitised, so a name with a space cannot run two fields
    // together -- and cannot be silently truncated the way the old \S+ scrape
    // truncated it.
    pf_HarnessMarks::PriceFingerprint spaced;
    spaced.addReal("a b", 1.0);
    check(spaced.fp() == pf_HarnessMarks::fnv1a64("a_b=1\n"),
        "the entry name is sanitised before it is hashed");
}

// 6. THE REASON THERE ARE TWO. fp ties what six digits tie -- which is what
//    keeps pfe006-farm at "productive 5, repeats 1" -- and fpx separates it,
//    which is what tells the narration whether the repeat round is bitwise
//    unchanged or merely unchanged to six digits.
void testFpTiesAndFpxSeparatesTheSixDigitNoise()
{
    const double a = -2.8421709430404007e-14;
    const double b = -2.8421709430404100e-14;

    check(a != b, "the two values really are different doubles");
    check(pf_HarnessMarks::formatSixDigits(a) == pf_HarnessMarks::formatSixDigits(b),
        "the two values print identically at six significant digits");
    check(pf_HarnessMarks::formatFullPrecision(a) != pf_HarnessMarks::formatFullPrecision(b),
        "the two values print differently at full precision");

    pf_HarnessMarks::PriceFingerprint left;
    pf_HarnessMarks::PriceFingerprint right;
    left.addReal("PICK$10048$b4", a);
    right.addReal("PICK$10048$b4", b);

    check(left.fp() == right.fp(),
        "fp is EQUAL for two vectors equal at six digits -- the repeat round stays a repeat");
    check(left.fpx() != right.fpx(),
        "fpx is DIFFERENT for the same pair -- the narration can tell them apart");
}

// 7. INTEGER AND BINARY ENTRIES COUNT IN n= AND IN NEITHER HASH: they print no
//    realValue line, so they are not in the vector the farm assert compares.
//    The five entries below are offered as the price publish offers every
//    entry, through addEntry(): two REAL among an INTEGER and two BINARY. n= is
//    passed in by the caller and is the whole entry count; the fingerprint's
//    own count is the REAL entries.
void testNonRealEntriesAreCountedButNotHashed()
{
    pf_HarnessMarks::PriceFingerprint mixed;
    mixed.addEntry("i0", false, 3.0);
    mixed.addEntry("r0", true, 1.0);
    mixed.addEntry("b0", false, 1.0);
    mixed.addEntry("r1", true, 2.0);
    mixed.addEntry("b1", false, 0.0);

    pf_HarnessMarks::PriceFingerprint realsOnly;
    realsOnly.addReal("r0", 1.0);
    realsOnly.addReal("r1", 2.0);

    check(mixed.fp() == realsOnly.fp(),
        "a vector of 2 REAL entries among 5 hashes as those 2 REAL entries");
    check(mixed.fpx() == realsOnly.fpx(),
        "and its full-precision fingerprint is theirs as well");
    check(mixed.realCount() == 2U, "the fingerprint counts only what it hashed");

    // n= is the whole vector, fingerprint or not.
    const std::string record = pf_HarnessMarks::formatPricePublishBegin(
        1031ULL, 3LL, 5U, mixed.fp(), mixed.fpx());
    check(record.find(" n=5 ") != std::string::npos,
        "n= carries every entry, including the INTEGER and BINARY ones");
}

// 8. THE EMPTY VECTOR. A Phase-I round publishes one, and it is a vector like
//    any other here: n=0 with both fingerprints at the offset basis. Two empty
//    vectors are EQUAL, which is what the productive-round count needs.
void testEmptyVectorHasAnIdentity()
{
    pf_HarnessMarks::PriceFingerprint empty;
    check(empty.fp() == "cbf29ce484222325", "an empty vector's fp is the offset basis");
    check(empty.fpx() == "cbf29ce484222325", "an empty vector's fpx is the offset basis");
    check(empty.realCount() == 0U, "an empty vector folded in nothing");

    check(pf_HarnessMarks::formatPricePublishBegin(1031ULL, 1LL, 0U, empty.fp(), empty.fpx()) ==
            "PF_PRICE_PUBLISH_BEGIN service_id=1031 iter=1 n=0 "
            "fp=cbf29ce484222325 fpx=cbf29ce484222325",
        "the Phase-I record is exactly n=0 with both fingerprints at the basis");

    pf_HarnessMarks::PriceFingerprint alsoEmpty;
    check(empty.fp() == alsoEmpty.fp(), "two empty vectors are equal");
}

// 9. SANITISE, the ack's nine lines. Every value byte <= 0x20 or == 0x7f becomes
//    '_' and an empty value becomes '-', so a record is always exactly one line
//    of space-separated key=value.
void testSanitizeKeepsTheRecordOnOneLine()
{
    check(pf_HarnessMarks::sanitize("a b\n") == "a_b_",
        "a space and a newline both become '_'");
    check(pf_HarnessMarks::sanitize("") == "-",
        "an empty value is written as '-'");
    check(pf_HarnessMarks::sanitize(std::string("a\x7f" "b")) == "a_b",
        "DEL (0x7f) becomes '_'");
    check(pf_HarnessMarks::sanitize("PICK$10048$b4") == "PICK$10048$b4",
        "ordinary printable names pass through unchanged");
}

// 10. EMIT. One insertion of a pre-built string plus LF, then a flush, so the
//     record cannot be split by the stream and does not depend on stdbuf -- and
//     so a count of the mark over a captured stream counts events, once each.
void testEmitLineWritesOneTerminatedLine()
{
    std::ostringstream out;
    const std::string record = pf_HarnessMarks::formatPricePublishBegin(
        1031ULL, 7LL, 0U, "cbf29ce484222325", "cbf29ce484222325");
    pf_HarnessMarks::emitLine(out, record);
    const std::string written = out.str();

    check(written == record + "\n", "emitLine() writes exactly the record plus one LF");
    check(!written.empty() && written[written.size() - 1U] == '\n', "emitLine() ends in LF");
    check(occurrences(written, pf_HarnessMarks::kPricePublishBeginMark) == 1U,
        "one emitLine() is counted exactly once");

    pf_HarnessMarks::emitLine(out, record);
    check(occurrences(out.str(), pf_HarnessMarks::kPricePublishBeginMark) == 2U,
        "two emitLine() calls are counted exactly twice");

    // The marks do not count each other.
    std::ostringstream all;
    pf_HarnessMarks::emitLine(all, pf_HarnessMarks::formatAppServicesRetrieved(4U));
    pf_HarnessMarks::emitLine(all, pf_HarnessMarks::formatSubprobPublishBegin(1ULL, 2ULL, 3ULL, 4ULL, 5LL));
    pf_HarnessMarks::emitLine(all, record);
    check(occurrences(all.str(), pf_HarnessMarks::kAppServicesRetrievedMark) == 1U,
        "the app mark counts only the app record");
    check(occurrences(all.str(), pf_HarnessMarks::kSubprobPublishBeginMark) == 1U,
        "the subprob mark counts only the subprob record");
    check(occurrences(all.str(), pf_HarnessMarks::kPricePublishBeginMark) == 1U,
        "the price mark counts only the price record");
}

} // namespace

int main()
{
    testFormatsAreExact();
    testEachMarkIsNamePlusFirstKey();
    testFnv1a64MatchesTheKnownVectors();
    testSixDigitFormatIsWhatTheStreamWouldHavePrinted();
    testFingerprintHashesTheDocumentedBytes();
    testFpTiesAndFpxSeparatesTheSixDigitNoise();
    testNonRealEntriesAreCountedButNotHashed();
    testEmptyVectorHasAnIdentity();
    testSanitizeKeepsTheRecordOnOneLine();
    testEmitLineWritesOneTerminatedLine();

    std::cout << "pf_HarnessMarks tests passed (" << g_Checks << " checks)\n";
    return 0;
}
