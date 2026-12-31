//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_Config_Tests -- the configuration keys, the RTPS discovery file, the
// peers, and the pair pre-flight's rule.
//
// THE CONTRACTS UNDER TEST.
//
// pf_Config.h. A process that is given nothing runs under every default, and
// the defaults are the measured ones (docs/configuration/
// transport_and_hosting.md). PF_CONFIG is the one door: inline `k=v;k=v` or
// `@file`; an unknown key and a value its key does not take are refused by
// name and leave the default standing; RTPS/UDP data is refused with its
// reason. Transport priority is 0 with no key. A retired variable is named in
// a warning and is not read. The discovery form a launcher uses is the key
// when it is set, the repository when an InfoRepo port is named, else rtps.
// The exact engine's default time limit scales with the rows.
//
// pf_TransportRtps.h. The two forms of the configuration file, byte for byte;
// the SPDP unicast port formula; the peers line refused when the
// configuration reader would cut it (4,095 characters).
//
// pf_PairPreflight.h. A pair is complete when each process holds a connection
// to a listener of the other; the same socket table read as `ss -Htanp`
// prints it gives the verdict tests/e2e/pair_preflight.py gives (the
// `--ss-table` mode prints the verdict for a table file, so a shell test can
// hold the two equal).
//
// pf_HostMap.h. A host map is `host <name> address=<A>` and `place <service |
// id:N> <host>` lines; `local` is required; the last place line that names a
// service wins and a service no line names runs on `local`; HOW a host is
// reached (an ssh line, a path on a host line) is refused by name.
//
// pf_Hosting.h. A process reads its own peak resident memory and peak PSS,
// its clock's rate (1 until a second has passed) and its discovery's
// announcement rate (0 with no configuration file), and writes them in one
// record text.
//
// `pf_Config_Tests --dump` prints `key=default` for every key, which
// tests/tools/config_parity.sh compares with tests/e2e/lib.sh's table;
// `--rtps-ini ...` prints the configuration file's text for the same check.

#include "pf_Config.h"
#include "pf_HostMap.h"
#include "pf_Hosting.h"
#include "pf_PairPreflight.h"
#include "pf_TransportRtps.h"

#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include <unistd.h>

namespace
{

int g_Checks = 0;
int g_Failures = 0;

void check(bool condition, const std::string& what)
{
    g_Checks++;
    if (!condition)
    {
        g_Failures++;
        std::cout << "FAIL  " << what << "\n";
    }
    else
    {
        std::cout << "ok    " << what << "\n";
    }
}

std::string readAll(const std::string& path)
{
    std::ifstream file(path);
    std::ostringstream text;
    text << file.rdbuf();
    return text.str();
}

void testDefaults()
{
    const pf_Config config;
    check(config.get("pf.transport.discovery") == "rtps", "default: pf.transport.discovery=rtps");
    check(config.get("pf.transport.peers").empty(), "default: pf.transport.peers names no file (multicast on one host)");
    check(config.getLong("pf.transport.domain_gain") == 2L, "default: pf.transport.domain_gain=2");
    check(config.getLong("pf.transport.resend_period_s") == 1L, "default: pf.transport.resend_period_s=1");
    check(config.get("pf.transport.data") == "tcp", "default: pf.transport.data=tcp");
    check(config.getLong("pf.gate.results_match_wait_s") == 60L, "default: pf.gate.results_match_wait_s=60");
    check(config.getLong("pf.hosting.pair_preflight_wait_s") == 15L, "default: pf.hosting.pair_preflight_wait_s=15");
    check(config.getLong("pf.hosting.pair_preflight_repair_s") == 60L, "default: pf.hosting.pair_preflight_repair_s=60");
    check(config.getLong("pf.hosting.gather_chunk_bytes") == 2097152L, "default: pf.hosting.gather_chunk_bytes=2097152");
    check(config.getLong("pf.hosting.model_wait_s") == 900L, "default: pf.hosting.model_wait_s=900");
    check(config.getLong("pf.hosting.ready_timeout_s") == 1200L, "default: pf.hosting.ready_timeout_s=1200");
    check(config.get("pf.hosting.host_map").empty(), "default: pf.hosting.host_map names no file");
    check(config.source() == "default" && config.refusals().empty(), "default: source=default, nothing refused");
    check(pf_TransportPriority() == 0, "the rule with no key: transport priority 0");
    check(config.recordText().compare(0U, 24U, "cfg.transport.priority=0") == 0,
          "the record names the rule first: cfg.transport.priority=0");
    check(config.recordText().find(" cfg.hosting.model_wait_s=900") != std::string::npos,
          "the record names a key as cfg.<group>.<name>=<value>");
    check(config.recordOf("pf.gate.results_match_wait_s") == "cfg.gate.results_match_wait_s=60",
          "recordOf: one key's record");
}

void testParse()
{
    pf_Config config;
    config.parse("pf.hosting.model_wait_s=600; pf.transport.discovery = repository ;# a comment\npf.hosting.gather_chunk_bytes=65536");
    check(config.getLong("pf.hosting.model_wait_s") == 600L, "inline: a key is taken");
    check(config.get("pf.transport.discovery") == "repository", "inline: spaces around = and ; are trimmed");
    check(config.getLong("pf.hosting.gather_chunk_bytes") == 65536L, "inline: a newline separates as ; does");
    check(config.isSet("pf.hosting.model_wait_s") && !config.isSet("pf.hosting.ready_timeout_s"),
          "isSet: true for a key PF_CONFIG named, false for one at its default");
    check(config.source() == "inline" && config.refusals().empty(), "inline: source=inline, nothing refused");

    pf_Config refused;
    refused.parse("pf.hosting.no_such_key=1;pf.hosting.model_wait_s=abc;pf.transport.discovery=multicast;"
                  "pf.hosting.ready_timeout_s=0;pf.transport.data=rtps_udp;nonsense");
    check(refused.refusals().size() == 6U, "six defects, six refusals (" + std::to_string(refused.refusals().size()) + ")");
    check(refused.refusals().size() == 6U && refused.refusals()[0] == "key=pf.hosting.no_such_key key_bytes=22 why=unknown_key",
          "an unknown key is refused by name and size");
    check(refused.getLong("pf.hosting.model_wait_s") == 900L, "a value that is not a whole number leaves the default");
    check(refused.get("pf.transport.discovery") == "rtps", "a value outside the key's words leaves the default");
    check(refused.getLong("pf.hosting.ready_timeout_s") == 1200L, "a value outside the key's range leaves the default");
    check(refused.get("pf.transport.data") == "tcp" && refused.refusals().size() == 6U
              && refused.refusals()[4].find("rtps_udp_not_built") != std::string::npos,
          "RTPS/UDP data is refused with its reason");
    check(refused.refusals().size() == 6U && refused.refusals()[5] == "item_bytes=8 why=no_equals_sign",
          "an item with no = is refused by its size, not its text");

    const std::string path = "/tmp/pf_Config_Tests." + std::to_string(::getpid()) + ".cfg";
    {
        std::ofstream file(path);
        file << "# keys\npf.hosting.ready_timeout_s=5\n\npf.gate.results_match_wait_s=0   # the compile-time probe\n";
    }
    pf_Config fromFile;
    fromFile.parse("@" + path);
    check(fromFile.getLong("pf.hosting.ready_timeout_s") == 5L && fromFile.getLong("pf.gate.results_match_wait_s") == 0L,
          "@file: one key=value per line, # comments");
    check(fromFile.source() == "file:" + path, "@file: the source names the file");
    std::remove(path.c_str());
    pf_Config missing;
    missing.parse("@/nonexistent/pf_Config_Tests.cfg");
    check(missing.refusals().size() == 1U && missing.getLong("pf.hosting.model_wait_s") == 900L,
          "@file that cannot be read: refused by name, every default stands");
}

void testDiscoveryRule()
{
    pf_Config plain;
    check(pf_DiscoveryFor(false, plain) == "rtps", "discovery: no key, no InfoRepo port named -> rtps (the default)");
    check(pf_DiscoveryFor(true, plain) == "repository", "discovery: no key, an InfoRepo port named -> repository");
    pf_Config keyedRtps;
    keyedRtps.parse("pf.transport.discovery=rtps");
    check(pf_DiscoveryFor(true, keyedRtps) == "rtps", "discovery: the key rules over a named port");
    pf_Config keyedRepository;
    keyedRepository.parse("pf.transport.discovery=repository");
    check(pf_DiscoveryFor(false, keyedRepository) == "repository", "discovery: the key names the repository with no port named");
}

void testRetired()
{
    // two rows of the retired table, found by what replaced them: the model wait's key, and transport priority 0
    const pf_ConfigRetired* model = nullptr;
    const pf_ConfigRetired* priority = nullptr;
    for (const pf_ConfigRetired& row : pf_ConfigDetail::retired())
    {
        if (std::string(row.replacedBy) == "pf.hosting.model_wait_s") model = &row;
        if (std::string(row.replacedBy).find("transport priority 0") != std::string::npos) priority = &row;
    }
    check(model != nullptr && priority != nullptr, "the retired table holds the model wait's and the transport priority's rows");
    if (model == nullptr || priority == nullptr) return;
    ::setenv(model->variable, "5", 1);
    ::setenv(priority->variable, "63", 1);
    const std::vector<std::string> found = pf_Config::retiredFound();
    bool modelNamed = false, priorityNamed = false;
    for (const std::string& line : found)
    {
        if (line.find(std::string("retired=") + model->variable + " replaced_by=\"pf.hosting.model_wait_s\" default=900") == 0U) modelNamed = true;
        if (line.find(std::string("retired=") + priority->variable + " replaced_by=") == 0U) priorityNamed = true;
    }
    check(modelNamed, "a retired variable in the environment is refused by name with the key that replaced it and its default");
    check(priorityNamed && pf_TransportPriority() == 0, "the retired transport priority set to 63 is refused by name and NOT read: the priority is 0");
    const pf_Config config;   // the defaults: a retired variable never reaches a key
    check(config.getLong("pf.hosting.model_wait_s") == 900L, "a retired variable does not change its key");
    ::unsetenv(model->variable);
    ::unsetenv(priority->variable);
    // a document that names a retired variable is refused by that name, with what replaced it, and its key keeps its default
    pf_Config document;
    document.parse(std::string(model->variable) + "=5");
    bool refused = false;
    for (const std::string& r : document.refusals())
    {
        if (r.find(std::string("retired=") + model->variable) == 0U && r.find("replaced_by=\"pf.hosting.model_wait_s\"") != std::string::npos) refused = true;
    }
    check(refused && document.getLong("pf.hosting.model_wait_s") == 900L, "a document naming a retired variable is refused by that name; its key keeps its default");
}

void testEngineForm()
{
    // HiGHS's measured walls: 5.4 s at 68,204 rows, 236 s at 266,964, 1,388 s at 533,638.
    check(pf_EngineSecondsDefaultFor(68204L) == 300.0, "engine limit: 300 s at 68,204 rows (the floor; HiGHS 5.4 s)");
    const double middle = pf_EngineSecondsDefaultFor(266964L);
    check(middle > 471.9 && middle < 472.1, "engine limit: 472 s at 266,964 rows (twice HiGHS's 236 s): " + std::to_string(middle));
    const double large = pf_EngineSecondsDefaultFor(533638L);
    check(large >= 2.0 * 1388.0 && large < 2.5 * 1388.0,
          "engine limit: at 533,638 rows between 2 and 2.5 times HiGHS's 1,388 s: " + std::to_string(large));
    check(pf_EngineSecondsDefaultFor(0L) == 300.0 && pf_EngineSecondsDefaultFor(1000L) == 300.0,
          "engine limit: never under 300 s");
    std::cout << "      engine limit form: rows 68204 -> " << pf_EngineSecondsDefaultFor(68204L) << " s; 266964 -> " << middle
              << " s; 533638 -> " << large << " s; 1067276 -> " << pf_EngineSecondsDefaultFor(1067276L) << " s\n";
}

void testRtps()
{
    check(pf_TransportRtps::spdpUnicastPort(440, 2, 0) == 8290 && pf_TransportRtps::spdpUnicastPort(440, 2, 3) == 8296,
          "SPDP unicast port: 7400 + DG x domain + 10 + 2 x k (domain 440: 8290, 8296)");
    std::string text, error;
    check(pf_TransportRtps::rtpsIniText(440, 2, 1, "", {}, 0, text, error)
              && text == "[common]\nDCPSDefaultDiscovery=pf_rtps\n\n[rtps_discovery/pf_rtps]\nDG=2\nPG=2\nResendPeriod=1\n",
          "the multicast form, byte for byte");
    check(pf_TransportRtps::discoveryBytesPerSecond(text) == 320.0, "multicast: one announcement a second, 320 bytes");

    std::vector<pf_RtpsPeerHost> hosts;
    check(pf_TransportRtps::parsePeers("# two hosts\n198.51.100.3 2\n198.51.100.4 1   # the second\n", hosts, error)
              && hosts.size() == 2U && hosts[0].address == "198.51.100.3" && hosts[1].participants == 1,
          "a peers file: `<address> <participants>` per host, # comments");
    check(pf_TransportRtps::peerAddressCount(hosts) == 27L, "the peers name (participants + 12) ports per host: 14 + 13");
    check(pf_TransportRtps::rtpsIniText(440, 2, 1, "198.51.100.3", hosts, 0, text, error),
          "the unicast-peers form is written");
    check(text.find("DCPSGlobalTransportConfig=$file\n") != std::string::npos
              && text.find("SpdpPortMode=probe\nSpdpLocalAddress=198.51.100.3\nSedpLocalAddress=198.51.100.3:\nSpdpSendAddrs=198.51.100.3:8290,198.51.100.3:8292,") != std::string::npos
              && text.find(",198.51.100.4:8290,") != std::string::npos
              && text.find("\n[transport/pf_tcp]\ntransport_type=tcp\nlocal_address=198.51.100.3:\n") != std::string::npos,
          "the unicast-peers form: every endpoint pinned, the ports by the formula, TCP data at the address");
    check(pf_TransportRtps::discoveryBytesPerSecond(text) == 27.0 * 320.0,
          "unicast peers: one announcement a second to each of 27 addresses");
    check(!pf_TransportRtps::rtpsIniText(440, 2, 1, "", hosts, 0, text, error) && !error.empty(),
          "a peers form with no local address is refused");
    std::vector<pf_RtpsPeerHost> many;
    many.push_back({"198.51.100.3", 110});
    many.push_back({"198.51.100.4", 110});
    check(!pf_TransportRtps::rtpsIniText(440, 2, 1, "198.51.100.3", many, 0, text, error)
              && error.find("4095") != std::string::npos,
          "244 addresses make a line the reader would cut: refused by name (" + error.substr(0U, 60U) + "...)");
    check(!pf_TransportRtps::parsePeers("198.51.100.3\n", hosts, error), "a peers line with no count is refused");
    check(!pf_TransportRtps::parsePeers("# nothing\n", hosts, error), "a peers file naming no host is refused");
    check(pf_TransportRtps::discoveryBytesPerSecond("[common]\nDCPSInfoRepo=x\n") == 0.0,
          "a file that is not an RTPS discovery file announces nothing");
}

/** A three-process table as `ss -Htanp` prints it: m (pid 100) and c1 (200) hold both links; m and c2 (300) lack m -> c2. */
const char* const kSsTable =
    "LISTEN 0      5      198.51.100.3:45001     0.0.0.0:*     users:((\"pf_RmpService\",pid=100,fd=30))\n"
    "LISTEN 0      5      198.51.100.3:45002     0.0.0.0:*     users:((\"pf_SubService\",pid=200,fd=30))\n"
    "LISTEN 0      5      198.51.100.3:45003     0.0.0.0:*     users:((\"pf_SubService\",pid=300,fd=30))\n"
    "ESTAB  0      0      198.51.100.3:46000     198.51.100.3:45002 users:((\"pf_RmpService\",pid=100,fd=31))\n"
    "ESTAB  0      0      198.51.100.3:45002     198.51.100.3:46000 users:((\"pf_SubService\",pid=200,fd=32))\n"
    "ESTAB  0      0      198.51.100.3:46001     198.51.100.3:45001 users:((\"pf_SubService\",pid=200,fd=33))\n"
    "ESTAB  0      0      198.51.100.3:45001     198.51.100.3:46001 users:((\"pf_RmpService\",pid=100,fd=34))\n"
    "ESTAB  0      0      198.51.100.3:46002     198.51.100.3:45001 users:((\"pf_SubService\",pid=300,fd=31))\n"
    "ESTAB  0      0      198.51.100.3:45001     198.51.100.3:46002 users:((\"pf_RmpService\",pid=100,fd=35))\n";

void testPairs()
{
    const pf_PairPreflight::Table table = pf_PairPreflight::fromSsText(kSsTable);
    check(table.rows.size() == 3U && table.rows.at(100).listening.count(45001) == 1U,
          "ss table: three processes, their listeners read");
    check(pf_PairPreflight::linked(table, 100, 200) && pf_PairPreflight::linked(table, 200, 100),
          "pair m/c1: a connection each way");
    check(!pf_PairPreflight::linked(table, 100, 300) && pf_PairPreflight::linked(table, 300, 100),
          "pair m/c2: the child reaches the parent, the parent does not reach the child");
    const std::vector<std::pair<std::string, std::string>> pairs = {{"rmp", "sub1"}, {"rmp", "sub2"}, {"rmp", "sub3"}};
    const std::map<std::string, long> pidOf = {{"rmp", 100L}, {"sub1", 200L}, {"sub2", 300L}};
    const std::vector<pf_PairMissing> missing = pf_PairPreflight::incomplete(pairs, pidOf, table);
    check(missing.size() == 2U && missing[0].child == "sub2" && missing[0].lacks == "parent_to_child",
          "incomplete(): the pair that lacks one link is named with the link it lacks");
    check(missing.size() == 2U && missing[1].child == "sub3" && missing[1].lacks == "process",
          "incomplete(): a child with no process lacks `process`");

    // /proc/net/tcp's own line: state 0A = listening, 01 = established; the inode is the tenth field after the slot.
    int state = 0, localPort = 0, peerPort = 0;
    std::string localAddress, peerAddress;
    unsigned long inode = 0UL;
    check(pf_PairPreflight::parseProcTcpLine(
              "   4: 0332A8C0:AFC9 0332A8C0:AFCA 01 00000000:00000000 00:00000000 00000000  1000        0 987654 1 0000000000000000 20 4 30 10 -1",
              state, localAddress, localPort, peerAddress, peerPort, inode)
              && state == 1 && localPort == 0xAFC9 && peerPort == 0xAFCA && inode == 987654UL && localAddress == "0332A8C0",
          "a /proc/net/tcp line: state, ports, addresses and inode");
    check(!pf_PairPreflight::parseProcTcpLine("  sl  local_address rem_address   st tx_queue rx_queue tr tm->when retrnsmt   uid  timeout inode",
                                              state, localAddress, localPort, peerAddress, peerPort, inode),
          "the header line of /proc/net/tcp is not a socket");
    // this process's own table from /proc: a row exists for it whether or not it holds a TCP socket
    const pf_PairPreflight::Table own = pf_PairPreflight::fromProc({static_cast<long>(::getpid())});
    check(own.rows.count(static_cast<long>(::getpid())) == 1U, "fromProc(): a row for every process asked about");
}

void testHostMap()
{
    pf_HostMapFile map;
    std::string error;
    check(pf_HostMap::parse("# two hosts\n"
                            "host local address=198.51.100.3\n"
                            "host host-b address=198.51.100.4   # the second\n"
                            "\n"
                            "place id:10058 host-b\n"
                            "place sub7 host-b\n"
                            "place sub7 local\n",
                            map, error),
          "a host map of two hosts and three place lines parses (" + error + ")");
    check(map.addressOf.size() == 2U && map.addressOf.at("local") == "198.51.100.3" && map.addressOf.at("host-b") == "198.51.100.4",
          "host map: each host's address, the comment cut");
    check(map.places.size() == 3U && map.places[0].first == "id:10058" && map.places[0].second == "host-b",
          "host map: the place lines in the file's order");
    check(pf_HostMap::hostOf(map, "sub9", 10058ULL) == "host-b", "hostOf(): a service placed by its id");
    check(pf_HostMap::hostOf(map, "sub9", 0ULL) == "local", "hostOf(): an id of zero matches no `id:` line");
    check(pf_HostMap::hostOf(map, "sub7", 0ULL) == "local", "hostOf(): the last place line that names a service wins");
    check(pf_HostMap::hostOf(map, "sub1", 77ULL) == "local", "hostOf(): a service no line names runs on local");

    const auto refused = [](const std::string& text, const std::string& words) {
        pf_HostMapFile each;
        std::string why;
        const bool parsed = pf_HostMap::parse(text, each, why);
        check(!parsed && why.find(words) != std::string::npos, "host map refused by name: " + words + " (" + why + ")");
    };
    refused("host host-b address=198.51.100.4\n", "names no `host local address=<A>`");
    refused("host local address=192.0.2.1\nssh host-b ssh -i key user@192.0.2.2\n", "host map line 2: an ssh line says how a host is reached");
    refused("host local address=192.0.2.1\nhost host-b address=192.0.2.2 repo=/x\n", "host map line 2: a host line is `host <name> address=<A>` and nothing more");
    refused("host local address=\n", "host map line 1: a host line is");
    refused("host local address=192.0.2.1\nhost local address=192.0.2.2\n", "host local is defined twice");
    refused("host local address=192.0.2.1\nplace sub1 host-b\n", "places sub1 on host-b, a host it does not define");
    refused("host local address=192.0.2.1\nplace id:12x local\n", "`id:12x` is not `id:<service id>`");
    refused("host local address=192.0.2.1\nplace sub1\n", "a place line is `place <service | id:<service id>> <host name>`");
    refused("host local address=192.0.2.1\nwhere sub1 local\n", "unknown line `where ...`");
}

void testHosting()
{
    pf_Hosting::start("test");
    pf_Hosting::setService(4242ULL);
    const pf_HostingFigures figures = pf_Hosting::figures();
    check(figures.memoryPeakMb > 1.0, "hosting: the peak resident memory is read (VmHWM)");
    check(figures.memoryPeakPssMb > 0.1 && figures.memoryPeakPssMb <= figures.memoryPeakMb + 1.0,
          "hosting: the peak PSS is read and is no larger than the peak resident");
    check(figures.clockRate == 1.0, "hosting: the clock's rate is 1 until a second of the raw clock has passed");
    check(figures.discoveryBytesPerS == 0.0, "hosting: a process started with no configuration file announces nothing");
    const std::string text = pf_Hosting::recordText(figures);
    check(text.compare(0U, 15U, "memory_peak_mb=") == 0 && text.find(" memory_peak_pss_mb=") != std::string::npos &&
              text.find(" clock_rate=1.0000000 discovery_bytes_per_s=0") != std::string::npos,
          "hosting: the record's text names the four figures (" + text + ")");
    // what a participant's announcements add: one of about 320 bytes per peer address per resend period
    std::vector<pf_RtpsPeerHost> hosts;
    std::string error, ini;
    check(pf_TransportRtps::parsePeers("198.51.100.3 3\n198.51.100.4 1\n", hosts, error) &&
              pf_TransportRtps::rtpsIniText(440, 2, 1, "198.51.100.3", hosts, 0, ini, error),
          "hosting: a peers file of two hosts makes a configuration file (" + error + ")");
    check(pf_TransportRtps::discoveryBytesPerSecond(ini) == 320.0 * static_cast<double>(pf_TransportRtps::peerAddressCount(hosts)),
          "hosting: discovery_bytes_per_s is 320 bytes for each peer address each second at a resend period of 1");
}

} // namespace

// The association gates are keys of pf.hosting.*; the association record is a rule with no key; the
// distribution service's gate reads what the launcher's pair pre-flight found for a child.
void testAssociationKeys()
{
    const pf_Config config;
    check(config.getLong("pf.hosting.module_match_wait_s") == 30L, "default: pf.hosting.module_match_wait_s=30");
    check(config.get("pf.hosting.pair_repair") == "on", "default: pf.hosting.pair_repair=on");
    check(config.getLong("pf.hosting.pair_wait_s") == 30L, "default: pf.hosting.pair_wait_s=30");
    check(config.getLong("pf.hosting.match_gate_s") == 30L, "default: pf.hosting.match_gate_s=30");
    check(config.get("pf.hosting.restart_dir").empty() && config.get("pf.hosting.pair_preflight_result").empty(),
          "default: no restart directory and no pre-flight result are named");
    check(pf_AssocRecord(), "the rule with no key: the association record is always written");

    pf_Config named;
    named.parse("pf.hosting.module_match_wait_s=0;pf.hosting.pair_repair=off;pf.hosting.pair_wait_s=5;pf.hosting.match_gate_s=0;"
                "pf.hosting.restart_dir=/tmp/restart;pf.hosting.pair_preflight_result=/tmp/preflight.result");
    check(named.refusals().empty() && named.getLong("pf.hosting.module_match_wait_s") == 0L && named.get("pf.hosting.pair_repair") == "off"
          && named.getLong("pf.hosting.pair_wait_s") == 5L && named.getLong("pf.hosting.match_gate_s") == 0L
          && named.get("pf.hosting.restart_dir") == "/tmp/restart" && named.get("pf.hosting.pair_preflight_result") == "/tmp/preflight.result",
          "PF_CONFIG names the six association keys");
    pf_Config refused;
    refused.parse("pf.hosting.pair_repair=maybe;pf.hosting.pair_wait_s=0;pf.hosting.match_gate_s=601");
    check(refused.refusals().size() == 3U && refused.get("pf.hosting.pair_repair") == "on" && refused.getLong("pf.hosting.pair_wait_s") == 30L
          && refused.getLong("pf.hosting.match_gate_s") == 30L, "a value outside a key's form is refused and leaves the default");

    unsigned found = 0U;
    for (const pf_ConfigRetired& gone : pf_ConfigDetail::retired())
    {
        // the association group's ten rows, found by what replaced them
        const std::string r(gone.replacedBy);
        for (const char* to : {"pf.hosting.module_match_wait_s", "pf.hosting.pair_repair", "pf.hosting.pair_wait_s",
                               "pf.hosting.restart_dir", "nothing: the association record is always written",
                               "pf.hosting.match_gate_s", "PF_E2E_SUBMIT_SETTLE", "PF_TEST_FAULT_PAIR", "PF_TEST_FAULT_RESULTS"})
        {
            const std::string prefix(to);
            if (r.compare(0U, prefix.size(), prefix) == 0) { found++; break; }
        }
    }
    check(found == 10U, "the association group's ten retired names, found by what replaced them, are in the retired table");

    const std::string path = "/tmp/pf_Config_Tests." + std::to_string(::getpid()) + ".preflight";
    {
        std::ofstream file(path);
        file << "outcome incomplete\nchild 9998 incomplete\nchild 10008 repaired\n";
    }
    check(pf_PairPreflightVerdictIn(path, 9998ULL) == "incomplete" && pf_PairPreflightVerdictIn(path, 10008ULL) == "repaired",
          "the pre-flight's result: a child it names, by its verdict");
    check(pf_PairPreflightVerdictIn(path, 10018ULL) == "complete", "the pre-flight's result: a child it does not name held from the first reading");
    std::remove(path.c_str());
    check(pf_PairPreflightVerdictIn("", 9998ULL) == "none" && pf_PairPreflightVerdictIn(path, 9998ULL) == "none",
          "no result named, or no such file: none");
}

// In a file a # runs to the end of its line: a ; inside a comment starts no item.
void testCommentLine()
{
    const std::string path = "/tmp/pf_Config_Tests.comment." + std::to_string(::getpid()) + ".cfg";
    {
        std::ofstream file(path);
        file << "# overrides from last rehearsal; pf.hosting.ready_timeout_s=4\n"
                "pf.hosting.model_wait_s=901   # the parent's wait; pf.gate.results_match_wait_s=7\n";
    }
    pf_Config fromFile;
    fromFile.parse("@" + path);
    std::remove(path.c_str());
    std::cout << "      ready_timeout_s=" << fromFile.getLong("pf.hosting.ready_timeout_s")
              << " model_wait_s=" << fromFile.getLong("pf.hosting.model_wait_s")
              << " results_match_wait_s=" << fromFile.getLong("pf.gate.results_match_wait_s") << "\n";
    check(fromFile.getLong("pf.hosting.ready_timeout_s") == 1200L && fromFile.getLong("pf.gate.results_match_wait_s") == 60L,
          "@file: a ; inside a comment starts no item, so the keys named after it keep their defaults");
    check(fromFile.getLong("pf.hosting.model_wait_s") == 901L, "@file: the item before a comment on its line still counts");
}

// A port is sixteen bits: a domain and gain that put the configuration's ports past 65535 are refused by name.
void testPortRange()
{
    std::string text, error;
    const bool multicast = pf_TransportRtps::rtpsIniText(440, 250, 1, "", {}, 0, text, error);
    std::cout << "      domain 440 at gain 250: " << (multicast ? std::string("written") : error) << "\n";
    check(!multicast && error.find("65535") != std::string::npos,
          "the multicast form of domain 440 at gain 250 (port 117410) is refused, naming the limit");
    std::vector<pf_RtpsPeerHost> hosts(1U);
    hosts[0].address = "192.0.2.1";
    hosts[0].participants = 1;
    error.clear();
    const bool peers = pf_TransportRtps::rtpsIniText(440, 250, 1, "192.0.2.1", hosts, 0, text, error);
    check(!peers && error.find("65535") != std::string::npos, "and so is its peers form");
    error.clear();
    check(pf_TransportRtps::rtpsIniText(232, 250, 1, "", {}, 0, text, error),
          "control: domain 232 at gain 250 keeps its ports below 65536");
}

int main(int argc, char* argv[])
{
    if (argc > 1 && std::string(argv[1]) == "--dump")
    {
        for (const pf_ConfigKeyInfo& info : pf_ConfigDetail::keys()) std::cout << info.key << "=" << info.defaultValue << "\n";
        return 0;
    }
    if (argc > 1 && std::string(argv[1]) == "--retired")
    {
        for (const pf_ConfigRetired& gone : pf_ConfigDetail::retired()) std::cout << gone.variable << "\n";
        return 0;
    }
    if (argc > 5 && std::string(argv[1]) == "--rtps-ini")
    {
        // --rtps-ini <domain> <domain gain> <resend period> <local address | -> [<peers file>]
        std::vector<pf_RtpsPeerHost> hosts;
        std::string text, error;
        const std::string address = std::string(argv[5]) == "-" ? std::string() : std::string(argv[5]);
        if (argc > 6 && !pf_TransportRtps::parsePeers(readAll(argv[6]), hosts, error))
        {
            std::cerr << error << "\n";
            return 2;
        }
        if (!pf_TransportRtps::rtpsIniText(std::atoi(argv[2]), std::atoi(argv[3]), std::atoi(argv[4]), address, hosts, 0, text, error))
        {
            std::cerr << error << "\n";
            return 2;
        }
        std::cout << text;
        return 0;
    }
    if (argc > 3 && std::string(argv[1]) == "--ss-table")
    {
        // --ss-table <file> <parent pid>:<child pid>...   prints `<parent>:<child> complete|<lacks>` per pair
        const pf_PairPreflight::Table table = pf_PairPreflight::fromSsText(readAll(argv[2]));
        for (int i = 3; i < argc; ++i)
        {
            const std::string pair(argv[i]);
            const long parent = std::atol(pair.c_str());
            const long child = std::atol(pair.c_str() + pair.find(':') + 1U);
            const bool down = pf_PairPreflight::linked(table, parent, child);
            const bool up = pf_PairPreflight::linked(table, child, parent);
            std::cout << pair << " " << (down && up ? "complete" : (!down && !up ? "both" : (!down ? "parent_to_child" : "child_to_parent"))) << "\n";
        }
        return 0;
    }

    if (argc > 1 && (std::string(argv[1]) == "comment_line" || std::string(argv[1]) == "port_range"))
    {
        if (std::string(argv[1]) == "comment_line") testCommentLine();
        else testPortRange();
        std::cout << g_Checks << " checks, " << g_Failures << " failed\n";
        return g_Failures == 0 ? 0 : 1;
    }
    testDefaults();
    testParse();
    testCommentLine();
    testPortRange();
    testDiscoveryRule();
    testRetired();
    testEngineForm();
    testRtps();
    testPairs();
    testHostMap();
    testHosting();
    testAssociationKeys();
    std::cout << g_Checks << " checks, " << g_Failures << " failed\n";
    return g_Failures == 0 ? 0 : 1;
}
