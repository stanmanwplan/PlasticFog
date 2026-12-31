//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_StagingPlan -- the implementation.  See the header for why the input is
//  a view and for every rule's provenance.
//
//  DDS-FREE, and that is checked rather than asserted:
//
//    $ g++ -std=c++17 -fsyntax-only -I<repo> pf_StagingPlan.cpp
//
//  with NO ACE/TAO/DDS include path on the command line must compile.  It
//  includes pf_StagingPlan.h, which includes pf_ZimplStaging.h, which includes
//  <set>, <string> and <vector>.  Nothing else.
//

#include "pf_StagingPlan.h"

#include <string>
#include <vector>

namespace
{
    /// Append, or replace the bytes of an entry already carrying that name.
    ///
    /// This is pf_ZimplSeam::addOrReplaceVirtualFile's rule, restated over the
    /// plan's own file type because the plan must not include the compiler's
    /// header.  It is the SAME rule and it exists for the same reason: the
    /// module graph hands one data file to a master once per associated
    /// subproblem, files written to disk in
    /// turn would leave the LAST write as what Zimpl reads.
    void addOrReplace(
        std::vector<pf_StagingPlan::UnitFile>& files,
        const std::string&                     logicalName,
        const std::string&                     bytes)
    {
        for (std::size_t i = 0; i < files.size(); ++i)
        {
            if (files[i].logicalName == logicalName)
            {
                files[i].bytes = bytes;
                return;
            }
        }

        pf_StagingPlan::UnitFile file;
        file.logicalName = logicalName;
        file.bytes       = bytes;
        files.push_back(file);
    }

    std::string decimal(unsigned long long value)
    {
        if (value == 0ULL) return std::string("0");

        std::string text;
        while (value != 0ULL)
        {
            text.insert(text.begin(), static_cast<char>('0' + (value % 10ULL)));
            value /= 10ULL;
        }
        return text;
    }
}

namespace pf_StagingPlan
{
    const char* roleText(NodeRole role)
    {
        return (role == NodeRole::RootMaster || role == NodeRole::MidMasterHalf)
                   ? "rmp"
                   : "subprob";
    }

    std::vector<std::pair<std::string, std::string> > localAttributes(
        const pf_StagingUnit& masterUnit)
    {
        std::vector<std::pair<std::string, std::string> > attributes;

        if (masterUnit.localChildren.empty()) return attributes;

        std::string ids;
        for (std::size_t i = 0; i < masterUnit.localChildren.size(); ++i)
        {
            if (!ids.empty()) ids += ",";
            ids += decimal(masterUnit.localChildren[i].blockId);
        }
        attributes.push_back(std::make_pair(std::string("pf.local.ids"), ids));

        for (std::size_t i = 0; i < masterUnit.localChildren.size(); ++i)
        {
            const LocalUnit&  unit   = masterUnit.localChildren[i];
            const std::string prefix = "pf.local." + decimal(unit.blockId) + ".";

            attributes.push_back(std::make_pair(prefix + "entry_name", unit.entryName));
            attributes.push_back(std::make_pair(prefix + "entry", unit.entryBytes));
            attributes.push_back(std::make_pair(prefix + "engine", unit.engineName));

            for (std::size_t d = 0; d < unit.dataFiles.size(); ++d)
            {
                attributes.push_back(std::make_pair(
                    prefix + "data." + unit.dataFiles[d].logicalName,
                    unit.dataFiles[d].bytes));
            }
        }

        return attributes;
    }

    bool producesUnit(NodeRole role)
    {
        // A mid's sub-half takes a block and feeds the parent's data and is
        // never published as a SUBPROB_MODULE: the module travels to the mid
        // on the mid's own RMP_MODULE instead, because two solvers in one mid
        // service would race over the same inner model.
        return role != NodeRole::MidSubHalf;
    }

    pf_StagingPlanResult build(const pf_StagingInput& input)
    {
        pf_StagingPlanResult result;

        for (std::size_t orderIdx = 0; orderIdx < input.masterOrder.size(); ++orderIdx)
        {
            const std::size_t masterIdx = input.masterOrder[orderIdx];
            if (masterIdx >= input.nodes.size()) continue;

            const NodeView&   master        = input.nodes[masterIdx];
            const std::size_t masterOrdinal = result.masterStatus.size();

            //--------------------------------------------------------------
            // THE STUB, and the marker status that comes with it.
            //
            // The listener does exactly this and in exactly this order:
            // stripIncludes() on the master's source, then
            // stripConstraintRegions() on the result.  That composition is
            // pf_ZimplStaging::stubSourceOf(), but stubSourceOf() drops the
            // status and the status is what decides whether the distribution
            // survives, so the two halves are called instead.
            //--------------------------------------------------------------
            const pf_ZimplStaging::StripIncludesResult strippedIncludes =
                pf_ZimplStaging::stripIncludes(master.sourceBytes);

            const pf_ZimplStaging::StripConstraintsResult strippedConstraints =
                pf_ZimplStaging::stripConstraintRegions(strippedIncludes.source);

            result.masterStatus.push_back(
                (strippedConstraints.status
                     == pf_ZimplStaging::MarkerStatus::UnmatchedBegin)
                    ? MarkerStatus::UnmatchedBegin
                    : MarkerStatus::Ok);
            result.masterModuleId.push_back(master.moduleId);

            const std::string& stub = strippedConstraints.source;

            //--------------------------------------------------------------
            // The master's own accumulating state, filled child by child in
            // the walk's order, which is the listener's per-child loop order.
            //--------------------------------------------------------------
            std::vector<AssocFile>          assocFiles;
            std::vector<ChildRef>           orderedChildren;
            std::vector<unsigned long long> orderedChildServiceIds;

            // LR: the local children of this master, accumulated in the same
            // child loop and in the same order, so that a local block's entry
            // here sits at the same ordinal its block number comes from.
            std::vector<LocalUnit>          localChildren;

            // Where this master's units start.  Children are emitted first,
            // then the master, which is the listener's publication order.
            const std::size_t firstUnitIdx = result.units.size();

            for (std::size_t childSlot = 0; childSlot < master.children.size(); ++childSlot)
            {
                const std::size_t childIdx = master.children[childSlot];
                if (childIdx >= input.nodes.size()) continue;

                const NodeView& child = input.nodes[childIdx];

                //----------------------------------------------------------
                // The master's data: the child's TEMPLATE, then every data
                // module the graph attached to that child.  Both go in under
                // the names a MASTER receives them by.
                //----------------------------------------------------------
                {
                    AssocFile templateFile;
                    templateFile.subprobId   = child.moduleId;
                    templateFile.fileName    = child.entryName;
                    templateFile.fileContent = child.sourceBytes;
                    assocFiles.push_back(templateFile);
                }

                for (std::size_t d = 0; d < child.masterCarriedData.size(); ++d)
                {
                    AssocFile dataFile;
                    dataFile.subprobId   = child.moduleId;
                    dataFile.fileName    = child.masterCarriedData[d].carriedName;
                    dataFile.fileContent = child.masterCarriedData[d].bytes;
                    assocFiles.push_back(dataFile);
                }

                //----------------------------------------------------------
                // THE BLOCK ORDER.  One call per (child module, child
                // service) pair, in this order, INCLUDING a mid's sub-half --
                // the listener records the association before it decides not
                // to publish the module.  Block k is the k-th call, and the
                // wire listener's insert() means a repeated service id keeps
                // its FIRST block, so that is what happens here too.
                //----------------------------------------------------------
                ChildRef ref;
                ref.moduleId  = child.moduleId;
                ref.serviceId = child.serviceId;
                orderedChildren.push_back(ref);

                bool alreadyBlocked = false;
                for (std::size_t b = 0; b < orderedChildServiceIds.size(); ++b)
                {
                    if (orderedChildServiceIds[b] == child.serviceId)
                    {
                        alreadyBlocked = true;
                        break;
                    }
                }
                if (!alreadyBlocked)
                    orderedChildServiceIds.push_back(child.serviceId);

                if (!producesUnit(child.role)) continue;

                //----------------------------------------------------------
                // The child's own compile unit.
                //----------------------------------------------------------
                pf_StagingUnit leaf;
                leaf.role          = child.role;
                leaf.roleText      = roleText(child.role);
                leaf.serviceId     = child.serviceId;
                leaf.moduleId      = child.moduleId;
                leaf.nodeIndex     = childIdx;
                leaf.masterOrdinal = masterOrdinal;
                leaf.rmpModuleId   = master.moduleId;
                leaf.rmpServiceId  = master.serviceId;
                leaf.level         = master.level + 1U;

                // Z50: the subproblem's entry name is minted by the SERVICE
                // and is independent of the document.
                leaf.entryFileName = decimal(child.serviceId) + ".zpl";

                // A resource child is a separate recourse model
                // coupled only through the declared linking variables, so it
                // is NOT prefaced with its master's declarations.
                leaf.publishedSourceBytes =
                    (child.role == NodeRole::ResourceLeaf)
                        ? child.sourceBytes
                        : pf_ZimplStaging::prefaceChild(stub, child.sourceBytes);

                // Z51: the subproblem manager appends the newline the removed
                // "outFile << ... << std::endl" used to write.  The RMP side
                // does not, and the goldens depend on the asymmetry.
                leaf.entryBytes = leaf.publishedSourceBytes + "\n";

                leaf.conNameFormatFull = false;
                leaf.generateTbl       = true;
                leaf.storageModeHybrid = false;

                // LR: the mark, copied through.  It changes NO byte of this
                // unit -- entry name, entry bytes, conName, generateTbl and
                // every data file are computed above, before locality is even
                // read -- which is the invariant the design rests on: the
                // model a block is priced from does not depend on WHERE it is
                // priced.
                leaf.solveLocal = child.solveLocal;

                for (std::size_t d = 0; d < child.leafCarriedData.size(); ++d)
                {
                    const DataItem& item = child.leafCarriedData[d];

                    if (!item.perServiceId)
                    {
                        addOrReplace(leaf.dataFiles, item.carriedName, item.bytes);
                        continue;
                    }

                    // Z16.  Membership
                    // is WHOLE-ENTRY -- a trimmed line equal to the id -- so a
                    // line for 10058 is never kept for host 1005 (pinned by
                    // testF5PrefixPairNarrowsByWholeEntry).  It
                    // is stricter than pf_CarriesIdToken, which would also keep
                    // a line merely CARRYING the id as a token.
                    const pf_ZimplStaging::NarrowResult narrowed =
                        pf_ZimplStaging::narrowServiceIds(
                            item.bytes, decimal(child.serviceId));

                    leaf.narrowedServiceIdData.push_back(narrowed.narrowed);
                    addOrReplace(leaf.dataFiles, item.carriedName, narrowed.narrowed);
                }

                // LR: a local child's unit ALSO travels to the master, which
                // is the whole of the delivery change.  It is copied AFTER the
                // unit is fully built, from the unit itself, so the two can
                // not drift: what the parent is handed is what the child's own
                // <id>_subprob/request.txt says.
                if (child.solveLocal)
                {
                    LocalUnit local;
                    local.blockId    = child.serviceId;
                    local.entryName  = leaf.entryFileName;
                    local.entryBytes = leaf.entryBytes;
                    local.engineName = child.solverEngine;
                    local.dataFiles  = leaf.dataFiles;
                    localChildren.push_back(local);
                }

                result.units.push_back(leaf);
            }

            //--------------------------------------------------------------
            // The master's own compile unit, after its children.
            //--------------------------------------------------------------
            pf_StagingUnit rmp;
            rmp.role          = master.role;
            rmp.roleText      = roleText(master.role);
            rmp.serviceId     = master.serviceId;
            rmp.moduleId      = master.moduleId;
            rmp.nodeIndex     = masterIdx;
            rmp.masterOrdinal = masterOrdinal;
            rmp.level         = master.level;

            rmp.entryFileName = master.entryName;

            // The master compiles its published source AS IS.
            // The include-stripped, child-appended text the listener builds is
            // never read again, and the goldens carry the include line.
            rmp.publishedSourceBytes = master.sourceBytes;
            rmp.entryBytes           = master.sourceBytes;

            // "-n cf" is what makes Zimpl emit the constraint-name detail the
            // .block generation depends on.
            rmp.conNameFormatFull = true;
            rmp.generateTbl       = true;
            rmp.storageModeHybrid = false;

            rmp.assocSubprobFiles      = assocFiles;
            rmp.orderedChildren        = orderedChildren;
            rmp.orderedChildServiceIds = orderedChildServiceIds;
            rmp.localChildren          = localChildren;

            rmp.isMid              = master.isMid;
            rmp.midSubHalfModuleId = master.midSubHalfModuleId;
            rmp.midSubHalfSource   = master.midSubHalfSource;
            rmp.parentRmpModuleId  = master.parentRmpModuleId;
            rmp.parentRmpServiceId = master.parentRmpServiceId;

            for (std::size_t a = 0; a < assocFiles.size(); ++a)
            {
                addOrReplace(
                    rmp.dataFiles, assocFiles[a].fileName, assocFiles[a].fileContent);
            }

            result.units.push_back(rmp);

            (void)firstUnitIdx;
        }

        return result;
    }
}

//---------------------------------------------------------------------------
//  THE STAGING RULES' TEXT HALF.  Pure functions over
//  bytes, so they stay DDS-free and compile-free like the rest of this unit.
//---------------------------------------------------------------------------
namespace
{
    bool isIdentChar(char c)
    {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || c == '_' || c == '$';
    }

    bool isDigit(char c)
    {
        return c >= '0' && c <= '9';
    }

    /// The text with every '#' comment and every double-quoted string
    /// literal overwritten by blanks.  Newlines are kept and every other byte
    /// keeps its offset, so a position in the result is a position (and a
    /// line) in the original.
    std::string blankCommentsAndStrings(const std::string& text)
    {
        std::string out(text);
        bool inString  = false;
        bool inComment = false;
        for (std::size_t i = 0; i < out.size(); ++i)
        {
            const char c = out[i];
            if (c == '\n')
            {
                inComment = false;      // a string never spans a line here
                inString  = false;
                continue;
            }
            if (inComment) { out[i] = ' '; continue; }
            if (inString)
            {
                if (c == '"') inString = false;
                out[i] = ' ';
                continue;
            }
            if (c == '#') { inComment = true; out[i] = ' '; continue; }
            if (c == '"') { inString = true; out[i] = ' '; continue; }
        }
        return out;
    }

    std::size_t lineOf(const std::string& text, std::size_t offset)
    {
        std::size_t line = 1U;
        for (std::size_t i = 0; i < offset && i < text.size(); ++i)
        {
            if (text[i] == '\n') ++line;
        }
        return line;
    }
}

namespace pf_StagingPlan
{
    unsigned int significantDigits(const std::string& literal)
    {
        std::string digits;
        for (std::size_t i = 0; i < literal.size(); ++i)
        {
            const char c = literal[i];
            if (c == 'e' || c == 'E') break;           // the exponent is not precision
            if (isDigit(c)) digits += c;
        }
        const std::size_t first = digits.find_first_not_of('0');
        if (first == std::string::npos) return 0U;      // zero has no significant digit
        const std::size_t last = digits.find_last_not_of('0');
        return static_cast<unsigned int>(last - first + 1U);
    }

    std::vector<SourceFinding> literalsBeyondMpsPrecision(const std::string& text)
    {
        return literalsBeyondMpsPrecision(text, false);
    }

    std::vector<SourceFinding> literalsBeyondMpsPrecision(const std::string& text,
                                                          bool perServiceIdCollection)
    {
        std::vector<SourceFinding> found;
        const std::string blanked = blankCommentsAndStrings(text);

        std::size_t i = 0U;
        bool atFirstField = true;       // no field of this line read yet
        while (i < blanked.size())
        {
            const char c = blanked[i];
            if (c == '\n')
            {
                atFirstField = true;
                ++i;
                continue;
            }
            if (c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v')
            {
                ++i;
                continue;
            }
            // The first field of a line in a
            // per_service_id collection is a service id, never data.
            const bool idColumn = perServiceIdCollection && atFirstField;
            atFirstField = false;
            const bool startsNumber =
                isDigit(c) ||
                (c == '.' && i + 1U < blanked.size() && isDigit(blanked[i + 1U]));
            const char before = (i == 0U) ? ' ' : blanked[i - 1U];
            if (!startsNumber || isIdentChar(before) || before == '.')
            {
                ++i;
                continue;
            }

            std::size_t j = i;
            while (j < blanked.size() && isDigit(blanked[j])) ++j;
            if (j + 1U < blanked.size() && blanked[j] == '.' && isDigit(blanked[j + 1U]))
            {
                ++j;
                while (j < blanked.size() && isDigit(blanked[j])) ++j;
            }
            else if (c == '.')
            {
                ++j;
                while (j < blanked.size() && isDigit(blanked[j])) ++j;
            }
            if (j < blanked.size() && (blanked[j] == 'e' || blanked[j] == 'E'))
            {
                std::size_t k = j + 1U;
                if (k < blanked.size() && (blanked[k] == '+' || blanked[k] == '-')) ++k;
                if (k < blanked.size() && isDigit(blanked[k]))
                {
                    while (k < blanked.size() && isDigit(blanked[k])) ++k;
                    j = k;
                }
            }

            // A number glued to an identifier character is part of a name.
            if (j < blanked.size() && isIdentChar(blanked[j]))
            {
                while (j < blanked.size() && isIdentChar(blanked[j])) ++j;
                i = j;
                continue;
            }

            const std::string literal = blanked.substr(i, j - i);
            const unsigned int digits = significantDigits(literal);
            if (digits > kMpsSignificantDigits && !idColumn)
            {
                SourceFinding finding;
                finding.line   = lineOf(blanked, i);
                finding.text   = literal;
                finding.digits = digits;
                found.push_back(finding);
            }
            i = j;
        }
        return found;
    }
}

namespace pf_StagingPlan
{
    std::vector<SourceFinding> maximizeObjectives(const std::string& source)
    {
        std::vector<SourceFinding> found;
        const std::string text = blankCommentsAndStrings(source);
        static const std::string keyword = "maximize";

        std::size_t start = 0U;        // the first byte of the current statement
        while (start <= text.size())
        {
            const std::size_t end = text.find(';', start);
            const std::size_t stop = (end == std::string::npos) ? text.size() : end;

            std::size_t p = start;
            while (p < stop && (text[p] == ' ' || text[p] == '\t' || text[p] == '\n' ||
                                text[p] == '\r' || text[p] == '\f' || text[p] == '\v'))
            {
                ++p;
            }
            if (stop - p > keyword.size() &&
                text.compare(p, keyword.size(), keyword) == 0 &&
                !isIdentChar(text[p + keyword.size()]))
            {
                std::size_t q = p + keyword.size();
                while (q < stop && !isIdentChar(text[q])) ++q;
                std::size_t r = q;
                while (r < stop && isIdentChar(text[r])) ++r;

                SourceFinding finding;
                finding.line = lineOf(text, p);
                finding.text = text.substr(q, r - q);
                found.push_back(finding);
            }

            if (end == std::string::npos) break;
            start = end + 1U;
        }
        return found;
    }

    const std::vector<std::string>& graphMapMarkers()
    {
        // pf_GraphMap.cpp, loadGraphMap(): the twelve `aLine == "@.."` arms,
        // in the map reader's order.
        static const std::vector<std::string> markers = {
            "@bm", "@em", "@br", "@er", "@bs", "@es",
            "@bd", "@ed", "@bn", "@en", "@bl", "@el"};
        return markers;
    }

    std::vector<SourceFinding> reservedLines(const std::string& text)
    {
        std::vector<SourceFinding> found;
        const std::vector<std::string>& markers = graphMapMarkers();

        // std::getline's split: '\n' only, the delimiter dropped, no trim.
        std::size_t start = 0U;
        std::size_t line  = 1U;
        while (start < text.size())
        {
            const std::size_t end  = text.find('\n', start);
            const std::size_t stop = (end == std::string::npos) ? text.size() : end;
            const std::string candidate = text.substr(start, stop - start);
            for (std::size_t m = 0U; m < markers.size(); ++m)
            {
                if (candidate == markers[m])
                {
                    SourceFinding finding;
                    finding.line = line;
                    finding.text = markers[m];
                    found.push_back(finding);
                    break;
                }
            }
            if (end == std::string::npos) break;
            start = end + 1U;
            ++line;
        }
        return found;
    }
}

//---------------------------------------------------------------------------
//  THE SECOND OBJECTIVE, AS TEXT.  Statement starts are read
//  the way maximizeObjectives() reads them: the blanked text split at ';'.
//---------------------------------------------------------------------------
namespace
{
    bool isBlank(char c)
    {
        return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
    }

    /// Call \p visit(first, stop) for every statement of a blanked text:
    /// \p first is its first non-blank byte, \p stop its ';' (or the end).
    template <typename Visit>
    void forEachStatement(const std::string& blanked, Visit visit)
    {
        std::size_t start = 0U;
        while (start <= blanked.size())
        {
            const std::size_t end  = blanked.find(';', start);
            const std::size_t stop = (end == std::string::npos) ? blanked.size() : end;

            std::size_t p = start;
            while (p < stop && isBlank(blanked[p])) ++p;
            if (p < stop) visit(p, stop);

            if (end == std::string::npos) break;
            start = end + 1U;
        }
    }

    /// Whether the statement at \p p starts with \p keyword as a whole word.
    bool startsWithKeyword(const std::string& blanked, std::size_t p, std::size_t stop,
                           const std::string& keyword)
    {
        return stop - p > keyword.size() &&
               blanked.compare(p, keyword.size(), keyword) == 0 &&
               !isIdentChar(blanked[p + keyword.size()]);
    }
}

namespace pf_StagingPlan
{
    std::vector<ObjectiveStatement> objectiveStatementsOf(const std::string& source)
    {
        std::vector<ObjectiveStatement> found;
        const std::string blanked = blankCommentsAndStrings(source);
        static const std::string minimize = "minimize";
        static const std::string maximize = "maximize";

        forEachStatement(blanked, [&](std::size_t p, std::size_t stop)
        {
            const std::string* sense = NULL;
            if (startsWithKeyword(blanked, p, stop, minimize))      sense = &minimize;
            else if (startsWithKeyword(blanked, p, stop, maximize)) sense = &maximize;
            if (sense == NULL) return;

            std::size_t q = p + sense->size();
            while (q < stop && isBlank(blanked[q])) ++q;
            std::size_t r = q;
            while (r < stop && isIdentChar(blanked[r])) ++r;
            if (r == q) return;                         // no identifier
            std::size_t colon = r;
            while (colon < stop && isBlank(blanked[colon])) ++colon;
            if (colon >= stop || blanked[colon] != ':') return;

            ObjectiveStatement statement;
            statement.line  = lineOf(blanked, p);
            statement.sense = *sense;
            statement.name  = blanked.substr(q, r - q);
            found.push_back(statement);
        });
        return found;
    }

    std::vector<std::string> includeNamesOf(const std::string& source)
    {
        std::vector<std::string> names;
        const std::string blanked = blankCommentsAndStrings(source);
        static const std::string include = "include";

        forEachStatement(blanked, [&](std::size_t p, std::size_t stop)
        {
            if (!startsWithKeyword(blanked, p, stop, include)) return;
            // The string is blanked; its bytes are still at the same offsets
            // in the source.
            const std::size_t open = source.find('"', p + include.size());
            if (open == std::string::npos || open >= stop) return;
            const std::size_t close = source.find('"', open + 1U);
            if (close == std::string::npos || close > stop) return;
            names.push_back(source.substr(open + 1U, close - open - 1U));
        });
        return names;
    }

    std::vector<UnitSourceFile> masterFileSet(
        const UnitSourceFile&              entry,
        const std::vector<UnitSourceFile>& models)
    {
        std::vector<UnitSourceFile> files;
        std::vector<std::string>    seen;        // model ids already in the set

        // Depth first, in statement order, each model once.
        struct Walk
        {
            const std::vector<UnitSourceFile>& models;
            std::vector<UnitSourceFile>&       files;
            std::vector<std::string>&          seen;

            void add(const UnitSourceFile& file)
            {
                seen.push_back(file.modelId);
                files.push_back(file);
                const std::vector<std::string> names = includeNamesOf(file.text);
                for (std::size_t n = 0; n < names.size(); ++n)
                {
                    for (std::size_t m = 0; m < models.size(); ++m)
                    {
                        if (models[m].name != names[n]) continue;
                        bool already = false;
                        for (std::size_t s = 0; s < seen.size(); ++s)
                        {
                            if (seen[s] == models[m].modelId) { already = true; break; }
                        }
                        if (!already) add(models[m]);
                        break;
                    }
                }
            }
        } walk = { models, files, seen };

        walk.add(entry);
        return files;
    }

    std::vector<UnitObjective> objectivesOfUnit(const std::vector<UnitSourceFile>& files)
    {
        std::vector<UnitObjective> found;
        for (std::size_t f = 0; f < files.size(); ++f)
        {
            const std::vector<ObjectiveStatement> statements = objectiveStatementsOf(files[f].text);
            for (std::size_t s = 0; s < statements.size(); ++s)
            {
                UnitObjective objective;
                objective.file      = f;
                objective.statement = statements[s];
                found.push_back(objective);
            }
        }
        return found;
    }
}
