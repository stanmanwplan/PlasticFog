//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_StagingPlan_Graph -- the implementation.  See the header for what this
//  is and for why it is not unit-tested.
//
//  EVERY STEP BELOW IS pf_OpService_OverallProblem_Listener::on_data_available's,
//  moved.  The comments that explained WHY each step is the way it is came
//  with it, because they are the record of decisions that were made once and
//  should not have to be made again.
//

#include "pf_StagingPlan_Graph.h"

// The ONE predicate both services and the distribution branch on, so that
// "is this a resource run" cannot be answered three different ways.
#include "pf_ResourceDrive.h"
#include "pf_CanonicalBlockOrder.h"   // the block order's rule
#include "pf_BlockOrderSeed.h"   // the test hook that shuffles the block order

#include <sstream>
#include <algorithm>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

namespace
{
    using pf_StagingPlan::DataItem;
    using pf_StagingPlan::NodeRole;
    using pf_StagingPlan::NodeView;

    /// One master, while the hierarchy is being recovered.
    struct RmpNode
    {
        pf_Rmp_Module*     module_ptr = nullptr;
        unsigned long long serviceId  = 0ULL;

        // Set only for a mid: the parent it prices for, and the
        // subproblem-half module through which it does so.
        pf_Rmp_Module*     parent_ptr       = nullptr;
        unsigned long long parentServiceId  = 0ULL;
        unsigned long long parentModuleId   = 0ULL;
        unsigned long long subHalfModuleId  = 0ULL;
        std::string        subHalfSourceCode;

        unsigned int level = 0U;

        pf_PhysicalNode_Module*              service_ptr = nullptr;
        std::vector<pf_PhysicalNode_Module*> services;
    };
}

namespace pf_StagingPlan_Graph
{
    bool buildStagingInput(pf_Graph* graph, pf_StagingWalk& walk)
    {
        walk.input.nodes.clear();
        walk.input.masterOrder.clear();
        walk.handles.clear();
        walk.status             = WalkStatus::Ok;
        walk.offendingModuleId  = 0ULL;
        walk.peerMasterModuleId = 0ULL;

        if (graph == nullptr)
        {
            walk.status = WalkStatus::NoMasters;
            return true;
        }

        //-------------------------------------------------------------------
        // 1. The masters.
        //
        // There is one per master in the topology: the root, plus one for
        // every mid node.  The hosting service is resolved ONCE, here, rather
        // than at publish time: a child's rmpServiceId has to name the master
        // it reports to, and with more than one master in the graph that value
        // can no longer be read off whichever RMP is published last.
        //-------------------------------------------------------------------
        std::vector<pf_Rmp_Module*> rmpModules = graph->findRmps(pf_Graph::ALL_RMPS);

        if (rmpModules.empty())
        {
            walk.status = WalkStatus::NoMasters;
            return true;
        }

        std::map<unsigned long long, std::size_t> rmpIndexByModuleId;
        std::vector<RmpNode>                      rmpNodes;
        rmpNodes.reserve(rmpModules.size());

        for (std::size_t i = 0; i < rmpModules.size(); ++i)
        {
            RmpNode entry;
            entry.module_ptr = rmpModules[i];

            std::vector<pf_PhysicalNode_Module*> hosts =
                graph->findNodes(pf_Graph::ALL_SERVICES, rmpModules[i]);
            entry.services = hosts;
            if (!hosts.empty())
            {
                entry.serviceId   = hosts.front()->getId();
                entry.service_ptr = hosts.front();
            }

            rmpIndexByModuleId[rmpModules[i]->getId()] = rmpNodes.size();
            rmpNodes.push_back(entry);
        }

        //-------------------------------------------------------------------
        // 2. The mids.
        //
        // A subproblem module that is really a mid's lower half.  Its id maps
        // to the index of the mid's MASTER half, which is the RMP that
        // actually runs in that service.
        //-------------------------------------------------------------------
        std::map<unsigned long long, std::size_t> midIndexBySubHalfId;

        for (std::size_t rmpIdx = 0; rmpIdx < rmpNodes.size(); ++rmpIdx)
        {
            std::vector<pf_Subprob_Module*> children =
                graph->findSubprobs(pf_Graph::ALL_SUBS, rmpNodes[rmpIdx].module_ptr);

            for (std::size_t c = 0; c < children.size(); ++c)
            {
                bool               childIsMidHalf     = false;
                unsigned long long peerMasterModuleId = 0ULL;

                const std::vector<std::pair<std::string, std::string> > childAttributes =
                    children[c]->getAttributes();

                for (std::size_t a = 0; a < childAttributes.size(); ++a)
                {
                    if (childAttributes[a].first == "pf.mid_sub_half"
                        && childAttributes[a].second == "1")
                    {
                        childIsMidHalf = true;
                    }
                    // The role suffix varies with the boundary paradigm, so
                    // the attribute is matched on its prefix.
                    else if (childAttributes[a].first.rfind(
                                 "pf.logical_master_peer_module_id.", 0) == 0)
                    {
                        peerMasterModuleId =
                            strtoull(childAttributes[a].second.c_str(), nullptr, 10);
                    }
                }

                if (!childIsMidHalf) continue;

                const std::map<unsigned long long, std::size_t>::const_iterator peer_it =
                    rmpIndexByModuleId.find(peerMasterModuleId);

                if (peer_it == rmpIndexByModuleId.end())
                {
                    // The graph says this subproblem is a mid's lower half but
                    // its master half is not in the graph.  Publishing it as
                    // an ordinary leaf would hand a subproblem service a model
                    // it cannot solve, so the whole submission is abandoned --
                    // by the CALLER, which is where that decision has always
                    // been made.
                    walk.status             = WalkStatus::MidPeerMissing;
                    walk.offendingModuleId  = children[c]->getId();
                    walk.peerMasterModuleId = peerMasterModuleId;
                    return false;
                }

                RmpNode& mid = rmpNodes[peer_it->second];
                mid.parent_ptr        = rmpNodes[rmpIdx].module_ptr;
                mid.parentModuleId    = rmpNodes[rmpIdx].module_ptr->getId();
                mid.parentServiceId   = rmpNodes[rmpIdx].serviceId;
                mid.subHalfModuleId   = children[c]->getId();
                mid.subHalfSourceCode = children[c]->getSubprobSourceCode();

                midIndexBySubHalfId[children[c]->getId()] = peer_it->second;
            }
        }

        //-------------------------------------------------------------------
        // 3. Depth from the root, walked through the parent links just built.
        //    The bound is the node count, so a cycle cannot spin here.
        //-------------------------------------------------------------------
        for (std::size_t rmpIdx = 0; rmpIdx < rmpNodes.size(); ++rmpIdx)
        {
            unsigned int   depth    = 0U;
            pf_Rmp_Module* walk_ptr = rmpNodes[rmpIdx].parent_ptr;

            while (walk_ptr != nullptr && depth <= rmpNodes.size())
            {
                depth++;
                const std::map<unsigned long long, std::size_t>::const_iterator walk_it =
                    rmpIndexByModuleId.find(walk_ptr->getId());
                if (walk_it == rmpIndexByModuleId.end()) break;
                walk_ptr = rmpNodes[walk_it->second].parent_ptr;
            }
            rmpNodes[rmpIdx].level = depth;
        }

        //-------------------------------------------------------------------
        // 4. Children before parents.  A mid has to be set up and listening on
        //    its upward face before the parent that will price it starts a
        //    solve, and publish order is the only thing this arranges -- the
        //    deferral rules in the solver state machine own the actual race.
        //-------------------------------------------------------------------
        std::vector<std::size_t> publishOrder;
        publishOrder.reserve(rmpNodes.size());
        for (std::size_t rmpIdx = 0; rmpIdx < rmpNodes.size(); ++rmpIdx)
        {
            publishOrder.push_back(rmpIdx);
        }
        std::stable_sort(
            publishOrder.begin(),
            publishOrder.end(),
            [&rmpNodes](std::size_t lhs, std::size_t rhs)
            {
                return rmpNodes[lhs].level > rmpNodes[rhs].level;
            });

        //-------------------------------------------------------------------
        // 5. The view.  Masters first, in findRmps order, so that a master's
        //    node index is its rmpNodes index; then one child node per
        //    (module, service) pair, appended in the walk's own order.
        //-------------------------------------------------------------------
        for (std::size_t rmpIdx = 0; rmpIdx < rmpNodes.size(); ++rmpIdx)
        {
            const RmpNode& node = rmpNodes[rmpIdx];

            NodeView view;
            view.role = (node.parent_ptr != nullptr) ? NodeRole::MidMasterHalf
                                                     : NodeRole::RootMaster;
            view.serviceId   = node.serviceId;
            view.moduleId    = node.module_ptr->getId();
            view.entryName   = node.module_ptr->getRmpSourceCodeFile();
            view.sourceBytes = node.module_ptr->getRmpSourceCode();
            view.level       = node.level;

            view.isMid              = (node.parent_ptr != nullptr);
            view.midSubHalfModuleId = node.subHalfModuleId;
            view.midSubHalfSource   = node.subHalfSourceCode;
            view.parentRmpModuleId  = node.parentModuleId;
            view.parentRmpServiceId = node.parentServiceId;

            NodeHandles handles;
            handles.rmpModule   = node.module_ptr;
            handles.rmpService  = node.service_ptr;
            handles.rmpServices = node.services;

            walk.input.nodes.push_back(view);
            walk.handles.push_back(handles);
        }

        for (std::size_t orderIdx = 0; orderIdx < publishOrder.size(); ++orderIdx)
        {
            const std::size_t rmpIdx = publishOrder[orderIdx];
            walk.input.masterOrder.push_back(rmpIdx);

            std::vector<pf_Subprob_Module*> children =
                graph->findSubprobs(pf_Graph::ALL_SUBS, rmpNodes[rmpIdx].module_ptr);

            //----------------------------------------------------------
            // THE BLOCK ORDER IS A RULE: a master numbers its children's
            // blocks by ascending SERVICE ID -- a number the document states --
            // with the module id as a total tie-break.
            //
            // `findSubprobs` returns the children in the order
            // `Graph::out_neighbors()` holds them, a set of MODULE IDS, and a
            // module id is a hash that takes the PROBLEM ID first: left as it
            // came, every master's block order would be a permutation induced
            // by the problem's NAME, and two instances differing in nothing
            // but their name would run different campaigns.
            //
            // The service id is read the way the walk below reads it:
            // `findNodes(ALL_SERVICES, child)`, whose modules' getId() IS the
            // service id. A child with no service has no placement and no
            // block, which cannot happen for a placed binding and is not made
            // an error here because this adapter decides no byte.
            //
            // THE TEST HOOK PF_TEST_BLOCK_ORDER_SEED=<s>, s > 0, shuffles that
            // order per master (pf_BlockOrderSeed.h), seeded by (s, the
            // master's own service id): a test's way to show that the answer
            // does not depend on the block order.
            //----------------------------------------------------------
            // ONE BLOCK PER PLACEMENT: a child placed on several services is
            // several blocks, each numbered by its own service id -- a module
            // on services 10 and 30 beside one on 20 is 10, 20, 30, not 10, 30, 20.
            struct Placement
            {
                pf_Subprob_Module*      child;
                pf_PhysicalNode_Module* service;
            };
            std::vector<Placement> placements;
            {
                for (std::size_t c = 0; c < children.size(); ++c)
                {
                    const std::vector<pf_PhysicalNode_Module*> svc =
                        graph->findNodes(pf_Graph::ALL_SERVICES, children[c]);
                    for (std::size_t s = 0; s < svc.size(); ++s)
                    {
                        placements.push_back(Placement{children[c], svc[s]});
                    }
                }
                std::stable_sort(
                    placements.begin(),
                    placements.end(),
                    [](const Placement& lhs, const Placement& rhs)
                    {
                        const unsigned long long ls = lhs.service->getId();
                        const unsigned long long rs = rhs.service->getId();
                        if (ls != rs) return ls < rs;
                        return lhs.child->getId() < rhs.child->getId();
                    });

                // THE SHUFFLE: Fisher-Yates downward over the canonical order,
                // one stream per master. Only when s > 0.
                const unsigned long long blockOrderSeed = pf_BlockOrderSeedValue();
                if (blockOrderSeed > 0ULL && placements.size() > 1)
                {
                    unsigned long long state =
                        pf_BlockOrderState(blockOrderSeed, rmpNodes[rmpIdx].serviceId);
                    for (std::size_t i = placements.size() - 1; i > 0; --i)
                    {
                        const std::size_t j = static_cast<std::size_t>(
                            pf_BlockOrderBelow(state, static_cast<unsigned long long>(i + 1)));
                        if (j != i) std::swap(placements[i], placements[j]);
                    }
                }
            }

            // THE RULE'S RECORD, one line per master per walk: the order a run
            // used is evidence, and a shuffled order can be checked against a
            // re-implementation of the same generator.
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cout);
                    pf_record << "PF_BLOCK_ORDER master_service="
                              << rmpNodes[rmpIdx].serviceId
                              << " master_module=" << rmpNodes[rmpIdx].module_ptr->getId()
                              << " seed=" << pf_BlockOrderSeedValue()
                              << " declared=" << (pf_BlockOrderSeedDeclared() ? 1 : 0)
                              << " canonical=" << (pf_CanonicalOrderEnabled() ? 1 : 0)
                              << " blocks=";
                    for (std::size_t p = 0; p < placements.size(); ++p)
                    {
                        pf_record << (p ? "," : "") << placements[p].service->getId();
                    }
                    pf_record << " modules=";
                    for (std::size_t p = 0; p < placements.size(); ++p)
                    {
                        pf_record << (p ? "," : "") << placements[p].child->getId();
                    }
                    pf_record << "\n";
                    std::cout << pf_record.str();
                }
                std::cout.flush();
            }

            for (std::size_t p = 0; p < placements.size(); ++p)
            {
                pf_Subprob_Module* const child = placements[p].child;

                const std::vector<std::pair<std::string, std::string> > childAttributes =
                    child->getAttributes();

                // The paradigm decides which source is
                // published, and it is decided from the CHILD's own
                // attributes, which is the same predicate both services branch
                // on.
                const bool childIsResourceDirected =
                    pf_AttributesSayResourceDirected(childAttributes);

                const bool childIsMidSubHalf =
                    midIndexBySubHalfId.count(child->getId()) != 0;

                // LR -- LOCALITY, read exactly where the paradigm is read and
                // in the same way: off the CHILD's own attributes, through the
                // ONE mark pf_ProblemGraph_Builder::stampLocality() stamps for
                // a placement.local binding.  The engine comes off the same
                // module because the parent that prices this block in-process
                // has no other way to learn it -- a local block reaches no
                // subproblem service, and pf.solver.engine is what a service
                // would have read.  THE ADAPTER DECIDES NO BYTE: it reports
                // two attribute values and pf_StagingPlan does the rest.
                bool        childIsLocal = false;
                std::string childEngine;
                for (std::size_t a = 0; a < childAttributes.size(); ++a)
                {
                    if (childAttributes[a].first == "pf.solve_location"
                        && childAttributes[a].second == "local")
                    {
                        childIsLocal = true;
                    }
                    else if (childAttributes[a].first == "pf.solver.engine")
                    {
                        childEngine = childAttributes[a].second;
                    }
                }

                // What the MASTER carries for this child: every data module
                // the graph attached to it, WHOLE, under the name a master
                // receives it by.
                std::vector<DataItem> masterData;
                {
                    std::vector<pf_DataCollection_Module*> dataFiles =
                        graph->findData(pf_Graph::ALL_DATA_MODULES, child);
                    for (std::size_t d = 0; d < dataFiles.size(); ++d)
                    {
                        DataItem item;
                        item.carriedName =
                            dataFiles[d]->getFilePath() + dataFiles[d]->getFileName();
                        item.bytes        = dataFiles[d]->getData();
                        item.perServiceId = false;
                        masterData.push_back(item);
                    }
                }

                // What the CHILD's own service receives: the non-service-id
                // collections first, then the service-id ones, under the bare
                // names a leaf receives them by.
                std::vector<pf_DataCollection_Module*> leafExcept =
                    graph->findData(pf_Graph::ALL_DATA_MODULES_EXCEPT_SERVICE_IDS, child);
                std::vector<pf_DataCollection_Module*> leafServiceIds =
                    graph->findData(pf_Graph::ALL_DATA_MODULES_SERVICE_IDS, child);

                std::vector<DataItem> leafData;
                for (std::size_t d = 0; d < leafExcept.size(); ++d)
                {
                    DataItem item;
                    item.carriedName  = leafExcept[d]->getFileName();
                    item.bytes        = leafExcept[d]->getData();
                    item.perServiceId = false;
                    leafData.push_back(item);
                }
                for (std::size_t d = 0; d < leafServiceIds.size(); ++d)
                {
                    DataItem item;
                    item.carriedName  = leafServiceIds[d]->getFileName();
                    item.bytes        = leafServiceIds[d]->getData();
                    item.perServiceId = true;
                    leafData.push_back(item);
                }

                // this placement's one service
                const std::vector<pf_PhysicalNode_Module*> childServices(1U, placements[p].service);

                for (std::size_t s = 0; s < childServices.size(); ++s)
                {
                    NodeView view;
                    view.role = childIsMidSubHalf
                                    ? NodeRole::MidSubHalf
                                    : (childIsResourceDirected ? NodeRole::ResourceLeaf
                                                               : NodeRole::PriceLeaf);
                    view.serviceId    = childServices[s]->getId();
                    view.moduleId     = child->getId();
                    view.entryName    = child->getSubprobSourceCodeFile();
                    view.sourceBytes  = child->getSubprobSourceCode();
                    view.rmpModuleId  = rmpNodes[rmpIdx].module_ptr->getId();
                    view.rmpServiceId = rmpNodes[rmpIdx].serviceId;
                    view.level        = rmpNodes[rmpIdx].level + 1U;

                    view.masterCarriedData = masterData;
                    view.leafCarriedData   = leafData;

                    view.solveLocal   = childIsLocal;
                    view.solverEngine = childEngine;

                    NodeHandles handles;
                    handles.childModule             = child;
                    handles.childService            = childServices[s];
                    handles.leafDataExceptServiceIds = leafExcept;
                    handles.leafDataServiceIds       = leafServiceIds;

                    walk.input.nodes[rmpIdx].children.push_back(walk.input.nodes.size());
                    walk.input.nodes.push_back(view);
                    walk.handles.push_back(handles);
                }
            }
        }

        return true;
    }
}
