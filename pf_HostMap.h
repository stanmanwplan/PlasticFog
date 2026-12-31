//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_HostMap.h -- THE HOST MAP: WHERE each service of a constellation runs.
// The file the key pf.hosting.host_map names (pf_Config.h).
//
//   host <name> address=<A>
//   place <service | id:<service id>> <host name>
//
// `#` starts a comment. `host local address=<A>` is the host the map is read
// on, and is required: under a map every process of that host binds and
// advertises <A> instead of the loopback, which is what lets a process on
// another host reach it. A `place` line names a service by the name its
// launcher knows it by (an instance or a staged directory: `sub7`) or by the
// id its document gives it (`id:10058`), and the host it runs on; a service no
// line names runs on `local`. The Register, the OverallProblem service and the
// submitting application are never placed: they run where the map is read.
//
// THE MAP SAYS WHERE, NOT HOW. How a process is started on another host (an
// ssh prefix, that host's build of the same commit, its run directory) is the
// launcher's own business and is not in this file: the conductor's supervisor
// starts a remote service through pf_Launch from a DEPLOY PROFILE
// (pf_Conductor_DeployProfile.h), and the test harness does it through its own
// PF_E2E_HOST_MAP file. A line of that kind here is refused by name.
//
// WHAT IT IS MEASURED WITH. An 81-service tree of 4,096 devices with
// forty-four of its sixty-four leaves on a second host, and with eight whole
// subtrees there, answered to the digit of its one-host run (the placement
// came from a map of this form); a placement must be computed from the sizes
// MEASURED in the tree being placed (pf_Hosting.h writes them), because a
// service's memory grows with the tree it stands in.
//
// DDS-free.

#pragma once

#include <cstdlib>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

/** A host map as read. */
struct pf_HostMapFile
{
    /** host name -> the address its processes bind and advertise. Holds `local`. */
    std::map<std::string, std::string> addressOf;

    /** (the service's name, or `id:<service id>`) -> host name, in the file's order. */
    std::vector<std::pair<std::string, std::string>> places;
};

namespace pf_HostMap
{

/** Read a host map's text. False with the first defect by name. */
inline bool parse(const std::string& text, pf_HostMapFile& map, std::string& error)
{
    map = pf_HostMapFile();
    std::istringstream lines(text);
    std::string line;
    int number = 0;
    while (std::getline(lines, line))
    {
        ++number;
        const std::string::size_type hash = line.find('#');
        if (hash != std::string::npos) line.erase(hash);
        std::istringstream words(line);
        std::string keyword, first, second, extra;
        if (!(words >> keyword)) continue;
        const std::string where = "host map line " + std::to_string(number);
        if (keyword == "host")
        {
            if (!(words >> first >> second) || (words >> extra) || second.compare(0U, 8U, "address=") != 0 ||
                second.size() == 8U)
            {
                error = where + ": a host line is `host <name> address=<A>` and nothing more (how a host is "
                                "reached -- an ssh prefix, its build, its run directory -- is the launcher's "
                                "own, not the map's)";
                return false;
            }
            if (map.addressOf.find(first) != map.addressOf.end())
            {
                error = where + ": host " + first + " is defined twice";
                return false;
            }
            map.addressOf.emplace(first, second.substr(8U));
        }
        else if (keyword == "place")
        {
            if (!(words >> first >> second) || (words >> extra))
            {
                error = where + ": a place line is `place <service | id:<service id>> <host name>`";
                return false;
            }
            if (first.compare(0U, 3U, "id:") == 0 &&
                (first.size() == 3U || first.find_first_not_of("0123456789", 3U) != std::string::npos))
            {
                error = where + ": `" + first + "` is not `id:<service id>`";
                return false;
            }
            map.places.emplace_back(first, second);
        }
        else if (keyword == "ssh")
        {
            error = where + ": an ssh line says how a host is reached, which is the launcher's own; a host map "
                            "says where a service runs";
            return false;
        }
        else
        {
            error = where + ": unknown line `" + keyword + " ...`; a host map holds host and place lines";
            return false;
        }
    }
    if (map.addressOf.find("local") == map.addressOf.end())
    {
        error = "the host map names no `host local address=<A>`: the address this host's processes bind and advertise";
        return false;
    }
    for (const std::pair<std::string, std::string>& place : map.places)
    {
        if (map.addressOf.find(place.second) == map.addressOf.end())
        {
            error = "the host map places " + place.first + " on " + place.second + ", a host it does not define";
            return false;
        }
    }
    return true;
}

/**
 * The host a service runs on: the last place line that names it, by \p name
 * or -- when \p serviceId is not zero -- by `id:<serviceId>`; `local` when no
 * line names it.
 */
inline std::string hostOf(const pf_HostMapFile& map, const std::string& name, unsigned long long serviceId)
{
    std::string host = "local";
    const std::string byId = "id:" + std::to_string(serviceId);
    for (const std::pair<std::string, std::string>& place : map.places)
    {
        if (place.first == name || (serviceId != 0ULL && place.first == byId)) host = place.second;
    }
    return host;
}

} // namespace pf_HostMap
