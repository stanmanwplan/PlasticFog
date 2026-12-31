//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_ResourceRevisionGuard_Tests -- a selective update of a resource leaf is refused while the campaign it serves has
// no end from its parent; a parent's abandon, a full submission, a price leaf and a first adoption are not refused.
// The two-point master beside it: revision 1's cut gives 1, revision 2's gives 0.5, and the two mixed give 1.5, an
// answer of neither revision -- the refusal keeps the campaign at 1.

#include "pf_ResourceRevisionGuard.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace
{
void pf_Require(bool pf_Condition, const char* pf_Text)
{
    if (!pf_Condition) throw std::runtime_error(pf_Text);
}

double pf_EnumeratedMaster(bool pf_OldCut, bool pf_NewCut)
{
    double pf_Best = std::numeric_limits<double>::infinity();
    for (int pf_Y = 0; pf_Y <= 1; ++pf_Y)
    {
        double pf_Theta = 0.0;
        if (pf_OldCut) pf_Theta = std::max(pf_Theta, 2.0 - 2.0 * pf_Y);
        if (pf_NewCut) pf_Theta = std::max(pf_Theta, 0.5);
        pf_Best = std::min(pf_Best, pf_Y + pf_Theta);
    }
    return pf_Best;
}
}

int main()
{
    try
    {
        pf_Require(pf_ResourceUpdateRequiresParentEnd(true, true, true, false),
                   "an unfinished resource campaign accepted a selective update");
        pf_Require(!pf_ResourceUpdateRequiresParentEnd(true, true, true, true),
                   "a parent-ended resource campaign refused its update");
        pf_Require(!pf_ResourceUpdateRequiresParentEnd(true, false, true, false),
                   "a full submission was classified as a selective update");
        pf_Require(!pf_ResourceUpdateRequiresParentEnd(false, true, true, false),
                   "a price leaf was given the resource admission rule");
        pf_Require(!pf_ResourceUpdateRequiresParentEnd(true, true, false, false),
                   "a first adoption was classified as a served campaign");

        pf_Require(pf_EnumeratedMaster(true, false) == 1.0,
                   "revision 1 objective differs from its two-point oracle");
        pf_Require(pf_EnumeratedMaster(false, true) == 0.5,
                   "revision 2 objective differs from its two-point oracle");
        pf_Require(pf_EnumeratedMaster(true, true) == 1.5,
                   "the stale-cut control lost the cross-revision witness");

        unsigned int pf_HeldRevision = 1;
        const bool pf_Refused = pf_ResourceUpdateRequiresParentEnd(true, true, true, false);
        if (!pf_Refused) pf_HeldRevision = 2;
        pf_Require(pf_HeldRevision == 1, "the held resource revision changed before its parent ended");
        const double pf_CampaignObjective = pf_EnumeratedMaster(true, pf_HeldRevision == 2);
        pf_Require(pf_CampaignObjective == 1.0, "the campaign solved a mixture of revisions");
        std::cout << "refused=" << (pf_Refused ? 1 : 0)
                  << " held_revision=" << pf_HeldRevision
                  << " unchanged_objective=" << pf_CampaignObjective
                  << " revised_objective=" << pf_EnumeratedMaster(false, true)
                  << " stale_control_objective=" << pf_EnumeratedMaster(true, true) << '\n';
        return 0;
    }
    catch (const std::exception& pf_Error)
    {
        std::cerr << pf_Error.what() << '\n';
        return 1;
    }
}