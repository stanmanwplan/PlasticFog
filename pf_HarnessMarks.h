//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_HarnessMarks.h -- THE THREE HARNESS MARKS, spelled exactly once, as plain
// std types.
//
// WHY THEY EXIST. A Debug_Output-0 build is behaviourally identical to a
// Debug_Output-1 build on every wire and every extracted record of every lane
// and on all 58 ladder rows, so the HARNESS'S VIEW must not depend on the
// switch either. These marks stand in for thirteen strings that only
// Debug_Output prints write --
//
//     Retrieved Services:
//     About to publish pf_SubprobSolution
//     About to call m_ReducedCosts_ptr->publish()
//     pf_Rmp_Module ID:  RMP Service ID:  pf_Subprob_Module ID:  Subprob Service ID:
//     Price Full Name <i> =   Price realValue <i> =
//     aMessage.subprobServiceId =   aMessage.iterCount =
//
// -- and which at Debug_Output 0 would time out the app gate, read the
// participation counts as zero and leave the farm lane no price vector, while
// the run itself does everything right. A harness signal that a diagnostics
// switch can turn off is not a signal.
//
// THE THREE MARKS. One unconditional, flushed stdout line each, written at the
// site of the debug print it replaces and BEFORE the write it announces -- hence
// _BEGIN:
//
//     PF_APP_SERVICES_RETRIEVED n=<services>
//     PF_SUBPROB_PUBLISH_BEGIN rmp_module=<> rmp_service=<> subprob_module=<>
//         subprob_service=<> iter=<>
//     PF_PRICE_PUBLISH_BEGIN service_id=<> iter=<> n=<> fp=<16hex> fpx=<16hex>
//
// Field order is constant; values are sanitised so a record is always exactly one
// line of space-separated key=value.
//
// EACH kMark IS NAME + FIRST KEY, as pf_RegistrationAck::kMark is, so a future
// PF_PRICE_PUBLISH_BEGIN_X could not satisfy a count of PF_PRICE_PUBLISH_BEGIN.
//
// THE PRICE FINGERPRINT, and why there are two of them. The farm lane compares
// published price vectors across rounds for EQUALITY and never asserts a value:
// a round is productive when its vector differs from the previous round's. But
// the equality it needs is equality AS PRINTED -- rounds 5 and 6 of pfe006-farm
// carry -2.84217e-14 and -1.06581e-14 entries that are equal to six significant
// digits and differ in the bits, and a full-precision fingerprint alone would
// turn "productive 5, repeats 1" into "productive 6". So:
//
//     fp  = FNV-1a-64 over sanitize(name) + "=" + %g    + "\n" per REAL entry
//     fpx = the same over                        %.17g
//
// fp is byte for byte the tokens of the per-element dump, and fp is what the
// farm assert compares. fpx is narrated only -- it tells whether a repeat
// round ("one more pricing call at unchanged duals") is bitwise unchanged or
// merely unchanged to six digits. INTEGER and BINARY entries count in n= and in
// neither hash (they print no realValue line).
//
// %g comes from snprintf, not from operator<<, so the fingerprint cannot depend
// on whatever flag state a caller left on std::cout.
//
// WHY A HEADER WITH NO DEPENDENCIES. The writers are three OpenDDS translation
// units (App.cpp, pf_SubprobService_Solver_Manager.cpp, pf_ReducedCosts.cpp) and
// its readers are shell; the header must drag nothing into either, so it is
// <cstddef>, <cstdint>, <cstdio>, <ostream>, <string> and nothing else -- not
// even pf_Error.h.
//
// THE SHELL SIDE. tests/e2e/marks.sh carries the one shell copy of each mark,
// and tests/tools/harness_marks_parity.sh is a ctest that fails if a literal
// here and a literal there ever diverge, if any consumer spells a mark for
// itself, or if any of the thirteen old strings is read again.
//
// CONSUMERS MUST NOT LINE-ANCHOR. At Debug_Output 1 other prints leave
// unterminated lines (pf_ReducedCosts::publish() ends " = " with no newline), so
// a mark is NOT guaranteed to start at column 0. grep -F without ^, sed without
// ^, python re.search.
//
// WHAT IS DELIBERATELY NOT HERE. No per-element price line: the per-element dump
// is 120 lines per publish in the farm run and grows with problem size, and it
// stays behind Debug_Output with no mark of its own. No environment variable and
// no macro gate: a signal a switch can turn off is what this header exists to
// end. pf_RegistrationAck.h is NOT merged into this one -- the duplication
// is a nine-line sanitize and a two-line emit, and merging them would drag a
// second header into the DDS-free supervisor library for nothing.

#ifndef PF_HARNESS_MARKS_H
#define PF_HARNESS_MARKS_H

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <ostream>
#include <string>

namespace pf_HarnessMarks
{

/**
 * THE MARKS -- each is the record's name AND its first key, so a longer name
 * cannot satisfy a count of a shorter one.
 *
 * Each MUST equal its PF_MARK_... in tests/e2e/marks.sh;
 * tests/tools/harness_marks_parity.sh checks all three.
 */
inline constexpr const char* kAppServicesRetrievedMark = "PF_APP_SERVICES_RETRIEVED n=";
inline constexpr const char* kSubprobPublishBeginMark  = "PF_SUBPROB_PUBLISH_BEGIN rmp_module=";
inline constexpr const char* kPricePublishBeginMark    = "PF_PRICE_PUBLISH_BEGIN service_id=";

/** FNV-1a-64, the two constants the algorithm is defined by. */
inline constexpr std::uint64_t kFnvOffsetBasis = 0xcbf29ce484222325ULL;
inline constexpr std::uint64_t kFnvPrime       = 0x100000001b3ULL;

/**
 * One field value, made safe for a single-line key=value record.
 *
 * Every byte <= 0x20 (space and every control character, LF included) or == 0x7f
 * becomes '_'; an empty value becomes "-" rather than nothing, so a reader never
 * meets `name= other=x` and has to guess where the field ended. This is
 * pf_RegistrationAck::sanitize, to the byte.
 */
inline std::string sanitize(const std::string& value)
{
    if (value.empty()) return std::string("-");

    std::string safe(value);
    for (std::size_t at = 0U; at < safe.size(); ++at)
    {
        const unsigned char byte = static_cast<unsigned char>(safe[at]);
        if (byte <= 0x20U || byte == 0x7fU) safe[at] = '_';
    }
    return safe;
}

/** Fold more bytes into a running FNV-1a-64 state. */
inline std::uint64_t fnv1a64Update(std::uint64_t state, const std::string& bytes)
{
    for (std::size_t at = 0U; at < bytes.size(); ++at)
    {
        state ^= static_cast<std::uint64_t>(static_cast<unsigned char>(bytes[at]));
        state *= kFnvPrime;
    }
    return state;
}

/** Exactly sixteen lower-case hex digits, most significant first. */
inline std::string toHex16(std::uint64_t value)
{
    static const char digits[] = "0123456789abcdef";
    std::string hex(16U, '0');
    for (std::size_t at = 0U; at < 16U; ++at)
    {
        hex[15U - at] = digits[static_cast<std::size_t>(value & 0xfULL)];
        value >>= 4;
    }
    return hex;
}

/** FNV-1a-64 of a whole string, as sixteen lower-case hex digits. */
inline std::string fnv1a64(const std::string& bytes)
{
    return toHex16(fnv1a64Update(kFnvOffsetBasis, bytes));
}

/**
 * A double as operator<< would print it by default -- six significant digits --
 * but from snprintf, so the caller's stream flags cannot change it.
 */
inline std::string formatSixDigits(double value)
{
    char buffer[64];
    const int written = std::snprintf(buffer, sizeof(buffer), "%g", value);
    if (written <= 0) return std::string("-");
    if (static_cast<std::size_t>(written) >= sizeof(buffer))
    {
        return std::string(buffer, sizeof(buffer) - 1U);
    }
    return std::string(buffer, static_cast<std::size_t>(written));
}

/** The same double at full precision -- every bit that distinguishes it. */
inline std::string formatFullPrecision(double value)
{
    char buffer[64];
    const int written = std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    if (written <= 0) return std::string("-");
    if (static_cast<std::size_t>(written) >= sizeof(buffer))
    {
        return std::string(buffer, sizeof(buffer) - 1U);
    }
    return std::string(buffer, static_cast<std::size_t>(written));
}

/**
 * The identity of one published price vector, at two precisions.
 *
 * REAL entries only, in index order. An empty vector -- the Phase-I zero vector
 * is one -- hashes to the offset basis, which is a perfectly good identity: two
 * empty vectors are equal.
 */
class PriceFingerprint
{
public:
    PriceFingerprint()
        : m_SixState(kFnvOffsetBasis)
        , m_FullState(kFnvOffsetBasis)
        , m_RealCount(0U)
    {
    }

    /** Fold in one REAL entry. Call in index order; INTEGER/BINARY never call. */
    void addReal(const std::string& fullName, double value)
    {
        const std::string safeName = sanitize(fullName);
        m_SixState  = fnv1a64Update(m_SixState,  safeName + "=" + formatSixDigits(value)     + "\n");
        m_FullState = fnv1a64Update(m_FullState, safeName + "=" + formatFullPrecision(value) + "\n");
        ++m_RealCount;
    }

    /**
     * Fold in one entry of the published vector, whatever its type, in index order: the price publish offers every
     * entry here. A REAL entry is hashed as addReal() hashes it. An INTEGER or BINARY entry prints no realValue line,
     * so neither fingerprint holds it: it counts only in the record's n=, which the caller passes as the whole count.
     */
    void addEntry(const std::string& fullName, bool isReal, double value)
    {
        if (!isReal) return;
        addReal(fullName, value);
    }

    /** The six-significant-digit fingerprint -- today's observable, and the one the farm assert compares. */
    std::string fp() const { return toHex16(m_SixState); }

    /** The full-precision fingerprint -- narrated, never asserted. */
    std::string fpx() const { return toHex16(m_FullState); }

    /** How many REAL entries were folded in. Not the record's n=, which counts every entry. */
    std::size_t realCount() const { return m_RealCount; }

private:
    std::uint64_t m_SixState;
    std::uint64_t m_FullState;
    std::size_t   m_RealCount;
};

/** The app's record, without a line terminator. */
inline std::string formatAppServicesRetrieved(std::size_t serviceCount)
{
    std::string record(kAppServicesRetrievedMark);
    record += std::to_string(serviceCount);
    return record;
}

/** The subproblem reply's record, without a line terminator. Field order is constant. */
inline std::string formatSubprobPublishBegin(
    unsigned long long rmpModuleId,
    unsigned long long rmpServiceId,
    unsigned long long subprobModuleId,
    unsigned long long subprobServiceId,
    long long iterCount)
{
    std::string record(kSubprobPublishBeginMark);
    record += std::to_string(rmpModuleId);
    record += " rmp_service=";
    record += std::to_string(rmpServiceId);
    record += " subprob_module=";
    record += std::to_string(subprobModuleId);
    record += " subprob_service=";
    record += std::to_string(subprobServiceId);
    record += " iter=";
    record += std::to_string(iterCount);
    return record;
}

/** The price publish's record, without a line terminator. Field order is constant. */
inline std::string formatPricePublishBegin(
    unsigned long long subprobServiceId,
    long long iterCount,
    std::size_t entryCount,
    const std::string& fp,
    const std::string& fpx)
{
    std::string record(kPricePublishBeginMark);
    record += std::to_string(subprobServiceId);
    record += " iter=";
    record += std::to_string(iterCount);
    record += " n=";
    record += std::to_string(entryCount);
    record += " fp=";
    record += fp;
    record += " fpx=";
    record += fpx;
    return record;
}

/**
 * Write the record and flush.
 *
 * ONE insertion of a pre-built string, so the stream cannot interleave another
 * thread's narration into the middle of the record, and an explicit flush, so
 * the mark does not wait on a full buffer or on the caller being run under
 * stdbuf. pf_RegistrationAck::emit's discipline.
 */
inline void emitLine(std::ostream& out, const std::string& record)
{
    out << (record + "\n");
    out.flush();
}

} // namespace pf_HarnessMarks

#endif // PF_HARNESS_MARKS_H
