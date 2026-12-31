//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_DeepCheck -- the reviewer core.  See pf_DeepCheck.h for why this unit is
//  DDS-free and why it takes the PLAN rather than the graph.
//

#include "pf_DeepCheck.h"
#include "pf_Config.h"         // the readiness window's default of last resort
#include "pf_ReplyDeadline.h"   // the margin a derived reply bound adds

#include "pf_BlockPlan.h"
#include "pf_MonolithAssembler.h"
#include "pf_ObjectiveFloor.h"   // Z52's floor and the sum of floors, the resource master's own rule
#include "pf_ResourceDrive.h"
#include "pf_ServiceIdToken.h"
#include "pf_ZimplSeam.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>

// The coupling manifest writes one file per compile unit into the
// --dump-staging directory. POSIX only, like every other file the harnesses in
// this tree produce.
#include <sys/stat.h>

namespace
{

const char* const PF_DEEP_NO_SUCH_FILE = ": No such file or directory";
const char* const PF_DEEP_SYNTAX_ERROR = "syntax error";
const char* const PF_DEEP_ZPL_SUFFIX   = ".zpl";

/// Split the diagnostics into lines.  A diagnostic string may hold one line or
/// many -- the InProcess backend writes whatever the bridge collected -- so the
/// classifier works over LINES rather than over vector elements, which is what
/// makes it independent of how the backend chose to chunk them.
std::vector<std::string> diagnosticLines(const std::vector<std::string>& diagnostics)
{
    std::vector<std::string> lines;
    for (std::size_t i = 0; i < diagnostics.size(); ++i)
    {
        std::istringstream stream(diagnostics[i]);
        std::string        line;
        while (std::getline(stream, line))
        {
            if (!line.empty() && line[line.size() - 1U] == '\r') line.erase(line.size() - 1U);
            lines.push_back(line);
        }
    }
    return lines;
}

bool endsWith(const std::string& text, const char* suffix)
{
    const std::string s(suffix);
    return text.size() >= s.size() &&
           text.compare(text.size() - s.size(), s.size(), s) == 0;
}

bool isBlank(const std::string& line)
{
    for (std::size_t i = 0; i < line.size(); ++i)
    {
        if (line[i] != ' ' && line[i] != '\t') return false;
    }
    return true;
}

} // namespace

namespace pf_DeepCheck
{

const char* causeText(Cause cause)
{
    switch (cause)
    {
        case Cause::Syntax:            return "syntax";
        case Cause::IncludeUnresolved: return "include_unresolved";
        case Cause::DataUnresolved:    return "data_unresolved";
        case Cause::Other:             break;
    }
    return "other";
}

Cause classify(const std::vector<std::string>& diagnostics)
{
    const std::vector<std::string> lines = diagnosticLines(diagnostics);

    // RULE 1 and RULE 2 -- did a file fail to OPEN.  This test runs FIRST; see
    // the header for why.  The three real diagnostics this is read off:
    //
    //   "Missing_Child.zpl: No such file or directory"     -> include
    //   "missing.data: No such file or directory"          -> data
    //   "*** Error 800: File Pf.zpl Line 3 : syntax error" -> neither
    //
    // The name is everything before the suffix on that line.  A master resolves
    // its `include`s out of the DATA files of the same request
    // (nested_pf003m/1038_rmp carries Sub_01.zpl as a data file), so an
    // unresolved include and an unresolved data file arrive through the same
    // Zimpl call and are told apart by the NAME, which is the only thing that
    // distinguishes them.
    for (std::size_t i = 0; i < lines.size(); ++i)
    {
        const std::string& line = lines[i];
        const std::size_t  at   = line.find(PF_DEEP_NO_SUCH_FILE);
        if (at == std::string::npos) continue;

        // THE NAME MUST BE NON-EMPTY, and that is not a formality. A line that
        // is ONLY the suffix names no file, so it is not a file-open diagnostic
        // -- it is a fragment. The case that forced this: a backend that chunked
        // "missing.data" and ": No such file or directory" into two SEPARATE
        // vector elements. The classifier works over LINES and deliberately does
        // not re-join across elements, so the second element arrives alone,
        // matches the suffix at position 0, and would otherwise have been called
        // an unresolved data file named "". A fragment is `other`; guessing a
        // cause from half a line is worse than declining to.
        const std::string name = line.substr(0U, at);
        if (name.empty()) continue;

        return endsWith(name, PF_DEEP_ZPL_SUFFIX) ? Cause::IncludeUnresolved
                                                  : Cause::DataUnresolved;
    }

    // RULE 3 -- Zimpl's own parse refusal.
    for (std::size_t i = 0; i < lines.size(); ++i)
    {
        if (lines[i].find(PF_DEEP_SYNTAX_ERROR) != std::string::npos) return Cause::Syntax;
    }

    // RULE 4 -- everything else.  A duplicate declaration, a semantic Zimpl
    // error, an empty model: all real refusals, none of them one of the three
    // shapes above, and a bucket that says so is better than a bucket that
    // guesses.
    return Cause::Other;
}

std::string firstDiagnosticLine(const std::vector<std::string>& diagnostics)
{
    const std::vector<std::string> lines = diagnosticLines(diagnostics);
    for (std::size_t i = 0; i < lines.size(); ++i)
    {
        if (!lines[i].empty() && !isBlank(lines[i])) return lines[i];
    }
    return "the compiler reported no diagnostic text";
}

// Result run() lives at the END of this file, below the conformance checks
// it calls after the compile loop: a forward declaration of nine file-static
// functions would be a worse way to say so.

} // namespace pf_DeepCheck

//===========================================================================
//  THE CONFORMANCE RULES.
//
//  See pf_DeepCheck.h for which rule each code names, which pointer each one
//  fires at, and why G4 is not here.  This file is the implementation and the
//  citations beside it.
//===========================================================================

namespace
{

const char* const PF_DEEP_BEGIN_MARKER = "\n#@begin_constraints";
const char* const PF_DEEP_END_MARKER   = "\n#@end_constraints";

/// Trim ASCII whitespace from both ends.
std::string trimmed(const std::string& text)
{
    std::size_t a = 0;
    std::size_t b = text.size();
    while (a < b && (text[a] == ' ' || text[a] == '\t' || text[a] == '\r' || text[a] == '\n')) ++a;
    while (b > a && (text[b - 1U] == ' ' || text[b - 1U] == '\t' ||
                     text[b - 1U] == '\r' || text[b - 1U] == '\n')) --b;
    return text.substr(a, b - a);
}

/// The "message" field of one pf_Error.h JSON log record, which is what
/// PF_RETURN_ERROR_NATIVE wrote to std::cerr before pf_BlockPlan::generate
/// returned false (pf_Error.h, log()).  The LAST record is returned, because
/// the generator's own refusal is the last thing it logs before returning.
std::string messageFromErrorRecords(const std::string& captured)
{
    const std::string key = "\"message\":\"";
    std::string       found;
    std::size_t       at = 0;

    while ((at = captured.find(key, at)) != std::string::npos)
    {
        const std::size_t start = at + key.size();
        std::string       value;
        std::size_t       i = start;
        while (i < captured.size() && captured[i] != '"')
        {
            // The writer escapes with backslashes (pf_Error.h jsonEscape), so a
            // \" is part of the value rather than its terminator.
            if (captured[i] == '\\' && (i + 1U) < captured.size())
            {
                value.push_back(captured[i + 1U]);
                i += 2U;
                continue;
            }
            value.push_back(captured[i]);
            ++i;
        }
        found = value;
        at    = (i < captured.size()) ? (i + 1U) : captured.size();
    }
    return found;
}

/// BOTH standard streams redirected into buffers for the lifetime of the guard,
/// and restored on every path INCLUDING an exception.
///
/// std::cerr, because PF_RETURN_ERROR_NATIVE writes a structured JSON record
/// there before pf_BlockPlan::generate returns false and that record IS the
/// message the reviewer is about to build -- and because a raw log record does
/// not belong on a user's stderr.
///
/// std::cout, AND THAT ONE IS A MEASUREMENT RATHER THAN A PRECAUTION.
/// pf_BlockPlan.cpp carries `#if Debug_Output >= 1` writes (Debug_Output is 0
/// unless the CMake option PF_DEBUG_OUTPUT, OFF by default, is ON), and in a
/// build that compiles them, calling generate() puts 417 bytes of
/// "genBlockFile()" and MPS-column tracing onto pf_App's STDOUT, on a document
/// that PASSES (measured). That breaks the rule that a passing --deep adds
/// nothing.
///
/// The round trip takes the same measure for the identical reason
/// (pf_Submit_Flow.cpp, buildRoundTripPlan(): pf_GraphMap's reader "is full of
/// #if Debug_Output == 1 writes", so the round trip runs with std::cout
/// pointed at a local sink, and on FAILURE the sink goes to stderr before the
/// refusal). Same discipline here: discarded on success, surfaced on failure.
class StreamCapture
{
public:
    StreamCapture()
        : m_SavedErr(std::cerr.rdbuf(m_ErrSink.rdbuf())),
          m_SavedOut(std::cout.rdbuf(m_OutSink.rdbuf()))
    {}
    ~StreamCapture()
    {
        std::cerr.rdbuf(m_SavedErr);
        std::cout.rdbuf(m_SavedOut);
    }
    std::string errText() const { return m_ErrSink.str(); }
    std::string outText() const { return m_OutSink.str(); }

private:
    std::ostringstream m_ErrSink;
    std::ostringstream m_OutSink;
    std::streambuf*    m_SavedErr;
    std::streambuf*    m_SavedOut;

    StreamCapture(const StreamCapture&);
    StreamCapture& operator=(const StreamCapture&);
};

/// The MPS section a line belongs to.  ROWS / COLUMNS / BOUNDS / RANGES /
/// RHS / ENDATA start at column 0; everything inside a section is indented.
bool isSectionHeader(const std::string& line)
{
    return !line.empty() && line[0] != ' ' && line[0] != '\t' && line[0] != '*';
}

std::vector<std::string> splitLines(const std::string& text)
{
    std::vector<std::string> lines;
    std::istringstream       stream(text);
    std::string              line;
    while (std::getline(stream, line))
    {
        if (!line.empty() && line[line.size() - 1U] == '\r') line.erase(line.size() - 1U);
        lines.push_back(line);
    }
    return lines;
}

std::vector<std::string> tokensOf(const std::string& line)
{
    std::vector<std::string> out;
    std::istringstream       stream(line);
    std::string              token;
    while (stream >> token) out.push_back(token);
    return out;
}

/// Every `subto <name>:` label in a stretch of Zimpl text, with Zimpl comment
/// handling -- a `#` or `//` runs to end of line, so a commented-out row is not
/// a row.  Deliberately a token scan and nothing more: a source that states its
/// rows some other way contributes no names, which makes the rule silent rather
/// than wrong.  That is pf_ZimplStaging::declaredVariableNames's own discipline,
/// applied to `subto`.
void subtoNamesIn(const std::string& source, std::vector<std::string>& names)
{
    const std::vector<std::string> lines = splitLines(source);
    for (std::size_t i = 0; i < lines.size(); ++i)
    {
        std::string line = lines[i];

        const std::size_t hash = line.find('#');
        const std::size_t slash = line.find("//");
        std::size_t cut = std::string::npos;
        if (hash != std::string::npos) cut = hash;
        if (slash != std::string::npos && (cut == std::string::npos || slash < cut)) cut = slash;
        if (cut != std::string::npos) line = line.substr(0, cut);

        const std::size_t at = line.find("subto");
        if (at == std::string::npos) continue;
        // `subto` must be a token: preceded by nothing or by whitespace.
        if (at != 0 && line[at - 1U] != ' ' && line[at - 1U] != '\t') continue;

        std::size_t i2 = at + 5U;
        while (i2 < line.size() && (line[i2] == ' ' || line[i2] == '\t')) ++i2;
        std::string label;
        while (i2 < line.size() && line[i2] != ':' && line[i2] != ' ' && line[i2] != '\t')
        {
            label.push_back(line[i2]);
            ++i2;
        }
        if (!label.empty()) names.push_back(label);
    }
}

/// A master source split into what is INSIDE the constraint markers and what is
/// OUTSIDE them.  The marker literals and the search discipline are
/// pf_ZimplStaging::stripConstraintRegions's own -- the same "\n#@begin_
/// constraints" / "\n#@end_constraints" finds, in the same order, so a region
/// this function calls inside is exactly a region that function strips.  It is
/// stated here rather than added to pf_ZimplStaging because that unit's contract
/// is to RETURN THE REMAINDER, and G3 needs the complement.
void splitConstraintRegions(
    const std::string& source,
    std::string&       inside,
    std::string&       outside)
{
    inside.clear();
    outside.clear();

    std::string::size_type at = 0;
    while (true)
    {
        const std::string::size_type pos1 = source.find(PF_DEEP_BEGIN_MARKER, at);
        if (pos1 == std::string::npos)
        {
            outside += source.substr(at);
            break;
        }
        const std::string::size_type pos2 = source.find(PF_DEEP_END_MARKER, pos1 + 1U);
        if (pos2 == std::string::npos)
        {
            // An UNMATCHED begin.  The codec's zimpl.marker_pairing refuses this
            // document before --deep is entered, so this arm is defensive: what
            // is left is treated as outside rather than guessed at.
            outside += source.substr(at);
            break;
        }
        outside += source.substr(at, pos1 + 1U - at);
        inside  += source.substr(pos1 + 1U, pos2 - pos1);

        const std::string::size_type pos3 = source.find("\n", pos2 + 1U);
        if (pos3 == std::string::npos) break;
        at = pos3 + 1U;
    }
}

/// Whether `haystack` carries the service id `needle`, by Z22's rule: as a
/// WHOLE TOKEN, never as a substring. The rule is the block
/// plan's own and it is one function in one header (pf_ServiceIdToken.h), so
/// this mirror and the runtime cannot drift apart: 1005 is not carried by
/// `P0$10058$x1`, and a document with leaves at 1005 and 10058 is legal.
bool carriesId(const std::string& haystack, const std::string& needle)
{
    return pf_CarriesIdToken(haystack, needle);
}

} // namespace


namespace pf_DeepCheck
{

std::unordered_map<unsigned long long, int> blocksFor(
    const pf_StagingPlan::pf_StagingUnit& unit)
{
    std::unordered_map<unsigned long long, int> blocks;
    for (std::size_t k = 0; k < unit.orderedChildServiceIds.size(); ++k)
    {
        // FIRST WINS, exactly as the wire listener's insert() does: a service id
        // that appears twice keeps its first block
        // (pf_RmpService_Rmp_Listener.cpp, on_data_available(), and
        // pf_StagingPlan.h states the same of orderedChildServiceIds).
        blocks.insert(std::make_pair(unit.orderedChildServiceIds[k], static_cast<int>(k)));
    }
    return blocks;
}

bool subIdsOf(const pf_StagingPlan::pf_StagingUnit& unit, std::string& subIds)
{
    subIds.clear();
    for (std::size_t d = 0; d < unit.dataFiles.size(); ++d)
    {
        // The manager's own name for it: m_SubIdsFileName = "subprobs.data"
        // (pf_RmpService_Solver_Manager::setupRmp()), matched the way the
        // manager matches it (there too, an equality on logicalName).
        if (unit.dataFiles[d].logicalName == "subprobs.data")
        {
            subIds = unit.dataFiles[d].bytes;
            return true;
        }
    }
    return false;
}

std::vector<TblRow> parseTbl(const std::string& tbl)
{
    std::vector<TblRow> rows;
    const std::vector<std::string> lines = splitLines(tbl);

    for (std::size_t i = 0; i < lines.size(); ++i)
    {
        const std::vector<std::string> token = tokensOf(lines[i]);
        // zimpl <kind> <index> <abbr> "<fullName>" [<coefficient>]
        if (token.size() < 5U) continue;
        if (token[0] != "zimpl") continue;

        TblRow row;
        row.kind = token[1];
        row.abbr = token[3];

        std::string name = token[4];
        if (name.size() >= 2U && name[0] == '"' && name[name.size() - 1U] == '"')
        {
            row.quoted   = true;
            row.fullName = name.substr(1U, name.size() - 2U);
        }
        else
        {
            // Z25's hazard, preserved rather than repaired: the .tbl scan is
            // whitespace-separated, so a full name containing a space arrives
            // split.  The row is kept with what is read and marked unquoted;
            // the reviewer refuses nothing on it, because Z25 is the RMP setup's
            // rule and it is CHECKED-AT-RUNTIME there already.
            row.fullName = name;
        }
        rows.push_back(row);
    }
    return rows;
}

bool isMasterRowName(const std::string& fullNameUnquoted)
{
    // Z21's test is the prefix `rmp` AND NOTHING MORE, which is why `rmpx_1_` is
    // a master row too.  The enforcing site reads indices 1..3 of the QUOTED
    // form because index 0 is the opening quote; this function is given the
    // unquoted name, so it reads 0..2.
    return fullNameUnquoted.compare(0, 3, "rmp") == 0;
}

std::vector<std::string> subIdLines(const std::string& subIds)
{
    std::vector<std::string> ids;
    const std::vector<std::string> lines = splitLines(subIds);
    for (std::size_t i = 0; i < lines.size(); ++i)
    {
        const std::string id = trimmed(lines[i]);
        if (!id.empty()) ids.push_back(id);
    }
    return ids;
}

std::set<std::string> integerColumnsOf(const std::string& mps)
{
    std::set<std::string> integers;
    const std::vector<std::string> lines = splitLines(mps);

    bool inColumns = false;
    bool inInteger = false;

    for (std::size_t i = 0; i < lines.size(); ++i)
    {
        const std::string& line = lines[i];
        if (line.empty() || line[0] == '*') continue;

        if (isSectionHeader(line))
        {
            const std::vector<std::string> head = tokensOf(line);
            inColumns = (!head.empty() && head[0] == "COLUMNS");
            if (!inColumns) inInteger = false;
            continue;
        }
        if (!inColumns) continue;

        if (line.find("'MARKER'") != std::string::npos)
        {
            if (line.find("'INTORG'") != std::string::npos) inInteger = true;
            if (line.find("'INTEND'") != std::string::npos) inInteger = false;
            continue;
        }
        if (!inInteger) continue;

        const std::vector<std::string> token = tokensOf(line);
        if (!token.empty()) integers.insert(token[0]);
    }
    return integers;
}

bool objectiveCoefficientOf(
    const std::string& mps,
    const std::string& abbreviatedColumn,
    double&            coefficient)
{
    coefficient = 0.0;
    if (abbreviatedColumn.empty()) return false;

    const std::vector<std::string> lines = splitLines(mps);

    // The objective row is the ROWS section's `N` row.  Zimpl writes exactly
    // one, named OBJECTIV.
    std::string objectiveRow;
    bool        inRows = false;
    for (std::size_t i = 0; i < lines.size(); ++i)
    {
        const std::string& line = lines[i];
        if (line.empty() || line[0] == '*') continue;
        if (isSectionHeader(line))
        {
            const std::vector<std::string> head = tokensOf(line);
            inRows = (!head.empty() && head[0] == "ROWS");
            continue;
        }
        if (!inRows) continue;
        const std::vector<std::string> token = tokensOf(line);
        if (token.size() >= 2U && token[0] == "N") { objectiveRow = token[1]; break; }
    }
    if (objectiveRow.empty()) return false;

    bool inColumns = false;
    bool found     = false;
    for (std::size_t i = 0; i < lines.size(); ++i)
    {
        const std::string& line = lines[i];
        if (line.empty() || line[0] == '*') continue;
        if (isSectionHeader(line))
        {
            const std::vector<std::string> head = tokensOf(line);
            inColumns = (!head.empty() && head[0] == "COLUMNS");
            continue;
        }
        if (!inColumns) continue;
        if (line.find("'MARKER'") != std::string::npos) continue;

        const std::vector<std::string> token = tokensOf(line);
        // <column> <row> <value> [<row> <value>]
        if (token.size() < 3U || token[0] != abbreviatedColumn) continue;
        for (std::size_t t = 1U; (t + 1U) < token.size(); t += 2U)
        {
            if (token[t] != objectiveRow) continue;
            coefficient = std::strtod(token[t + 1U].c_str(), NULL);
            found       = true;
        }
    }
    return found;
}

/// Z52. What the theta-floor rule reads off one compiled model:
/// every column's objective coefficient and bounds, the objective's constant,
/// and the floor the model puts on ONE column (its lower bound or a one-term
/// row on it, whichever binds).  MPS defaults: a column is [0, +inf) until
/// BOUNDS says otherwise; 1e30 and beyond is infinite, as CoinMpsIO reads it.
struct MpsObjectiveAndBounds
{
    std::vector<std::string>      columns;       ///< in COLUMNS order
    std::map<std::string, double> cost;          ///< objective coefficient
    std::map<std::string, double> lower;
    std::map<std::string, double> upper;
    double                        constant = 0.0;
    bool                          ok       = false;
};

MpsObjectiveAndBounds readObjectiveAndBounds(const std::string& mps)
{
    const double infinity = std::numeric_limits<double>::infinity();
    MpsObjectiveAndBounds out;
    const std::vector<std::string> lines = splitLines(mps);

    std::string section;
    std::string objectiveRow;
    for (std::size_t i = 0; i < lines.size(); ++i)
    {
        const std::string& line = lines[i];
        if (line.empty() || line[0] == '*') continue;
        if (isSectionHeader(line))
        {
            const std::vector<std::string> head = tokensOf(line);
            section = head.empty() ? std::string() : head[0];
            continue;
        }
        const std::vector<std::string> token = tokensOf(line);
        if (token.empty()) continue;

        if (section == "ROWS")
        {
            if (objectiveRow.empty() && token.size() >= 2U && token[0] == "N") objectiveRow = token[1];
        }
        else if (section == "COLUMNS")
        {
            if (line.find("'MARKER'") != std::string::npos || token.size() < 3U) continue;
            const std::string& column = token[0];
            if (out.lower.find(column) == out.lower.end())
            {
                out.columns.push_back(column);
                out.lower[column] = 0.0;
                out.upper[column] = infinity;
                out.cost[column]  = 0.0;
            }
            for (std::size_t t = 1U; (t + 1U) < token.size(); t += 2U)
            {
                if (token[t] == objectiveRow) out.cost[column] = std::strtod(token[t + 1U].c_str(), NULL);
            }
        }
        else if (section == "RHS")
        {
            // <set> <row> <value> [<row> <value>]; the set name may be absent.
            for (std::size_t t = (token.size() % 2U == 1U) ? 1U : 0U; (t + 1U) < token.size(); t += 2U)
            {
                // The objective row's RHS is MINUS its constant.
                if (token[t] == objectiveRow) out.constant = -std::strtod(token[t + 1U].c_str(), NULL);
            }
        }
        else if (section == "BOUNDS")
        {
            const std::string& type = token[0];
            const bool valueless = (type == "FR" || type == "MI" || type == "PL" || type == "BV");
            if (token.size() < (valueless ? 2U : 3U)) continue;
            // <type> <set> <column> [<value>]; a valueless type carries none.
            const std::string column = valueless ? token[token.size() >= 3U ? 2U : 1U]
                                                 : token[token.size() - 2U];
            double value = valueless ? 0.0 : std::strtod(token.back().c_str(), NULL);
            if (value >= 1.0e30)  value = infinity;
            if (value <= -1.0e30) value = -infinity;
            if (out.lower.find(column) == out.lower.end()) continue;
            if (type == "UP" || type == "UI" || type == "SC")
            {
                out.upper[column] = value;
                if (value < 0.0 && out.lower[column] == 0.0) out.lower[column] = -infinity;
            }
            else if (type == "LO" || type == "LI") out.lower[column] = value;
            else if (type == "FX") { out.lower[column] = value; out.upper[column] = value; }
            else if (type == "FR") { out.lower[column] = -infinity; out.upper[column] = infinity; }
            else if (type == "MI") out.lower[column] = -infinity;
            else if (type == "PL") out.upper[column] = infinity;
            else if (type == "BV") { out.lower[column] = 0.0; out.upper[column] = 1.0; }
        }
    }
    out.ok = !objectiveRow.empty();
    return out;
}

/// The floor a compiled model puts on \p column: its lower bound, raised by any
/// ONE-TERM row on it (`subto theta_floor: pf_theta >= 0;` compiles to a row,
/// not a bound).  -infinity when neither binds.
double columnFloorOf(const std::string& mps, const std::string& column, double lowerBound)
{
    const double infinity = std::numeric_limits<double>::infinity();
    const std::vector<std::string> lines = splitLines(mps);

    std::map<std::string, char>   sense;
    std::map<std::string, int>    terms;
    std::map<std::string, double> coefficient;
    std::map<std::string, double> rhs;
    std::map<std::string, double> range;
    std::string section;
    for (std::size_t i = 0; i < lines.size(); ++i)
    {
        const std::string& line = lines[i];
        if (line.empty() || line[0] == '*') continue;
        if (isSectionHeader(line))
        {
            const std::vector<std::string> head = tokensOf(line);
            section = head.empty() ? std::string() : head[0];
            continue;
        }
        const std::vector<std::string> token = tokensOf(line);
        if (token.empty()) continue;
        if (section == "ROWS" && token.size() >= 2U) sense[token[1]] = token[0][0];
        else if (section == "RANGES")
        {
            for (std::size_t t = (token.size() % 2U == 1U) ? 1U : 0U; (t + 1U) < token.size(); t += 2U)
            {
                range[token[t]] = std::strtod(token[t + 1U].c_str(), NULL);
            }
        }
        else if (section == "COLUMNS")
        {
            if (line.find("'MARKER'") != std::string::npos || token.size() < 3U) continue;
            for (std::size_t t = 1U; (t + 1U) < token.size(); t += 2U)
            {
                const double value = std::strtod(token[t + 1U].c_str(), NULL);
                if (value == 0.0) continue;
                ++terms[token[t]];
                if (token[0] == column) coefficient[token[t]] = value;
            }
        }
        else if (section == "RHS")
        {
            for (std::size_t t = (token.size() % 2U == 1U) ? 1U : 0U; (t + 1U) < token.size(); t += 2U)
            {
                rhs[token[t]] = std::strtod(token[t + 1U].c_str(), NULL);
            }
        }
    }

    double floor = lowerBound;
    for (std::map<std::string, double>::const_iterator it = coefficient.begin();
         it != coefficient.end(); ++it)
    {
        if (terms[it->first] != 1) continue;
        const char rowSense = sense.count(it->first) ? sense[it->first] : 'N';
        if (rowSense != 'E' && rowSense != 'G' && rowSense != 'L') continue;
        // the row's interval [low, high], a RANGES entry included (an L row is
        // [b - |R|, b], a G row [b, b + |R|], an E row [b, b + R] or [b + R, b]
        // by R's sign); the one term a*x puts x at or above low/a when a > 0 and
        // high/a when a < 0 -- the loaded LP's row bounds, as the runtime reads them
        const double b = rhs.count(it->first) ? rhs[it->first] : 0.0;
        double low = -infinity;
        double high = infinity;
        const bool ranged = range.count(it->first) != 0U;
        const double r = ranged ? range[it->first] : 0.0;
        if (rowSense == 'E') { low = b; high = b; if (ranged) { if (r >= 0.0) high = b + r; else low = b + r; } }
        else if (rowSense == 'G') { low = b; if (ranged) high = b + std::fabs(r); }
        else { high = b; if (ranged) low = b - std::fabs(r); }
        const double a = it->second;
        const double implied = (a > 0.0) ? ((low == -infinity) ? -infinity : low / a)
                                         : ((high == infinity) ? -infinity : high / a);
        if (implied > floor) floor = implied;
    }
    return floor;
}

/// Z52. A lower bound on one compiled model's objective over its COLUMN BOUNDS
/// alone, by the rule a resource master's child applies to its own model
/// (pf_ObjectiveFloorOverBounds, pf_ObjectiveFloor.h): the constant plus, per
/// objective column, its cost times the bound its sign takes it to, the
/// products summed exactly and the sum taken at or below its exact value. A
/// negative coefficient on a column unbounded above (or a positive one on a
/// column unbounded below) makes the bound -infinity and names that column in
/// \p unboundedColumn. Rows are not read, so the bound is weaker than the
/// recourse's true minimum -- and valid, which is all the theta-floor rule
/// needs. pf_DeepCheck_Tests declares it locally (no header change).
double objectiveFloorOverBounds(const std::string& mps, std::string& unboundedColumn)
{
    unboundedColumn.clear();
    const MpsObjectiveAndBounds model = readObjectiveAndBounds(mps);
    if (!model.ok)
    {
        unboundedColumn = "<no objective row>";
        return -std::numeric_limits<double>::infinity();
    }
    std::vector<double> cost, lower, upper;
    cost.reserve(model.columns.size());
    lower.reserve(model.columns.size());
    upper.reserve(model.columns.size());
    for (std::size_t i = 0; i < model.columns.size(); ++i)
    {
        const std::string& column = model.columns[i];
        cost.push_back(model.cost.find(column)->second);
        lower.push_back(model.lower.find(column)->second);
        upper.push_back(model.upper.find(column)->second);
    }
    return pf_ObjectiveFloorOverBounds(model.columns, cost, lower, upper, model.constant, unboundedColumn);
}

/// Z52. The floor a compiled model puts on \p column, as the
/// resource master reads it (pf_BendersMaster's authoredThetaFloor): the
/// column's lower bound raised by any one-term row on it.  -infinity when the
/// column is free below or absent.
double columnFloor(const std::string& mps, const std::string& column)
{
    const MpsObjectiveAndBounds model = readObjectiveAndBounds(mps);
    const std::map<std::string, double>::const_iterator lower = model.lower.find(column);
    if (lower == model.lower.end()) return -std::numeric_limits<double>::infinity();
    return columnFloorOf(mps, column, lower->second);
}

bool symbolResolves(
    const std::string& mps,
    const std::string& tbl,
    const std::string& symbol)
{
    if (symbol.empty()) return false;

    // Z42's ORDER, quoted from the memo: "The lookup consults the MPS column
    // names first and the .tbl full-name aliases second, never over them"
    // (pf_TblFullNameToMpsName() in pf_ResourceDrive.cpp, called from
    // setupResourceSubproblem()).
    const std::vector<std::string> lines = splitLines(mps);
    bool inColumns = false;
    for (std::size_t i = 0; i < lines.size(); ++i)
    {
        const std::string& line = lines[i];
        if (line.empty() || line[0] == '*') continue;
        if (isSectionHeader(line))
        {
            const std::vector<std::string> head = tokensOf(line);
            inColumns = (!head.empty() && head[0] == "COLUMNS");
            continue;
        }
        if (!inColumns) continue;
        if (line.find("'MARKER'") != std::string::npos) continue;
        const std::vector<std::string> token = tokensOf(line);
        if (!token.empty() && token[0] == symbol) return true;
    }

    const std::vector<TblRow> rows = parseTbl(tbl);
    for (std::size_t r = 0; r < rows.size(); ++r)
    {
        if (rows[r].kind != "v") continue;
        if (rows[r].fullName == symbol) return true;
    }
    return false;
}


//---------------------------------------------------------------------------
//  THE RULE PASS.  One master unit at a time for the routing rules, one unit at
//  a time for the scoping rules, and the DOCUMENT for the resource path.
//---------------------------------------------------------------------------
namespace
{

const std::string* artifactOf(
    const pf_ZimplCompileResult& compiled,
    pf_ZimplArtifact::Kind       kind)
{
    return compiled.artifact(kind);
}

std::string pointerFor(
    const std::map<unsigned long long, std::string>& pointerByModuleId,
    unsigned long long                               moduleId)
{
    const std::map<unsigned long long, std::string>::const_iterator found =
        pointerByModuleId.find(moduleId);
    return found == pointerByModuleId.end() ? std::string() : found->second;
}

bool isMasterRole(pf_StagingPlan::NodeRole role)
{
    return role == pf_StagingPlan::NodeRole::RootMaster ||
           role == pf_StagingPlan::NodeRole::MidMasterHalf;
}

} // namespace


/// (a) BLOCK ASSIGNMENT, and the unblocked-column rule.
static std::size_t checkBlockAssignment(
    const pf_StagingPlan::pf_StagingUnit& unit,
    const std::string&                    tbl,
    const std::string&                    mps,
    const std::string&                    pointer,
    pf_ProblemInput_Report&               report)
{
    std::size_t refused = 0U;

    std::string subIds;
    const bool  subIdsPresent = subIdsOf(unit, subIds);

    pf_BlockPlan::Names names;
    // The manager's own four, so a message this check surfaces reads exactly as
    // the one a live RMP service would print
    // (pf_RmpService_Solver_Manager::setupRmp()).
    names.tbl    = "Pf.tbl";
    names.subIds = "subprobs.data";
    names.mps    = "Pf.mps";
    names.block  = "Pf.block";

    std::string                                                  blockText;
    std::unordered_map<std::string, int>                          fn_2_col;
    std::unordered_map<std::string, std::string>                  abbr_2_fn;
    std::set<std::string>                                         unblocked;
    std::unordered_map<int, std::vector<pfDecomp_ns::IdxAndFn> >  redCostX;

    bool        ok = false;
    std::string captured;
    std::string traced;
    {
        // BOTH streams, for the two reasons StreamCapture's header gives: the
        // refusal text is on stderr and is wanted, and the generator's
        // Debug_Output tracing is on stdout and must not reach a user's.
        StreamCapture capture;
        ok = pf_BlockPlan::generate(
            tbl, subIds, subIdsPresent, mps, blocksFor(unit), names,
            blockText, fn_2_col, abbr_2_fn, unblocked, redCostX);
        captured = capture.errText();
        traced   = capture.outText();
    }

    // F-D's rule, applied: on FAILURE what the generator traced goes to stderr
    // before the refusal, because a diagnostic swallowed by a sink is a
    // diagnostic lost. On success it is discarded, and that is what preserves
    // the byte claim.
    if (!ok && !traced.empty())
    {
        std::cerr << traced;
    }

    if (!ok)
    {
        const std::string said = messageFromErrorRecords(captured);
        std::ostringstream message;
        message << unit.roleText << " " << unit.serviceId << " " << unit.entryFileName
                << ": the block generator refused this master's compiled artifacts: "
                << (said.empty() ? std::string("the generator reported no message text") : said);

        //  NAME THE ROWS THAT COULD NOT BE ROUTED. MESSAGE ONLY.
        //
        //  The generator's own sentence is "A non-RMP constraint row does not
        //  contain a recognized subproblem service ID", and it names no row. On
        //  the Zimpl feature matrix that sentence is the answer FIFTEEN TIMES
        //  OUT OF FIFTEEN, once for every feature written into a child template
        //  as a SCALAR sub row -- because a scalar row's emitted full name
        //  carries no id for Z22's scan to find, while the same row
        //  written `forall <s> in subprob_ids ... do` comes out as
        //  `sub000_002_feature$10058` and routes. The rule is about the emitted
        //  NAME, so the reviewer can compute exactly which names lack an id and
        //  say so; an author reading the generator's sentence alone cannot.
        //
        //  This adds no code and no pointer. It appends to a message that is
        //  already only produced on a REFUSED document, so the flag-off byte
        //  claim is untouched.
        {
            const std::vector<std::string> ids = subIdLines(subIds);
            const std::vector<TblRow>      rows = parseTbl(tbl);
            std::vector<std::string>       unrouted;
            for (std::size_t r = 0; r < rows.size() && unrouted.size() < 8U; ++r)
            {
                if (rows[r].kind != "c") continue;
                if (isMasterRowName(rows[r].fullName)) continue;
                bool carriesAnId = false;
                for (std::size_t i = 0; i < ids.size(); ++i)
                {
                    if (carriesId(rows[r].fullName, ids[i]))
                    {
                        carriesAnId = true;
                        break;
                    }
                }
                if (!carriesAnId) unrouted.push_back(rows[r].fullName);
            }
            if (!unrouted.empty())
            {
                message << " The non-rmp* row(s) whose emitted name carries none of"
                        << " this master's subprobs.data ids: ";
                for (std::size_t i = 0; i < unrouted.size(); ++i)
                {
                    message << (i == 0U ? "" : ", ") << "'" << unrouted[i] << "'";
                }
                message << ". A row a child owns must be GENERATED over that"
                           " level's per-child id set -- `forall <s> in"
                           " subprob_ids with card(...) > 0 do` -- so that the id"
                           " reaches its emitted name; a scalar sub* row cannot"
                           " be routed to any child.";
            }
        }

        report.error(pointer, "zimpl.block_unassigned", message.str());
        return 1U;
    }

    // zimpl.column_unblocked -- AN ADVISORY.
    //
    // A column's block is the block of the ROWS it appears in: that is DIP's
    // rule (DecompApp::createModels marks a column active in a block when it
    // has a coefficient in one of the block's rows, and files every other
    // column master-only), and it is the plan's rule too. So a
    // column that appears in no block row is THIS MASTER'S OWN column, priced
    // at the master, whatever its name says.
    //
    // That is ordinary modelling for a column whose name carries no child id
    // (a master-only `extra`, a global G, Zimpl's objective constant __ObjO).
    // It is worth saying when the name DOES carry a child's id and the column
    // is costed: xxb5-rowless's BONUS[s] (cost -3, in no row) reads as the
    // child's bonus, and it is not -- the child's compiled model declares it in
    // none of its rows, and the master chooses it. The run is right (optimal
    // -1.0), so this changes no exit.
    (void)unblocked;
    {
        const std::vector<std::string> ids  = subIdLines(subIds);
        const std::vector<TblRow>      rows = parseTbl(tbl);

        // A row is a BLOCK row when it is not rmp*-named and carries a child
        // id as a whole token -- the plan's own routing (Z21, Z22).
        std::set<std::string> blockRows;
        std::map<std::string, std::string> fullNameOfColumn;
        std::vector<std::string> columnOrder;
        for (std::size_t r = 0; r < rows.size(); ++r)
        {
            if (rows[r].kind == "v")
            {
                fullNameOfColumn[rows[r].abbr] = rows[r].fullName;
                columnOrder.push_back(rows[r].abbr);
                continue;
            }
            if (rows[r].kind != "c" || isMasterRowName(rows[r].fullName)) continue;
            for (std::size_t i = 0; i < ids.size(); ++i)
            {
                if (carriesId(rows[r].fullName, ids[i])) { blockRows.insert(rows[r].abbr); break; }
            }
        }

        // The COLUMNS section: which rows each column has a coefficient in,
        // and its objective coefficient.
        std::set<std::string> inBlockRow;
        std::map<std::string, double> cost;
        const std::vector<std::string> lines = splitLines(mps);
        bool inColumns = false;
        for (std::size_t i = 0; i < lines.size(); ++i)
        {
            const std::string& line = lines[i];
            if (line.empty() || line[0] == '*') continue;
            if (isSectionHeader(line))
            {
                const std::vector<std::string> head = tokensOf(line);
                inColumns = (!head.empty() && head[0] == "COLUMNS");
                continue;
            }
            if (!inColumns || line.find("'MARKER'") != std::string::npos) continue;
            const std::vector<std::string> token = tokensOf(line);
            for (std::size_t k = 1; k + 1 < token.size(); k += 2)
            {
                if (token[k] == "OBJECTIV")
                {
                    cost[token[0]] = std::strtod(token[k + 1].c_str(), NULL);
                }
                else if (blockRows.count(token[k]) != 0U)
                {
                    inBlockRow.insert(token[0]);
                }
            }
        }

        for (std::size_t c = 0; c < columnOrder.size(); ++c)
        {
            const std::string& abbr = columnOrder[c];
            if (inBlockRow.count(abbr) != 0U) continue;
            const std::map<std::string, double>::const_iterator costed = cost.find(abbr);
            if (costed == cost.end() || costed->second == 0.0) continue;

            const std::string& fullName = fullNameOfColumn[abbr];
            std::string carried;
            for (std::size_t i = 0; i < ids.size(); ++i)
            {
                if (carriesId(fullName, ids[i])) { carried = ids[i]; break; }
            }
            if (carried.empty()) continue;

            std::ostringstream message;
            message << unit.roleText << " " << unit.serviceId << " " << unit.entryFileName
                    << ": column " << fullName << " carries the child service id " << carried
                    << " and has an objective coefficient, but it appears in no row of any"
                       " child's block, so it is this master's OWN column: the master prices and"
                       " chooses it. Child " << carried << "'s compiled model declares it too, in"
                       " none of its rows, and the value the child gives it is not the one the"
                       " answer takes. If the child is meant to decide it, give it a coefficient in"
                       " one of that child's rows.";
            report.advisory(pointer, "zimpl.column_unblocked", message.str());
        }
    }
    return refused;
}


/// (a2) A column in the rows of two blocks.
///
/// DIP's own rule decides a column's block by the rows it appears in
/// (DecompApp::createModels marks a column active in EVERY block one of whose
/// rows carries a coefficient for it), and the plan's rule is
/// DIP's. So a column with coefficients in the rows of two children is active
/// in both: each block prices its own copy, the copies are never tied, and the
/// decomposition solves a different problem from the model (twoblocks-dw: the
/// monolith is 3.0 at z = 1; unrefused, the run ends `infeasible`, objective 1e+80).
/// A row's block is the child id it carries as a whole token -- the plan's
/// routing (Z21, Z22); a row carrying two ids is row_spans_two_children's.
static std::size_t checkColumnSpansTwoBlocks(
    const pf_StagingPlan::pf_StagingUnit& unit,
    const std::string&                    tbl,
    const std::string&                    mps,
    const std::string&                    pointer,
    pf_ProblemInput_Report&               report)
{
    std::string subIds;
    if (!subIdsOf(unit, subIds)) return 0U;

    const std::vector<std::string> ids  = subIdLines(subIds);
    const std::vector<TblRow>      rows = parseTbl(tbl);

    std::map<std::string, std::string> blockOfRow;          // row abbr -> child id
    std::map<std::string, std::string> fullNameOf;          // abbr -> full name
    std::vector<std::string>           columnOrder;
    for (std::size_t r = 0; r < rows.size(); ++r)
    {
        fullNameOf[rows[r].abbr] = rows[r].fullName;
        if (rows[r].kind == "v")
        {
            columnOrder.push_back(rows[r].abbr);
            continue;
        }
        if (rows[r].kind != "c" || isMasterRowName(rows[r].fullName)) continue;
        for (std::size_t i = 0; i < ids.size(); ++i)
        {
            if (carriesId(rows[r].fullName, ids[i])) { blockOfRow[rows[r].abbr] = ids[i]; break; }
        }
    }

    // column abbr -> (child id -> the first of its rows the column is in)
    std::map<std::string, std::map<std::string, std::string> > blocksOfColumn;
    const std::vector<std::string> lines = splitLines(mps);
    bool inColumns = false;
    for (std::size_t i = 0; i < lines.size(); ++i)
    {
        const std::string& line = lines[i];
        if (line.empty() || line[0] == '*') continue;
        if (isSectionHeader(line))
        {
            const std::vector<std::string> head = tokensOf(line);
            inColumns = (!head.empty() && head[0] == "COLUMNS");
            continue;
        }
        if (!inColumns || line.find("'MARKER'") != std::string::npos) continue;
        const std::vector<std::string> token = tokensOf(line);
        for (std::size_t k = 1; k + 1 < token.size(); k += 2)
        {
            const std::map<std::string, std::string>::const_iterator block =
                blockOfRow.find(token[k]);
            if (block == blockOfRow.end()) continue;
            blocksOfColumn[token[0]].insert(std::make_pair(block->second, token[k]));
        }
    }

    std::size_t refused = 0U;
    for (std::size_t c = 0; c < columnOrder.size(); ++c)
    {
        const std::map<std::string, std::map<std::string, std::string> >::const_iterator spans =
            blocksOfColumn.find(columnOrder[c]);
        if (spans == blocksOfColumn.end() || spans->second.size() < 2U) continue;

        // The blocks in this master's own child order, so the message is stable.
        std::vector<std::string> named;
        for (std::size_t i = 0; i < ids.size() && named.size() < 2U; ++i)
        {
            if (spans->second.count(ids[i]) != 0U) named.push_back(ids[i]);
        }
        const std::string& rowA = spans->second.find(named[0])->second;
        const std::string& rowB = spans->second.find(named[1])->second;

        std::ostringstream message;
        message << unit.roleText << " " << unit.serviceId << " " << unit.entryFileName
                << ": column " << fullNameOf[columnOrder[c]] << " has coefficients in the rows of "
                << spans->second.size() << " children's blocks (block " << named[0] << ": row "
                << fullNameOf[rowA] << "; block " << named[1] << ": row " << fullNameOf[rowB]
                << "). A column is active in every block whose rows it appears in, so each"
                   " block prices its OWN copy of it and nothing ties the copies together: the"
                   " decomposition solves a different problem from the model, without any error."
                   " A column belongs to ONE child; a quantity two children share is a master"
                   " column in master rows -- keep it out of the children's rows and relate it"
                   " to each child's columns in rmp_* rows (Z29).";
        report.error(pointer, "zimpl.column_spans_two_blocks", message.str());
        ++refused;
    }
    return refused;
}


//---------------------------------------------------------------------------
// A `<= 1` STUB OVER A BLOCK THAT EXCLUDES THE ORIGIN.
//
// DIP's master holds, for each block, the block's rows as the PARENT's model
// writes them (the child's stub, `sum P0[k,*] == 1` in every d3 fixture) and
// checks every recomposed point against them (isIPFeasible). When those rows
// ADMIT THE ORIGIN -- every one satisfied at x = 0, and every column in them
// bounded to admit 0, which is what a `<= 1` stub does -- the empty master's
// recomposition (every lambda 0, x = 0) passes, and DIP takes it as its
// incumbent before any column exists (measured: `gUB = 0.000` at p=0).
// That point is legal only if the origin is feasible for the BLOCK -- for its
// child's own compiled model and every descendant's. This rule evaluates the
// child's subtree AT x = 0, from the compiled models the review holds: every
// row and every column bound of every unit below the block, in the plan's
// order. The first one violated at the origin is named, and the stub is
// refused; a `<= 1` stub over a block that admits the origin stays legal.
// The runtime twin is pf_DecompApp::APPisUserFeasible().
//
// x = 0 means every column of the unit at zero, as the compiled model states
// it. That is the question the reviewer can answer without a solve; a block
// whose origin is feasible only through non-zero internal columns is refused
// too, and the repair (`== 1`) is correct for it either way.
//---------------------------------------------------------------------------

/// Rows of one compiled model as MPS writes them: sense, right-hand side and
/// range, and each column's rows. Row and column names are the MPS names (the
/// .tbl's abbreviations).
struct MpsRowsAtOrigin
{
    std::vector<std::string>                           rows;     ///< ROWS order, N excluded
    std::map<std::string, char>                        sense;    ///< E, L or G
    std::map<std::string, double>                      rhs;
    std::map<std::string, double>                      range;
    std::map<std::string, std::set<std::string> >      rowsOfColumn;
};

static MpsRowsAtOrigin readRowsAtOrigin(const std::string& mps)
{
    MpsRowsAtOrigin out;
    const std::vector<std::string> lines = splitLines(mps);
    std::string section;
    for (std::size_t i = 0; i < lines.size(); ++i)
    {
        const std::string& line = lines[i];
        if (line.empty() || line[0] == '*') continue;
        if (isSectionHeader(line))
        {
            const std::vector<std::string> head = tokensOf(line);
            section = head.empty() ? std::string() : head[0];
            continue;
        }
        const std::vector<std::string> token = tokensOf(line);
        if (token.empty()) continue;
        if (section == "ROWS")
        {
            if (token.size() < 2U || token[0] == "N") continue;
            out.rows.push_back(token[1]);
            out.sense[token[1]] = token[0][0];
        }
        else if (section == "COLUMNS")
        {
            if (line.find("'MARKER'") != std::string::npos || token.size() < 3U) continue;
            for (std::size_t t = 1U; (t + 1U) < token.size(); t += 2U)
            {
                if (out.sense.count(token[t]) != 0U) out.rowsOfColumn[token[0]].insert(token[t]);
            }
        }
        else if (section == "RHS" || section == "RANGES")
        {
            for (std::size_t t = (token.size() % 2U == 1U) ? 1U : 0U; (t + 1U) < token.size(); t += 2U)
            {
                if (out.sense.count(token[t]) == 0U) continue;
                const double value = std::strtod(token[t + 1U].c_str(), NULL);
                if (section == "RHS") out.rhs[token[t]] = value;
                else                  out.range[token[t]] = value;
            }
        }
    }
    return out;
}

/// Whether one row admits an activity of 0; \p relation receives "0 <sense> rhs".
static bool rowAdmitsZero(const MpsRowsAtOrigin& model, const std::string& row, std::string& relation)
{
    const double tolerance = 1.0e-9;
    const double infinity  = std::numeric_limits<double>::infinity();
    const char   sense = model.sense.at(row);
    const std::map<std::string, double>::const_iterator rhsAt = model.rhs.find(row);
    const double b = (rhsAt == model.rhs.end()) ? 0.0 : rhsAt->second;
    const std::map<std::string, double>::const_iterator rangeAt = model.range.find(row);
    double lo = -infinity;
    double hi = infinity;
    if (sense == 'E')
    {
        lo = b; hi = b;
        if (rangeAt != model.range.end())
        {
            if (rangeAt->second > 0.0) hi = b + rangeAt->second;
            else                       lo = b + rangeAt->second;
        }
    }
    else if (sense == 'L')
    {
        hi = b;
        if (rangeAt != model.range.end()) lo = b - std::fabs(rangeAt->second);
    }
    else if (sense == 'G')
    {
        lo = b;
        if (rangeAt != model.range.end()) hi = b + std::fabs(rangeAt->second);
    }
    std::ostringstream text;
    text << "0 " << (sense == 'E' ? "==" : (sense == 'L' ? "<=" : ">=")) << " " << b;
    if (rangeAt != model.range.end()) text << " (range " << rangeAt->second << ")";
    relation = text.str();
    return !(0.0 < lo - tolerance || 0.0 > hi + tolerance);
}

/// Full names by MPS name, rows and columns, from a unit's .tbl.
static std::map<std::string, std::string> fullNamesOf(const std::string& tbl)
{
    std::map<std::string, std::string> names;
    const std::vector<TblRow> rows = parseTbl(tbl);
    for (std::size_t r = 0; r < rows.size(); ++r) names[rows[r].abbr] = rows[r].fullName;
    return names;
}

static std::string fullNameOrSelf(const std::map<std::string, std::string>& names, const std::string& abbr)
{
    const std::map<std::string, std::string>::const_iterator found = names.find(abbr);
    return found == names.end() ? abbr : found->second;
}

/// The first row or column bound of one compiled model violated at x = 0, in
/// ROWS order then COLUMNS order; false when the origin satisfies them all.
/// A non-rmp row carrying one of \p stubIds as a whole token is a STUB -- a
/// nested price master's row over one of its own children's blocks, or that
/// row's prefaced copy in the child's model -- and is not evaluated: it
/// constrains which inner column is chosen, not whether the block's own
/// interface can be zero (origin-d3's mid answers the origin while its inner
/// stub is `== 1`, because its interface is only bounded by the inner choice).
/// A row's base name: its full name up to the last '_', which is where Zimpl
/// appends the row's index -- `sub000_001_;1048;` in a master, `sub000_001_1`
/// in the child model the stub is prefaced into.
static std::string rowBaseName(const std::string& fullName)
{
    const std::string::size_type cut = fullName.rfind('_');
    return cut == std::string::npos ? fullName : fullName.substr(0U, cut);
}

static bool firstViolationAtOrigin(const std::string& mps, const std::string& tbl,
                                   const std::set<std::string>& stubIds,
                                   const std::set<std::string>& stubBases, std::string& what)
{
    const double tolerance = 1.0e-9;
    const std::map<std::string, std::string> names = fullNamesOf(tbl);
    const MpsRowsAtOrigin model = readRowsAtOrigin(mps);
    std::set<std::string> ownRows;   // the unit's rows that are not its master's stub
    for (std::size_t r = 0; r < model.rows.size(); ++r)
    {
        const std::string rowName = fullNameOrSelf(names, model.rows[r]);
        bool stub = false;
        if (!isMasterRowName(rowName))
        {
            for (std::set<std::string>::const_iterator id = stubIds.begin();
                 !stub && id != stubIds.end(); ++id)
            {
                stub = carriesId(rowName, *id);
            }
            if (!stub) stub = (stubBases.count(rowBaseName(rowName)) != 0U);
        }
        if (stub) continue;
        ownRows.insert(model.rows[r]);
        std::string relation;
        if (rowAdmitsZero(model, model.rows[r], relation)) continue;
        what = "row " + fullNameOrSelf(names, model.rows[r]) + " (" + relation + ")";
        return true;
    }
    // A column's block is the block of the rows it appears in, the master's rule (DIP files every other column with
    // the master): a column in none of this unit's own rows is its master's, priced and bounded there, and its bounds
    // are not this block's to admit zero.
    const MpsObjectiveAndBounds bounds = readObjectiveAndBounds(mps);
    for (std::size_t c = 0; c < bounds.columns.size(); ++c)
    {
        const std::string& column = bounds.columns[c];
        {
            const std::map<std::string, std::set<std::string> >::const_iterator in = model.rowsOfColumn.find(column);
            bool inOwnRow = false;
            if (in != model.rowsOfColumn.end())
            {
                for (std::set<std::string>::const_iterator row = in->second.begin(); !inOwnRow && row != in->second.end(); ++row)
                {
                    inOwnRow = (ownRows.count(*row) != 0U);
                }
            }
            if (!inOwnRow) continue;
        }
        const double lower = bounds.lower.at(column);
        const double upper = bounds.upper.at(column);
        if (lower <= tolerance && upper >= -tolerance) continue;
        std::ostringstream text;
        text << "the bound of column " << fullNameOrSelf(names, column) << " ("
             << lower << " <= " << fullNameOrSelf(names, column) << " <= " << upper << ")";
        what = text.str();
        return true;
    }
    return false;
}

static std::size_t checkStubOriginInfeasible(
    const pf_StagingPlan::pf_StagingPlanResult&      plan,
    const std::vector<std::size_t>&                  compiledUnits,
    const std::vector<std::string>&                  tblOf,
    const std::vector<std::string>&                  mpsOf,
    const std::set<unsigned long long>&              priceMasterIds,
    const std::map<unsigned long long, std::string>& pointerByModuleId,
    pf_ProblemInput_Report&                          report)
{
    // Every compiled unit with artifacts, by service id, in plan order: a
    // child's subtree is walked through these.
    std::map<unsigned long long, std::vector<std::size_t> > unitsById;
    for (std::size_t c = 0; c < compiledUnits.size(); ++c)
    {
        const std::size_t u = compiledUnits[c];
        if (mpsOf[u].empty() || tblOf[u].empty()) continue;
        unitsById[plan.units[u].serviceId].push_back(u);
    }

    std::size_t refused = 0U;
    for (std::size_t c = 0; c < compiledUnits.size(); ++c)
    {
        const std::size_t                     u    = compiledUnits[c];
        const pf_StagingPlan::pf_StagingUnit& unit = plan.units[u];
        if (!isMasterRole(unit.role) || priceMasterIds.count(unit.serviceId) == 0U) continue;
        if (mpsOf[u].empty() || tblOf[u].empty()) continue;
        std::string subIds;
        if (!subIdsOf(unit, subIds)) continue;

        const std::vector<std::string> ids   = subIdLines(subIds);
        const std::vector<TblRow>      tblRows = parseTbl(tblOf[u]);
        const std::map<std::string, std::string> names = fullNamesOf(tblOf[u]);
        const MpsRowsAtOrigin          master = readRowsAtOrigin(mpsOf[u]);
        const MpsObjectiveAndBounds    masterBounds = readObjectiveAndBounds(mpsOf[u]);

        for (std::size_t i = 0; i < ids.size(); ++i)
        {
            // The block's rows in this master: non-rmp rows carrying its id as a
            // whole token -- the block plan's own rule (Z57 reads them the same way).
            std::vector<std::string> blockRows;
            for (std::size_t r = 0; r < tblRows.size(); ++r)
            {
                if (tblRows[r].kind != "c" || isMasterRowName(tblRows[r].fullName)) continue;
                if (!carriesId(tblRows[r].fullName, ids[i])) continue;
                if (master.sense.count(tblRows[r].abbr) == 0U) continue;
                blockRows.push_back(tblRows[r].abbr);
            }
            if (blockRows.empty()) continue;

            // Do they admit the origin? Every block row at activity 0, and every
            // column in them bounded to admit 0.
            bool admits = true;
            for (std::size_t r = 0; admits && r < blockRows.size(); ++r)
            {
                std::string relation;
                admits = rowAdmitsZero(master, blockRows[r], relation);
            }
            for (std::map<std::string, std::set<std::string> >::const_iterator col =
                     master.rowsOfColumn.begin();
                 admits && col != master.rowsOfColumn.end(); ++col)
            {
                bool inBlock = false;
                for (std::size_t r = 0; !inBlock && r < blockRows.size(); ++r)
                {
                    inBlock = (col->second.count(blockRows[r]) != 0U);
                }
                if (!inBlock || masterBounds.lower.count(col->first) == 0U) continue;
                if (masterBounds.lower.at(col->first) > 1.0e-9 ||
                    masterBounds.upper.at(col->first) < -1.0e-9) admits = false;
            }
            if (!admits) continue;

            // The block's subtree, depth-first in the plan's child order: the
            // first row or bound violated at x = 0. Every unit below a PRICE
            // master is one of that master's blocks, and its rows carrying its
            // own id are the master's stub prefaced into it; a price master's
            // own rows carrying a child's id are its stubs for that child.
            // Neither is evaluated (firstViolationAtOrigin says why).
            char* end = NULL;
            const unsigned long long childId = std::strtoull(ids[i].c_str(), &end, 10);
            // (service id, the unit index of the PRICE master whose block it is,
            // or npos under a resource master)
            std::vector<std::pair<unsigned long long, std::size_t> > stack(
                1U, std::make_pair(childId, u));
            std::set<unsigned long long>    seen;
            std::string                     violation;
            std::string                     where;
            while (!stack.empty() && violation.empty())
            {
                const unsigned long long id = stack.back().first;
                const std::size_t parentMaster = stack.back().second;
                stack.pop_back();
                if (!seen.insert(id).second) continue;
                const std::map<unsigned long long, std::vector<std::size_t> >::const_iterator units =
                    unitsById.find(id);
                if (units == unitsById.end()) continue;

                // The parent price master's stub rows for this block, by base
                // name, so their prefaced copies in this block's model are known.
                std::set<std::string> stubBases;
                if (parentMaster != std::string::npos)
                {
                    std::ostringstream idText;
                    idText << id;
                    const std::vector<TblRow> parentRows = parseTbl(tblOf[parentMaster]);
                    for (std::size_t r = 0; r < parentRows.size(); ++r)
                    {
                        if (parentRows[r].kind != "c" || isMasterRowName(parentRows[r].fullName)) continue;
                        if (carriesId(parentRows[r].fullName, idText.str()))
                        {
                            stubBases.insert(rowBaseName(parentRows[r].fullName));
                        }
                    }
                }

                std::vector<std::pair<unsigned long long, std::size_t> > grandchildren;
                for (std::size_t k = 0; k < units->second.size() && violation.empty(); ++k)
                {
                    const std::size_t v = units->second[k];
                    const pf_StagingPlan::pf_StagingUnit& below = plan.units[v];
                    std::set<std::string> stubIds;
                    {
                        std::ostringstream own;
                        own << below.serviceId;
                        stubIds.insert(own.str());   // under a price master: its stub
                    }
                    if (isMasterRole(below.role) && priceMasterIds.count(below.serviceId) != 0U)
                    {
                        for (std::size_t g = 0; g < below.orderedChildServiceIds.size(); ++g)
                        {
                            std::ostringstream child;
                            child << below.orderedChildServiceIds[g];
                            stubIds.insert(child.str());
                        }
                    }
                    if (firstViolationAtOrigin(mpsOf[v], tblOf[v], stubIds, stubBases, violation))
                    {
                        std::ostringstream at;
                        at << below.roleText << " " << below.serviceId << " " << below.entryFileName;
                        where = at.str();
                    }
                    const bool belowPrices =
                        isMasterRole(below.role) && priceMasterIds.count(below.serviceId) != 0U;
                    for (std::size_t g = 0; g < below.orderedChildServiceIds.size(); ++g)
                    {
                        grandchildren.push_back(std::make_pair(
                            below.orderedChildServiceIds[g],
                            belowPrices ? v : std::string::npos));
                    }
                }
                for (std::size_t g = grandchildren.size(); g > 0U; --g) stack.push_back(grandchildren[g - 1U]);
            }
            if (violation.empty()) continue;

            std::ostringstream message;
            message << unit.roleText << " " << unit.serviceId << " " << unit.entryFileName
                    << ": block " << ids[i] << "'s rows in this master admit the origin (row "
                    << fullNameOrSelf(names, blockRows[0])
                    << " and every other one of them is satisfied at x = 0 -- a `<= 1` stub), but"
                       " the block itself excludes it: " << where << " " << violation
                    << " is violated at x = 0. DIP can then take the origin -- every lambda 0 --"
                       " as an incumbent before any column exists, a point no block proposed"
                       " (B89). Write the stub `== 1` (the block contributes exactly one"
                       " column), or make the origin feasible for the block.";
            report.error(pointerFor(pointerByModuleId, unit.moduleId),
                         pf_ErrorCodes::ZimplStubOriginInfeasible, message.str());
            ++refused;
        }
    }
    return refused;
}

/// (b) G1 -- a row that names two of this master's children.
static std::size_t checkRowSpansTwoChildren(
    const pf_StagingPlan::pf_StagingUnit& unit,
    const std::string&                    tbl,
    const std::string&                    pointer,
    pf_ProblemInput_Report&               report)
{
    std::string subIds;
    if (!subIdsOf(unit, subIds)) return 0U;

    const std::vector<std::string> ids  = subIdLines(subIds);
    const std::vector<TblRow>      rows = parseTbl(tbl);
    std::size_t                    refused = 0U;

    for (std::size_t r = 0; r < rows.size(); ++r)
    {
        if (rows[r].kind != "c") continue;
        // Z21: a row whose full name begins `rmp` is the MASTER's, is routed to
        // the -1 placeholder and is written to no block.  Z29 says that is
        // exactly what a row relating a master variable to a child variable must
        // be named, so an rmp* row spanning two children is CORRECT and is the
        // repair rather than the defect -- pf003m's rmp_003 rows are the worked
        // example, and they carry two ids on purpose.
        if (isMasterRowName(rows[r].fullName)) continue;

        std::vector<std::string> carried;
        for (std::size_t k = 0; k < ids.size(); ++k)
        {
            if (carriesId(rows[r].fullName, ids[k]) &&
                std::find(carried.begin(), carried.end(), ids[k]) == carried.end())
            {
                carried.push_back(ids[k]);
            }
        }
        if (carried.size() < 2U) continue;

        std::ostringstream message;
        message << unit.roleText << " " << unit.serviceId << " " << unit.entryFileName
                << ": row " << rows[r].fullName << " is not rmp*-named and carries "
                << carried.size() << " different child service ids (" << carried[0]
                << ", " << carried[1] << "). The block generator assigns it to the FIRST id"
                   " its scan reaches (Z22), so the row silently constrains one child"
                   " and not the other and the model solves a different problem without any"
                   " error. Rename it rmp_* -- a row relating variables of two children is the"
                   " master's row (Z29).";
        report.error(pointer, "zimpl.row_spans_two_children", message.str());
        ++refused;
    }
    return refused;
}


/// (c) G2 -- a unit whose compiled model declares a foreign child's column.
static std::size_t checkObjectiveLeaksSiblingColumns(
    const pf_StagingPlan::pf_StagingUnit&  unit,
    const std::string&                     tbl,
    const std::vector<unsigned long long>& everyServiceId,
    const std::string&                     pointer,
    pf_ProblemInput_Report&                report)
{
    // What this unit MAY name: its own id, and -- if it is a master -- each of
    // its own children's.  Z30: "for each master, every column its compiled
    // model declares must belong either to that master or to one of its own
    // children."
    std::vector<std::string> allowed;
    {
        std::ostringstream own;
        own << unit.serviceId;
        allowed.push_back(own.str());
    }
    for (std::size_t k = 0; k < unit.orderedChildServiceIds.size(); ++k)
    {
        std::ostringstream child;
        child << unit.orderedChildServiceIds[k];
        allowed.push_back(child.str());
    }

    const std::vector<TblRow> rows = parseTbl(tbl);
    std::size_t               refused = 0U;

    for (std::size_t r = 0; r < rows.size(); ++r)
    {
        if (rows[r].kind != "v") continue;

        for (std::size_t s = 0; s < everyServiceId.size(); ++s)
        {
            std::ostringstream idText;
            idText << everyServiceId[s];
            const std::string id = idText.str();

            if (!carriesId(rows[r].fullName, id)) continue;

            // A permitted id is checked by the same whole-token rule as the
            // routing: a name that carries an allowed id at all
            // is accounted for by that id.
            bool permitted = false;
            for (std::size_t a = 0; a < allowed.size(); ++a)
            {
                if (carriesId(rows[r].fullName, allowed[a])) { permitted = true; break; }
            }
            if (permitted) continue;

            std::ostringstream message;
            message << unit.roleText << " " << unit.serviceId << " " << unit.entryFileName
                    << ": column " << rows[r].fullName << " carries the service id " << id
                    << ", which is neither this unit's own id nor one of its own children's."
                       " Zimpl keeps a column that carries a non-zero objective coefficient even"
                       " when no row of that child mentions it, and the parent maps replies by"
                       " FULL NAME -- so the column folds into the wrong block's proposal and the"
                       " campaign converges to the wrong number with no error. Scope the"
                       " objective and every row to this level's own ids (Z30).";
            report.error(pointer, "zimpl.objective_leaks_sibling_columns", message.str());
            ++refused;
            break;
        }
    }
    return refused;
}


/// (d) G3 -- what is inside the markers is coupling, what is outside is shared.
static std::size_t checkConstraintRegionScope(
    const pf_StagingPlan::pf_StagingUnit& unit,
    const std::string&                    pointer,
    pf_ProblemInput_Report&               report)
{
    // The rule is a MASTER's.  A unit whose source carries no marker is a leaf
    // -- its prefaced stub had every region stripped out of it by
    // pf_ZimplStaging::stripConstraintRegions before it is prefaced -- so the
    // absence of a marker is what selects the units this rule applies to, rather
    // than a role test that would have to be kept in step with the plan.
    if (unit.entryBytes.find(PF_DEEP_BEGIN_MARKER) == std::string::npos) return 0U;

    std::string inside;
    std::string outside;
    splitConstraintRegions(unit.entryBytes, inside, outside);

    std::vector<std::string> insideNames;
    std::vector<std::string> outsideNames;
    subtoNamesIn(inside, insideNames);
    subtoNamesIn(outside, outsideNames);

    std::size_t refused = 0U;

    for (std::size_t i = 0; i < insideNames.size(); ++i)
    {
        if (isMasterRowName(insideNames[i])) continue;
        std::ostringstream message;
        message << unit.roleText << " " << unit.serviceId << " " << unit.entryFileName
                << ": row " << insideNames[i] << " is declared INSIDE the"
                   " #@begin_constraints region and is not rmp*-named. The region is what the"
                   " master keeps and strips out of every child's stub, so a row in it is a"
                   " COUPLING row and a coupling row is the master's (Z13, Z29). A non-rmp* row"
                   " here is routed to a child's block by the id scan and constrains that"
                   " child with the master's own row.";
        report.error(pointer, "zimpl.constraint_region_scope", message.str());
        ++refused;
    }

    for (std::size_t i = 0; i < outsideNames.size(); ++i)
    {
        if (!isMasterRowName(outsideNames[i])) continue;
        std::ostringstream message;
        message << unit.roleText << " " << unit.serviceId << " " << unit.entryFileName
                << ": row " << outsideNames[i] << " is rmp*-named and is declared OUTSIDE the"
                   " #@begin_constraints region. Everything outside the region is prefaced into"
                   " EVERY child as the shared declaration block, so a master's own coupling row"
                   " would be declared once in the master and again in each child (Z13). Move it"
                   " inside the markers.";
        report.error(pointer, "zimpl.constraint_region_scope", message.str());
        ++refused;
    }
    return refused;
}


//---------------------------------------------------------------------------
//  (f) THE RESOURCE PATH.
//
//  Three rules, and each one is the runtime's own moved to review time:
//
//    Z42  every declared CHILD coupling name must be a column of the compiled
//         child model -- and the memo records that "There is NO equivalent check
//         on the master side for parentSymbol", which is why the master-side
//         code exists here and has no runtime counterpart to mirror.
//    Z44  a resource subproblem's model must be CONTINUOUS.  Z43's document
//         proxy refuses an integer-capable ENGINE and "cannot see the model";
//         highs is integer-capable and is LEGAL here, pfe004h runs it
//         deliberately, and Z44 is what actually holds.
//    Z46  on the MIXED shape the inner master must give the epigraph a ZERO
//         objective coefficient, "This is the AUTHORITATIVE check"
//         (pf_RmpService_Solver_Manager::runMidBendersCampaign()).
//
//  The epigraph declaration is EXCLUDED from the symbol rules, and that is
//  Z36's `continue` rather than an exemption invented here: the builder removes
//  a declaration whose couplingKey is exactly `epigraph` from the coupling
//  proper, so it is in neither vocabulary, and pf_BendersMaster SYNTHESISES the
//  column when the master model does not declare it (Z37).
//---------------------------------------------------------------------------
namespace
{

struct UnitArtifacts
{
    std::string tbl;
    std::string mps;
    std::string pointer;
    bool        present = false;
};

/// The epigraph symbol for a boundary: the boundary's own `epigraph`
/// declaration wins, and the default is pf_theta -- Z37, and the canonical
/// spelling is pf_BendersCuts.h's pf_BendersThetaName().
std::string epigraphSymbolOf(const pf_ProblemBoundarySpec& boundary)
{
    for (std::size_t d = 0; d < boundary.couplingDeclarations.size(); ++d)
    {
        if (boundary.couplingDeclarations[d].couplingKey == "epigraph")
        {
            return boundary.couplingDeclarations[d].parentSymbol;
        }
    }
    return "pf_theta";
}

/// The MPS abbreviated name of a full column name, via the .tbl's alias table.
/// Returns the symbol itself when the .tbl has no alias for it, because an
/// unindexed column's abbreviated and full names are the same.
std::string mpsNameOf(const std::string& tbl, const std::string& fullName)
{
    const std::vector<TblRow> rows = parseTbl(tbl);
    for (std::size_t r = 0; r < rows.size(); ++r)
    {
        if (rows[r].kind == "v" && rows[r].fullName == fullName) return rows[r].abbr;
    }
    return fullName;
}

/// The coefficient the ROOT master's compiled model gives its
/// epigraph column: the c_theta the Benders loop weights the recourse by
/// (pf_BendersMaster::run forms its incumbent as the master objective with
/// theta's term replaced by c_theta times the recourse).  The column is found
/// the way pf_BendersMaster::setup finds it -- pf_theta when the model declares
/// it, else the boundary's `epigraph` declaration -- and its coefficient is
/// read off the objective row the way Z46 reads a mid's; a column the
/// objective row does not mention has coefficient 0.  1.0, the assembler's
/// unweighted rule, when the root has no resource boundary, did not compile,
/// or declares no epigraph column at all (the loop refuses that one at setup).
double rootEpigraphWeightOf(
    const pf_StagingPlan::pf_StagingPlanResult& plan,
    const pf_ProblemDefinition&                 problem,
    const std::vector<std::string>&             tblOf,
    const std::vector<std::string>&             mpsOf)
{
    std::string declared;
    bool        resourceRoot = false;
    for (std::map<std::string, pf_ProblemBoundarySpec>::const_iterator b =
             problem.boundaries.begin(); b != problem.boundaries.end(); ++b)
    {
        if (b->second.parentNodeId != problem.rootNodeId) continue;
        if (b->second.paradigm != pf_DecompositionParadigm::ResourceDirected) continue;
        resourceRoot = true;
        declared     = epigraphSymbolOf(b->second);
        break;
    }
    if (!resourceRoot) return 1.0;

    for (std::size_t u = 0; u < plan.units.size(); ++u)
    {
        if (plan.units[u].role != pf_StagingPlan::NodeRole::RootMaster) continue;
        if (u >= mpsOf.size() || mpsOf[u].empty()) return 1.0;

        std::string epigraph;
        if (symbolResolves(mpsOf[u], tblOf[u], "pf_theta"))    epigraph = "pf_theta";
        else if (symbolResolves(mpsOf[u], tblOf[u], declared)) epigraph = declared;
        else return 1.0;

        double cost = 0.0;
        if (!objectiveCoefficientOf(mpsOf[u], mpsNameOf(tblOf[u], epigraph), cost)) cost = 0.0;
        return cost;
    }
    return 1.0;
}

} // namespace

/// Z53, benders.root_epigraph_uncosted, at namespace
/// scope so pf_DeepCheck_Tests can declare and call it (as it does Z52's
/// arithmetic).  A resource ROOT master must COST its epigraph: the loop's upper bound is the master's
/// own cost plus c_theta times the children's recourse (pf_BendersIncumbent),
/// so a root whose objective gives pf_theta a coefficient of zero -- or none,
/// which is zero -- drops every recourse cost and reports the master-only
/// optimum as `optimal` (bh2 notheta-ben: 2.0 for 42), and a NEGATIVE one
/// rewards recourse.  The column is found and read exactly as
/// rootEpigraphWeightOf() finds and reads it; a root with no resource
/// boundary, no compiled unit or no epigraph column is not this rule's (the
/// loop refuses the last at setup).  A MID is never read here: Z46's
/// pure-feasibility mid under a price parent costs its epigraph at zero by
/// rule, and a mid's cases are the RMP manager's.  The runtime twin is
/// pf_BendersMaster's round-1 check, because this review does not run at
/// submission.
std::size_t checkRootEpigraphCost(
    const pf_StagingPlan::pf_StagingPlanResult&      plan,
    const pf_ProblemDefinition&                      problem,
    const std::vector<std::string>&                  tblOf,
    const std::vector<std::string>&                  mpsOf,
    const std::map<unsigned long long, std::string>& pointerByModuleId,
    pf_ProblemInput_Report&                          report)
{
    std::string declared;
    bool        resourceRoot = false;
    for (std::map<std::string, pf_ProblemBoundarySpec>::const_iterator b =
             problem.boundaries.begin(); b != problem.boundaries.end(); ++b)
    {
        if (b->second.parentNodeId != problem.rootNodeId) continue;
        if (b->second.paradigm != pf_DecompositionParadigm::ResourceDirected) continue;
        resourceRoot = true;
        declared     = epigraphSymbolOf(b->second);
        break;
    }
    if (!resourceRoot) return 0U;

    for (std::size_t u = 0; u < plan.units.size(); ++u)
    {
        if (plan.units[u].role != pf_StagingPlan::NodeRole::RootMaster) continue;
        if (u >= mpsOf.size() || mpsOf[u].empty()) return 0U;

        std::string epigraph;
        if (symbolResolves(mpsOf[u], tblOf[u], "pf_theta"))    epigraph = "pf_theta";
        else if (symbolResolves(mpsOf[u], tblOf[u], declared)) epigraph = declared;
        else return 0U;

        double cost = 0.0;
        if (!objectiveCoefficientOf(mpsOf[u], mpsNameOf(tblOf[u], epigraph), cost)) cost = 0.0;
        if (cost > 0.0) return 0U;

        std::ostringstream message;
        message << "the resource ROOT master of node '" << problem.rootNodeId
                << "' gives its epigraph column '" << epigraph << "' ";
        if (cost == 0.0)
            message << "a coefficient of zero (or none) in its objective";
        else
            message << "a NEGATIVE coefficient (" << cost << ") in its objective, which rewards"
                       " recourse instead of paying for it";
        message << ". The epigraph stands for the children's total recourse cost and the loop"
                   " weights that cost by this coefficient, so without it every recourse cost is"
                   " dropped and the run reports the master's own optimum as `optimal`. Add"
                   " `+ " << epigraph << "` to the root's objective (Z53). The run refuses the"
                   " same shape at round 1 (benders.root_epigraph_uncosted).";
        report.error(pointerFor(pointerByModuleId, plan.units[u].moduleId),
                     "benders.root_epigraph_uncosted", message.str());
        return 1U;
    }
    return 0U;
}



static std::size_t checkResourcePath(
    const pf_ProblemDefinition&                                    problem,
    const std::map<unsigned long long, UnitArtifacts>&             byServiceId,
    const std::map<std::string, std::vector<unsigned long long> >& masterIdsByNode,
    const std::map<std::string, std::vector<unsigned long long> >& childIdsByNode,
    const std::map<std::string, std::string>&                      /*modelPointerByNodeRole*/,
    pf_ProblemInput_Report&                                        report)
{
    std::size_t refused = 0U;

    for (std::map<std::string, pf_ProblemBoundarySpec>::const_iterator b = problem.boundaries.begin();
         b != problem.boundaries.end(); ++b)
    {
        const pf_ProblemBoundarySpec& boundary = b->second;
        if (boundary.paradigm != pf_DecompositionParadigm::ResourceDirected) continue;

        const std::string boundaryPointer =
            "/topology/boundaries/" + pf_Json::escapePointerToken(boundary.id) +
            "/coupling/declarations/";

        const std::map<std::string, std::vector<unsigned long long> >::const_iterator parentIt =
            masterIdsByNode.find(boundary.parentNodeId);
        const std::map<std::string, std::vector<unsigned long long> >::const_iterator childIt =
            childIdsByNode.find(boundary.childNodeId);
        if (parentIt == masterIdsByNode.end() || childIt == childIdsByNode.end()) continue;

        // EVERY explicit service id of each binding.
        // Each id is its own compile unit -- a per_service_id collection is
        // narrowed to each host's own id (Z16) -- so the ids of one binding can
        // compile different models, and each is its own Benders child at run
        // time. Reading [0] alone would make the review depend on the ids' order.
        typedef std::map<unsigned long long, UnitArtifacts>::const_iterator ArtIt;
        std::vector<ArtIt> parentArts;
        std::vector<ArtIt> childArts;
        for (std::size_t i = 0; i < parentIt->second.size(); ++i)
            parentArts.push_back(byServiceId.find(parentIt->second[i]));
        for (std::size_t i = 0; i < childIt->second.size(); ++i)
            childArts.push_back(byServiceId.find(childIt->second[i]));

        //--- the two symbol rules -------------------------------------------
        for (std::size_t d = 0; d < boundary.couplingDeclarations.size(); ++d)
        {
            const pf_CouplingDeclaration& decl = boundary.couplingDeclarations[d];
            if (decl.couplingKey == "epigraph") continue;   // Z36's continue

            std::ostringstream index;
            index << d;

            for (std::size_t a = 0; a < parentArts.size(); ++a)
            {
                const ArtIt& parentArt = parentArts[a];
                if (parentArt != byServiceId.end() && parentArt->second.present &&
                    !symbolResolves(parentArt->second.mps, parentArt->second.tbl, decl.parentSymbol))
                {
                    std::ostringstream message;
                    message << "the declared parent symbol '" << decl.parentSymbol
                            << "' (couplingKey " << decl.couplingKey << ") is not a column of the"
                               " compiled model of node '" << boundary.parentNodeId
                            << "'. A coupling name the model does not declare means the document and"
                               " the model disagree, and every allocation published under that"
                               " disagreement would name a column the master does not carry. The"
                               " runtime checks the CHILD side of this pair (Z42) and has no"
                               " equivalent check on the master side, so this one is the reviewer's.";
                    report.error(boundaryPointer + index.str() + "/parentSymbol",
                                 "coupling.symbol_unresolved_master", message.str());
                    ++refused;
                }
            }

            for (std::size_t a = 0; a < childArts.size(); ++a)
            {
                const ArtIt& childArt = childArts[a];
                if (childArt != byServiceId.end() && childArt->second.present &&
                    !symbolResolves(childArt->second.mps, childArt->second.tbl, decl.childSymbol))
                {
                    std::ostringstream message;
                    message << "the declared child symbol '" << decl.childSymbol
                            << "' (couplingKey " << decl.couplingKey << ") is not a column of the"
                               " compiled model of node '" << boundary.childNodeId
                            << "'. Z42 refuses this at subproblem setup, inside a live service, with"
                               " 'A declared coupling variable is not a column of the compiled"
                               " subproblem model.' -- the same rule, reported before the run.";
                    report.error(boundaryPointer + index.str() + "/childSymbol",
                                 "coupling.symbol_unresolved_child", message.str());
                    ++refused;
                }
            }
        }

        //--- Z44: continuous recourse ---------------------------------------
        for (std::size_t a = 0; a < childArts.size(); ++a)
        {
            const ArtIt& childArt = childArts[a];
            if (childArt != byServiceId.end() && childArt->second.present)
            {
                const std::set<std::string> integers = integerColumnsOf(childArt->second.mps);
                if (!integers.empty())
                {
                    // Report the offending columns by their FULL names where the
                    // .tbl gives one, because the abbreviated name is Zimpl's and
                    // not the author's.
                    const std::vector<TblRow> rows = parseTbl(childArt->second.tbl);
                    std::ostringstream names;
                    std::size_t        printed = 0U;
                    for (std::set<std::string>::const_iterator it = integers.begin();
                         it != integers.end() && printed < 4U; ++it, ++printed)
                    {
                        std::string full = *it;
                        for (std::size_t r = 0; r < rows.size(); ++r)
                        {
                            if (rows[r].kind == "v" && rows[r].abbr == *it) { full = rows[r].fullName; break; }
                        }
                        if (printed != 0U) names << ", ";
                        names << full;
                    }
                    std::ostringstream message;
                    message << "the compiled model of resource subproblem node '"
                            << boundary.childNodeId << "' declares " << integers.size()
                            << " INTEGER column(s) (" << names.str()
                            << (integers.size() > 4U ? ", ..." : "")
                            << "). A resource subproblem's recourse must be CONTINUOUS: an integer"
                               " recourse has no dual, so every cut it produced would be invalid."
                               " The document-level rule refuses an integer-capable ENGINE and cannot"
                               " see the model (Z43); this is the compiled-model check (Z44), which"
                               " the runtime performs at subproblem setup.";
                    report.error(childArt->second.pointer, "zimpl.integer_recourse_column",
                                 message.str());
                    ++refused;
                }
            }
        }

        //--- Z46: pure feasibility on the MIXED shape -----------------------
        // The mixed shape is a resource boundary whose PARENT is a mid -- a node
        // that is itself a child of a price-directed boundary above.  That is
        // the only shape the composed case executes at all
        // (Z47: "the composed case ... additionally requires a PRICE-directed
        // boundary above, a MID parent").
        //
        // THE RULE INVERTS UNDER A RESOURCE PARENT, and this is
        // where the inversion is spelled.
        //
        // Z46 refuses a costed epigraph because "the parent is paying for this
        // column at ITS prices". That sentence is a statement about a PRICE
        // parent, and it is the only parent this rule had ever seen: the only
        // composed shape the build executed is a price-directed boundary over
        // a resource-directed one. Under a RESOURCE parent no prices arrive at
        // all. The parent published an ALLOCATION and holds an epigraph of its
        // own standing for this whole subtree's recourse, so the mid's native
        // objective -- epigraph included -- IS the number its parent's
        // epigraph is a placeholder for. A zero epigraph cost here would make
        // the mid's converged objective omit its own children's recourse, and
        // the certificate would under-report z_mid(y-hat) at every allocation:
        // exactly the defect this rule exists to prevent, arrived at from the
        // opposite direction.
        //
        // SO THE RULE IS NOT DISABLED, IT IS MOVED TO THE OTHER SIGN, and the
        // two layers that hold it say so in the same terms:
        //
        //   * the document -- midCertifiesToResourceParent() in
        //     pf_ProblemGraph_Builder.cpp admits this shape ONLY when
        //     recourseCostIsPromoted() is TRUE, the inverse of what it demands
        //     under a price parent;
        //   * the runtime, AUTHORITATIVE and exact --
        //     runMidBendersCertification() refuses unless
        //     thetaObjectiveAsAuthored() is exactly 1.0, because the parent's
        //     bound arithmetic adds the certificate's recourse cost in at a
        //     coefficient of one.
        //
        // A mid under a resource parent is therefore skipped HERE and refused
        // THERE, and no shape is left with no rule at all.
        const pf_ProblemNodeSpec* parentNode = problem.findNode(boundary.parentNodeId);
        const pf_ProblemBoundarySpec* const aboveParent =
            (parentNode != NULL) ? problem.parentBoundary(boundary.parentNodeId) : NULL;
        const bool parentAnswersAResourceParent =
            aboveParent != NULL &&
            aboveParent->paradigm == pf_DecompositionParadigm::ResourceDirected;

        for (std::size_t a = 0; a < parentArts.size(); ++a)
        {
            const ArtIt& parentArt = parentArts[a];
            if (parentNode != NULL && parentNode->role == pf_ProblemNodeRole::Mid &&
                !parentAnswersAResourceParent &&
                parentArt != byServiceId.end() && parentArt->second.present)
            {
                const std::string epigraph = epigraphSymbolOf(boundary);
                const std::string column   = mpsNameOf(parentArt->second.tbl, epigraph);
                double            cost     = 0.0;
                if (objectiveCoefficientOf(parentArt->second.mps, column, cost) && cost != 0.0)
                {
                    std::ostringstream message;
                    message << "the inner master of mid node '" << boundary.parentNodeId
                            << "' gives the epigraph column '" << epigraph
                            << "' a nonzero objective coefficient (" << cost
                            << "). v1 composes a price-directed parent over a resource-directed child"
                               " ONLY with pure-feasibility recourse: the parent is paying for this"
                               " column at ITS prices, and a nonzero epigraph cost would silently fold"
                               " the mid's own recourse cost into that number at a coefficient no"
                               " document states. This is the runtime's AUTHORITATIVE check (Z46),"
                               " reported before the run.";
                    report.error(parentArt->second.pointer,
                                 "zimpl.recourse_cost_not_pure_feasibility", message.str());
                    ++refused;
                }
            }
        }
    }

    //--- Z52: the epigraph's floor must provably never bind ---
    // The resource master bounds theta BELOW by what the model authors (Zimpl's
    // default is 0) and theta stands for the SUM of its children's recourse.
    // A floor above that sum binds silently: theta cannot follow a negative
    // total down, no optimality cut ever bites, and the loop stops at the
    // master's own argmin (bh2 neg-ben: optimal -1.0 against -5). So a FINITE
    // floor is accepted only when it is PROVABLY at or below the sum, over the
    // master's resource children, of a lower bound on each child's objective
    // from its column bounds alone (objectiveFloorOverBounds). A FREE theta is
    // refused as well: the loop's first master is then unbounded and the
    // campaign ends Unbounded at round 1 (pf_BendersMaster::run), so the
    // message names the floor to write instead. A master whose epigraph costs
    // nothing is skipped: Z46's pure-feasibility mid under a price parent, whose
    // objective the floor cannot move.
    std::map<std::string, std::vector<std::string> > resourceChildrenOf;
    for (std::map<std::string, pf_ProblemBoundarySpec>::const_iterator b = problem.boundaries.begin();
         b != problem.boundaries.end(); ++b)
    {
        if (b->second.paradigm != pf_DecompositionParadigm::ResourceDirected) continue;
        resourceChildrenOf[b->second.parentNodeId].push_back(b->second.childNodeId);
    }
    for (std::map<std::string, std::vector<std::string> >::const_iterator p = resourceChildrenOf.begin();
         p != resourceChildrenOf.end(); ++p)
    {
        const std::map<std::string, std::vector<unsigned long long> >::const_iterator parentIt =
            masterIdsByNode.find(p->first);
        if (parentIt == masterIdsByNode.end()) continue;
        // Every explicit service id of the master, each proved
        // on its own compiled model.
        for (std::size_t pid = 0; pid < parentIt->second.size(); ++pid)
        {
            const std::map<unsigned long long, UnitArtifacts>::const_iterator parentArt =
                byServiceId.find(parentIt->second[pid]);
            if (parentArt == byServiceId.end() || !parentArt->second.present) continue;

            // The epigraph column, found the way pf_BendersMaster::setup finds it.
            const pf_ProblemBoundarySpec* firstBoundary = NULL;
            for (std::map<std::string, pf_ProblemBoundarySpec>::const_iterator b = problem.boundaries.begin();
                 b != problem.boundaries.end() && firstBoundary == NULL; ++b)
            {
                if (b->second.parentNodeId == p->first &&
                    b->second.paradigm == pf_DecompositionParadigm::ResourceDirected)
                {
                    firstBoundary = &b->second;
                }
            }
            const std::string& mps = parentArt->second.mps;
            const std::string& tbl = parentArt->second.tbl;
            std::string epigraph;
            if (symbolResolves(mps, tbl, "pf_theta")) epigraph = "pf_theta";
            else if (firstBoundary != NULL && symbolResolves(mps, tbl, epigraphSymbolOf(*firstBoundary)))
                epigraph = epigraphSymbolOf(*firstBoundary);
            else continue;   // no epigraph column: the loop refuses it at setup
            const std::string column = mpsNameOf(tbl, epigraph);

            double epigraphCost = 0.0;
            if (!objectiveCoefficientOf(mps, column, epigraphCost) || epigraphCost == 0.0) continue;

            // The provable floor: the sum of each child's bound, or none -- summed
            // exactly and taken at or below, as the resource master sums the floors
            // its children report (pf_FloorSum, pf_ObjectiveFloor.h).
            pf_FloorSum provableSum;
            std::string unprovableBecause;
            for (std::size_t c = 0; c < p->second.size(); ++c)
            {
                const std::string& childNode = p->second[c];
                // A leaf's compiled model is its subproblem service's; a resource
                // mid's is its master's (its objective carries its own epigraph).
                // EVERY id of the child's binding -- each is its own
                // Benders child at run time, so theta stands for their sum.
                std::vector<unsigned long long> childIds;
                const std::map<std::string, std::vector<unsigned long long> >::const_iterator asLeaf = childIdsByNode.find(childNode);
                const std::map<std::string, std::vector<unsigned long long> >::const_iterator asMid  = masterIdsByNode.find(childNode);
                if (asLeaf != childIdsByNode.end())      childIds = asLeaf->second;
                else if (asMid != masterIdsByNode.end()) childIds = asMid->second;
                if (childIds.empty()) childIds.push_back(0ULL);   // no binding: "not available" below
                for (std::size_t cid = 0; cid < childIds.size(); ++cid)
                {
                    const std::map<unsigned long long, UnitArtifacts>::const_iterator childArt =
                        byServiceId.find(childIds[cid]);
                    if (childArt == byServiceId.end() || !childArt->second.present)
                    {
                        if (unprovableBecause.empty())
                            unprovableBecause = "none: the compiled model of child '" + childNode + "' is not available";
                        continue;
                    }
                    std::string unbounded;
                    const double childFloor = objectiveFloorOverBounds(childArt->second.mps, unbounded);
                    if (childFloor == -std::numeric_limits<double>::infinity())
                    {
                        if (unprovableBecause.empty())
                        {
                            std::string full = unbounded;
                            const std::vector<TblRow> rows = parseTbl(childArt->second.tbl);
                            for (std::size_t r = 0; r < rows.size(); ++r)
                            {
                                if (rows[r].kind == "v" && rows[r].abbr == unbounded) { full = rows[r].fullName; break; }
                            }
                            unprovableBecause = "none: an unbounded negative direction in '" + childNode +
                                                "' (column " + full + ")";
                        }
                        continue;
                    }
                    provableSum.add(childFloor);
                }
            }
            const double provable = provableSum.atOrBelow();

            const double floor = columnFloor(mps, column);
            const bool   free  = (floor == -std::numeric_limits<double>::infinity());
            const bool   proven = unprovableBecause.empty() && !free &&
                                  floor <= provable + 1.0e-9 * std::max(1.0, std::fabs(provable));
            if (proven) continue;

            std::ostringstream floorText;
            if (free) floorText << "-infinity (free)"; else floorText << floor;
            std::ostringstream provableText;
            if (unprovableBecause.empty()) provableText << provable; else provableText << unprovableBecause;

            std::ostringstream message;
            message << "the epigraph column '" << epigraph << "' of resource master node '" << p->first
                    << "' has the floor " << floorText.str()
                    << "; the floor the children's objectives and column bounds prove is "
                    << provableText.str() << ". ";
            if (free)
            {
                message << "A free epigraph makes the loop's first master unbounded, and the campaign"
                           " ends `unbounded` at round 1.";
            }
            else
            {
                message << "A floor above the children's total recourse binds silently: theta cannot"
                           " follow a lower total, no optimality cut bites, and the loop stops at the"
                           " master's own argmin (a wrong `optimal`, or benders.negative_gap).";
            }
            message << " Fix: ";
            if (unprovableBecause.empty())
            {
                message << "give " << epigraph << " the lower bound " << provable
                        << " (`var " << epigraph << " real >= " << provable
                        << ";`, and the same in any one-term row on it)";
            }
            else
            {
                message << "give the children's negative-cost columns finite bounds so a floor can be"
                           " proved, then give " << epigraph << " that floor";
            }
            message << " (Z52).";
            report.error(parentArt->second.pointer, "zimpl.theta_floor_unproven", message.str());
            ++refused;
        }
    }
    return refused;
}


//---------------------------------------------------------------------------
//  (g) AN LP-ONLY ENGINE AT A PRICE LEAF OVER AN
//      INTEGRAL BLOCK MODEL.
//
//  Z44's price-side neighbour, and it reads the same thing Z44 reads: the
//  COMPILED model. A price leaf's block is solved by the engine its binding
//  names, and an engine with no MIP solve (pf_ProblemInput::
//  solverEngineNameSupportsMip() false) refuses every pricing request on an
//  integral block -- "Engine 'clp' does not solve a MIP." -- which
//  the campaign answers by SUBSTITUTION (bhs d2-dw-leaf-clp: 4.0 by
//  dip_cbc_fallback, pricing mixed). A wrong configuration answered by
//  degradation is exactly what the Capability Statement promises is refused
//  instead, and the document alone cannot say whether a template is integral.
//
//  THE BINDING IS REACHED BY ITS EXPLICIT SERVICE IDS, as Z44 reaches its
//  child: --deep refuses an unresolved placement (placement.deep_requires_explicit in
//  pf_Submit_Flow.cpp), and every id the binding lists is a block of its own.
//  A LOCAL binding has no service id to reach here and is refused at run time
//  by pf_LocalPricing on the same capability ("clp is refused on an integral
//  local block"). A MID's priceSubproblem is not a leaf and is not read.
//---------------------------------------------------------------------------
static std::size_t checkPriceLeafEngineCapability(
    const pf_ProblemDefinition&                          problem,
    const std::map<unsigned long long, UnitArtifacts>&   byServiceId,
    pf_ProblemInput_Report&                              report)
{
    std::size_t refused = 0U;

    for (std::map<std::string, pf_ProblemNodeSpec>::const_iterator n = problem.nodes.begin();
         n != problem.nodes.end(); ++n)
    {
        if (n->second.role == pf_ProblemNodeRole::Mid) continue;

        const std::map<pf_ServiceRole, pf_ProblemServiceBindingSpec>::const_iterator s =
            n->second.services.find(pf_ServiceRole::PriceSubproblem);
        if (s == n->second.services.end()) continue;

        const std::string engine = pf_ProblemInput::toString(s->second.solver.engine);
        if (pf_ProblemInput::solverEngineNameSupportsMip(engine)) continue;

        // EVERY ENGINE WITH NO MIP SOLVE IS IN SCOPE, clp and cuopt today: the
        // codec's table answers false for both, and both wrappers refuse an
        // integral solve by name. A capability answer, not an availability
        // one, so the cuopt probe is not consulted and the verdict is the same
        // on every machine. The two stub lanes' verdicts are validation's,
        // which never runs this rule, and the cuopt document they validate is
        // staged on pfe001's LP-relaxed copies, whose blocks are continuous.

        const std::string pointer =
            "/topology/nodes/" + pf_Json::escapePointerToken(n->first) +
            "/services/priceSubproblem/solver/engine";

        const std::vector<std::uint64_t>& ids = s->second.placement.explicitServiceIds;
        for (std::size_t i = 0; i < ids.size(); ++i)
        {
            const std::map<unsigned long long, UnitArtifacts>::const_iterator art =
                byServiceId.find(ids[i]);
            if (art == byServiceId.end() || !art->second.present) continue;

            const std::set<std::string> integers = integerColumnsOf(art->second.mps);
            if (integers.empty()) continue;

            // The FULL names where the .tbl gives them, as Z44 reports them.
            const std::vector<TblRow> rows = parseTbl(art->second.tbl);
            std::ostringstream names;
            std::size_t        printed = 0U;
            for (std::set<std::string>::const_iterator it = integers.begin();
                 it != integers.end() && printed < 4U; ++it, ++printed)
            {
                std::string full = *it;
                for (std::size_t r = 0; r < rows.size(); ++r)
                {
                    if (rows[r].kind == "v" && rows[r].abbr == *it) { full = rows[r].fullName; break; }
                }
                if (printed != 0U) names << ", ";
                names << full;
            }

            std::ostringstream message;
            message << "engine '" << engine << "' is bound at the priceSubproblem of node '"
                    << n->first << "' (service " << ids[i] << "), and that block's compiled"
                       " model declares " << integers.size() << " integer column(s) ("
                    << names.str() << (integers.size() > 4U ? ", ..." : "")
                    << "). '" << engine << "' has no MIP solve, so it would refuse every"
                       " pricing request for this block and the campaign would price it by"
                       " substitution instead of by the engine the document names. Bind a"
                       " MIP-capable engine at this priceSubproblem, or relax the block"
                       " model's integer columns.";
            report.error(pointer, "solver.engine_mip_capability_required", message.str());
            ++refused;
        }
    }
    return refused;
}

} // namespace pf_DeepCheck

//===========================================================================
//  THE COVERAGE ADVISORY.
//
//  See pf_DeepCheck.h for the rule this implements (refuse only
//  UNSUPPORTED shapes; label everything executable but unproven) and for why no
//  new report severity exists.
//===========================================================================

namespace pf_DeepCheck
{
namespace
{

/// The role default the CODEC applies before parseSolver can override it
/// (parseServiceBinding() in pf_ProblemInput.cpp seeds it,
/// defaultSolverEngineFor() is the table). The reviewer reads the PARSED
/// document, so solver.engine already holds it; this note is here because
/// tests/e2e/run_document.sh has to reproduce the same table from raw JSON and
/// the two must agree.
const char* engineTextOf(const pf_ProblemServiceBindingSpec& service)
{
    return pf_ProblemInput::toString(service.solver.engine);
}

/// Depth from the root, walked over the boundaries rather than read from
/// NodeSpec::level -- because `level` is a DECLARED field the codec checks
/// against the walk (topology.level_mismatch), and a reviewer that trusted the
/// declaration would be reading the author's claim rather than the topology.
unsigned int levelOf(
    const pf_ProblemDefinition& problem,
    const std::string&          nodeId,
    std::set<std::string>&      seen)
{
    if (nodeId == problem.rootNodeId) return 0U;
    if (!seen.insert(nodeId).second) return 0U;

    for (std::map<std::string, pf_ProblemBoundarySpec>::const_iterator b = problem.boundaries.begin();
         b != problem.boundaries.end(); ++b)
    {
        if (b->second.childNodeId != nodeId) continue;
        return 1U + levelOf(problem, b->second.parentNodeId, seen);
    }
    return 0U;
}

unsigned int levelOf(const pf_ProblemDefinition& problem, const std::string& nodeId)
{
    std::set<std::string> seen;
    return levelOf(problem, nodeId, seen);
}

std::string placementTextOf(pf_PlacementSpec::Mode mode)
{
    switch (mode)
    {
        case pf_PlacementSpec::Mode::Explicit: return "explicit";
        case pf_PlacementSpec::Mode::Query:    return "query";
        case pf_PlacementSpec::Mode::Spawn:    return "spawn";
        case pf_PlacementSpec::Mode::Auto:     return "auto";
        case pf_PlacementSpec::Mode::Local:    return "local";
    }
    return "explicit";
}

std::string joinSorted(const std::set<std::string>& items, char separator)
{
    std::string out;
    for (std::set<std::string>::const_iterator it = items.begin(); it != items.end(); ++it)
    {
        if (!out.empty()) out.push_back(separator);
        out += *it;
    }
    return out;
}

std::vector<std::string> splitOn(const std::string& text, char separator)
{
    std::vector<std::string> out;
    std::string              piece;
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        if (text[i] == separator) { if (!piece.empty()) out.push_back(piece); piece.clear(); }
        else                      { piece.push_back(text[i]); }
    }
    if (!piece.empty()) out.push_back(piece);
    return out;
}

/// The DEPTH-FIRST, boundary-id-ordered walk down from the root, collecting each
/// boundary's paradigm:binding once in first-seen order.  Root-DOWN, because the
/// shape of a topology is what it does from the top: a price root over a
/// resource mid is a different shape from a resource root over a price mid and
/// an unordered set could not tell them apart.
void shapeWalk(
    const pf_ProblemDefinition& problem,
    const std::string&          nodeId,
    std::set<std::string>&      seen,
    std::vector<std::string>&   sequence)
{
    if (!seen.insert(nodeId).second) return;

    for (std::map<std::string, pf_ProblemBoundarySpec>::const_iterator b = problem.boundaries.begin();
         b != problem.boundaries.end(); ++b)
    {
        if (b->second.parentNodeId != nodeId) continue;

        std::string token = pf_ProblemInput::toString(b->second.paradigm);
        token += ":";
        token += pf_ProblemInput::toString(b->second.binding);
        if (std::find(sequence.begin(), sequence.end(), token) == sequence.end())
        {
            sequence.push_back(token);
        }
        shapeWalk(problem, b->second.childNodeId, seen, sequence);
    }
}

} // namespace


Combination combinationOf(const pf_ProblemDefinition& problem)
{
    Combination combination;

    unsigned int deepest = 0U;
    std::set<std::string> triples;
    std::set<std::string> placements;

    for (std::map<std::string, pf_ProblemNodeSpec>::const_iterator n = problem.nodes.begin();
         n != problem.nodes.end(); ++n)
    {
        const unsigned int level = levelOf(problem, n->first);
        if (level > deepest) deepest = level;

        for (std::map<pf_ServiceRole, pf_ProblemServiceBindingSpec>::const_iterator s =
                 n->second.services.begin();
             s != n->second.services.end(); ++s)
        {
            std::ostringstream triple;
            triple << engineTextOf(s->second) << "@"
                   << pf_ProblemInput::toString(s->second.role) << "@" << level;
            triples.insert(triple.str());
            placements.insert(placementTextOf(s->second.placement.mode));
        }
    }

    {
        std::ostringstream depth;
        depth << (deepest + 1U);
        combination.depth = depth.str();
    }

    std::vector<std::string> sequence;
    {
        std::set<std::string> seen;
        shapeWalk(problem, problem.rootNodeId, seen, sequence);
    }
    for (std::size_t i = 0; i < sequence.size(); ++i)
    {
        if (i != 0U) combination.shape += ">";
        combination.shape += sequence[i];
    }
    if (combination.shape.empty()) combination.shape = "single_node";

    combination.engines   = joinSorted(triples, ',');
    combination.placement = joinSorted(placements, '+');
    if (combination.placement.empty()) combination.placement = "none";

    return combination;
}


const std::vector<CoverageRow>& coverageTable()
{
    //-----------------------------------------------------------------------
    //  THE PROVEN COMBINATIONS.  Every row is DERIVED FROM THE DOCUMENT THE
    //  NAMED LANE SUBMITS, not asserted, by the same four dimensions
    //  combinationOf() computes above.  The other lanes of
    //  tests/tools/lanes.txt prove no further combination.
    //
    //  tests/e2e/coverage.tsv carries these same rows in tool-readable form,
    //  which is what the repair protocol points a caller at and what
    //  run_document.sh --record-coverage appends to.  The binary reads THIS
    //  copy, because a shipped pf_App must not depend on a path inside a source
    //  tree.
    //
    //  Lanes L1, L2 and Z1 (run_scenario.sh, and its PF_ZIMPL_BACKEND=cli
    //  repeat) seed NO row and that is not an omission: run_scenario.sh drives
    //  the LEGACY demo path, launching `pf_App --demo` so that App.cpp's hardcoded
    //  graph solves. It submits no document, so it proves no document
    //  combination.  The same is true of L4 (run_reuse.sh), which reuses a
    //  published graph rather than projecting one.
    //-----------------------------------------------------------------------
    static std::vector<CoverageRow> table;
    if (!table.empty()) return table;

    struct Seed
    {
        const char* depth;
        const char* shape;
        const char* engines;
        const char* placement;
        const char* lane;
    };

    static const Seed seeds[] =
    {
        // --- flat price / Dantzig-Wolfe -----------------------------------
        { "2", "price_directed:dantzig_wolfe",
          "dip@priceMaster@0,symphony@priceSubproblem@1", "query",
          "L3 tests/e2e/run_generalized.sh (examples/Pf_002.problem.json)" },
        { "2", "price_directed:dantzig_wolfe",
          "dip@priceMaster@0,symphony@priceSubproblem@1", "spawn",
          "W2 tests/e2e/run_workbench.sh --scenario wb-spawn (wb002/Wb_002_spawn)" },
        { "2", "price_directed:dantzig_wolfe",
          "dip@priceMaster@0,symphony@priceSubproblem@1", "auto",
          "W4 tests/e2e/run_workbench.sh --scenario wb-auto (wb002/Wb_002_auto)" },
        { "2", "price_directed:dantzig_wolfe",
          "dip@priceMaster@0,highs@priceSubproblem@1", "explicit",
          // T1-T5 are the five terminal-invariant lanes; they prove the same
          // combination as the row's other lanes. pf_DeepCheck_Tests pins
          // this string against tests/e2e/coverage.tsv, which is why the two
          // move together.
          "I1 tests/e2e/run_inline.sh (pfi001), E1 pfe001, K1/F1/D1/S1/X1 pfe006, "
          "T1/T2/T3/T4/T5 pfe006 (TI-F)" },

        // --- flat resource / Benders --------------------------------------
        { "2", "resource_directed:benders",
          "cbc@resourceMaster@0,clp@resourceSubproblem@1", "explicit",
          "L8 tests/e2e/run_resource.sh (pf004b/Pf_004b.problem.json)" },
        { "2", "resource_directed:benders",
          "highs@resourceMaster@0,highs@resourceSubproblem@1", "explicit",
          "E1 tests/e2e/run_engines.sh --lane pfe004h" },

        // --- nested price, a MID ------------------------------------------
        { "3", "price_directed:dantzig_wolfe",
          "dip@priceMaster@0,dip@priceMaster@1,symphony@priceSubproblem@1,"
          "symphony@priceSubproblem@2", "explicit",
          "L7 tests/e2e/run_nested.sh (pf003m), W1/W5/W6/W7/W8 wb001+wb003" },

        // --- the MIXED shape: price root, mid, resource leaves ------------
        { "3", "price_directed:dantzig_wolfe>resource_directed:benders",
          "cbc@resourceMaster@1,clp@resourceSubproblem@2,dip@priceMaster@0,"
          "symphony@priceSubproblem@1", "explicit",
          "V4 tests/e2e/run_nested.sh --mixed-lane (pf005x/Pf_005x.problem.json)" },

        // --- proved by the DOCUMENT LANE ------------------------------------
        // The corpus's flat-price golden, run end to end. objective 11.0,
        // agreeing with its hand oracle.
        { "2", "price_directed:dantzig_wolfe",
          "dip@priceMaster@0,symphony@priceSubproblem@1", "explicit",
          "tests/e2e/run_document.sh promptpack/examples/natural_language/flat_dw"
          " (AG2b, objective 11.0)" },

        // --- proved by the DOCUMENT LANE ------------------------------------
        // A SECOND resource/benders engine set, from the foreign_aml golden
        // (objective 18.0, agree=yes). Not a new shape: a new engine triple
        // set, with highs at a resourceSubproblem BESIDE clp -- which Z43's
        // document proxy deliberately permits and which pfe004h already runs
        // on its own at this level.
        { "2", "resource_directed:benders",
          "cbc@resourceMaster@0,clp@resourceSubproblem@1,highs@resourceSubproblem@1",
          "explicit",
          "tests/e2e/run_document.sh promptpack/examples/foreign_aml/flat_benders"
          " (AG2b2, objective 18.0)" },

        // --- proved by the DOCUMENT LANE ------------------------------------
        // cbc at a price leaf, from the ladder's fixture d2-dw-leaf-cbc: both
        // leaves bind cbc and solve their binary blocks (objective 4.0,
        // agree=yes). The lane pf_e2e_dw_leaf_cbc runs that document.
        { "2", "price_directed:dantzig_wolfe",
          "cbc@priceSubproblem@1,dip@priceMaster@0", "explicit",
          "run_document.sh:d2-dw-leaf-cbc/definition.problem.json" }
    };

    for (std::size_t i = 0; i < (sizeof(seeds) / sizeof(seeds[0])); ++i)
    {
        CoverageRow row;
        row.depth     = seeds[i].depth;
        row.shape     = seeds[i].shape;
        row.engines   = seeds[i].engines;
        row.placement = seeds[i].placement;
        row.lane      = seeds[i].lane;
        table.push_back(row);
    }
    return table;
}


/// True when the report already holds an ERROR whose pointer is
/// the binding's own or lies under it.
static bool bindingRefused(
    const pf_ProblemInput_Report& report,
    const std::string&            bindingPointer)
{
    const std::string under = bindingPointer + "/";
    for (const pf_ProblemInput_Diagnostic& diagnostic : report.diagnostics())
    {
        if (diagnostic.level != pf_ProblemInput_DiagnosticLevel::Error) continue;
        if (diagnostic.pointer == bindingPointer ||
            diagnostic.pointer.compare(0, under.size(), under) == 0)
        {
            return true;
        }
    }
    return false;
}


std::size_t reportCoverage(
    const pf_ProblemDefinition& problem,
    pf_ProblemInput_Report&     report)
{
    const Combination              combination = combinationOf(problem);
    const std::vector<CoverageRow>& table      = coverageTable();

    // THE MATCH IS PER DIMENSION, not per row, and that is what makes the
    // advisory useful rather than noisy: a document whose depth, shape, engines
    // and placement are each proven somewhere is a NEW COMBINATION of proven
    // parts, and saying "unproven" of it would fire on almost every valid
    // document and teach a reader to ignore the code.  What is worth saying is
    // that a DIMENSION has never been run.
    bool depthProven     = false;
    bool shapeProven     = false;
    bool placementProven = false;
    std::set<std::string> provenTriples;

    for (std::size_t r = 0; r < table.size(); ++r)
    {
        if (table[r].depth == combination.depth)         depthProven = true;
        if (table[r].shape == combination.shape)         shapeProven = true;
        if (table[r].placement == combination.placement) placementProven = true;

        const std::vector<std::string> triples = splitOn(table[r].engines, ',');
        for (std::size_t t = 0; t < triples.size(); ++t) provenTriples.insert(triples[t]);
    }

    /// The nearest proven row: the one agreeing on the most OTHER dimensions.
    /// A reader wants somewhere to start from, and the row that differs least is
    /// the honest answer to "what has been run that is like this".
    std::size_t nearest = 0U;
    {
        std::size_t best = 0U;
        for (std::size_t r = 0; r < table.size(); ++r)
        {
            std::size_t agree = 0U;
            if (table[r].depth == combination.depth)         ++agree;
            if (table[r].shape == combination.shape)         ++agree;
            if (table[r].placement == combination.placement) ++agree;
            if (agree > best) { best = agree; nearest = r; }
        }
    }
    const CoverageRow& near = table[nearest];

    // The pointer is the TOPOLOGY node the dimension is about: the smallest
    // document node an edit would touch to change the answer.
    // For depth, shape and placement that is the topology itself or the root;
    // for an engine triple it is the service binding that names the engine.
    const std::string rootPointer =
        "/topology/nodes/" + pf_Json::escapePointerToken(problem.rootNodeId);

    std::size_t emitted = 0U;

    if (!depthProven)
    {
        std::ostringstream message;
        message << "depth=" << combination.depth
                << " levels is EXECUTABLE and UNPROVEN: no lane in tests/tools/lanes.txt"
                   " and no golden run through tests/e2e/run_document.sh has run a topology"
                   " this deep. Nearest proven row: depth=" << near.depth
                << " shape=" << near.shape << " (" << near.lane
                << "). This is INFORMATIONAL and changes no exit status -- run the document"
                   " through tests/e2e/run_document.sh to prove it, then add its row to"
                   " tests/e2e/coverage.tsv.";
        // The coverage.* family at the Advisory level.
        report.advisory("/topology", "coverage.unproven_shape", message.str());
        ++emitted;
    }

    if (!shapeProven)
    {
        std::ostringstream message;
        message << "shape=" << combination.shape
                << " is EXECUTABLE and UNPROVEN: no lane and no run-through golden has this"
                   " paradigm:binding sequence root-down. Nearest proven row: shape="
                << near.shape << " depth=" << near.depth << " (" << near.lane
                << "). This is INFORMATIONAL and changes no exit status -- run the document"
                   " through tests/e2e/run_document.sh to prove it, then add its row to"
                   " tests/e2e/coverage.tsv.";
        report.advisory("/topology/boundaries", "coverage.unproven_shape", message.str());
        ++emitted;
    }

    if (!placementProven)
    {
        std::ostringstream message;
        message << "placement=" << combination.placement
                << " is EXECUTABLE and UNPROVEN in this combination: no lane and no"
                   " run-through golden has used it. Nearest proven row: placement="
                << near.placement << " (" << near.lane
                << "). This is INFORMATIONAL and changes no exit status -- run the document"
                   " through tests/e2e/run_document.sh to prove it, then add its row to"
                   " tests/e2e/coverage.tsv.";
        report.advisory(rootPointer, "coverage.unproven_shape", message.str());
        ++emitted;
    }

    // One item per UNPROVEN engine@role@level triple, at the binding that names
    // the engine -- which is the node a reader would edit to move to a proven
    // one.
    for (std::map<std::string, pf_ProblemNodeSpec>::const_iterator n = problem.nodes.begin();
         n != problem.nodes.end(); ++n)
    {
        const unsigned int level = levelOf(problem, n->first);

        for (std::map<pf_ServiceRole, pf_ProblemServiceBindingSpec>::const_iterator s =
                 n->second.services.begin();
             s != n->second.services.end(); ++s)
        {
            std::ostringstream triple;
            triple << engineTextOf(s->second) << "@"
                   << pf_ProblemInput::toString(s->second.role) << "@" << level;
            if (provenTriples.count(triple.str()) != 0U) continue;

            const std::string bindingPointer =
                "/topology/nodes/" + pf_Json::escapePointerToken(n->first) + "/services/" +
                pf_Json::escapePointerToken(pf_ProblemInput::toString(s->second.role));
            const std::string pointer = bindingPointer + "/solver/engine";

            // NOT FOR A BINDING THIS REVIEW REFUSED. An error
            // whose pointer names the binding -- its engine or anything else
            // under its service -- already tells whoever reads it that this document does
            // not run as written, so "EXECUTABLE and UNPROVEN" beside it is
            // false on its first word. Measured on d2-dw-leaf-clp, where
            // solver.engine_mip_capability_required refuses clp at both leaves,
            // and without this test the advisory would name
            // clp@priceSubproblem@1 twice.
            if (bindingRefused(report, bindingPointer)) continue;

            // Which engines HAVE been proven at this role and level, so the
            // message names a substitute rather than only a complaint.
            std::ostringstream alternatives;
            const std::string  suffix =
                std::string("@") + pf_ProblemInput::toString(s->second.role) + "@" +
                (triple.str().substr(triple.str().rfind('@') + 1U));
            std::size_t listed = 0U;
            for (std::set<std::string>::const_iterator p = provenTriples.begin();
                 p != provenTriples.end(); ++p)
            {
                if (p->size() <= suffix.size()) continue;
                if (p->compare(p->size() - suffix.size(), suffix.size(), suffix) != 0) continue;
                if (listed != 0U) alternatives << ", ";
                alternatives << p->substr(0, p->size() - suffix.size());
                ++listed;
            }

            std::ostringstream message;
            message << "engine " << triple.str()
                    << " is EXECUTABLE and UNPROVEN: no lane in tests/tools/lanes.txt and no"
                       " golden run through tests/e2e/run_document.sh has run this engine at"
                       " this role and this level. ";
            if (listed != 0U)
            {
                message << "Proven at this role and level: " << alternatives.str() << ". ";
            }
            else
            {
                message << "No engine at all is proven at this role and level. ";
            }
            message << "This is INFORMATIONAL and changes no exit status -- run the document"
                       " through tests/e2e/run_document.sh to prove it, then add its row to"
                       " tests/e2e/coverage.tsv.";
            report.advisory(pointer, "coverage.unproven_shape", message.str());
            ++emitted;
        }
    }

    return emitted;
}


//===========================================================================
//  pf.coupling_manifest.v1, THE EMIT-ONLY MANIFEST.
//
//  WHAT IT IS FOR, AND WHAT IT DELIBERATELY IS NOT.
//
//  The hard defects of a decomposition are NAME questions: a row
//  assigned to the wrong child because a substring scan reaches one id first
//  (G1/Z29), a sibling's column folded into the wrong block's proposal
//  (G2/Z30), a coupling symbol that resolves on one side of a boundary and not
//  the other (Z42). The answers all exist -- in the `.tbl`, in the `.mps`
//  column order, in the block map pf_BlockPlan::generate builds, and in the
//  boundary's declarations -- but they exist in four different places, in four
//  different formats, none of them written down after a run. This manifest is
//  those four answers, per compile unit, in one file.
//
//  IT IS EMIT-ONLY AND NOTHING READS IT. No refusal consults it, no rc depends
//  on it, and `pf spec import`, `pf run` and every solver manager are unaware
//  it exists. That is deliberate: the review emits it, states its schema,
//  and stops there.
//
//  WHY IT NEEDS --deep AS WELL AS --dump-staging. Three of its four sources are
//  products of a COMPILE. --dump-staging alone compiles nothing, so a manifest
//  written from it could carry the unit's identity and its data files and
//  nothing else -- which is the half a reader already has.
//
//  AND THAT IS ALSO WHY THE PARITY GOLDENS DO NOT MOVE. pf_StagingParity runs
//  `pf_App --dry-run --dump-staging <dir>` with NO --deep (tests/tools/
//  staging_parity.sh, --mode plan), so its run never reaches this code and no
//  manifest.json is ever written into a directory its `diff -r` compares. The
//  exclusion is that the file is not produced, which is stronger than an
//  ignore rule: an ignore rule can be wrong about a file that exists.
//===========================================================================

namespace
{

/// `<block> <rowCount>` then the row indices, which is pf_BlockPlan's own
/// format (pf_BlockPlan.cpp, generatePlan(), and tests/fixtures/pf002_Pf.block).
std::map<int, std::vector<int> > rowsByBlockOf(const std::string& blockFileText)
{
    std::map<int, std::vector<int> > out;
    const std::vector<std::string>   lines = splitLines(blockFileText);

    for (std::size_t i = 0; i + 1 < lines.size(); i += 2)
    {
        std::istringstream header(lines[i]);
        int block = 0, count = 0;
        if (!(header >> block >> count)) continue;

        std::istringstream body(lines[i + 1]);
        int index = 0;
        while (body >> index) out[block].push_back(index);
    }
    return out;
}

/// The service id a full name carries, by Z22's own rule: the first child id
/// in `subprobs.data` order that the name carries as a whole token. The rule
/// is REPRODUCED rather than tightened -- its first-in-file hazard is what
/// zimpl.row_spans_two_children refuses -- so the manifest says what the
/// runtime would do, not what it ought to do.
unsigned long long ownerIdOf(const std::string&              fullName,
                             const std::vector<std::string>& subIdsInFileOrder)
{
    for (std::size_t i = 0; i < subIdsInFileOrder.size(); ++i)
    {
        if (subIdsInFileOrder[i].empty()) continue;
        if (!carriesId(fullName, subIdsInFileOrder[i])) continue;
        std::istringstream text(subIdsInFileOrder[i]);
        unsigned long long id = 0ULL;
        if (text >> id) return id;
    }
    return 0ULL;
}

/// pf_BlockPlan carries a full name WITH its surrounding quotes, because that
/// is how the `.tbl` spells it and Z20/Z21 are both stated over the quoted form
/// (pf_DeepCheck.h, TblRow). parseTbl() strips them. The manifest publishes ONE
/// spelling, so everything that comes from the generator is unquoted here.
std::string unquoted(const std::string& text)
{
    if (text.size() >= 2U && text[0] == '"' && text[text.size() - 1U] == '"')
    {
        return text.substr(1, text.size() - 2U);
    }
    return text;
}

} // namespace

unsigned long long manifestOwnerOf(const std::string&              kind,
                                   const std::string&              fullName,
                                   const std::vector<std::string>& subIdsInFileOrder)
{
    // the runtime files a row named rmp... at block -1, the master's, before
    // it looks for any child id in the name (pf_BlockPlan.cpp)
    if (kind == "c" && fullName.compare(0, 3, "rmp") == 0) return 0ULL;
    return ownerIdOf(fullName, subIdsInFileOrder);
}

std::map<std::string, std::vector<std::string> > couplingKeysOfNode(const pf_ProblemDefinition& problem,
                                                                   const std::string&          nodeId)
{
    std::map<std::string, std::vector<std::string> > keys;
    for (std::map<std::string, pf_ProblemBoundarySpec>::const_iterator b = problem.boundaries.begin();
         b != problem.boundaries.end(); ++b)
    {
        const pf_ProblemBoundarySpec& spec = b->second;
        const bool isParent = (!nodeId.empty() && spec.parentNodeId == nodeId);
        const bool isChild  = (!nodeId.empty() && spec.childNodeId  == nodeId);
        if (!isParent && !isChild) continue;
        for (std::size_t d = 0; d < spec.couplingDeclarations.size(); ++d)
        {
            const pf_CouplingDeclaration& decl = spec.couplingDeclarations[d];
            const std::string mine = isParent ? decl.parentSymbol : decl.childSymbol;
            if (mine.empty()) continue;
            std::vector<std::string>& carried = keys[mine];
            if (std::find(carried.begin(), carried.end(), decl.couplingKey) == carried.end())
            {
                carried.push_back(decl.couplingKey);
            }
        }
    }
    return keys;
}

std::size_t writeCouplingManifests(
    const pf_StagingPlan::pf_StagingPlanResult& plan,
    const pf_ProblemDefinition&                 problem,
    const std::vector<std::string>&             tblOf,
    const std::vector<std::string>&             mpsOf,
    const std::string&                          outDir)
{
    if (outDir.empty()) return 0U;

    // serviceId -> node id, for every role, so a column's owner can be named
    // by the document's own vocabulary and not only by a number.
    std::map<unsigned long long, std::string> nodeByService;
    for (std::map<std::string, pf_ProblemNodeSpec>::const_iterator n = problem.nodes.begin();
         n != problem.nodes.end(); ++n)
    {
        for (std::map<pf_ServiceRole, pf_ProblemServiceBindingSpec>::const_iterator s =
                 n->second.services.begin(); s != n->second.services.end(); ++s)
        {
            for (std::size_t i = 0; i < s->second.placement.explicitServiceIds.size(); ++i)
            {
                nodeByService[s->second.placement.explicitServiceIds[i]] = n->first;
            }

            // LR: a local block carries its id in placement.local.blockId and
            // not in explicitServiceIds, and it names a node exactly as a
            // service id does -- a block id and a service id are ONE
            // namespace, which the document's own uniqueness rule enforces.
            // Without this the manifest for a local block would report an
            // empty nodeId beside "local": true, which is the one place the
            // artifact could read as "this block belongs to nothing".
            if (s->second.placement.mode == pf_PlacementSpec::Mode::Local
                && s->second.placement.localBlockId != 0ULL)
            {
                nodeByService[s->second.placement.localBlockId] = n->first;
            }
        }
    }

    std::size_t written = 0U;

    for (std::size_t u = 0; u < plan.units.size(); ++u)
    {
        const pf_StagingPlan::pf_StagingUnit& unit = plan.units[u];
        if (u >= tblOf.size() || tblOf[u].empty()) continue;

        const std::string  nodeId = nodeByService.count(unit.serviceId) != 0U
                                      ? nodeByService[unit.serviceId] : std::string();
        const std::vector<TblRow> rows = parseTbl(tblOf[u]);

        std::string subIds;
        const bool  subIdsPresent = subIdsOf(unit, subIds);
        const std::vector<std::string> idOrder = subIdLines(subIds);

        //-------------------------------------------------------------------
        // THE BLOCK MAP COMES FROM THE RUNTIME'S OWN GENERATOR, not from a
        // second implementation of its rules, and
        // the conformance rules above already call the same entry point.
        //-------------------------------------------------------------------
        std::map<std::string, int>        blockOfColumn;
        std::map<int, std::vector<int> >  rowsByBlock;
        std::map<int, std::vector<pfDecomp_ns::IdxAndFn> > redCost;
        std::set<std::string>             unblocked;

        if (isMasterRole(unit.role) && !mpsOf[u].empty())
        {
            pf_BlockPlan::Names names;
            names.tbl    = "Pf.tbl";
            names.subIds = "subprobs.data";
            names.mps    = "Pf.mps";
            names.block  = "Pf.block";

            std::string                                  blockText;
            std::unordered_map<std::string, int>          fn_2_col;
            std::unordered_map<std::string, std::string>  abbr_2_fn;
            std::set<std::string>                         unblockedNames;
            std::unordered_map<int, std::vector<pfDecomp_ns::IdxAndFn> > redCostIdx;

            // The generator reports its refusals through PF_RETURN_ERROR_NATIVE,
            // which writes to std::cerr. The manifest is emit-only and must not
            // put a raw log record on a user's stderr, so the stream is captured
            // for the length of the call and DISCARDED: a master this generator
            // refuses has already been refused by zimpl.block_unassigned above,
            // with the generator's own words.
            std::ostringstream    sink;
            std::streambuf* const savedCerr = std::cerr.rdbuf(sink.rdbuf());
            const bool generated = pf_BlockPlan::generate(
                tblOf[u], subIds, subIdsPresent, mpsOf[u], blocksFor(unit), names,
                blockText, fn_2_col, abbr_2_fn, unblockedNames, redCostIdx);
            std::cerr.rdbuf(savedCerr);

            if (generated)
            {
                rowsByBlock = rowsByBlockOf(blockText);
                unblocked   = unblockedNames;
                for (std::unordered_map<int, std::vector<pfDecomp_ns::IdxAndFn> >::const_iterator
                         b = redCostIdx.begin(); b != redCostIdx.end(); ++b)
                {
                    for (std::size_t e = 0; e < b->second.size(); ++e)
                    {
                        pfDecomp_ns::IdxAndFn entry = b->second[e];
                        entry.fn = unquoted(entry.fn);
                        redCost[b->first].push_back(entry);
                        blockOfColumn[entry.fn] = b->first;
                    }
                }
            }
        }

        //-------------------------------------------------------------------
        // The coupling declarations that TOUCH this unit, and on which side.
        //-------------------------------------------------------------------
        const std::map<std::string, std::vector<std::string> > couplingKeysBySymbol =
            couplingKeysOfNode(problem, nodeId);
        pf_JsonValue::Array                correspondence;

        for (std::map<std::string, pf_ProblemBoundarySpec>::const_iterator b =
                 problem.boundaries.begin(); b != problem.boundaries.end(); ++b)
        {
            const pf_ProblemBoundarySpec& spec = b->second;
            const bool isParent = (!nodeId.empty() && spec.parentNodeId == nodeId);
            const bool isChild  = (!nodeId.empty() && spec.childNodeId  == nodeId);
            if (!isParent && !isChild) continue;

            for (std::size_t d = 0; d < spec.couplingDeclarations.size(); ++d)
            {
                const pf_CouplingDeclaration& decl = spec.couplingDeclarations[d];

                pf_JsonValue entry = pf_JsonValue::object();
                entry["boundaryId"]   = spec.id.empty() ? b->first : spec.id;
                entry["couplingKey"]  = decl.couplingKey;
                entry["kind"]         = std::string(pf_ProblemInput::toString(decl.kind));
                entry["parentSymbol"] = decl.parentSymbol;
                entry["childSymbol"]  = decl.childSymbol;
                entry["ownerNodeId"]  = decl.ownerNodeId;
                entry["valueType"]    = decl.valueType;
                entry["side"]         = std::string(isParent ? "parent" : "child");
                correspondence.push_back(entry);

                const std::string mine = isParent ? decl.parentSymbol : decl.childSymbol;
            }
        }

        //-------------------------------------------------------------------
        // The symbols, in the .tbl's own order, which IS the compiled model's
        // column and row order (Z27: every `v` row precedes every `c` row).
        //-------------------------------------------------------------------
        std::map<int, int> blockOfRowIndex;
        for (std::map<int, std::vector<int> >::const_iterator r = rowsByBlock.begin();
             r != rowsByBlock.end(); ++r)
        {
            for (std::size_t i = 0; i < r->second.size(); ++i)
            {
                blockOfRowIndex[r->second[i]] = r->first;
            }
        }

        pf_JsonValue::Array symbols;
        int columnIndex    = 0;
        int rowIndex       = 0;
        int objectiveIndex = 0;
        std::map<int, pf_JsonValue::Array> columnsPerBlock;

        for (std::size_t i = 0; i < rows.size(); ++i)
        {
            const TblRow& row = rows[i];
            if (row.kind != "v" && row.kind != "c" && row.kind != "o") continue;

            pf_JsonValue entry = pf_JsonValue::object();
            entry["fullName"]    = row.fullName;
            entry["emittedName"] = row.abbr;
            entry["kind"] = std::string(row.kind == "v" ? "column"
                                      : row.kind == "c" ? "row" : "objective");

            // The manifest's isCoupling rule
            // and the runtime's upward-interface rule reduce a full name to
            // its symbol the SAME way, so pf_ResourceDrive spells it once.
            const std::string base = pf_BaseSymbolOf(row.fullName);
            const std::map<std::string, std::vector<std::string> >::const_iterator keys =
                couplingKeysBySymbol.find(base);
            entry["isCoupling"] = (keys != couplingKeysBySymbol.end());
            if (keys != couplingKeysBySymbol.end())
            {
                // every key the symbol carries; couplingKey is the first
                entry["couplingKey"] = keys->second.front();
                pf_JsonValue::Array all;
                for (std::size_t k = 0; k < keys->second.size(); ++k) all.push_back(pf_JsonValue(keys->second[k]));
                entry["couplingKeys"] = all;
            }

            const unsigned long long owner = manifestOwnerOf(row.kind, row.fullName, idOrder);
            entry["ownerServiceId"] = static_cast<std::uint64_t>(
                owner != 0ULL ? owner : unit.serviceId);
            {
                const unsigned long long which = (owner != 0ULL) ? owner : unit.serviceId;
                const std::map<unsigned long long, std::string>::const_iterator on =
                    nodeByService.find(which);
                entry["ownerNodeId"] =
                    (on == nodeByService.end()) ? std::string() : on->second;
            }

            if (row.kind == "v")
            {
                entry["index"] = columnIndex;
                const std::map<std::string, int>::const_iterator hit =
                    blockOfColumn.find(row.fullName);
                if (hit != blockOfColumn.end())
                {
                    entry["block"] = hit->second;
                    columnsPerBlock[hit->second].push_back(pf_JsonValue(columnIndex));
                }
                else
                {
                    entry["block"] = pf_JsonValue();      // null: no block
                    entry["unblocked"] = (unblocked.count(row.fullName) != 0U);
                }
                ++columnIndex;
            }
            else if (row.kind == "c")
            {
                entry["index"] = rowIndex;
                const std::map<int, int>::const_iterator hit = blockOfRowIndex.find(rowIndex);
                entry["block"] = (hit == blockOfRowIndex.end())
                    ? pf_JsonValue() : pf_JsonValue(hit->second);
                ++rowIndex;
            }
            else
            {
                // An objective row. It takes an index of its own because it is
                // neither a column nor a constraint, and it carries no block:
                // an objective belongs to the model, not to a child.
                entry["index"] = objectiveIndex;
                entry["block"] = pf_JsonValue();
                ++objectiveIndex;
            }
            symbols.push_back(entry);
        }

        //-------------------------------------------------------------------
        pf_JsonValue::Array blocks;
        for (std::size_t k = 0; k < unit.orderedChildServiceIds.size(); ++k)
        {
            const unsigned long long childId = unit.orderedChildServiceIds[k];
            const int                block   = static_cast<int>(k);

            pf_JsonValue entry = pf_JsonValue::object();
            entry["block"]     = block;
            entry["serviceId"] = static_cast<std::uint64_t>(childId);
            {
                const std::map<unsigned long long, std::string>::const_iterator on =
                    nodeByService.find(childId);
                entry["nodeId"] = (on == nodeByService.end()) ? std::string() : on->second;
            }
            entry["columnIndices"] = columnsPerBlock.count(block) != 0
                ? pf_JsonValue(columnsPerBlock[block]) : pf_JsonValue::array();

            pf_JsonValue::Array rowIndices;
            const std::map<int, std::vector<int> >::const_iterator rb = rowsByBlock.find(block);
            if (rb != rowsByBlock.end())
            {
                for (std::size_t i = 0; i < rb->second.size(); ++i)
                {
                    rowIndices.push_back(pf_JsonValue(rb->second[i]));
                }
            }
            entry["rowIndices"] = rowIndices;

            // THE REDUCED-COST ORDER, VERBATIM. It is the order the parent
            // packs a block's reduced costs in and the order the child unpacks
            // them in, so it is the one field here that is a WIRE fact rather
            // than a model fact.
            pf_JsonValue::Array order;
            const std::map<int, std::vector<pfDecomp_ns::IdxAndFn> >::const_iterator rc =
                redCost.find(block);
            if (rc != redCost.end())
            {
                for (std::size_t i = 0; i < rc->second.size(); ++i)
                {
                    pf_JsonValue slot = pf_JsonValue::object();
                    slot["position"] = static_cast<int>(i);
                    slot["column"]   = rc->second[i].idx;
                    slot["fullName"] = rc->second[i].fn;
                    order.push_back(slot);
                }
            }
            entry["reducedCostOrder"] = order;
            blocks.push_back(entry);
        }

        //-------------------------------------------------------------------
        pf_JsonValue manifest = pf_JsonValue::object();
        manifest["schemaVersion"] = std::string("pf.coupling_manifest.v1");
        manifest["problemId"]     = problem.problemId;

        pf_JsonValue unitJson = pf_JsonValue::object();
        unitJson["serviceId"]     = static_cast<std::uint64_t>(unit.serviceId);
        unitJson["moduleId"]      = static_cast<std::uint64_t>(unit.moduleId);
        unitJson["role"]          = unit.roleText;
        unitJson["nodeId"]        = nodeId;
        unitJson["level"]         = static_cast<int>(unit.level);
        unitJson["entryFileName"] = unit.entryFileName;
        // LR: emitted only when TRUE, so every manifest an existing document
        // produces is byte-identical to what it is. "local" on a subprob unit
        // says this block is priced in its master's process; the same
        // manifest's blocks[] entry still names it by its id, because a block
        // id and a service id are one namespace.
        if (unit.solveLocal) unitJson["local"] = true;
        manifest["unit"]          = unitJson;

        manifest["symbols"]                = symbols;
        manifest["blocks"]                 = blocks;
        manifest["couplingCorrespondence"] = correspondence;

        std::ostringstream path;
        path << outDir << "/" << unit.serviceId << "_" << unit.roleText;
        ::mkdir(path.str().c_str(), 0777);
        path << "/manifest.json";

        std::ofstream out(path.str().c_str(), std::ios::binary | std::ios::trunc);
        if (!out) continue;             // emit-only: a path that will not open
        out << manifest.dump(2) << "\n";
        out.close();                    // counted once its bytes are flushed
        if (out) ++written;
    }
    return written;
}

} // namespace pf_DeepCheck

//===========================================================================
//  THE ENTRY POINT.
//
//  The compile, followed by the two conformance passes.  The ORDER is the
//  argument: a unit that did not COMPILE has no .tbl and no .mps, so a
//  conformance rule has nothing to read and would report a second, derived
//  refusal about a document whose first refusal already names the edit. So the
//  rules run only over units that compiled, and a compile failure suppresses
//  them for that unit rather than adding to it.
//===========================================================================

namespace pf_DeepCheck
{

//---------------------------------------------------------------------------
// The one compile request a unit makes (see the header), shared by run()'s
// loop and the submission's compile.
//---------------------------------------------------------------------------
pf_ZimplCompileRequest compileRequestFor(
    const pf_StagingPlan::pf_StagingUnit& unit,
    const std::string&                    problemId)
{
    pf_ZimplCompileRequest request;
    request.entryFileName = unit.entryFileName;

    {
        pf_ZimplVirtualFile entry;
        entry.logicalName = unit.entryFileName;
        entry.bytes       = unit.entryBytes;
        request.sourceFiles.push_back(entry);
    }
    for (std::size_t d = 0; d < unit.dataFiles.size(); ++d)
    {
        pf_ZimplVirtualFile file;
        file.logicalName = unit.dataFiles[d].logicalName;
        file.bytes       = unit.dataFiles[d].bytes;
        request.dataFiles.push_back(file);
    }

    request.conNameFormat = unit.conNameFormatFull ? pf_ZimplConNameForm::Full
                                                  : pf_ZimplConNameForm::Default;
    request.generateTbl = unit.generateTbl;

    // ALWAYS MemoryOnly.  The reviewer NEVER materializes: a Hybrid compile
    // leaves its staging directory behind for the caller to own, and a
    // dry-run reviewer owns nothing.  Every staging_parity golden records
    // storageMode=MemoryOnly, so this is also what the services ask for.
    request.storageMode = pf_ZimplStorageMode::MemoryOnly;

    request.context.problemId = problemId;
    {
        std::ostringstream moduleText;
        moduleText << unit.moduleId;
        request.context.moduleId = moduleText.str();
        std::ostringstream serviceText;
        serviceText << unit.serviceId;
        request.context.serviceId = serviceText.str();
    }

    return request;
}

Result run(
    const pf_StagingPlan::pf_StagingPlanResult&      plan,
    const std::map<unsigned long long, std::string>& pointerByModuleId,
    const std::string&                               problemId,
    const pf_ProblemDefinition&                      problem,
    bool                                             suppressAdvisories,
    const std::string&                               manifestDir,
    pf_ProblemInput_Report&                          report)
{
    Result result;

    // THE PLAN'S OWN REFUSAL, FIRST.  A master group the plan could not
    // assemble is reported before any of its units is compiled, because that is
    // the order the listener checks it in (pf_StagingPlan.h, MarkerStatus: "the
    // executor checks the entry BEFORE executing that group's units").
    for (std::size_t g = 0; g < plan.masterStatus.size(); ++g)
    {
        if (plan.masterStatus[g] == pf_StagingPlan::MarkerStatus::Ok) continue;

        const unsigned long long moduleId =
            (g < plan.masterModuleId.size()) ? plan.masterModuleId[g] : 0ULL;
        const std::map<unsigned long long, std::string>::const_iterator found =
            pointerByModuleId.find(moduleId);

        std::ostringstream message;
        message << "master module " << moduleId
                << ": the staging plan could not assemble this master's compile"
                   " unit because its #@begin_constraints and #@end_constraints"
                   " markers are not paired, so the distribution would be"
                   " abandoned before any of its children were published.";

        report.error(
            found == pointerByModuleId.end() ? std::string() : found->second,
            "zimpl.staging_failed",
            message.str());
        ++result.stagingFailed;
    }

    const pf_ZimplBackendKind backend = pf_ZimplSeam::backendFromEnv();

    // What each unit COMPILED TO, kept so the conformance rules below can
    // read it.  Nothing is materialized -- these are the MemoryOnly buffers the
    // seam already returned, held for the length of this call.
    std::map<unsigned long long, UnitArtifacts> artifactsByServiceId;
    std::vector<unsigned long long>             everyServiceId;
    std::vector<std::size_t>                    compiledUnits;
    std::vector<std::string>                    tblOf(plan.units.size());
    std::vector<std::string>                    mpsOf(plan.units.size());

    for (std::size_t u = 0; u < plan.units.size(); ++u)
    {
        const pf_StagingPlan::pf_StagingUnit& unit = plan.units[u];

        const pf_ZimplCompileRequest request = compileRequestFor(unit, problemId);

        bool                        cacheHit = false;
        const pf_ZimplCompileResult compiled =
            pf_ZimplSeam::compile(request, backend, cacheHit);

        ++result.unitsCompiled;
        everyServiceId.push_back(unit.serviceId);

        if (compiled.ok)
        {
            // MemoryOnly returns the products as buffers -- "products are
            // returned as buffers only" (pf_ZimplCompiler.h) -- so the .tbl and
            // the .mps are here without a staging directory and without a
            // second compile.  That is PROBED before any rule relies on it.
            const std::string* tbl = artifactOf(compiled, pf_ZimplArtifact::Kind::Tbl);
            const std::string* mps = artifactOf(compiled, pf_ZimplArtifact::Kind::Mps);
            if (tbl != NULL) tblOf[u] = *tbl;
            if (mps != NULL) mpsOf[u] = *mps;

            UnitArtifacts held;
            held.tbl     = tblOf[u];
            held.mps     = mpsOf[u];
            held.pointer = pointerFor(pointerByModuleId, unit.moduleId);
            held.present = (tbl != NULL) && (mps != NULL);
            artifactsByServiceId[unit.serviceId] = held;

            // Z54: ZIMPL'S OWN EVIDENCE of a second objective,
            // read off the compile this review performs anyway. The staging
            // rule counts objective statements in the TEXT on every
            // submission; this catches the shapes the text cannot see (an
            // objective a macro builds) where the compile is.
            const std::vector<std::string> warnings = pf_ZimplSeam::warningLines(compiled);
            for (std::size_t w = 0; w < warnings.size(); ++w)
            {
                if (!pf_ZimplSeam::isSecondObjectiveWarning(warnings[w])) continue;
                std::ostringstream message;
                message << unit.roleText << " " << unit.serviceId << " " << unit.entryFileName
                        << ": Zimpl says \"" << warnings[w] << "\" -- this compile unit carries"
                           " TWO objective statements and Zimpl kept the LAST, so the objective"
                           " that runs is not the one the root authored. A child template"
                           " carries no objective; the root's is the objective. Remove the"
                           " objective from the included template (Z54).";
                report.error(held.pointer, "zimpl.second_objective", message.str());
                ++result.rulesRefused;
            }

            compiledUnits.push_back(u);
            continue;
        }

        const Cause cause = classify(compiled.diagnostics);

        std::ostringstream message;
        message << unit.roleText << " " << unit.serviceId << " " << unit.entryFileName
                << ": " << firstDiagnosticLine(compiled.diagnostics)
                << " cause=" << causeText(cause);

        report.error(
            pointerFor(pointerByModuleId, unit.moduleId),
            "zimpl.compile_failed",
            message.str());
        ++result.unitsFailed;
    }

    //-----------------------------------------------------------------------
    //  THE CONFORMANCE RULES, over the units that compiled.
    //-----------------------------------------------------------------------
    // Which master service ids are PRICE masters.  Read from the document
    // because the plan does not carry a paradigm: pf_StagingPlan::NodeRole
    // distinguishes a root from a mid from a leaf, and deliberately not a price
    // master from a resource one, because the staging RULES are the same for
    // both (pf_StagingPlan.h).
    std::set<unsigned long long> priceMasterIds;
    for (std::map<std::string, pf_ProblemNodeSpec>::const_iterator n = problem.nodes.begin();
         n != problem.nodes.end(); ++n)
    {
        const std::map<pf_ServiceRole, pf_ProblemServiceBindingSpec>::const_iterator s =
            n->second.services.find(pf_ServiceRole::PriceMaster);
        if (s == n->second.services.end()) continue;
        for (std::size_t i = 0; i < s->second.placement.explicitServiceIds.size(); ++i)
        {
            priceMasterIds.insert(s->second.placement.explicitServiceIds[i]);
        }
    }

    for (std::size_t c = 0; c < compiledUnits.size(); ++c)
    {
        const std::size_t                     u       = compiledUnits[c];
        const pf_StagingPlan::pf_StagingUnit& unit    = plan.units[u];
        const std::string                     pointer = pointerFor(pointerByModuleId, unit.moduleId);
        const std::string&                    tbl     = tblOf[u];
        const std::string&                    mps     = mpsOf[u];

        // G3 is a TEXT rule over the unit's own entry source and needs neither
        // artifact, so it runs whether or not a .tbl is generated.
        result.rulesRefused += checkConstraintRegionScope(unit, pointer, report);

        if (tbl.empty()) continue;

        // THE BLOCK GENERATOR IS THE PRICE PATH'S, and only the price path's.
        // genBlockFile() is called from the RMP's price setup; a RESOURCE master
        // runs no block generator at all, which corpus.md s2 records from the
        // other direction ("A RESOURCE master runs no block generator, so pf005x
        // has no inner/ directory and needs none"). Running these two rules over
        // a Benders master would refuse a correct document for lacking a file it
        // is right not to have, so the paradigm is read from the DOCUMENT -- the
        // one place that says which of the two a master is.
        if (isMasterRole(unit.role) && priceMasterIds.count(unit.serviceId) != 0U)
        {
            if (!mps.empty())
            {
                result.rulesRefused += checkBlockAssignment(unit, tbl, mps, pointer, report);
                result.rulesRefused += checkColumnSpansTwoBlocks(unit, tbl, mps, pointer, report);
            }
            result.rulesRefused += checkRowSpansTwoChildren(unit, tbl, pointer, report);
        }

        result.rulesRefused +=
            checkObjectiveLeaksSiblingColumns(unit, tbl, everyServiceId, pointer, report);
    }

    // A `<= 1` stub over a block whose subtree excludes the
    // origin. Needs every compiled unit, because a block's subtree is every
    // unit below it, so it runs once over the whole plan after the walk above.
    result.rulesRefused += checkStubOriginInfeasible(
        plan, compiledUnits, tblOf, mpsOf, priceMasterIds, pointerByModuleId, report);

    //-----------------------------------------------------------------------
    //  THE RESOURCE PATH, which needs the DOCUMENT: the
    //  declarations live on the boundary, and only the document says which node
    //  a compiled unit belongs to.
    //-----------------------------------------------------------------------
    {
        // EVERY explicit service id, not the first.
        std::map<std::string, std::vector<unsigned long long> > masterIdsByNode;
        std::map<std::string, std::vector<unsigned long long> > childIdsByNode;
        std::map<std::string, std::string>        modelPointerByNodeRole;

        for (std::map<std::string, pf_ProblemNodeSpec>::const_iterator n = problem.nodes.begin();
             n != problem.nodes.end(); ++n)
        {
            for (std::map<pf_ServiceRole, pf_ProblemServiceBindingSpec>::const_iterator s =
                     n->second.services.begin();
                 s != n->second.services.end(); ++s)
            {
                if (s->second.placement.explicitServiceIds.empty()) continue;
                const std::vector<unsigned long long> ids(
                    s->second.placement.explicitServiceIds.begin(),
                    s->second.placement.explicitServiceIds.end());

                if (s->first == pf_ServiceRole::PriceMaster ||
                    s->first == pf_ServiceRole::ResourceMaster)
                {
                    masterIdsByNode[n->first] = ids;
                }
                else
                {
                    childIdsByNode[n->first] = ids;
                }
            }
        }

        result.rulesRefused += checkResourcePath(
            problem, artifactsByServiceId, masterIdsByNode, childIdsByNode,
            modelPointerByNodeRole, report);

        // The price side's compiled-model capability rule, beside Z44.
        result.rulesRefused += checkPriceLeafEngineCapability(
            problem, artifactsByServiceId, report);
    }

    //-----------------------------------------------------------------------
    //  G5/Z34, THE MID'S OWN `subprobs.data`, AND WHY IT IS HERE.
    //
    //  This rule is DOCUMENT-DECIDABLE: it needs no compiled artifact, and the
    //  codec, beside the marker rules, would be its natural home. It is not
    //  there because pf_ProblemInput_Tests and pf_ProblemInput_Adversarial_Tests
    //  BUILD nested documents IN C++ to exercise topology rules and declare no
    //  data at all: in the codec it would refuse them. This stage is the
    //  fallback.
    //
    //  GATED TO THE PRICE PATH, and that is not a detail: a RESOURCE master
    //  runs no block generator at all, so pf005x has no inner/ directory and
    //  needs none. Applying this to a resource mid would refuse a correct
    //  document for lacking a file it is right not to have.
    //
    //  Z18 IS WHY THE CHILDREN'S BINDINGS ARE WHAT COUNT: a master's data files
    //  are declared on its CHILDREN's service bindings, which is why every
    //  master in this tree has an empty dataRefs. The mid's OWN sub half does
    //  NOT count -- that carries what its PARENT's master reads -- and an
    //  earlier draft that counted it refused pf003m for a file it does have.
    //  One bare name can also arrive with TWO distributions, so the map holds a
    //  SET per name; a first-wins insert made the answer depend on map order.
    //-----------------------------------------------------------------------
    for (std::map<std::string, pf_ProblemNodeSpec>::const_iterator n = problem.nodes.begin();
         n != problem.nodes.end(); ++n)
    {
        const pf_ProblemNodeSpec& node = n->second;
        const std::map<pf_ServiceRole, pf_ProblemServiceBindingSpec>::const_iterator master =
            node.services.find(pf_ServiceRole::PriceMaster);
        if (master == node.services.end()) continue;
        if (problem.parentBoundary(node.id) == nullptr) continue;   // not a MID
        const std::vector<const pf_ProblemBoundarySpec*> outgoing =
            problem.childBoundaries(node.id);
        if (outgoing.empty()) continue;

        std::map<std::string, std::set<pf_DataDistribution> > arrivals;
        std::vector<std::vector<std::string> > sources;
        sources.push_back(master->second.dataRefs);
        for (std::size_t b = 0; b < outgoing.size(); ++b)
        {
            const pf_ProblemNodeSpec* child = problem.findNode(outgoing[b]->childNodeId);
            if (child == nullptr) continue;
            for (std::map<pf_ServiceRole, pf_ProblemServiceBindingSpec>::const_iterator
                     c = child->services.begin(); c != child->services.end(); ++c)
            {
                sources.push_back(c->second.dataRefs);
            }
        }
        for (std::size_t s = 0; s < sources.size(); ++s)
        {
            for (std::size_t r = 0; r < sources[s].size(); ++r)
            {
                const pf_ProblemDataSpec* data = problem.findData(sources[s][r]);
                if (data == 0) continue;
                std::string arrival = data->id + ".data";
                if (data->source.kind == pf_SourceKind::File && !data->source.file.empty())
                {
                    const std::size_t slash = data->source.file.find_last_of('/');
                    arrival = slash == std::string::npos
                        ? data->source.file
                        : data->source.file.substr(slash + 1U);
                }
                arrivals[arrival].insert(data->distribution);
            }
        }

        const std::string servicePointer =
            "/topology/nodes/" + pf_Json::escapePointerToken(node.id) +
            "/services/priceMaster/dataRefs";
        const std::map<std::string, std::set<pf_DataDistribution> >::const_iterator found =
            arrivals.find("subprobs.data");
        if (found == arrivals.end())
        {
            report.error(
                servicePointer,
                "zimpl.mid_missing_inner_subprob_ids",
                "This node is a MID with a price-master half, and nothing declared on it "
                "or on its children arrives under the bare name 'subprobs.data'. Its block "
                "generator opens that exact name to route its own children's columns, and "
                "without it the mid's setup fails with 'The RMP does not contain a block "
                "assignment', which names neither the file nor the fix. Add an all_nodes "
                "data resource at a distinct path -- 'inner/subprobs.data' is the "
                "convention -- carrying THIS mid's children's service ids, and declare it "
                "on this mid's children.");
            ++result.rulesRefused;
        }
        else if (found->second.find(pf_DataDistribution::AllNodes) == found->second.end())
        {
            report.error(
                servicePointer,
                "zimpl.mid_missing_inner_subprob_ids",
                "The only resource that reaches this MID under the bare name "
                "'subprobs.data' is a per_service_id collection, which a MASTER receives "
                "WHOLE -- so it carries every subproblem service id in the document, "
                "including this mid's own, and the mid's block generator would then demand "
                "a block for the mid itself. Carry this mid's own children's ids in a "
                "separate all_nodes resource at a distinct path.");
            ++result.rulesRefused;
        }
    }

    //-----------------------------------------------------------------------
    //  G6/Z18, EVERY FILE A MASTER'S MODEL READS MUST REACH IT.
    //
    //  Document-decidable, and here rather than in the codec for a reason of
    //  the same kind as G5's: the prompt pack's a08_data_unresolved exists to
    //  be an unresolved data reference, and tests/promptpack/EXPECTED.tsv pins
    //  it as a DEEP refusal. In the codec the rule would refuse that document
    //  above the deep stage.
    //
    //  Nothing anywhere else reads a master model's `read` statements and checks
    //  that the named files will arrive, so a master whose children do not
    //  between them declare every file it reads fails at the MASTER'S OWN
    //  compile with a Zimpl file-not-found -- inside a live RMP service, three
    //  files away from the declaration that is missing.
    //
    //  IT READS resolvedContent, so a non-resolving caller says nothing here.
    //  That is the deferral parseSource already documents for the byte check.
    //-----------------------------------------------------------------------
    for (std::map<std::string, pf_ProblemNodeSpec>::const_iterator n = problem.nodes.begin();
         n != problem.nodes.end(); ++n)
    {
        const pf_ProblemNodeSpec& node = n->second;
        const std::vector<const pf_ProblemBoundarySpec*> outgoing =
            problem.childBoundaries(node.id);

        for (std::map<pf_ServiceRole, pf_ProblemServiceBindingSpec>::const_iterator
                 s = node.services.begin(); s != node.services.end(); ++s)
        {
            if (s->first != pf_ServiceRole::PriceMaster &&
                s->first != pf_ServiceRole::ResourceMaster)
            {
                continue;
            }
            const pf_ProblemModelSpec* model = problem.findModel(s->second.modelRef);
            if (model == 0 || model->source.resolvedContent.empty()) continue;

            std::set<std::string> arrivals;
            std::vector<std::vector<std::string> > sources;
            sources.push_back(s->second.dataRefs);
            for (std::size_t b = 0; b < outgoing.size(); ++b)
            {
                const pf_ProblemNodeSpec* child = problem.findNode(outgoing[b]->childNodeId);
                if (child == 0) continue;
                for (std::map<pf_ServiceRole, pf_ProblemServiceBindingSpec>::const_iterator
                         c = child->services.begin(); c != child->services.end(); ++c)
                {
                    sources.push_back(c->second.dataRefs);
                }
            }
            for (std::size_t v = 0; v < sources.size(); ++v)
            {
                for (std::size_t r = 0; r < sources[v].size(); ++r)
                {
                    const pf_ProblemDataSpec* data = problem.findData(sources[v][r]);
                    if (data == 0) continue;
                    std::string arrival = data->id + ".data";
                    if (data->source.kind == pf_SourceKind::File && !data->source.file.empty())
                    {
                        const std::size_t slash = data->source.file.find_last_of('/');
                        arrival = slash == std::string::npos
                            ? data->source.file
                            : data->source.file.substr(slash + 1U);
                    }
                    arrivals.insert(arrival);
                }
            }

            const std::string& text = model->source.resolvedContent;
            const std::string  servicePointer =
                "/topology/nodes/" + pf_Json::escapePointerToken(node.id) + "/services/" +
                pf_ProblemInput::toString(s->first) + "/modelRef";
            std::size_t cursor = 0U;
            while (true)
            {
                const std::size_t keyword = text.find("read", cursor);
                if (keyword == std::string::npos) break;
                cursor = keyword + 4U;
                if (keyword > 0U)
                {
                    const char before = text[keyword - 1U];
                    const bool wordCharacter =
                        (before >= 'a' && before <= 'z') || (before >= 'A' && before <= 'Z') ||
                        (before >= '0' && before <= '9') || before == '_';
                    if (wordCharacter) continue;
                }
                std::size_t scan = cursor;
                while (scan < text.size() && (text[scan] == ' ' || text[scan] == '\t')) ++scan;
                if (scan >= text.size() || text[scan] != '"') continue;
                const std::size_t closing = text.find('"', scan + 1U);
                if (closing == std::string::npos) break;
                const std::string named = text.substr(scan + 1U, closing - scan - 1U);
                cursor = closing + 1U;
                const std::size_t slash = named.find_last_of('/');
                const std::string bare = slash == std::string::npos
                    ? named
                    : named.substr(slash + 1U);
                if (bare.empty() || arrivals.find(bare) != arrivals.end()) continue;
                report.error(
                    servicePointer,
                    "zimpl.data_unreachable",
                    std::string("This master's model reads \"") + named +
                        "\", and no data resource declared on this node or on any of its "
                        "children arrives under that name. A master's data files are declared "
                        "on its CHILDREN's service bindings, so the fix is a dataRefs entry on "
                        "a child rather than on the master. Unfixed, this fails at the "
                        "master's own compile with a Zimpl file-not-found inside a live "
                        "service.");
                ++result.rulesRefused;
            }
        }
    }

    //-----------------------------------------------------------------------
    //  THE COVERAGE ADVISORY.  It is INFORMATIONAL: it is
    //  emitted at the report's non-error severity, it is not counted in the
    //  Result the caller decides an exit status from, and --no-advisories
    //  suppresses it.  An ERROR is never suppressible, which is why the flag is
    //  tested here and nowhere above.
    //-----------------------------------------------------------------------
    if (!suppressAdvisories)
    {
        result.advisories = reportCoverage(problem, report);
    }

    // A clp MASTER OVER INTEGER COLUMNS SOLVES A
    // RELAXATION. Not a refusal: an INTEGRAL relaxation is a correct optimum -- the ladder's
    // clp-master rows -- and only the run can know whether it is integral, so
    // the run refuses the fractional case (engine.master_relaxation) and this
    // review only advises. Read off each resource master's own compile.
    if (!suppressAdvisories)
    {
        for (std::map<std::string, pf_ProblemNodeSpec>::const_iterator n = problem.nodes.begin();
             n != problem.nodes.end(); ++n)
        {
            const std::map<pf_ServiceRole, pf_ProblemServiceBindingSpec>::const_iterator s =
                n->second.services.find(pf_ServiceRole::ResourceMaster);
            if (s == n->second.services.end()) continue;
            if (s->second.solver.engine != pf_SolverEngine::Clp) continue;
            std::size_t integers = 0U;
            for (std::size_t i = 0; i < s->second.placement.explicitServiceIds.size(); ++i)
            {
                const std::map<unsigned long long, UnitArtifacts>::const_iterator art =
                    artifactsByServiceId.find(s->second.placement.explicitServiceIds[i]);
                if (art == artifactsByServiceId.end() || !art->second.present) continue;
                integers = std::max(integers, integerColumnsOf(art->second.mps).size());
            }
            if (integers == 0U) continue;
            std::ostringstream message;
            message << "the resource master of node '" << n->first << "' is solved by clp, an LP"
                       " engine, and its compiled model declares " << integers
                    << " INTEGER column(s): clp solves the relaxation. If a round's relaxation"
                       " is fractional the run is refused (engine.master_relaxation, exit 9);"
                       " an integral one is the integer optimum. Prefer cbc or highs here.";
            report.advisory(
                "/topology/nodes/" + pf_Json::escapePointerToken(n->first) +
                    "/services/resourceMaster/solver/engine",
                "engine.master_relaxation", message.str());
            ++result.advisories;
        }
    }

    // A STAMPED OPTION IS AN INERT OPTION. The codec
    // accepts a scalar options block and the builder stamps it, but no engine
    // in this build reads pf.solver.opt.*, so the block is recorded and
    // ignored. ONE advisory per binding that carries one, on this channel
    // because the coverage advisory's is --deep only; --no-advisories
    // suppresses it with the rest.
    if (!suppressAdvisories)
    {
        for (std::map<std::string, pf_ProblemNodeSpec>::const_iterator n = problem.nodes.begin();
             n != problem.nodes.end(); ++n)
        {
            for (std::map<pf_ServiceRole, pf_ProblemServiceBindingSpec>::const_iterator s =
                     n->second.services.begin();
                 s != n->second.services.end(); ++s)
            {
                const pf_JsonValue& options = s->second.solver.options;
                if (!options.isObject() || options.asObject().empty()) continue;
                report.advisory(
                    "/topology/nodes/" + pf_Json::escapePointerToken(n->first) + "/services/" +
                        pf_ProblemInput::toString(s->first) + "/solver/options",
                    "solver.options_inert",
                    "no engine in this build reads solver.options; the block is recorded and"
                    " ignored (" + std::to_string(options.asObject().size()) + " option(s)).");
                ++result.advisories;
            }
        }
    }

    // Z53: a resource ROOT must cost its epigraph.
    result.rulesRefused +=
        checkRootEpigraphCost(plan, problem, tblOf, mpsOf, pointerByModuleId, report);

    // The root's authored epigraph weight, read off the root's
    // own compile above, for writeMonolith(). Decides nothing here.
    result.rootEpigraphWeight = rootEpigraphWeightOf(plan, problem, tblOf, mpsOf);

    // THE COUPLING MANIFEST. LAST, because it is emit-only: it
    // decides nothing, it is not counted in the Result, and a caller that never
    // passed a --dump-staging directory does not reach it at all.
    result.manifestsWritten =
        writeCouplingManifests(plan, problem, tblOf, mpsOf, manifestDir);

    // THE LIMITS TABLE, informational: it refuses
    // nothing, adds no report item and so moves no code and no exit. Printed
    // for every document the review reaches, a document declaring nothing
    // included (every row then names its default of last resort).
    const std::vector<std::string> limits = limitsTable(problem);
    for (std::size_t i = 0; i < limits.size(); ++i) std::cout << limits[i] << "\n";

    // A declared limit the document's own
    // window cuts first. A WARNING: it refuses nothing and moves no exit.
    reportLimitsExceedingWindow(problem, report);

    return result;
}


//---------------------------------------------------------------------------
//  limits.exceeds_window.
//
//  A limit in seconds -- replyTimeoutSeconds, readinessSeconds,
//  engineTimeLimitSeconds, innerTimeLimitSeconds -- DECLARED at or above the
//  document's execution.results.waitSeconds can never take effect as written:
//  every wait is bounded by the window less its margin before the limit is
//  reached. One WARNING per place it is declared (the binding, an instance
//  override, the template), whatever number of bindings inherits it. The
//  document's window, not the client's --wait: the review sees the document.
//  A window of 0 (an application that does not wait) bounds nothing.
//---------------------------------------------------------------------------
std::size_t reportLimitsExceedingWindow(const pf_ProblemDefinition& problem, pf_ProblemInput_Report& report)
{
    const std::uint64_t window = problem.execution.results.waitSeconds;
    if (window == 0U) return 0U;

    std::set<std::string> warned;
    std::size_t emitted = 0U;
    const auto check = [&](const std::string& pointer, const char* key, std::uint64_t value)
    {
        if (value < window) return;
        const std::string at = pointer + "/" + key;
        if (!warned.insert(at).second) return;
        report.warning(
            at,
            pf_ErrorCodes::LimitsExceedsWindow,
            std::string(key) + " " + std::to_string(value) + " is at or above the document's results window, "
                "execution.results.waitSeconds " + std::to_string(window) + ": every wait is bounded by the "
                "window less its margin first, so this limit cannot take effect as written. Lower it below "
                "the window, or raise the window.");
        ++emitted;
    };
    const auto checkValues = [&](const std::string& pointer, const pf_LimitValues& values)
    {
        if (values.hasReplyTimeoutSeconds) check(pointer, "replyTimeoutSeconds", values.replyTimeoutSeconds);
        if (values.hasReadinessSeconds) check(pointer, "readinessSeconds", values.readinessSeconds);
        if (values.hasEngineTimeLimitSeconds) check(pointer, "engineTimeLimitSeconds", values.engineTimeLimitSeconds);
        if (values.hasInnerTimeLimitSeconds) check(pointer, "innerTimeLimitSeconds", values.innerTimeLimitSeconds);
    };

    for (std::map<std::string, pf_ProblemModelSpec>::const_iterator m = problem.models.begin();
         m != problem.models.end(); ++m)
    {
        if (!m->second.limitsPresent) continue;
        checkValues("/resources/models/" + pf_Json::escapePointerToken(m->first) + "/limits", m->second.limits);
    }
    for (std::map<std::string, pf_ProblemNodeSpec>::const_iterator n = problem.nodes.begin();
         n != problem.nodes.end(); ++n)
    {
        for (std::map<pf_ServiceRole, pf_ProblemServiceBindingSpec>::const_iterator s =
                 n->second.services.begin();
             s != n->second.services.end(); ++s)
        {
            const pf_SolverLimits& limits = s->second.solver.limits;
            if (!limits.present) continue;
            const std::string pointer = "/topology/nodes/" + pf_Json::escapePointerToken(n->first) +
                "/services/" + pf_ProblemInput::toString(s->first) + "/solver/limits";
            checkValues(pointer, limits.values);
            for (std::map<std::uint64_t, pf_LimitValues>::const_iterator i = limits.perServiceId.begin();
                 i != limits.perServiceId.end(); ++i)
            {
                checkValues(pointer + "/perServiceId/" + std::to_string(i->first), i->second);
            }
        }
    }
    return emitted;
}


//---------------------------------------------------------------------------
//  THE LIMITS TABLE.
//
//  Every limit the document resolves, per node, binding and placed service id,
//  with its source (pf_ProblemInput::resolveLimits(): instance, else binding,
//  else model, else the default of last resort) and the node whose wait reads
//  it. A row is printed for every wait a limit bounds -- a price child's reply
//  (read by its parent), a master's readiness, a mid's inner bound -- and for
//  a declared key that no wait reads (read_by=none), so a limit that bounds
//  nothing is visible rather than silent. A master's pricing-call ceiling is
//  printed where one resolves, read by the master itself; a master that
//  resolves none keeps its module's own (10000) and prints no row.
//---------------------------------------------------------------------------
std::vector<std::string> limitsTable(const pf_ProblemDefinition& problem)
{
    std::vector<std::string> rows;
    const auto add = [&](const std::string& nodeId, pf_ServiceRole role, const std::string& serviceId,
                         const char* key, const std::string& value, const std::string& source,
                         const std::string& readBy)
    {
        rows.push_back("PF_LIMITS node=" + nodeId + " role=" + pf_ProblemInput::toString(role) +
                       " service_id=" + serviceId + " key=" + key + " value=" + value +
                       " source=" + source + " read_by=" + readBy);
    };

    for (std::map<std::string, pf_ProblemNodeSpec>::const_iterator n = problem.nodes.begin();
         n != problem.nodes.end(); ++n)
    {
        const pf_ProblemNodeSpec& node = n->second;
        for (std::map<pf_ServiceRole, pf_ProblemServiceBindingSpec>::const_iterator s =
                 node.services.begin();
             s != node.services.end(); ++s)
        {
            const pf_ProblemServiceBindingSpec& binding = s->second;
            const bool master = pf_ProblemInput::serviceRoleIsMasterSide(s->first);
            const bool local = binding.placement.mode == pf_PlacementSpec::Mode::Local;

            std::vector<std::uint64_t> ids;
            if (binding.placement.mode == pf_PlacementSpec::Mode::Explicit)
                ids = binding.placement.explicitServiceIds;
            else if (local)
                ids.push_back(binding.placement.localBlockId);
            if (ids.empty()) ids.push_back(0U);   // a query: resolved without an instance

            // Who reads a child's reply limit: its parent, across a
            // price-directed boundary, unless the child is priced locally.
            // Across a resource-directed one
            // too, where a limit is DECLARED (the Benders response wait reads
            // the mirror); the environment's row names a price-directed parent only.
            std::string replyReader = "none";
            std::string resourceReplyReader = "none";
            if (!master && !local)
            {
                const pf_ProblemBoundarySpec* const up = problem.parentBoundary(node.id);
                if (up != nullptr && up->paradigm == pf_DecompositionParadigm::PriceDirected)
                    replyReader = up->parentNodeId;
                if (up != nullptr && up->paradigm == pf_DecompositionParadigm::ResourceDirected)
                    resourceReplyReader = up->parentNodeId;
            }
            // A remote LEAF's own engine reads its engine limit;
            // a Dantzig-Wolfe mid's master reads its inner limit;
            // a remote RESOURCE leaf's recourse solve reads its engine limit too.
            const bool leafEngineReads =
                (s->first == pf_ServiceRole::PriceSubproblem || s->first == pf_ServiceRole::ResourceSubproblem) &&
                !local && node.role != pf_ProblemNodeRole::Mid;
            const bool midInnerReads = s->first == pf_ServiceRole::PriceMaster &&
                node.role == pf_ProblemNodeRole::Mid;

            for (std::size_t i = 0; i < ids.size(); ++i)
            {
                const std::string serviceId = ids[i] == 0U ? std::string("-") : std::to_string(ids[i]);
                const std::uint64_t instance = master && ids.size() != 1U ? 0U : ids[i];
                const pf_ResolvedLimits limits =
                    pf_ProblemInput::resolveLimits(problem, binding, instance);
                const pf_ResolvedLimit& reply = limits.replyTimeoutSeconds;
                const pf_ResolvedLimit& ready = limits.readinessSeconds;
                const pf_ResolvedLimit& inner = limits.innerIterationBound;

                if (!master)
                {
                    // No reply limit declared, but the child
                    // declares a time limit its parent can see -- the leaf's
                    // engine limit, a mid's inner limit (on its master
                    // binding, the same placed id) -- so the parent waits that
                    // limit plus one margin of the document's window.
                    pf_ResolvedLimit derivedFrom;
                    if (!reply.declared && replyReader != "none")
                    {
                        if (node.role == pf_ProblemNodeRole::Mid)
                        {
                            const auto midMaster = node.services.find(pf_ServiceRole::PriceMaster);
                            if (midMaster != node.services.end())
                                derivedFrom = pf_ProblemInput::resolveLimits(problem, midMaster->second, ids[i])
                                                  .innerTimeLimitSeconds;
                        }
                        else if (s->first == pf_ServiceRole::PriceSubproblem)
                        {
                            derivedFrom = limits.engineTimeLimitSeconds;
                        }
                    }
                    // A remote resource leaf's engine limit,
                    // waited on by its resource master's response wait.
                    std::string derivedReader = replyReader;
                    if (!reply.declared && resourceReplyReader != "none" &&
                        s->first == pf_ServiceRole::ResourceSubproblem && node.role != pf_ProblemNodeRole::Mid)
                    {
                        derivedFrom = limits.engineTimeLimitSeconds;
                        derivedReader = resourceReplyReader;
                    }
                    if (derivedFrom.declared)
                    {
                        const long margin =
                            pf_ReplyMarginSeconds(static_cast<long>(problem.execution.results.waitSeconds));
                        add(node.id, s->first, serviceId, "replyTimeoutSeconds",
                            std::to_string(derivedFrom.value + static_cast<std::uint64_t>(margin)),
                            "derived", derivedReader);
                    }
                    else
                    {
                        add(node.id, s->first, serviceId, "replyTimeoutSeconds",
                            reply.declared ? std::to_string(reply.value) : std::string("600"),
                            pf_ProblemInput::toString(reply.source),
                            reply.declared && resourceReplyReader != "none" ? resourceReplyReader : replyReader);
                    }
                }
                else if (reply.declared)
                {
                    add(node.id, s->first, serviceId, "replyTimeoutSeconds", std::to_string(reply.value),
                        pf_ProblemInput::toString(reply.source), "none");
                }

                if (master)
                {
                    add(node.id, s->first, serviceId, "readinessSeconds",
                        ready.declared ? std::to_string(ready.value)
                                       : std::string(pf_ConfigDetail::find("pf.hosting.ready_timeout_s")->defaultValue),
                        pf_ProblemInput::toString(ready.source), node.id);
                }
                else if (ready.declared)
                {
                    add(node.id, s->first, serviceId, "readinessSeconds", std::to_string(ready.value),
                        pf_ProblemInput::toString(ready.source), "none");
                }

                const bool mid = master && node.role == pf_ProblemNodeRole::Mid;
                if (mid)
                {
                    std::string value = std::to_string(inner.value);
                    if (!inner.declared)
                    {
                        const std::string& policy = problem.execution.innerSolvePolicy;
                        value = policy == "bounded_iterations"
                            ? std::to_string(problem.execution.innerIterationBound)
                            : policy == "single_iteration" ? std::string("1") : std::string("none");
                        value += "(" + policy + ")";
                    }
                    add(node.id, s->first, serviceId, "innerIterationBound", value,
                        pf_ProblemInput::toString(inner.source), node.id);
                }
                else if (inner.declared)
                {
                    add(node.id, s->first, serviceId, "innerIterationBound", std::to_string(inner.value),
                        pf_ProblemInput::toString(inner.source), "none");
                }

                // A master's pricing-call ceiling, where one resolves, read by
                // the master when it adopts its module (every master owns one);
                // declared on a binding that is no master, it bounds nothing.
                const pf_ResolvedLimit& ceiling = limits.pricingCallCeiling;
                if (ceiling.declared)
                {
                    add(node.id, s->first, serviceId, "pricingCallCeiling", std::to_string(ceiling.value),
                        pf_ProblemInput::toString(ceiling.source), master ? node.id : std::string("none"));
                }

                // The two time limits, printed only where declared.
                const pf_ResolvedLimit& engine = limits.engineTimeLimitSeconds;
                if (engine.declared)
                {
                    add(node.id, s->first, serviceId, "engineTimeLimitSeconds", std::to_string(engine.value),
                        pf_ProblemInput::toString(engine.source), leafEngineReads ? node.id : std::string("none"));
                }
                const pf_ResolvedLimit& innerTime = limits.innerTimeLimitSeconds;
                if (innerTime.declared)
                {
                    add(node.id, s->first, serviceId, "innerTimeLimitSeconds", std::to_string(innerTime.value),
                        pf_ProblemInput::toString(innerTime.source), midInnerReads ? node.id : std::string("none"));
                }
                else if (midInnerReads && problem.execution.timeLimitSeconds > 0.0)
                {
                    // A Dantzig-Wolfe mid that
                    // declares no inner limit is still capped by the
                    // document's (less its campaign's elapsed time at run
                    // time); a document declaring none prints no row.
                    std::ostringstream documentLimit;
                    documentLimit << problem.execution.timeLimitSeconds;
                    add(node.id, s->first, serviceId, "innerTimeLimitSeconds", documentLimit.str(), "document",
                        node.id);
                }
            }
        }
    }

    std::vector<std::string> table;
    table.push_back(
        "PF_LIMITS_TABLE rows=" + std::to_string(rows.size()) +
        " order=instance>binding>model>environment|document"
        " (an environment row shows the default of last resort -- PF_SUBPROB_REPLY_TIMEOUT_SECONDS 600,"
        " the key pf.hosting.ready_timeout_s 1200 -- and the waiting service's own setting rules where set;"
        " every wait is still bounded by the results window less its margin)");
    table.insert(table.end(), rows.begin(), rows.end());
    return table;
}

//---------------------------------------------------------------------------
//  THE MONOLITH.
//
//  Everything the assembly rules need is already in hand here, and nothing is
//  re-derived: `plan` is the runtime's own staging and `problem` carries the
//  boundaries' coupling declarations.  This function is the seam between the
//  two and holds no rule of its own -- pf_MonolithAssembler.h states all of
//  them, each with the oracle that decided it.
//---------------------------------------------------------------------------
bool writeMonolith(
    const pf_StagingPlan::pf_StagingPlanResult& plan,
    const pf_ProblemDefinition&                 problem,
    const std::string&                          outPath,
    pf_ProblemInput_Report&                     report,
    double                                      rootEpigraphWeight,
    std::string&                                ioError)
{
    ioError.clear();

    const pf_MonolithAssembler::Result assembled =
        pf_MonolithAssembler::assemble(plan.units, problem, rootEpigraphWeight);

    if (!assembled.ok)
    {
        for (std::size_t i = 0; i < assembled.refusals.size(); ++i)
        {
            report.error(assembled.refusals[i].pointer,
                         assembled.refusals[i].code,
                         assembled.refusals[i].message);
        }
        return false;
    }

    return pf_MonolithAssembler::write(assembled, outPath, ioError);
}

} // namespace pf_DeepCheck
