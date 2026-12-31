//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// Unit tests for pf_BlockPlan -- the name-to-block rules.
//
// THE ORACLES ARE CHECKED-IN RUNTIME OUTPUT, not hand computations of the same
// rules. tests/fixtures/pf002_Pf.{tbl,mps,block} is a captured RMP setup, and
// tests/fixtures/pf003m/M_rmp.{tbl,mps,block} is the pf003m MID's,
// regenerated. Feeding the two inputs back in and comparing the third is
// therefore a real round trip rather than a restatement.
//
// The plan lives outside pf_RmpService_Solver_Manager, whose header drags in
// DIP and OpenDDS; inside it, the only way to exercise these rules would be
// to stand up a constellation and read a file out of /dev/shm before the
// service unlinked it.
//
// This target links neither DDS nor DIP nor the Zimpl compiler, as its link
// line asserts.

#include "pf_BlockPlan.h"

#include <cstdio>
#include <cstdlib>
#include <utility>
#include <iostream>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{

int g_Checks = 0;

const char* const kFixtures = PF_BLOCKPLAN_FIXTURE_DIR;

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

std::string readFile(const std::string& path)
{
    std::string bytes;

    FILE* const fp = std::fopen(path.c_str(), "rb");
    if (fp == NULL)
    {
        std::cerr << "FAIL: could not open fixture " << path << "\n";
        std::abort();
    }

    char   buf[8192];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), fp)) > 0)
        bytes.append(buf, n);

    std::fclose(fp);
    return bytes;
}

pf_BlockPlan::Names rmpNames()
{
    pf_BlockPlan::Names names;
    names.tbl    = "Pf.tbl";
    names.subIds = "subprobs.data";
    names.mps    = "Pf.mps";
    names.block  = "Pf.block";
    return names;
}

/// One call, with every output default-constructed. Returns the unit's own
/// verdict so a test can assert a refusal as easily as a success.
struct Run
{
    bool                                          ok;
    std::string                                   blockText;
    std::unordered_map<std::string, int>          fn_2_col;
    std::unordered_map<std::string, std::string>  abbr_2_fn;
    std::set<std::string>                         unblocked;
    std::unordered_map<int, std::vector<pfDecomp_ns::IdxAndFn> > redCostX;
    pf_BlockPlan::Refusal                         refusal;
};

Run runPlan(
    const std::string& tbl,
    const std::string& subIds,
    bool               subIdsPresent,
    const std::string& mps,
    const std::unordered_map<unsigned long long, int>& blocks)
{
    Run r;
    r.ok = pf_BlockPlan::generate(
        tbl, subIds, subIdsPresent, mps, blocks, rmpNames(),
        r.blockText, r.fn_2_col, r.abbr_2_fn, r.unblocked, r.redCostX, r.refusal);
    return r;
}

//---------------------------------------------------------------------------
// THE pf002 SEED PAIR -- a faithful capture, asserted BYTE-EQUAL.
//
// The block map is read off the oracle rather than invented: pf002_Pf.block
// gives block 0 the row list ending "10 7", block 1 the list ending "11 8" and
// block 2 the list ending "12 9", and pf002_Pf.tbl's rows 7, 8 and 9 are
// sub000_001_ for 10058, 10048 and 10038 respectively. So the arrival order
// the wire listener recorded is 10058, 10048, 10038 -- which is also the
// order subprobs.data lists them in.
//---------------------------------------------------------------------------
void testPf002SeedPair()
{
    const std::string dir = std::string(kFixtures) + "/";

    const std::string tbl   = readFile(dir + "pf002_Pf.tbl");
    const std::string mps   = readFile(dir + "pf002_Pf.mps");
    const std::string block = readFile(dir + "pf002_Pf.block");

    // The subproblem id collection exactly as the runtime staged it -- the
    // bytes are frozen in tests/fixtures/staging_parity/flat_pf002/golden/
    // 1038_rmp/data/subprobs.data.
    const std::string subIds = "10058\n10048\n10038";

    std::unordered_map<unsigned long long, int> blocks;
    blocks[10058ULL] = 0;
    blocks[10048ULL] = 1;
    blocks[10038ULL] = 2;

    const Run r = runPlan(tbl, subIds, true, mps, blocks);

    check(r.ok, "pf002: the seed pair generates a block plan");
    checkEqual(r.blockText, block,
        "pf002: the generated .block is BYTE-EQUAL to the committed capture");

    // Z28 -- a column belonging to no block is the master's own. That is
    // decided by the ROWS a column appears in, as DIP decides
    // it: pf002's GB_LEAST, and its three PATH_SELECTOR$<id> columns too --
    // each carries a child's id in its name, but in this master's model it
    // appears only in rmp* rows (rmp_002_ and the big-M rows linking it to
    // GB_LEAST), so DIP holds it master-only, and so does the plan, whatever
    // child id its name carries. The pf002 lane's figures are the same either
    // way (objective 5.33, 8 generate-vars, the path lengths).
    check(r.unblocked.size() == 4U, "pf002: four columns in no block row");
    check(r.unblocked.count("GB_LEAST") == 1U,
        "pf002: GB_LEAST is the master's own column");
    check(r.unblocked.count("PATH_SELECTOR$10058") == 1U &&
          r.unblocked.count("PATH_SELECTOR$10048") == 1U &&
          r.unblocked.count("PATH_SELECTOR$10038") == 1U,
        "pf002: each PATH_SELECTOR (only in rmp* rows) is the master's own column");

    // Z26 -- every abbreviated MPS column resolved through the .tbl, so
    // fn_2_col is populated and keyed by FULL name.
    check(!r.fn_2_col.empty(), "pf002: fn_2_col is populated");
    check(r.fn_2_col.count("PATH_SELECTOR$10058") == 1U,
        "pf002: fn_2_col is keyed by full name");
    check(r.abbr_2_fn.count("PATH_S@3") == 1U,
        "pf002: abbr_2_fn maps the Zimpl abbreviation");
    checkEqual(r.abbr_2_fn.at("PATH_S@3"), "PATH_SELECTOR$10058",
        "pf002: and maps it to the unquoted full name");

    // Three children, three reduced-cost index blocks, and NO master column
    // reaches any of them (never broadcast). The indexes hold the block
    // columns alone -- with GB_LEAST broadcast into each and each child's
    // PATH_SELECTOR they would hold 59, 59 and 63 entries.
    check(r.redCostX.size() == 3U, "pf002: one redCostX block per child");
    const std::size_t expectedSize[3] = { 57U, 57U, 61U };
    for (int blk = 0; blk < 3; blk++)
    {
        bool sawMasterColumn = false;
        const std::vector<pfDecomp_ns::IdxAndFn>& v = r.redCostX.at(blk);
        for (std::size_t i = 0; i < v.size(); i++)
        {
            std::string fn = v[i].fn;
            if (fn.size() >= 2U && fn[0] == '"') fn = fn.substr(1, fn.size() - 2U);
            if (r.unblocked.count(fn) != 0U) sawMasterColumn = true;
        }
        check(!sawMasterColumn, "pf002: no master column is in a child's index");
        check(v.size() == expectedSize[blk], "pf002: 57, 57 and 61 block columns");
    }
}

//---------------------------------------------------------------------------
// THE pf003m MID -- M_rmp.tbl / M_rmp.mps in, M_rmp.block out.
//
// A MEASURED DIFFERENCE IS PINNED HERE. The committed
// tests/fixtures/pf003m/M_rmp.block is NOT byte-faithful to what
// genBlockFile() produces. It differs in exactly two ways and in no other
// byte:
//
//   1. TRAILING SPACE. The generator writes each row as
//      `to_string(row) + " "` and then appends the newline, so a row list
//      always ends "<row> \n". The runtime-captured
//      tests/fixtures/pf002_Pf.block has it ("... 13 10 7 \n"); M_rmp.block
//      does not -- its bytes are "0 1\n8\n1 1\n9\n".
//   2. RECORD ORDER. The generator emits one record per entry of a LOCAL
//      unordered_map<unsigned long long,int> keyed by service id, so the
//      block records come out in that map's iteration order -- for these two
//      ids, block 1 before block 0. M_rmp.block is sorted ascending by block
//      number.
//
// Both point the same way: M_rmp.block is REGENERATED
// (mid_node_runtime.md s4b.1, "M_rmp.mps, M_rmp.tbl and M_rmp.block were
// regenerated"), and the regeneration is not a capture. The block-to-rows
// ASSOCIATION it records is nevertheless correct, and that association is
// what the fixture is an oracle for -- pf_MidPricing reads the mapping, not
// the byte layout.
//
// The fixture is NOT edited to match. R6 puts it out of reach, and a golden
// that disagrees is a fact to explain rather than a file to update. So the
// discrepancy is asserted EXACTLY: the generated bytes are pinned literally,
// and the committed bytes are shown to be those same bytes with the two named
// transformations applied. Any OTHER change to the generator fails this case.
//---------------------------------------------------------------------------
std::string dropSpaceBeforeNewline(const std::string& text)
{
    std::string out;
    for (std::size_t i = 0; i < text.size(); i++)
    {
        if (text[i] == ' ' && i + 1 < text.size() && text[i + 1] == '\n')
            continue;
        out.push_back(text[i]);
    }
    return out;
}

/// A .block file is a sequence of two-line records: "<blk> <count>\n<rows>\n".
/// Sort them ascending by block number, leaving each record's bytes alone.
std::string sortBlockRecords(const std::string& text)
{
    std::vector<std::string> lines;
    std::string current;
    for (std::size_t i = 0; i < text.size(); i++)
    {
        current.push_back(text[i]);
        if (text[i] == '\n') { lines.push_back(current); current.clear(); }
    }
    if (!current.empty()) lines.push_back(current);

    std::vector<std::pair<long, std::string> > records;
    for (std::size_t i = 0; i + 1 < lines.size(); i += 2)
    {
        records.push_back(std::make_pair(
            std::strtol(lines[i].c_str(), NULL, 10), lines[i] + lines[i + 1]));
    }

    // Two or three records; an insertion sort keeps the helper honest about
    // how little it is doing.
    for (std::size_t i = 1; i < records.size(); i++)
    {
        for (std::size_t j = i; j > 0 && records[j - 1].first > records[j].first; j--)
        {
            const std::pair<long, std::string> tmp = records[j - 1];
            records[j - 1] = records[j];
            records[j]     = tmp;
        }
    }

    std::string out;
    for (std::size_t i = 0; i < records.size(); i++) out += records[i].second;
    return out;
}

void testPf003mMid()
{
    const std::string dir = std::string(kFixtures) + "/pf003m/";

    const std::string tbl   = readFile(dir + "M_rmp.tbl");
    const std::string mps   = readFile(dir + "M_rmp.mps");
    const std::string block = readFile(dir + "M_rmp.block");

    // The MID's own children, under the bare name subprobs.data. These bytes
    // are tests/fixtures/pf003m/inner/subprobs.data, and they are frozen in
    // tests/fixtures/staging_parity/nested_pf003m/golden/1048_rmp/data/.
    const std::string subIds = "10048\n10038\n";

    // Read off the oracle: M_rmp.block gives block 0 the row list "8" and
    // block 1 the row list "9"; M_rmp.tbl's row 8 is sub000_001_;10038; and
    // row 9 is sub000_001_;10048;.
    std::unordered_map<unsigned long long, int> blocks;
    blocks[10038ULL] = 0;
    blocks[10048ULL] = 1;

    const Run r = runPlan(tbl, subIds, true, mps, blocks);

    check(r.ok, "pf003m: the mid's artifacts generate a block plan");

    // (1) The generator's own bytes, pinned literally: block 1 first, and a
    //     trailing space on each row list.
    checkEqual(r.blockText, "1 1\n9 \n0 1\n8 \n",
        "pf003m: the generated .block, byte for byte");

    // (2) The committed file is those bytes, sorted by block number and with
    //     the row-list trailing spaces removed. Nothing else differs.
    checkEqual(sortBlockRecords(dropSpaceBeforeNewline(r.blockText)), block,
        "pf003m: PINNED FINDING -- the committed M_rmp.block equals the "
        "generated text sorted by block number with the row-list trailing "
        "spaces removed, and differs in no other byte");

    // (3) The ASSOCIATION the fixture is an oracle for is exactly right:
    //     block 0 holds row 8 (the 10038 row) and block 1 holds row 9 (the
    //     10048 row), which is what pf_MidPricing depends on.
    checkEqual(sortBlockRecords(r.blockText), "0 1\n8 \n1 1\n9 \n",
        "pf003m: block 0 <- row 8 (10038), block 1 <- row 9 (10048)");

    // Z28 at a MID: a column belonging to no block is an INTERFACE column,
    // one the mid's parent prices and the mid reports on. pf003m's mid has
    // three, and this is the property pf_MidPricing's reply key set depends
    // on.
    check(r.unblocked.size() == 3U, "pf003m: the mid has three interface columns");
    check(r.unblocked.count("PICK$1048$m1") == 1U, "pf003m: interface column m1");
    check(r.unblocked.count("PICK$1048$m2") == 1U, "pf003m: interface column m2");
    check(r.unblocked.count("PICK$1048$m3") == 1U, "pf003m: interface column m3");

    // The mid's two children each get a reduced-cost index block.
    check(r.redCostX.size() == 2U, "pf003m: one redCostX block per cell");

    // Z25 -- full names reach fn_2_col unquoted.
    check(r.fn_2_col.count("CPICK$10048$p1") == 1U,
        "pf003m: a cell's column is keyed by full name");
    check(r.fn_2_col.count("PICK$1048$m1") == 1U,
        "pf003m: an interface column is in fn_2_col too");
}

//---------------------------------------------------------------------------
// THE REFUSALS. Each asserts that the unit still says no in the same place
// the inlined code said no.
//---------------------------------------------------------------------------
void testRefusals()
{
    // A .tbl whose only subproblem row names an id that is in NO collection.
    // Z-rule: "A non-RMP constraint row does not contain a recognized
    // subproblem service ID."
    {
        const std::string tbl =
            "zimpl\tv       0\tX@0\t\"X$10048\"\n"
            "zimpl\tc       0\tsub000@0\t\"sub000_001_;77777;\"\t0.0e+00\n";
        const std::string mps = "NAME\nCOLUMNS\n    X@0  sub000@0  1\nRHS\n";

        std::unordered_map<unsigned long long, int> blocks;
        blocks[10048ULL] = 0;

        const Run r = runPlan(tbl, "10048\n", true, mps, blocks);

        check(!r.ok, "a row naming no known service id is refused");
    }

    // Z23 -- an id that IS in subprobs.data but has NO block assignment.
    // This is the rule mid_node_runtime.md s4b.1 recorded as authoring
    // defect 2, seen from the code side.
    {
        const std::string tbl =
            "zimpl\tv       0\tX@0\t\"X$10048\"\n"
            "zimpl\tc       0\tsub000@0\t\"sub000_001_;10048;\"\t0.0e+00\n";
        const std::string mps = "NAME\nCOLUMNS\n    X@0  sub000@0  1\nRHS\n";

        const std::unordered_map<unsigned long long, int> noBlocks;

        const Run r = runPlan(tbl, "10048\n", true, mps, noBlocks);

        check(!r.ok, "Z23: an id with no block assignment is refused");
    }

    // An empty .tbl.
    {
        std::unordered_map<unsigned long long, int> blocks;
        blocks[10048ULL] = 0;

        const Run r = runPlan("", "10048\n", true, "NAME\n", blocks);

        check(!r.ok, "an empty table file is refused");
    }

    // subprobs.data absent -- the flag, not the emptiness, is what decides.
    {
        std::unordered_map<unsigned long long, int> blocks;
        blocks[10048ULL] = 0;

        const Run r = runPlan("zimpl\tv 0\tX@0\t\"X$10048\"\n", "", false,
                              "NAME\n", blocks);

        check(!r.ok, "an absent subproblem service-ID file is refused");
    }

    // Z25 -- a full name that opens with a quote and does not close it.
    {
        const std::string tbl = "zimpl\tv       0\tX@0\t\"X$10048\n";

        std::unordered_map<unsigned long long, int> blocks;
        blocks[10048ULL] = 0;

        const Run r = runPlan(tbl, "10048\n", true, "NAME\nCOLUMNS\nRHS\n", blocks);

        check(!r.ok, "Z25: an unbalanced quote in a full name is refused");
    }

    // Z26 -- an abbreviated MPS column that the .tbl does not declare.
    {
        const std::string tbl =
            "zimpl\tv       0\tX@0\t\"X$10048\"\n"
            "zimpl\tc       0\tsub000@0\t\"sub000_001_;10048;\"\t0.0e+00\n";
        const std::string mps =
            "NAME\nCOLUMNS\n    GHOST@0  sub000@0  1\nRHS\n";

        std::unordered_map<unsigned long long, int> blocks;
        blocks[10048ULL] = 0;

        const Run r = runPlan(tbl, "10048\n", true, mps, blocks);

        check(!r.ok, "Z26: an MPS column absent from the .tbl is refused");
    }
}

//---------------------------------------------------------------------------
// A SERVICE ID IS FOUND AS A WHOLE TOKEN (pf_ServiceIdToken.h).
//
// One function decides it for the plan, the deep review's Z22 mirror and the
// RMP manager's relay guard; these are its cases, including the guard's exact
// strings.
//---------------------------------------------------------------------------
void testIdToken()
{
    check(!pf_CarriesIdToken("P0[10058,y1]", "1005"),
        "token: 1005 is NOT in P0[10058,y1] (a decimal prefix is not the id)");
    check(pf_CarriesIdToken("P0[1005,x1]", "1005"),
        "token: 1005 is in P0[1005,x1]");
    check(pf_CarriesIdToken("sub000_001_;1005;", "1005"),
        "token: 1005 is in the row sub000_001_;1005;");
    check(!pf_CarriesIdToken("sub000_001_;10058;", "1005"),
        "token: 1005 is NOT in the row sub000_001_;10058;");
    check(!pf_CarriesIdToken("P0$21005$y1", "1005"),
        "token: 1005 is NOT in 21005 (a decimal suffix is not the id either)");
    check(pf_CarriesIdToken("P0$10058", "10058"),
        "token: an id at the very end of the name");
    check(pf_CarriesIdToken("10058$x1", "10058"),
        "token: an id at the very start of the name");
    check(pf_CarriesIdToken("10058", "10058"),
        "token: an id with no delimiter at all (the whole name)");
    check(!pf_CarriesIdToken("100580", "10058"),
        "token: the whole name is a LONGER run of digits");
    check(pf_CarriesIdToken("rmp_003_;p1@10048@m1@1048;", "1048"),
        "token: a later whole occurrence is found after an earlier partial one");
    check(!pf_CarriesIdToken("anything", ""),
        "token: an empty id is carried by nothing");

    // THE RELAY GUARD'S EXACT STRINGS (pf_RmpService_Solver_Manager.cpp,
    // relayChildStatus): a mid at 1048 looks for its own segment.
    check(pf_CarriesIdToken("subproblem:1048/subproblem:10480", "subproblem:1048"),
        "guard: subproblem:1048 IS in subproblem:1048/subproblem:10480 (my echo)");
    check(!pf_CarriesIdToken("subproblem:10480", "subproblem:1048"),
        "guard: subproblem:1048 is NOT in subproblem:10480 (a descendant's record)");
    check(!pf_CarriesIdToken("subproblem:10480/subproblem:20038", "subproblem:1048"),
        "guard: nor in a longer id's composed path");
    check(pf_CarriesIdToken("subproblem:1038/subproblem:1048", "subproblem:1048"),
        "guard: my segment at the END of a relayed path is still my echo");
}

//---------------------------------------------------------------------------
// xxb1-idsub: leaves at 1005 and 10058.
//
// The master's compiled .tbl and .mps, exactly as Zimpl writes them for
// tests/fixtures/bh2/xxb1-idsub (conNameFormat=Full), trimmed to the lines the
// plan reads. subprobs.data lists 1005 first, so under a substring rule 1005
// would capture row 2 and columns 0-2 (all 10058's), the plan would compile
// ONE block, `1 2 / 2 1`, and the RMP fail data.mapping_failed. Under the token
// rule each child has its own row and its own columns.
//---------------------------------------------------------------------------
void testIdPrefixSiblings()
{
    const std::string tbl =
        "zimpl\tv       0\tP0$100@0\t\"P0$10058$x1\"\n"
        "zimpl\tv       1\tP0$100@1\t\"P0$10058$x2\"\n"
        "zimpl\tv       2\tP0$100@2\t\"P0$10058$x3\"\n"
        "zimpl\tv       3\tP0$100@3\t\"P0$1005$y1\"\n"
        "zimpl\tv       4\tP0$100@4\t\"P0$1005$y2\"\n"
        "zimpl\tc       0\trmp_001_\t\"rmp_001_\"\t0.0000000000000000e+00\n"
        "zimpl\tc       1\tsub000@1\t\"sub000_001_;1005;\"\t0.0000000000000000e+00\n"
        "zimpl\tc       2\tsub000@2\t\"sub000_001_;10058;\"\t0.0000000000000000e+00\n"
        "zimpl\to       0\ttotal_@0\t\"total_cost\"\n";
    const std::string mps =
        "NAME            Pf.zpl\n"
        "ROWS\n"
        " N  OBJECTIV          \n"
        " L  rmp_001_          \n"
        " E  sub000@1          \n"
        " E  sub000@2          \n"
        "COLUMNS\n"
        "    MARK0000  'MARKER'                 'INTORG'\n"
        "    P0$100@0  OBJECTIV             1\n"
        "    P0$100@0  sub000@2             1\n"
        "    P0$100@0  rmp_001_             1\n"
        "    P0$100@1  OBJECTIV             3\n"
        "    P0$100@1  sub000@2             1\n"
        "    P0$100@1  rmp_001_             1\n"
        "    P0$100@2  OBJECTIV             5\n"
        "    P0$100@2  sub000@2             1\n"
        "    P0$100@3  OBJECTIV             1\n"
        "    P0$100@3  sub000@1             1\n"
        "    P0$100@3  rmp_001_             1\n"
        "    P0$100@4  OBJECTIV             4\n"
        "    P0$100@4  sub000@1             1\n"
        "    MARK0001  'MARKER'                 'INTEND'\n"
        "RHS\n";

    // The staging's block map for this master (its blocks.txt).
    std::unordered_map<unsigned long long, int> blocks;
    blocks[10058ULL] = 0;
    blocks[1005ULL]  = 1;

    const Run r = runPlan(tbl, "1005\n10058", true, mps, blocks);

    check(r.ok, "xxb1-idsub: the plan is generated");
    checkEqual(sortBlockRecords(r.blockText), "0 1\n2 \n1 1\n1 \n",
        "xxb1-idsub: TWO blocks -- 10058 (block 0) owns row 2, 1005 (block 1) owns row 1");
    check(r.redCostX.size() == 2U, "xxb1-idsub: one reduced-cost block per child");

    const std::vector<pfDecomp_ns::IdxAndFn>& x = r.redCostX.at(0);
    const std::vector<pfDecomp_ns::IdxAndFn>& y = r.redCostX.at(1);
    check(x.size() == 3U && y.size() == 2U,
        "xxb1-idsub: 10058's block indexes its three columns, 1005's its two");
    checkEqual(x[0].fn, "\"P0$10058$x1\"", "xxb1-idsub: x1 is 10058's");
    checkEqual(y[0].fn, "\"P0$1005$y1\"", "xxb1-idsub: y1 is 1005's");
    check(r.unblocked.empty(), "xxb1-idsub: no column is left in no block");
}

//---------------------------------------------------------------------------
// ONE RULE FOR A COLUMN IN NO BLOCK.
//
// The masters below are the bh2 fixtures' own root masters, compiled by Zimpl
// exactly as the RMP compiles them (conNameFormat=Full) and trimmed to the
// .tbl rows and the MPS COLUMNS section the plan reads; the block map is the
// staging's (20048 -> 0, 20038 -> 1). A column's block is the block of the
// ROWS it appears in (DIP's rule); a column in no block row is the master's
// own: in unblockedVarFullNames, in NO block's reduced-cost index.
//---------------------------------------------------------------------------
const char* const kConstDwTbl =   // tests/fixtures/bh2/const-dw, the root master
        "zimpl\tv       0\tP0$200@0\t\"P0$20048$x1\"\n"
        "zimpl\tv       1\tP0$200@1\t\"P0$20048$x2\"\n"
        "zimpl\tv       2\tP0$200@2\t\"P0$20048$x3\"\n"
        "zimpl\tv       3\tP0$200@3\t\"P0$20038$y1\"\n"
        "zimpl\tv       4\tP0$200@4\t\"P0$20038$y2\"\n"
        "zimpl\tv       5\t__ObjO@5\t\"@@ObjOffset\"\t1.0000000000000000e+00\n"
        "zimpl\tc       0\trmp_001_\t\"rmp_001_\"\t0.0000000000000000e+00\n"
        "zimpl\tc       1\tsub000@1\t\"sub000_001_;20038;\"\t0.0000000000000000e+00\n"
        "zimpl\tc       2\tsub000@2\t\"sub000_001_;20048;\"\t0.0000000000000000e+00\n"
        "zimpl\to       0\ttotal_@0\t\"total_cost\"\n";
const char* const kConstDwMps =
        "NAME            Pf.zpl\n"
        "COLUMNS\n"
        "    MARK0000  'MARKER'                 'INTORG'\n"
        "    P0$200@0  OBJECTIV             1\n"
        "    P0$200@0  sub000@2             1\n"
        "    P0$200@0  rmp_001_             1\n"
        "    P0$200@1  OBJECTIV             3\n"
        "    P0$200@1  sub000@2             1\n"
        "    P0$200@1  rmp_001_             1\n"
        "    P0$200@2  OBJECTIV             5\n"
        "    P0$200@2  sub000@2             1\n"
        "    P0$200@3  OBJECTIV             1\n"
        "    P0$200@3  sub000@1             1\n"
        "    P0$200@3  rmp_001_             1\n"
        "    P0$200@4  OBJECTIV             4\n"
        "    P0$200@4  sub000@1             1\n"
        "    MARK0001  'MARKER'                 'INTEND'\n"
        "    __ObjO@5  OBJECTIV            10\n"
        "RHS\n";

const char* const kMoDwTbl =   // tests/fixtures/bh2/mo-dw, the root master
        "zimpl\tv       0\tP0$200@0\t\"P0$20048$x1\"\n"
        "zimpl\tv       1\tP0$200@1\t\"P0$20048$x2\"\n"
        "zimpl\tv       2\tP0$200@2\t\"P0$20048$x3\"\n"
        "zimpl\tv       3\tP0$200@3\t\"P0$20038$y1\"\n"
        "zimpl\tv       4\tP0$200@4\t\"P0$20038$y2\"\n"
        "zimpl\tv       5\textra   \t\"extra\"\n"
        "zimpl\tc       0\trmp_001_\t\"rmp_001_\"\t0.0000000000000000e+00\n"
        "zimpl\tc       1\trmp_002_\t\"rmp_002_\"\t0.0000000000000000e+00\n"
        "zimpl\tc       2\tsub000@2\t\"sub000_001_;20038;\"\t0.0000000000000000e+00\n"
        "zimpl\tc       3\tsub000@3\t\"sub000_001_;20048;\"\t0.0000000000000000e+00\n"
        "zimpl\to       0\ttotal_@0\t\"total_cost\"\n";
const char* const kMoDwMps =
        "NAME            Pf.zpl\n"
        "COLUMNS\n"
        "    MARK0000  'MARKER'                 'INTORG'\n"
        "    P0$200@0  OBJECTIV             1\n"
        "    P0$200@0  sub000@3             1\n"
        "    P0$200@0  rmp_001_             1\n"
        "    P0$200@1  OBJECTIV             3\n"
        "    P0$200@1  sub000@3             1\n"
        "    P0$200@1  rmp_001_             1\n"
        "    P0$200@2  OBJECTIV             5\n"
        "    P0$200@2  sub000@3             1\n"
        "    P0$200@3  OBJECTIV             1\n"
        "    P0$200@3  sub000@2             1\n"
        "    P0$200@3  rmp_001_             1\n"
        "    P0$200@4  OBJECTIV             4\n"
        "    P0$200@4  sub000@2             1\n"
        "    extra     OBJECTIV            -1\n"
        "    extra     rmp_002_             1\n"
        "    MARK0001  'MARKER'                 'INTEND'\n"
        "RHS\n";

const char* const kXxb5RowlessTbl =   // tests/fixtures/bh2/xxb5-rowless, the root master
        "zimpl\tv       0\tP0$200@0\t\"P0$20048$x1\"\n"
        "zimpl\tv       1\tP0$200@1\t\"P0$20048$x2\"\n"
        "zimpl\tv       2\tP0$200@2\t\"P0$20048$x3\"\n"
        "zimpl\tv       3\tP0$200@3\t\"P0$20038$y1\"\n"
        "zimpl\tv       4\tP0$200@4\t\"P0$20038$y2\"\n"
        "zimpl\tv       5\tBONUS$@5\t\"BONUS$20038\"\n"
        "zimpl\tv       6\tBONUS$@6\t\"BONUS$20048\"\n"
        "zimpl\tc       0\trmp_001_\t\"rmp_001_\"\t0.0000000000000000e+00\n"
        "zimpl\tc       1\tsub000@1\t\"sub000_001_;20038;\"\t0.0000000000000000e+00\n"
        "zimpl\tc       2\tsub000@2\t\"sub000_001_;20048;\"\t0.0000000000000000e+00\n"
        "zimpl\to       0\ttotal_@0\t\"total_cost\"\n";
const char* const kXxb5RowlessMps =
        "NAME            Pf.zpl\n"
        "COLUMNS\n"
        "    MARK0000  'MARKER'                 'INTORG'\n"
        "    P0$200@0  OBJECTIV             1\n"
        "    P0$200@0  sub000@2             1\n"
        "    P0$200@0  rmp_001_             1\n"
        "    P0$200@1  OBJECTIV             3\n"
        "    P0$200@1  sub000@2             1\n"
        "    P0$200@1  rmp_001_             1\n"
        "    P0$200@2  OBJECTIV             5\n"
        "    P0$200@2  sub000@2             1\n"
        "    P0$200@3  OBJECTIV             1\n"
        "    P0$200@3  sub000@1             1\n"
        "    P0$200@3  rmp_001_             1\n"
        "    P0$200@4  OBJECTIV             4\n"
        "    P0$200@4  sub000@1             1\n"
        "    BONUS$@5  OBJECTIV            -3\n"
        "    BONUS$@6  OBJECTIV            -3\n"
        "    MARK0001  'MARKER'                 'INTEND'\n"
        "RHS\n";

const char* const kXxb6GlobalTbl =   // tests/fixtures/bh2/xxb6-global, the root master
        "zimpl\tv       0\tP0$200@0\t\"P0$20048$x1\"\n"
        "zimpl\tv       1\tP0$200@1\t\"P0$20048$x2\"\n"
        "zimpl\tv       2\tP0$200@2\t\"P0$20048$x3\"\n"
        "zimpl\tv       3\tP0$200@3\t\"P0$20038$y1\"\n"
        "zimpl\tv       4\tP0$200@4\t\"P0$20038$y2\"\n"
        "zimpl\tv       5\tG       \t\"G\"\n"
        "zimpl\tc       0\trmp_001_\t\"rmp_001_\"\t0.0000000000000000e+00\n"
        "zimpl\tc       1\tsub000@1\t\"sub000_001_;20038;\"\t0.0000000000000000e+00\n"
        "zimpl\tc       2\tsub000@2\t\"sub000_001_;20048;\"\t0.0000000000000000e+00\n"
        "zimpl\to       0\ttotal_@0\t\"total_cost\"\n";
const char* const kXxb6GlobalMps =
        "NAME            Pf.zpl\n"
        "COLUMNS\n"
        "    MARK0000  'MARKER'                 'INTORG'\n"
        "    P0$200@0  OBJECTIV             1\n"
        "    P0$200@0  sub000@2             1\n"
        "    P0$200@0  rmp_001_             1\n"
        "    P0$200@1  OBJECTIV             3\n"
        "    P0$200@1  sub000@2             1\n"
        "    P0$200@1  rmp_001_             1\n"
        "    P0$200@2  OBJECTIV             5\n"
        "    P0$200@2  sub000@2             1\n"
        "    P0$200@3  OBJECTIV             1\n"
        "    P0$200@3  sub000@1             1\n"
        "    P0$200@3  rmp_001_             1\n"
        "    P0$200@4  OBJECTIV             4\n"
        "    P0$200@4  sub000@1             1\n"
        "    MARK0001  'MARKER'                 'INTEND'\n"
        "    G         OBJECTIV             1\n"
        "    G         rmp_001_            -1\n"
        "RHS\n";

const char* const kSmokeD2DwTbl =   // tests/fixtures/bh2/smoke-d2-dw, the root master
        "zimpl\tv       0\tP0$200@0\t\"P0$20048$x1\"\n"
        "zimpl\tv       1\tP0$200@1\t\"P0$20048$x2\"\n"
        "zimpl\tv       2\tP0$200@2\t\"P0$20048$x3\"\n"
        "zimpl\tv       3\tP0$200@3\t\"P0$20038$y1\"\n"
        "zimpl\tv       4\tP0$200@4\t\"P0$20038$y2\"\n"
        "zimpl\tc       0\trmp_001_\t\"rmp_001_\"\t0.0000000000000000e+00\n"
        "zimpl\tc       1\tsub000@1\t\"sub000_001_;20038;\"\t0.0000000000000000e+00\n"
        "zimpl\tc       2\tsub000@2\t\"sub000_001_;20048;\"\t0.0000000000000000e+00\n"
        "zimpl\to       0\ttotal_@0\t\"total_cost\"\n";
const char* const kSmokeD2DwMps =
        "NAME            Pf.zpl\n"
        "COLUMNS\n"
        "    MARK0000  'MARKER'                 'INTORG'\n"
        "    P0$200@0  OBJECTIV             1\n"
        "    P0$200@0  sub000@2             1\n"
        "    P0$200@0  rmp_001_             1\n"
        "    P0$200@1  OBJECTIV             3\n"
        "    P0$200@1  sub000@2             1\n"
        "    P0$200@1  rmp_001_             1\n"
        "    P0$200@2  OBJECTIV             5\n"
        "    P0$200@2  sub000@2             1\n"
        "    P0$200@3  OBJECTIV             1\n"
        "    P0$200@3  sub000@1             1\n"
        "    P0$200@3  rmp_001_             1\n"
        "    P0$200@4  OBJECTIV             4\n"
        "    P0$200@4  sub000@1             1\n"
        "    MARK0001  'MARKER'                 'INTEND'\n"
        "RHS\n";


std::string listing(const Run& r)
{
    std::string out;
    for (int blk = 0; blk < 16; blk++)
    {
        const auto it = r.redCostX.find(blk);
        if (it == r.redCostX.end()) continue;
        out += "BLOCK " + std::to_string(blk) + ":";
        for (std::size_t i = 0; i < it->second.size(); i++)
        {
            out += " " + std::to_string(it->second[i].idx) + "=" + it->second[i].fn;
        }
        out += "\n";
    }
    out += "UNBLOCKED:";
    for (std::set<std::string>::const_iterator u = r.unblocked.begin(); u != r.unblocked.end(); ++u)
    {
        out += " " + *u;
    }
    return out + "\n";
}

Run runRootMaster(const char* tbl, const char* mps)
{
    std::unordered_map<unsigned long long, int> blocks;
    blocks[20048ULL] = 0;
    blocks[20038ULL] = 1;
    return runPlan(tbl, "20048\n20038", true, mps, blocks);
}

void testOneRuleForAColumnInNoBlock()
{
    // THE BASE SHAPE, UNCHANGED: smoke-d2-dw has no column outside a block,
    // and its indexes are 5d9ad6b's, listed.
    const std::string blockIndexes =
        "BLOCK 0: 0=\"P0$20048$x1\" 1=\"P0$20048$x2\" 2=\"P0$20048$x3\"\n"
        "BLOCK 1: 3=\"P0$20038$y1\" 4=\"P0$20038$y2\"\n";
    const Run smoke = runRootMaster(kSmokeD2DwTbl, kSmokeD2DwMps);
    check(smoke.ok, "smoke-d2-dw: the plan is generated");
    checkEqual(listing(smoke), blockIndexes + "UNBLOCKED:\n",
        "smoke-d2-dw: every block index identical to 5d9ad6b's");

    // const-dw: Zimpl's objective constant (__ObjO@5, full name @@ObjOffset,
    // pinned at 1) is in no row. It is broadcast into both indexes, priced to
    // both leaves and folded back into their columns (16 for 15).
    const Run constant = runRootMaster(kConstDwTbl, kConstDwMps);
    check(constant.ok, "const-dw: the plan is generated");
    checkEqual(listing(constant), blockIndexes + "UNBLOCKED: @@ObjOffset\n",
        "const-dw: the objective constant is the master's own, in no block index");

    // mo-dw: `extra` is in a master row only (rmp_002: extra <= 1).
    const Run masterOnly = runRootMaster(kMoDwTbl, kMoDwMps);
    check(masterOnly.ok, "mo-dw: the plan is generated");
    checkEqual(listing(masterOnly), blockIndexes + "UNBLOCKED: extra\n",
        "mo-dw: extra is the master's own, in no block index");

    // xxb5-rowless: BONUS[s] carries each child's id and is in NO row. By
    // its name it is each child's block column while DIP held it
    // master-only, and the campaign never ended; by its rows it is the
    // master's.
    const Run rowless = runRootMaster(kXxb5RowlessTbl, kXxb5RowlessMps);
    check(rowless.ok, "xxb5-rowless: the plan is generated");
    checkEqual(listing(rowless), blockIndexes + "UNBLOCKED: BONUS$20038 BONUS$20048\n",
        "xxb5-rowless: a column with an id token and no row is the master's own");

    // xxb6-global: G in a master row, no child id -- the master's, as before;
    // it is simply no longer broadcast.
    const Run global = runRootMaster(kXxb6GlobalTbl, kXxb6GlobalMps);
    check(global.ok, "xxb6-global: the plan is generated");
    checkEqual(listing(global), blockIndexes + "UNBLOCKED: G\n",
        "xxb6-global: G is the master's own, in no block index");

    // THE .block FILE -- what DIP reads to build its master-only list -- is
    // decided by the rows alone for all five: the column rule moves no row. (mo-dw's rows are numbered
    // one higher because its master row rmp_002 comes first.)
    const std::string rowsAtOneAndTwo = "0 1\n2 \n1 1\n1 \n";
    checkEqual(sortBlockRecords(smoke.blockText), rowsAtOneAndTwo, "smoke-d2-dw: the .block is 5d9ad6b's");
    checkEqual(sortBlockRecords(constant.blockText), rowsAtOneAndTwo, "const-dw: the .block is 5d9ad6b's");
    checkEqual(sortBlockRecords(masterOnly.blockText), "0 1\n3 \n1 1\n2 \n", "mo-dw: the .block is 5d9ad6b's");
    checkEqual(sortBlockRecords(rowless.blockText), rowsAtOneAndTwo, "xxb5-rowless: the .block is 5d9ad6b's");
    checkEqual(sortBlockRecords(global.blockText), rowsAtOneAndTwo, "xxb6-global: the .block is 5d9ad6b's");
}

//---------------------------------------------------------------------------
// Z57's RUNTIME TWIN.
//
// tests/fixtures/bh2/twoblocks-dw's root master, compiled by Zimpl exactly as
// the RMP compiles it (conNameFormat=Full, `zimpl -t mps -n cf`) and trimmed
// to the lines the plan reads: smoke-d2-dw plus ONE column, z, with a
// coefficient in both leaves' rows. Its run ended `infeasible`, objective
// 1e+80, for a model whose optimum is 3.0 at z = 1.
//---------------------------------------------------------------------------
const char* const kTwoBlocksDwTbl =   // tests/fixtures/bh2/twoblocks-dw, the root master
        "zimpl\tv       0\tP0$200@0\t\"P0$20048$x1\"\n"
        "zimpl\tv       1\tP0$200@1\t\"P0$20048$x2\"\n"
        "zimpl\tv       2\tP0$200@2\t\"P0$20048$x3\"\n"
        "zimpl\tv       3\tP0$200@3\t\"P0$20038$y1\"\n"
        "zimpl\tv       4\tP0$200@4\t\"P0$20038$y2\"\n"
        "zimpl\tv       5\tz       \t\"z\"\n"
        "zimpl\tc       0\trmp_001_\t\"rmp_001_\"\t0.0000000000000000e+00\n"
        "zimpl\tc       1\tsub000@1\t\"sub000_001_;20038;\"\t0.0000000000000000e+00\n"
        "zimpl\tc       2\tsub000@2\t\"sub000_001_;20048;\"\t0.0000000000000000e+00\n"
        "zimpl\to       0\ttotal_@0\t\"total_cost\"\n";
const char* const kTwoBlocksDwMps =
        "NAME            Pf.zpl\n"
        "COLUMNS\n"
        "    MARK0000  'MARKER'                 'INTORG'\n"
        "    P0$200@0  OBJECTIV             1\n"
        "    P0$200@0  sub000@2             1\n"
        "    P0$200@0  rmp_001_             1\n"
        "    P0$200@1  OBJECTIV             3\n"
        "    P0$200@1  sub000@2             1\n"
        "    P0$200@1  rmp_001_             1\n"
        "    P0$200@2  OBJECTIV             5\n"
        "    P0$200@2  sub000@2             1\n"
        "    P0$200@3  OBJECTIV             1\n"
        "    P0$200@3  sub000@1             1\n"
        "    P0$200@3  rmp_001_             1\n"
        "    P0$200@4  OBJECTIV             4\n"
        "    P0$200@4  sub000@1             1\n"
        "    z         OBJECTIV             3\n"
        "    z         sub000@2             1\n"
        "    z         sub000@1             1\n"
        "    MARK0001  'MARKER'                 'INTEND'\n"
        "RHS\n";

bool contains(const std::string& text, const std::string& part)
{
    return text.find(part) != std::string::npos;
}

void testColumnInTwoBlocksIsRefused()
{
    const Run two = runRootMaster(kTwoBlocksDwTbl, kTwoBlocksDwMps);
    check(!two.ok, "twoblocks-dw: the plan refuses the master at setup");
    checkEqual(two.refusal.code, "zimpl.column_spans_two_blocks",
        "twoblocks-dw: with Z57's own code");
    check(contains(two.refusal.detail, "column z has coefficients in the rows of 2 children's blocks"),
        "twoblocks-dw: the refusal names the column z");
    check(contains(two.refusal.detail, "block 20048: row sub000_001_;20048;") &&
          contains(two.refusal.detail, "block 20038: row sub000_001_;20038;"),
        "twoblocks-dw: and both blocks, by service id, with a row of each");

    // The overload without the refusal -- the deep review's -- runs no twin.
    {
        std::unordered_map<unsigned long long, int> blocks;
        blocks[20048ULL] = 0;
        blocks[20038ULL] = 1;
        Run r;
        r.ok = pf_BlockPlan::generate(
            kTwoBlocksDwTbl, "20048\n20038", true, kTwoBlocksDwMps, blocks, rmpNames(),
            r.blockText, r.fn_2_col, r.abbr_2_fn, r.unblocked, r.redCostX);
        check(r.ok, "twoblocks-dw: the deep review's overload runs no twin (Z57 reports it there)");
    }

    const Run smoke = runRootMaster(kSmokeD2DwTbl, kSmokeD2DwMps);
    check(smoke.ok && smoke.refusal.code.empty(), "smoke-d2-dw: not refused, no code");

    // xxb1-idsub: every column in exactly one block (the token rule).
    const std::string xxb1Tbl =
        "zimpl\tv       0\tP0$100@0\t\"P0$10058$x1\"\n"
        "zimpl\tv       1\tP0$100@1\t\"P0$1005$y1\"\n"
        "zimpl\tc       0\trmp_001_\t\"rmp_001_\"\t0.0000000000000000e+00\n"
        "zimpl\tc       1\tsub000@1\t\"sub000_001_;1005;\"\t0.0000000000000000e+00\n"
        "zimpl\tc       2\tsub000@2\t\"sub000_001_;10058;\"\t0.0000000000000000e+00\n";
    const std::string xxb1Mps =
        "COLUMNS\n"
        "    P0$100@0  OBJECTIV             1\n"
        "    P0$100@0  sub000@2             1\n"
        "    P0$100@0  rmp_001_             1\n"
        "    P0$100@1  OBJECTIV             1\n"
        "    P0$100@1  sub000@1             1\n"
        "RHS\n";
    std::unordered_map<unsigned long long, int> xxb1Blocks;
    xxb1Blocks[10058ULL] = 0;
    xxb1Blocks[1005ULL]  = 1;
    const Run xxb1 = runPlan(xxb1Tbl, "1005\n10058", true, xxb1Mps, xxb1Blocks);
    check(xxb1.ok && xxb1.refusal.code.empty(), "xxb1-idsub: not refused, no code");

    // An ordinary failure carries no code: it is reported exactly as before.
    const Run unmapped = runPlan(
        "zimpl\tc       0\tsub000@1\t\"sub000_001_;777;\"\t0.0000000000000000e+00\n",
        "20048\n20038", true, "COLUMNS\nRHS\n", xxb1Blocks);
    check(!unmapped.ok && unmapped.refusal.code.empty(),
        "a row naming no child fails as before, with no named refusal");
}

//---------------------------------------------------------------------------
// G1's RUNTIME TWIN. The row name is the one Zimpl emits
// for tests/fixtures/deep_adversarial/rule_row_spans_two_children
// (sub000_002 over the cross product of the child ids).
//---------------------------------------------------------------------------
void testRowWithTwoChildIdsIsRefused()
{
    std::unordered_map<unsigned long long, int> blocks;
    blocks[10058ULL] = 0;
    blocks[10048ULL] = 1;
    const std::string mps =
        "COLUMNS\n"
        "    PICK@0    OBJECTIV             1\n"
        "    PICK@0    sub000@1             1\n"
        "    PICK@1    OBJECTIV             2\n"
        "    PICK@1    sub000@2             1\n"
        "RHS\n";
    const std::string head =
        "zimpl\tv       0\tPICK@0  \t\"PICK$10058$a1\"\n"
        "zimpl\tv       1\tPICK@1  \t\"PICK$10048$b1\"\n"
        "zimpl\tc       0\trmp_001_\t\"rmp_001_\"\t0.0000000000000000e+00\n"
        "zimpl\tc       1\tsub000@1\t\"sub000_001_;10058;\"\t0.0000000000000000e+00\n"
        "zimpl\tc       2\tsub000@2\t\"sub000_001_;10048;\"\t0.0000000000000000e+00\n";

    const Run two = runPlan(
        head + "zimpl\tc       3\tsub000@3\t\"sub000_002_;10058@10048;\"\t0.0000000000000000e+00\n",
        "10058\n10048", true, mps, blocks);
    check(!two.ok, "a non-rmp row carrying two child ids is refused at setup");
    checkEqual(two.refusal.code, "zimpl.row_spans_two_children", "with G1's own code");
    check(contains(two.refusal.detail, "row sub000_002_;10058@10048; is not rmp*-named") &&
          contains(two.refusal.detail, "(10058, 10048)"),
        "naming the row and both ids");

    // Z29's repair: the same row named rmp_* is the master's and is legal.
    const Run master = runPlan(
        head + "zimpl\tc       3\trmp_003@3\t\"rmp_003_;10058@10048;\"\t0.0000000000000000e+00\n",
        "10058\n10048", true, mps, blocks);
    check(master.ok && master.refusal.code.empty(), "an rmp* row carrying two ids is not refused");
}

} // namespace

int main()
{
    testPf002SeedPair();
    testPf003mMid();
    testRefusals();
    testIdToken();
    testIdPrefixSiblings();
    testOneRuleForAColumnInNoBlock();
    testColumnInTwoBlocksIsRefused();
    testRowWithTwoChildIdsIsRefused();

    std::cout << "pf_BlockPlan tests passed (" << g_Checks << " checks)\n";
    return 0;
}
