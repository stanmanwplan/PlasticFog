//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// Rule Z16's service-id membership.
//
// pf_ZimplStaging::narrowServiceIds() (rule Z16) decides whether a
// per-service-id data collection contains this service by WHOLE-ENTRY
// membership over the newline-joined id list. A substring search would find
// service 10048 in a collection that holds only 110048 and narrow the data
// file to an entry the collection never held -- a leaf staged data scoped to a
// service the author never listed.
//
// WHAT THIS FILE CHECKS: an id that is a suffix or a prefix of another entry
// is not a member; a genuine member is still found and narrowed to itself
// (the control); the first and last entries are members.
// tests/unit/pf_StagingPlan_Tests.cpp checks the same rule through the
// staging plan. Every check passes on today's code.

#include "pf_ZimplStaging.h"

#include <iostream>
#include <string>

namespace
{

int g_Checks = 0;
int g_Failures = 0;

void check(bool condition, const std::string& what)
{
    g_Checks++;
    if (!condition)
    {
        g_Failures++;
        std::cout << "FAIL  " << what << "\n";
    }
    else
    {
        std::cout << "ok    " << what << "\n";
    }
}

void report(const char* collection, const char* id,
            const pf_ZimplStaging::NarrowResult& result)
{
    std::cout << "      narrowServiceIds(\"" << collection << "\", \"" << id
              << "\") -> found=" << (result.found ? "true" : "false")
              << " narrowed=\"" << result.narrowed << "\"\n";
}

//---------------------------------------------------------------------------
// An id that is a SUFFIX of another entry must not match. The example:
// 10048 inside 110048.
//---------------------------------------------------------------------------
void testSuffixOfAnotherIdIsNotAMember()
{
    const std::string collection = "110048\n10038";
    const pf_ZimplStaging::NarrowResult result =
        pf_ZimplStaging::narrowServiceIds(collection, "10048");
    report("110048\\n10038", "10048", result);

    check(!result.found,
          "service 10048 is NOT a member of the collection {110048, 10038} "
          "(it is only a substring of 110048)");
    check(result.narrowed.empty(),
          "a non-member narrows to EMPTY rather than to a fabricated entry");
}

//---------------------------------------------------------------------------
// The mirror case: an id that is a PREFIX of another entry. 1004 inside 10048.
//---------------------------------------------------------------------------
void testPrefixOfAnotherIdIsNotAMember()
{
    const std::string collection = "10048\n10038";
    const pf_ZimplStaging::NarrowResult result =
        pf_ZimplStaging::narrowServiceIds(collection, "1004");
    report("10048\\n10038", "1004", result);

    check(!result.found,
          "service 1004 is NOT a member of the collection {10048, 10038} "
          "(it is only a prefix of 10048)");
}

//---------------------------------------------------------------------------
// The control, so a membership test that returned "not found" for everything
// would fail here: a genuine member must still be found and narrowed to itself.
//---------------------------------------------------------------------------
void testAGenuineMemberIsStillFound()
{
    const std::string collection = "110048\n10048\n10038";
    const pf_ZimplStaging::NarrowResult result =
        pf_ZimplStaging::narrowServiceIds(collection, "10048");
    report("110048\\n10048\\n10038", "10048", result);

    check(result.found, "control: a genuine member is found");
    check(result.narrowed == "10048",
          "control: a genuine member narrows to its own id");
}

//---------------------------------------------------------------------------
// The first entry and the last entry are the two positions a naive
// whole-entry test most often gets wrong, so both are pinned.
//---------------------------------------------------------------------------
void testFirstAndLastEntriesAreMembers()
{
    {
        const pf_ZimplStaging::NarrowResult result =
            pf_ZimplStaging::narrowServiceIds("10048\n10038", "10048");
        check(result.found, "control: the FIRST entry of a collection is a member");
    }
    {
        const pf_ZimplStaging::NarrowResult result =
            pf_ZimplStaging::narrowServiceIds("10038\n10048", "10048");
        check(result.found, "control: the LAST entry of a collection is a member");
    }
    {
        const pf_ZimplStaging::NarrowResult result =
            pf_ZimplStaging::narrowServiceIds("10038\n10048\n", "10048");
        check(result.found,
              "control: an entry followed by a trailing newline is a member");
    }
}

} // namespace

int main()
{
    std::cout << "bh2u_ZimplStaging_Red test: service-id narrowing matches whole "
                 "entries, so no service is staged another service's data\n";

    testSuffixOfAnotherIdIsNotAMember();
    testPrefixOfAnotherIdIsNotAMember();
    testAGenuineMemberIsStillFound();
    testFirstAndLastEntriesAreMembers();

    std::cout << g_Checks << " checks, " << g_Failures << " failures\n";
    if (g_Failures != 0)
    {
        std::cout << "bh2u_ZimplStaging_Red: RED (the finding reproduces)\n";
        return 1;
    }
    std::cout << "bh2u_ZimplStaging_Red: GREEN (the finding does not reproduce)\n";
    return 0;
}
