//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_MonolithAssembler.cpp -- see pf_MonolithAssembler.h for the rules and
//  the measurements that decided them.
//

#include "pf_MonolithAssembler.h"

#include <cstdlib>
#include <limits>
#include <algorithm>
#include <cstddef>
#include <fstream>
#include <set>
#include <sstream>

namespace
{

const char* const kUnsupportedShape = "monolith.unsupported_shape";

//---------------------------------------------------------------------------
//  Lexing.  Every scanner below is STRING-AWARE for one measured reason: the
//  tree's own models carry `comment "#"` inside a read option (pf003m's
//  choices.data reads, golden 9's cycles reads), so a scanner that treated
//  every '#' as the start of a comment would truncate the statement.
//---------------------------------------------------------------------------
bool isIdentStart(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}

bool isIdentChar(char c)
{
    return isIdentStart(c) || (c >= '0' && c <= '9');
}

bool isSpace(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

/// The kinds the assembly rules distinguish.  Everything else is carried
/// through unchanged, because a statement the assembler does not understand is
/// still the author's and dropping it would change the problem.
enum class Kind
{
    Set      = 0,
    Param    = 1,
    Var      = 2,
    Def      = 3,
    Objective= 4,
    Subto    = 5,
    Other    = 6
};

struct Parsed
{
    Kind        kind = Kind::Other;
    std::string name;
    /// Where `name` sits in the statement, so a rename is a splice rather than
    /// a second search.
    std::size_t namePos = std::string::npos;
    /// Objective only: everything after the ':'.
    std::string expression;
    /// Objective only: the keyword as authored, `minimize` or `maximize`.
    std::string keyword;
};

bool isDeclaration(Kind kind)
{
    return kind == Kind::Set || kind == Kind::Param || kind == Kind::Var ||
           kind == Kind::Def;
}

Parsed parseStatement(const std::string& stmt)
{
    Parsed out;

    std::size_t i = 0;
    while (i < stmt.size() && isSpace(stmt[i])) ++i;
    const std::size_t wordStart = i;
    while (i < stmt.size() && isIdentChar(stmt[i])) ++i;
    const std::string word = stmt.substr(wordStart, i - wordStart);

    if (word == "set")            out.kind = Kind::Set;
    else if (word == "param")     out.kind = Kind::Param;
    else if (word == "var")       out.kind = Kind::Var;
    else if (word == "defnumb" || word == "defstrg" ||
             word == "defset"  || word == "defbool") out.kind = Kind::Def;
    else if (word == "minimize" || word == "maximize") out.kind = Kind::Objective;
    else if (word == "subto")     out.kind = Kind::Subto;
    else                          return out;   // Other, and name stays empty

    while (i < stmt.size() && isSpace(stmt[i])) ++i;
    const std::size_t nameStart = i;
    while (i < stmt.size() && isIdentChar(stmt[i])) ++i;
    if (i == nameStart)
    {
        out.kind = Kind::Other;
        return out;
    }
    out.name    = stmt.substr(nameStart, i - nameStart);
    out.namePos = nameStart;

    if (out.kind == Kind::Objective)
    {
        const std::size_t colon = stmt.find(':', i);
        if (colon == std::string::npos)
        {
            out.kind = Kind::Other;
            out.name.clear();
            out.namePos = std::string::npos;
            return out;
        }
        out.expression = stmt.substr(colon + 1);
        out.keyword    = word;
    }
    return out;
}

/// Whether `text` uses `name` as an identifier TOKEN (not as a substring, and
/// not inside a string literal).
bool mentionsIdentifier(const std::string& text, const std::string& name)
{
    if (name.empty()) return false;

    bool inString = false;
    for (std::size_t i = 0; i < text.size(); )
    {
        const char c = text[i];
        if (inString)
        {
            if (c == '"') inString = false;
            ++i;
            continue;
        }
        if (c == '"') { inString = true; ++i; continue; }
        if (isIdentStart(c))
        {
            const std::size_t start = i;
            while (i < text.size() && isIdentChar(text[i])) ++i;
            if (text.compare(start, i - start, name) == 0) return true;
            continue;
        }
        ++i;
    }
    return false;
}

std::string trimmed(const std::string& text)
{
    std::size_t b = 0;
    while (b < text.size() && isSpace(text[b])) ++b;
    std::size_t e = text.size();
    while (e > b && isSpace(text[e - 1])) --e;
    return text.substr(b, e - b);
}

/// Whether an authored master row is an epigraph FLOOR --
/// `<symbol> >= <rhs>` or `<rhs> <= <symbol>`, the symbol alone on its side and
/// absent from the other.  The loop keeps its epigraph at theta >= Q(y) beside
/// such a row, so the row is theta >= max(floor, Q(y)) and says nothing about
/// the recourse Q(y) itself; a monolith that paid Q(y) and also demanded
/// Q(y) >= floor would be a different problem.  A floor is dropped;
/// every other row that mentions the symbol is translated.
bool isEpigraphFloor(const std::string& stmt, const std::string& symbol)
{
    const std::size_t colon = stmt.find(':');
    if (colon == std::string::npos) return false;
    const std::string body = trimmed(stmt.substr(colon + 1));

    const std::size_t ge = body.find(">=");
    const std::size_t le = body.find("<=");
    if (body.find("==") != std::string::npos) return false;
    if (ge != std::string::npos && le == std::string::npos &&
        body.find(">=", ge + 2) == std::string::npos)
    {
        return trimmed(body.substr(0, ge)) == symbol &&
               !mentionsIdentifier(body.substr(ge + 2), symbol);
    }
    if (le != std::string::npos && ge == std::string::npos &&
        body.find("<=", le + 2) == std::string::npos)
    {
        return trimmed(body.substr(le + 2)) == symbol &&
               !mentionsIdentifier(body.substr(0, le), symbol);
    }
    return false;
}

//---------------------------------------------------------------------------
// THE DOMAIN A VARIABLE DECLARATION STATES, as two declarations of one column
// are compared by: integer or not (`binary` is integer over [0, 1]), and the
// text of its bounds with insignificant whitespace ignored for comparison.
// Bound expressions retain their authored text. An omitted bound is Zimpl's
// own: 0 below, none above.
//---------------------------------------------------------------------------
struct VarDomain
{
    bool        integer = false;
    std::string lower = "0";
    std::string upper = "infinity";
};

std::string withoutBlanks(const std::string& text)
{
    std::string pf_out;
    bool pf_inString = false;
    bool pf_escaped = false;
    bool pf_hadSpace = false;
    for (const char pf_char : text)
    {
        if (pf_inString)
        {
            pf_out += pf_char;
            if (pf_escaped) pf_escaped = false;
            else if (pf_char == '\\') pf_escaped = true;
            else if (pf_char == '"') pf_inString = false;
            continue;
        }
        if (isSpace(pf_char)) { pf_hadSpace = true; continue; }
        if (pf_hadSpace && !pf_out.empty() && isIdentChar(pf_out.back()) && isIdentChar(pf_char))
            pf_out += ' ';
        pf_hadSpace = false;
        pf_out += pf_char;
        if (pf_char == '"') pf_inString = true;
    }
    return pf_out;
}

/// The bound a declaration writes after `op` (">=" or "<="): the text up to the next bound, `priority`,
/// `startval` or the statement's end. Empty when the declaration writes none.
std::string boundAfter(const std::string& rest, const char* op)
{
    std::size_t pf_begin = std::string::npos;
    int pf_depth = 0;
    int pf_conditionDepth = 0;
    bool pf_inString = false;
    bool pf_escaped = false;
    for (std::size_t pf_i = 0; pf_i < rest.size(); )
    {
        const char pf_char = rest[pf_i];
        if (pf_inString)
        {
            if (pf_escaped) pf_escaped = false;
            else if (pf_char == '\\') pf_escaped = true;
            else if (pf_char == '"') pf_inString = false;
            ++pf_i;
            continue;
        }
        if (pf_char == '"') { pf_inString = true; ++pf_i; continue; }
        if (pf_char == '(' || pf_char == '[' || pf_char == '{') { ++pf_depth; ++pf_i; continue; }
        if (pf_char == ')' || pf_char == ']' || pf_char == '}') { --pf_depth; ++pf_i; continue; }
        if (isIdentStart(pf_char))
        {
            const std::size_t pf_start = pf_i;
            while (pf_i < rest.size() && isIdentChar(rest[pf_i])) ++pf_i;
            if (pf_depth != 0) continue;
            const std::string pf_word = rest.substr(pf_start, pf_i - pf_start);
            if (pf_word == "if" || pf_word == "vif") { ++pf_conditionDepth; continue; }
            if (pf_word == "end" && pf_conditionDepth > 0) { --pf_conditionDepth; continue; }
            if (pf_conditionDepth == 0 && (pf_word == "priority" || pf_word == "startval"))
                return pf_begin == std::string::npos ? std::string()
                    : trimmed(rest.substr(pf_begin, pf_start - pf_begin));
            continue;
        }
        if (pf_depth == 0 && pf_conditionDepth == 0
            && (rest.compare(pf_i, 2, ">=") == 0 || rest.compare(pf_i, 2, "<=") == 0))
        {
            if (pf_begin != std::string::npos) return trimmed(rest.substr(pf_begin, pf_i - pf_begin));
            if (rest.compare(pf_i, 2, op) == 0) pf_begin = pf_i + 2;
            pf_i += 2;
            continue;
        }
        ++pf_i;
    }
    return pf_begin == std::string::npos ? std::string() : trimmed(rest.substr(pf_begin));
}

VarDomain domainOfDeclaration(const std::string& stmt, const Parsed& parsed)
{
    VarDomain domain;
    if (parsed.namePos == std::string::npos) return domain;
    std::size_t i = parsed.namePos + parsed.name.size();
    while (i < stmt.size() && isSpace(stmt[i])) ++i;
    if (i < stmt.size() && stmt[i] == '[')            // the index, skipped
    {
        int pf_depth = 0;
        bool pf_inString = false;
        bool pf_escaped = false;
        for (; i < stmt.size(); ++i)
        {
            if (pf_inString)
            {
                if (pf_escaped) pf_escaped = false;
                else if (stmt[i] == '\\') pf_escaped = true;
                else if (stmt[i] == '"') pf_inString = false;
                continue;
            }
            if (stmt[i] == '"') pf_inString = true;
            else if (stmt[i] == '[') ++pf_depth;
            else if (stmt[i] == ']' && --pf_depth == 0) { ++i; break; }
        }
    }
    const std::string rest = (i < stmt.size()) ? stmt.substr(i) : std::string();
    if (mentionsIdentifier(rest, "binary"))
    {
        domain.integer = true;
        domain.upper = "1";
    }
    else if (mentionsIdentifier(rest, "integer"))
    {
        domain.integer = true;
    }
    const std::string lower = boundAfter(rest, ">=");
    const std::string upper = boundAfter(rest, "<=");
    if (!lower.empty()) domain.lower = lower;
    if (!upper.empty()) domain.upper = upper;
    return domain;
}

/// A bound's text as a number: a plain numeral, or (-)infinity. False for anything else (an expression).
bool boundAsNumber(const std::string& text, double& value)
{
    if (text == "infinity" || text == "+infinity") { value = std::numeric_limits<double>::infinity(); return true; }
    if (text == "-infinity") { value = -std::numeric_limits<double>::infinity(); return true; }
    if (text.empty()) return false;
    char* end = 0;
    value = std::strtod(text.c_str(), &end);
    return end != 0 && *end == '\0';
}

/// Does `mine` allow LESS than `kept`? It does where it is integer and the kept one is not, or where a bound
/// of its own lies inside the kept one's. Two bounds that are not both plain numbers are compared as text:
/// where they differ, which lies inside the other is not known, and that counts as less.
bool domainAllowsLess(const VarDomain& mine, const VarDomain& kept)
{
    if (mine.integer && !kept.integer) return true;
    const std::string pf_mineLower = withoutBlanks(mine.lower);
    const std::string pf_keptLower = withoutBlanks(kept.lower);
    const std::string pf_mineUpper = withoutBlanks(mine.upper);
    const std::string pf_keptUpper = withoutBlanks(kept.upper);
    double a = 0.0, b = 0.0;
    if (boundAsNumber(pf_mineLower, a) && boundAsNumber(pf_keptLower, b)) { if (a > b) return true; }
    else if (pf_mineLower != pf_keptLower) return true;
    if (boundAsNumber(pf_mineUpper, a) && boundAsNumber(pf_keptUpper, b)) { if (a < b) return true; }
    else if (pf_mineUpper != pf_keptUpper) return true;
    return false;
}

std::string domainText(const VarDomain& domain)
{
    return std::string(domain.integer ? "integer" : "real") + " >= " + domain.lower + " <= " + domain.upper;
}

std::string toText(unsigned long long value)
{
    std::ostringstream out;
    out << value;
    return out.str();
}

//---------------------------------------------------------------------------
//  The document view the assembly needs, derived once.
//---------------------------------------------------------------------------
struct BoundaryView
{
    std::string id;
    std::string parentNodeId;
    std::string childNodeId;
    bool        resourceDirected = false;
    /// childSymbol -> parentSymbol, the epigraph entry excluded.
    std::vector<std::pair<std::string, std::string> > couplings;
    /// The epigraph column's PARENT-side spelling, empty when not declared.
    std::string epigraphSymbol;
};

struct DocumentView
{
    /// Master service id -> node id.  A mid's two halves share one id, so the
    /// master role is what this map is keyed on.
    std::map<unsigned long long, std::string> masterNodeByService;
    /// Node id -> the resource-subproblem service id it is hosted by.
    std::map<std::string, unsigned long long> resourceServiceByNode;
    /// Parent node id -> its resource boundaries, in document order.
    std::map<std::string, std::vector<BoundaryView> > resourceBoundaries;
    /// Node id -> every parentSymbol it publishes downward.
    std::map<std::string, std::set<std::string> > publishedSymbols;
};

DocumentView viewOf(const pf_ProblemDefinition& problem)
{
    DocumentView view;

    for (std::map<std::string, pf_ProblemNodeSpec>::const_iterator n =
             problem.nodes.begin(); n != problem.nodes.end(); ++n)
    {
        for (std::map<pf_ServiceRole, pf_ProblemServiceBindingSpec>::const_iterator s =
                 n->second.services.begin(); s != n->second.services.end(); ++s)
        {
            const pf_PlacementSpec& placement = s->second.placement;
            if (placement.mode != pf_PlacementSpec::Mode::Explicit) continue;
            if (placement.explicitServiceIds.empty()) continue;
            const unsigned long long id = placement.explicitServiceIds.front();

            if (s->first == pf_ServiceRole::PriceMaster ||
                s->first == pf_ServiceRole::ResourceMaster)
            {
                view.masterNodeByService[id] = n->first;
            }
            else if (s->first == pf_ServiceRole::ResourceSubproblem)
            {
                view.resourceServiceByNode[n->first] = id;
            }
        }
    }

    for (std::map<std::string, pf_ProblemBoundarySpec>::const_iterator b =
             problem.boundaries.begin(); b != problem.boundaries.end(); ++b)
    {
        const pf_ProblemBoundarySpec& spec = b->second;

        BoundaryView bv;
        bv.id               = spec.id.empty() ? b->first : spec.id;
        bv.parentNodeId     = spec.parentNodeId;
        bv.childNodeId      = spec.childNodeId;
        bv.resourceDirected =
            (spec.paradigm == pf_DecompositionParadigm::ResourceDirected);

        for (std::size_t d = 0; d < spec.couplingDeclarations.size(); ++d)
        {
            const pf_CouplingDeclaration& decl = spec.couplingDeclarations[d];
            if (!decl.parentSymbol.empty())
            {
                view.publishedSymbols[spec.parentNodeId].insert(decl.parentSymbol);
            }
            if (decl.couplingKey == "epigraph")
            {
                bv.epigraphSymbol =
                    decl.parentSymbol.empty() ? std::string("pf_theta") : decl.parentSymbol;
                continue;
            }
            if (!decl.childSymbol.empty() && !decl.parentSymbol.empty())
            {
                bv.couplings.push_back(
                    std::make_pair(decl.childSymbol, decl.parentSymbol));
            }
        }

        if (bv.resourceDirected)
        {
            // THE EPIGRAPH IS THE MASTER'S EVEN WHEN THE BOUNDARY IS SILENT.
            // pf_BendersMaster::setup locates pf_theta in the model and the
            // side declaration is the alternate route, not the only one
            // (benders_binding.md s2); Pf_004b.zpl exists partly to prove that
            // precedence.  So an absent declaration means the default name.
            if (bv.epigraphSymbol.empty()) bv.epigraphSymbol = "pf_theta";
            view.resourceBoundaries[spec.parentNodeId].push_back(bv);
        }
    }
    return view;
}

} // namespace


namespace pf_MonolithAssembler
{

//---------------------------------------------------------------------------
std::vector<std::string> splitStatements(const std::string& source)
{
    std::vector<std::string> out;
    std::string              buffer;
    bool                     inString = false;

    for (std::size_t i = 0; i < source.size(); )
    {
        const char c = source[i];
        if (inString)
        {
            buffer.push_back(c);
            if (c == '"') inString = false;
            ++i;
            continue;
        }
        if (c == '"') { inString = true; buffer.push_back(c); ++i; continue; }
        if (c == '#')
        {
            const std::size_t eol = source.find('\n', i);
            if (eol == std::string::npos) break;
            i = eol;
            continue;
        }
        if (c == ';')
        {
            const std::string statement = trimmed(buffer);
            if (!statement.empty()) out.push_back(statement);
            buffer.clear();
            ++i;
            continue;
        }
        buffer.push_back(c);
        ++i;
    }
    const std::string tail = trimmed(buffer);
    if (!tail.empty()) out.push_back(tail);
    return out;
}

//---------------------------------------------------------------------------
std::string rewriteIdentifiers(
    const std::string&                        text,
    const std::map<std::string, std::string>& renames)
{
    if (renames.empty()) return text;

    std::string out;
    out.reserve(text.size());
    bool inString = false;

    for (std::size_t i = 0; i < text.size(); )
    {
        const char c = text[i];
        if (inString)
        {
            out.push_back(c);
            if (c == '"') inString = false;
            ++i;
            continue;
        }
        if (c == '"') { inString = true; out.push_back(c); ++i; continue; }
        if (isIdentStart(c))
        {
            const std::size_t start = i;
            while (i < text.size() && isIdentChar(text[i])) ++i;
            const std::string token = text.substr(start, i - start);
            const std::map<std::string, std::string>::const_iterator hit =
                renames.find(token);
            out += (hit == renames.end()) ? token : hit->second;
            continue;
        }
        out.push_back(c);
        ++i;
    }
    return out;
}

//---------------------------------------------------------------------------
std::string inlineIncludes(
    const std::string&                           text,
    const std::vector<pf_StagingPlan::UnitFile>& files,
    std::vector<std::string>&                    unresolved)
{
    std::set<std::string> seen;
    std::string           work = text;

    // Each include consumes a semicolon; each file contributes its bytes once.
    // Counting all semicolons bounds expansion even with several includes on a line.
    std::size_t pf_expansionLimit = 1U +
        static_cast<std::size_t>(std::count(text.begin(), text.end(), ';'));
    for (const auto& pf_file : files)
    {
        pf_expansionLimit += static_cast<std::size_t>(
            std::count(pf_file.bytes.begin(), pf_file.bytes.end(), ';'));
    }
    for (std::size_t pf_expansion = 0U; pf_expansion < pf_expansionLimit; ++pf_expansion)
    {
        std::string out;
        bool        replaced = false;
        std::size_t at       = 0;

        while (at <= work.size())
        {
            std::size_t eol = work.find('\n', at);
            const bool  last = (eol == std::string::npos);
            if (last) eol = work.size();
            const std::string line = work.substr(at, eol - at);

            std::string name;
            std::string pf_trailingText;
            {
                std::size_t i = 0;
                while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
                if (line.compare(i, 7, "include") == 0)
                {
                    i += 7;
                    while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
                    if (i < line.size() && line[i] == '"')
                    {
                        const std::size_t nameStart = i + 1;
                        const std::size_t nameEnd   = line.find('"', nameStart);
                        if (nameEnd != std::string::npos)
                        {
                            std::size_t j = nameEnd + 1;
                            while (j < line.size() && (line[j] == ' ' || line[j] == '\t')) ++j;
                            if (j < line.size() && line[j] == ';')
                            {
                                name = line.substr(nameStart, nameEnd - nameStart);
                                pf_trailingText = line.substr(j + 1);
                            }
                        }
                    }
                }
            }

            if (name.empty())
            {
                out += line;
            }
            else if (seen.count(name) != 0)
            {
                out += pf_trailingText;
                replaced = true;
            }
            else
            {
                const pf_StagingPlan::UnitFile* file = 0;
                for (std::size_t f = 0; f < files.size(); ++f)
                {
                    if (files[f].logicalName == name) { file = &files[f]; break; }
                }
                if (file == 0)
                {
                    unresolved.push_back(name);
                    out += line;
                }
                else
                {
                    seen.insert(name);
                    out += file->bytes;
                    out.push_back('\n');
                    out += pf_trailingText;
                    replaced = true;
                }
            }

            if (last) break;
            out.push_back('\n');
            at = eol + 1;
        }

        work = out;
        if (!replaced) break;
    }
    return work;
}

//---------------------------------------------------------------------------
//  The assembly.
//---------------------------------------------------------------------------
namespace
{

/// One unit as the assembly consumes it.
struct Emission
{
    const pf_StagingPlan::pf_StagingUnit* unit = 0;
    std::string nodeId;
    std::string prefix;            ///< "" for the root, "s<serviceId>_" otherwise
    /// The service that emitted this unit's PARENT: the mid's parent master,
    /// a resource child's own master, 0 for the root.  ancestorSpelling walks up from
    /// here to find the ancestor that declared an interface column.
    unsigned long long parentServiceId = 0ULL;
    bool        objectiveLive = false;
    /// The weight this unit's objective enters at.  A root's Benders
    /// child carries the root's authored c_theta; every other unit 1.0.
    double      objectiveWeight = 1.0;
    std::string epigraphSymbol;    ///< "" when this unit has none
    /// A resource child, whose objective expression is what its
    /// master's epigraph symbol stands for in an authored row.
    bool        recourseChild = false;
    std::set<std::string>              protectedNames;
    std::map<std::string, std::string> presetRenames;  ///< child -> parent
};

/// The running state of one assembly.
struct State
{
    /// name -> (owning service id, kind) of every declaration already emitted.
    /// The key is the EMITTED name, which is what the duplicate-declaration
    /// drop needs and what a row of the assembled text actually mentions.
    std::map<std::string, std::pair<unsigned long long, Kind> > declared;
    /// EMITTED var name -> the domain its kept declaration states: what a later declaration of the same column
    /// is held against before it is dropped.
    std::map<std::string, VarDomain> declaredDomain;

    /// AUTHORED var name -> the units that declared it, in emission
    /// order, each paired with the spelling it is EMITTED under.  `declared`
    /// alone cannot answer the interface question one level below the root:
    /// it is filled from the REWRITTEN statements, so a mid's columns are
    /// recorded as `s1048_P1` while the level under it asks about `P1`.
    std::map<std::string,
             std::vector<std::pair<unsigned long long, std::string> > > declaredAuthored;
    std::set<std::string>    rowNames;
    std::vector<File>        dataFiles;
    std::vector<std::string> body;
    std::vector<std::string> objectiveTerms;
    /// The ROOT's objective keyword as authored.  The
    /// monolith is the document as written, so a maximize root assembles into
    /// a maximize monolith; whether the product may run one is not decided here.
    std::string              sense;
    /// Per master: its authored rows that mention the
    /// epigraph symbol, held until its resource children are emitted, and
    /// those children's objective expressions as emitted (renamed, unweighted).
    std::vector<std::string> pendingEpigraphRows;
    std::vector<std::string> recourseExpressions;
    std::vector<std::string> notes;
};

File* findData(std::vector<File>& files, const std::string& name)
{
    for (std::size_t i = 0; i < files.size(); ++i)
    {
        if (files[i].name == name) return &files[i];
    }
    return 0;
}

/// Replace every occurrence of the QUOTED literal `"old"` with `"new"`.
std::string retargetRead(const std::string& text,
                         const std::string& oldName,
                         const std::string& newName)
{
    const std::string from = "\"" + oldName + "\"";
    const std::string to   = "\"" + newName + "\"";
    std::string out = text;
    std::size_t at = 0;
    while ((at = out.find(from, at)) != std::string::npos)
    {
        out.replace(at, from.size(), to);
        at += to.size();
    }
    return out;
}

} // namespace

Result assemble(
    const std::vector<pf_StagingPlan::pf_StagingUnit>& units,
    const pf_ProblemDefinition&                        problem,
    double                                             rootEpigraphWeight)
{
    Result result;

    //-----------------------------------------------------------------------
    // THE BINDING GATE, FIRST AND BEFORE ANY TEXT IS READ.  A binding the
    // assembler has no rule for is refused with the boundary's own pointer;
    // nothing is approximated and no partial monolith is produced.
    //-----------------------------------------------------------------------
    for (std::map<std::string, pf_ProblemBoundarySpec>::const_iterator b =
             problem.boundaries.begin(); b != problem.boundaries.end(); ++b)
    {
        const pf_ProblemBoundarySpec& spec = b->second;
        const bool supported =
            (spec.paradigm == pf_DecompositionParadigm::PriceDirected &&
             spec.binding  == pf_DecompositionBinding::DantzigWolfe) ||
            (spec.paradigm == pf_DecompositionParadigm::ResourceDirected &&
             spec.binding  == pf_DecompositionBinding::Benders);
        if (supported) continue;

        Refusal refusal;
        refusal.code    = kUnsupportedShape;
        refusal.pointer = "/topology/boundaries/" +
                          pf_Json::escapePointerToken(spec.id.empty() ? b->first : spec.id) +
                          "/binding";
        refusal.message =
            "the monolith assembler has no assembly rule for binding '" +
            std::string(pf_ProblemInput::toString(spec.binding)) +
            "': the master's staged model is not the problem that binding solves,"
            " so no single Zimpl model can be claimed equivalent to it. Only"
            " price_directed/dantzig_wolfe and resource_directed/benders are"
            " assembled";
        result.refusals.push_back(refusal);
    }
    if (!result.refusals.empty()) return result;

    //-----------------------------------------------------------------------
    // ONE DOWNWARD COUPLING NAME IN TWO BRANCHES. A symbol a node couples downward
    // keeps the spelling its author wrote, so that the node and its child agree on
    // it. Two nodes on one line of descent that write the same name mean the same
    // column; two that are NOT -- sibling masters, each with a column of its own it
    // happens to call the same -- would be given one column, and an equality nobody
    // wrote. The epigraph is not a column of the monolith and is not counted.
    //-----------------------------------------------------------------------
    {
        std::map<std::string, std::string> parentNodeOf;
        std::map<std::string, std::set<std::string> > nodesCouplingDownward;
        for (std::map<std::string, pf_ProblemBoundarySpec>::const_iterator b =
                 problem.boundaries.begin(); b != problem.boundaries.end(); ++b)
        {
            const pf_ProblemBoundarySpec& spec = b->second;
            parentNodeOf[spec.childNodeId] = spec.parentNodeId;
            for (std::size_t d = 0; d < spec.couplingDeclarations.size(); ++d)
            {
                const pf_CouplingDeclaration& decl = spec.couplingDeclarations[d];
                if (decl.couplingKey == "epigraph" || decl.parentSymbol.empty()) continue;
                nodesCouplingDownward[decl.parentSymbol].insert(spec.parentNodeId);
            }
        }
        const auto descendsFrom = [&parentNodeOf](const std::string& node, const std::string& ancestor) -> bool
        {
            std::set<std::string> walked;
            std::string at = node;
            while (walked.insert(at).second)
            {
                const std::map<std::string, std::string>::const_iterator up = parentNodeOf.find(at);
                if (up == parentNodeOf.end()) return false;
                if (up->second == ancestor) return true;
                at = up->second;
            }
            return false;
        };
        for (std::map<std::string, std::set<std::string> >::const_iterator s = nodesCouplingDownward.begin();
             s != nodesCouplingDownward.end() && result.refusals.empty(); ++s)
        {
            for (std::set<std::string>::const_iterator first = s->second.begin(); first != s->second.end(); ++first)
            {
                std::set<std::string>::const_iterator second = first;
                for (++second; second != s->second.end(); ++second)
                {
                    if (descendsFrom(*first, *second) || descendsFrom(*second, *first)) continue;
                    Refusal refusal;
                    refusal.code    = kUnsupportedShape;
                    refusal.pointer = "/topology/boundaries";
                    refusal.message =
                        "the coupling symbol '" + s->first + "' is declared downward by node '" + *first +
                        "' and by node '" + *second + "', which are not on one line of descent: the monolith"
                        " spells a coupling symbol as its author wrote it, so the two nodes' columns would"
                        " be one column. Give each its own name";
                    result.refusals.push_back(refusal);
                    break;
                }
                if (!result.refusals.empty()) break;
            }
        }
        if (!result.refusals.empty()) return result;
    }

    const DocumentView view = viewOf(problem);

    //-----------------------------------------------------------------------
    // The order.  Root master first, then every mid master shallowest first,
    // and each master immediately followed by its own resource children --
    // which is declaration order for Zimpl and ancestor-before-descendant for
    // the interface-column rule.
    //-----------------------------------------------------------------------
    std::vector<const pf_StagingPlan::pf_StagingUnit*> masters;
    const pf_StagingPlan::pf_StagingUnit*              root = 0;
    std::map<unsigned long long, const pf_StagingPlan::pf_StagingUnit*> resourceUnits;

    for (std::size_t u = 0; u < units.size(); ++u)
    {
        const pf_StagingPlan::pf_StagingUnit& unit = units[u];
        if (unit.role == pf_StagingPlan::NodeRole::RootMaster)
        {
            if (root != 0)
            {
                Refusal refusal;
                refusal.code    = kUnsupportedShape;
                refusal.pointer = "/topology/rootNodeId";
                refusal.message =
                    "the staging plan has more than one root master; a monolith"
                    " has one objective and one root";
                result.refusals.push_back(refusal);
                return result;
            }
            root = &unit;
        }
        else if (unit.role == pf_StagingPlan::NodeRole::MidMasterHalf)
        {
            masters.push_back(&unit);
        }
        else if (unit.role == pf_StagingPlan::NodeRole::ResourceLeaf)
        {
            resourceUnits[unit.serviceId] = &unit;
        }
    }
    if (root == 0)
    {
        Refusal refusal;
        refusal.code    = kUnsupportedShape;
        refusal.pointer = "/topology/rootNodeId";
        refusal.message =
            "the staging plan has no root master, so there is nothing to assemble";
        result.refusals.push_back(refusal);
        return result;
    }

    // Plan order is masters DEEPEST first (pf_StagingPlan.h); the assembly
    // needs the opposite, and `level` is what states it.
    std::stable_sort(masters.begin(), masters.end(),
                     [](const pf_StagingPlan::pf_StagingUnit* a,
                        const pf_StagingPlan::pf_StagingUnit* b)
                     { return a->level < b->level; });

    std::vector<const pf_StagingPlan::pf_StagingUnit*> ordered;
    ordered.push_back(root);
    ordered.insert(ordered.end(), masters.begin(), masters.end());

    // The master chain, by service id, so the interface exemption can walk
    // from a unit's parent up to the root.  Only MASTERS appear: a resource
    // child names its own master as its parent at the emission site.
    std::map<unsigned long long, unsigned long long> parentOfMaster;
    for (std::size_t i = 0; i < ordered.size(); ++i)
    {
        parentOfMaster[ordered[i]->serviceId] = ordered[i]->parentRmpServiceId;
    }

    State state;
    std::set<unsigned long long> resourceUnitsEmitted;

    //-----------------------------------------------------------------------
    // THE INTERFACE EXEMPTION, RESOLVED AGAINST THE DECLARING
    // ANCESTOR.  A child's interface columns are the parent's columns under
    // the parent's own spelling; every OTHER symbol a non-root unit declares
    // is namespaced.  A lookup of the AUTHORED name in `state.declared`, whose
    // keys are EMITTED names, could only ever hit a symbol the ROOT declared
    // (the root has no prefix). One level under the root that is right by
    // accident; two levels under it the lookup misses, the level-2 interface
    // is re-namespaced into a second unrelated variable, and the two mids come
    // apart -- d4-dwdw-symphony would assemble to 5.0 against a hand oracle of
    // 7.0, d5 to 5.0 against 6.0, d6 to 4.0 against 5.0, always cheaper,
    // because the link is cut.
    //
    // The DIRECT PARENT is preferred and only ANCESTORS are consulted.  The
    // interface contract is between ADJACENT LEVELS, and two unrelated mids in
    // different branches may each author `P1` for their own inner columns:
    // unifying on "any unit that declared the name" would merge them.
    //
    // Returns the ancestor's EMITTED spelling, or "" when no ancestor of this
    // unit declared the authored name -- in which case it is this unit's own
    // symbol and gets the prefix.
    //-----------------------------------------------------------------------
    auto ancestorSpelling = [&](const std::string& authoredName,
                                unsigned long long  fromParent) -> std::string
    {
        const std::map<std::string,
            std::vector<std::pair<unsigned long long, std::string> > >::const_iterator
                hit = state.declaredAuthored.find(authoredName);
        if (hit == state.declaredAuthored.end()) return std::string();

        std::set<unsigned long long> walked;
        unsigned long long anc = fromParent;
        while (anc != 0ULL && walked.insert(anc).second)
        {
            for (std::size_t i = 0; i < hit->second.size(); ++i)
            {
                if (hit->second[i].first == anc) return hit->second[i].second;
            }
            const std::map<unsigned long long, unsigned long long>::const_iterator up =
                parentOfMaster.find(anc);
            anc = (up == parentOfMaster.end()) ? 0ULL : up->second;
        }
        return std::string();
    };

    //-----------------------------------------------------------------------
    // Emit one unit.
    //-----------------------------------------------------------------------
    auto emit = [&](const Emission& em) -> bool
    {
        const pf_StagingPlan::pf_StagingUnit& unit = *em.unit;

        std::vector<std::string> unresolved;
        std::string text = inlineIncludes(unit.entryBytes, unit.dataFiles, unresolved);
        if (!unresolved.empty())
        {
            Refusal refusal;
            refusal.code    = kUnsupportedShape;
            refusal.pointer = em.nodeId.empty()
                ? std::string("/topology/rootNodeId")
                : ("/topology/nodes/" + pf_Json::escapePointerToken(em.nodeId));
            refusal.message =
                "unit " + toText(unit.serviceId) + " includes '" + unresolved.front() +
                "', which its own compile request does not carry, so the whole"
                " model cannot be written into one file";
            result.refusals.push_back(refusal);
            return false;
        }

        // The data files, and the collision rule.  Two units may carry two
        // DIFFERENT files under one name -- pf003m's root and its mid both
        // carry a `subprobs.data`, one holding the root's children and one the
        // mid's -- so the second is written under a namespaced name and this
        // unit's reads are retargeted onto it.
        for (std::size_t d = 0; d < unit.dataFiles.size(); ++d)
        {
            const pf_StagingPlan::UnitFile& file = unit.dataFiles[d];
            const std::size_t dot = file.logicalName.rfind(".zpl");
            if (dot != std::string::npos && dot + 4 == file.logicalName.size())
            {
                continue;                        // a template, already inlined
            }
            File* existing = findData(state.dataFiles, file.logicalName);
            if (existing == 0)
            {
                File added;
                added.name  = file.logicalName;
                added.bytes = file.bytes;
                state.dataFiles.push_back(added);
                continue;
            }
            if (existing->bytes == file.bytes) continue;

            const std::string renamed =
                "s" + toText(unit.serviceId) + "_" + file.logicalName;
            if (findData(state.dataFiles, renamed) == 0)
            {
                File added;
                added.name  = renamed;
                added.bytes = file.bytes;
                state.dataFiles.push_back(added);
            }
            text = retargetRead(text, file.logicalName, renamed);
            state.notes.push_back("data " + file.logicalName + " collides -> " + renamed);
        }

        // The rename map: the coupling renames first, then the namespacing,
        // with the three interface exemptions.
        // The AUTHORED statements, split BEFORE any identifier rewrite.  Both
        // the interface exemption and the declaration ledger need the name the
        // AUTHOR wrote, and `rewriteIdentifiers` neither adds nor removes a
        // statement, so index s of `authored` is index s of the rewritten
        // `statements` below.
        const std::vector<std::string> authored = splitStatements(text);

        std::set<std::string> pf_upwardNames;
        if (unit.role == pf_StagingPlan::NodeRole::MidMasterHalf)
        {
            bool pf_parentFound = false;
            for (const auto* pf_parent : ordered)
            {
                if (pf_parent->serviceId != em.parentServiceId) continue;
                pf_parentFound = true;
                pf_ZimplStaging::declaredVariableNames(
                    pf_ZimplStaging::stubSourceOf(pf_parent->entryBytes), pf_upwardNames);
                std::vector<std::string> pf_unresolved;
                const std::string pf_subHalf = inlineIncludes(
                    unit.midSubHalfSource, pf_parent->dataFiles, pf_unresolved);
                if (!pf_unresolved.empty())
                {
                    Refusal pf_refusal;
                    pf_refusal.code = kUnsupportedShape;
                    pf_refusal.pointer = em.nodeId.empty()
                        ? std::string("/topology/rootNodeId")
                        : ("/topology/nodes/" + pf_Json::escapePointerToken(em.nodeId));
                    pf_refusal.message =
                        "the upward template of mid " + toText(unit.serviceId) + " includes '" +
                        pf_unresolved.front() + "', which its parent's staged files do not carry;"
                        " the shared variable names cannot be determined";
                    result.refusals.push_back(pf_refusal);
                    return false;
                }
                pf_ZimplStaging::declaredVariableNames(pf_subHalf, pf_upwardNames);
                break;
            }
            if (!pf_parentFound)
            {
                Refusal pf_refusal;
                pf_refusal.code = kUnsupportedShape;
                pf_refusal.pointer = em.nodeId.empty()
                    ? std::string("/topology/rootNodeId")
                    : ("/topology/nodes/" + pf_Json::escapePointerToken(em.nodeId));
                pf_refusal.message =
                    "mid " + toText(unit.serviceId) + " has no staged parent master;"
                    " the shared variable names cannot be determined";
                result.refusals.push_back(pf_refusal);
                return false;
            }
            pf_ZimplStaging::declaredVariableNames(unit.midSubHalfSource, pf_upwardNames);
        }

        std::map<std::string, std::string> renames = em.presetRenames;
        if (!em.prefix.empty())
        {
            for (std::size_t s = 0; s < authored.size(); ++s)
            {
                const Parsed parsed = parseStatement(authored[s]);
                if (!isDeclaration(parsed.kind) || parsed.name.empty()) continue;
                if (parsed.kind == Kind::Var &&
                    unit.role == pf_StagingPlan::NodeRole::MidMasterHalf &&
                    pf_upwardNames.count(parsed.name) == 0 &&
                    !ancestorSpelling(parsed.name, em.parentServiceId).empty())
                {
                    Refusal pf_refusal;
                    pf_refusal.code = kUnsupportedShape;
                    pf_refusal.pointer = em.nodeId.empty()
                        ? std::string("/topology/rootNodeId")
                        : ("/topology/nodes/" + pf_Json::escapePointerToken(em.nodeId));
                    pf_refusal.message =
                        "variable '" + parsed.name + "' of mid " + toText(unit.serviceId) +
                        " matches an ancestor declaration but is absent from the staged upward interface;"
                        " the monolith cannot identify these columns as one variable";
                    result.refusals.push_back(pf_refusal);
                    return false;
                }
                if (renames.count(parsed.name) != 0) continue;
                if (em.protectedNames.count(parsed.name) != 0) continue;
                if (parsed.kind == Kind::Var)
                {
                    const std::string emittedByAncestor =
                        ancestorSpelling(parsed.name, em.parentServiceId);
                    if (!emittedByAncestor.empty())
                    {
                        // The upward interface contract.  The child adopts the
                        // ANCESTOR'S EMITTED SPELLING rather than merely keeping
                        // its own, so the duplicate-declaration drop below fires
                        // on it exactly as it fires for a root-declared symbol.
                        // "Leave it unprefixed" is the same thing only when the
                        // ancestor is the root, which is why the defect appears
                        // at depth >= 4 and not before.
                        //
                        // A KNOWN LIMIT: the exemption
                        // unifies on the authored NAME alone, so a mid column
                        // that merely shares a name with an ancestor's adopts
                        // the ancestor's declaration and its own bounds and
                        // integrality are dropped below as a duplicate.  The
                        // seam that would make the name a proven interface is
                        // the builder's interface-closure rule
                        // (pf_ProblemGraph_Builder.cpp); speculative, no RED.
                        if (emittedByAncestor != parsed.name)
                        {
                            renames[parsed.name] = emittedByAncestor;
                        }
                        continue;                // never re-namespaced
                    }
                }
                renames[parsed.name] = em.prefix + parsed.name;
            }
            text = rewriteIdentifiers(text, renames);
        }
        else if (!renames.empty())
        {
            text = rewriteIdentifiers(text, renames);
        }

        const std::vector<std::string> statements = splitStatements(text);
        for (std::size_t s = 0; s < statements.size(); ++s)
        {
            const std::string& stmt   = statements[s];
            const Parsed       parsed = parseStatement(stmt);

            if (parsed.kind == Kind::Objective)
            {
                if (em.recourseChild)
                {
                    // Captured whether or not it is live: a mid's authored
                    // epigraph row needs its children's recourse even though
                    // the mid's objective, and so theirs, is dropped.
                    state.recourseExpressions.push_back(trimmed(parsed.expression));
                }
                if (!em.objectiveLive)
                {
                    state.notes.push_back("dropped objective " + parsed.name +
                                          " of " + toText(unit.serviceId));
                    continue;
                }
                if (em.prefix.empty() && state.sense.empty())
                {
                    state.sense = parsed.keyword;
                }
                std::string expression = parsed.expression;
                if (!em.epigraphSymbol.empty() &&
                    mentionsIdentifier(expression, em.epigraphSymbol))
                {
                    // The epigraph stands for recourse the monolith PAYS FOR
                    // DIRECTLY, so it contributes nothing here.  Substituting
                    // 0 for the symbol keeps the author's expression shape --
                    // and its sign, and its coefficient -- which rewriting the
                    // expression would not.
                    std::map<std::string, std::string> zero;
                    zero[em.epigraphSymbol] = "0";
                    expression = rewriteIdentifiers(expression, zero);
                    state.notes.push_back("epigraph " + em.epigraphSymbol +
                                          " -> 0 in the objective of " +
                                          toText(unit.serviceId));
                }
                std::string term = trimmed(expression);
                if (em.objectiveWeight != 1.0)
                {
                    // The epigraph stands for c_theta times the
                    // recourse, so the recourse is paid for at that weight --
                    // the objective the Benders loop's incumbent is the cost
                    // of.  At 1.0 (every root in the tree) this branch is not
                    // taken and the text is unweighted.
                    std::ostringstream weight;
                    weight.precision(17);
                    weight << em.objectiveWeight;
                    term = weight.str() + " * (" + term + ")";
                    state.notes.push_back("objective of " + toText(unit.serviceId) +
                                          " weighted by the root's c_theta " +
                                          weight.str());
                }
                state.objectiveTerms.push_back(term);
                continue;
            }

            if (parsed.kind == Kind::Subto)
            {
                const bool epigraphRow = !em.epigraphSymbol.empty() &&
                    mentionsIdentifier(stmt, em.epigraphSymbol);
                if (epigraphRow && isEpigraphFloor(stmt, em.epigraphSymbol))
                {
                    state.notes.push_back("dropped epigraph floor row " + parsed.name +
                                          " of " + toText(unit.serviceId));
                    continue;
                }
                const std::string rowName = em.prefix + parsed.name;
                if (state.rowNames.count(rowName) != 0)
                {
                    Refusal refusal;
                    refusal.code    = kUnsupportedShape;
                    refusal.pointer = em.nodeId.empty()
                        ? std::string("/topology/rootNodeId")
                        : ("/topology/nodes/" + pf_Json::escapePointerToken(em.nodeId));
                    refusal.message =
                        "row name '" + rowName + "' is declared twice in the"
                        " assembled model and a monolith cannot name two rows"
                        " the same";
                    result.refusals.push_back(refusal);
                    return false;
                }
                state.rowNames.insert(rowName);
                std::string emitted = stmt;
                emitted.replace(parsed.namePos, parsed.name.size(), rowName);
                if (epigraphRow)
                {
                    // The row is the author's and the loop
                    // enforces it, so it is TRANSLATED, never dropped -- once
                    // the children it speaks about have been emitted.
                    state.pendingEpigraphRows.push_back(trimmed(emitted) + ";");
                    continue;
                }
                state.body.push_back(trimmed(emitted) + ";");
                continue;
            }

            if (isDeclaration(parsed.kind))
            {
                if (parsed.kind == Kind::Var && !em.epigraphSymbol.empty() &&
                    parsed.name == em.epigraphSymbol)
                {
                    // THE EPIGRAPH'S CEILING IS THE AUTHOR'S. The column goes -- the children's cost
                    // stands in its place -- but an upper bound written in its declaration limits that
                    // cost exactly as a row `symbol <= bound` would, so it is kept as that row and
                    // translated with the master's other rows on the epigraph.
                    const VarDomain epigraphDomain = domainOfDeclaration(stmt, parsed);
                    double ceiling = 0.0;
                    const bool unbounded = boundAsNumber(epigraphDomain.upper, ceiling)
                        && ceiling == std::numeric_limits<double>::infinity();
                    if (!unbounded)
                    {
                        const std::string rowName = em.prefix + parsed.name + "_ceiling";
                        if (state.rowNames.count(rowName) != 0)
                        {
                            Refusal refusal;
                            refusal.code    = kUnsupportedShape;
                            refusal.pointer = em.nodeId.empty()
                                ? std::string("/topology/rootNodeId")
                                : ("/topology/nodes/" + pf_Json::escapePointerToken(em.nodeId));
                            refusal.message =
                                "the epigraph column '" + parsed.name + "' is declared with the ceiling " +
                                epigraphDomain.upper + ", which the monolith keeps as the row '" + rowName +
                                "', and a row of that name is already declared";
                            result.refusals.push_back(refusal);
                            return false;
                        }
                        state.rowNames.insert(rowName);
                        state.pendingEpigraphRows.push_back(
                            "subto " + rowName + ": " + parsed.name + " <= " + epigraphDomain.upper + ";");
                        state.notes.push_back("epigraph column " + parsed.name + " of " +
                                              toText(unit.serviceId) + " carries the ceiling " +
                                              epigraphDomain.upper + " -> row " + rowName);
                    }
                    state.notes.push_back("dropped epigraph column " + parsed.name +
                                          " of " + toText(unit.serviceId));
                    continue;
                }
                if (state.declared.count(parsed.name) != 0)
                {
                    const std::string pf_authoredName =
                        (s < authored.size()) ? parseStatement(authored[s]).name : parsed.name;
                    const auto pf_coupling = em.presetRenames.find(pf_authoredName);
                    const bool pf_sharedVariable =
                        parsed.kind == Kind::Var &&
                        state.declared.find(parsed.name)->second.second == Kind::Var &&
                        (ancestorSpelling(pf_authoredName, em.parentServiceId) == parsed.name ||
                         (pf_coupling != em.presetRenames.end() &&
                          pf_coupling->second == parsed.name));
                    if (!pf_sharedVariable)
                    {
                        Refusal pf_refusal;
                        pf_refusal.code = kUnsupportedShape;
                        pf_refusal.pointer = em.nodeId.empty()
                            ? std::string("/topology/rootNodeId")
                            : ("/topology/nodes/" + pf_Json::escapePointerToken(em.nodeId));
                        pf_refusal.message =
                            "identifier '" + parsed.name + "' for service " +
                            toText(unit.serviceId) + " collides with a declaration from service " +
                            toText(state.declared.find(parsed.name)->second.first) +
                            " after namespacing; these declarations do not identify a shared variable";
                        result.refusals.push_back(pf_refusal);
                        return false;
                    }
                    // The interface column, declared once by the level above. Its declaration here
                    // is dropped -- which is right only where it allows no less than the one kept: a
                    // tighter bound or an integer mark this unit alone states is part of the problem,
                    // and one declaration cannot carry both.
                    const std::map<std::string, VarDomain>::const_iterator keptDomain =
                        state.declaredDomain.find(parsed.name);
                    if (parsed.kind == Kind::Var && keptDomain != state.declaredDomain.end())
                    {
                        const VarDomain mine = domainOfDeclaration(stmt, parsed);
                        if (domainAllowsLess(mine, keptDomain->second))
                        {
                            Refusal refusal;
                            refusal.code    = kUnsupportedShape;
                            refusal.pointer = em.nodeId.empty()
                                ? std::string("/topology/rootNodeId")
                                : ("/topology/nodes/" + pf_Json::escapePointerToken(em.nodeId));
                            refusal.message =
                                "variable '" + parsed.name + "' is declared by service " +
                                toText(state.declared[parsed.name].first) + " as '" +
                                domainText(keptDomain->second) + "' and again by service " +
                                toText(unit.serviceId) + " as '" + domainText(mine) + "', which"
                                " allows less: the monolith keeps one declaration of a column two units"
                                " share and cannot keep both domains. Declare the tighter domain where"
                                " the column is first declared, or write the restriction as a row";
                            result.refusals.push_back(refusal);
                            return false;
                        }
                    }
                    state.notes.push_back("dropped duplicate declaration " +
                                          parsed.name + " of " +
                                          toText(unit.serviceId));
                    continue;
                }
                state.declared[parsed.name] =
                    std::make_pair(unit.serviceId, parsed.kind);
                if (parsed.kind == Kind::Var) state.declaredDomain[parsed.name] = domainOfDeclaration(stmt, parsed);
                if (parsed.kind == Kind::Var)
                {
                    // The AUTHORED spelling, paired with the EMITTED one,
                    // is what the level below asks about.
                    const std::string authoredName =
                        (s < authored.size()) ? parseStatement(authored[s]).name
                                              : parsed.name;
                    if (!authoredName.empty())
                    {
                        state.declaredAuthored[authoredName].push_back(
                            std::make_pair(unit.serviceId, parsed.name));
                    }
                }
                state.body.push_back(trimmed(stmt) + ";");
                continue;
            }

            state.body.push_back(trimmed(stmt) + ";");
        }
        return true;
    };

    //-----------------------------------------------------------------------
    for (std::size_t m = 0; m < ordered.size(); ++m)
    {
        const pf_StagingPlan::pf_StagingUnit& master = *ordered[m];

        std::string nodeId;
        {
            const std::map<unsigned long long, std::string>::const_iterator hit =
                view.masterNodeByService.find(master.serviceId);
            if (hit != view.masterNodeByService.end()) nodeId = hit->second;
        }

        std::vector<BoundaryView> resourceChildren;
        {
            const std::map<std::string, std::vector<BoundaryView> >::const_iterator hit =
                view.resourceBoundaries.find(nodeId);
            if (hit != view.resourceBoundaries.end()) resourceChildren = hit->second;
        }

        Emission em;
        em.unit          = &master;
        em.nodeId        = nodeId;
        em.prefix        = (m == 0) ? std::string() : ("s" + toText(master.serviceId) + "_");
        em.parentServiceId = master.parentRmpServiceId;   // 0 at the root
        em.objectiveLive = (m == 0);
        if (!resourceChildren.empty())
        {
            em.epigraphSymbol = resourceChildren.front().epigraphSymbol;
            em.protectedNames.insert(em.epigraphSymbol);
        }
        {
            const std::map<std::string, std::set<std::string> >::const_iterator hit =
                view.publishedSymbols.find(nodeId);
            if (hit != view.publishedSymbols.end())
            {
                em.protectedNames.insert(hit->second.begin(), hit->second.end());
            }
        }
        if (!emit(em)) return result;

        for (std::size_t c = 0; c < resourceChildren.size(); ++c)
        {
            const BoundaryView& boundary = resourceChildren[c];

            const std::map<std::string, unsigned long long>::const_iterator sid =
                view.resourceServiceByNode.find(boundary.childNodeId);
            const pf_StagingPlan::pf_StagingUnit* childUnit = 0;
            if (sid != view.resourceServiceByNode.end())
            {
                const std::map<unsigned long long,
                    const pf_StagingPlan::pf_StagingUnit*>::const_iterator hit =
                        resourceUnits.find(sid->second);
                if (hit != resourceUnits.end()) childUnit = hit->second;
            }
            if (childUnit == 0)
            {
                Refusal refusal;
                refusal.code    = kUnsupportedShape;
                refusal.pointer = "/topology/boundaries/" +
                                  pf_Json::escapePointerToken(boundary.id) + "/childNodeId";
                refusal.message =
                    "the resource child '" + boundary.childNodeId + "' has no"
                    " resource-subproblem compile unit in the staging plan, so"
                    " its recourse cannot be merged";
                result.refusals.push_back(refusal);
                return result;
            }

            Emission ce;
            ce.unit          = childUnit;
            ce.nodeId        = boundary.childNodeId;
            ce.prefix        = "s" + toText(childUnit->serviceId) + "_";
            // A resource child's interface is with the master emitting it, so
            // that master is where the ancestor walk starts.
            ce.parentServiceId = master.serviceId;
            // (c) THE ONE SENTENCE THAT MAKES MIXED WORK: recourse cost enters
            // the monolith exactly when the parent's objective did.
            ce.objectiveLive = em.objectiveLive;
            // At the weight the ROOT authors on its epigraph.  Only the
            // root's objective is live, so a mid's children are never weighted.
            ce.objectiveWeight = (m == 0) ? rootEpigraphWeight : 1.0;
            ce.recourseChild   = true;
            for (std::size_t d = 0; d < boundary.couplings.size(); ++d)
            {
                ce.presetRenames[boundary.couplings[d].first] =
                    boundary.couplings[d].second;
            }
            if (!emit(ce)) return result;
            resourceUnitsEmitted.insert(childUnit->serviceId);
        }

        //-------------------------------------------------------------------
        // THE EPIGRAPH ROW, TRANSLATED.  In an authored row
        // the epigraph symbol stands for the TOTAL recourse cost, which is the
        // sum of the children's objective expressions just emitted -- so the
        // symbol is replaced by that sum, parenthesised, and the row's own
        // coefficient on the symbol multiplies it.  c_theta is not involved:
        // theta IS the total.  A master with no epigraph has nothing pending
        // (every price master), and a child with no objective adds nothing.
        //-------------------------------------------------------------------
        if (!state.pendingEpigraphRows.empty())
        {
            std::string total;
            for (std::size_t i = 0; i < state.recourseExpressions.size(); ++i)
            {
                total += (i == 0 ? "(" : " + (") + state.recourseExpressions[i] + ")";
            }
            std::map<std::string, std::string> recourse;
            recourse[em.epigraphSymbol] = total.empty() ? std::string("0")
                                                        : "(" + total + ")";
            for (std::size_t i = 0; i < state.pendingEpigraphRows.size(); ++i)
            {
                state.body.push_back(
                    rewriteIdentifiers(state.pendingEpigraphRows[i], recourse));
            }
            state.notes.push_back("epigraph " + em.epigraphSymbol + " -> the " +
                                  toText(state.recourseExpressions.size()) +
                                  " children's recourse in " +
                                  toText(state.pendingEpigraphRows.size()) +
                                  " authored row(s) of " + toText(master.serviceId));
        }
        state.pendingEpigraphRows.clear();
        state.recourseExpressions.clear();
    }

    // Every resource unit must have been claimed by a boundary.  One that is
    // not is a shape the assembler cannot place, not a unit to drop silently.
    for (std::map<unsigned long long,
             const pf_StagingPlan::pf_StagingUnit*>::const_iterator r =
             resourceUnits.begin(); r != resourceUnits.end(); ++r)
    {
        if (resourceUnitsEmitted.count(r->first) != 0) continue;
        Refusal refusal;
        refusal.code    = kUnsupportedShape;
        refusal.pointer = "/topology/boundaries";
        refusal.message =
            "the resource-subproblem unit " + toText(r->first) + " is claimed by"
            " no resource-directed boundary, so the assembler cannot say what"
            " its recourse is coupled to";
        result.refusals.push_back(refusal);
        return result;
    }

    if (state.objectiveTerms.empty())
    {
        Refusal refusal;
        refusal.code    = kUnsupportedShape;
        refusal.pointer = "/topology/rootNodeId";
        refusal.message =
            "no objective survived the assembly, so the monolith would have"
            " nothing to minimize";
        result.refusals.push_back(refusal);
        return result;
    }

    //-----------------------------------------------------------------------
    // THE OBJECTIVE IS LAST, and that is a Zimpl ordering requirement rather
    // than a style: it names columns declared by units emitted after the root.
    //-----------------------------------------------------------------------
    std::ostringstream out;
    out << "# monolith of " << problem.problemId << "\n"
        << "#\n"
        << "# Assembled by pf_MonolithAssembler from the staging plan's own compile\n"
        << "# units. See docs/design/monolith_oracle.md for the rules.\n"
        << "\n";
    for (std::size_t i = 0; i < state.body.size(); ++i)
    {
        out << state.body[i] << "\n";
    }
    out << (state.sense == "maximize" ? "\nmaximize pf_monolith_objective:\n"
                                      : "\nminimize pf_monolith_objective:\n");
    for (std::size_t i = 0; i < state.objectiveTerms.size(); ++i)
    {
        out << (i == 0 ? "    (" : "  + (") << state.objectiveTerms[i] << ")\n";
    }
    out << "  ;\n";

    result.ok        = true;
    result.zimplText = out.str();
    result.dataFiles = state.dataFiles;
    result.notes     = state.notes;
    return result;
}

//---------------------------------------------------------------------------
bool write(const Result& result, const std::string& outPath, std::string& error)
{
    error.clear();
    if (!result.ok)
    {
        error = "the assembler refused this shape; nothing was written";
        return false;
    }

    {
        std::ofstream model(outPath.c_str(), std::ios::binary | std::ios::trunc);
        if (!model)
        {
            error = "could not open '" + outPath + "' for writing";
            return false;
        }
        model << result.zimplText;
        if (!model)
        {
            error = "could not write '" + outPath + "'";
            return false;
        }
    }

    std::string directory;
    const std::size_t slash = outPath.find_last_of('/');
    if (slash != std::string::npos) directory = outPath.substr(0, slash + 1);

    for (std::size_t i = 0; i < result.dataFiles.size(); ++i)
    {
        const std::string path = directory + result.dataFiles[i].name;
        std::ofstream data(path.c_str(), std::ios::binary | std::ios::trunc);
        if (!data)
        {
            error = "could not open '" + path + "' for writing";
            return false;
        }
        data << result.dataFiles[i].bytes;
        if (!data)
        {
            error = "could not write '" + path + "'";
            return false;
        }
    }
    return true;
}

} // namespace pf_MonolithAssembler
