//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_DeepCheck_Tests -- the CLASSIFIER only.
//
//  pf_DeepCheck::classify() turns a compiler's diagnostics into one of four
//  causes, and the `cause=` token it produces reaches every zimpl.compile_failed
//  message the reviewer emits. The four rules were read off THREE REAL
//  DIAGNOSTICS, captured through the facade in a scratch directory for the
//  classifier:
//
//    $ pf_ZimplParityTool --backend inprocess Pf.zpl -t mps
//
//      syntax     *** Error 800: File Pf.zpl Line 3 : syntax error
//                 *** subto lo: x >>= 1;
//                 ***             ^^^
//      include    Missing_Child.zpl: No such file or directory
//      data       missing.data: No such file or directory
//                 *** File: Pf.zpl Line 1
//                 *** set S := { read "missing.data" as "<1s>" };
//                 ***                                          ^^^
//
//  Every case below is one of those three verbatim, or a stated variation on
//  one. THE THIRD CASE IS WHY THE RULE ORDER IS WHAT IT IS: the data
//  diagnostic also carries a caret line, so a classifier that asked "does this
//  look like a parse error" first would call it a syntax error.
//
//  This target links pf_DeepCheck.cpp and the compiler library and nothing
//  else. It never constructs a plan and never compiles anything, which is what
//  keeps it in the unit;fast;public class.
//

#include "pf_DeepCheck.h"
// The seam the staging rule compiles through.
#include "pf_ZimplSeam.h"

#include <cassert>
#include <cstdlib>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

// Z52: the theta-floor rule's arithmetic, defined in
// pf_DeepCheck.cpp and declared here rather than in the frozen header.
namespace pf_DeepCheck
{
    double objectiveFloorOverBounds(const std::string& mps, std::string& unboundedColumn);
    double columnFloor(const std::string& mps, const std::string& column);

    // Z53: a resource ROOT must cost its epigraph.
    std::size_t checkRootEpigraphCost(
        const pf_StagingPlan::pf_StagingPlanResult&      plan,
        const pf_ProblemDefinition&                      problem,
        const std::vector<std::string>&                  tblOf,
        const std::vector<std::string>&                  mpsOf,
        const std::map<unsigned long long, std::string>& pointerByModuleId,
        pf_ProblemInput_Report&                          report);
}

namespace
{

int g_Checks = 0;

void check(bool condition, const char* what)
{
    ++g_Checks;
    if (!condition)
    {
        std::fprintf(stderr, "pf_DeepCheck_Tests FAILED: %s\n", what);
        std::exit(1);   // a failed check ends the run with a failing status, whatever NDEBUG says
    }
}

std::vector<std::string> one(const std::string& text)
{
    std::vector<std::string> diagnostics;
    diagnostics.push_back(text);
    return diagnostics;
}

const char* const PF_TEST_SYNTAX =
    "*** Error 800: File Pf.zpl Line 3 : syntax error\n"
    "*** subto lo: x >>= 1;\n"
    "***             ^^^\n"
    "*** pf_ZimplBridge: compile of \"Pf.zpl\" failed (code 1, backend=inprocess, zimpl=c3f9d4debe2d)\n";

const char* const PF_TEST_INCLUDE =
    "Missing_Child.zpl: No such file or directory\n"
    "*** pf_ZimplBridge: compile of \"Pf.zpl\" failed (code 1, backend=inprocess, zimpl=c3f9d4debe2d)\n";

const char* const PF_TEST_DATA =
    "missing.data: No such file or directory\n"
    "*** File: Pf.zpl Line 1\n"
    "*** set S := { read \"missing.data\" as \"<1s>\" };\n"
    "***                                          ^^^\n"
    "*** pf_ZimplBridge: Zimpl wrote to stdout during the compile: Block memory allocation count 1\n"
    "*** pf_ZimplBridge: compile of \"Pf.zpl\" failed (code 1, backend=inprocess, zimpl=c3f9d4debe2d)\n";

void testTheThreeRealDiagnostics()
{
    check(pf_DeepCheck::classify(one(PF_TEST_SYNTAX)) == pf_DeepCheck::Cause::Syntax,
          "the real syntax diagnostic classifies as Syntax");
    check(pf_DeepCheck::classify(one(PF_TEST_INCLUDE)) == pf_DeepCheck::Cause::IncludeUnresolved,
          "the real include diagnostic classifies as IncludeUnresolved");
    check(pf_DeepCheck::classify(one(PF_TEST_DATA)) == pf_DeepCheck::Cause::DataUnresolved,
          "the real data diagnostic classifies as DataUnresolved");
}

void testTheRuleOrder()
{
    // THE ORDER CLAIM, stated as a test rather than as a comment. The data
    // diagnostic carries a caret line and a quoted statement; if the syntax
    // rule ran first this would come back Syntax.
    check(pf_DeepCheck::classify(one(PF_TEST_DATA)) != pf_DeepCheck::Cause::Syntax,
          "an unresolved data file is not reported as a syntax error");

    // And the converse: a genuine syntax error names no unopenable file, so
    // the file rule cannot steal it.
    check(pf_DeepCheck::classify(one(PF_TEST_SYNTAX)) != pf_DeepCheck::Cause::DataUnresolved,
          "a syntax error is not reported as an unresolved data file");

    // A diagnostic carrying BOTH shapes is a missing file first: the file that
    // did not open is the cause, and whatever the parser then said about the
    // statement that named it is the consequence.
    check(pf_DeepCheck::classify(one(std::string(PF_TEST_DATA) + PF_TEST_SYNTAX)) ==
              pf_DeepCheck::Cause::DataUnresolved,
          "a missing file beats a parse complaint about the line that named it");
}

void testTheZplSuffixIsWhatSplitsThem()
{
    // An include and a data file arrive through the SAME Zimpl call -- a master
    // resolves its includes out of the DATA files of the same request -- so the
    // NAME is the only thing that tells them apart.
    check(pf_DeepCheck::classify(one("Sub_01.zpl: No such file or directory\n")) ==
              pf_DeepCheck::Cause::IncludeUnresolved,
          "a .zpl name is an unresolved include");
    check(pf_DeepCheck::classify(one("subprobs.data: No such file or directory\n")) ==
              pf_DeepCheck::Cause::DataUnresolved,
          "a .data name is an unresolved data file");
    check(pf_DeepCheck::classify(one("choices.tbl: No such file or directory\n")) ==
              pf_DeepCheck::Cause::DataUnresolved,
          "any non-.zpl name is an unresolved data file");
    check(pf_DeepCheck::classify(one("weird.ZPL: No such file or directory\n")) ==
              pf_DeepCheck::Cause::DataUnresolved,
          "the suffix test is case-sensitive, which is what the filesystem is");
}

void testOther()
{
    check(pf_DeepCheck::classify(std::vector<std::string>()) == pf_DeepCheck::Cause::Other,
          "no diagnostics at all is Other, never a guess");
    check(pf_DeepCheck::classify(one("*** Error 105: Duplicate declaration of 'x'\n")) ==
              pf_DeepCheck::Cause::Other,
          "a Zimpl error that is none of the three shapes is Other");
    check(pf_DeepCheck::classify(one("\n\n")) == pf_DeepCheck::Cause::Other,
          "blank diagnostics are Other");
}

void testCauseText()
{
    check(std::string(pf_DeepCheck::causeText(pf_DeepCheck::Cause::Syntax)) == "syntax",
          "causeText(Syntax)");
    check(std::string(pf_DeepCheck::causeText(pf_DeepCheck::Cause::IncludeUnresolved)) ==
              "include_unresolved",
          "causeText(IncludeUnresolved)");
    check(std::string(pf_DeepCheck::causeText(pf_DeepCheck::Cause::DataUnresolved)) ==
              "data_unresolved",
          "causeText(DataUnresolved)");
    check(std::string(pf_DeepCheck::causeText(pf_DeepCheck::Cause::Other)) == "other",
          "causeText(Other)");
}

void testFirstDiagnosticLine()
{
    check(pf_DeepCheck::firstDiagnosticLine(one(PF_TEST_SYNTAX)) ==
              "*** Error 800: File Pf.zpl Line 3 : syntax error",
          "the first line of the syntax diagnostic is the one carrying the LINE NUMBER");
    check(pf_DeepCheck::firstDiagnosticLine(one(PF_TEST_INCLUDE)) ==
              "Missing_Child.zpl: No such file or directory",
          "the first line of the include diagnostic names the file");
    check(pf_DeepCheck::firstDiagnosticLine(one(PF_TEST_DATA)) ==
              "missing.data: No such file or directory",
          "the first line of the data diagnostic names the file");

    // THE VENDOR HASH MUST NOT REACH A MESSAGE. The bridge's closing line
    // carries the pinned Zimpl commit; taking the FIRST line is what keeps it
    // out, and this is the check that says so.
    check(pf_DeepCheck::firstDiagnosticLine(one(PF_TEST_SYNTAX)).find("zimpl=") ==
              std::string::npos,
          "the message never carries the pinned Zimpl commit");

    check(pf_DeepCheck::firstDiagnosticLine(one("\n\n   \nreal text\n")) == "real text",
          "leading blank and whitespace-only lines are skipped");
    check(pf_DeepCheck::firstDiagnosticLine(std::vector<std::string>()) ==
              "the compiler reported no diagnostic text",
          "a compile that failed silently still produces a message");

    // The backend may chunk its diagnostics however it likes; the classifier
    // and the message work over LINES, not over vector elements.
    std::vector<std::string> split;
    split.push_back("missing.data");
    split.push_back(": No such file or directory\n");
    check(pf_DeepCheck::classify(split) == pf_DeepCheck::Cause::Other,
          "a shape broken ACROSS two elements is not silently re-joined");

    std::vector<std::string> twoLines;
    twoLines.push_back("");
    twoLines.push_back("Missing_Child.zpl: No such file or directory\n");
    check(pf_DeepCheck::classify(twoLines) == pf_DeepCheck::Cause::IncludeUnresolved,
          "an empty leading element does not hide the diagnostic behind it");
}

//---------------------------------------------------------------------------
//  THE coverage.tsv DRIFT GUARD.
//
//  There are TWO copies of the proven-combination table and there have to be:
//  pf_DeepCheck::coverageTable() is compiled in, because a shipped pf_App must
//  not depend on a path inside a source tree, and tests/e2e/coverage.tsv is the
//  tool-readable copy the repair protocol points a caller at and that
//  run_document.sh --record-coverage appends to.
//
//  Nothing else keeps the two identical; this guard does. It compares FIELD
//  FOR FIELD and IN ORDER,
//  because a row's lane column is the evidence for the row and a guard that
//  ignored it would let a row lose its provenance silently.
//
//  IT FINDS THE FILE FROM __FILE__ rather than from a CMake definition or a
//  working directory: this target is compiled with an absolute source path, so
//  the repo root is this file's own path minus its known suffix. That keeps the
//  guard inside this one file.
//---------------------------------------------------------------------------

std::string repoRootFromThisFile()
{
    const std::string self = __FILE__;
    const std::string suffix = "/tests/unit/pf_DeepCheck_Tests.cpp";
    if (self.size() > suffix.size() &&
        self.compare(self.size() - suffix.size(), suffix.size(), suffix) == 0)
    {
        return self.substr(0, self.size() - suffix.size());
    }
    return std::string();
}

std::vector<std::string> splitOnTabs(const std::string& line)
{
    std::vector<std::string> fields;
    std::size_t start = 0U;
    while (true)
    {
        const std::size_t tab = line.find('\t', start);
        if (tab == std::string::npos) { fields.push_back(line.substr(start)); break; }
        fields.push_back(line.substr(start, tab - start));
        start = tab + 1U;
    }
    return fields;
}

void testTheCoverageTableMatchesTheTrackedFile()
{
    const std::string root = repoRootFromThisFile();
    check(!root.empty(), "the repo root is derivable from this file's own path");

    const std::string path = root + "/tests/e2e/coverage.tsv";
    std::ifstream input(path.c_str());
    check(input.is_open(), "tests/e2e/coverage.tsv opens");
    if (!input.is_open()) return;

    std::vector<std::vector<std::string> > tracked;
    std::string line;
    while (std::getline(input, line))
    {
        if (!line.empty() && line[line.size() - 1U] == '\r') line.erase(line.size() - 1U);
        if (line.empty() || line[0] == '#') continue;
        tracked.push_back(splitOnTabs(line));
    }

    const std::vector<pf_DeepCheck::CoverageRow>& compiled = pf_DeepCheck::coverageTable();

    {
        std::ostringstream what;
        what << "the tracked table and the compiled one have the same row count (tracked "
             << tracked.size() << ", compiled " << compiled.size() << ")";
        check(tracked.size() == compiled.size(), what.str().c_str());
    }
    if (tracked.size() != compiled.size()) return;

    for (std::size_t row = 0U; row < tracked.size(); ++row)
    {
        std::ostringstream what;
        what << "coverage.tsv row " << (row + 1U) << " has five tab-separated fields";
        check(tracked[row].size() == 5U, what.str().c_str());
        if (tracked[row].size() != 5U) continue;

        const char* const names[5] = {"depth", "shape", "engines", "placement", "lane"};
        const std::string fields[5] = {
            compiled[row].depth, compiled[row].shape, compiled[row].engines,
            compiled[row].placement, compiled[row].lane};
        for (std::size_t column = 0U; column < 5U; ++column)
        {
            std::ostringstream detail;
            detail << "coverage.tsv row " << (row + 1U) << " field '" << names[column]
                   << "' agrees with the compiled table (tracked '" << tracked[row][column]
                   << "', compiled '" << fields[column] << "')";
            check(tracked[row][column] == fields[column], detail.str().c_str());
        }
    }
}

//----------------------------------------------------------------------
// Z52. The arithmetic on the bh2 fixtures' shapes, as MPS text in
// the layout Zimpl writes (section headers at column 0, one-term rows for
// `subto theta_floor`, LO/UP bounds).
//----------------------------------------------------------------------

// neg-ben's leaf A: min -3 xa1 - 6 xa2 over xa >= 0, g >= 0 (no upper bound).
const char* const PF_TEST_NEGBEN_LEAF_A =
    "NAME        Leaf_A.zpl\n"
    "ROWS\n"
    " N  OBJECTIV\n"
    " G  a_need_1\n"
    " G  a_need_2\n"
    " L  a_cap\n"
    "COLUMNS\n"
    "    xa1       OBJECTIV  -3  a_need_1  1\n"
    "    xa1       a_cap     1\n"
    "    xa2       OBJECTIV  -6  a_need_2  1\n"
    "    xa2       a_cap     1\n"
    "    g1        a_need_1  2\n"
    "    g2        a_need_2  1\n"
    "RHS\n"
    "    RHS       a_need_1  4   a_need_2  3\n"
    "    RHS       a_cap     5\n"
    "ENDATA\n";

// neg-ben-bounded's leaf A: the same with xa1 <= 5 and xa2 <= 5.
const char* const PF_TEST_NEGBEN_BOUNDED_LEAF_A =
    "NAME        Leaf_A.zpl\n"
    "ROWS\n"
    " N  OBJECTIV\n"
    " L  a_cap\n"
    "COLUMNS\n"
    "    xa1       OBJECTIV  -3  a_cap     1\n"
    "    xa2       OBJECTIV  -6  a_cap     1\n"
    "RHS\n"
    "    RHS       a_cap     5\n"
    "BOUNDS\n"
    " UP BOUND     xa1       5\n"
    " UP BOUND     xa2       5\n"
    "ENDATA\n";

// neg-ben's leaf B: min 3 xb1 + 5 xb2, nonnegative.
const char* const PF_TEST_NEGBEN_LEAF_B =
    "NAME        Leaf_B.zpl\n"
    "ROWS\n"
    " N  OBJECTIV\n"
    " L  b_cap\n"
    "COLUMNS\n"
    "    xb1       OBJECTIV  3   b_cap     1\n"
    "    xb2       OBJECTIV  5   b_cap     1\n"
    "RHS\n"
    "    RHS       b_cap     5\n"
    "ENDATA\n";

// xxr5's leaf: min -x over x >= 0 (x <= g is a row, not a bound).
const char* const PF_TEST_XXR5_LEAF =
    "NAME        Leaf_A.zpl\n"
    "ROWS\n"
    " N  OBJECTIV\n"
    " L  cap\n"
    "COLUMNS\n"
    "    x         OBJECTIV  -1  cap       1\n"
    "    g         cap       -1\n"
    "RHS\n"
    "ENDATA\n";

// xxr1's leaf A: min xa over xa >= 0.
const char* const PF_TEST_XXR1_LEAF_A =
    "NAME        Leaf_A.zpl\n"
    "ROWS\n"
    " N  OBJECTIV\n"
    " G  a_r1\n"
    "COLUMNS\n"
    "    xa        OBJECTIV  1   a_r1      1\n"
    "    ga        a_r1      1\n"
    "RHS\n"
    "    RHS       a_r1      10\n"
    "ENDATA\n";

// A root master: pf_theta's floor authored as a bound AND a one-term row.
std::string masterWithThetaFloor(const char* boundLine, const char* rowRhs)
{
    std::string mps =
        "NAME        Pf.zpl\n"
        "ROWS\n"
        " N  OBJECTIV\n"
        " G  theta_floor\n"
        "COLUMNS\n"
        "    y1        OBJECTIV  1\n"
        "    pf_theta  OBJECTIV  1   theta_floor  1\n"
        "RHS\n";
    mps += std::string("    RHS       theta_floor  ") + rowRhs + "\n";
    mps += "BOUNDS\n";
    mps += boundLine;
    mps += " UP BOUND     y1        1\n"
           "ENDATA\n";
    return mps;
}

void testTheThetaFloorArithmetic()
{
    const double infinity = std::numeric_limits<double>::infinity();
    std::string unbounded;

    // neg-ben: leaf A's -3, -6 over columns unbounded above -> no provable floor.
    check(pf_DeepCheck::objectiveFloorOverBounds(PF_TEST_NEGBEN_LEAF_A, unbounded) == -infinity,
          "Z52: neg-ben leaf A has no provable floor (-3, -6 over unbounded columns)");
    check(unbounded == "xa1", "Z52: the unbounded negative direction is named (xa1)");
    check(pf_DeepCheck::objectiveFloorOverBounds(PF_TEST_NEGBEN_LEAF_B, unbounded) == 0.0 &&
          unbounded.empty(),
          "Z52: neg-ben leaf B's floor is 0 (nonnegative costs over nonnegative columns)");

    // neg-ben-bounded: -3*5 - 6*5 = -45, so the floor -1000 is provable.
    check(pf_DeepCheck::objectiveFloorOverBounds(PF_TEST_NEGBEN_BOUNDED_LEAF_A, unbounded) == -45.0,
          "Z52: neg-ben-bounded leaf A's floor is -45");

    // xxr5: -x over x >= 0 -> none.
    check(pf_DeepCheck::objectiveFloorOverBounds(PF_TEST_XXR5_LEAF, unbounded) == -infinity &&
          unbounded == "x",
          "Z52: xxr5's leaf has no provable floor (-x, x unbounded above)");

    // xxr1: nonnegative costs -> 0, so the floor 0 is provable.
    check(pf_DeepCheck::objectiveFloorOverBounds(PF_TEST_XXR1_LEAF_A, unbounded) == 0.0,
          "Z52: xxr1's leaf A's floor is 0");

    // The master's floor: the bound or the one-term row, whichever binds.
    check(pf_DeepCheck::columnFloor(masterWithThetaFloor("", "0"), "pf_theta") == 0.0,
          "Z52: Zimpl's default bound 0 and a row theta >= 0 -> floor 0");
    check(pf_DeepCheck::columnFloor(masterWithThetaFloor(" LO BOUND     pf_theta  -1000\n", "-1000"),
                                    "pf_theta") == -1000.0,
          "Z52: neg-ben-free's floor is -1000 (bound and row agree)");
    check(pf_DeepCheck::columnFloor(masterWithThetaFloor(" MI BOUND     pf_theta\n", "-7"),
                                    "pf_theta") == -7.0,
          "Z52: a row raises a free column's floor");
    {
        // A free theta with no row at all.
        const std::string free =
            "NAME        Pf.zpl\nROWS\n N  OBJECTIV\nCOLUMNS\n"
            "    pf_theta  OBJECTIV  1\nRHS\nBOUNDS\n MI BOUND     pf_theta\nENDATA\n";
        check(pf_DeepCheck::columnFloor(free, "pf_theta") == -infinity,
              "Z52: a free theta has no floor");
    }

    // The constant (the objective row's RHS is minus it) enters the floor.
    {
        const std::string constant =
            "NAME        Leaf.zpl\nROWS\n N  OBJECTIV\nCOLUMNS\n"
            "    x         OBJECTIV  2\nRHS\n    RHS       OBJECTIV  -10\nENDATA\n";
        check(pf_DeepCheck::objectiveFloorOverBounds(constant, unbounded) == 10.0,
              "Z52: an objective constant of 10 lifts the floor to 10");
    }
}

// Z52's floor keeps a small term beside two large ones that cancel: costs 1e16, -1 and -1e16 over a = 1, b in [0, 1],
// c = 1 (in that order) have the minimum 1e16 - 1 - 1e16 = -1, where a sum rounded at each step reads 0.
const char* const PF_TEST_CANCELLING_LEAF =
    "NAME        Leaf.zpl\n"
    "ROWS\n"
    " N  OBJECTIV\n"
    " L  cap\n"
    "COLUMNS\n"
    "    a         OBJECTIV  1e+16  cap       1\n"
    "    b         OBJECTIV  -1     cap       1\n"
    "    c         OBJECTIV  -1e+16 cap       1\n"
    "RHS\n"
    "    RHS       cap       3\n"
    "BOUNDS\n"
    " FX BOUND     a         1\n"
    " UP BOUND     b         1\n"
    " FX BOUND     c         1\n"
    "ENDATA\n";

void testTheCancellingFloorKeepsTheSmallTerm()
{
    std::string unbounded;
    const double floor = pf_DeepCheck::objectiveFloorOverBounds(PF_TEST_CANCELLING_LEAF, unbounded);
    std::printf("  the floor of 1e16 a - b - 1e16 c, a = 1, b in [0, 1], c = 1: %.17g\n", floor);
    check(floor <= -1.0 && floor >= -1.0 - 1.0e-9 && unbounded.empty(),
          "Z52: the floor of 1e16 a - b - 1e16 c is the box's minimum, -1, at or below it");
}

//---------------------------------------------------------------------------
// zimpl.second_objective's evidence, Zimpl's Warning 223.
//
// THE ONE CASE IN THIS FILE THAT COMPILES, and deliberately: the rule reads
// what the seam CAPTURED, so the proof is a real in-process compile of a root
// that includes a child template carrying its own objective (twoobj-dw's
// shape), through the same request the reviewer and the submission build.
//---------------------------------------------------------------------------
pf_StagingPlan::pf_StagingUnit secondObjectiveUnit(const std::string& templateBytes)
{
    pf_StagingPlan::pf_StagingUnit unit;
    unit.role              = pf_StagingPlan::NodeRole::RootMaster;
    unit.roleText          = "rmp";
    unit.serviceId         = 1038ULL;
    unit.moduleId          = 1ULL;
    unit.entryFileName     = "Pf.zpl";
    unit.entryBytes        =
        "var x real >= 1 <= 4;\n"
        "var y real >= 0 <= 4;\n"
        "minimize root_cost: 5 * x + y;\n"
        "include \"Tmpl.zpl\";\n";
    unit.conNameFormatFull = true;
    pf_StagingPlan::UnitFile tmpl;
    tmpl.logicalName = "Tmpl.zpl";
    tmpl.bytes       = templateBytes;
    unit.dataFiles.push_back(tmpl);
    return unit;
}

std::vector<std::string> secondObjectiveWarnings(const std::string& templateBytes)
{
    const pf_StagingPlan::pf_StagingUnit unit = secondObjectiveUnit(templateBytes);

    bool cacheHit = false;
    const pf_ZimplCompileResult compiled = pf_ZimplSeam::compile(
        pf_DeepCheck::compileRequestFor(unit, "review1_v3"),
        pf_ZimplBackendKind::InProcess, cacheHit);
    check(compiled.ok, "the unit compiles (Warning 223 is a warning, not an error)");

    std::vector<std::string> found;
    const std::vector<std::string> lines = pf_ZimplSeam::warningLines(compiled);
    for (std::size_t i = 0; i < lines.size(); ++i)
    {
        if (pf_ZimplSeam::isSecondObjectiveWarning(lines[i])) found.push_back(lines[i]);
    }
    return found;
}

void testTheSecondObjectiveIsCaptured()
{
    const std::vector<std::string> two = secondObjectiveWarnings(
        "subto link: x + y >= 2;\nminimize leaf_obj: y;\n");
    check(two.size() == 1U, "a template with its own objective raises ONE Warning 223");
    check(!two.empty() &&
          two[0] == "--- Warning 223: Objective function leaf_obj overwrites existing one",
          "the captured line is Zimpl's, quoted whole");

    check(secondObjectiveWarnings("subto link: x + y >= 2;\n").empty(),
          "the same root with the template's objective removed raises none");

    check(!pf_ZimplSeam::isSecondObjectiveWarning("--- Warning 172: Empty constraint ignored"),
          "another warning is not Warning 223");

    // Z54: THE DEEP REVIEW REFUSES IT at the compile it
    // performs -- the submission's staging pass reads text and compiles
    // nothing, so --deep is where Zimpl's own line is the evidence.
    const char* const z54 =
        "error [zimpl.second_objective] /resources/models/root_master/source: rmp 1038 Pf.zpl:"
        " Zimpl says \"--- Warning 223: Objective function leaf_obj overwrites existing one\"";
    for (int withObjective = 1; withObjective >= 0; --withObjective)
    {
        pf_StagingPlan::pf_StagingPlanResult plan;
        plan.units.push_back(secondObjectiveUnit(
            withObjective ? "subto link: x + y >= 2;\nminimize leaf_obj: y;\n"
                          : "subto link: x + y >= 2;\n"));
        plan.masterStatus.push_back(pf_StagingPlan::MarkerStatus::Ok);
        plan.masterModuleId.push_back(1ULL);
        std::map<unsigned long long, std::string> pointers;
        pointers[1ULL] = "/resources/models/root_master/source";
        pf_ProblemDefinition problem;
        pf_ProblemInput_Report report;
        const pf_DeepCheck::Result result =
            pf_DeepCheck::run(plan, pointers, "review1b_z54", problem, true, "", report);
        const std::string text = report.toText();
        if (withObjective)
        {
            check(result.rulesRefused == 1U && text.find(z54) != std::string::npos,
                  ("Z54: --deep refuses the unit, zimpl.second_objective at the unit's model, "
                   "quoting Warning 223 (got: " + text + ")").c_str());
        }
        else
        {
            check(result.rulesRefused == 0U &&
                      text.find("zimpl.second_objective") == std::string::npos,
                  "Z54: with the template's objective removed, --deep refuses nothing");
        }
    }
}

//---------------------------------------------------------------------------
// Z53, benders.root_epigraph_uncosted, on the compiled roots of
// the bh2 fixtures (zimpl -n cf -t mps, the reviewer's own form): notheta-ben's
// objective omits pf_theta, neg-ben-bounded's costs it at +1, and the third is
// neg-ben-bounded with `- pf_theta`.
//---------------------------------------------------------------------------
std::string z53RootMps(const char* thetaObjective)
{
    std::string mps =
        "NAME            Pf.zpl\n"
        "ROWS\n"
        " N  OBJECTIV\n"
        " L  shared@0\n"
        " G  theta_@1\n"
        "COLUMNS\n"
        "    MARK0000  'MARKER'                 'INTORG'\n"
        "    y1        OBJECTIV             1\n"
        "    y2        OBJECTIV             1\n"
        "    y2        shared@0             1\n"
        "    z1        OBJECTIV             1\n"
        "    z2        OBJECTIV             1\n"
        "    z2        shared@0             1\n"
        "    MARK0001  'MARKER'                 'INTEND'\n";
    if (thetaObjective != NULL)
        mps += std::string("    pf_theta  OBJECTIV    ") + thetaObjective + "\n";
    mps +=
        "    pf_theta  theta_@1             1\n"
        "RHS\n"
        "    RHS       shared@0             1\n"
        "BOUNDS\n"
        " LO BOUND     pf_theta             0\n"
        " PL BOUND     pf_theta\n"
        "ENDATA\n";
    return mps;
}

const char* const Z53_TBL =
    "zimpl\tv       0\ty1      \t\"y1\"\n"
    "zimpl\tv       1\ty2      \t\"y2\"\n"
    "zimpl\tv       2\tz1      \t\"z1\"\n"
    "zimpl\tv       3\tz2      \t\"z2\"\n"
    "zimpl\tv       4\tpf_theta\t\"pf_theta\"\n"
    "zimpl\tc       0\tshared@0\t\"shared_slot_\"\t0.0000000000000000e+00\n"
    "zimpl\tc       1\ttheta_@1\t\"theta_floor_\"\t0.0000000000000000e+00\n"
    "zimpl\to       0\troot_c@0\t\"root_cost\"\n";

std::size_t z53Refusals(const std::string& mps, bool resourceRoot, pf_ProblemInput_Report& report)
{
    pf_ProblemDefinition problem;
    problem.rootNodeId = "n0_root";
    pf_ProblemBoundarySpec boundary;
    boundary.id           = "b_root_to_a";
    boundary.parentNodeId = resourceRoot ? "n0_root" : "n1_mid";
    boundary.childNodeId  = "nb_leaf_a";
    boundary.paradigm     = pf_DecompositionParadigm::ResourceDirected;
    problem.boundaries[boundary.id] = boundary;
    if (!resourceRoot)
    {
        // Z46's shape: a PRICE root over a mid whose inner master costs its
        // epigraph at zero by rule. The root is not a resource master.
        pf_ProblemBoundarySpec above;
        above.id           = "b_root_to_mid";
        above.parentNodeId = "n0_root";
        above.childNodeId  = "n1_mid";
        above.paradigm     = pf_DecompositionParadigm::PriceDirected;
        problem.boundaries[above.id] = above;
    }

    pf_StagingPlan::pf_StagingPlanResult plan;
    pf_StagingPlan::pf_StagingUnit root;
    root.role     = pf_StagingPlan::NodeRole::RootMaster;
    root.moduleId = 7ULL;
    plan.units.push_back(root);

    std::map<unsigned long long, std::string> pointers;
    pointers[7ULL] = "/resources/models/root_master/source";
    return pf_DeepCheck::checkRootEpigraphCost(
        plan, problem, std::vector<std::string>(1, Z53_TBL), std::vector<std::string>(1, mps),
        pointers, report);
}

void testARootMustCostItsEpigraph()
{
    pf_ProblemInput_Report notheta;
    check(z53Refusals(z53RootMps(NULL), true, notheta) == 1U,
          "Z53: notheta-ben's root (pf_theta absent from the objective) is refused");
    check(notheta.diagnostics().size() == 1U &&
          notheta.diagnostics()[0].code == "benders.root_epigraph_uncosted" &&
          notheta.diagnostics()[0].pointer == "/resources/models/root_master/source" &&
          notheta.diagnostics()[0].message.find("zero (or none)") != std::string::npos &&
          notheta.diagnostics()[0].message.find("`+ pf_theta`") != std::string::npos,
          "Z53: one error at the root's model, naming the zero and the repair");

    pf_ProblemInput_Report negative;
    check(z53Refusals(z53RootMps("        -1"), true, negative) == 1U,
          "Z53: a NEGATIVE epigraph coefficient is refused by the same rule");
    check(negative.diagnostics().size() == 1U &&
          negative.diagnostics()[0].message.find("NEGATIVE coefficient (-1)") != std::string::npos,
          "Z53: and its message names the sign");

    pf_ProblemInput_Report bounded;
    check(z53Refusals(z53RootMps("         1"), true, bounded) == 0U && bounded.ok(),
          "Z53: neg-ben-bounded's root (+ pf_theta) is accepted");

    pf_ProblemInput_Report mid;
    check(z53Refusals(z53RootMps(NULL), false, mid) == 0U && mid.ok(),
          "Z53: a price root over a zero-cost mid is not this rule's (Z46's mid untouched)");
}

//---------------------------------------------------------------------------
// THE REVIEW READS EVERY ID. two-ids-ben's leaf A is
// hosted by two services whose narrowed data make them compile different
// models: 20058's declares the INTEGER column w$20058 (Z44), 20048's does not.
// A review reading explicitServiceIds[0] alone would accept [20048, 20058]
// and refuse [20058, 20048]; both orders are refused, with the same message.
//---------------------------------------------------------------------------
std::vector<std::string> integerRecourseRefusals(const std::vector<std::uint64_t>& leafAIds)
{
    const std::string dir = repoRootFromThisFile() + "/tests/fixtures/bh2/two-ids-ben";
    pf_ProblemInput_Options options;
    options.sourceRoot = dir;
    pf_ProblemDefinition problem;
    pf_ProblemInput_Report readReport;
    check(static_cast<bool>(pf_ProblemInput::readProblemFile(
              dir + "/definition.problem.json", problem, readReport, options)),
          "two-ids-ben reads");
    pf_ProblemServiceBindingSpec& leafA =
        problem.nodes.at("nb_leaf_a").services.at(pf_ServiceRole::ResourceSubproblem);
    leafA.placement.explicitServiceIds = leafAIds;

    // Leaf A's units, as the plan stages a resource leaf: unprefaced source
    // plus Z51's newline, its per_service_id collection narrowed to its id.
    pf_StagingPlan::pf_StagingPlanResult plan;
    for (std::size_t i = 0; i < leafAIds.size(); ++i)
    {
        std::ostringstream id;
        id << leafAIds[i];
        pf_StagingPlan::pf_StagingUnit unit;
        unit.role          = pf_StagingPlan::NodeRole::ResourceLeaf;
        unit.roleText      = "subprob";
        unit.serviceId     = leafAIds[i];
        unit.moduleId      = 5ULL;
        unit.entryFileName = id.str() + ".zpl";
        unit.entryBytes    = problem.models.at("leaf_a_model").source.resolvedContent + "\n";
        pf_StagingPlan::UnitFile ids;
        ids.logicalName = "leafa_ids.data";
        ids.bytes       = id.str();
        unit.dataFiles.push_back(ids);
        plan.units.push_back(unit);
    }
    std::map<unsigned long long, std::string> pointers;
    pointers[5ULL] = "/resources/models/leaf_a_model/source";

    pf_ProblemInput_Report report;
    (void)pf_DeepCheck::run(plan, pointers, problem.problemId, problem, true, std::string(), report);

    std::vector<std::string> messages;
    for (std::size_t d = 0; d < report.diagnostics().size(); ++d)
    {
        if (report.diagnostics()[d].code == "zimpl.integer_recourse_column")
            messages.push_back(report.diagnostics()[d].message);
    }
    return messages;
}

void testTheReviewReadsEveryId()
{
    std::vector<std::uint64_t> ab;
    ab.push_back(20048U); ab.push_back(20058U);
    std::vector<std::uint64_t> ba;
    ba.push_back(20058U); ba.push_back(20048U);

    const std::vector<std::string> first  = integerRecourseRefusals(ab);
    const std::vector<std::string> second = integerRecourseRefusals(ba);
    check(first.size() == 1U, "[20048, 20058] is refused (Z44 on the second id)");
    check(second.size() == 1U, "[20058, 20048] is refused too");
    check(!first.empty() && first[0].find("w$20058") != std::string::npos,
          "the refusal names 20058's integer column");
    check(first == second, "the same message whatever the order");
}

//---------------------------------------------------------------------------
// The block-plan rules at a PRICE ROOT, on the bh2 fixtures' own
// files. The root unit is staged as the plan stages it: Pf.zpl as the entry,
// the child template and subprobs.data as data, the children in block order
// (the staging's blocks.txt for the fixture).
//---------------------------------------------------------------------------
std::string readFixtureFile(const std::string& path)
{
    std::ifstream in(path.c_str(), std::ios::binary);
    check(static_cast<bool>(in), "a fixture file opens");
    std::ostringstream bytes;
    bytes << in.rdbuf();
    return bytes.str();
}

std::vector<pf_ProblemInput_Diagnostic> priceRootDiagnostics(
    const std::string&                  fixture,
    const std::vector<std::uint64_t>&   childIdsInBlockOrder)
{
    const std::string dir = repoRootFromThisFile() + "/tests/fixtures/bh2/" + fixture;
    pf_ProblemInput_Options options;
    options.sourceRoot = dir;
    pf_ProblemDefinition problem;
    pf_ProblemInput_Report readReport;
    check(static_cast<bool>(pf_ProblemInput::readProblemFile(
              dir + "/definition.problem.json", problem, readReport, options)),
          "the fixture document reads");

    pf_StagingPlan::pf_StagingUnit unit;
    unit.role          = pf_StagingPlan::NodeRole::RootMaster;
    unit.roleText      = "rmp";
    unit.serviceId     = 1038ULL;
    unit.moduleId      = 1ULL;
    unit.entryFileName = "Pf.zpl";
    unit.entryBytes    = readFixtureFile(dir + "/Pf.zpl");
    unit.conNameFormatFull = true;   // a master compiles with -n cf
    unit.orderedChildServiceIds.assign(childIdsInBlockOrder.begin(), childIdsInBlockOrder.end());
    pf_StagingPlan::UnitFile tmpl;
    tmpl.logicalName = "L0_sub.zpl";
    tmpl.bytes       = readFixtureFile(dir + "/L0_sub.zpl");
    unit.dataFiles.push_back(tmpl);
    pf_StagingPlan::UnitFile ids;
    ids.logicalName = "subprobs.data";
    ids.bytes       = readFixtureFile(dir + "/subprobs.data");
    unit.dataFiles.push_back(ids);

    pf_StagingPlan::pf_StagingPlanResult plan;
    plan.units.push_back(unit);
    std::map<unsigned long long, std::string> pointers;
    pointers[1ULL] = "/resources/models/root_master/source";

    pf_ProblemInput_Report report;
    (void)pf_DeepCheck::run(plan, pointers, problem.problemId, problem, true, std::string(), report);
    return report.diagnostics();
}

std::size_t countCode(const std::vector<pf_ProblemInput_Diagnostic>& diagnostics,
                      const std::string&                             code)
{
    std::size_t n = 0U;
    for (std::size_t d = 0; d < diagnostics.size(); ++d)
    {
        if (diagnostics[d].code == code) ++n;
    }
    return n;
}

//---------------------------------------------------------------------------
// Z22'S MIRROR IS THE PLAN'S TOKEN RULE. xxb1-idsub's
// leaves are 1005 and 10058; the row sub000_001_;10058; carries ONE child id,
// because 1005 is not a whole token of it. A substring mirror would refuse it
// with zimpl.row_spans_two_children -- the wrong message for a
// legal document whose optimum is 5.
//---------------------------------------------------------------------------
void testTheIdIsAWholeToken()
{
    std::vector<std::uint64_t> children;
    children.push_back(10058U); children.push_back(1005U);
    const std::vector<pf_ProblemInput_Diagnostic> d = priceRootDiagnostics("xxb1-idsub", children);
    check(countCode(d, "zimpl.row_spans_two_children") == 0U,
          "xxb1-idsub's rows each carry ONE child id (1005 is not in 10058)");
    check(countCode(d, "zimpl.block_unassigned") == 0U,
          "and the block generator routes every row");
    std::size_t errors = 0U;
    for (std::size_t i = 0; i < d.size(); ++i)
    {
        if (d[i].level == pf_ProblemInput_DiagnosticLevel::Error) ++errors;
    }
    check(errors == 0U, "xxb1-idsub is ACCEPTED at --deep");
}

//---------------------------------------------------------------------------
// zimpl.column_unblocked IS REACHABLE, AS AN ADVISORY.
// xxb5-rowless's BONUS[s] (cost -3) carries each child's id and appears in no
// row: the master's own column, named once per child id, and the document is
// still accepted. A master-only column WITHOUT an id in its name -- const-dw's
// objective constant, mo-dw's `extra`, xxb6-global's G -- is ordinary
// modelling and is not named.
//---------------------------------------------------------------------------
void testAColumnInNoBlockRowIsNamed()
{
    std::vector<std::uint64_t> children;
    children.push_back(20048U); children.push_back(20038U);

    const std::vector<pf_ProblemInput_Diagnostic> rowless =
        priceRootDiagnostics("xxb5-rowless", children);
    check(countCode(rowless, "zimpl.column_unblocked") == 2U,
          "xxb5-rowless names both BONUS columns");
    std::size_t advisories = 0U, errors = 0U;
    for (std::size_t i = 0; i < rowless.size(); ++i)
    {
        if (rowless[i].code != "zimpl.column_unblocked") continue;
        if (rowless[i].level == pf_ProblemInput_DiagnosticLevel::Advisory) ++advisories;
        if (rowless[i].level == pf_ProblemInput_DiagnosticLevel::Error) ++errors;
        check(rowless[i].message.find("BONUS$200") != std::string::npos,
              "the advisory names the column");
        check(rowless[i].pointer == "/resources/models/root_master/source",
              "at the master's model");
    }
    check(advisories == 2U && errors == 0U, "an ADVISORY, never a refusal");

    const char* const quiet[] = { "const-dw", "mo-dw", "xxb6-global" };
    for (std::size_t q = 0; q < 3U; ++q)
    {
        const std::vector<pf_ProblemInput_Diagnostic> d = priceRootDiagnostics(quiet[q], children);
        check(countCode(d, "zimpl.column_unblocked") == 0U,
              "a master-only column without a child id is not named");
    }
}

//---------------------------------------------------------------------------
// A COLUMN IN THE ROWS OF TWO BLOCKS IS REFUSED.
// twoblocks-dw's z sits in both leaves' per-child rows, so DIP marks it active
// in both blocks and each prices its own copy. smoke-d2-dw's P0 columns each
// sit in ONE child's row and in the master's rmp_001 -- the legal shape.
//---------------------------------------------------------------------------
void testAColumnInTwoBlocksIsRefused()
{
    std::vector<std::uint64_t> children;
    children.push_back(20048U); children.push_back(20038U);

    const std::vector<pf_ProblemInput_Diagnostic> two =
        priceRootDiagnostics("twoblocks-dw", children);
    check(countCode(two, "zimpl.column_spans_two_blocks") == 1U,
          "twoblocks-dw is refused once, for z");
    for (std::size_t i = 0; i < two.size(); ++i)
    {
        if (two[i].code != "zimpl.column_spans_two_blocks") continue;
        check(two[i].level == pf_ProblemInput_DiagnosticLevel::Error, "a refusal");
        check(two[i].message.find("column z ") != std::string::npos, "naming the column");
        check(two[i].message.find("block 20048") != std::string::npos &&
              two[i].message.find("block 20038") != std::string::npos,
              "and both blocks");
        check(two[i].message.find("rmp_* rows (Z29)") != std::string::npos,
              "with the repair");
        check(two[i].pointer == "/resources/models/root_master/source",
              "at the master's model");
    }

    const std::vector<pf_ProblemInput_Diagnostic> smoke =
        priceRootDiagnostics("smoke-d2-dw", children);
    check(countCode(smoke, "zimpl.column_spans_two_blocks") == 0U,
          "a column in one block's row and a master row is not refused (smoke-d2-dw)");

    std::vector<std::uint64_t> prefix;
    prefix.push_back(10058U); prefix.push_back(1005U);
    check(countCode(priceRootDiagnostics("xxb1-idsub", prefix),
                    "zimpl.column_spans_two_blocks") == 0U,
          "the token rule decides the blocks -- 1005 is not a block of 10058's rows");
}

} // namespace

//---------------------------------------------------------------------------
// A `<= 1` stub over a block whose subtree excludes the
// origin. originstub-mixed's tree staged as the plan stages it: the price root
// (Pf.zpl with the child template and subprobs.data), the resource mid 1048's
// master half (B1_master.zpl) over its leaf, and the leaf 20048 (Leaf_A.zpl,
// unprefaced plus Z51's newline). \p leafSource replaces the leaf's model.
//---------------------------------------------------------------------------
std::vector<pf_ProblemInput_Diagnostic> stubTreeDiagnostics(
    const std::string& fixture,
    const std::string& leafSource)
{
    const std::string dir = repoRootFromThisFile() + "/tests/fixtures/bh2/" + fixture;
    pf_ProblemInput_Options options;
    options.sourceRoot = dir;
    pf_ProblemDefinition problem;
    pf_ProblemInput_Report readReport;
    check(static_cast<bool>(pf_ProblemInput::readProblemFile(
              dir + "/definition.problem.json", problem, readReport, options)),
          "the fixture document reads");

    pf_StagingPlan::pf_StagingPlanResult plan;

    pf_StagingPlan::pf_StagingUnit root;
    root.role          = pf_StagingPlan::NodeRole::RootMaster;
    root.roleText      = "rmp";
    root.serviceId     = 1038ULL;
    root.moduleId      = 1ULL;
    root.entryFileName = "Pf.zpl";
    root.entryBytes    = readFixtureFile(dir + "/Pf.zpl");
    root.conNameFormatFull = true;
    root.orderedChildServiceIds.push_back(1048ULL);
    pf_StagingPlan::UnitFile tmpl;
    tmpl.logicalName = "L0_sub.zpl";
    tmpl.bytes       = readFixtureFile(dir + "/L0_sub.zpl");
    root.dataFiles.push_back(tmpl);
    pf_StagingPlan::UnitFile ids;
    ids.logicalName = "subprobs.data";
    ids.bytes       = readFixtureFile(dir + "/subprobs.data");
    root.dataFiles.push_back(ids);
    plan.units.push_back(root);

    pf_StagingPlan::pf_StagingUnit mid;
    mid.role          = pf_StagingPlan::NodeRole::MidMasterHalf;
    mid.roleText      = "rmp";
    mid.serviceId     = 1048ULL;
    mid.moduleId      = 2ULL;
    mid.entryFileName = "B1_master.zpl";
    mid.entryBytes    = readFixtureFile(dir + "/B1_master.zpl");
    mid.conNameFormatFull = true;
    mid.isMid         = true;
    mid.orderedChildServiceIds.push_back(20048ULL);
    plan.units.push_back(mid);

    pf_StagingPlan::pf_StagingUnit leaf;
    leaf.role          = pf_StagingPlan::NodeRole::ResourceLeaf;
    leaf.roleText      = "subprob";
    leaf.serviceId     = 20048ULL;
    leaf.moduleId      = 3ULL;
    leaf.entryFileName = "20048.zpl";
    leaf.entryBytes    = leafSource + "\n";
    plan.units.push_back(leaf);

    std::map<unsigned long long, std::string> pointers;
    pointers[1ULL] = "/resources/models/root_master/source";
    pointers[2ULL] = "/resources/models/master_l1/source";
    pointers[3ULL] = "/resources/models/leaf_a_model/source";

    pf_ProblemInput_Report report;
    (void)pf_DeepCheck::run(plan, pointers, problem.problemId, problem, true, std::string(), report);
    return report.diagnostics();
}

void testAStubOverAnOriginExcludingBlockIsRefused()
{
    const std::string leafA =
        readFixtureFile(repoRootFromThisFile() + "/tests/fixtures/bh2/originstub-mixed/Leaf_A.zpl");

    const std::vector<pf_ProblemInput_Diagnostic> refused =
        stubTreeDiagnostics("originstub-mixed", leafA);
    check(countCode(refused, "zimpl.stub_origin_infeasible") == 1U,
          "originstub-mixed is refused once, for block 1048");
    for (std::size_t i = 0; i < refused.size(); ++i)
    {
        if (refused[i].code != "zimpl.stub_origin_infeasible") continue;
        check(refused[i].message.find("block 1048") != std::string::npos,
              "the refusal names the block");
        check(refused[i].message.find("a_need") != std::string::npos,
              "the refusal names the leaf's row a_need, violated at x = 0");
        check(refused[i].message.find("== 1") != std::string::npos,
              "the refusal carries the repair");
        check(refused[i].pointer == "/resources/models/root_master/source",
              "the refusal points at the master that writes the stub");
    }

    // midres-cap: the same tree with the stub written `== 1` -- clean.
    check(countCode(stubTreeDiagnostics("midres-cap", leafA), "zimpl.stub_origin_infeasible") == 0U,
          "midres-cap (`== 1`) is clean");

    // A `<= 1` stub over a block that ADMITS the origin stays legal: the leaf's
    // need relaxed to xa + 2 g1 >= 0, so x = 0 satisfies every row and bound.
    std::string admitting = leafA;
    const std::string need = "subto a_need: xa + 2 * g1 >= 3;";
    const std::string::size_type at = admitting.find(need);
    check(at != std::string::npos, "the leaf's a_need row is where the fixture says");
    admitting.replace(at, need.size(), "subto a_need: xa + 2 * g1 >= 0;");
    check(countCode(stubTreeDiagnostics("originstub-mixed", admitting),
                    "zimpl.stub_origin_infeasible") == 0U,
          "a `<= 1` stub over a block that admits the origin is clean");
}

//---------------------------------------------------------------------------
// THE LIMITS TABLE. tests/fixtures/bh2/limits-resolve
// declares the template default 7 on tmpl_l0, binding B (nb_leaf_b, 20038) 3
// and binding A's instance 20048 -> 2: the table names each resolved value with
// its source and the node whose wait reads it. d2-dw-leaf-highs, which declares
// nothing, gets the same rows at their defaults of last resort.
//---------------------------------------------------------------------------
bool tableHas(const std::vector<std::string>& table, const std::string& row)
{
    for (std::size_t i = 0; i < table.size(); ++i)
    {
        if (table[i] == row) return true;
    }
    std::fprintf(stderr, "limits table lacks: %s\n", row.c_str());
    for (std::size_t i = 0; i < table.size(); ++i) std::fprintf(stderr, "  %s\n", table[i].c_str());
    return false;
}

void testTheLimitsTable()
{
    const char* fixtures[2] = {"/tests/fixtures/bh2/limits-resolve", "/tests/fixtures/bhs/d2-dw-leaf-highs"};
    for (int f = 0; f < 2; ++f)
    {
        const std::string dir = repoRootFromThisFile() + fixtures[f];
        pf_ProblemInput_Options options;
        options.sourceRoot = dir;
        pf_ProblemDefinition problem;
        pf_ProblemInput_Report readReport;
        check(static_cast<bool>(pf_ProblemInput::readProblemFile(
                  dir + "/definition.problem.json", problem, readReport, options)),
              "the fixture reads");
        const std::vector<std::string> table = pf_DeepCheck::limitsTable(problem);
        for (std::size_t i = 0; i < table.size(); ++i) std::printf("      %s\n", table[i].c_str());
        const std::string header = "PF_LIMITS_TABLE rows=3 ";
        check(!table.empty() && table[0].compare(0, header.size(), header) == 0 && table.size() == 4U,
              "one header and three rows (two replies, the root's readiness)");
        const bool declared = (f == 0);
        check(tableHas(table, std::string("PF_LIMITS node=nb_leaf_a role=priceSubproblem service_id=20048"
                                          " key=replyTimeoutSeconds value=") +
                                  (declared ? "2 source=instance" : "600 source=environment") +
                                  " read_by=n0_root"),
              "20048's reply limit, its source, read by the root");
        check(tableHas(table, std::string("PF_LIMITS node=nb_leaf_b role=priceSubproblem service_id=20038"
                                          " key=replyTimeoutSeconds value=") +
                                  (declared ? "3 source=binding" : "600 source=environment") +
                                  " read_by=n0_root"),
              "20038's reply limit, its source, read by the root");
        check(tableHas(table, "PF_LIMITS node=n0_root role=priceMaster service_id=1038"
                              " key=readinessSeconds value=1200 source=environment read_by=n0_root"),
              "the root's readiness at its default of last resort (the key pf.hosting.ready_timeout_s)");
    }
}

//---------------------------------------------------------------------------
// THE TIME LIMITS' ROWS, THE DERIVED REPLY
// ROW AND THE WINDOW WARNING. limits-engine's highs document declares the
// leaf's engine limit 2 and no reply limit, so the root's row for it is
// derived, 2 + 12 (the 120 s window's margin); highs_reply10 declares 10,
// and declared beats derived. limits-innertime's binding document declares
// the mid's inner limit 2 and its leaf's engine limit 2: both derive.
// limits-reply-resource's resource child declares a reply limit its root
// reads. limits-reply at 900 under its 120 s window draws
// limits.exceeds_window; at its own 3 it does not.
//---------------------------------------------------------------------------
pf_ProblemDefinition readLimitsDocument(const std::string& fixture, const std::string& file)
{
    const std::string dir = repoRootFromThisFile() + "/tests/fixtures/bh2/" + fixture;
    pf_ProblemInput_Options options;
    options.sourceRoot = dir;
    pf_ProblemDefinition problem;
    pf_ProblemInput_Report readReport;
    check(static_cast<bool>(pf_ProblemInput::readProblemFile(dir + "/" + file, problem, readReport, options)),
          ("" + fixture + "/" + file + " reads").c_str());
    return problem;
}

void testTheTimeLimitRows()
{
    {
        const std::vector<std::string> table =
            pf_DeepCheck::limitsTable(readLimitsDocument("limits-engine", "highs.problem.json"));
        check(tableHas(table, "PF_LIMITS node=nb_leaf_a role=priceSubproblem service_id=20048"
                              " key=engineTimeLimitSeconds value=2 source=binding read_by=nb_leaf_a"),
              "the leaf's engine limit, read by the leaf itself");
        check(tableHas(table, "PF_LIMITS node=nb_leaf_a role=priceSubproblem service_id=20048"
                              " key=replyTimeoutSeconds value=14 source=derived read_by=n0_root"),
              "no reply limit declared -- the root waits 2 + 12, derived");
    }
    {
        const std::vector<std::string> table =
            pf_DeepCheck::limitsTable(readLimitsDocument("limits-engine", "highs_reply10.problem.json"));
        check(tableHas(table, "PF_LIMITS node=nb_leaf_a role=priceSubproblem service_id=20048"
                              " key=replyTimeoutSeconds value=10 source=binding read_by=n0_root"),
              "a declared reply limit beats the derived one");
    }
    {
        const std::vector<std::string> table =
            pf_DeepCheck::limitsTable(readLimitsDocument("limits-innertime", "binding.problem.json"));
        check(tableHas(table, "PF_LIMITS node=n1_mid role=priceMaster service_id=1048"
                              " key=innerTimeLimitSeconds value=2 source=binding read_by=n1_mid"),
              "the mid's inner time limit, read by the mid");
        check(tableHas(table, "PF_LIMITS node=n1_mid role=priceSubproblem service_id=1048"
                              " key=replyTimeoutSeconds value=14 source=derived read_by=n0_root"),
              "the root's wait for the mid derives from the mid's inner limit");
        check(tableHas(table, "PF_LIMITS node=nb_leaf_a role=priceSubproblem service_id=20048"
                              " key=replyTimeoutSeconds value=14 source=derived read_by=n1_mid"),
              "the mid's wait for its leaf derives from the leaf's engine limit");
    }
    {
        // The document's limit caps a mid that
        // declares none -- the row names the document; a binding's own
        // limit keeps its row, and a document declaring none prints none.
        const std::vector<std::string> table =
            pf_DeepCheck::limitsTable(readLimitsDocument("limits-innertime", "document.problem.json"));
        check(tableHas(table, "PF_LIMITS node=n1_mid role=priceMaster service_id=1048"
                              " key=innerTimeLimitSeconds value=2 source=document read_by=n1_mid"),
              "the document's limit is the undeclared mid's inner limit, read by the mid");
        const std::vector<std::string> declared =
            pf_DeepCheck::limitsTable(readLimitsDocument("limits-innertime", "binding.problem.json"));
        check(!tableHas(declared, "PF_LIMITS node=n1_mid role=priceMaster service_id=1048"
                                  " key=innerTimeLimitSeconds value=2 source=document read_by=n1_mid"),
              "a document declaring no limit prints no document row");
    }
    {
        // A remote resource leaf's engine limit is
        // read by the leaf's own recourse solve, and with no reply limit its
        // resource master waits it plus one margin (derived).
        const std::vector<std::string> table =
            pf_DeepCheck::limitsTable(readLimitsDocument("limits-reply-resource", "engine.problem.json"));
        check(tableHas(table, "PF_LIMITS node=nb_leaf_a role=resourceSubproblem service_id=20048"
                              " key=engineTimeLimitSeconds value=2 source=binding read_by=nb_leaf_a"),
              "a resource leaf's engine limit, read by the leaf itself");
        check(tableHas(table, "PF_LIMITS node=nb_leaf_a role=resourceSubproblem service_id=20048"
                              " key=replyTimeoutSeconds value=14 source=derived read_by=n0_root"),
              "no reply limit declared -- the resource root waits 2 + 12, derived");
    }
    {
        const std::vector<std::string> table =
            pf_DeepCheck::limitsTable(readLimitsDocument("limits-reply-resource", "definition.problem.json"));
        check(tableHas(table, "PF_LIMITS node=nb_leaf_a role=resourceSubproblem service_id=20048"
                              " key=replyTimeoutSeconds value=3 source=binding read_by=n0_root"),
              "a resource child's declared reply limit is read by its resource master");
        check(tableHas(table, "PF_LIMITS node=nb_leaf_b role=resourceSubproblem service_id=20038"
                              " key=replyTimeoutSeconds value=600 source=environment read_by=none"),
              "an undeclared resource child's row is unchanged");
    }
    {
        pf_ProblemDefinition problem = readLimitsDocument("limits-reply", "definition.problem.json");
        pf_ProblemInput_Report quiet;
        check(pf_DeepCheck::reportLimitsExceedingWindow(problem, quiet) == 0U
                  && countCode(quiet.diagnostics(), "limits.exceeds_window") == 0U,
              "a reply limit of 3 under a 120 s window draws no warning");
        problem.nodes.at("nb_leaf_a").services.at(pf_ServiceRole::PriceSubproblem)
            .solver.limits.values.replyTimeoutSeconds = 900U;
        pf_ProblemInput_Report warned;
        check(pf_DeepCheck::reportLimitsExceedingWindow(problem, warned) == 1U
                  && countCode(warned.diagnostics(), "limits.exceeds_window") == 1U,
              "a reply limit of 900 under a 120 s window draws limits.exceeds_window, once");
        check(warned.ok() && warned.errorCount() == 0U,
              "the warning is no error -- the exit is unchanged");
        problem.execution.results.waitSeconds = 0U;
        pf_ProblemInput_Report unbounded;
        check(pf_DeepCheck::reportLimitsExceedingWindow(problem, unbounded) == 0U,
              "a window of 0 bounds nothing and warns of nothing");
    }
}

//---------------------------------------------------------------------------
// THE COVERAGE ADVISORY IS AN ADVISORY. The deep
// inventory's four-level document (depth_four_level_advisory) through run():
// its coverage.unproven_shape item at /topology carries the Advisory level --
// printed `advisory [coverage.unproven_shape] /topology: ...`
// -- and, like every advisory, moves no count an exit status is decided from.
//---------------------------------------------------------------------------
void testTheCoverageAdvisoryIsAnAdvisory()
{
    const std::string dir =
        repoRootFromThisFile() + "/tests/fixtures/deep_adversarial/depth_four_level_advisory";
    pf_ProblemInput_Options options;
    options.sourceRoot = dir;
    pf_ProblemDefinition problem;
    pf_ProblemInput_Report readReport;
    check(static_cast<bool>(pf_ProblemInput::readProblemFile(
              dir + "/case.problem.json", problem, readReport, options)),
          "the depth-four document reads");

    pf_StagingPlan::pf_StagingPlanResult plan;
    std::map<unsigned long long, std::string> pointers;
    pf_ProblemInput_Report report;
    (void)pf_DeepCheck::run(plan, pointers, problem.problemId, problem, false, std::string(), report);

    std::size_t advisories = 0U, others = 0U;
    for (std::size_t i = 0; i < report.diagnostics().size(); ++i)
    {
        const pf_ProblemInput_Diagnostic& d = report.diagnostics()[i];
        if (d.code != "coverage.unproven_shape" || d.pointer != "/topology") continue;
        if (d.level == pf_ProblemInput_DiagnosticLevel::Advisory) ++advisories;
        else ++others;
    }
    check(advisories == 1U && others == 0U,
          "the depth item is coverage.unproven_shape at /topology, level Advisory");
    check(report.toText().find("advisory [coverage.unproven_shape] /topology:") != std::string::npos,
          "it prints as `advisory [coverage.unproven_shape] /topology:`");
    check(report.errorCount() == 0U && report.warningCount() == 0U && !report.hasWarnings(),
          "and it is counted neither as an error nor as a warning (rc never moves)");
}

int main(int argc, char** argv)
{
    // a case named on the command line runs alone
    if (argc > 1 && std::string(argv[1]) == "cancelling_floor")
    {
        testTheCancellingFloorKeepsTheSmallTerm();
        std::printf("cancelling_floor passed\n");
        return 0;
    }
    if (argc > 1)
    {
        std::printf("unknown case '%s'\n", argv[1]);
        return 1;
    }
    testTheThreeRealDiagnostics();
    testTheRuleOrder();
    testTheZplSuffixIsWhatSplitsThem();
    testOther();
    testCauseText();
    testFirstDiagnosticLine();
    testTheCoverageTableMatchesTheTrackedFile();
    testTheThetaFloorArithmetic();   // Z52
    testTheCancellingFloorKeepsTheSmallTerm();   // Z52's sum
    testTheSecondObjectiveIsCaptured();
    testARootMustCostItsEpigraph();       // Z53
    testTheReviewReadsEveryId();
    testTheIdIsAWholeToken();             // Z22's mirror
    testAColumnInNoBlockRowIsNamed();
    testAColumnInTwoBlocksIsRefused();    // Z57
    testAStubOverAnOriginExcludingBlockIsRefused();
    testTheLimitsTable();
    testTheTimeLimitRows();
    testTheCoverageAdvisoryIsAnAdvisory();

    std::printf("pf_DeepCheck tests passed (%d checks)\n", g_Checks);
    return 0;
}
