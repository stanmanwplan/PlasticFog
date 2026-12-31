//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_TransportRtps.h -- THE RTPS DISCOVERY FORM: the configuration file a
// process is started with under pf.transport.discovery=rtps, and the peers.
//
// TWO FORMS, one text each (rtpsIniText()):
//
//   MULTICAST (no peers file; one host). The participants find each other on
//   SPDP's multicast group:
//
//       [common]
//       DCPSDefaultDiscovery=pf_rtps
//
//       [rtps_discovery/pf_rtps]
//       DG=2
//       PG=2
//       ResendPeriod=1
//
//   UNICAST PEERS (pf.transport.peers names a file; one host or several). Every
//   endpoint is pinned to the host's own address, the SPDP unicast port is
//   taken by the RTPS formula, and every host's ports are named as peers, so
//   nothing rests on multicast crossing a network:
//
//       [common]
//       DCPSDefaultDiscovery=pf_rtps
//       DCPSGlobalTransportConfig=$file
//
//       [rtps_discovery/pf_rtps]
//       DG=2
//       PG=2
//       ResendPeriod=1
//       SpdpPortMode=probe
//       SpdpLocalAddress=<this host's address>
//       SedpLocalAddress=<this host's address>:
//       SpdpSendAddrs=<address>:<port>,...
//
//       [transport/pf_tcp]
//       transport_type=tcp
//       local_address=<this host's address>:
//
// THE DATA TRANSPORT IS TCP in both (every service links OpenDDS's TCP
// transport, whose instance is the default one); the writers are at transport
// priority 0 (pf_Config.h), without which no association completes.
//
// THE PEERS FILE (pf.transport.peers): one host per line,
//
//       <address> <participants>
//
// `#` starts a comment. A host's SPDP unicast ports are
//
//       7400 + DG x domain + 10 + PG x k,      k = 0, 1, 2, ...
//
// (PB 7400, d1 10, PG 2), one per participant in the order they come up, and
// SpdpSendAddrs names the first (participants + 12) of every host, its own
// included: the margin covers the processes a count of services leaves out
// (the Register, the OverallProblem service, an application or two) and a
// restarted service's new participant. WHY A FILE: the peers are one line of
// the configuration, and ACE's reader cuts a line at 4,095 characters, about
// 225 addresses; a longer line is refused here by name rather than cut there.
//
// DG = 2 keeps 7400 + DG x domain inside 16 bits for every domain below
// 29,000 (the default 250 does not at domain 233 and above); ResendPeriod = 1
// because the default 30 s makes a stand-up about four times slower.
//
// DDS-free.

#pragma once

#include <cstdlib>
#include <sstream>
#include <string>
#include <vector>

/** One line of a peers file. */
struct pf_RtpsPeerHost
{
    std::string address;
    int participants = 0;
};

namespace pf_TransportRtps
{

inline constexpr int kPortBase = 7400;
inline constexpr int kUnicastOffset = 10;      // d1
inline constexpr int kParticipantGain = 2;     // PG
inline constexpr int kPeerMargin = 12;
inline constexpr std::size_t kIniLineLimit = 4095U;
/** One SPDP announcement on the wire, in bytes, as two hosts measured it
 *  (302 and 335 through one interface at 4,760 and 4,796 announcements a second). */
inline constexpr int kAnnouncementBytes = 320;

/** The SPDP unicast port of a host's k-th participant. */
inline int spdpUnicastPort(int domain, int domainGain, int k)
{
    return kPortBase + domainGain * domain + kUnicastOffset + kParticipantGain * k;
}

/** Read a peers file's text. False with the first defect by name. */
inline bool parsePeers(const std::string& text, std::vector<pf_RtpsPeerHost>& hosts, std::string& error)
{
    hosts.clear();
    std::istringstream lines(text);
    std::string line;
    int number = 0;
    while (std::getline(lines, line))
    {
        ++number;
        const std::string::size_type hash = line.find('#');
        if (hash != std::string::npos) line.erase(hash);
        std::istringstream words(line);
        std::string address, count, extra;
        if (!(words >> address)) continue;
        if (!(words >> count) || (words >> extra))
        {
            error = "peers line " + std::to_string(number) + " is not `<address> <participants>`";
            return false;
        }
        if (count.find_first_not_of("0123456789") != std::string::npos || count.size() > 6U)
        {
            error = "peers line " + std::to_string(number) + ": the participant count '" + count +
                    "' is not a whole number";
            return false;
        }
        if (address.find_first_of(":,;= ") != std::string::npos)
        {
            error = "peers line " + std::to_string(number) + ": the address '" + address +
                    "' carries a separator";
            return false;
        }
        pf_RtpsPeerHost host;
        host.address = address;
        host.participants = std::atoi(count.c_str());
        hosts.push_back(host);
    }
    if (hosts.empty())
    {
        error = "the peers file names no host";
        return false;
    }
    return true;
}

/** The SpdpSendAddrs value: every host's first (participants + margin) ports. */
inline std::string sendAddrs(const std::vector<pf_RtpsPeerHost>& hosts, int domain, int domainGain)
{
    std::string peers;
    for (const pf_RtpsPeerHost& host : hosts)
    {
        const int count = host.participants + kPeerMargin;
        for (int k = 0; k < count; ++k)
        {
            if (!peers.empty()) peers += ",";
            peers += host.address + ":" + std::to_string(spdpUnicastPort(domain, domainGain, k));
        }
    }
    return peers;
}

/** How many addresses SpdpSendAddrs names. */
inline long peerAddressCount(const std::vector<pf_RtpsPeerHost>& hosts)
{
    long count = 0L;
    for (const pf_RtpsPeerHost& host : hosts) count += host.participants + kPeerMargin;
    return count;
}

/**
 * The configuration file's text. \p localAddress empty and \p hosts empty: the
 * multicast form. Otherwise the unicast-peers form for the host at
 * \p localAddress. \p debugLevel > 0 adds OpenDDS's DCPSDebugLevel (a
 * diagnostic). False with the defect by name: a peers form with no local
 * address, or a peers line ACE's reader would cut.
 */
inline bool rtpsIniText(
    int domain,
    int domainGain,
    int resendPeriodSeconds,
    const std::string& localAddress,
    const std::vector<pf_RtpsPeerHost>& hosts,
    int debugLevel,
    std::string& text,
    std::string& error)
{
    const bool peersForm = !hosts.empty();
    if (peersForm && localAddress.empty())
    {
        error = "the unicast-peers form needs this host's own address (a line of the peers file)";
        return false;
    }
    // a port is sixteen bits: the last one this configuration names must be one
    int lastParticipant = 0;
    for (const pf_RtpsPeerHost& host : hosts)
    {
        if (host.participants + kPeerMargin - 1 > lastParticipant) lastParticipant = host.participants + kPeerMargin - 1;
    }
    const long long lastPort = static_cast<long long>(kPortBase) + static_cast<long long>(domainGain) * domain
                               + kUnicastOffset + static_cast<long long>(kParticipantGain) * lastParticipant;
    if (lastPort > 65535LL)
    {
        error = "domain " + std::to_string(domain) + " at domain gain " + std::to_string(domainGain) +
                " puts its ports past 65535 (port " + std::to_string(lastPort) +
                "); a smaller pf.transport.domain_gain keeps them below";
        return false;
    }
    std::ostringstream out;
    out << "[common]\n"
        << "DCPSDefaultDiscovery=pf_rtps\n";
    if (debugLevel > 0) out << "DCPSDebugLevel=" << debugLevel << "\n";
    if (peersForm) out << "DCPSGlobalTransportConfig=$file\n";
    out << "\n"
        << "[rtps_discovery/pf_rtps]\n"
        << "DG=" << domainGain << "\n"
        << "PG=" << kParticipantGain << "\n"
        << "ResendPeriod=" << resendPeriodSeconds << "\n";
    if (peersForm)
    {
        const std::string peerLine = "SpdpSendAddrs=" + sendAddrs(hosts, domain, domainGain);
        if (peerLine.size() > kIniLineLimit)
        {
            error = "the peers make a configuration line of " + std::to_string(peerLine.size()) +
                    " characters (" + std::to_string(peerAddressCount(hosts)) +
                    " addresses); a line is cut at " + std::to_string(kIniLineLimit) +
                    " characters when it is read, so these peers cannot be named on one line";
            return false;
        }
        out << "SpdpPortMode=probe\n"
            << "SpdpLocalAddress=" << localAddress << "\n"
            << "SedpLocalAddress=" << localAddress << ":\n"
            << peerLine << "\n"
            << "\n"
            << "[transport/pf_tcp]\n"
            << "transport_type=tcp\n"
            << "local_address=" << localAddress << ":\n";
    }
    text = out.str();
    return true;
}

/**
 * The announcement rate a participant started with \p iniText adds to its
 * host's network, in bytes per second: (the addresses it announces itself to)
 * x kAnnouncementBytes / ResendPeriod. One address under the multicast form
 * (the group). 0 when the text is not an RTPS discovery file (the repository).
 */
inline double discoveryBytesPerSecond(const std::string& iniText)
{
    if (iniText.find("[rtps_discovery/") == std::string::npos) return 0.0;
    long addresses = 1L;
    double period = 30.0;
    std::istringstream lines(iniText);
    std::string line;
    while (std::getline(lines, line))
    {
        if (line.compare(0U, 14U, "SpdpSendAddrs=") == 0)
        {
            addresses = 1L;
            for (const char c : line) if (c == ',') ++addresses;
        }
        else if (line.compare(0U, 13U, "ResendPeriod=") == 0)
        {
            const double parsed = std::atof(line.c_str() + 13);
            if (parsed > 0.0) period = parsed;
        }
    }
    return static_cast<double>(addresses) * static_cast<double>(kAnnouncementBytes) / period;
}

} // namespace pf_TransportRtps
