//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

/**
 * RULES OF THE APPLICATION'S SIDE (pf_App: pf_Submit_Flow.cpp), each one a
 * function of plain values so that the flow and a unit test call the same
 * code: what the console says of an envelope, which variables the results
 * document keeps, what a status record does to a node's run state, which
 * services an update and a command address, and which masters the submission
 * gate waits for.
 *
 * Nothing here touches the transport.
 */

#include "pf_ProblemInput.h"
#include "pf_Results_Types.h"
#include "pf_RuntimeTopology.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

//---------------------------------------------------------------------------
// THE CONSOLE'S NUMBERS. The wire keeps 0.0 for an objective, a bound or a gap
// the solve did not produce and marks the field absent (`absent=<field>,...`,
// pf_ResultsEnvelope::marksAbsent()). The results document writes `null` for
// such a field; the console writes `none`. A printed 0 is a zero the solve
// produced.
//---------------------------------------------------------------------------
inline std::string pf_ConsoleNumber(const pf_ResultsEnvelope& envelope, const std::string& field, double value)
{
    if (envelope.marksAbsent(field)) return "none";
    std::ostringstream text;
    text << value;
    return text.str();
}

//---------------------------------------------------------------------------
// THE CONSOLE'S ACCOUNT OF DEGRADED BLOCKS. A degradedBlocks entry records
// that a block's subproblem service did not answer a round, and why. It does
// not record what is done in its place: the master may have priced the block
// on its own copy, left it on the columns it already held, ended the campaign
// by its policy, or taken the block's infeasibility as a verdict -- and it
// says which in the envelope's notes, one sentence a block. So the account
// states what the entries state and points at the notes; it never says of
// every block that it is priced locally.
//---------------------------------------------------------------------------
inline std::string pf_ConsoleDegradedAccount(const pf_ResultsEnvelope& envelope)
{
    if (envelope.degradedBlocks.empty()) return std::string();
    std::ostringstream text;
    text << "  DEGRADED: " << envelope.degradedBlocks.size()
         << " block(s) were not answered by their subproblem service"
         << " (what was done for each is in the notes below):\n";
    for (const pf_ResultsDegradation& block : envelope.degradedBlocks)
    {
        text << "    block " << block.blockId
             << " (subproblem service " << block.subproblemServiceId
             << "): " << block.reason << "\n";
    }
    return text.str();
}

//---------------------------------------------------------------------------
// THE RESULTS DOCUMENT'S VARIABLE FILTER. A declared name keeps a received
// variable when the received name is that name or begins with it (a declared
// family `x` keeps `x#1#2`), and when the received name is the solver's
// ABBREVIATION of a name that begins with it: the model compiler shortens a
// long name to a stem, `@` and a number (PATH_LENGTHS$10058 is PATH_L@0 in
// the solver), so a received `<stem>@<number>` is kept by every declared name
// that begins with its stem. The abbreviation keeps the stem alone, so a
// second family with the same stem is kept with it: the filter shows more
// before it drops a variable that is asked for.
//---------------------------------------------------------------------------
inline bool pf_VariableFilterKeeps(const std::string& received, const std::string& declared)
{
    if (declared.empty()) return false;
    if (received.compare(0U, declared.size(), declared) == 0) return true;
    const std::size_t at = received.rfind('@');
    if (at == std::string::npos || at == 0U || at + 1U >= received.size()) return false;
    for (std::size_t i = at + 1U; i < received.size(); ++i)
    {
        const char c = received[i];
        const bool hexDigit = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
        if (!hexDigit) return false;
    }
    return declared.size() > at && declared.compare(0U, at, received, 0U, at) == 0;
}

inline std::vector<pf_ResultsVariable> pf_ApplyVariableFilter(
    const std::vector<pf_ResultsVariable>& primalValues,
    const std::vector<std::string>& variableFilter)
{
    if (variableFilter.empty()) return primalValues;

    std::vector<pf_ResultsVariable> kept;
    for (const pf_ResultsVariable& variable : primalValues)
    {
        for (const std::string& wanted : variableFilter)
        {
            if (pf_VariableFilterKeeps(variable.name, wanted))
            {
                kept.push_back(variable);
                break;
            }
        }
    }
    return kept;
}

//---------------------------------------------------------------------------
// WHAT A STATUS RECORD SAYS OF ITS NODE'S RUN STATE. A transport, solver or
// validation record names something that went wrong at the service, and its
// node is Failed. A `state` record is a lifecycle fact, read by its code where
// it is read at all. A `data` record is the service saying what it did with
// something it is sent -- a module of an older revision it rightly refused
// is one -- and the service is unharmed.
//---------------------------------------------------------------------------
inline bool pf_StatusRecordFailsNode(const std::string& category)
{
    return category != "state" && category != "data";
}

//---------------------------------------------------------------------------
// THE PLACEMENTS AN UPDATE KEEPS FROM THE SNAPSHOT. An update does not ask
// the registry again: a role the registry resolved at submission keeps the
// service ids the snapshot recorded for its node. A role the updated
// definition places itself takes nothing from the snapshot -- an explicit
// placement is the definition's own ids, changed by this update or not, and a
// block priced in its master's process has none -- so the modules the update
// publishes, the snapshot it writes and the commands that later follow that
// snapshot all name the same services.
//
// keyOf(nodeId, role) is the placement map's key
// (pf_ProblemGraph_Builder::placementKey).
//---------------------------------------------------------------------------
inline bool pf_UpdateKeepsSnapshotPlacement(pf_PlacementSpec::Mode mode)
{
    return mode != pf_PlacementSpec::Mode::Explicit && mode != pf_PlacementSpec::Mode::Local;
}

template <typename KeyOf>
std::map<std::string, std::vector<std::uint64_t> > pf_PlacementsAnUpdateKeeps(
    const pf_RuntimeTopologySummary& snapshot,
    const pf_ProblemDefinition& updated,
    KeyOf keyOf)
{
    std::map<std::string, std::vector<std::uint64_t> > kept;
    for (const auto& nodeItem : snapshot.nodes)
    {
        const pf_ProblemNodeSpec* const spec = updated.findNode(nodeItem.first);
        if (spec == nullptr) continue;
        for (const auto& serviceItem : spec->services)
        {
            if (!pf_UpdateKeepsSnapshotPlacement(serviceItem.second.placement.mode)) continue;
            kept[keyOf(nodeItem.first, serviceItem.first)] = nodeItem.second.placementServiceIds;
        }
    }
    return kept;
}

/** The service ids the snapshot records for one role: the resolved map's where it has the role, the definition's explicit ids otherwise. */
inline const std::vector<std::uint64_t>& pf_SnapshotRoleIds(
    const std::map<std::string, std::vector<std::uint64_t> >& resolvedPlacements,
    const std::string& key,
    const pf_PlacementSpec& placement)
{
    const std::map<std::string, std::vector<std::uint64_t> >::const_iterator found = resolvedPlacements.find(key);
    return (found != resolvedPlacements.end()) ? found->second : placement.explicitServiceIds;
}

/**
 * The services one node is placed on, each once: the union of its roles' ids (a mid places both halves on one
 * service, so one id can stand under two roles). What the snapshot records for the node, and what an update
 * names as a master's child.
 */
template <typename KeyOf>
std::vector<std::uint64_t> pf_NodeServiceIds(
    const pf_ProblemNodeSpec& node,
    const std::map<std::string, std::vector<std::uint64_t> >& resolvedPlacements,
    KeyOf keyOf)
{
    std::vector<std::uint64_t> ids;
    for (const auto& serviceItem : node.services)
    {
        for (const std::uint64_t serviceId :
             pf_SnapshotRoleIds(resolvedPlacements, keyOf(node.id, serviceItem.first), serviceItem.second.placement))
        {
            if (std::find(ids.begin(), ids.end(), serviceId) == ids.end()) ids.push_back(serviceId);
        }
    }
    return ids;
}

//---------------------------------------------------------------------------
// HOW A COMMAND REACHES A TARGET NODE. A node with placed services is
// addressed at them. A block priced in its master's process has no service of
// its own -- the command reaches it with its master -- so where the command
// came to it by `all` or by applyToChildren it is passed over; where the
// command NAMES it, there is nothing to address and the command is refused,
// as it is for any other node the snapshot records no service for.
//---------------------------------------------------------------------------
enum class pf_CommandTargetRule { Address, PassOverInProcess, PassOverNotItsVerb, Refuse };

inline bool pf_NodeIsPricedInProcess(const pf_ProblemNodeSpec& node)
{
    if (node.services.empty()) return false;
    for (const auto& serviceItem : node.services)
    {
        if (serviceItem.second.placement.mode != pf_PlacementSpec::Mode::Local) return false;
    }
    return true;
}

// start and request_results are a master's: start addresses a master that drives its own solve (a master-side role,
// not a mid, whose solve its parent's pricing drives), request_results one that holds a results envelope (a
// master-side role). The other verbs act on any node's state machine.
inline bool pf_NodeTakesVerb(const pf_ProblemCommand& command, const pf_ProblemNodeSpec& node)
{
    if (command.verb != pf_ProblemCommandVerb::Start && command.verb != pf_ProblemCommandVerb::RequestResults) return true;
    bool masterSide = false;
    for (const auto& serviceItem : node.services)
    {
        if (pf_ProblemInput::serviceRoleIsMasterSide(serviceItem.first)) masterSide = true;
    }
    if (!masterSide) return false;
    return !(command.verb == pf_ProblemCommandVerb::Start && node.role == pf_ProblemNodeRole::Mid);
}

inline pf_CommandTargetRule pf_CommandTargetRuleFor(
    const pf_ProblemCommand& command,
    const pf_ProblemNodeSpec* node,
    bool hasPlacedServices)
{
    const bool named = node != nullptr && !command.targets.all
        && std::find(command.targets.nodeIds.begin(), command.targets.nodeIds.end(), node->id)
               != command.targets.nodeIds.end();
    // A node the command reaches only by `all` or applyToChildren, and that does not take its verb, is passed over; a
    // node the command names is the codec's to refuse (command.start_requires_master_role and its kin).
    if (node != nullptr && !named && !pf_NodeTakesVerb(command, *node)) return pf_CommandTargetRule::PassOverNotItsVerb;
    if (hasPlacedServices) return pf_CommandTargetRule::Address;
    if (node == nullptr || !pf_NodeIsPricedInProcess(*node)) return pf_CommandTargetRule::Refuse;
    return named ? pf_CommandTargetRule::Refuse : pf_CommandTargetRule::PassOverInProcess;
}

//---------------------------------------------------------------------------
// THE IDS A DOCUMENT ASSIGNS ITSELF, each with the node it places there: every
// explicit service id, a local block's id, and those of each alternative --
// the ids the codec's uniqueness rule counts (topology.service_id_duplicate).
// A query placement never takes one: the registry's answer to a query is dealt
// only from the ids the document does not assign (pf_DealQueryIds).
//---------------------------------------------------------------------------
inline void pf_PlacementOwnIds(
    const pf_PlacementSpec& placement,
    const std::string& nodeId,
    std::map<std::uint64_t, std::string>& out)
{
    if (placement.mode == pf_PlacementSpec::Mode::Explicit)
    {
        for (const std::uint64_t id : placement.explicitServiceIds) out.emplace(id, nodeId);
        return;
    }
    if (placement.mode == pf_PlacementSpec::Mode::Local)
    {
        if (placement.localBlockId != 0U) out.emplace(placement.localBlockId, nodeId);
        return;
    }
    for (const pf_PlacementSpec& alternative : placement.alternatives) pf_PlacementOwnIds(alternative, nodeId, out);
}

inline std::map<std::uint64_t, std::string> pf_DocumentOwnIds(const pf_ProblemDefinition& definition)
{
    std::map<std::uint64_t, std::string> out;
    for (const auto& nodeItem : definition.nodes)
    {
        for (const auto& serviceItem : nodeItem.second.services)
        {
            pf_PlacementOwnIds(serviceItem.second.placement, nodeItem.first, out);
        }
    }
    return out;
}

// One query group's answer, dealt: sorted and unique (a reply arrives unordered, and two runs of one problem bind the
// same services), less every id the document assigns itself, each of those returned in `taken` with its node. True
// when exactly `count` remain.
inline bool pf_DealQueryIds(
    std::vector<std::uint64_t> answer,
    const std::map<std::uint64_t, std::string>& ownIds,
    std::size_t count,
    std::vector<std::uint64_t>& dealt,
    std::vector<std::pair<std::uint64_t, std::string>>& taken)
{
    std::sort(answer.begin(), answer.end());
    answer.erase(std::unique(answer.begin(), answer.end()), answer.end());
    dealt.clear();
    taken.clear();
    for (const std::uint64_t id : answer)
    {
        const auto own = ownIds.find(id);
        if (own != ownIds.end())
        {
            taken.emplace_back(id, own->second);
            continue;
        }
        dealt.push_back(id);
    }
    return dealt.size() == count;
}

//---------------------------------------------------------------------------
// THE SERVICES A DOCUMENT PLACES BY ID, ASKED OF THE REGISTER BY ID. An
// explicit placement is not a query, but the services it names must be live
// when the campaign is submitted, as a queried service must be: the
// submission asks the Register for exactly those ids under the liveness
// window -- one request per service type, its ids distinct and ascending, at
// most `perRequest` (the query's count bound) to a request -- and an id the
// answer does not return is missing, reported with every placement naming it.
// An id is asked under the type of its master placement when the document
// places a master role on it -- a mid's service hosts its subproblem role too
// (the mid runtime in the RMP service) -- and under its placements' own type
// otherwise.
//---------------------------------------------------------------------------
struct pf_PlacedServices
{
    std::string typeLetter;                  // the registry type the role runs as
    std::vector<std::uint64_t> serviceIds;   // the ids the placement names
    std::string describe;                    // the placement, as the shortfall's report names it
    bool masterRole = false;                 // the placement is of a master role
};

struct pf_PlacedIdRequest
{
    std::string typeLetter;
    std::string rangeName;                                       // the reply's key: __pf_ids_<type>_<n>__
    std::vector<std::uint64_t> serviceIds;                       // distinct, ascending
    std::map<std::uint64_t, std::vector<std::string>> namedBy;   // each id's placements
};

inline std::vector<pf_PlacedIdRequest> pf_PlacedIdRequests(
    const std::vector<pf_PlacedServices>& placed, std::size_t perRequest = 1024U)
{
    std::map<std::uint64_t, const pf_PlacedServices*> typeFrom;
    std::map<std::uint64_t, std::vector<std::string>> namedBy;
    for (const pf_PlacedServices& placement : placed)
    {
        for (const std::uint64_t id : placement.serviceIds)
        {
            namedBy[id].push_back(placement.describe);
            const pf_PlacedServices*& from = typeFrom[id];
            if (from == nullptr || (placement.masterRole && !from->masterRole)) from = &placement;
        }
    }
    std::map<std::string, std::map<std::uint64_t, std::vector<std::string>>> byType;
    for (const auto& id : typeFrom) byType[id.second->typeLetter][id.first] = namedBy[id.first];
    std::vector<pf_PlacedIdRequest> requests;
    for (const auto& type : byType)
    {
        std::size_t index = 0U;
        for (const auto& id : type.second)
        {
            if (requests.empty() || requests.back().typeLetter != type.first
                || requests.back().serviceIds.size() >= perRequest)
            {
                pf_PlacedIdRequest request;
                request.typeLetter = type.first;
                request.rangeName = "__pf_ids_" + type.first + "_" + std::to_string(index++) + "__";
                requests.push_back(request);
            }
            requests.back().serviceIds.push_back(id.first);
            requests.back().namedBy[id.first] = id.second;
        }
    }
    return requests;
}

// The ids of a by-id request that its answer did not return, ascending.
inline std::vector<std::uint64_t> pf_PlacedIdsMissing(
    const pf_PlacedIdRequest& request, const std::vector<std::uint64_t>& answer)
{
    std::vector<std::uint64_t> missing;
    for (const std::uint64_t id : request.serviceIds)
    {
        if (std::find(answer.begin(), answer.end(), id) == answer.end()) missing.push_back(id);
    }
    return missing;
}

//---------------------------------------------------------------------------
// THE LEGS THE SUBMISSION GATE STILL MISSES, by service id. The gate waits
// for the masters THIS problem placed: each one's results writer (named in
// its USER_DATA) and, where status is required, its status writer and the
// OverallProblem service both ways. A master that is on the domain and is
// not placed by this problem -- another campaign's, an idle one -- is seen by
// the same walk; it is none of the gate's legs, it cannot hold the gate, and
// no restart is asked for it. (A problem whose placement names no master
// keeps every master the walk saw.)
//
// keyOfMaster: the participant key of each master whose results writer is
// seen, and its service id. statusParticipants: the participant keys whose
// status writer is seen.
//---------------------------------------------------------------------------
inline bool pf_GateCountsMaster(const std::set<std::uint64_t>& placedMasters, unsigned long long serviceId)
{
    return placedMasters.empty() || placedMasters.count(static_cast<std::uint64_t>(serviceId)) != 0U;
}

inline std::map<unsigned long long, std::string> pf_GateMissingLegs(
    const std::set<std::uint64_t>& placedMasters,
    const std::set<unsigned long long>& namedResults,
    const std::map<std::string, unsigned long long>& keyOfMaster,
    const std::set<std::string>& statusParticipants,
    bool statusRequired,
    bool overallProblemBothWays,
    unsigned long long overallProblemServiceId)
{
    std::map<unsigned long long, std::string> missing;
    for (const std::uint64_t master : placedMasters)
    {
        if (namedResults.count(static_cast<unsigned long long>(master)) == 0U)
        {
            missing[static_cast<unsigned long long>(master)] += "results,";
        }
    }
    if (statusRequired)
    {
        for (const auto& known : keyOfMaster)
        {
            if (!pf_GateCountsMaster(placedMasters, known.second)) continue;
            if (statusParticipants.find(known.first) == statusParticipants.end()) missing[known.second] += "status,";
        }
        if (!overallProblemBothWays) missing[overallProblemServiceId] += "overall_problem,";
    }
    return missing;
}
