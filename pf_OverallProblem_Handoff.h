//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include <chrono>
#include <cstdlib>
#include <condition_variable>
#include <exception>
#include <deque>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "pf_SampleHandoffQueue.h"

/**
 * THE OVERALL-PROBLEM SERVICE'S FRONT DOOR.
 *
 * Two pieces, both free of DDS so that pf_OverallProblemHandoff_Tests reaches
 * them without a constellation.
 *
 * THE HANDOFF. The
 * listener's on_data_available() runs on an OpenDDS thread under the DataReader's
 * locks, so it neither reconstructs the graph nor publishes a module or a
 * NACK from there -- a write from a listener is what TSan convicts. The
 * listener only takes the
 * sample and push()es it; the service main waits on the queue, takes what is
 * queued, oldest first, and distributes each sample to the end before it
 * looks at the next. One consumer, so a sample in flight is never overtaken.
 * pf_UtilizeReplyQueue (pf_RegService_Commands_Listener.h) is the pattern:
 * the same guard, the same wake, the same drain. It is not shared because it
 * is a queue of the Register's reply type in a header that pulls in DDS. The
 * queue, pf_SampleHandoffQueue, lives in pf_SampleHandoffQueue.h, which the
 * RMP service's module handoff shares.
 *
 * THE CORRELATION. An OVERALL_PROBLEM has no correlation field. The
 * campaign's CID rides in two places, and the recovery reads them in order:
 *   1. the sample's OWN command sequence -- an update stamps RT and CID on
 *      its cmd_UPDATE beside REV and SCOPE (pf_Submit_Flow.cpp); a first
 *      submission leaves the sequence empty;
 *   2. the graph MAP -- the builder stamps CID on every master module's
 *      command set (pf_ProblemGraph_Builder.cpp, the route carrier: the
 *      root's cmd_SOLVE, a mid's cmd_SETUP), which the map serializes on the
 *      module's header line, the line after `@bm`, as the two tokens
 *      `o CID` and `l <cid>`.
 * The map is read as TEXT, not through the reconstructed graph, so a map the
 * reader throws on still yields its campaign's CID when the module line that
 * carries it is intact. Every master of one submission carries the same CID;
 * the ROOT's line (pf.node_level 0) decides when the map
 * has one, and a disagreement is one diagnostic line. Only a map with no root
 * line and disagreeing masters, or no CID at all (a hand-written map,
 * pf001/pf002), recovers empty, and the NACK then goes out uncorrelated, as a
 * diagnostic. The same line's RT is the NACK's recipient.
 */
/**
 * One master module's header line, as the map serializes it
 * (the line after `@bm`): its level (the builder's pf.node_level; -1 when the
 * line carries none), and the `o CID` / `o RT` route options its command set
 * carries (empty when absent).
 */
struct pf_GraphMapMasterLine
{
    long level = -1;
    std::string correlationId;
    std::string returnTo;
};

/** Every module header line of the map that carries a route option (a master's). */
inline std::vector<pf_GraphMapMasterLine> pf_GraphMapMasterLines(const std::string& completeGraph)
{
    std::vector<pf_GraphMapMasterLine> masters;
    bool afterBeginModule = false;
    std::string::size_type lineStart = 0U;
    while (lineStart < completeGraph.size())
    {
        const std::string::size_type newline = completeGraph.find('\n', lineStart);
        const std::string line = completeGraph.substr(
            lineStart, newline == std::string::npos ? std::string::npos : newline - lineStart);
        lineStart = (newline == std::string::npos) ? completeGraph.size() : newline + 1U;

        if (afterBeginModule)
        {
            // The module header line: comma-separated `<key> <value>` tokens,
            // the way pf_GraphMap::loadGraphMap() splits it.
            std::vector<std::string> tokens;
            std::string::size_type from = 0U;
            while (true)
            {
                const std::string::size_type comma = line.find(',', from);
                tokens.push_back(line.substr(
                    from, comma == std::string::npos ? std::string::npos : comma - from));
                if (comma == std::string::npos) break;
                from = comma + 1U;
            }
            pf_GraphMapMasterLine master;
            bool route = false;
            for (std::size_t i = 0U; i + 1U < tokens.size(); i++)
            {
                const std::string& value = tokens[i + 1U];
                const bool literal = value.size() > 2U && value.rfind("l ", 0U) == 0U;
                if (tokens[i] == "o CID" && literal)
                {
                    master.correlationId = value.substr(2U);
                    route = true;
                }
                else if (tokens[i] == "o RT" && literal)
                {
                    master.returnTo = value.substr(2U);
                    route = true;
                }
                else if (tokens[i] == "a pf.node_level" && value.size() > 2U && value.rfind("2 ", 0U) == 0U)
                {
                    master.level = std::strtol(value.c_str() + 2, nullptr, 10);
                }
            }
            if (route) masters.push_back(master);
        }
        afterBeginModule = (line == "@bm");
    }
    return masters;
}

/**
 * The CID a graph map's master module lines carry. THE ROOT'S
 * CID WINS -- when a master line at level 0 (the root's) is present, its CID is
 * the answer (empty when that line carries none), whatever a mid's line says.
 * A map with no level-0 master line (a hand-written map: pf001, pf002) takes
 * the one value every master line names, or empty when there is
 * none or they disagree.
 */
inline std::string pf_GraphMapCorrelationId(const std::string& completeGraph)
{
    const std::vector<pf_GraphMapMasterLine> masters = pf_GraphMapMasterLines(completeGraph);
    std::set<std::string> found;
    for (const pf_GraphMapMasterLine& master : masters)
    {
        if (master.level == 0L) return master.correlationId;
        if (!master.correlationId.empty()) found.insert(master.correlationId);
    }
    return found.size() == 1U ? *found.begin() : std::string();
}

/**
 * True when the map's master lines name more than one CID -- the
 * one diagnostic line the service writes beside a NACK; never a reason to leave
 * the client waiting.
 */
inline bool pf_GraphMapCorrelationIdsDisagree(const std::string& completeGraph)
{
    std::set<std::string> found;
    for (const pf_GraphMapMasterLine& master : pf_GraphMapMasterLines(completeGraph))
    {
        if (!master.correlationId.empty()) found.insert(master.correlationId);
    }
    return found.size() > 1U;
}

/**
 * The correlation a NACK of this sample carries: the sample's own CID option
 * when it has one, else the map's; empty only when neither yields one.
 */
inline std::string pf_OverallProblemCorrelationId(
    const std::string& sampleCommandCid,
    const std::string& completeGraph)
{
    if (!sampleCommandCid.empty()) return sampleCommandCid;
    return pf_GraphMapCorrelationId(completeGraph);
}

/**
 * THE NACK'S RECIPIENT IS THE SUBMISSION'S RT -- the service id
 * the builder stamps as `RT` beside `CID` (the submitting application's own
 * id): the sample's own RT option (an update's cmd_UPDATE) first, else the
 * root master line's (level 0; else the one value every master line names),
 * else \p fallback (a map whose lines carry no RT).
 */
inline unsigned long long pf_OverallProblemReturnTo(
    const std::string& sampleCommandRt,
    const std::string& completeGraph,
    unsigned long long fallback)
{
    std::string text = sampleCommandRt;
    if (text.empty())
    {
        std::set<std::string> found;
        for (const pf_GraphMapMasterLine& master : pf_GraphMapMasterLines(completeGraph))
        {
            if (master.level == 0L)
            {
                found.clear();
                if (!master.returnTo.empty()) found.insert(master.returnTo);
                break;
            }
            if (!master.returnTo.empty()) found.insert(master.returnTo);
        }
        if (found.size() == 1U) text = *found.begin();
    }
    if (text.empty() || text.find_first_not_of("0123456789") != std::string::npos) return fallback;
    const unsigned long long returnTo = std::strtoull(text.c_str(), nullptr, 10);
    return returnTo != 0ULL ? returnTo : fallback;
}

/**
 * THE GUARDED RECONSTRUCTION. Runs \p reconstruct (the graph-map reader,
 * through pf_Graph::reconstructGraph); a throw, or a nonzero return, becomes
 * ONE call of \p nack with the map reader's own message, and false -- the caller
 * abandons the sample and serves the next. Unguarded, one malformed map would
 * terminate pf_OvrService, and a nonzero return would be a log line and
 * silence.
 */
template <typename Reconstruct, typename Nack>
bool pf_ReconstructOrNack(Reconstruct&& reconstruct, Nack&& nack)
{
    std::string failure;
    try
    {
        const int returnCode = reconstruct();
        if (returnCode == 0) return true;
        failure = "reader_return_code=" + std::to_string(returnCode);
    }
    catch (const std::exception& e)
    {
        failure = std::string("reader_threw=") + e.what();
    }
    catch (...)
    {
        failure = "reader_threw=(not a std::exception)";
    }
    nack(failure);
    return false;
}
