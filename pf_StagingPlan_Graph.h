//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_StagingPlan_Graph -- THE ADAPTER, and THE ONE WALK.
//
//  This is the RMP hierarchy walk that lived inline in
//  pf_OpService_OverallProblem_Listener::on_data_available: which masters
//  exist, which of them is a mid and whose, how deep each one sits, in what
//  order they are set up, and which (child module, child service) pairs each
//  master associates -- which is the order block numbers are assigned in
//  (pf_RmpService_Rmp_Listener::on_data_available()).
//
//  It reads pf_Graph and the module classes, so it is DDS-TAINTED BY ITS
//  INCLUDES: pf_Graph.h pulls pf_Rmp_Module.h, which pulls ace/Log_Msg.h, and
//  that is a measured fact rather than a policy (see pf_StagingPlan.h).  It is
//  compiled into exactly two targets, pf_OvrService and pf_App.
//
//  IT DECIDES NO BYTE.  Every text rule -- the include strip, the marker
//  strip, the preface, Z51's newline, Z16's narrowing, last-wins -- lives in
//  pf_StagingPlan and pf_ZimplStaging, where a unit test reaches them without
//  a constellation.  This file reads attributes and edges and fills a view.
//
//  IT IS NOT UNIT-TESTED, and that is deliberate rather than an omission: a
//  target that could construct a pf_Graph would need OPENDDS_TARGET_SOURCES,
//  the generated Messenger types and about eleven more translation units.  The
//  walk is judged END TO END instead, by pf_StagingParity (the plan through
//  the real binary) and pf_StagingRedump (the runtime under the dump) against
//  the same frozen goldens, and blocks.txt is what makes its ORDER checkable
//  at all.
//

#pragma once

#include "pf_StagingPlan.h"

#include "pf_Graph.h"

#include <string>
#include <vector>

namespace pf_StagingPlan_Graph
{
    /// The graph objects behind one NodeView, kept on THIS side of the seam so
    /// that pf_StagingPlan never names a module class.  The executor asks for
    /// them by node index.
    struct NodeHandles
    {
        /// Masters.
        pf_Rmp_Module*          rmpModule  = nullptr;
        /// findNodes(ALL_SERVICES, master).front(), which is the one the
        /// hierarchy resolves children against.
        pf_PhysicalNode_Module* rmpService = nullptr;
        /// EVERY service hosting this master.  The listener publishes to all
        /// of them and stamps the mid attributes once per service; no fixture
        /// has more than one, and preserving the loop costs nothing.
        std::vector<pf_PhysicalNode_Module*> rmpServices;

        /// Children -- one entry per (module, service) pair.
        pf_Subprob_Module*      childModule  = nullptr;
        pf_PhysicalNode_Module* childService = nullptr;

        /// Children: the collections the child's own service receives, in the
        /// two groups and the order the listener attaches them.
        std::vector<pf_DataCollection_Module*> leafDataExceptServiceIds;
        std::vector<pf_DataCollection_Module*> leafDataServiceIds;
    };

    enum class WalkStatus
    {
        Ok             = 0,
        /// The graph carries no master module at all.
        NoMasters      = 1,
        /// A subproblem is marked as a mid's lower half but its master peer is
        /// not in the graph, so the hierarchy cannot be resolved.
        MidPeerMissing = 2
    };

    struct pf_StagingWalk
    {
        pf_StagingPlan::pf_StagingInput input;

        /// Parallel to input.nodes.
        std::vector<NodeHandles> handles;

        WalkStatus         status             = WalkStatus::Ok;
        unsigned long long offendingModuleId  = 0ULL;
        unsigned long long peerMasterModuleId = 0ULL;
    };

    /**
     * Walk a reconstructed graph and fill the view.
     *
     * The order this produces is the listener's, step for step:
     *
     *   1. findRmps(ALL_RMPS) -- one master per RMP module, its hosting
     *      service resolved ONCE here rather than at publish time, because a
     *      child's rmpServiceId has to name the master it reports to and with
     *      more than one master in the graph that cannot be read off whichever
     *      RMP is published last.
     *   2. for every master, findSubprobs(ALL_SUBS, master): a child carrying
     *      pf.mid_sub_half = "1" is a mid's lower half, and
     *      pf.logical_master_peer_module_id.<role> names the master half it
     *      belongs to.  The role suffix varies with the boundary paradigm, so
     *      the attribute is matched on its PREFIX.
     *   3. depth from the root through those parent links, bounded by the node
     *      count so a cycle cannot spin.
     *   4. publish order: CHILDREN BEFORE PARENTS, stable_sort on level
     *      descending.  A mid has to be listening on its upward face before
     *      the parent that prices it starts a solve.
     *   5. for every master in that order, for every child in ascending
     *      service-id order (the block order's rule), for every service in
     *      findNodes(ALL_SERVICES, child) order -- one node per pair.  THAT
     *      nesting is the block order.
     *
     * Returns false on WalkStatus::MidPeerMissing, which is the one condition
     * that makes the distribution unresolvable; the caller decides what to do
     * about it, exactly as it does today.  NoMasters is reported through
     * status with a true return, because the listener logs and NACKs it and
     * then falls through harmlessly rather than abandoning.
     */
    bool buildStagingInput(pf_Graph* graph, pf_StagingWalk& walk);
}
