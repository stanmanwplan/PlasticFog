//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// See pf_ResourceDrive.h.

#include "pf_ResourceDrive.h"

#include <cctype>
#include <cstdlib>
#include <sstream>

namespace
{

const char* const kBoundaryPrefix = "pf.boundary.";

/**
 * Splits pf.boundary.<id>.<field> into its two halves.
 *
 * The boundary id is authored and may itself contain dots, so the split is on
 * the LAST dot rather than the first: taking the first would read a boundary
 * called "root.child" as a boundary called "root" with a field called
 * "child.paradigm", and every attribute of it would be silently dropped.
 */
bool splitBoundaryAttribute(
    const std::string& name,
    std::string&       boundaryIdOut,
    std::string&       fieldOut)
{
    const std::string prefix(kBoundaryPrefix);
    if (name.size() <= prefix.size()) return false;
    if (name.compare(0U, prefix.size(), prefix) != 0) return false;

    const std::string remainder = name.substr(prefix.size());
    const std::string::size_type lastDot = remainder.rfind('.');
    if (lastDot == std::string::npos || lastDot == 0U) return false;

    boundaryIdOut = remainder.substr(0U, lastDot);
    fieldOut      = remainder.substr(lastDot + 1U);
    return !boundaryIdOut.empty() && !fieldOut.empty();
}

std::string trim(const std::string& text)
{
    std::string::size_type first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return std::string();
    std::string::size_type last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1U);
}

} // namespace

std::vector<std::string> pf_SplitAttributeList(const std::string& text)
{
    std::vector<std::string> output;
    std::string::size_type start = 0U;
    while (start <= text.size())
    {
        const std::string::size_type comma = text.find('|', start);
        const std::string piece = trim(
            comma == std::string::npos
                ? text.substr(start)
                : text.substr(start, comma - start));
        if (!piece.empty()) output.push_back(piece);
        if (comma == std::string::npos) break;
        start = comma + 1U;
    }
    return output;
}

bool pf_AttributesSayResourceDirected(const pf_AttributeList& attributes)
{
    for (std::size_t index = 0U; index < attributes.size(); ++index)
    {
        std::string boundaryId;
        std::string field;
        if (!splitBoundaryAttribute(attributes[index].first, boundaryId, field)) continue;
        if (field == "paradigm" && attributes[index].second == "resource_directed")
        {
            return true;
        }
    }
    return false;
}

std::vector<pf_ResourceBoundaryView> pf_ReadResourceBoundaries(
    const pf_AttributeList& attributes)
{
    // Gathered into a map first, so the result comes out in boundary-id order
    // whatever order the attributes were stamped in. The order IS load-bearing:
    // it sets each child's index, and a child index is what the response table
    // arms slots by and what the structured cut lines name.
    std::map<std::string, pf_ResourceBoundaryView> byId;
    std::map<std::string, bool> isResource;

    for (std::size_t index = 0U; index < attributes.size(); ++index)
    {
        std::string boundaryId;
        std::string field;
        if (!splitBoundaryAttribute(attributes[index].first, boundaryId, field)) continue;

        const std::string& value = attributes[index].second;
        pf_ResourceBoundaryView& view = byId[boundaryId];
        view.boundaryId = boundaryId;

        if (field == "paradigm")
        {
            isResource[boundaryId] = (value == "resource_directed");
        }
        else if (field == "binding")               { view.binding = value; }
        else if (field == "coupling_mode")         { view.couplingMode = value; }
        else if (field == "child_node")            { view.childNodeId = value; }
        else if (field == "parent_node")           { view.parentNodeId = value; }
        else if (field == "epigraph_symbol")       { view.epigraphSymbol = value; }
        else if (field == "coupling_master_names") { view.masterNames = pf_SplitAttributeList(value); }
        else if (field == "coupling_child_names")  { view.childNames = pf_SplitAttributeList(value); }
        else if (field == "child_subprob_id")
        {
            view.childSubprobId = std::strtoull(value.c_str(), NULL, 10);
        }
        else if (field == "child_service_ids")
        {
            const std::vector<std::string> pieces = pf_SplitAttributeList(value);
            for (std::size_t piece = 0U; piece < pieces.size(); ++piece)
            {
                view.childServiceIds.push_back(
                    std::strtoull(pieces[piece].c_str(), NULL, 10));
            }
        }
    }

    std::vector<pf_ResourceBoundaryView> output;
    for (std::map<std::string, pf_ResourceBoundaryView>::const_iterator it = byId.begin();
         it != byId.end(); ++it)
    {
        const std::map<std::string, bool>::const_iterator resource = isResource.find(it->first);
        if (resource == isResource.end() || !resource->second) continue;
        output.push_back(it->second);
    }
    return output;
}

std::map<std::string, std::string> pf_TblFullNameToMpsName(const std::string& tblContents)
{
    // The .tbl's variable records look like
    //
    //     zimpl <tab> v <tab> 0 <tab> PATH_L@0 <tab> "PATH_LENGTHS$10058"
    //
    // which is exactly the shape the subproblem manager's own historical scan
    // read, so this parse is the same one rather than a second interpretation
    // of the format.
    std::map<std::string, std::string> output;
    std::istringstream lines(tblContents);
    std::string line;

    while (std::getline(lines, line))
    {
        std::istringstream fields(line);
        std::string tool;
        std::string kind;
        std::string index;
        std::string mpsName;
        std::string fullName;

        if (!(fields >> tool >> kind >> index >> mpsName >> fullName)) continue;
        if (kind != "v") continue;

        if (fullName.size() >= 2U && fullName[0] == '"')
        {
            // A full name may carry spaces inside its quotes, so the remainder
            // of the line is taken rather than only the first token.
            if (fullName[fullName.size() - 1U] != '"')
            {
                std::string rest;
                std::getline(fields, rest);
                fullName += rest;
            }
            const std::string::size_type close = fullName.rfind('"');
            if (close != std::string::npos && close > 0U)
            {
                fullName = fullName.substr(1U, close - 1U);
            }
        }

        if (fullName.empty() || mpsName.empty()) continue;
        output[fullName] = mpsName;
    }

    return output;
}

std::string pf_BaseSymbolOf(const std::string& fullName)
{
    const std::size_t at = fullName.find('$');
    return (at == std::string::npos) ? fullName : fullName.substr(0, at);
}

std::set<std::string> pf_UpwardInterfaceNames(
    const pf_AttributeList& attributes,
    const std::string&      tblContents)
{
    std::set<std::string> output;

    std::string stamped;
    bool found = false;
    for (std::size_t index = 0U; index < attributes.size(); ++index)
    {
        if (attributes[index].first == "pf.upward_interface_symbols")
        {
            stamped = attributes[index].second;
            found = true;
            break;
        }
    }
    if (!found) return output;

    const std::vector<std::string> symbols = pf_SplitAttributeList(stamped);
    if (symbols.empty()) return output;

    // The .tbl is the compiled model's OWN column list, so the filter runs over
    // what this master actually holds rather than over what the document said.
    // A stamped symbol that compiled to no column simply matches nothing --
    // silently, because that is not an error: a mid deeper than one level
    // declares its grandparent's symbol too and Zimpl drops a variable that is
    // in no row and carries no objective coefficient.
    const std::map<std::string, std::string> byFullName = pf_TblFullNameToMpsName(tblContents);
    for (std::map<std::string, std::string>::const_iterator it = byFullName.begin();
         it != byFullName.end(); ++it)
    {
        const std::string base = pf_BaseSymbolOf(it->first);
        for (std::size_t index = 0U; index < symbols.size(); ++index)
        {
            if (symbols[index] == base)
            {
                output.insert(it->first);
                break;
            }
        }
    }

    return output;
}

const char* pf_RecourseCostPromotionRefusalText()
{
    return "This build composes a price-directed parent over a resource-directed child "
           "only with PURE-FEASIBILITY recourse: the epigraph variable must carry a zero "
           "objective coefficient in the inner master model. A nonzero one would fold the "
           "mid's own recourse cost into a column the parent is already paying for at its "
           "own prices, at a weight no document states. Promoting a recourse cost into a "
           "parent's pricing problem is a roadmap item (recourse-cost promotion); it is "
           "refused here rather than approximated.";
}

namespace
{

/**
 * Zimpl comments, removed. '#' to end of line is Zimpl's comment form, and a
 * '#' inside a quoted string is not one -- so quotes are tracked rather than
 * assumed absent. Without this a `# set pf_theta later` note sitting inside an
 * objective statement would manufacture a refusal out of a remark.
 */
std::string stripZimplComments(const std::string& text)
{
    std::string output;
    output.reserve(text.size());

    bool inQuotes = false;
    bool inComment = false;
    for (std::size_t index = 0U; index < text.size(); ++index)
    {
        const char here = text[index];
        if (inComment)
        {
            if (here == '\n') { inComment = false; output += here; }
            continue;
        }
        if (here == '"') inQuotes = !inQuotes;
        if (here == '#' && !inQuotes) { inComment = true; continue; }
        output += here;
    }
    return output;
}

/** True when needle occurs in haystack bounded by non-identifier characters. */
bool containsWholeToken(const std::string& haystack, const std::string& needle)
{
    if (needle.empty()) return false;

    std::string::size_type at = haystack.find(needle);
    while (at != std::string::npos)
    {
        const bool leftClear =
            (at == 0U) ||
            !(std::isalnum(static_cast<unsigned char>(haystack[at - 1U])) ||
              haystack[at - 1U] == '_');

        const std::string::size_type after = at + needle.size();
        const bool rightClear =
            (after >= haystack.size()) ||
            !(std::isalnum(static_cast<unsigned char>(haystack[after])) ||
              haystack[after] == '_');

        if (leftClear && rightClear) return true;
        at = haystack.find(needle, at + 1U);
    }
    return false;
}

} // namespace

bool pf_ModelObjectiveMentionsEpigraph(
    const std::string& modelSource,
    const std::string& epigraphSymbol)
{
    // An empty symbol means there is nothing to look for. Answering "false"
    // here is the honest reading; answering "true" would refuse every model
    // whose boundary happened not to name an epigraph.
    if (epigraphSymbol.empty()) return false;

    const std::string source = stripZimplComments(modelSource);

    // Every objective statement, not just the first. A model may only have one,
    // but a proxy that stopped at the first would be defeated by an ordering.
    static const char* const keywords[] = { "minimize", "maximize" };
    for (std::size_t which = 0U; which < 2U; ++which)
    {
        const std::string keyword(keywords[which]);
        std::string::size_type at = source.find(keyword);
        while (at != std::string::npos)
        {
            // BOTH boundaries, exactly as containsWholeToken() above tests
            // them. Zimpl's own lexer reads `maximized_load` as one NAME --
            // the identifier rule [A-Za-z_][A-Za-z0-9_]* is a longer match
            // than the keyword rule, and flex takes the longer -- so a left
            // boundary alone let an ordinary identifier that merely BEGINS
            // with a keyword open a false objective statement running to the
            // next ';'. Any epigraph token inside that span then read as a
            // promoted recourse cost and refused an executable document.
            const bool leftClear =
                (at == 0U) ||
                !(std::isalnum(static_cast<unsigned char>(source[at - 1U])) ||
                  source[at - 1U] == '_');
            const std::string::size_type after = at + keyword.size();
            const bool rightClear =
                (after >= source.size()) ||
                !(std::isalnum(static_cast<unsigned char>(source[after])) ||
                  source[after] == '_');
            if (leftClear && rightClear)
            {
                const std::string::size_type end = source.find(';', at);
                const std::string statement = (end == std::string::npos)
                    ? source.substr(at)
                    : source.substr(at, end - at);
                if (containsWholeToken(statement, epigraphSymbol)) return true;
            }
            at = source.find(keyword, at + 1U);
        }
    }

    return false;
}
