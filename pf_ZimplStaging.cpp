//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_ZimplStaging -- implementation.  See the header for the contract, for
//  what is repaired by construction, and for what is preserved on purpose.
//
//  Every function below is the extraction of code that already ran; each names
//  the file and lines it came from.  The arithmetic is carried across
//  unchanged, including the arithmetic that only works because
//  std::string::npos + 1 == 0.
//

#include "pf_ZimplStaging.h"

#include <cctype>
#include <sstream>

namespace pf_ZimplStaging
{
    //-----------------------------------------------------------------------
    // stripIncludes
    //
    // The include statements stripped: one implementation for the
    // OverallProblem listener and the graph builder alike.  On a last line
    // with no trailing newline the erase runs to the end of the string,
    // written directly rather than through a length.
    //-----------------------------------------------------------------------
    StripIncludesResult stripIncludes(const std::string& source)
    {
        StripIncludesResult result;
        result.source = source;

        std::string::size_type posBeginSearch = 0;

        while (true)
        {
            // Find the next include statement: a line that begins with `include` after blanks (spaces and tabs), as
            // the validator reads one. pos1 is the newline before it.
            std::string::size_type pos1 = std::string::npos;
            for (std::string::size_type newline = result.source.find('\n', posBeginSearch);
                 newline != std::string::npos;
                 newline = result.source.find('\n', newline + 1))
            {
                std::string::size_type at = newline + 1;
                while (at < result.source.size() && (result.source[at] == ' ' || result.source[at] == '\t'))
                    ++at;
                if (result.source.compare(at, 7, "include") == 0)
                {
                    pos1 = newline;
                    break;
                }
            }

            if (pos1 == std::string::npos)
                break;

            // The quoted filename is the text between the next two double
            // quotes.  A malformed include with no quote after it leaves
            // posQuote1 at npos, and npos + 1 wraps to 0 -- which is what the
            // listener did too, so the degenerate case is carried across
            // rather than newly decided here.
            const std::string::size_type posQuote1 =
                result.source.find("\"", pos1 + 1);
            const std::string::size_type posQuote2 =
                result.source.find("\"", posQuote1 + 1);

            result.includeFileNames.push_back(
                result.source.substr(posQuote1 + 1, posQuote2 - posQuote1 - 1));

            const std::string::size_type pos2 =
                result.source.find("\n", pos1 + 1);

            if (pos2 != std::string::npos)
            {
                result.source.erase(pos1 + 1, pos2 - pos1);
                posBeginSearch = pos1;
            }
            else
            {
                // No newline ends the include line: erase to END.
                result.source.erase(pos1 + 1);
                break;
            }
        }

        return result;
    }

    //-----------------------------------------------------------------------
    // stripConstraintRegions
    //
    // The constraint regions stripped: one implementation for the listener
    // and the builder alike, the last line with no trailing newline handled
    // as stripIncludes() handles it.
    //
    // The unmatched-begin arm is resolved by REPORTING rather than by
    // choosing: the listener abandons the distribution, the builder carries
    // on with what it has.  `source` on that path holds every region removed
    // before the unmatched one.
    //-----------------------------------------------------------------------
    StripConstraintsResult stripConstraintRegions(const std::string& source)
    {
        StripConstraintsResult result;
        result.source = source;
        result.status = MarkerStatus::Ok;

        std::string::size_type posBeginSearch = 0;

        while (true)
        {
            // Find beginning of the next #@begin_constraints line
            const std::string::size_type pos1 =
                result.source.find("\n#@begin_constraints", posBeginSearch);

            if (pos1 == std::string::npos)
                break;

            const std::string::size_type pos2 =
                result.source.find("\n#@end_constraints", pos1 + 1);

            if (pos2 == std::string::npos)
            {
                result.status = MarkerStatus::UnmatchedBegin;
                break;
            }

            const std::string::size_type pos3 =
                result.source.find("\n", pos2 + 1);

            if (pos3 != std::string::npos)
            {
                result.source.erase(pos1 + 1, pos3 - pos1);
                posBeginSearch = pos1;
            }
            else
            {
                // No newline ends the end-marker line: erase to END.
                result.source.erase(pos1 + 1);
                break;
            }
        }

        return result;
    }

    //-----------------------------------------------------------------------
    // stubSourceOf -- the stub the graph builder and the staging plan both
    // take (pf_ProblemGraph_Builder::build()): the includes stripped first,
    // then the constraint regions.
    //-----------------------------------------------------------------------
    std::string stubSourceOf(const std::string& masterSource)
    {
        return stripConstraintRegions(stripIncludes(masterSource).source).source;
    }

    //-----------------------------------------------------------------------
    // prefaceChild -- called by the staging plan (pf_StagingPlan.cpp, build()).
    //-----------------------------------------------------------------------
    std::string prefaceChild(
        const std::string& stub,
        const std::string& childSource)
    {
        return stub + "\n" + childSource;
    }

    //-----------------------------------------------------------------------
    // narrowServiceIds -- called by the staging plan (pf_StagingPlan.cpp,
    // build()).
    //-----------------------------------------------------------------------
    NarrowResult narrowServiceIds(
        const std::string& collectionBytes,
        const std::string& serviceIdText)
    {
        NarrowResult result;

        // WHOLE-ENTRY MEMBERSHIP, not a substring search.  The collection is a
        // newline-joined list of service ids and membership is a question about
        // ENTRIES; `find()` over the joined bytes would answer a different
        // question: id 10048 would "match" the collection {110048, 10038},
        // which does not contain it, and the leaf would be staged a narrowed
        // file naming an id the collection never held -- one service reading
        // another service's data, silently. The prefix case (1004 inside
        // 10048) is the same hazard.
        //
        // Each entry is trimmed of surrounding blanks and of a trailing CR, so
        // a collection written with CRLF endings or with alignment padding is
        // read the same way as one written without; an empty line is not an
        // entry.  The not-found case narrows to EMPTY.
        bool member = false;
        std::string::size_type entryStart = 0U;
        while (entryStart <= collectionBytes.size() && !member)
        {
            std::string::size_type entryEnd = collectionBytes.find('\n', entryStart);
            if (entryEnd == std::string::npos) entryEnd = collectionBytes.size();

            std::string::size_type from = entryStart;
            std::string::size_type to   = entryEnd;
            while (from < to && isspace(static_cast<unsigned char>(collectionBytes[from])))
            {
                ++from;
            }
            while (to > from && isspace(static_cast<unsigned char>(collectionBytes[to - 1U])))
            {
                --to;
            }
            if (to > from &&
                collectionBytes.compare(from, to - from, serviceIdText) == 0)
            {
                member = true;
            }

            if (entryEnd == collectionBytes.size()) break;
            entryStart = entryEnd + 1U;
        }

        if (member)
        {
            // This subproblem's ID is found in this data collection of
            // subprob IDs.  Therefore limit the final data collection to JUST
            // this subprob ID.
            result.found    = true;
            result.narrowed = serviceIdText;
        }
        else
        {
            // This subproblem's ID is NOT found in this data collection of
            // subprob IDs.  Therefore set the final data collection to be
            // empty.
            result.found    = false;
            result.narrowed = std::string();
        }

        return result;
    }

    //-----------------------------------------------------------------------
    // declaredVariableNames -- called by the graph builder
    // (pf_ProblemGraph_Builder::build()).
    //-----------------------------------------------------------------------
    void declaredVariableNames(
        const std::string&     source,
        std::set<std::string>& names)
    {
        // THE SOURCE IS ONE STREAM OF TOKENS. A declaration is `var NAME...`,
        // and NAME may stand on the line after `var`; text inside a "string"
        // or after a comment mark (# or //, to the line's end) is neither a
        // keyword nor a name. A name is the identifier that follows `var` with
        // nothing but white space between them.
        const auto identifierChar = [](char c)
        {
            return c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
                || (c >= '0' && c <= '9');
        };
        bool afterVar = false;
        std::size_t i = 0;
        const std::size_t n = source.size();
        while (i < n)
        {
            const char c = source[i];
            if (c == '#' || (c == '/' && i + 1 < n && source[i + 1] == '/'))
            {
                while (i < n && source[i] != '\n') ++i;
                continue;
            }
            if (c == '"')
            {
                ++i;
                while (i < n && source[i] != '"')
                {
                    if (source[i] == '\\' && i + 1 < n) ++i;
                    ++i;
                }
                ++i;
                afterVar = false;
                continue;
            }
            if (identifierChar(c))
            {
                std::size_t j = i;
                while (j < n && identifierChar(source[j])) ++j;
                const std::string word = source.substr(i, j - i);
                if (afterVar)
                {
                    names.insert(word);
                    afterVar = false;
                }
                else
                {
                    afterVar = (word == "var");
                }
                i = j;
                continue;
            }
            if (c != ' ' && c != '\t' && c != '\n' && c != '\r') afterVar = false;
            ++i;
        }
    }
}
