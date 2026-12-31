//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
// Rules of a master's readiness table (pf_ReadinessTable.h), each a named test:
//
//   older_submission   a selective update keeps a child ready only on a record of
//                      the campaign the update changes, never on a late record of
//                      an older submission
//   revision_digits    a readiness record whose revision field has no digits is
//                      refused, not read as revision 0 (which matches any)
//   tokenless_early    a record without a token that arrives before the
//                      adoption is kept, and the fallback (correlation id, else
//                      revision) judges it at the wait

#include "pf_ReadinessTable.h"

#include <iostream>
#include <string>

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

pf_ReadinessRepublished everyone()
{
    pf_ReadinessRepublished all;
    all.selective = false;
    return all;
}

pf_ReadinessRepublished only(unsigned long long child)
{
    pf_ReadinessRepublished selective;
    selective.selective = true;
    selective.children = {child};
    selective.all = {1ULL, 2ULL};
    return selective;
}

void caseOlderSubmission()
{
    // T1 adopted; T2 republishes child 2 (its T2 record is still to come); child 2's record of T1 arrives late; T3
    // republishes child 1 only. Child 2 holds T2's module and has said nothing about it.
    {
        pf_ReadinessTable table;
        table.admit({1ULL, 2ULL});
        (void)table.adopt("T1", everyone());
        (void)table.adopt("T2", only(2ULL));
        check(table.note(2ULL, "T1", 1U, ""), "a member's late record of T1 is noted");
        (void)table.adopt("T3", only(1ULL));
        check(!table.ready(2ULL, "T3", 3U, ""),
              "a late record of an older submission does not make the child ready for the update after T2");
    }
    // The control: child 2 reported T2, and T3 does not republish it -- it is ready on its T2 record.
    {
        pf_ReadinessTable table;
        table.admit({1ULL, 2ULL});
        (void)table.adopt("T1", everyone());
        (void)table.adopt("T2", only(2ULL));
        check(table.note(2ULL, "T2", 2U, ""), "the child's record of T2 is noted");
        (void)table.adopt("T3", only(1ULL));
        check(table.ready(2ULL, "T3", 3U, ""),
              "control: a child the update did not republish is ready on its record of the campaign the update changed");
        check(!table.ready(1ULL, "T3", 3U, ""), "control: the republished child is not ready until it reports T3");
        check(table.note(1ULL, "T3", 3U, "") && table.ready(1ULL, "T3", 3U, ""),
              "control: and it is ready once it reports T3");
    }
    // Two selective updates in a row that both pass child 1 over: it still holds T1's module, and is ready on its
    // record of T1 at each.
    {
        pf_ReadinessTable table;
        table.admit({1ULL, 2ULL});
        (void)table.adopt("T1", everyone());
        check(table.note(1ULL, "T1", 1U, "") && table.note(2ULL, "T1", 1U, ""), "both children report T1");
        (void)table.adopt("T2", only(2ULL));
        check(table.ready(1ULL, "T2", 2U, ""), "a child the first update passed over is ready on its T1 record");
        check(table.note(2ULL, "T2", 2U, ""), "the republished child reports T2");
        (void)table.adopt("T3", only(2ULL));
        check(table.ready(1ULL, "T3", 3U, ""),
              "and still ready at the second update that passes it over: it still holds T1's module");
        check(!table.ready(2ULL, "T3", 3U, ""), "the child T3 republished waits for its T3 record");
    }
    // A master that adopted nothing before (started after its campaign's submission) retains a child the update
    // did not republish on the record it holds.
    {
        pf_ReadinessTable table;
        table.admit({1ULL, 2ULL});
        check(table.note(2ULL, "T0", 1U, ""), "a record before any adoption is noted");
        (void)table.adopt("T1", only(1ULL));
        check(table.ready(2ULL, "T1", 1U, ""),
              "a child no adoption of this master published to is retained on the record it holds");
    }
}

void caseRevisionDigits()
{
    std::uint64_t revision = 99U;
    std::string correlationId;
    std::string submission;
    check(!pf_ReadinessTable::parseDetail("module_id=7; revision=", revision, correlationId, submission),
          "a detail cut short at 'revision=' is refused");
    check(!pf_ReadinessTable::parseDetail("module_id=7; revision=abc; submission=s1", revision, correlationId, submission),
          "a revision that is not digits is refused");
    check(pf_ReadinessTable::parseDetail("module_id=7; revision=4; submission=s1", revision, correlationId, submission)
              && revision == 4U && submission == "s1",
          "control: revision=4 reads back 4");
    check(pf_ReadinessTable::parseDetail("module_id=7; revision=0; submission=s1", revision, correlationId, submission)
              && revision == 0U,
          "control: an explicit revision=0 is read as 0");
}

void caseTokenlessEarly()
{
    // A record without a token, before the adoption of T2 with the same correlation id: the fallback matches it.
    pf_ReadinessTable table;
    table.admit({2ULL});
    check(table.note(2ULL, "", 1U, "C"), "a tokenless record is noted");
    (void)table.adopt("T2", everyone());
    check(table.ready(2ULL, "T2", 1U, "C"), "after the adoption it still answers the campaign by its correlation id");
    check(!table.ready(2ULL, "T2", 1U, "D"), "control: and not a campaign of another correlation id");
}

} // namespace

int main(int argc, char* argv[])
{
    const std::string which = (argc > 1) ? argv[1] : "all";
    bool known = false;
    if (which == "all" || which == "older_submission") { caseOlderSubmission(); known = true; }
    if (which == "all" || which == "revision_digits") { caseRevisionDigits(); known = true; }
    if (which == "all" || which == "tokenless_early") { caseTokenlessEarly(); known = true; }
    if (!known)
    {
        std::cout << "unknown case '" << which << "'\n";
        return 2;
    }
    std::cout << g_checks << " checks, " << g_failures << " failed\n";
    return g_failures == 0 ? 0 : 1;
}
