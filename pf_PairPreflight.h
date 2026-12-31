//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_PairPreflight.h -- THE PAIR PRE-FLIGHT'S RULE: is every parent-and-child
// pair connected both ways?
//
// A master prices a child over two TCP links of the data transport, one
// opened by each process toward the other's listener. A PERMANENT PAIR MISS
// is a pair that holds at most one of the two after stand-up: seen in 5
// of 20 stand-ups at transport priority 63, and once more at priority 0 in
// one of the two 82-service stand-ups made across two hosts before this check
// existed (a feeder with no connection to one of its own leaves). The
// services' own repair acts at the master's first request, INSIDE the
// submission (30 s of waiting, the writer re-created, the child restarted: 56
// s), and the next submission of that constellation then failed. So the check
// is made BEFORE anything is submitted, and an incomplete pair's child is
// restarted while nothing has been asked of it yet.
//
// THE RULE (complete()). A pair is COMPLETE when the parent's process holds an
// established connection to a listener of the child's process and the child's
// process holds one to a listener of the parent's.
//
// THE PAIRS it is asked of: every parent and child of the document (a price
// travels on that pair) AND the OverallProblem service with every master and
// leaf (a module travels on that one). The second kind is here because it can be
// met: an 82-service stand-up can leave the OverallProblem service with no link to
// one of its 64 leaves, the module's own gate named it 30 s into the
// submission (transport.module_unmatched), and the submission ended there.
//
// THE PROCEDURE its owner runs (the conductor's supervisor; a test harness
// has a copy, tests/e2e/pair_preflight.py, that reads the same tables): once
// every service is registered, read the socket tables once a second; a pair
// still incomplete after pf.hosting.pair_preflight_wait_s (default 15) has
// its CHILD restarted, once per child, and the tables are read again for up
// to pf.hosting.pair_preflight_repair_s (default 60). Whatever the end, the
// deployment goes on (the services' own gates stand behind it) and the record
// says what is found.
//
// TWO READERS OF A SOCKET TABLE, one result type:
//   fromProc()    this host's table for given pids, read from /proc: each
//                 pid's socket inodes (/proc/<pid>/fd) joined with
//                 /proc/net/tcp and tcp6 (state, addresses, inode).
//   fromSsText()  the text `ss -Htanp` prints (what the harness's copy reads),
//                 so one table can be judged by both and must agree.
//
// DDS-free: the standard library and POSIX.

#pragma once

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include <dirent.h>
#include <unistd.h>

/** One process's sockets: the ports it listens on, and the (address, port) each of its connections reaches. */
struct pf_ProcessSockets
{
    std::set<int> listening;
    std::set<std::pair<std::string, int>> peers;
};

/** One pair that is not complete, and which link it lacks. */
struct pf_PairMissing
{
    std::string parent;
    std::string child;
    /** parent_to_child | child_to_parent | both | process (one of the two has no row in the table). */
    std::string lacks;
};

namespace pf_PairPreflight
{

/** One host's table: pid -> its sockets, and the addresses the host's own connections are made from. */
struct Table
{
    std::map<long, pf_ProcessSockets> rows;
    std::set<std::string> addresses;
};

/**
 * Does \p from hold a connection to a listener of \p to? A port number alone
 * could name a listener of another host (every host draws its ports from the
 * same range), so the connection's peer address must be one this host uses.
 */
inline bool linked(const Table& table, long from, long to)
{
    const std::map<long, pf_ProcessSockets>::const_iterator a = table.rows.find(from);
    const std::map<long, pf_ProcessSockets>::const_iterator b = table.rows.find(to);
    if (a == table.rows.end() || b == table.rows.end()) return false;
    for (const std::pair<std::string, int>& peer : a->second.peers)
    {
        if (b->second.listening.count(peer.second) == 0U) continue;
        if (table.addresses.empty() || table.addresses.count(peer.first) != 0U) return true;
    }
    return false;
}

/**
 * The pairs of \p pairs (parent name, child name) that are not complete,
 * with \p pidOf giving each name's process. A name with no pid, or a pid
 * with no row, lacks `process`.
 */
inline std::vector<pf_PairMissing> incomplete(
    const std::vector<std::pair<std::string, std::string>>& pairs,
    const std::map<std::string, long>& pidOf,
    const Table& table)
{
    std::vector<pf_PairMissing> missing;
    for (const std::pair<std::string, std::string>& pair : pairs)
    {
        const std::map<std::string, long>::const_iterator parent = pidOf.find(pair.first);
        const std::map<std::string, long>::const_iterator child = pidOf.find(pair.second);
        if (parent == pidOf.end() || child == pidOf.end() ||
            table.rows.find(parent->second) == table.rows.end() || table.rows.find(child->second) == table.rows.end())
        {
            missing.push_back({pair.first, pair.second, "process"});
            continue;
        }
        const bool down = linked(table, parent->second, child->second);
        const bool up = linked(table, child->second, parent->second);
        if (down && up) continue;
        missing.push_back({pair.first, pair.second,
                           !down && !up ? "both" : (!down ? "parent_to_child" : "child_to_parent")});
    }
    return missing;
}

/** The table `ss -Htanp` prints, one socket per line (LISTEN and ESTAB rows of processes it names). */
inline Table fromSsText(const std::string& text)
{
    Table table;
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line))
    {
        std::istringstream words(line);
        std::string state, recvQ, sendQ, local, peer;
        if (!(words >> state >> recvQ >> sendQ >> local >> peer)) continue;
        if (state != "LISTEN" && state != "ESTAB") continue;
        const std::string::size_type pidAt = line.find("pid=");
        if (pidAt == std::string::npos) continue;
        const long pid = std::atol(line.c_str() + pidAt + 4U);
        const std::string::size_type localColon = local.rfind(':');
        const std::string::size_type peerColon = peer.rfind(':');
        if (localColon == std::string::npos || peerColon == std::string::npos) continue;
        if (state == "LISTEN")
        {
            table.rows[pid].listening.insert(std::atoi(local.c_str() + localColon + 1U));
        }
        else
        {
            table.rows[pid].peers.insert(
                std::make_pair(peer.substr(0U, peerColon), std::atoi(peer.c_str() + peerColon + 1U)));
            table.addresses.insert(local.substr(0U, localColon));
        }
    }
    return table;
}

/** The inodes of \p pid's open sockets (/proc/<pid>/fd -> `socket:[<inode>]`). */
inline std::set<unsigned long> socketInodesOf(long pid)
{
    std::set<unsigned long> inodes;
    const std::string directory = "/proc/" + std::to_string(pid) + "/fd";
    DIR* const dir = ::opendir(directory.c_str());
    if (dir == nullptr) return inodes;
    while (const struct dirent* const entry = ::readdir(dir))
    {
        if (entry->d_name[0] == '.') continue;
        char target[128] = {0};
        const std::string path = directory + "/" + entry->d_name;
        const ssize_t length = ::readlink(path.c_str(), target, sizeof(target) - 1U);
        if (length <= 9) continue;
        const std::string link(target, static_cast<std::size_t>(length));
        if (link.compare(0U, 8U, "socket:[") != 0) continue;
        inodes.insert(std::strtoul(link.c_str() + 8U, nullptr, 10));
    }
    ::closedir(dir);
    return inodes;
}

/**
 * One line of /proc/net/tcp or tcp6 into (state, local address text, local
 * port, peer address text, peer port, inode). False for the header or a short
 * line. The addresses are the kernel's hex text, compared only with each
 * other.
 */
inline bool parseProcTcpLine(
    const std::string& line,
    int& state,
    std::string& localAddress,
    int& localPort,
    std::string& peerAddress,
    int& peerPort,
    unsigned long& inode)
{
    std::istringstream words(line);
    std::string slot, local, remote, stateText;
    if (!(words >> slot >> local >> remote >> stateText)) return false;
    if (slot.empty() || slot[slot.size() - 1U] != ':') return false;
    const std::string::size_type localColon = local.rfind(':');
    const std::string::size_type remoteColon = remote.rfind(':');
    if (localColon == std::string::npos || remoteColon == std::string::npos) return false;
    localPort = static_cast<int>(std::strtol(local.c_str() + localColon + 1U, nullptr, 16));
    peerPort = static_cast<int>(std::strtol(remote.c_str() + remoteColon + 1U, nullptr, 16));
    peerAddress = remote.substr(0U, remoteColon);
    localAddress = local.substr(0U, localColon);
    state = static_cast<int>(std::strtol(stateText.c_str(), nullptr, 16));
    // tx_queue:rx_queue  tr:tm->when  retrnsmt  uid  timeout  inode
    std::string field;
    for (int skip = 0; skip < 5; ++skip)
    {
        if (!(words >> field)) return false;
    }
    if (!(words >> field)) return false;
    inode = std::strtoul(field.c_str(), nullptr, 10);
    return true;
}

/** This host's table for \p pids, from /proc (TCP state 1 = established, 10 = listening). */
inline Table fromProc(const std::vector<long>& pids)
{
    std::map<unsigned long, long> pidOfInode;
    Table table;
    for (const long pid : pids)
    {
        for (const unsigned long inode : socketInodesOf(pid)) pidOfInode[inode] = pid;
        table.rows[pid];   // a row for every process asked about, sockets or none
    }
    for (const char* const path : {"/proc/net/tcp", "/proc/net/tcp6"})
    {
        std::ifstream file(path);
        std::string line;
        while (std::getline(file, line))
        {
            int state = 0, localPort = 0, peerPort = 0;
            std::string localAddress, peerAddress;
            unsigned long inode = 0UL;
            if (!parseProcTcpLine(line, state, localAddress, localPort, peerAddress, peerPort, inode)) continue;
            const std::map<unsigned long, long>::const_iterator owner = pidOfInode.find(inode);
            if (owner == pidOfInode.end()) continue;
            if (state == 10) table.rows[owner->second].listening.insert(localPort);
            else if (state == 1)
            {
                table.rows[owner->second].peers.insert(std::make_pair(peerAddress, peerPort));
                table.addresses.insert(localAddress);
            }
        }
    }
    return table;
}

} // namespace pf_PairPreflight
