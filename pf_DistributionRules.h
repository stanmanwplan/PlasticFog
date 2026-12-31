//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_DistributionRules.h -- RULES OF THE DISTRIBUTOR'S ANSWERS, each a function of exactly what it reads, so that the
// OverallProblem service (pf_OpService_OverallProblem_Listener.cpp), the client that reads its answers
// (pf_Submit_Flow.cpp) and a test call the same sentence.

#ifndef PF_DISTRIBUTION_RULES_H
#define PF_DISTRIBUTION_RULES_H

#include <cstdlib>
#include <set>
#include <string>

/** The category a refusal is published under: the one its code names. A `transport.` code is a transport refusal --
 *  a module that could not be written, a module no reader matched -- and every other code a validation refusal. */
inline const char* pf_NackCategoryOf(const std::string& code)
{
    return (code.compare(0U, 10U, "transport.") == 0) ? "transport" : "validation";
}

/** The field of a refusal's detail that says how many modules of the distribution had ALREADY been written to their
 *  services when it is abandoned. */
inline const char* pf_NackWrittenField()
{
    return "written=";
}

/** What a refusal's detail says about modules already written: the count after `written=`, 0 where it says nothing. */
inline unsigned long pf_NackWrittenCount(const std::string& detail)
{
    const std::string field = pf_NackWrittenField();
    std::string::size_type at = detail.find(field);
    while (at != std::string::npos && at != 0U && detail[at - 1U] != ' ' && detail[at - 1U] != ';')
    {
        at = detail.find(field, at + 1U);   // a longer word that ends in the field's letters is not the field
    }
    if (at == std::string::npos) return 0UL;
    return std::strtoul(detail.c_str() + at + field.size(), nullptr, 10);
}

/** What the client says of a refused update. A refusal that came after some of the update's modules were written is
 *  NOT "not delivered": those services hold the new revision's modules while the snapshot stays at the old one. */
inline std::string pf_UpdateRefusalSentence(unsigned long modulesWritten)
{
    if (modulesWritten == 0UL)
    {
        return "the OverallProblem service rejected the update; it was not\n"
               "       delivered and no snapshot was written.";
    }
    return "the OverallProblem service abandoned the update after " + std::to_string(modulesWritten)
        + " of its module(s)\n"
          "       had been written to their services; the update is INCOMPLETE and no snapshot was\n"
          "       written. Send the update again to bring every service of its scope to it.";
}

/** The first module id an update's scope names that the distribution's walk of the graph did not meet; 0 where it met
 *  every one. A scope is answered as distributed only when every module it names is a module of the graph. */
inline unsigned long long pf_ScopeModuleNotMet(const std::set<unsigned long long>& scope, const std::set<unsigned long long>& met)
{
    for (std::set<unsigned long long>::const_iterator it = scope.begin(); it != scope.end(); ++it)
    {
        if (met.count(*it) == 0U) return *it;
    }
    return 0ULL;
}

#endif
