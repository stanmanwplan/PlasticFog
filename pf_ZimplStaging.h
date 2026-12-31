//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_ZimplStaging -- the TEXT rules of the staging chain, in ONE place.
//
//  The OverallProblem listener
//  (pf_OpService_OverallProblem_Listener::on_data_available) and
//  pf_ProblemGraph_Builder.cpp both need the include and marker strippers, and
//  two statements of them disagree on invalid input in measurable ways, which
//  is the whole argument for this file existing.
//
//  Everything here is PURE TEXT.  No DDS type, no DIP type, no module class,
//  no I/O.  That is what lets the listener, the graph builder inside pf_App,
//  and a unit test all reach the same implementation.
//
//  WRITTEN AS MEANT.  An erase to the end of a source is written as one, not
//  as a length computed from a character, and a search result is held in a
//  size_type, as std::string::find returns it.  narrowServiceIds() matches by
//  WHOLE-ENTRY membership, so an id that is a substring of another id in the
//  same collection never matches the wrong entry (pinned by
//  pf_ZimplStaging_Tests and pf_StagingPlan_Tests).
//

#pragma once

#include <set>
#include <string>
#include <vector>

namespace pf_ZimplStaging
{
    /// What stripIncludes() produces: the source with every include LINE gone,
    /// and the quoted filenames it removed, in the order it removed them.
    struct StripIncludesResult
    {
        std::string              source;
        std::vector<std::string> includeFileNames;
    };

    /// Whether the marker regions paired up.  The CALLER decides what an
    /// unmatched begin means, because the two callers decide
    /// differently: the
    /// listener abandons the whole distribution, the builder carries on with
    /// what it has and lets the codec's own marker rules report.
    enum class MarkerStatus
    {
        Ok             = 0,
        UnmatchedBegin = 1
    };

    /// What stripConstraintRegions() produces.  On UnmatchedBegin `source`
    /// holds every region removed BEFORE the unmatched one, which is exactly
    /// what pf_ProblemGraph_Builder's loop left behind when it broke.
    struct StripConstraintsResult
    {
        std::string  source;
        MarkerStatus status;
    };

    /// What narrowServiceIds() produces.
    struct NarrowResult
    {
        std::string narrowed;
        bool        found;
    };

    /**
     * Remove every Zimpl `include` line, collecting the quoted filenames.
     *
     * The rule, unchanged: from a "\ninclude" match, the filename is the text
     * between the next two double quotes, and the WHOLE LINE is erased.  A
     * match with no following newline erases to the end of the source.
     *
     * NOT a parser.  An `include` on the FIRST line of a file is not preceded
     * by a newline and is therefore not matched at all -- that is today's
     * behaviour, it is why Z10 is classed UNCHECKED, and
     * pf_ZimplStaging_Tests pins it as such.
     */
    StripIncludesResult stripIncludes(const std::string& source);

    /**
     * Remove every `#@begin_constraints` .. `#@end_constraints` region,
     * markers included, up to and including the newline that ends the closing
     * marker's line.
     */
    StripConstraintsResult stripConstraintRegions(const std::string& source);

    /**
     * The stub a master hands its price children: stripIncludes() then
     * stripConstraintRegions(), in that order.  What is left is the
     * declaration part of the master, which is precisely the part that becomes
     * the child's prefix.
     *
     * The marker status is not surfaced here, because that is the composition
     * pf_ProblemGraph_Builder has always used and it has always ignored it.
     * A caller that needs the status calls the two halves.
     */
    std::string stubSourceOf(const std::string& masterSource);

    /**
     * What a PRICE child compiles: the master's stub, one newline, the child's
     * own template.  A RESOURCE child is not prefaced at all and does not come
     * through here.
     */
    std::string prefaceChild(
        const std::string& stub,
        const std::string& childSource);

    /**
     * Narrow a `per_service_id` collection to ONE id when it is published to a
     * leaf (rule Z16).
     *
     * The match is WHOLE-ENTRY membership over the newline-separated entries,
     * each trimmed of surrounding blanks and of a trailing CR.  A SUBSTRING
     * search would let a service id that is a substring of another id in the
     * same list match the wrong entry, and the leaf would be staged a narrowed
     * file naming an id its collection never held -- one service reading
     * another service's data, with nothing to say so.  Every fixture id is four
     * or five digits and no pair overlaps, so no lane exercises the hazard; the
     * unit tests pin it.
     *
     * When the id is not found the collection is narrowed to EMPTY.
     */
    NarrowResult narrowServiceIds(
        const std::string& collectionBytes,
        const std::string& serviceIdText);

    /**
     * Every `var <NAME>` declaration in a Zimpl source, as base names, added
     * to `names`.
     *
     * Comment handling matters, because a commented-out declaration is not a
     * declaration: Zimpl comments run from `#` or `//` to end of line. Beyond
     * that this is a token scan and deliberately nothing more -- it recognises
     * the one statement form the convention is stated in, and a source that
     * declares its variables some other way simply contributes no names, which
     * makes the rule silent rather than wrong.
     */
    void declaredVariableNames(
        const std::string&     source,
        std::set<std::string>& names);
}
