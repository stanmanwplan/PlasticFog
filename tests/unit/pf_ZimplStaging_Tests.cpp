//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// Unit tests for pf_ZimplStaging -- the staging TEXT rules.
//
// These rules live in one unit, used by the OverallProblem listener and the
// graph builder alike -- neither of which a test can reach (the first is a DDS
// callback, the second file-static) -- and this file is what makes the one
// implementation checkable.
//
// TWO KINDS OF ASSERTION LIVE HERE AND THE DIFFERENCE MATTERS:
//
//   * assertions about what the rules SHOULD do -- a paired region is
//     removed, a child is prefaced with its master's stub;
//   * assertions that PIN behaviour nobody chose and nothing else checks.
//     An `include` on the first line is not stripped (Z10, classed UNCHECKED).
//     That one is pinned as it stands, it is labelled as such, and a change
//     to it must flip the test rather than delete it. narrowServiceIds() is
//     a whole-entry membership test, asserted below in both directions.
//
// No DDS, no DIP, no compiler: the link line is the proof that the extraction
// is real.

#include "pf_ZimplStaging.h"

#include <cstdlib>
#include <iostream>
#include <set>
#include <string>
#include <vector>

namespace
{

int g_Checks = 0;

void check(bool condition, const char* what)
{
    g_Checks++;
    if (!condition)
    {
        std::cerr << "FAIL: " << what << "\n";
        std::abort();
    }
}

void checkEqual(const std::string& got, const std::string& want, const char* what)
{
    g_Checks++;
    if (got != want)
    {
        std::cerr << "FAIL: " << what << "\n"
                  << "  got  [" << got << "]\n"
                  << "  want [" << want << "]\n";
        std::abort();
    }
}

//---------------------------------------------------------------------------
// stripIncludes
//---------------------------------------------------------------------------
void testStripIncludes()
{
    // A mid-file include, the ordinary case.
    {
        const std::string source =
            "set S := { 1, 2 };\n"
            "include \"Sub_01.zpl\";\n"
            "var x binary;\n";

        const pf_ZimplStaging::StripIncludesResult r =
            pf_ZimplStaging::stripIncludes(source);

        checkEqual(r.source, "set S := { 1, 2 };\nvar x binary;\n",
            "a mid-file include line is removed whole");
        check(r.includeFileNames.size() == 1U,
            "one include filename is collected");
        checkEqual(r.includeFileNames[0], "Sub_01.zpl",
            "the collected filename is the text between the two quotes");
    }

    // Two includes, collected in the order they were removed.
    {
        const std::string source =
            "var x binary;\n"
            "include \"a.zpl\";\n"
            "include \"b.zpl\";\n"
            "var y binary;\n";

        const pf_ZimplStaging::StripIncludesResult r =
            pf_ZimplStaging::stripIncludes(source);

        checkEqual(r.source, "var x binary;\nvar y binary;\n",
            "both include lines are removed");
        check(r.includeFileNames.size() == 2U, "two filenames collected");
        checkEqual(r.includeFileNames[0], "a.zpl", "first filename in order");
        checkEqual(r.includeFileNames[1], "b.zpl", "second filename in order");
    }

    // PINNED, NOT CHOSEN. An include on the FIRST line of the file is not
    // preceded by a newline, so the "\ninclude" match never sees it and the
    // line survives into every child. That is exactly why
    // zimpl_authoring_conventions.md classes Z10 UNCHECKED and why the
    // survey's gap list carries it as row 7. This test asserts TODAY'S
    // behaviour so that a change which corrects it has to flip this case
    // deliberately.
    {
        const std::string source =
            "include \"first.zpl\";\n"
            "var x binary;\n";

        const pf_ZimplStaging::StripIncludesResult r =
            pf_ZimplStaging::stripIncludes(source);

        checkEqual(r.source, source,
            "PINNED (Z10, UNCHECKED): a first-line include is NOT stripped");
        check(r.includeFileNames.empty(),
            "PINNED (Z10): a first-line include contributes no filename");
    }

    // Last line, WITH a trailing newline.
    {
        const std::string source =
            "var x binary;\n"
            "include \"last.zpl\";\n";

        const pf_ZimplStaging::StripIncludesResult r =
            pf_ZimplStaging::stripIncludes(source);

        checkEqual(r.source, "var x binary;\n",
            "a last-line include with a trailing newline is removed");
        check(r.includeFileNames.size() == 1U, "its filename is collected");
    }

    // Last line, WITHOUT a trailing newline: the erase runs to the end on
    // purpose, not through a length computed from a char used as a number --
    // which would clamp to the same end by accident, a latent defect rather
    // than a live one.
    {
        const std::string source =
            "var x binary;\n"
            "include \"last.zpl\";";

        const pf_ZimplStaging::StripIncludesResult r =
            pf_ZimplStaging::stripIncludes(source);

        checkEqual(r.source, "var x binary;\n",
            "a last-line include with NO trailing newline erases to end");
        check(r.includeFileNames.size() == 1U,
            "the no-trailing-newline branch still collects the filename");
        checkEqual(r.includeFileNames[0], "last.zpl",
            "the no-trailing-newline branch collects the right filename");
    }

    // No include at all: the source is returned untouched.
    {
        const std::string source = "var x binary;\nsubto c: x <= 1;\n";

        const pf_ZimplStaging::StripIncludesResult r =
            pf_ZimplStaging::stripIncludes(source);

        checkEqual(r.source, source, "a source with no include is unchanged");
        check(r.includeFileNames.empty(), "and collects no filenames");
    }
}

//---------------------------------------------------------------------------
// stripConstraintRegions
//---------------------------------------------------------------------------
void testStripConstraintRegions()
{
    // One paired region.
    {
        const std::string source =
            "var x binary;\n"
            "#@begin_constraints\n"
            "subto rmp_001: x <= 1;\n"
            "#@end_constraints\n"
            "var y binary;\n";

        const pf_ZimplStaging::StripConstraintsResult r =
            pf_ZimplStaging::stripConstraintRegions(source);

        check(r.status == pf_ZimplStaging::MarkerStatus::Ok,
            "a paired region reports Ok");
        checkEqual(r.source, "var x binary;\nvar y binary;\n",
            "a paired region is removed, markers included");
    }

    // Two regions.
    {
        const std::string source =
            "var x binary;\n"
            "#@begin_constraints\n"
            "subto rmp_001: x <= 1;\n"
            "#@end_constraints\n"
            "var y binary;\n"
            "#@begin_constraints\n"
            "subto rmp_002: y <= 1;\n"
            "#@end_constraints\n"
            "var z binary;\n";

        const pf_ZimplStaging::StripConstraintsResult r =
            pf_ZimplStaging::stripConstraintRegions(source);

        check(r.status == pf_ZimplStaging::MarkerStatus::Ok,
            "two paired regions report Ok");
        checkEqual(r.source, "var x binary;\nvar y binary;\nvar z binary;\n",
            "both regions are removed");
    }

    // An UNMATCHED begin. The unit reports; it does not decide. `source`
    // carries every region removed BEFORE the unmatched one, which is the
    // state pf_ProblemGraph_Builder's loop left behind when it broke, and the
    // state the OverallProblem listener discards when it abandons the
    // distribution. Both callers keep their behaviour because the unit
    // supplies both halves.
    {
        const std::string source =
            "var x binary;\n"
            "#@begin_constraints\n"
            "subto rmp_001: x <= 1;\n"
            "#@end_constraints\n"
            "var y binary;\n"
            "#@begin_constraints\n"
            "subto rmp_002: y <= 1;\n";

        const pf_ZimplStaging::StripConstraintsResult r =
            pf_ZimplStaging::stripConstraintRegions(source);

        check(r.status == pf_ZimplStaging::MarkerStatus::UnmatchedBegin,
            "an unmatched begin reports UnmatchedBegin");
        checkEqual(r.source,
            "var x binary;\nvar y binary;\n"
            "#@begin_constraints\nsubto rmp_002: y <= 1;\n",
            "on UnmatchedBegin the earlier regions are still removed");
    }

    // A region whose closing marker is the last line with NO trailing
    // newline -- the no-trailing-newline case of the marker strip.
    {
        const std::string source =
            "var x binary;\n"
            "#@begin_constraints\n"
            "subto rmp_001: x <= 1;\n"
            "#@end_constraints";

        const pf_ZimplStaging::StripConstraintsResult r =
            pf_ZimplStaging::stripConstraintRegions(source);

        check(r.status == pf_ZimplStaging::MarkerStatus::Ok,
            "the no-trailing-newline region still reports Ok");
        checkEqual(r.source, "var x binary;\n",
            "a region ending at EOF with no newline erases to end");
    }

    // No markers at all is legal.
    {
        const std::string source = "var x binary;\nvar y binary;\n";

        const pf_ZimplStaging::StripConstraintsResult r =
            pf_ZimplStaging::stripConstraintRegions(source);

        check(r.status == pf_ZimplStaging::MarkerStatus::Ok,
            "the absence of markers is legal");
        checkEqual(r.source, source, "and changes nothing");
    }
}

//---------------------------------------------------------------------------
// stubSourceOf and prefaceChild
//---------------------------------------------------------------------------
void testStubSourceOf()
{
    // A small master in the shape the conventions memo describes: the
    // declarations, then the constraint region, then the includes.
    const std::string master =
        "set subprob_ids := { read \"subprobs.data\" as \"<1s>\" };\n"
        "var PICK[subprob_ids] binary;\n"
        "minimize cost: sum <s> in subprob_ids: PICK[s];\n"
        "#@begin_constraints\n"
        "subto rmp_001: sum <s> in subprob_ids: PICK[s] == 1;\n"
        "#@end_constraints\n"
        "include \"Sub_01.zpl\";\n";

    const std::string stub = pf_ZimplStaging::stubSourceOf(master);

    checkEqual(stub,
        "set subprob_ids := { read \"subprobs.data\" as \"<1s>\" };\n"
        "var PICK[subprob_ids] binary;\n"
        "minimize cost: sum <s> in subprob_ids: PICK[s];\n",
        "stubSourceOf leaves the declarations and removes the rest");

    // The stub is what a child sees; the master's own row is what it must not
    // see. Both halves asserted, because the convention is stated as a pair.
    check(stub.find("rmp_001") == std::string::npos,
        "the master's own row does not reach the stub");
    check(stub.find("include") == std::string::npos,
        "no include statement reaches the stub");
    check(stub.find("var PICK") != std::string::npos,
        "a declaration outside the markers DOES reach the stub");

    // prefaceChild: what a PRICE child compiles.
    const std::string child = "subto sub000_001: PICK[1048] <= 1;\n";
    checkEqual(pf_ZimplStaging::prefaceChild(stub, child), stub + "\n" + child,
        "prefaceChild joins the stub and the child with exactly one newline");

    // Composition order is part of the rule: includes first, then regions.
    // A source where an include sits INSIDE a region exercises it.
    {
        const std::string tricky =
            "var x binary;\n"
            "#@begin_constraints\n"
            "include \"inside.zpl\";\n"
            "#@end_constraints\n"
            "var y binary;\n";

        checkEqual(pf_ZimplStaging::stubSourceOf(tricky),
            "var x binary;\nvar y binary;\n",
            "an include inside a region is removed by the include pass first");
    }
}

//---------------------------------------------------------------------------
// narrowServiceIds -- rule Z16
//---------------------------------------------------------------------------
void testNarrowServiceIds()
{
    const std::string collection = "10058\n10048\n10038";

    // The ordinary case: an exact id present in the list.
    {
        const pf_ZimplStaging::NarrowResult r =
            pf_ZimplStaging::narrowServiceIds(collection, "10048");

        check(r.found, "an id present in the collection is found");
        checkEqual(r.narrowed, "10048",
            "the collection is narrowed to exactly that id");
    }

    // An id that is absent narrows to EMPTY, not to the whole collection.
    {
        const pf_ZimplStaging::NarrowResult r =
            pf_ZimplStaging::narrowServiceIds(collection, "99999");

        check(!r.found, "an absent id is not found");
        checkEqual(r.narrowed, "",
            "an absent id narrows the collection to empty");
    }

    // An empty collection.
    {
        const pf_ZimplStaging::NarrowResult r =
            pf_ZimplStaging::narrowServiceIds("", "10048");

        check(!r.found, "nothing is found in an empty collection");
        checkEqual(r.narrowed, "", "and the result is empty");
    }

    // WHOLE-ENTRY MEMBERSHIP.
    //
    // A SUBSTRING search over the newline-joined list would report an id that
    // is merely a substring of another id in the same collection FOUND, and
    // narrow the collection to an id it never held -- one service staging
    // another service's data, with nothing to say so. Every fixture id in this
    // tree is four or five digits and no pair overlaps, which is why no lane
    // exercises the hazard and it needs a test.
    //
    // Membership is a question about ENTRIES, and both directions of the
    // hazard answer NO.
    {
        const std::string overlapping = "110048\n10038";

        const pf_ZimplStaging::NarrowResult r =
            pf_ZimplStaging::narrowServiceIds(overlapping, "10048");

        check(!r.found,
            "\"10048\" is NOT a member of \"110048\\n10038\"");
        checkEqual(r.narrowed, "",
            "and a non-member narrows to EMPTY rather than to an id "
            "that is not an entry");
    }

    // The same hazard from the other direction: a prefix match.
    {
        const pf_ZimplStaging::NarrowResult r =
            pf_ZimplStaging::narrowServiceIds("100489\n10038", "10048");

        check(!r.found, "a prefix match is not a member either");
    }
}

//---------------------------------------------------------------------------
// declaredVariableNames
//---------------------------------------------------------------------------
void testDeclaredVariableNames()
{
    {
        std::set<std::string> names;
        pf_ZimplStaging::declaredVariableNames(
            "var PICK[mid_options] binary;\n"
            "var CPICK[inner_choices] binary;\n"
            "var pf_theta real;\n",
            names);

        check(names.size() == 3U, "three declarations yield three names");
        check(names.count("PICK") == 1U, "an indexed declaration yields its base name");
        check(names.count("CPICK") == 1U, "the second indexed declaration too");
        check(names.count("pf_theta") == 1U, "an underscore is part of an identifier");
    }

    // A commented-out declaration is not a declaration. Both comment forms.
    {
        std::set<std::string> names;
        pf_ZimplStaging::declaredVariableNames(
            "# var HASHED binary;\n"
            "// var SLASHED binary;\n"
            "var REAL binary;   # var TRAILING binary;\n",
            names);

        check(names.count("HASHED") == 0U, "a #-commented declaration is skipped");
        check(names.count("SLASHED") == 0U, "a //-commented declaration is skipped");
        check(names.count("TRAILING") == 0U, "a trailing comment is skipped");
        check(names.count("REAL") == 1U, "the live declaration survives");
        check(names.size() == 1U, "and it is the only one");
    }

    // The set ACCUMULATES across calls, which is how the builder uses it: the
    // parent's stub and the child's own template both contribute to one
    // interface namespace.
    {
        std::set<std::string> names;
        pf_ZimplStaging::declaredVariableNames("var A binary;\n", names);
        pf_ZimplStaging::declaredVariableNames("var B binary;\n", names);

        check(names.size() == 2U, "declaredVariableNames accumulates");
    }

    // A source that declares nothing contributes nothing rather than failing.
    {
        std::set<std::string> names;
        pf_ZimplStaging::declaredVariableNames(
            "set S := { 1, 2 };\nsubto c: 1 <= 2;\n", names);

        check(names.empty(), "a source with no var declaration contributes none");
    }

    // The name ends at the first character that cannot be part of an
    // identifier -- the rule the builder's comment states.
    {
        std::set<std::string> names;
        pf_ZimplStaging::declaredVariableNames("var X[S]binary;\n", names);

        check(names.count("X") == 1U, "the name stops at '['");
    }
}

//---------------------------------------------------------------------------
// THE RECONCILIATION.
//
// The graph builder's stub and the listener's stripping are ONE
// implementation, so "they agree" is true by construction; what this case
// asserts is the behaviour each caller keeps on the two inputs where separate
// implementations once disagreed.
//---------------------------------------------------------------------------
void testF1Reconciliation()
{
    // Input 1: an unmatched #@begin_constraints. The unit reports it and both
    // callers keep their own answer, so stubSourceOf() -- which is the
    // builder's composition -- returns the partially stripped source.
    {
        const std::string source =
            "var x binary;\n"
            "#@begin_constraints\n"
            "subto rmp_001: x <= 1;\n";

        const std::string stub = pf_ZimplStaging::stubSourceOf(source);

        checkEqual(stub, source,
            "stubSourceOf on an unmatched begin returns what the builder "
            "always returned");

        check(pf_ZimplStaging::stripConstraintRegions(source).status
                  == pf_ZimplStaging::MarkerStatus::UnmatchedBegin,
            "and the status the listener needs is available separately");
    }

    // Input 2: a final line with no trailing newline. One behaviour: the line
    // is erased to the end.
    {
        const std::string source = "var x binary;\ninclude \"z.zpl\";";

        checkEqual(pf_ZimplStaging::stubSourceOf(source), "var x binary;\n",
            "one behaviour on a final line with no trailing newline");
    }
}

} // namespace

// An include the validator accepts with blanks before it is stripped as one without: the line removed whole, its file
// named.
void testIndentedInclude()
{
    const std::string source =
        "set S := { 1, 2 };\n"
        "  include \"Sub_01.zpl\";\n"
        "\tinclude \"Sub_02.zpl\";\n"
        "var x binary;\n";
    const pf_ZimplStaging::StripIncludesResult r = pf_ZimplStaging::stripIncludes(source);
    checkEqual(r.source, "set S := { 1, 2 };\nvar x binary;\n", "an indented include line is removed whole");
    check(r.includeFileNames.size() == 2U, "both indented includes are collected");
    checkEqual(r.includeFileNames.size() == 2U ? r.includeFileNames[0] : std::string(), "Sub_01.zpl",
        "the first is the file between its quotes");
    checkEqual(r.includeFileNames.size() == 2U ? r.includeFileNames[1] : std::string(), "Sub_02.zpl",
        "and the second, after a tab");
}

int main(int argc, char** argv)
{
    if (argc > 1 && std::string(argv[1]) == "indented_include")
    {
        testIndentedInclude();
        std::cout << "pf_ZimplStaging indented_include passed (" << g_Checks << " checks)\n";
        return 0;
    }
    testStripIncludes();
    testIndentedInclude();
    testStripConstraintRegions();
    testStubSourceOf();
    testNarrowServiceIds();
    testDeclaredVariableNames();
    testF1Reconciliation();

    std::cout << "pf_ZimplStaging tests passed (" << g_Checks << " checks)\n";
    return 0;
}
