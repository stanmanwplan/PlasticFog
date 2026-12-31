//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_RuntimeTopology_RevisionPresence_Tests.cpp -- a runtime topology without a revision is refused as revision-less, never read as revision 0; 0 and 7 written are
// read as written.
#include "pf_RuntimeTopology.h"

#include <iostream>
#include <string>

int main()
{
    const std::string pf_base =
        "{\"schemaVersion\":\"pf.runtime_topology.v1\",\"problemId\":\"p\",\"nodes\":{}}";
    bool pf_all = true;
    for (int pf_case = 0; pf_case != 3; ++pf_case)
    {
        pf_JsonValue pf_document;
        if (!pf_Json::parse(pf_base, pf_document)) return 2;
        if (pf_case == 1) pf_document["revision"] = std::uint64_t(0U);
        if (pf_case == 2) pf_document["revision"] = std::uint64_t(7U);
        pf_RuntimeTopologySummary pf_summary;
        pf_ProblemInput_Report pf_report;
        const pf_Status pf_status = pf_RuntimeTopology::parseValue(pf_document, pf_summary, pf_report);
        const bool pf_ok = static_cast<bool>(pf_status);
        const bool pf_named = pf_status.error().has_value() &&
            pf_status.error()->message == "revision is required; an absent revision is unknown, not zero.";
        std::cout << "case=" << pf_case << " success=" << pf_ok
                  << " revision=" << pf_summary.revision << " required_error=" << pf_named << '\n';
        pf_all = pf_all && (pf_case == 0
            ? !pf_ok && pf_named
            : pf_ok && pf_summary.revision == (pf_case == 1 ? 0U : 7U));
    }
    return pf_all ? 0 : 1;
}
