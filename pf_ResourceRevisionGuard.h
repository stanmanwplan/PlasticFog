//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_ResourceRevisionGuard.h -- whether a selective update of a resource leaf must wait for its parent's end of the
// campaign the leaf serves: a resource leaf answers rounds of one cut campaign, and a model replaced between two of
// them would let the parent combine cuts of two revisions.

#ifndef PF_RESOURCE_REVISION_GUARD_H
#define PF_RESOURCE_REVISION_GUARD_H

inline bool pf_ResourceUpdateRequiresParentEnd(
    bool pf_ResourceMode,
    bool pf_SelectiveUpdate,
    bool pf_HasServedCampaign,
    bool pf_ParentEndedCampaign)
{
    return pf_ResourceMode && pf_SelectiveUpdate && pf_HasServedCampaign
        && !pf_ParentEndedCampaign;
}

#endif