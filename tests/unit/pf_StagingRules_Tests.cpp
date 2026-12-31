//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
// Rules of the staging units a master and its children compile from, each a
// named test:
//
//   truncated_mps   a block plan is never made from an MPS whose COLUMNS
//                   section does not end (pf_BlockPlan::generate)
//   line_by_line    every line of the table and of the MPS is parsed on its
//                   own: a second row/value pair, or a field a row leaves
//                   unread, is not the next line's start
//   scanner         the mid-interface scanner reads the source as one stream:
//                   a name on the line after `var` is declared, a `var` inside
//                   a string is not (pf_ZimplStaging::declaredVariableNames)
//   dump_clears     a dump unit written again holds the later request only
//                   (pf_StagingDump::writeUnit)
//   dump_names      two inputs whose names sanitize alike are both kept

#include "pf_BlockPlan.h"
#include "pf_StagingDump.h"
#include "pf_ZimplStaging.h"

#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include <sys/stat.h>
#include <unistd.h>

#ifndef PF_STAGING_RULES_FIXTURE_DIR
#error "PF_STAGING_RULES_FIXTURE_DIR must name tests/fixtures"
#endif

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

std::string readFile(const std::string& path)
{
    std::string bytes;
    FILE* const fp = std::fopen(path.c_str(), "rb");
    if (fp == NULL)
    {
        std::cout << "FAIL  could not open " << path << "\n";
        std::exit(1);
    }
    char buf[8192];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), fp)) > 0) bytes.append(buf, n);
    std::fclose(fp);
    return bytes;
}

bool exists(const std::string& path)
{
    struct stat info;
    return ::stat(path.c_str(), &info) == 0;
}

struct Plan
{
    bool ok = false;
    std::string blockText;
    std::unordered_map<std::string, int> fn_2_col;
    std::unordered_map<std::string, std::string> abbr_2_fn;
    std::set<std::string> unblocked;
    std::unordered_map<int, std::vector<pfDecomp_ns::IdxAndFn> > redCostX;
    pf_BlockPlan::Refusal refusal;
};

// The pf002 seed pair (tests/fixtures/pf002_Pf.*): three children, 10058, 10048 and 10038 on blocks 0, 1 and 2.
Plan plan(const std::string& tbl, const std::string& mps)
{
    pf_BlockPlan::Names names;
    names.tbl = "Pf.tbl";
    names.subIds = "subprobs.data";
    names.mps = "Pf.mps";
    names.block = "Pf.block";
    std::unordered_map<unsigned long long, int> blocks;
    blocks[10058ULL] = 0;
    blocks[10048ULL] = 1;
    blocks[10038ULL] = 2;
    Plan p;
    p.ok = pf_BlockPlan::generate(tbl, "10058\n10048\n10038", true, mps, blocks, names, p.blockText, p.fn_2_col,
                                  p.abbr_2_fn, p.unblocked, p.redCostX, p.refusal);
    return p;
}

std::size_t indexed(const Plan& p)
{
    std::size_t total = 0U;
    for (const auto& block : p.redCostX) total += block.second.size();
    return total;
}

const std::string kDir = std::string(PF_STAGING_RULES_FIXTURE_DIR) + "/";

void caseTruncatedMps()
{
    const std::string tbl = readFile(kDir + "pf002_Pf.tbl");
    const std::string mps = readFile(kDir + "pf002_Pf.mps");
    const Plan whole = plan(tbl, mps);
    check(whole.ok && indexed(whole) > 0U, "control: the whole MPS makes a plan");

    const Plan nameOnly = plan(tbl, mps.substr(0, mps.find('\n') + 1));
    check(!nameOnly.ok, "an MPS that is its first line alone, a comment, makes no plan");

    const std::size_t columns = mps.find("COLUMNS\n");
    std::size_t cut = columns + 8;
    for (int line = 0; line < 3; ++line) cut = mps.find('\n', cut) + 1;
    const Plan inside = plan(tbl, mps.substr(0, cut));
    check(!inside.ok, "an MPS cut inside its COLUMNS section makes no plan");
}

void caseLineByLine()
{
    const std::string tbl = readFile(kDir + "pf002_Pf.tbl");
    const std::string mps = readFile(kDir + "pf002_Pf.mps");
    const Plan whole = plan(tbl, mps);

    // One column's first two lines, merged into one line of two row/value pairs (an MPS form both scans accept).
    std::string merged = mps;
    {
        std::size_t at = merged.find("COLUMNS\n") + 8;
        for (;;)
        {
            const std::size_t end1 = merged.find('\n', at);
            const std::size_t end2 = merged.find('\n', end1 + 1);
            const std::string first = merged.substr(at, end1 - at);
            const std::string second = merged.substr(end1 + 1, end2 - end1 - 1);
            const std::string column1 = first.substr(0, first.find_first_of(" \t", first.find_first_not_of(" \t")));
            const std::string column2 = second.substr(0, second.find_first_of(" \t", second.find_first_not_of(" \t")));
            if (first.find("MARKER") == std::string::npos && second.find("MARKER") == std::string::npos
                && column1 == column2)
            {
                const std::string pair = second.substr(second.find_first_not_of(" \t", column2.size()));
                merged.replace(at, end2 - at, first + "   " + pair);
                break;
            }
            at = end1 + 1;
        }
    }
    const Plan pairs = plan(tbl, merged);
    check(pairs.ok, "an MPS line of two row/value pairs makes a plan");
    check(pairs.blockText == whole.blockText && indexed(pairs) == indexed(whole),
          "and the same plan as the two lines it stands for");

    // A table row with a sixth field and a trailing blank: the next row is still its own.
    std::string sixth = tbl;
    {
        const std::size_t row = sixth.find("\tc ");
        const std::size_t eol = sixth.find('\n', row == std::string::npos ? sixth.find("\tc") : row);
        sixth.insert(eol, "\t7 ");
    }
    const Plan extra = plan(sixth, mps);
    check(extra.ok && extra.blockText == whole.blockText,
          "a table row with a field it does not use leaves the next row, and every block, as they were");
}

void caseScanner()
{
    {
        std::set<std::string> names;
        pf_ZimplStaging::declaredVariableNames("param label := \"the var ghost label\";\nvar x real;\n", names);
        check(names.count("ghost") == 0U, "a var inside a string declares nothing");
        check(names.count("x") == 1U && names.size() == 1U, "and the real declaration is the only name");
    }
    {
        std::set<std::string> names;
        pf_ZimplStaging::declaredVariableNames("var\n   PICK[I] binary;\nvar CPICK\n[J] binary;\n", names);
        check(names.count("PICK") == 1U, "a name on the line after var is declared");
        check(names.count("CPICK") == 1U && names.size() == 2U, "and one on the line of var still is");
    }
    {
        std::set<std::string> names;
        pf_ZimplStaging::declaredVariableNames("# var HASHED;\nvar REAL; // var SLASHED;\nset S := {\"#\"};\nvar AFTER;\n",
                                               names);
        check(names.count("HASHED") == 0U && names.count("SLASHED") == 0U, "a commented declaration is skipped");
        check(names.count("REAL") == 1U && names.count("AFTER") == 1U && names.size() == 2U,
              "and a # inside a string starts no comment");
    }
}

std::string scratchDir(const char* name)
{
    char pattern[] = "/tmp/pf_staging_rules_XXXXXX";
    const char* const made = ::mkdtemp(pattern);
    if (made == nullptr)
    {
        std::cout << "FAIL  mkdtemp\n";
        std::exit(1);
    }
    return std::string(made) + "/" + name;
}

void caseDumpClears()
{
    const std::string unit = scratchDir("unit");
    std::vector<pf_StagingDump::File> sources = {{"model.zpl", "var x;"}, {"extra.zpl", "var y;"}};
    std::vector<pf_StagingDump::File> data = {{"feed.data", "1 2"}};
    std::vector<pf_StagingDump::Block> blocks;
    const bool first = pf_StagingDump::writeUnit(unit, "rmp", "model.zpl", pf_StagingDump::ConNameForm::Full, true,
                                                 pf_StagingDump::StorageMode::MemoryOnly, sources, data, blocks,
                                                 std::vector<std::string>{"7"});
    check(first && exists(unit + "/local.txt") && exists(unit + "/data/feed.data"), "control: the first request is dumped");

    sources.pop_back();
    data.clear();
    const bool second = pf_StagingDump::writeUnit(unit, "rmp", "model.zpl", pf_StagingDump::ConNameForm::Full, true,
                                                  pf_StagingDump::StorageMode::MemoryOnly, sources, data, blocks,
                                                  std::vector<std::string>());
    check(second, "the second request is dumped into the same unit");
    check(!exists(unit + "/local.txt"), "a master with no local child has no local.txt, whatever was there");
    check(!exists(unit + "/data/feed.data") && !exists(unit + "/sources/extra.zpl"),
          "and no input of the earlier request stands beside this one's");
    check(exists(unit + "/sources/model.zpl"), "control: this request's source is there");
}

void caseDumpNames()
{
    const std::string unit = scratchDir("unit");
    const std::vector<pf_StagingDump::File> sources = {{"model.zpl", "var x;"}};
    const std::vector<pf_StagingDump::File> data = {{"feeds/q.data", "one"}, {"feeds_q.data", "two"}};
    const bool written = pf_StagingDump::writeUnit(unit, "subprob", "model.zpl", pf_StagingDump::ConNameForm::Full, true,
                                                   pf_StagingDump::StorageMode::MemoryOnly, sources, data,
                                                   std::vector<pf_StagingDump::Block>(), std::vector<std::string>());
    check(written, "two data files whose names sanitize alike are dumped");
    const std::string a = exists(unit + "/data/feeds_q.data") ? readFile(unit + "/data/feeds_q.data") : "";
    const std::string b = exists(unit + "/data/feeds_q.data~2") ? readFile(unit + "/data/feeds_q.data~2") : "";
    check(a == "one" && b == "two", "each under its own file, its own bytes");
    const std::string manifest = readFile(unit + "/request.txt");
    check(manifest.find("sanitized data feeds_q.data -> feeds_q.data~2") != std::string::npos,
          "and the manifest names where the second went");
}

} // namespace

int main(int argc, char* argv[])
{
    const std::string which = (argc > 1) ? argv[1] : "all";
    bool known = false;
    if (which == "all" || which == "truncated_mps") { caseTruncatedMps(); known = true; }
    if (which == "all" || which == "line_by_line") { caseLineByLine(); known = true; }
    if (which == "all" || which == "scanner") { caseScanner(); known = true; }
    if (which == "all" || which == "dump_clears") { caseDumpClears(); known = true; }
    if (which == "all" || which == "dump_names") { caseDumpNames(); known = true; }
    if (!known)
    {
        std::cout << "unknown case '" << which << "'\n";
        return 2;
    }
    std::cout << g_checks << " checks, " << g_failures << " failed\n";
    return g_failures == 0 ? 0 : 1;
}
