//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_ServiceIdToken -- how a service id is found in a name.
//
//  A service id is found in a name ONLY AS A WHOLE TOKEN: a maximal run of
//  decimal digits equal to the id, bounded by the start or the end of the name
//  or by a non-digit character.  Never as a substring.
//
//  WHY THIS IS ONE FUNCTION IN ONE HEADER.  Three
//  readers route by the ids a name carries, and std::string::find in any of
//  them finds a service id that is a decimal PREFIX of a sibling's inside the
//  sibling's names:
//
//    * the block plan (pf_BlockPlan.cpp): a row or a column goes to the block
//      whose id its full name carries.  With leaves at 1005 and 10058 (ids in
//      ascending order), 1005 would capture every row and column of 10058 --
//      ONE block compiled for two children, the RMP failing data.mapping_failed
//      and the campaign never ending (xxb1-idsub, whose optimum is 5).
//    * the deep review (pf_DeepCheck.cpp, Z22's mirror): with the same
//      substring rule it would refuse xxb1-idsub with
//      zimpl.row_spans_two_children -- the wrong message for a legal document.
//    * the relay loop guard (pf_RmpService_Solver_Manager.cpp): a mid drops a
//      record whose scope already names `subproblem:<its id>`.  A mid at 1048
//      would find `subproblem:1048` inside `subproblem:10480` and drop every
//      relayed record of that descendant as its own echo.
//
//  All three call pf_CarriesIdToken, so the plan, the review and the guard
//  cannot disagree about which names carry which id.
//
//  THE NEEDLE MAY CARRY A PREFIX.  The guard looks for `subproblem:1048`, not
//  for `1048`.  The rule is stated on the needle's EDGES: where the needle
//  begins with a digit, the character before the match must not be a digit;
//  where it ends with a digit, the character after the match must not be one.
//  A bare id is the case in which both edges are digits, which is exactly the
//  whole-token rule above.
//
//  Header-only by design: the plan's unit target links pf_BlockPlan.cpp alone,
//  and this adds no link edge to it or to anything else.
//

#pragma once

#include <string>

namespace pf_ServiceIdToken_detail
{
    inline bool isDecimalDigit(char c)
    {
        return c >= '0' && c <= '9';
    }
}

/**
 * Whether `name` carries `needle` as a whole token: some occurrence of
 * `needle` in `name` that is not continued by a digit on either digit edge.
 *
 *   pf_CarriesIdToken("P0[10058,y1]", "1005")          false
 *   pf_CarriesIdToken("P0[1005,x1]",  "1005")          true
 *   pf_CarriesIdToken("sub000_001_;1005;", "1005")      true
 *   pf_CarriesIdToken("subproblem:1048/subproblem:10480", "subproblem:1048")  true
 *   pf_CarriesIdToken("subproblem:10480", "subproblem:1048")                  false
 *
 * An empty needle is carried by nothing.
 */
inline bool pf_CarriesIdToken(const std::string& name, const std::string& needle)
{
    using pf_ServiceIdToken_detail::isDecimalDigit;

    if (needle.empty()) return false;

    const bool leadingDigit  = isDecimalDigit(needle[0]);
    const bool trailingDigit = isDecimalDigit(needle[needle.size() - 1U]);

    for (std::string::size_type at = name.find(needle);
         at != std::string::npos;
         at = name.find(needle, at + 1U))
    {
        const std::string::size_type end = at + needle.size();
        if (leadingDigit && at > 0U && isDecimalDigit(name[at - 1U])) continue;
        if (trailingDigit && end < name.size() && isDecimalDigit(name[end])) continue;
        return true;
    }
    return false;
}
