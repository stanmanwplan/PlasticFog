//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_ExitGuard.h"
#include "pf_DistributionRules.h"   // what a refused update is said to be
#include "pf_Vocabulary.h"   // the document's proofStatus words and their rule
#include "pf_Clock.h"
#include "pf_CandidateLedger.h"   // the submission gate's test hook and the tag a master's results writer carries
#include "pf_Association.h"   // the transport's association helpers: match timelines, child restart requests, the reduced-cost counters
#include "pf_Config.h"     // the configuration keys (pf.gate.results_match_wait_s)
#include "pf_Hosting.h"    // this process's peak memory, clock rate and announcement rate
#include "pf_TestFault.h"   // the delayed-reader fault hook (a test hook on the update client)
#include "pf_Submit_Flow.h"
#include "pf_MatchProbes.h"   // the writer's match walk and its probe, recreate and repair hooks

// OMG Data Distribution System (DDS) includes
#include <dds/DdsDcpsInfrastructureC.h>
#include <dds/DdsDcpsSubscriptionC.h>
#include <dds/DCPS/Marked_Default_Qos.h>
#include <dds/DCPS/Service_Participant.h>
#include <dds/DCPS/WaitSet.h>
#include <dds/DCPS/StaticIncludes.h>
#ifdef ACE_AS_STATIC_LIBS
#  include <dds/DCPS/RTPS/RtpsDiscovery.h>
#  include <dds/DCPS/transport/rtps_udp/RtpsUdp.h>
#endif

// PlasticFog includes
#include "pf_AppService_Commands_Reader.h"
#include "pf_Chaos.h"
#include "pf_ClientRules.h"   // the rules of this side: the console, the filter, the snapshot, the gate
#include "pf_Command.h"
#include "pf_Commands.h"
#include "pf_DdsWaits.h"
#include "pf_Commands_Writer.h"
#include "pf_Domain.h"
#include "pf_FilteredTopic.h"
#include "pf_Globals.h"
#include "pf_Graph.h"
#include "pf_OverallProblem.h"
#include "pf_OverallProblem_Writer.h"
#include "pf_Participant.h"
#include "pf_ProblemGraph_Builder.h"
#include "pf_ProblemInput.h"
#include "pf_Child_Status_Listener.h"
#include "pf_ProblemInput_Manager.h"
#include "pf_Publisher.h"
#include "pf_Results_Gateway.h"
#include "pf_Results_Reader.h"
#include "pf_Results_Types.h"
#include "pf_ReadinessTable.h"   // the republished-children attribute
#include "pf_ReplyDeadline.h"    // the patch's option names
#include "pf_RepublishSet.h"
#include "pf_RuntimeTopology.h"
#include "pf_ServiceId_Manager.h"
#include "pf_ServiceStatus_Listener.h"
// --dump-staging. The PLAN (DDS-free), the ONE WALK (the adapter)
// and the ONE writer of the dump format. pf_App gains no link edge on the
// Zimpl compiler from any of them: it writes a compile REQUEST, it does not
// compile one.
#include "pf_StagingDump.h"
#include "pf_StagingPlan.h"
#include "pf_StagingPlan_Graph.h"
// --deep. The reviewer core, which COMPILES every unit the plan above
// stages. It is DDS-free and takes the plan, so the round trip and the adapter
// stay here, shared with --dump-staging rather than performed twice.
#include "pf_DeepCheck.h"
// The stub a price leaf is prefaced with, for the text rule.
#include "pf_ZimplStaging.h"
#include "pf_Json.h"
#include "pf_Subscriber.h"
#include "pf_SyncGate.h"
#include "pf_Topic.h"
#include "pf_Utilize.h"

#include <algorithm>
#include <chrono>
#include <thread>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <atomic>
#include <exception>
#include <iostream>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <vector>

// The command's enumeration, pf_Results_Gateway.cpp.
std::vector<pf_ResultsEnvelope> pf_Results_CommandEnvelopes(const pf_CampaignResults& results);

namespace
{

// Bound on how long the registry may take to answer one batched cmd_REQUEST
// (design memo D7.1). The reply is one round trip on a local bus; 30 seconds is
// the KB's value and is generous for it.
constexpr int PF_REGISTRY_REPLY_TIMEOUT_SECONDS = 30;

// Range name used for the app's own OverallProblem service lookup. The
// OverallProblem service is infrastructure the app requests for itself, so it
// is deliberately not expressible in the problem definition.
const char* const PF_OVERALL_PROBLEM_RANGE = "__pf_overall_problem_service__";

// THE UNWINDING TEARDOWN. Each flow's participant lives
// inside its try, so a catch block cannot reach it: without this guard an
// exception would leave the flow with the participant and every reader alive,
// main would return, and the static destructors would run beside live OpenDDS
// threads (measured: `Service_Participant::~Service_Participant: There
// are 1 remaining domain participant(s)`, then `pure virtual method called` and
// SIGABRT instead of the catch's exit code).
//
// Declared right after the participant is set up, it is destroyed after every
// object declared below it and before everything declared above it. On a
// return it does nothing -- every return path has already run its own
// teardown, deleteParticipant() or departOrderly(). Only when the scope is
// UNWINDING does it delete the participant, with deleteParticipant(), the
// error-path form (never an orderly departure there), then shut the
// service participant down, as every error return does. That deletes every
// reader, and with each reader its listener, before the catch block runs; so
// an object a listener reaches by raw pointer (the registry gate, the results
// collector) must be declared ABOVE the guard, where it outlives the teardown.
// departed() is called once a departure has run, so a throw after it does not
// delete the participant a second time.
class ParticipantUnwindGuard
{
public:
    explicit ParticipantUnwindGuard(pf_Participant& participant)
        : m_Participant(participant), m_UncaughtAtEntry(std::uncaught_exceptions())
    {
    }

    ~ParticipantUnwindGuard()
    {
        if (std::uncaught_exceptions() <= m_UncaughtAtEntry) return;
        try
        {
            if (!m_Departed && !CORBA::is_nil(m_Participant.getDdsParticipant_var().in()))
            {
                m_Participant.deleteParticipant();
            }
            // the exception's way out ends with exit_Transport, as every catch below the guard returns
            pf_ExitGuard::arm(pf_Submit_Flow::exit_Transport, "application");
            pf_ExitGuard::runVendorShutdown([]() { TheServiceParticipant->shutdown(); });
        }
        catch (...)
        {
            // Already unwinding: a second exception would terminate the process.
        }
    }

    void departed() { m_Departed = true; }

    ParticipantUnwindGuard(const ParticipantUnwindGuard&) = delete;
    ParticipantUnwindGuard& operator=(const ParticipantUnwindGuard&) = delete;

private:
    pf_Participant& m_Participant;
    const int m_UncaughtAtEntry;
    bool m_Departed = false;
};

struct CliArgs
{
    std::string problemFile;
    std::string sourceRoot;      // defaults to the problem file's directory
    std::string outFile;         // overrides execution.results.output
    long waitSeconds = -1;       // overrides execution.results.waitSeconds

    // Seconds to keep re-querying the registry when it returns fewer live
    // services than the problem needs. 0 fails immediately, which is the
    // default: waiting is what an operator
    // asks for when a constellation is still coming up, not something a
    // regression run should discover by hanging.
    long waitServicesSeconds = 0;

    bool dryRun = false;

    // --dump-staging <dir>. Where the staging plan is written, one
    // directory per compile unit. Empty means the flag is not given.
    std::string dumpStagingDir;

    // --deep. Run the reviewer -- stage every compile unit and COMPILE
    // it in-process -- after the projection and before the compatibility
    // verdict. Like --dump-staging it is a --dry-run facility, and the two may
    // be combined.
    bool deep = false;
    // --no-advisories.  It suppresses coverage.* items from the printed
    // deep report and NOTHING ELSE.  An ERROR is never suppressible.
    bool noAdvisories = false;

    // --monolith <out.zpl>. Where the assembled MONOLITH is written --
    // one Zimpl model equivalent to the whole decomposed problem, with the
    // data files its units read written beside it. Empty means the flag is
    // not given. It requires --deep, because the assembler reads the same plan
    // the reviewer compiles and a plan that does not compile is not a monolith.
    std::string monolithPath;

    bool ok = false;
    bool usageRequested = false;
};

void printUsage()
{
    {
        std::ostringstream pf_record;
        pf_record.copyfmt(std::cerr);
        pf_record << "Usage: pf_App --problem <file.json> [--source-root <dir>]\n"
            << "              [--wait <sec>] [--wait-services <sec>] [--out <file>]\n"
            << "              [--dry-run]\n"
            << "       pf_App --command <command.json> --against <snapshot>\n"
            << "              `pf_App --command --help` prints its own options.\n"
            << "       pf_App --update <update.json> --against <snapshot>\n"
            << "              `pf_App --update --help` prints its own options.\n"
            << "       pf_App --demo\n"
            << "              The built-in demonstration: a hardcoded graph of this\n"
            << "              directory's Pf.zpl, Sub_01.zpl and data files, driven\n"
            << "              from stdin (the scenario lanes run it).\n"
            << "\n"
            << "  --problem      pf.problem_definition.v1 document to submit.\n"
            << "  --source-root  Directory that file references inside the document\n"
            << "                 resolve against. Defaults to the document's own\n"
            << "                 directory.\n"
            << "  --wait         Seconds to wait for results; overrides the\n"
            << "                 document's execution.results.waitSeconds. A positive\n"
            << "                 whole number, 1 to 2147483647; anything else is a\n"
            << "                 usage error (exit 4).\n"
            << "  --out          Results file; overrides execution.results.output.\n"
            << "  --wait-services Seconds to keep re-querying the registry when it\n"
            << "                 returns fewer live services than the problem needs.\n"
            << "                 Default 0, which fails immediately. The query is\n"
            << "                 re-issued every 5s until the deadline, then a\n"
            << "                 missing-services report is printed and the process\n"
            << "                 exits with exit_ServicesUnavailable.\n"
            << "  --dry-run      Validate, resolve nothing, print the serialized\n"
            << "                 graph, and exit. Creates no DDS entities.\n"
            << "  --dump-staging Directory to write the STAGING PLAN into: one\n"
            << "                 <serviceId>_<role>/ per compile unit, holding the\n"
            << "                 request.txt, sources/ and data/ each service would\n"
            << "                 compile, plus blocks.txt for a master. Requires\n"
            << "                 --dry-run. Prints nothing; it writes files.\n"
            << "  --deep         Also COMPILE every staged unit in-process and\n"
            << "                 report each failure as a stable code and a JSON\n"
            << "                 pointer, in the same format the codec's own\n"
            << "                 refusals use. Requires --dry-run; may be combined\n"
            << "                 with --dump-staging. A document that passes adds\n"
            << "                 nothing to the output.\n"
            << "  --monolith     File to write the assembled MONOLITH into: ONE Zimpl\n"
            << "                 model equivalent to the decomposed problem, plus the\n"
            << "                 data files it reads, in that file's directory. Solve\n"
            << "                 it with any solver and compare the objective to the\n"
            << "                 run's: that is the agreement protocol. Requires\n"
            << "                 --deep. Prints nothing; it writes files. A shape the\n"
            << "                 assembler cannot express is REFUSED, never\n"
            << "                 approximated.\n"
            << "  --no-advisories  Suppress coverage.* INFORMATIONAL items from the\n"
            << "                 --deep report. An advisory never changes the exit\n"
            << "                 status, so this changes what is PRINTED and nothing\n"
            << "                 else. ERRORS ARE NEVER SUPPRESSIBLE.\n"
            << "\n"
            << "Exit codes:\n"
            << "  0 ok            2 infeasible/unbounded   3 results timeout\n"
            << "  4 bad problem   5 placement unresolved   6 transport error\n"
            << "  7 solver error  8 services unavailable   9 service failure\n"
            << "  10 unproven: a limit was reached, or the answer is `feasible`\n"
            << "  11 completed degraded: optimal, with a block priced by its master in place of its own service\n"
            << "  12 halted: a command stopped the campaign\n"
            << "  13 a result channel stayed unmatched before the submission was published\n"
            << "  14 done, and an output file that records it could not be written (in place of 0 only)\n";
        std::cerr << pf_record.str();
    }
}

//---------------------------------------------------------------------------
// `--wait` IS A POSITIVE WHOLE NUMBER OF SECONDS.
//
// Read with atol() and unchecked, `--wait abc` would be 0: no results window
// stamped, the wait ending at once with exit 3, and the campaign running on
// to nobody. So only 1 to 2147483647 whole seconds, written
// as plain digits, is a wait; anything else -- a word, 0, a sign, a suffix, an
// empty value, an overflow -- is the client's usage error before anything is
// staged, named with the value it got. The three parsers below share it.
//---------------------------------------------------------------------------
bool parseWaitSeconds(const std::string& text, long& seconds)
{
    if (text.empty() || text.size() > 10U) return false;
    long long value = 0;
    for (const char c : text)
    {
        if (c < '0' || c > '9') return false;
        value = value * 10 + (c - '0');
    }
    if (value < 1 || value > 2147483647LL) return false;
    seconds = static_cast<long>(value);
    return true;
}

void reportBadWait(const std::string& text)
{
    {
        std::ostringstream pf_record;
        pf_record.copyfmt(std::cerr);
        pf_record << "--wait requires a positive whole number of seconds (1 to 2147483647);"
                     " got '" << text << "'.\n\n";
        std::cerr << pf_record.str();
    }
}

CliArgs parseArgs(int argc, ACE_TCHAR* argv[])
{
    CliArgs args;
    for (int i = 1; i < argc; ++i)
    {
        const std::string a = ACE_TEXT_ALWAYS_CHAR(argv[i]);
        if (a == "--problem" && i + 1 < argc)          args.problemFile = ACE_TEXT_ALWAYS_CHAR(argv[++i]);
        else if (a == "--source-root" && i + 1 < argc) args.sourceRoot = ACE_TEXT_ALWAYS_CHAR(argv[++i]);
        else if (a == "--out" && i + 1 < argc)         args.outFile = ACE_TEXT_ALWAYS_CHAR(argv[++i]);
        else if (a == "--wait" && i + 1 < argc)
        {
            const std::string value = ACE_TEXT_ALWAYS_CHAR(argv[++i]);
            if (!parseWaitSeconds(value, args.waitSeconds))
            {
                reportBadWait(value);
                printUsage();
                return args;
            }
        }
        else if (a == "--wait-services" && i + 1 < argc)
        {
            // Validated as --wait is, so `abc` is never read as 0. 0 stays
            // valid: it is the option's default, no wait.
            const std::string value = ACE_TEXT_ALWAYS_CHAR(argv[++i]);
            if (value == "0")
            {
                args.waitServicesSeconds = 0;
            }
            else if (!parseWaitSeconds(value, args.waitServicesSeconds))
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "--wait-services requires a whole number of seconds (0 to 2147483647);"
                                 " got '" << value << "'.\n\n";
                    std::cerr << pf_record.str();
                }
                printUsage();
                return args;
            }
        }
        else if (a == "--dry-run")                     args.dryRun = true;
        else if (a == "--dump-staging" && i + 1 < argc) args.dumpStagingDir = ACE_TEXT_ALWAYS_CHAR(argv[++i]);
        else if (a == "--deep")                        args.deep = true;
        else if (a == "--monolith" && i + 1 < argc)    args.monolithPath = ACE_TEXT_ALWAYS_CHAR(argv[++i]);
        else if (a == "--no-advisories")               args.noAdvisories = true;
        else if (a == "--help" || a == "-h")           { args.usageRequested = true; return args; }
        else if (a.rfind("--", 0) == 0)
        {
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cerr);
                pf_record << "Unknown or incomplete argument: " << a << "\n\n";
                std::cerr << pf_record.str();
            }
            printUsage();
            return args;
        }
        // Anything not starting with "--" is left for the DDS/ORB argument
        // parser, which is how pf_App receives -DCPSInfoRepo and the other
        // DDS options.
    }
    // --dump-staging is a --dry-run facility and says so rather than
    // silently doing nothing. The plan is built from the PROJECTION, which
    // only the dry-run path stops at; on the submission path the same graph
    // goes on the wire and the runtime dumps it itself under
    // PF_ZIMPL_DUMP_DIR, which is what pf_StagingRedump uses.
    if (!args.dumpStagingDir.empty() && !args.dryRun)
    {
        std::cerr << "--dump-staging requires --dry-run.\n\n";
        printUsage();
        return args;
    }
    // --deep is a --dry-run facility for the same reason --dump-staging
    // is. The reviewer compiles the PLAN, the plan is built from the
    // PROJECTION, and the projection is what the dry-run path stops at; on the
    // submission path the services compile these units themselves.
    if (args.deep && !args.dryRun)
    {
        std::cerr << "--deep requires --dry-run.\n\n";
        printUsage();
        return args;
    }
    // --monolith requires --deep, and that is not a convenience. The
    // assembler READS the plan the reviewer compiles; a document whose units do
    // not compile has no monolith to be equivalent to, and writing one anyway
    // would hand a user a file that agrees with nothing.
    if (!args.monolithPath.empty() && !args.deep)
    {
        std::cerr << "--monolith requires --deep.\n\n";
        printUsage();
        return args;
    }
    if (args.problemFile.empty())
    {
        printUsage();
        return args;
    }
    args.ok = true;
    return args;
}

/**
 * One placement that must be resolved through the registry before the graph can
 * be built. Explicit placements never become queries; they are validated and
 * passed straight through.
 */
struct PendingQuery
{
    std::string rangeName;      // placementKey(nodeId, role), or the reserved Ovr name
    std::string typeLetter;     // 'O', 'R' or 'S'
    std::uint32_t count = 1U;
    std::string describe;       // human-readable origin, for diagnostics
    std::vector<std::uint64_t> serviceIds;   // the services a by-id request names; empty for a query
};

const char* roleLetter(pf_ServiceRole role)
{
    // THE RESOURCE ROLES RESOLVE.
    //
    // Returning nullptr for them would make translatePlacements() fail and
    // EVERY resource-directed document exit 5 -- "placement unresolvable" --
    // before the graph builder, the compatibility gate or any runtime ever
    // saw it, and the whole resource path would be unreachable.
    //
    // The letters are R and S because that is where the roles actually RUN:
    // pf_ProblemGraph_Builder already projects a resourceMaster onto
    // pf_Rmp_Module and a resourceSubproblem onto pf_Subprob_Module (the
    // pf.runtime_projection attributes it stamps), so a resource master is
    // hosted by an RMP service and a resource subproblem by a subproblem
    // service. The registry's frozen "S" query protocol expresses a type
    // letter and a count and nothing else, so there is no third letter to
    // invent and nothing here widens the protocol.
    //
    // This resolves PLACEMENT only. Whether the runtime can execute the
    // document is still decided downstream by the compatibility ratchet, which
    // is where a nested-resource or lagrangian document is still refused.
    switch (role)
    {
    case pf_ServiceRole::PriceMaster:         return "R";
    case pf_ServiceRole::PriceSubproblem:     return "S";
    case pf_ServiceRole::ResourceMaster:      return "R";
    case pf_ServiceRole::ResourceSubproblem:  return "S";
    }
    return nullptr;
}

/**
 * The structured pf.service_query.v1 document this client emits in place of
 * a raw-SQL "S" option (design memo D5.2).
 *
 * Field by field against pf_service_query.schema.json at the repo root:
 *
 *   "schemaVersion"  schema.json:15-21, required, const "pf.service_query.v1".
 *   "name"           schema.json:59-64, optional. The REPLY GROUPING LABEL,
 *                    not a service name; it is what the cmd_UTILIZE reply keys
 *                    each returned range by, so it carries the group's
 *                    rangeName exactly as the legacy "N" option did.
 *   "type"           schema.json:22-28, required. One validated service-type
 *                    letter, "O" | "R" | "S".
 *   "count"          schema.json:29-34, required integer, 1..1024. The batched
 *                    group total, exactly the LIMIT the legacy statement used.
 *   "availableOnly"  schema.json:35-40, optional boolean. Passed true, which
 *                    means AVAILABLE and not-deactivated
 *                    and heartbeat-fresh within PF_LIVENESS_WINDOW_SECONDS.
 *                    That is the whole point of the structured query: a raw
 *                    statement cannot express freshness at all.
 *
 * requireCapabilities (schema.json:41-58) and selection are deliberately left
 * UNEXPRESSED. Both are optional, and the reject-cases in the registry's own
 * tests end there; emitting a selection this client does not need would be
 * asking the registry to honour a policy nothing verifies.
 *
 * The document is built with pf_JsonValue rather than by string concatenation,
 * so the type letter and the group name are escaped by the codec instead of
 * being pasted into a payload.
 */
std::string structuredQueryFor(const PendingQuery& query, const std::string& rangeName)
{
    pf_JsonValue document = pf_JsonValue::object();
    document["schemaVersion"] = std::string("pf.service_query.v1");
    document["name"] = rangeName;
    document["type"] = query.typeLetter;
    document["count"] = static_cast<std::uint64_t>(query.count);
    document["availableOnly"] = true;
    // A by-id request (pf_PlacedIdRequests) names its services: the Register
    // answers from those alone, under the same freshness window.
    if (!query.serviceIds.empty())
    {
        pf_JsonValue::Array ids;
        for (const std::uint64_t id : query.serviceIds) ids.emplace_back(pf_JsonValue(id));
        document["serviceIds"] = pf_JsonValue(std::move(ids));
    }
    return document.dump(-1);
}


/**
 * Translates every placement in the committed snapshot onto the frozen registry
 * request protocol (design memo D5). Explicit placements are validated and
 * copied into resolved; query placements become PendingQuery entries.
 */
// Each explicit placement is also returned in `placed`: its services are asked
// of the Register by id at submission (pf_PlacedIdRequests).
bool translatePlacements(
    const pf_ProblemDefinition& problem,
    std::map<std::string, std::vector<std::uint64_t>>& resolved,
    std::vector<PendingQuery>& queries,
    std::vector<pf_PlacedServices>& placed)
{
    bool ok = true;

    for (const auto& nodeItem : problem.nodes)
    {
        const pf_ProblemNodeSpec& node = nodeItem.second;
        for (const auto& serviceItem : node.services)
        {
            const pf_ServiceRole role = serviceItem.first;
            const pf_ProblemServiceBindingSpec& service = serviceItem.second;
            const std::string key = pf_ProblemGraph_Builder::placementKey(node.id, role);
            const std::string origin =
                "node '" + node.id + "', role '" + pf_ProblemInput::toString(role) + "'";

            const char* const letter = roleLetter(role);
            if (!letter)
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "ERROR: " << origin << " uses service role '"
                              << pf_ProblemInput::toString(role)
                              << "', which the current runtime has no registry service type for.\n";
                    std::cerr << pf_record.str();
                }
                ok = false;
                continue;
            }

            if (service.placement.mode == pf_PlacementSpec::Mode::Explicit)
            {
                if (service.placement.explicitServiceIds.empty())
                {
                    {
                        std::ostringstream pf_record;
                        pf_record.copyfmt(std::cerr);
                        pf_record << "ERROR: " << origin << " has an explicit placement with no service IDs.\n";
                        std::cerr << pf_record.str();
                    }
                    ok = false;
                    continue;
                }
                bool idsOk = true;
                for (const std::uint64_t id : service.placement.explicitServiceIds)
                {
                    if (id == 0ULL)
                    {
                        {
                            std::ostringstream pf_record;
                            pf_record.copyfmt(std::cerr);
                            pf_record << "ERROR: " << origin << " has an explicit service ID of 0.\n";
                            std::cerr << pf_record.str();
                        }
                        idsOk = false;
                    }
                    else if (id > kMaxServiceId)
                    {
                        // Registry IDs are signed 64-bit; a larger value cannot
                        // be registered and so can never be resolved. The bound
                        // is the codec's (pf_ProblemInput.h).
                        {
                            std::ostringstream pf_record;
                            pf_record.copyfmt(std::cerr);
                            pf_record << "ERROR: " << origin << " has explicit service ID " << id
                                      << ", which exceeds the registry's maximum service ID of "
                                      << kMaxServiceId << ".\n";
                            std::cerr << pf_record.str();
                        }
                        idsOk = false;
                    }
                }
                if (!idsOk) { ok = false; continue; }
                resolved[key] = service.placement.explicitServiceIds;
                placed.push_back(pf_PlacedServices{
                    letter, service.placement.explicitServiceIds, origin,
                    role == pf_ServiceRole::PriceMaster || role == pf_ServiceRole::ResourceMaster});
                continue;
            }

            if (service.placement.mode == pf_PlacementSpec::Mode::Local)
            {
                // THE LOCAL ARM IS THE EXPLICIT ARM WITH ONE ID.
                //
                // The same two range checks, for the same reason: the block id
                // shares the service-id namespace (the graph builder makes one
                // physical node per unique id either way), so an id the
                // registry could never carry is an id no report and no block
                // plan could carry either.
                //
                // NO PendingQuery, ever. A local placement always resolves --
                // there is nothing to look up -- so --wait-services never waits
                // on it and the registry is never asked about it.
                const std::uint64_t blockId = service.placement.localBlockId;
                if (blockId == 0ULL)
                {
                    {
                        std::ostringstream pf_record;
                        pf_record.copyfmt(std::cerr);
                        pf_record << "ERROR: " << origin << " has a local block ID of 0.\n";
                        std::cerr << pf_record.str();
                    }
                    ok = false;
                    continue;
                }
                if (blockId > kMaxServiceId)
                {
                    {
                        std::ostringstream pf_record;
                        pf_record.copyfmt(std::cerr);
                        pf_record << "ERROR: " << origin << " has local block ID " << blockId
                                  << ", which exceeds the maximum service ID of "
                                  << kMaxServiceId << ". A block id shares that namespace.\n";
                        std::cerr << pf_record.str();
                    }
                    ok = false;
                    continue;
                }
                resolved[key] = {blockId};
                continue;
            }

            // SPAWN AND AUTO. A deployment starts these services (pf deploy
            // start, which places the document's services and owns them); the
            // submission path alone resolves explicit, local and query
            // placements, so it refuses them by saying so.
            if (service.placement.mode == pf_PlacementSpec::Mode::Spawn ||
                service.placement.mode == pf_PlacementSpec::Mode::Auto)
            {
                const char* const kind =
                    (service.placement.mode == pf_PlacementSpec::Mode::Spawn) ? "spawn" : "auto";
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "ERROR: " << origin << " has a " << kind << " placement: its services are started "
                              << "by a deployment (pf deploy start <app>@<rev>, then pf run through the conductor); "
                              << "pf_App alone, its dry run and pf spec validate resolve only explicit, local and "
                              << "query placements.\n";
                    std::cerr << pf_record.str();
                }
                ok = false;
                continue;
            }

            // Query placement. The frozen "S" path can express only the type
            // letter and the count.
            const pf_PlacementQuery& query = service.placement.query;

            if (query.type != letter)
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "ERROR: " << origin << " declares placement query type '"
                              << query.type << "', but that role requires registry service type '"
                              << letter << "'.\n";
                    std::cerr << pf_record.str();
                }
                ok = false;
                continue;
            }
            if (query.count == 0U)
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "ERROR: " << origin << " declares a placement query with count 0.\n";
                    std::cerr << pf_record.str();
                }
                ok = false;
                continue;
            }
            if (!query.requireCapabilities.empty())
            {
                // Placing a service that cannot run the model is a wrong
                // answer, not a degraded one, so this is rejected rather than
                // warned about. It becomes expressible with the structured "Q"
                // query (design memo D5.2).
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "ERROR: " << origin
                              << " requires capabilities, which the v1 registry protocol cannot express. "
                                 "Remove requireCapabilities or use explicit placement.\n";
                    std::cerr << pf_record.str();
                }
                ok = false;
                continue;
            }
            if (query.selection != "any")
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "ERROR: " << origin << " requests selection '" << query.selection
                              << "', which the v1 registry protocol cannot express. "
                                 "Only \"any\" is supported.\n";
                    std::cerr << pf_record.str();
                }
                ok = false;
                continue;
            }
            if (!query.availableOnly)
            {
                // The legacy schema has no availability column, so every
                // returned row is implicitly available. availableOnly=false is
                // a widening the frozen path cannot honour but also cannot
                // violate.
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cout);
                    pf_record << "WARNING: " << origin
                              << " sets availableOnly=false; the v1 registry has no availability "
                                 "column, so every registered service is a candidate.\n";
                    std::cout << pf_record.str();
                }
            }

            PendingQuery pending;
            pending.rangeName = key;
            pending.typeLetter = letter;
            pending.count = query.count;
            pending.describe = origin;
            queries.push_back(pending);
        }
    }

    return ok;
}

/**
 * One registry range: every placement query of the same service type is served
 * by a single "select ... TYPE = 'X' LIMIT n" statement.
 *
 * Issuing one statement per placement does not work against the frozen v1
 * protocol. Three subproblem nodes each asking for "TYPE = 'S' LIMIT 1" get
 * three copies of the same first row, because the statements are identical and
 * the registry has no notion of exclusivity across them. The demo App avoided
 * this by issuing one "LIMIT 3" and distributing the result itself, and this is
 * the generalized form of that: batch by type, then deal the returned IDs out
 * to the members in a deterministic order.
 */
struct QueryGroup
{
    std::string typeLetter;
    std::string rangeName;                  // "__pf_type_S__"
    std::uint32_t totalCount = 0U;
    std::vector<PendingQuery> members;      // sorted by rangeName
};

std::string groupRangeName(const std::string& typeLetter)
{
    return "__pf_type_" + typeLetter + "__";
}

std::vector<QueryGroup> groupQueries(const std::vector<PendingQuery>& queries)
{
    std::map<std::string, QueryGroup> byType;
    for (const PendingQuery& query : queries)
    {
        QueryGroup& group = byType[query.typeLetter];
        group.typeLetter = query.typeLetter;
        group.rangeName = groupRangeName(query.typeLetter);
        group.totalCount += query.count;
        group.members.push_back(query);
    }

    std::vector<QueryGroup> groups;
    for (auto& item : byType)
    {
        // Deal in placement-key order so that the same definition always binds
        // the same node to the same service across runs.
        std::sort(
            item.second.members.begin(),
            item.second.members.end(),
            [](const PendingQuery& a, const PendingQuery& b) { return a.rangeName < b.rangeName; });
        groups.push_back(item.second);
    }
    return groups;
}

/**
 * Publishes one batched cmd_REQUEST carrying every query group plus the app's
 * own OverallProblem lookup, waits on the gate for the single cmd_UTILIZE
 * reply, verifies that each range came back with exactly the requested count,
 * and deals the returned IDs out to the individual placements.
 *
 * The v1 protocol under-satisfies silently: a range that matched nothing emits
 * no "N" option at all, and LIMIT n returns fewer rows without an error. The
 * client is therefore the only place the count can be enforced (memo D5.1).
 */
/**
 * One service type the registry could not satisfy, carried out of a resolution
 * attempt so the caller can decide between retrying and reporting.
 */
struct Shortfall
{
    std::string typeLetter;
    std::uint32_t requested = 0U;
    std::uint32_t received = 0U;
    std::vector<std::string> describes;
    std::vector<std::pair<std::uint64_t, std::string>> taken;   // answered ids the document places itself, by node
};

const char* serviceTypeName(const std::string& typeLetter)
{
    if (typeLetter == "O") return "OverallProblem";
    if (typeLetter == "R") return "RMP";
    if (typeLetter == "S") return "Subproblem";
    return "unknown";
}

/**
 * The liveness window, for the diagnostic message only.
 *
 * Deliberately a local mirror of pf_RegistryQueryHandler::livenessWindowSeconds()
 * rather than a call to it: the REGISTRY is authoritative about the window it
 * applied, and linking pf_RegistryQueryHandler into the client would drag
 * SQLite into an application that never opens a database. The two read the same
 * variable with the same default and the same clamp, and this value is printed
 * as "the window in effect" only because both processes take it from the same
 * environment.
 */
long livenessWindowSecondsForMessage()
{
    const long defaultSeconds = 30L;
    const long minimumSeconds = 5L;
    const long maximumSeconds = 3600L;

    const char* const raw = std::getenv("PF_LIVENESS_WINDOW_SECONDS");
    if (raw == nullptr || raw[0] == '\0') return defaultSeconds;

    char* end = nullptr;
    const long parsed = std::strtol(raw, &end, 10);
    if (end == raw || (end != nullptr && *end != '\0')) return defaultSeconds;
    if (parsed < minimumSeconds) return minimumSeconds;
    if (parsed > maximumSeconds) return maximumSeconds;
    return parsed;
}

/**
 * The fast-fail report.
 *
 * Without it, a constellation missing a subproblem service produces a generic
 * "the Register service returned N but M were required" line and then the app
 * sits until the results timeout, so the operator sees "timed out" and has to
 * work backwards to "one service never came up". This prints WHAT is missing,
 * HOW MANY of each, and -- critically -- the liveness window in effect, because
 * a service that IS running but has stopped heartbeating produces exactly the
 * same shortfall and needs a completely different remedy.
 */
void reportUnavailable(
    const std::vector<Shortfall>& shortfalls,
    long waitedSeconds,
    const std::vector<pf_LivenessExcludedRow>& excludedRows)
{
    std::cerr << "\n";
    std::cerr << "ERROR: required services are not available.\n";
    for (const Shortfall& shortfall : shortfalls)
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "  type '" << shortfall.typeLetter << "' ("
                      << serviceTypeName(shortfall.typeLetter) << "): requested "
                      << shortfall.requested << ", received " << shortfall.received
                      << ", missing " << (shortfall.requested - shortfall.received) << "\n";
            std::cerr << pf_record.str();
        }
        for (const std::string& describe : shortfall.describes)
        {
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cerr);
                pf_record << "      needed for " << describe << "\n";
                std::cerr << pf_record.str();
            }
        }
        for (const std::pair<std::uint64_t, std::string>& own : shortfall.taken)
        {
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cerr);
                pf_record << "      not service " << own.first << ": the document places it on node '" << own.second
                          << "', and a query never takes a service the document assigns\n";
                std::cerr << pf_record.str();
            }
        }
    }
    // The registered services the Register
    // left out for a heartbeat older than the window, each by id, host and age
    // (the reply's LXR rows, at most 16) -- a dead service told apart from one
    // never started, and WHERE it is. Nothing printed when the reply names none.
    for (const pf_LivenessExcludedRow& row : excludedRows)
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "  excluded: " << row.serviceId << " host=" << row.host
                      << " age_ms=" << row.ageMs << "\n";
            std::cerr << pf_record.str();
        }
    }
    {
        std::ostringstream pf_record;
        pf_record.copyfmt(std::cerr);
        pf_record << "  liveness window in effect: "
                  << livenessWindowSecondsForMessage() << "s"
                  << " (PF_LIVENESS_WINDOW_SECONDS)\n";
        std::cerr << pf_record.str();
    }
    {
        std::ostringstream pf_record;
        pf_record.copyfmt(std::cerr);
        pf_record << "  a service that is running but has not published a heartbeat inside\n"
                  << "  that window is excluded from this query exactly as a stopped one is.\n";
        std::cerr << pf_record.str();
    }
    if (waitedSeconds > 0)
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "  waited " << waitedSeconds
                      << "s for the missing services to appear (--wait-services).\n";
            std::cerr << pf_record.str();
        }
    }
    {
        std::ostringstream pf_record;
        pf_record.copyfmt(std::cerr);
        pf_record << "  exiting " << pf_Submit_Flow::exit_ServicesUnavailable
                  << " (exit_ServicesUnavailable).\n\n";
        std::cerr << pf_record.str();
    }
}

// THE CLIENT'S JOIN, PHASE BY PHASE. One record per phase of a submission's start, each with the wall clock (to
// set it beside the services' stamped records) and the raw clock since the first phase: what would be one figure -- from the
// application's launch to the root's start -- is divided, so that a join that takes seconds says where.
//   PF_JOIN event=phase name=<phase> ts_ms=<wall clock, ms> since_first_ms=<raw clock since the first phase>
static void pfJoinPhase(const char* name)
{
    static const pf_RawClock::time_point first = pf_RawClock::now();
    const long long wallMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    const long long sinceMs = std::chrono::duration_cast<std::chrono::milliseconds>(pf_RawClock::now() - first).count();
    {
        std::ostringstream pf_record;
        pf_record.copyfmt(std::cout);
        pf_record << "PF_JOIN event=phase name=" << name << " ts_ms=" << wallMs << " since_first_ms=" << sinceMs << "\n";
        std::cout << pf_record.str();
    }
    std::cout.flush();
}


// The query's outcome, not a bool -- a write failure is a
// transport failure (exit 6), and so is an unanswered request; the count
// shortfall is exit 8. pf_RegisterQueryExitCode() maps it.
pf_RegisterQueryOutcome resolveQueries(
    const std::vector<PendingQuery>& queries,
    const std::vector<pf_PlacedServices>& placed,
    const std::map<std::uint64_t, std::string>& documentOwnIds,
    unsigned long long appServiceId,
    unsigned long long registryServiceId,
    pf_Commands_Writer& commandsWriter,
    pf_Utilize& utilize,
    pf_SyncGate& gate,
    std::map<std::string, std::vector<std::uint64_t>>& resolved,
    std::vector<std::uint64_t>& overallProblemServices,
    std::vector<Shortfall>& shortfalls)
{
    shortfalls.clear();
    resolved.clear();
    overallProblemServices.clear();

    pf_Command request;
    request.setCmd(pfCmd_ns::cmd_REQUEST);
    request.addCmdOption("R", std::to_string(appServiceId));
    // This query's own id. The Register echoes it on its
    // UTILIZE reply and the commands listener opens the gate only on a reply
    // that carries it, so neither the Register's durable copy of a previous
    // application's reply nor a late reply to an earlier query of this one
    // (the --wait-services loop re-queries) can answer this query.
    const std::string requestId = pf_Utilize::makeRequestId();
    request.addCmdOption("REQ", requestId);

    // The app always locates an OverallProblem service for itself. It is
    // infrastructure required to accept the submission, not part of the
    // problem definition.
    PendingQuery ovrQuery;
    ovrQuery.rangeName = PF_OVERALL_PROBLEM_RANGE;
    ovrQuery.typeLetter = "O";
    ovrQuery.count = 1U;
    ovrQuery.describe = "the OverallProblem service required to accept this submission";

    std::vector<QueryGroup> groups = groupQueries(queries);
    {
        QueryGroup ovrGroup;
        ovrGroup.typeLetter = ovrQuery.typeLetter;
        ovrGroup.rangeName = ovrQuery.rangeName;
        ovrGroup.totalCount = ovrQuery.count;
        ovrGroup.members.push_back(ovrQuery);
        groups.insert(groups.begin(), ovrGroup);
    }

    for (const QueryGroup& group : groups)
    {
        PendingQuery statement;
        statement.typeLetter = group.typeLetter;
        statement.count = group.totalCount;
        // "Q" carries the structured document; the "N" that follows names the
        // range, exactly as it did after an "S". The Register service's option
        // loop records which kind of query the next name belongs to, so the
        // two option letters are interchangeable from the reply's point of
        // view (pf_RegService_Commands_Listener.cpp, on_data_available()).
        request.addCmdOption("Q", structuredQueryFor(statement, group.rangeName));
        request.addCmdOption("N", group.rangeName);
    }

    // The services the document places by id, asked by id in the same request
    // (pf_PlacedIdRequests): a placed service that is not registered and live
    // is missing exactly as a queried one is.
    const std::vector<pf_PlacedIdRequest> placedRequests = pf_PlacedIdRequests(placed);
    for (const pf_PlacedIdRequest& placedRequest : placedRequests)
    {
        PendingQuery statement;
        statement.typeLetter = placedRequest.typeLetter;
        statement.count = static_cast<std::uint32_t>(placedRequest.serviceIds.size());
        statement.serviceIds = placedRequest.serviceIds;
        request.addCmdOption("Q", structuredQueryFor(statement, placedRequest.rangeName));
        request.addCmdOption("N", placedRequest.rangeName);
    }

    pf_Commands requestCommands;
    // clone(): pf_Commands takes ownership, and `request` is a local.
    requestCommands.addCommand(request.clone());
    requestCommands.setRecipient(registryServiceId);

    utilize.setExpectedRequest(requestId);
    gate.reset();
    utilize.setReady(false);

    if (requestCommands.publish(commandsWriter.getWriter()) != 0)
    {
        PF_LOG_ERROR_NATIVE(
            pf_ErrorCategory::Transport,
            pf_ErrorCodes::TransportWriteFailed,
            "registry_service_id=" << registryServiceId,
            "The service request could not be published to the Register service.");
        return pf_RegisterQueryOutcome::TransportFailed;
    }

    {
        std::ostringstream pf_record;
        pf_record.copyfmt(std::cout);
        pf_record << "Requesting " << (groups.size() + placedRequests.size())
                  << " service range(s) from the Register service (ID " << registryServiceId
                  << ")...\n";
        std::cout << pf_record.str();
    }

    // The reply's wait, measured, and its
    // phase, at the END of the record's detail.
    const pf_RawClock::time_point replyWaitStarted = pf_RawClock::now();
    if (!gate.waitFor(std::chrono::seconds(PF_REGISTRY_REPLY_TIMEOUT_SECONDS)))
    {
        const long long replyWaitedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            pf_RawClock::now() - replyWaitStarted).count();
        PF_LOG_ERROR_NATIVE(
            pf_ErrorCategory::Transport,
            pf_ErrorCodes::TransportTimeout,
            pf_Submit_Flow::registryReplyTimeoutDetail(registryServiceId, PF_REGISTRY_REPLY_TIMEOUT_SECONDS, replyWaitedMs),
            "The Register service did not answer the service request in time.");
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "ERROR: No reply from the Register service after "
                      << PF_REGISTRY_REPLY_TIMEOUT_SECONDS << " seconds.\n";
            std::cerr << pf_record.str();
        }
        return pf_RegisterQueryOutcome::Unanswered;
    }

    // The reply is loaded ONCE from pf_Utilize's slot and
    // read from the copy this call got. The gate orders the load behind the
    // store of THIS request's reply; a later reply -- the --wait-services loop
    // re-queries, and a reply to an earlier request can still arrive -- stores
    // a new map in the slot and never touches the one read here.
    const std::shared_ptr<const std::unordered_multimap<std::string, unsigned long long>> utilizeMap_ptr =
        utilize.getUtilizeMap();
    const std::unordered_multimap<std::string, unsigned long long>& utilizeMap = *utilizeMap_ptr;

    bool ok = true;
    for (const QueryGroup& group : groups)
    {
        std::vector<std::uint64_t> ids;
        const auto range = utilizeMap.equal_range(group.rangeName);
        for (auto it = range.first; it != range.second; ++it)
        {
            ids.push_back(static_cast<std::uint64_t>(it->second));
        }

        // The reply arrives in an unordered_multimap, so sort before dealing:
        // without this, two runs of the same problem could bind the same node
        // to different services. An id the document assigns itself is not
        // dealt (pf_DealQueryIds): the group is short by it, and it is named.
        std::vector<std::uint64_t> dealt;
        std::vector<std::pair<std::uint64_t, std::string>> taken;
        const std::map<std::uint64_t, std::string> noOwnIds;
        (void)pf_DealQueryIds(ids, (group.rangeName == PF_OVERALL_PROBLEM_RANGE) ? noOwnIds : documentOwnIds,
                              group.totalCount, dealt, taken);
        ids = dealt;

        // Count enforcement is UNCHANGED: a partial match is success on the
        // wire (the registry returns up to 'count' and calls that fine), so
        // the client is still the only place the shortfall can be detected.
        // What happens next is reportUnavailable's.
        if (ids.size() != group.totalCount)
        {
            Shortfall shortfall;
            shortfall.typeLetter = group.typeLetter;
            shortfall.requested = group.totalCount;
            shortfall.received = static_cast<std::uint32_t>(ids.size());
            for (const PendingQuery& member : group.members)
            {
                shortfall.describes.push_back(member.describe + " (" + std::to_string(member.count) + ")");
            }
            shortfall.taken = taken;
            shortfalls.push_back(shortfall);
            ok = false;
            continue;
        }

        if (group.rangeName == PF_OVERALL_PROBLEM_RANGE)
        {
            overallProblemServices = ids;
            continue;
        }

        std::size_t next = 0U;
        for (const PendingQuery& member : group.members)
        {
            std::vector<std::uint64_t> assigned(
                ids.begin() + static_cast<std::ptrdiff_t>(next),
                ids.begin() + static_cast<std::ptrdiff_t>(next + member.count));
            next += member.count;
            resolved[member.rangeName] = assigned;
        }
    }

    // Each by-id request's answer: every named service returned, or a
    // shortfall naming the placements of the ones that were not. The ids stay
    // the document's own; nothing is dealt.
    for (const pf_PlacedIdRequest& placedRequest : placedRequests)
    {
        std::vector<std::uint64_t> answer;
        const auto range = utilizeMap.equal_range(placedRequest.rangeName);
        for (auto it = range.first; it != range.second; ++it) answer.push_back(static_cast<std::uint64_t>(it->second));
        const std::vector<std::uint64_t> missing = pf_PlacedIdsMissing(placedRequest, answer);
        if (missing.empty()) continue;
        Shortfall shortfall;
        shortfall.typeLetter = placedRequest.typeLetter;
        shortfall.requested = static_cast<std::uint32_t>(placedRequest.serviceIds.size());
        shortfall.received = static_cast<std::uint32_t>(placedRequest.serviceIds.size() - missing.size());
        for (const std::uint64_t id : missing)
        {
            const auto namedBy = placedRequest.namedBy.find(id);
            if (namedBy == placedRequest.namedBy.end()) continue;
            for (const std::string& describe : namedBy->second)
            {
                shortfall.describes.push_back(describe + " (service " + std::to_string(id) + ")");
            }
        }
        shortfalls.push_back(shortfall);
        ok = false;
    }

    return ok ? pf_RegisterQueryOutcome::Resolved : pf_RegisterQueryOutcome::Shortfall;
}

// The exit of a terminal status: pf_SubmissionExit.h's mapping, by the status's word (an unproven incumbent is not 0).
int exitCodeForStatus(pf_SolveStatus status)
{
    return pf_Submit_Flow::exitForStatusWord(pf_SolveStatusToString(status));
}

/**
 * Applies the definition's execution.results.variableFilter as a presentation
 * filter. An empty filter keeps everything. The producer-side bound is the
 * payload cap in pf_Results_Types.h; this only shapes what the operator sees
 * and what lands in the --out document.
 */
std::vector<pf_ResultsVariable> applyVariableFilter(
    const std::vector<pf_ResultsVariable>& primalValues,
    const std::vector<std::string>& variableFilter)
{
    // The solver's names are abbreviated (a declared "PATH_LENGTHS" is "PATH_L@0"
    // there), so a declared name keeps a variable by the rule of
    // pf_VariableFilterKeeps(), not by equality.
    return pf_ApplyVariableFilter(primalValues, variableFilter);
}

//---------------------------------------------------------------------------
// WHAT THE RESULTS DOCUMENT SAYS WHEN A VALUE IS
// ABSENT, AND WHETHER THE ANSWER IS A PROOF.
//
// The wire keeps 0.0 for an absent objective, bound or gap and marks it with a
// diagnostic `absent=<field>[,<field>...]` at the end of the envelope's list
// (pf_RmpService_Solver_Manager.cpp, pfApplyAbsentRule(); the payload cap keeps
// it, pf_Results_Gateway.cpp). The document is where a reader stops having to
// know that: every marked field is written `null`, never a number, in the
// overall envelope, in every nodeResults envelope and in every subproblem
// envelope. The marker line itself stays in diagnostics, as the wire had it.
//
// proofStatus is the top-level twin of perNode[].proofStatus, in the same
// words: `proven` for an optimal result whose closing claims were settled on a
// proof (a root's closing claim settles only on proven, so a root that
// published optimal passed the census; a perNode entry that says `unproven`
// still withdraws it), `unproven` for a limit or an incumbent without a proof,
// `none` for infeasible, unbounded, error, a refusal (NACK) or no result.
// perNode[].proofStatus is untouched.
//---------------------------------------------------------------------------
pf_JsonValue envelopeDocument(const pf_ResultsEnvelope& envelope)
{
    pf_JsonValue json = envelope.toJson();
    for (const char* const field : {"objectiveValue", "bestBound", "gap"})
    {
        if (envelope.marksAbsent(field)) json[field] = pf_JsonValue();
    }
    return json;
}

const char* documentProofStatus(const pf_CampaignResults& results, bool gotFinal)
{
    // THE VOCABULARY (pf_Vocabulary.h): the four words and the rule are the table's; this function only reads the campaign.
    // A per-node entry that says `unproven` withdraws the proof; an optimum the root proved under the application contract
    // carries the contract in its envelope, and the document then says `proven_under_contract`.
    // An entry the payload cap shed counts as one that arrived (pf_ResultsEnvelope::anyNodeUnproven()).
    const pf_ResultsEnvelope& overall = results.overall;
    return pf_DocumentProofStatusWord(overall.status, gotFinal, results.nacked, overall.anyNodeUnproven(), !overall.contract.empty());
}

pf_JsonValue resultsDocument(
    const std::string& correlationId,
    const pf_ProblemDefinition& problem,
    const pf_CampaignResults& results,
    bool gotFinal)
{
    pf_JsonValue document = pf_JsonValue::object();
    document["schemaVersion"] = std::string("pf.results_document.v1");
    document["correlationId"] = correlationId;
    document["problemId"] = problem.problemId;
    document["problemVersion"] = problem.version;
    document["problemRevision"] = problem.revision;
    document["problemContentHash"] = problem.contentHash;
    document["final"] = gotFinal;
    // A submission the root rejected before any result: written only then, so that a reader of the document alone
    // (the conductor, where pf_App ended on a signal after writing it) takes its exit by pf_App's own rule.
    if (results.nacked) document["rejected"] = true;

    if (gotFinal)
    {
        pf_ResultsEnvelope shown = results.overall;
        shown.primalValues = applyVariableFilter(
            shown.primalValues, problem.execution.results.variableFilter);
        document["overall"] = envelopeDocument(shown);
    }

    pf_JsonValue subproblems = pf_JsonValue::array();
    for (const pf_ResultsEnvelope& envelope : results.subproblemResults)
    {
        subproblems.asArray().push_back(envelopeDocument(envelope));
    }
    document["subproblems"] = subproblems;

    // Ruling D4 -- PER-MASTER RESULTS. One entry per NON-ROOT scope that
    // actually answered.
    //
    // EMITTED ONLY WHEN NON-EMPTY, on this document's rule
    // for an optional field: a default ["overall"] submission must produce byte-for-
    // byte the document it produces without per-master return, because
    // those bytes are what pf002g and the nested lane compare. A definition that
    // never names a second scope never grows the key.
    //
    // nodePath is carried ALONGSIDE the envelope's own scope rather than
    // instead of it. They agree today by construction, and a reader that has to
    // trust that agreement to attribute a result has no way to notice the day
    // they stop agreeing.
    if (!results.nodeResults.empty())
    {
        pf_JsonValue nodes = pf_JsonValue::array();
        for (const pf_ResultsEnvelope& envelope : results.nodeResults)
        {
            pf_ResultsEnvelope shown = envelope;
            shown.primalValues = applyVariableFilter(
                shown.primalValues, problem.execution.results.variableFilter);

            pf_JsonValue entry = pf_JsonValue::object();
            entry["nodePath"] = pf_NodeIdFromScopePath(envelope.scope);
            entry["scope"] = envelope.scope;
            entry["envelope"] = envelopeDocument(shown);
            nodes.asArray().push_back(entry);
        }
        document["nodeResults"] = nodes;
    }

    // THE STATUS RECORDS THE CAMPAIGN COLLECTED.
    //
    // These arrive on PF_SERVICE_STATUS rather than inside any envelope, and
    // printed only to the application's own console a nested failure would be
    // lost: a mid's substitution of
    // its own child is app-visible ONLY on this channel, because the mid
    // usually publishes no envelope at all. A record that reaches the process
    // and not the document is a record the operator has to have been watching
    // the terminal to see.
    //
    // EMITTED ONLY WHEN NON-EMPTY, the rule this document follows: a clean
    // run's document carries no such key.
    //
    // EMITTED SORTED, scope then code, ties in arrival order.
    // The records arrive in DDS delivery order, which is not stable when two
    // services fail in the same round, so the document orders its own copy;
    // results.serviceErrors keeps arrival order for the tools that replay it
    // (the topology snapshot's pause/resume).
    if (!results.serviceErrors.empty())
    {
        std::vector<pf_ResultsServiceError> emitted = results.serviceErrors;
        pf_SortServiceErrors(emitted);
        pf_JsonValue errors = pf_JsonValue::array();
        for (const pf_ResultsServiceError& serviceError : emitted)
        {
            pf_JsonValue entry = pf_JsonValue::object();
            entry["originServiceId"] = serviceError.originServiceId;
            entry["category"] = serviceError.category;
            entry["code"] = serviceError.code;
            entry["scope"] = serviceError.scope;
            entry["iterCount"] = static_cast<std::uint64_t>(serviceError.iterCount);
            entry["detail"] = serviceError.detail;
            errors.asArray().push_back(entry);
        }
        document["serviceErrors"] = errors;
    }

    // The campaign-wide proof word, on every document.
    document["proofStatus"] = std::string(documentProofStatus(results, gotFinal));
    // the contract stands beside the word that names it (absent with every other word)
    if (std::string(documentProofStatus(results, gotFinal)) == PF_WORD_PROOF_UNDER_CONTRACT) document["contract"] = results.overall.contract;
    // The root's hosting figures as its envelope carried them (pf_Hosting.h): absent when the envelope had none.
    if (results.overall.hostingPresent)
    {
        pf_JsonValue hosting = pf_JsonValue::object();
        hosting["memory_peak_mb"] = results.overall.memoryPeakMb;
        hosting["memory_peak_pss_mb"] = results.overall.memoryPeakPssMb;
        hosting["clock_rate"] = results.overall.clockRate;
        hosting["discovery_bytes_per_s"] = results.overall.discoveryBytesPerS;
        document["hosting"] = hosting;
    }
    return document;
}

//===========================================================================//
// The topology snapshot.
//
// The submitting application writes <out>.topology.json, and an updater
// refreshes the same file after distributing a new revision. No service
// writes it, and the --command path only reads it. The guarded writer holds
// a stable sibling lock while comparing the stored revision and replacing
// the file, so a finishing submission cannot restore an older revision of
// the same campaign.
//===========================================================================//

/**
 * Derives the runtime view of a submission from the three things the app is
 * the only process to hold at once: the committed definition (shape), the
 * placements it actually resolved (identity), and the status/envelope stream
 * it observed (behaviour).
 *
 * runState is deliberately CONSERVATIVE. Unknown is the default and the only
 * honest answer for a node nothing is heard from; pf_RuntimeTopology's update
 * rules already treat Unknown as "not running" for exactly this reason. A
 * state is written only where a record is actually observed:
 *
 *   state.subproblem_paused / state.rmp_paused        -> Paused
 *   state.subproblem_resumed / state.rmp_resumed      -> Idle
 *   any record in a failure category                  -> Failed
 *   a final envelope arrived, for the root master     -> Idle
 *
 * Records are applied in arrival order, so a pause followed by a resume ends
 * as Idle rather than as whichever the loop happened to see last.
 */
/**
 * When in a campaign's life a snapshot is being taken. The artifact is written
 * TWICE, and the reason is the whole point of a control plane:
 *
 *   Initial   immediately after the OverallProblem is published, before any
 *             result exists. This is the revision an operator uses to address
 *             a RUNNING solve. Writing only at completion would mean commands
 *             could be aimed only at a constellation that had already
 *             finished -- which is not a control plane, it is a post-mortem.
 *
 *   Final     at completion, refreshed with the statuses actually observed.
 *
 * The submitter writes both phases. An updater may refresh the same path
 * between them; the guarded writer compares and replaces under one lock,
 * preserving a later revision of the same campaign.
 */
enum class SnapshotPhase
{
    Initial,
    Final
};

pf_RuntimeTopologySummary buildTopologySnapshot(
    const pf_ProblemDefinition& problem,
    const std::string& correlationId,
    const std::map<std::string, std::vector<std::uint64_t>>& resolvedPlacements,
    const pf_CampaignResults& results,
    bool gotFinal,
    SnapshotPhase phase,
    std::uint64_t overallProblemServiceId)
{
    pf_RuntimeTopologySummary summary = pf_RuntimeTopology::fromDefinition(problem);
    summary.correlationId = correlationId;
    summary.overallProblemServiceId = overallProblemServiceId;

    // The canonical document, embedded so a later --command can be validated
    // without the definition file. This is the WHOLE point of the artifact.
    summary.problem = problem.canonicalDocument;

    // The EFFECTIVE placement, which is not the same thing as either input.
    //
    // fromDefinition() fills explicit placements only, because a query
    // placement has no identity until the registry answers one. The resolved
    // map is the mirror image: resolveQueries() clears it and refills it with
    // the query answers alone, so a fully explicit definition leaves it EMPTY.
    // Taking either one on its own produces a snapshot that cannot address
    // half the constellation -- which is what a first run of this code did to
    // pf003m, whose placements are explicit to the last node.
    //
    // So: resolved when the registry answered for that role, and the
    // definition's explicit ids otherwise.
    std::map<std::uint64_t, std::string> nodeForService;
    for (auto& nodeItem : summary.nodes)
    {
        const pf_ProblemNodeSpec* const spec = problem.findNode(nodeItem.first);
        if (spec == nullptr) continue;

        // A mid places both halves on ONE service id (the v1 one-service
        // rule), so the same id legitimately appears under two roles and is
        // listed once (pf_NodeServiceIds()).
        const std::vector<std::uint64_t> ids =
            pf_NodeServiceIds(*spec, resolvedPlacements, &pf_ProblemGraph_Builder::placementKey);
        for (const std::uint64_t serviceId : ids)
        {
            nodeForService.emplace(serviceId, nodeItem.first);
        }
        nodeItem.second.placementServiceIds = ids;

        // The initial revision's honest reading. A node whose services have
        // been resolved and had a module published to them is in Setup: it has
        // been told what to do and has not yet been observed doing it. A node
        // with no resolved placement stays Unknown, because nothing is sent to
        // anything and there is nothing to claim.
        //
        // Deliberately NOT Solving. Whether the solve has begun is not
        // knowable from this side of the publish, and pf_RuntimeTopology's
        // update rules treat Solving as "an update would disturb work in
        // progress" -- a claim this process has no evidence for yet.
        if (phase == SnapshotPhase::Initial)
        {
            nodeItem.second.runState = ids.empty()
                ? pf_NodeRunState::Unknown
                : pf_NodeRunState::Setup;
        }
    }

    for (const pf_ResultsServiceError& record : results.serviceErrors)
    {
        const auto owner = nodeForService.find(record.originServiceId);
        if (owner == nodeForService.end()) continue;
        const auto node = summary.nodes.find(owner->second);
        if (node == summary.nodes.end()) continue;

        if (record.code == pf_ErrorCodes::SubproblemPaused ||
            record.code == pf_ErrorCodes::RmpPaused)
        {
            node->second.runState = pf_NodeRunState::Paused;
        }
        else if (record.code == pf_ErrorCodes::SubproblemResumed ||
                 record.code == pf_ErrorCodes::RmpResumed)
        {
            node->second.runState = pf_NodeRunState::Idle;
        }
        else if (pf_StatusRecordFailsNode(record.category))
        {
            // Transport, solver and validation records name something that
            // went wrong at that service. State records that are not a
            // lifecycle code above are left alone rather than guessed at, and a
            // data record (a stale module the service rightly refused) is the
            // service working: pf_StatusRecordFailsNode().
            node->second.runState = pf_NodeRunState::Failed;
        }
    }

    if (gotFinal)
    {
        // The campaign terminated and the root master is the service that said
        // so, which is an observation and not an assumption. Nodes below it are
        // NOT marked Idle here: nothing is heard from them at termination, and
        // inventing a state for them is exactly what Unknown exists to prevent.
        const auto root = summary.nodes.find(problem.rootNodeId);
        if (root != summary.nodes.end() &&
            root->second.runState == pf_NodeRunState::Unknown)
        {
            root->second.runState = pf_NodeRunState::Idle;
        }
    }

    return summary;
}

/** "<out>" -> "<out>.topology.json", the companion artifact's constant name. */
std::string topologyFileFor(const std::string& outFile)
{
    return outFile + ".topology.json";
}

/**
 * Builds and writes one revision of the snapshot. A write failure is reported
 * and swallowed at the Initial phase and reported at the Final phase: losing
 * the artifact must never take down a submission that is otherwise fine, and
 * the operator still needs to be told that the control plane will have nothing
 * to aim at.
 *
 * A snapshot already at the path that records a LATER revision of this
 * campaign stands (pf_RuntimeTopology::standsAgainst()): an update wrote it,
 * and this older revision is not put back over it.
 *
 * Returns false when the file could not be written, true otherwise (written,
 * a later revision standing, or no file asked for).
 */
bool writeTopologySnapshot(
    const std::string& outFile,
    const pf_ProblemDefinition& problem,
    const std::string& correlationId,
    const std::map<std::string, std::vector<std::uint64_t>>& resolvedPlacements,
    const pf_CampaignResults& results,
    bool gotFinal,
    SnapshotPhase phase,
    std::uint64_t overallProblemServiceId,
    long resultsWaitSeconds = -1,
    const std::string& resultsWaitSource = std::string())
{
    if (outFile.empty()) return true;

    pf_RuntimeTopologySummary snapshot = buildTopologySnapshot(
        problem, correlationId, resolvedPlacements, results, gotFinal, phase,
        overallProblemServiceId);
    // The window the masters were stamped
    // with, and where it came from.
    if (resultsWaitSeconds >= 0 && !resultsWaitSource.empty())
    {
        snapshot.resultsWaitSeconds = static_cast<std::uint64_t>(resultsWaitSeconds);
        snapshot.resultsWaitSource = resultsWaitSource;
    }
    const std::string topologyFile = topologyFileFor(outFile);

    std::uint64_t standingRevision = 0U;
    const pf_Status written = pf_RuntimeTopology::writeFileUnlessNewer(topologyFile, snapshot, standingRevision);
    if (!written)
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "ERROR: could not write the topology snapshot to '" << topologyFile
                      << "': " << (written.error() ? written.error()->message : "") << "\n";
            std::cerr << pf_record.str();
        }
        return false;
    }
    if (standingRevision != 0U)
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cout);
            pf_record << "Topology snapshot ("
                      << (phase == SnapshotPhase::Initial ? "initial" : "final")
                      << ") not written: " << topologyFile << " records revision " << standingRevision
                      << " of this campaign, later than revision " << snapshot.revision
                      << " (an update wrote it), and stands.\n";
            std::cout << pf_record.str();
        }
        return true;
    }

    {
        std::ostringstream pf_record;
        pf_record.copyfmt(std::cout);
        pf_record << "Topology snapshot ("
                  << (phase == SnapshotPhase::Initial ? "initial" : "final")
                  << ") written to " << topologyFile << "\n";
        std::cout << pf_record.str();
    }
    return true;
}

/**
 * The inverse, used by --command to find the results document a
 * request_results answer should be appended to. Returns empty when the
 * snapshot is not named by the convention, in which case nothing is appended
 * and the caller says so rather than writing to a guessed path.
 */
std::string outFileForTopology(const std::string& topologyFile)
{
    const std::string suffix = ".topology.json";
    if (topologyFile.size() <= suffix.size()) return std::string();
    if (topologyFile.compare(topologyFile.size() - suffix.size(), suffix.size(), suffix) != 0)
    {
        return std::string();
    }
    return topologyFile.substr(0U, topologyFile.size() - suffix.size());
}

//===========================================================================//
// The --command invocation.
//===========================================================================//

struct CommandArgs
{
    std::string commandFile;
    std::string againstFile;
    std::string outFile;         // request_results only; defaults from --against
    long waitSeconds = 30;
    bool ok = false;
    bool usageRequested = false;
};

void printCommandUsage()
{
    {
        std::ostringstream pf_record;
        pf_record.copyfmt(std::cerr);
        pf_record << "Usage: pf_App --command <cmd.json> --against <topology.json>\n"
            << "              [--wait <sec>] [--out <file>]\n"
            << "\n"
            << "  --command      pf.problem_command.v1 document to publish. A patch\n"
            << "                 (verb patch) is resolved against the snapshot and\n"
            << "                 sent to each target's parent master.\n"
            << "  --against      Topology snapshot written by a previous --problem\n"
            << "                 run (<out>.topology.json). Supplies the resolved\n"
            << "                 placements the command's node IDs are addressed\n"
            << "                 through, and the embedded problem definition the\n"
            << "                 command is validated against.\n"
            << "  --wait         Seconds to wait for every target to acknowledge.\n"
            << "                 Default 30. Ignored for verbs the runtime does not\n"
            << "                 acknowledge (see below). A positive whole number,\n"
            << "                 1 to 2147483647; anything else is a usage error.\n"
            << "  --out          Results document that a request_results answer is\n"
            << "                 appended to. Defaults to the --against path with\n"
            << "                 its .topology.json suffix removed.\n"
            << "\n"
            << "Exit codes:\n"
            << "  0 every target acknowledged (or the verb has no acknowledgement)\n"
            << "  3 acknowledgement timeout      4 invalid command or bad usage\n"
            << "  6 transport error              9 a target reported a structured failure\n";
        std::cerr << pf_record.str();
    }
}

CommandArgs parseCommandArgs(int argc, ACE_TCHAR* argv[])
{
    CommandArgs args;
    // --help anywhere asks for the usage, before an option takes it as its value (the advertised `pf_App --command --help`)
    for (int i = 1; i < argc; ++i)
    {
        const std::string a = ACE_TEXT_ALWAYS_CHAR(argv[i]);
        if (a == "--help" || a == "-h") { args.usageRequested = true; return args; }
    }
    for (int i = 1; i < argc; ++i)
    {
        const std::string a = ACE_TEXT_ALWAYS_CHAR(argv[i]);
        if (a == "--command" && i + 1 < argc)       args.commandFile = ACE_TEXT_ALWAYS_CHAR(argv[++i]);
        else if (a == "--against" && i + 1 < argc)  args.againstFile = ACE_TEXT_ALWAYS_CHAR(argv[++i]);
        else if (a == "--out" && i + 1 < argc)      args.outFile = ACE_TEXT_ALWAYS_CHAR(argv[++i]);
        else if (a == "--wait" && i + 1 < argc)
        {
            const std::string value = ACE_TEXT_ALWAYS_CHAR(argv[++i]);
            if (!parseWaitSeconds(value, args.waitSeconds))
            {
                reportBadWait(value);
                printCommandUsage();
                return args;
            }
        }
        else if (a == "--help" || a == "-h")        { args.usageRequested = true; return args; }
        else if (a.rfind("--", 0) == 0)
        {
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cerr);
                pf_record << "Unknown or incomplete argument: " << a << "\n\n";
                std::cerr << pf_record.str();
            }
            printCommandUsage();
            return args;
        }
    }
    if (args.commandFile.empty() || args.againstFile.empty())
    {
        std::cerr << "ERROR: --command requires --against <topology.json>.\n\n";
        printCommandUsage();
        return args;
    }
    args.ok = true;
    return args;
}

/**
 * The verb table from docs/design/control_plane.md section 1, in code.
 *
 * The two crossed pairs are deliberate and are the reason this mapping is a
 * function rather than a cast: the DOCUMENT verbs are named for what an
 * operator means, the WIRE constants for what the 2021 machine does. "stop the
 * solve" is cmd_HALT (halt_to_idle); "halt the service" is cmd_STOP (process
 * stop).
 */
int wireCommandFor(pf_ProblemCommandVerb verb)
{
    switch (verb)
    {
    case pf_ProblemCommandVerb::Start:          return pfCmd_ns::cmd_SOLVE;
    case pf_ProblemCommandVerb::Pause:          return pfCmd_ns::cmd_PAUSE;
    case pf_ProblemCommandVerb::Resume:         return pfCmd_ns::cmd_RESUME;
    case pf_ProblemCommandVerb::Stop:           return pfCmd_ns::cmd_HALT;
    case pf_ProblemCommandVerb::Halt:           return pfCmd_ns::cmd_STOP;
    case pf_ProblemCommandVerb::RequestResults: return pfCmd_ns::cmd_RESULTS;
    case pf_ProblemCommandVerb::Patch:          return pfCmd_ns::cmd_PATCH;
    }
    return pfCmd_ns::cmd_SOLVE;
}

/**
 * The status codes that COUNT as an acknowledgement of a verb, per target.
 *
 * An empty set means the runtime defines no acknowledgement for that verb, and
 * that is a statement about the product, not an oversight here: cmd_SOLVE,
 * cmd_HALT and cmd_STOP have carried no lifecycle report since 2021, and
 * inventing one would mean adding publishes to the frozen dispatch path. Those
 * verbs therefore exit 0 on a successful PUBLISH and say on stdout that the
 * publish is all that is confirmed, rather than
 * treating "no reply" as success without saying so.
 *
 * A mid answers a pause on BOTH faces, so both codes are accepted for one
 * target; whichever arrives first satisfies it.
 */
/**
 * Every envelope a campaign slot accumulated, in one list. The collector sorts
 * arrivals into buckets by scope and finality; a request_results answer can
 * land in any of them depending on which node produced it, so all of them are
 * read rather than guessing which one a mid's reply will use.
 *
 * The list is pf_Results_CommandEnvelopes()
 * (pf_Results_Gateway.cpp), which reads the final node:* envelopes as well --
 * a request_results addressed to a mid is answered by its node:<id> envelope.
 * Both readers of this list are this command path; the campaign's own
 * document is written from the slot's own fields.
 */
std::vector<pf_ResultsEnvelope> collectedEnvelopes(const pf_CampaignResults& results)
{
    return pf_Results_CommandEnvelopes(results);
}

/**
 * Appends the envelopes a request_results caused to the results
 * document as a nodeResults[] section.
 *
 * APPENDS, and does not rewrite: the document already on disk is the
 * submission's own account of its campaign, and a control command that
 * overwrote it would destroy the record it is asked to add to. The same section
 * carries a submission's per-master results (returnScopes), which is why the
 * key is a plain array of envelopes rather than a schema of its own.
 *
 * A missing or unreadable document is reported and skipped rather than
 * created: writing a fresh results document from a control command would
 * fabricate a campaign record that no solve produced.
 *
 * Returns false when envelopes arrived but the named document could not be
 * read or appended to; true when appended or there were no envelopes.
 */
bool appendNodeResults(
    const std::string& outFile,
    const pf_ProblemCommand& command,
    const pf_CampaignResults& campaign)
{
    const std::vector<pf_ResultsEnvelope> envelopes = collectedEnvelopes(campaign);
    if (envelopes.empty())
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "WARNING: no envelope arrived, so nothing was appended to '"
                      << outFile << "'.\n";
            std::cerr << pf_record.str();
        }
        return true;
    }

    pf_JsonValue document;
    pf_Status readStatus = pf_Json::readFile(outFile, document);
    if (!readStatus || !document.isObject())
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "ERROR: '" << outFile << "' could not be read as a results document, so\n"
                      << "         the " << envelopes.size()
                      << " collected envelope(s) were not appended.\n";
            std::cerr << pf_record.str();
        }
        return false;
    }

    pf_JsonValue nodeResults = pf_JsonValue::array();
    if (const pf_JsonValue* existing = document.find("nodeResults"))
    {
        if (existing->isArray()) nodeResults = *existing;
    }

    for (const pf_ResultsEnvelope& envelope : envelopes)
    {
        pf_JsonValue entry = pf_JsonValue::object();
        entry["commandId"] = command.commandId;
        entry["producerServiceId"] = envelope.producerServiceId;
        // COMMAND ENVELOPES ARE DOCUMENT ENVELOPES. The
        // appended entry is written as the submission's own envelopes are
        // (envelopeDocument(): every field the wire marks absent is `null`); the
        // wire form (0.0 plus the marker) stays on the wire.
        entry["envelope"] = envelopeDocument(envelope);
        nodeResults.asArray().push_back(entry);
    }

    document["nodeResults"] = nodeResults;

    const pf_Status written = pf_Json::writeFile(outFile, document);
    if (!written)
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "ERROR: could not append nodeResults to '" << outFile << "': "
                      << (written.error() ? written.error()->message : "") << "\n";
            std::cerr << pf_record.str();
        }
        return false;
    }
    {
        std::ostringstream pf_record;
        pf_record.copyfmt(std::cout);
        pf_record << "Appended " << envelopes.size() << " envelope(s) to " << outFile
                  << " as nodeResults[]\n";
        std::cout << pf_record.str();
    }
    return true;
}

std::vector<std::string> ackCodesFor(pf_ProblemCommandVerb verb)
{
    switch (verb)
    {
    case pf_ProblemCommandVerb::Pause:
        return { pf_ErrorCodes::SubproblemPaused, pf_ErrorCodes::RmpPaused };
    case pf_ProblemCommandVerb::Resume:
        return { pf_ErrorCodes::SubproblemResumed, pf_ErrorCodes::RmpResumed };
    case pf_ProblemCommandVerb::Patch:
        // The addressed master's record, once it applied the
        // keys it reads and its relay of the target's own keys is
        // acknowledged or its wait ended.
        return { pf_ErrorCodes::RmpPatched };
    case pf_ProblemCommandVerb::RequestResults:
    case pf_ProblemCommandVerb::Start:
    case pf_ProblemCommandVerb::Stop:
    case pf_ProblemCommandVerb::Halt:
        break;
    }
    return std::vector<std::string>();
}

/**
 * A patch's limits as cmd_PATCH options, one per key, named by
 * the codec's key (the master and the leaf read them by that name).
 */
std::vector<std::pair<std::string, std::string>> patchLimitOptions(const pf_LimitValues& limits)
{
    std::vector<std::pair<std::string, std::string>> options;
    if (limits.hasReplyTimeoutSeconds)
        options.emplace_back("replyTimeoutSeconds", std::to_string(limits.replyTimeoutSeconds));
    if (limits.hasReadinessSeconds)
        options.emplace_back("readinessSeconds", std::to_string(limits.readinessSeconds));
    if (limits.hasInnerIterationBound)
        options.emplace_back("innerIterationBound", std::to_string(limits.innerIterationBound));
    if (limits.hasEngineTimeLimitSeconds)
        options.emplace_back("engineTimeLimitSeconds", std::to_string(limits.engineTimeLimitSeconds));
    if (limits.hasInnerTimeLimitSeconds)
        options.emplace_back("innerTimeLimitSeconds", std::to_string(limits.innerTimeLimitSeconds));
    return options;
}

void reportCommit(const pf_ProblemInput_Commit& commit)
{
    // Observer work borrows the committing thread, so it stays to logging only.
    // Reacting to requiresSolveInterrupt needs a solve controller, which is
    // future work; the hook exists so that wiring is a local change.
    {
        std::ostringstream pf_record;
        pf_record.copyfmt(std::cout);
        pf_record << "Problem definition committed: revision " << commit.newRevision
                  << ", content hash " << commit.newContentHash
                  << (commit.fullReplacement ? " (full replacement)" : " (update)")
                  << (commit.requiresSolveInterrupt ? ", requires solve interrupt" : "")
                  << "\n";
        std::cout << pf_record.str();
    }
}


//---------------------------------------------------------------------------
// --dump-staging.
//
// Write the STAGING PLAN for a projected graph: one directory per compile
// unit, in the goldens' reshaped <serviceId>_<role>/ form, through the SAME
// pf_StagingDump::writeUnit() the runtime's PF_ZIMPL_DUMP_DIR hook goes
// through.
//
// THE ROUND TRIP IS LOAD-BEARING AND IS NOT AN OPTIMISATION.
//
// The graph pf_ProblemGraph_Builder hands back in memory is NOT the graph the
// OverallProblem listener walks. What goes on the wire is
// graph.serializedGraph, and the listener calls reconstructGraph() on it. That
// round trip changes bytes: pf_GraphMap's writer frames every listing as
// "<begin>\n" + payload + "\n<end>\n" (pf_GraphMap::flushGraphMap()) and its
// reader rebuilds one with `listing += aLine + "\n"`
// (pf_GraphMap::loadGraphMap()), so a trailing newline arrives that the payload
// did not have. The DATA path then removes it -- setData() is followed by
// trimData() in loadGraphMap() -- and the three MODEL-SOURCE paths do not (in
// loadGraphMap() as well). The result is exactly +1 byte on every model source
// and +0 on every data file, which is what the staging goldens measure
// (pf003m/Pf_003.zpl 4473 -> 4474).
//
// So this function performs the same round trip through the same code rather
// than reproducing its effect. A hand-written "+1 newline on model sources"
// would be a second implementation of a rule that already exists.
//
// STDOUT IS NOT TOUCHED. pf_GraphMap's reader is full of
// `#if Debug_Output >= 1` writes, compiled in when the CMake option
// PF_DEBUG_OUTPUT is ON (OFF by default, pf_Globals.h's own
// value a guarded default of 0), so the round trip can be a talkative
// operation. Everything this function does
// is therefore performed with std::cout's streambuf pointed at a local sink
// and restored afterwards -- the same mechanism pf_ZimplSeam uses for the
// opposite purpose -- so `pf_App --dry-run --dump-staging <dir>` prints
// exactly what `pf_App --dry-run` prints, byte for byte, and only writes
// files (measured).
//---------------------------------------------------------------------------
//---------------------------------------------------------------------------
// THE ROUND TRIP, THE ADAPTER AND THE PLAN, ONCE.
//
// --dump-staging and --deep need exactly the same three steps, and there is
// ONE implementation of them: this prologue, which both flags call -- the
// same reconstructGraph(), the same buildStagingInput(), the same
// pf_StagingPlan::build(), and the same three stderr refusals in the same
// order, with the FLAG NAME passed in so that --dump-staging's text is the
// same byte for byte. pf_StagingParity proves it.
//
// THE SINK ON FAILURE. This function silences std::cout for the round trip
// -- pf_GraphMap's reader is full of `#if Debug_Output >= 1` writes,
// compiled in when PF_DEBUG_OUTPUT is ON (OFF by default) -- so a GENUINE
// error printed during the round trip would be swallowed. On failure the
// sink's contents are written to STDERR before the refusal line. On success
// the sink is discarded, so a passing run prints exactly what a run without
// the flag prints, which is the byte claim --deep rests on.
//---------------------------------------------------------------------------
bool buildRoundTripPlan(
    const pf_ProblemGraph&                graph,
    const char*                           flagLabel,
    const char*                           consequence,
    pf_StagingPlan_Graph::pf_StagingWalk& walk,
    pf_StagingPlan::pf_StagingPlanResult& plan)
{
    std::ostringstream       stagingSink;
    std::streambuf* const    savedCout = std::cout.rdbuf(stagingSink.rdbuf());

    pf_Graph roundTripGraph;
    const int reconstructed = roundTripGraph.reconstructGraph(graph.serializedGraph);

    const bool resolved =
        (reconstructed == 0)
            ? pf_StagingPlan_Graph::buildStagingInput(&roundTripGraph, walk)
            : false;

    std::cout.rdbuf(savedCout);

    const bool failed =
        (reconstructed != 0) || !resolved ||
        (walk.status == pf_StagingPlan_Graph::WalkStatus::NoMasters);

    // F-D: what the round trip said, on the stream a diagnostic belongs on.
    if (failed && !stagingSink.str().empty())
    {
        std::cerr << stagingSink.str();
    }

    if (reconstructed != 0)
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "\n" << flagLabel << ": the projected graph could not be "
                         "reconstructed; " << consequence << ".\n";
            std::cerr << pf_record.str();
        }
        return false;
    }
    if (!resolved)
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "\n" << flagLabel << ": a mid node's master half is missing from "
                         "the graph, so the hierarchy cannot be resolved and "
                      << consequence << ".\n";
            std::cerr << pf_record.str();
        }
        return false;
    }
    if (walk.status == pf_StagingPlan_Graph::WalkStatus::NoMasters)
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "\n" << flagLabel << ": the projected graph contains no RMP "
                         "module, so there is nothing to stage.\n";
            std::cerr << pf_record.str();
        }
        return false;
    }

    plan = pf_StagingPlan::build(walk.input);
    return true;
}


//---------------------------------------------------------------------------
// --deep.
//
// The reviewer. It runs the plan the line above builds and COMPILES every unit
// through pf_ZimplSeam::compile(), which is the same choke point the two
// solver managers go through. It needs no manager and no MaterializeDir: the
// seam's compile() is a free function over process-wide statics
// (pf_ZimplSeam.cpp).
//
// THE POINTER MAP is built here because it is the one thing that needs the
// DOCUMENT and the GRAPH at once. pf_ProblemGraph_Builder creates one module
// per (node, service role) pair and keys it by placementKey()
// (pf_ProblemGraph_Builder::build()), and the same pair names the model it
// is projected from. Walking the document's services and asking the graph for
// the module at that key therefore gives moduleId -> the model's JSON Pointer,
// which is the smallest document node a repair would edit.
//
// STDOUT IS NOT TOUCHED, on either path. Every refusal goes to stderr through
// pf_ProblemInput_Report::toText(), which is exactly where and how the codec's
// own refusals are printed twelve hundred lines above.
//---------------------------------------------------------------------------
std::map<unsigned long long, std::string> modelPointersByModuleId(
    const pf_ProblemDefinition& problem,
    const pf_ProblemGraph&      graph)
{
    std::map<unsigned long long, std::string> pointers;

    for (const auto& nodeItem : problem.nodes)
    {
        const pf_ProblemNodeSpec& node = nodeItem.second;
        for (const auto& serviceItem : node.services)
        {
            const pf_ProblemServiceBindingSpec& service = serviceItem.second;
            const std::string key =
                pf_ProblemGraph_Builder::placementKey(node.id, service.role);
            // THE POINTER CARRIES /source, and that is the tree's own zimpl.*
            // discipline rather than a choice made here: the codec's
            // zimpl.marker_pairing fires at `itemPointer + "/source"`
            // (pf_ProblemInput.cpp, validateZimplContent(), where itemPointer
            // is "/resources/models/<id>"). A compile failure is a statement
            // about the model's SOURCE, and the source node is the smallest
            // thing a repair would edit.
            const std::string pointer =
                "/resources/models/" + pf_Json::escapePointerToken(service.modelRef) +
                "/source";

            const auto master = graph.masterByServiceKey.find(key);
            if (master != graph.masterByServiceKey.end() && master->second != nullptr)
            {
                pointers[master->second->getId()] = pointer;
            }
            const auto child = graph.subproblemByServiceKey.find(key);
            if (child != graph.subproblemByServiceKey.end() && child->second != nullptr)
            {
                pointers[child->second->getId()] = pointer;
            }
        }
    }
    return pointers;
}

bool runDeepCheck(
    const pf_ProblemDefinition& problem,
    const pf_ProblemGraph&      graph,
    bool                        noAdvisories,
    const std::string&          manifestDir,
    const std::string&          monolithPath,
    pf_ProblemInput_Report&     report,
    std::string&                monolithIoError)
{
    monolithIoError.clear();

    pf_StagingPlan_Graph::pf_StagingWalk walk;
    pf_StagingPlan::pf_StagingPlanResult plan;

    if (!buildRoundTripPlan(graph, "--deep", "no unit was compiled", walk, plan))
    {
        return false;
    }

    // The DOCUMENT is handed in as well as the plan, because two of the
    // rule families need it and neither can be answered from the plan
    // alone -- the resource path's declarations live on a boundary, and the
    // coverage combination is a property of the topology. pf_ProblemDefinition
    // is a pf_ProblemInput.h type and is DDS-free, so pf_DeepCheck stays
    // DDS-free: `g++ -fsyntax-only -I. -Ipf_zimpl pf_DeepCheck.cpp` is still
    // exit 0 with no output, which is the property the split exists to keep.
    const pf_DeepCheck::Result result =
        pf_DeepCheck::run(plan, modelPointersByModuleId(problem, graph),
                          problem.problemId, problem, noAdvisories, manifestDir,
                          report);

    // THE ADVISORY IS NOT IN THIS VERDICT: result.advisories is deliberately
    // absent from the conjunction, so a
    // document whose only report item is a coverage.* item returns TRUE here and
    // exits 0. Only the compiler's refusals and the conformance rules can fail a
    // deep validation.
    const bool passed = result.unitsFailed == 0U && result.stagingFailed == 0U &&
                        result.rulesRefused == 0U;

    // THE MONOLITH, WRITTEN FROM THE SAME PLAN AND ONLY WHEN THE
    // REVIEWER PASSED. A document whose units do not compile has nothing for a
    // monolith to be equivalent to; the reviewer's report is the answer that
    // user needs, not a file that agrees with nothing.
    if (passed && !monolithPath.empty())
    {
        if (!pf_DeepCheck::writeMonolith(plan, problem, monolithPath, report,
                                         result.rootEpigraphWeight, monolithIoError))
        {
            return false;
        }
    }

    return passed;
}


//---------------------------------------------------------------------------
// THE QUERY-PLACEMENT RULE.
//
// --deep REQUIRES RESOLVABLE SERVICE IDS, and a dry run cannot give it them for
// a query placement. The tree states the reason itself, in the block that mints
// the substitutes (pf_Submit_Flow.cpp, "Query placements have no resolved IDs in
// a dry run ... explicit placements are honoured for real, so a fully explicit
// definition dry-runs to exactly the graph it would publish"). The
// contrapositive is the rule: a QUERY definition does NOT dry-run to the graph
// it would publish -- its ids are 9000000000000000NN -- and a reviewer that
// compiled that graph would judge units keyed by ids that appear in none of the
// document's own data files. MEASURED, not inferred: the wb002 document refused
// with four Zimpl errors under placeholders and compiled rc=0 with the same
// models, the same data and the same topology once its four placements named
// real ids.
//
// So the stage REFUSES WITHOUT COMPILING: one item per query-placed binding,
// naming the limitation and the repair. It is a CAPABILITY statement about the
// reviewer, which is why its code is placement.* rather than zimpl.*: no Zimpl
// rule is broken and no unit is compiled.
//
// auto and spawn never reach here -- translatePlacements() refuses them above
// with exit_PlacementUnresolved -- so QUERY is the only unresolved kind the
// deep stage can meet.
//---------------------------------------------------------------------------
std::size_t reportQueryPlacements(
    const pf_ProblemDefinition& problem,
    pf_ProblemInput_Report&     report)
{
    std::size_t refused = 0U;

    for (const auto& nodeItem : problem.nodes)
    {
        const pf_ProblemNodeSpec& node = nodeItem.second;
        for (const auto& serviceItem : node.services)
        {
            const pf_ProblemServiceBindingSpec& service = serviceItem.second;
            if (service.placement.mode != pf_PlacementSpec::Mode::Query) continue;

            // The smallest document node a repair would edit is the placement
            // itself, and the codec spells this pointer exactly this way
            // (pf_ProblemInput.cpp, validateProblemSemantics(), for the node
            // and service halves).
            const std::string pointer =
                "/topology/nodes/" + pf_Json::escapePointerToken(node.id) +
                "/services/" +
                pf_Json::escapePointerToken(pf_ProblemInput::toString(service.role)) +
                "/placement";

            report.error(
                pointer,
                "placement.deep_requires_explicit",
                "deep validation requires resolved service ids; this binding uses"
                " query placement -- make it explicit, or validate without --deep");
            ++refused;
        }
    }
    return refused;
}


void writeStagingDump(const pf_ProblemGraph& graph, const std::string& outDir)
{
    pf_StagingPlan_Graph::pf_StagingWalk walk;
    pf_StagingPlan::pf_StagingPlanResult plan;

    if (!buildRoundTripPlan(graph, "--dump-staging", "no staging plan was written",
                            walk, plan))
    {
        return;
    }

    for (std::size_t unitIdx = 0; unitIdx < plan.units.size(); ++unitIdx)
    {
        const pf_StagingPlan::pf_StagingUnit& unit = plan.units[unitIdx];

        // The reviewer side writes DIRECTLY in the goldens' reshaped form.
        // There is no per-module campaign sequence here -- nothing is
        // compiled, so nothing is set up twice -- which is why the runtime's
        // <serviceId>/m<moduleId>-c<seq>/ layout has no counterpart on this
        // side and the harness reshapes only the runtime's output.
        std::ostringstream unitDir;
        unitDir << outDir << "/" << unit.serviceId << "_" << unit.roleText;

        std::vector<pf_StagingDump::File> sources;
        {
            pf_StagingDump::File entry;
            entry.logicalName = unit.entryFileName;
            entry.bytes       = unit.entryBytes;
            sources.push_back(entry);
        }

        std::vector<pf_StagingDump::File> data;
        for (std::size_t d = 0; d < unit.dataFiles.size(); ++d)
        {
            pf_StagingDump::File file;
            file.logicalName = unit.dataFiles[d].logicalName;
            file.bytes       = unit.dataFiles[d].bytes;
            data.push_back(file);
        }

        // Block k is the k-th child the master associated. blocks.txt is
        // written for a master even when this vector is empty, and never for a
        // leaf; pf_StagingDump decides that from the role.
        std::vector<pf_StagingDump::Block> blocks;
        for (std::size_t k = 0; k < unit.orderedChildServiceIds.size(); ++k)
        {
            pf_StagingDump::Block block;
            std::ostringstream    serviceText;
            serviceText << unit.orderedChildServiceIds[k];
            block.serviceId = serviceText.str();
            block.block     = static_cast<int>(k);
            blocks.push_back(block);
        }

        // LR -- local.txt. The block ids this master prices in its own
        // process, in the plan's block order. Empty for every document that
        // designates none, and pf_StagingDump then writes no file, so an
        // existing case's dump is byte-identical either way.
        std::vector<std::string> localBlockIds;
        for (std::size_t l = 0; l < unit.localChildren.size(); ++l)
        {
            std::ostringstream idText;
            idText << unit.localChildren[l].blockId;
            localBlockIds.push_back(idText.str());
        }

        pf_StagingDump::writeUnit(
            unitDir.str(),
            unit.roleText,
            unit.entryFileName,
            unit.conNameFormatFull ? pf_StagingDump::ConNameForm::Full
                                   : pf_StagingDump::ConNameForm::Default,
            unit.generateTbl,
            unit.storageModeHybrid ? pf_StagingDump::StorageMode::Hybrid
                                   : pf_StagingDump::StorageMode::MemoryOnly,
            sources,
            data,
            blocks,
            localBlockIds);
    }
}

// THE ROUND TRIP'S PARTICIPANTS, read from the
// built-in data. A participant cannot be named by service id without a QoS
// change, so the matched endpoints' participant keys are what is counted.
// The command path's match wait and the submit path read the same counts
// with the same code.
std::string participantKeyOf(const DDS::BuiltinTopicKey_t& key)
{
    return std::string(reinterpret_cast<const char*>(&key.value[0]), sizeof(key.value));
}

// The participants of a reader's matched writers; false when the builtin data
// is unavailable (then the count alone is used). A nil reader has none.
bool publicationParticipants(DDS::DataReader_ptr reader, std::set<std::string>& out, long& count)
{
    out.clear();
    count = 0;
    if (CORBA::is_nil(reader)) return true;
    DDS::InstanceHandleSeq handles;
    if (reader->get_matched_publications(handles) != DDS::RETCODE_OK) return false;
    count = static_cast<long>(handles.length());
    for (CORBA::ULong i = 0; i < handles.length(); ++i)
    {
        DDS::PublicationBuiltinTopicData data;
        if (reader->get_matched_publication_data(data, handles[i]) != DDS::RETCODE_OK)
        {
            return false;
        }
        out.insert(participantKeyOf(data.participant_key));
    }
    return true;
}

// The participants of a writer's matched readers; the same contract.
bool subscriptionParticipants(DDS::DataWriter_ptr writer, std::set<std::string>& out, long& count)
{
    out.clear();
    count = 0;
    if (CORBA::is_nil(writer)) return true;
    DDS::InstanceHandleSeq handles;
    if (writer->get_matched_subscriptions(handles) != DDS::RETCODE_OK) return false;
    count = static_cast<long>(handles.length());
    for (CORBA::ULong i = 0; i < handles.length(); ++i)
    {
        DDS::SubscriptionBuiltinTopicData data;
        if (writer->get_matched_subscription_data(data, handles[i]) != DDS::RETCODE_OK)
        {
            return false;
        }
        out.insert(participantKeyOf(data.participant_key));
    }
    return true;
}

} // namespace

namespace pf_Submit_Flow
{

bool selectsCommandPath(int argc, ACE_TCHAR* argv[])
{
    for (int i = 1; i < argc; ++i)
    {
        if (std::string(ACE_TEXT_ALWAYS_CHAR(argv[i])) == "--command") return true;
    }
    return false;
}

bool selectsUpdatePath(int argc, ACE_TCHAR* argv[])
{
    for (int i = 1; i < argc; ++i)
    {
        if (std::string(ACE_TEXT_ALWAYS_CHAR(argv[i])) == "--update") return true;
    }
    return false;
}

std::string makeCorrelationId(
    const std::string& problemId,
    unsigned long long revision,
    const std::string& contentHash,
    unsigned long long appServiceId,
    const std::string& submission)
{
    return pf_Results_MakeCorrelationId(problemId, revision, contentHash, appServiceId, submission);
}

// The submission token: 64 random bits in hex, one per
// submission and one per update, stamped on every module the builder makes
// (pf_ProblemGraph_BuildOptions::submissionToken). Random rather than derived:
// the correlation id plus a counter would repeat across two processes that
// submit one definition (two pf_App runs, each at its counter's first
// value), and a token that repeats is no key. The token
// is also the last field of the submission's correlation id, so it
// reaches every envelope and every status record the campaign produces, and
// the application's own documents and stdout, through the id.
static std::string makeSubmissionToken()
{
    return pf_Results_MakeSubmissionToken();
}

//===========================================================================//
// The --update invocation.
//===========================================================================//

struct UpdateArgs
{
    std::string updateFile;
    std::string againstFile;
    std::string sourceRoot;
    std::string outFile;
    long waitSeconds = 60;
    bool dryRun = false;
    bool deep = false;     // requires --dry-run
    bool ok = false;
    bool usageRequested = false;
};

void printUpdateUsage()
{
    {
        std::ostringstream pf_record;
        pf_record.copyfmt(std::cerr);
        pf_record << "Usage: pf_App --update <update.json> --against <topology.json>\n"
            << "              [--source-root <dir>] [--wait <sec>] [--out <file>]\n"
            << "              [--dry-run [--deep]]\n"
            << "\n"
            << "  --update       pf.problem_update.v1 document to apply.\n"
            << "  --against      Topology snapshot written by a previous --problem\n"
            << "                 run (<out>.topology.json). Supplies the definition\n"
            << "                 the update is applied to and the placements the\n"
            << "                 republished modules are addressed through.\n"
            << "  --source-root  Directory the embedded definition's model and data\n"
            << "                 files resolve against. Required unless every source\n"
            << "                 in the document is inline: an update REBUILDS the\n"
            << "                 graph, and a graph needs the model text.\n"
            << "  --wait         Seconds to wait for a halt to be acknowledged when\n"
            << "                 the update interrupts a solve, and for the selected\n"
            << "                 OverallProblem service to acknowledge and answer the\n"
            << "                 update. Default 60. A positive\n"
            << "                 whole number, 1 to 2147483647; anything else is a\n"
            << "                 usage error.\n"
            << "  --out          Base name for the NEW topology snapshot. Defaults to\n"
            << "                 the --against path with .topology.json removed.\n"
            << "  --dry-run      Apply the update and run its rules -- the codec's,\n"
            << "                 the staging's, the compatibility gate -- and print the\n"
            << "                 republish set, with no DDS participant and no InfoRepo.\n"
            << "                 Nothing is published and no snapshot is written.\n"
            << "                 The live update runs the same stage first.\n"
            << "  --deep         With --dry-run: the deep review a submission's\n"
            << "                 --dry-run --deep runs, on the updated definition.\n"
            << "\n"
            << "Exit codes:\n"
            << "  0 delivered: the selected OverallProblem service answered\n"
            << "    update.distributed, and only then is the new snapshot written\n"
            << "  4 rejected: stale base revision, illegal against the running\n"
            << "    system, invalid document, or a feature this runtime refuses\n"
            << "  6 transport error: no OverallProblem reader matched\n"
            << "    (transport.no_match), the write was not acknowledged, or no\n"
            << "    answer within --wait (transport.timeout); nothing written\n"
            << "  9 the OverallProblem service NACKed the update; nothing written\n";
        std::cerr << pf_record.str();
    }
}

UpdateArgs parseUpdateArgs(int argc, ACE_TCHAR* argv[])
{
    UpdateArgs args;
    // --help anywhere asks for the usage, before an option takes it as its value (the advertised `pf_App --update --help`)
    for (int i = 1; i < argc; ++i)
    {
        const std::string a = ACE_TEXT_ALWAYS_CHAR(argv[i]);
        if (a == "--help" || a == "-h") { args.usageRequested = true; return args; }
    }
    for (int i = 1; i < argc; ++i)
    {
        const std::string a = ACE_TEXT_ALWAYS_CHAR(argv[i]);
        if (a == "--update" && i + 1 < argc)            args.updateFile = ACE_TEXT_ALWAYS_CHAR(argv[++i]);
        else if (a == "--against" && i + 1 < argc)      args.againstFile = ACE_TEXT_ALWAYS_CHAR(argv[++i]);
        else if (a == "--source-root" && i + 1 < argc)  args.sourceRoot = ACE_TEXT_ALWAYS_CHAR(argv[++i]);
        else if (a == "--out" && i + 1 < argc)          args.outFile = ACE_TEXT_ALWAYS_CHAR(argv[++i]);
        else if (a == "--dry-run")                      args.dryRun = true;
        else if (a == "--deep")                         args.deep = true;
        else if (a == "--wait" && i + 1 < argc)
        {
            const std::string value = ACE_TEXT_ALWAYS_CHAR(argv[++i]);
            if (!parseWaitSeconds(value, args.waitSeconds))
            {
                reportBadWait(value);
                printUpdateUsage();
                return args;
            }
        }
        else if (a == "--help" || a == "-h")            { args.usageRequested = true; return args; }
        else if (a.rfind("--", 0) == 0)
        {
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cerr);
                pf_record << "Unknown or incomplete argument: " << a << "\n\n";
                std::cerr << pf_record.str();
            }
            printUpdateUsage();
            return args;
        }
    }
    if (args.updateFile.empty() || args.againstFile.empty())
    {
        std::cerr << "ERROR: --update requires --against <topology.json>.\n\n";
        printUpdateUsage();
        return args;
    }
    // --deep is a --dry-run facility here too.
    if (args.deep && !args.dryRun)
    {
        std::cerr << "--deep requires --dry-run.\n\n";
        printUpdateUsage();
        return args;
    }
    args.ok = true;
    return args;
}

/**
 * D11 SAYS THE SNAPSHOT IS A FILE, AND A FILE IS NOT A RUNTIME.
 *
 * validateUpdateAgainstRuntime's whole job is to judge an update against what
 * the constellation is DOING -- U1 through U4 all turn on "does this subtree
 * hold a Solving or Paused node". Feeding it the runStates that were written
 * to disk when the campaign is published would have it judge a photograph:
 * every node reads Setup forever, a paused node reads Setup, and a finished
 * campaign reads Setup too.
 *
 * So the file supplies the SHAPE (nodes, placements, the embedded definition)
 * and a short listen on PF_SERVICE_STATUS supplies the STATE. The window is
 * deliberately short and deliberately passive: nothing is published, so an
 * update that turns out to be illegal has still cost the running system
 * nothing at all.
 *
 * WHAT SILENCE MEANS. A node nothing is heard from keeps the file's state
 * rather than being demoted to Unknown. The channel is a report of EVENTS --
 * a service that is quietly solving publishes nothing -- so "no record" is not
 * evidence of idleness, and treating it as such would let an update through
 * precisely when the system is busiest.
 *
 * pf_Child_Status_Listener is reused verbatim: it decodes PF_SERVICE_STATUS,
 * drops the DataReader's own service id, and hands back originServiceId, category,
 * code and scope, which is exactly the tuple this mapping needs. The one thing
 * it is built for that does not apply here is the arrival hook -- there is no
 * reply table on this side -- and it is simply not set.
 */
void refreshRunStatesFromRuntime(
    pf_RuntimeTopologySummary& summary,
    pf_Participant& participant,
    pf_Subscriber& subscriber,
    unsigned long long appServiceId,
    long listenMilliseconds)
{
    std::map<std::uint64_t, std::string> nodeForService;
    for (const auto& nodeItem : summary.nodes)
    {
        for (const std::uint64_t serviceId : nodeItem.second.placementServiceIds)
        {
            nodeForService.emplace(serviceId, nodeItem.first);
        }
    }

    pf_Child_Status_Reader statusReader;
    if (statusReader.setReader(appServiceId, &participant, &subscriber) != 0)
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "WARNING: could not subscribe to PF_SERVICE_STATUS; the update will be\n"
                      << "         judged against the snapshot's recorded states rather than\n"
                      << "         observed ones.\n";
            std::cerr << pf_record.str();
        }
        return;
    }

    const pf_RawClock::time_point deadline =
        pf_RawClock::now() + std::chrono::milliseconds(listenMilliseconds);
    std::vector<pf_ChildStatusRecord> observed;
    while (pf_RawClock::now() < deadline)
    {
        std::vector<pf_ChildStatusRecord> batch;
        if (statusReader.getListener() != nullptr)
        {
            statusReader.getListener()->drainStatuses(batch);
        }
        observed.insert(observed.end(), batch.begin(), batch.end());
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }

    std::size_t applied = 0U;
    for (const pf_ChildStatusRecord& record : observed)
    {
        const auto owner = nodeForService.find(record.originServiceId);
        if (owner == nodeForService.end()) continue;
        const auto node = summary.nodes.find(owner->second);
        if (node == summary.nodes.end()) continue;

        if (record.code == pf_ErrorCodes::SubproblemPaused ||
            record.code == pf_ErrorCodes::RmpPaused)
        {
            node->second.runState = pf_NodeRunState::Paused;
            applied++;
        }
        else if (record.code == pf_ErrorCodes::SubproblemResumed ||
                 record.code == pf_ErrorCodes::RmpResumed)
        {
            node->second.runState = pf_NodeRunState::Idle;
            applied++;
        }
        else if (pf_StatusRecordFailsNode(record.category))
        {
            node->second.runState = pf_NodeRunState::Failed;
            applied++;
        }
    }

    {
        std::ostringstream pf_record;
        pf_record.copyfmt(std::cout);
        pf_record << "PF_UPDATE observed: " << observed.size() << " status record(s) in "
                  << listenMilliseconds << "ms, " << applied << " applied to runStates\n";
        std::cout << pf_record.str();
    }
}

/** The node a service id belongs to, or empty. */
std::string nodeForServiceId(
    const pf_RuntimeTopologySummary& summary,
    std::uint64_t serviceId)
{
    for (const auto& nodeItem : summary.nodes)
    {
        for (const std::uint64_t placed : nodeItem.second.placementServiceIds)
        {
            if (placed == serviceId) return nodeItem.first;
        }
    }
    return std::string();
}

// The staging rules, defined below beside
// run(); the update path runs them on its updated definition too.
std::size_t runStagingRules(const pf_ProblemDefinition& problem, pf_ProblemInput_Report& report);

int runUpdate(int argc, ACE_TCHAR* argv[])
{
    const UpdateArgs args = parseUpdateArgs(argc, argv);
    if (args.usageRequested) { printUpdateUsage(); return exit_Ok; }
    if (!args.ok) return exit_InvalidProblem;

    std::cout << "\n";
    std::cout << "******************************\n";
    std::cout << "*  PlasticFog App -- update  *\n";
    std::cout << "******************************\n";
    pf_Config::announce("app");   // this process's configuration keys, one record (pf_Config.h)

    //*********************************************************
    //*  1. THE SNAPSHOT AND THE UPDATE (NO DDS YET)          *
    //*********************************************************

    pf_RuntimeTopologySummary snapshot;
    pf_ProblemInput_Report snapshotReport;
    const pf_Status snapshotRead =
        pf_RuntimeTopology::readFile(args.againstFile, snapshot, snapshotReport);
    if (!snapshotRead)
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "Topology snapshot '" << args.againstFile << "' could not be read:\n"
                      << snapshotReport.toText();
            std::cerr << pf_record.str();
        }
        return exit_InvalidProblem;
    }
    if (!snapshot.problem.isObject() || snapshot.problem.asObject().empty())
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "ERROR: the topology snapshot '" << args.againstFile
                      << "' carries no embedded problem document, so there is nothing to\n"
                      << "       update. Re-run the submission to produce a current snapshot.\n";
            std::cerr << pf_record.str();
        }
        return exit_InvalidProblem;
    }

    pf_ProblemUpdate update;
    pf_ProblemInput_Report updateReport;
    const pf_Status updateRead =
        pf_ProblemInput::readUpdateFile(args.updateFile, update, updateReport);
    if (!updateRead)
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "Update document '" << args.updateFile << "' is not valid:\n"
                      << updateReport.toText();
            std::cerr << pf_record.str();
        }
        return exit_InvalidProblem;
    }

    //*********************************************************
    //*  2. THE MANAGER, PRELOADED WITH THE SNAPSHOT          *
    //*********************************************************
    // The embedded document is resolved this time, not skipped as --command
    // skips it: an update REBUILDS the graph, and a graph is model text. That
    // is the whole reason --source-root exists on this invocation.

    pf_ProblemInput_Options loadOptions;
    loadOptions.resolveExternalResources = true;
    loadOptions.sourceRoot = args.sourceRoot;

    pf_ProblemInput_Manager manager;
    pf_ProblemInput_Commit loaded;
    pf_ProblemInput_Report loadReport;
    const pf_Status preloaded =
        manager.submitValue(snapshot.problem, loaded, loadReport, loadOptions);
    if (!preloaded)
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "The problem document embedded in '" << args.againstFile
                      << "' could not be reloaded:\n" << loadReport.toText();
            std::cerr << pf_record.str();
        }
        return exit_InvalidProblem;
    }

    {
        std::ostringstream pf_record;
        pf_record.copyfmt(std::cout);
        pf_record << "\nUpdate '" << update.updateId << "'\n"
                  << "  problem        = " << loaded.snapshot->problemId << "\n"
                  << "  snapshot       = " << args.againstFile << "\n"
                  << "  file revision  = " << snapshot.revision << "\n"
                  << "  held revision  = " << loaded.newRevision << "\n"
                  << "  update base    = " << update.baseRevision << "\n"
                  << "  interrupt      = " << pf_ProblemInput::toString(update.interrupt) << "\n";
        std::cout << pf_record.str();
    }

    // FILE STATE, reported before it is overwritten by observation. Both
    // readings are printed because the difference between them is the whole
    // argument for taking the second one.
    {
        std::ostringstream pf_record;
        pf_record.copyfmt(std::cout);
        pf_record << "  file runStates =";
        for (const auto& nodeItem : snapshot.nodes)
        {
            pf_record << " " << nodeItem.first << ":"
                      << pf_RuntimeTopology::toString(nodeItem.second.runState);
        }
        pf_record << "\n";
        std::cout << pf_record.str();
    }

    //*********************************************************
    //*  THE RULES FIRST, THEN DDS                            *
    //*********************************************************

    try
    {
        // THE UPDATE'S RULES RUN BEFORE ANY DDS
        // ENTITY EXISTS. The apply (the codec's rules), the staging rules, the
        // deep review when asked, both graph builds, the compatibility gate and
        // the republish set all run here, so a refused update never creates a
        // participant and `--dry-run` stops after them with no InfoRepo.
        pf_ServiceId_Manager serviceIdManager;
        unsigned long long appServiceId = 0;
        if (!serviceIdManager.readServiceId("pf_App_Service_Id.ini", appServiceId))
        {
            if (!args.dryRun)
            {
                std::cerr << "\nERROR: could not read the app service ID (pf_App_Service_Id.ini).\n";
                return exit_Transport;
            }
            appServiceId = 0ULL;   // a dry run addresses nobody
        }

        //*********************************************************
        //*  3. APPLY, COMMIT, REBUILD, GATE (Task 1c)            *
        //*********************************************************

        pf_ProblemInput_Commit commit;
        pf_ProblemInput_Report applyReport;
        const pf_Status applied = manager.applyUpdate(update, commit, applyReport, loadOptions);
        if (!applied)
        {
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cerr);
                pf_record << "Update '" << update.updateId << "' was refused:\n"
                          << applyReport.toText();
                std::cerr << pf_record.str();
            }
            return exit_InvalidProblem;
        }

        // THE STAGING RULES RUN ON AN UPDATE'S
        // DEFINITION TOO. An update can change a model's text, so the rules a
        // submission's definition passes -- zimpl.maximize_unsupported,
        // data.precision_exceeds_mps, zimpl.second_objective -- run here on
        // the updated definition, before the graph is rebuilt and before
        // anything is delivered: the same refusal form as applyUpdate's above,
        // the codec's line, exit_InvalidProblem, nothing published.
        {
            pf_ProblemInput_Report stagingReport;
            if (runStagingRules(*commit.snapshot, stagingReport) != 0U)
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "Update '" << update.updateId << "' was refused:\n"
                              << stagingReport.toText();
                    std::cerr << pf_record.str();
                }
                return exit_InvalidProblem;
            }
        }
        // --deep, the reviewer the submission's dry
        // run runs, on the UPDATED definition's graph; below, once the graph
        // is built, with the same report and the same exit.
        const bool deepRequested = args.deep;
        reportCommit(commit);

        const pf_ProblemDefinition& updated = *commit.snapshot;

        // The placements the campaign actually resolved, recovered from the
        // snapshot. An update does not re-run placement resolution: the
        // services it is redistributing to are the ones already running, and
        // asking the registry again could legitimately return a different
        // answer and silently move the problem to a different constellation.
        // A role the updated definition places itself -- explicit ids, or a block
        // in its master's process -- takes nothing from the snapshot
        // (pf_PlacementsAnUpdateKeeps()): the modules published below, the
        // snapshot written after them and the commands that follow it name the
        // definition's services, whatever the snapshot recorded before.
        const std::map<std::string, std::vector<std::uint64_t>> resolvedPlacements =
            pf_PlacementsAnUpdateKeeps(snapshot, updated, &pf_ProblemGraph_Builder::placementKey);

        pf_ProblemGraph_BuildOptions buildOptions;
        buildOptions.resolvedPlacements = resolvedPlacements;
        buildOptions.requireResolvedPlacements = true;
        buildOptions.attachSetupAndSolveCommands = true;
        // AN UPDATE REPUBLISHES AND DOES NOT SOLVE.  Every
        // republished module keeps its cmd_SETUP, which is what adopts it; no
        // master is handed a cmd_SOLVE.  Handed one, the root in the set (on
        // a resource topology, every child edit; on a price
        // topology, whenever the walk-up reached a master) would adopt and then run
        // a campaign addressed to this updater, which has exited by then, under
        // the correlation id the next submission of this revision reuses.  A
        // second campaign is a SUBMISSION of the committed definition.
        buildOptions.attachSolveCommand = false;
        // THE WINDOW, ON EVERY REPUBLISHED MASTER.
        // The submission's build stamps its results window on every master
        // (pf.results.waitSeconds) and the master bounds its reply
        // waits by it; this build stamps it too, or a master
        // that adopted an update's module would wait on the environment deadline
        // alone. The window is the committed document's, taken by the rule the
        // previous revision's build below takes too, so an unchanged window
        // changes no stamp and republishes nothing.
        //
        // THE WINDOW THE CAMPAIGN RAN
        // ON. The snapshot records the window the submission stamped and its
        // source; a window the submission took from its --wait is stamped
        // again here, the document's otherwise. A snapshot that records none
        // keeps the rule above, and the output says so once.
        //
        // An update that CHANGES the
        // window applies it, and its snapshot records `document`.
        std::string stampedWindowSource;
        buildOptions.resultsWaitSeconds = updateStampedWindow(
            snapshot.resultsWaitSource, snapshot.resultsWaitSeconds, updateResultsWindowOf(updated),
            updateResultsWindowOf(*loaded.snapshot), &stampedWindowSource);
        if (snapshot.resultsWaitSource.empty())
        {
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cout);
                pf_record << "PF_UPDATE window: the snapshot records no results window (written before notify1), "
                          << "so the republished masters carry the document's execution.results.waitSeconds="
                          << buildOptions.resultsWaitSeconds << "\n";
                std::cout << pf_record.str();
            }
        }
        buildOptions.returnToServiceId = appServiceId;
        buildOptions.serializeGraph = true;

        // The PREVIOUS revision's graph, built from the definition the snapshot
        // embeds. It exists for one purpose: to be compared against.
        pf_ProblemGraph previousGraph;
        pf_ProblemInput_Report previousBuildReport;
        pf_ProblemGraph_Builder previousBuilder;
        pf_ProblemGraph_BuildOptions previousOptions = buildOptions;
        previousOptions.serializeGraph = false;
        previousOptions.correlationId = "previous";
        previousOptions.resultsWaitSeconds = previousStampedWindow(
            snapshot.resultsWaitSource, snapshot.resultsWaitSeconds, updateResultsWindowOf(*loaded.snapshot));
        const pf_Status previousBuilt = previousBuilder.build(
            *loaded.snapshot, previousOptions, previousGraph, previousBuildReport);
        if (!previousBuilt)
        {
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cerr);
                pf_record << "The previous revision's graph could not be rebuilt, so the walk-up\n"
                          << "rule has nothing to compare against:\n" << previousBuildReport.toText();
                std::cerr << pf_record.str();
            }
            return exit_InvalidProblem;
        }

        // AN UPDATE ADDRESSES THE CAMPAIGN IT UPDATES. The
        // id is the one the submission recorded in the snapshot, never one
        // recomputed here: a recomputed id would name nobody's campaign, since
        // the id carries its submission. The new snapshot records the same id, so a
        // command against it still addresses the running campaign; a NEW
        // submission of the committed definition is a new campaign with its
        // own id (D7). A snapshot that records none falls back to recomputing
        // the id.
        const std::string correlationId = pf_Results_AddressedCorrelationId(
            snapshot.correlationId,
            makeCorrelationId(
                updated.problemId, updated.revision, updated.contentHash, appServiceId, "1"));
        buildOptions.correlationId = correlationId;
        // An update's republished modules carry the update's own token.
        buildOptions.submissionToken = makeSubmissionToken();
        buildOptions.graphFileBase = updated.problemId + "_graph";

        pf_ProblemGraph graph;
        pf_ProblemInput_Report buildReport;
        pf_ProblemGraph_Builder builder;
        const pf_Status built = builder.build(updated, buildOptions, graph, buildReport);
        if (!built)
        {
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cerr);
                pf_record << "Graph projection of the updated definition failed:\n"
                          << buildReport.toText();
                std::cerr << pf_record.str();
            }
            return exit_InvalidProblem;
        }
        if (buildReport.hasWarnings()) std::cerr << buildReport.toText();

        // THE COMPATIBILITY GATE, UNCHANGED. An update is not a back door: the
        // same refusal a submission gets applies here, for the same reason and
        // from the same field. Reaching the runtime through applyUpdate rather
        // than submitFile must not make a refused feature executable.
        if (!graph.compatibleWithCurrentRuntime)
        {
            std::cerr << "ERROR: refusing to redistribute. The updated definition uses a "
                         "feature the current runtime cannot execute:\n";
            for (const std::string& note : graph.runtimeCompatibilityNotes)
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "  - " << note << "\n";
                    std::cerr << pf_record.str();
                }
            }
            PF_LOG_ERROR_NATIVE(
                pf_ErrorCategory::Validation,
                pf_ErrorCodes::InvalidData,
                "problem_id=" << updated.problemId
                    << "; revision=" << updated.revision
                    << "; note_count=" << graph.runtimeCompatibilityNotes.size(),
                "An update was valid and was refused by the runtime compatibility gate.");
            return exit_InvalidProblem;
        }

        //*********************************************************
        //*  4. THE MINIMAL REPUBLISH SET                         *
        //*********************************************************

        std::vector<std::string> walkNotes;
        const std::vector<RepublishEntry> republish = computeRepublishSet(
            updated, *loaded.snapshot, previousGraph, graph, commit.changes, walkNotes);

        for (const std::string& note : walkNotes) std::cout << ("PF_REPUBLISH_WALK " + note + "\n");

        if (republish.empty())
        {
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cerr);
                pf_record << "ERROR: the update committed but names no module to redistribute.\n"
                          << "       Nothing was published; the running system still holds revision "
                          << commit.previousRevision << ".\n";
                std::cerr << pf_record.str();
            }
            // An execution key the update changed
            // that no node reads -- the builder stamps it on no module, so the
            // comparison above found no reader -- is named as not applied.
            for (const std::string& pointer : commit.changes.changedPointers)
            {
                if (pointer.compare(0U, 11U, "/execution/") != 0) continue;
                std::string key = pointer.substr(1U);
                std::replace(key.begin(), key.end(), '/', '.');
                // A window set to the very
                // --wait the campaign ran on changed no stamp; that is the
                // reason, not "read by no node".
                if (key == "execution.results.waitSeconds" && snapshot.resultsWaitSource == "argument"
                    && static_cast<std::uint64_t>(updateResultsWindowOf(updated)) == snapshot.resultsWaitSeconds)
                {
                    {
                        std::ostringstream pf_record;
                        pf_record.copyfmt(std::cerr);
                        pf_record << "       execution.results.waitSeconds is already " << snapshot.resultsWaitSeconds
                                  << " for this campaign (the --wait it ran on), so nothing is redistributed.\n";
                        std::cerr << pf_record.str();
                    }
                    continue;
                }
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "       " << key << " changed and is read by no node, so it is not applied.\n";
                    std::cerr << pf_record.str();
                }
            }
            return exit_InvalidProblem;
        }

        // AN UPDATE THAT NAMES MODULES for
        // one change and also changes an execution key no node reads says so
        // for that key, as the refusal above does, after its own lines; exit
        // 0, no code. A key is read by no node when no master's
        // execution stamps moved (the walk notes no "execution:" reader).
        std::vector<std::string> notAppliedKeys;
        if (std::none_of(walkNotes.begin(), walkNotes.end(), [](const std::string& note) {
                return note.compare(0U, 12U, "execution: '") == 0;
            }))
        {
            for (const std::string& pointer : commit.changes.changedPointers)
            {
                if (pointer.compare(0U, 11U, "/execution/") != 0) continue;
                std::string key = pointer.substr(1U);
                std::replace(key.begin(), key.end(), '/', '.');
                notAppliedKeys.push_back(key);
            }
        }
        const auto sayNotApplied = [&notAppliedKeys, &snapshot, &updated]() {
            for (const std::string& key : notAppliedKeys)
            {
                // A window set to the very
                // --wait the campaign ran on moved no stamp; that is the reason.
                if (key == "execution.results.waitSeconds" && snapshot.resultsWaitSource == "argument"
                    && static_cast<std::uint64_t>(updateResultsWindowOf(updated)) == snapshot.resultsWaitSeconds)
                {
                    {
                        std::ostringstream pf_record;
                        pf_record.copyfmt(std::cerr);
                        pf_record << "       execution.results.waitSeconds is already " << snapshot.resultsWaitSeconds
                                  << " for this campaign (the --wait it ran on), so it is not applied.\n";
                        std::cerr << pf_record.str();
                    }
                    continue;
                }
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "       " << key << " changed and is read by no node, so it is not applied.\n";
                    std::cerr << pf_record.str();
                }
            }
        };

        std::ostringstream scopeOption;
        for (std::size_t i = 0U; i < republish.size(); ++i)
        {
            if (i != 0U) scopeOption << ",";
            scopeOption << republish[i].moduleId;
        }

        // THE REPUBLISHED CHILDREN, ON EVERY
        // REPUBLISHED MASTER. A master that adopts this update's module re-keys
        // its readiness under the update's token; a child the update does not
        // republish never re-reports, so each republished master carries the
        // service ids of its children this update DID republish and of all its
        // children, and keeps every other child ready under the token it had
        // (pf_ReadinessTable::adopt). An attribute, carried by the service's
        // wholesale attribute copy: no IDL field. The graph is serialized again
        // because the map is written from the modules' attributes.
        {
            std::set<std::string> republishedNodes;
            for (const RepublishEntry& entry : republish) republishedNodes.insert(entry.nodeId);
            bool stamped = false;
            for (const RepublishEntry& entry : republish)
            {
                if (entry.role == "subprob_module") continue;
                const auto master = graph.masterByServiceKey.find(
                    pf_ProblemGraph_Builder::placementKey(entry.nodeId, masterRoleOf(updated, entry.nodeId)));
                if (master == graph.masterByServiceKey.end() || master->second == nullptr) continue;
                std::vector<unsigned long long> republishedChildren;
                std::vector<unsigned long long> allChildren;
                for (const pf_ProblemBoundarySpec* const boundary : updated.childBoundaries(entry.nodeId))
                {
                    if (boundary == nullptr) continue;
                    const pf_RuntimeNodeSummary* const child = snapshot.findNode(boundary->childNodeId);
                    if (child == nullptr) continue;
                    const pf_ProblemNodeSpec* const childSpec = updated.findNode(boundary->childNodeId);
                    if (childSpec == nullptr) continue;
                    const bool childRepublished = republishedNodes.count(boundary->childNodeId) != 0U;
                    // the child's services as this update places them (its own explicit ids where the
                    // definition names them), which are the ones the modules above were built for
                    for (const std::uint64_t serviceId :
                         pf_NodeServiceIds(*childSpec, resolvedPlacements, &pf_ProblemGraph_Builder::placementKey))
                    {
                        allChildren.push_back(serviceId);
                        if (childRepublished) republishedChildren.push_back(serviceId);
                    }
                }
                master->second->addAttribute(pf_ReadinessTable::republishedAttribute(),
                    pf_ReadinessTable::formatIds(republishedChildren));
                master->second->addAttribute(pf_ReadinessTable::childrenAttribute(),
                    pf_ReadinessTable::formatIds(allChildren));
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cout);
                    pf_record << "PF_UPDATE republished_children node=" << entry.nodeId
                              << " republished=" << pf_ReadinessTable::formatIds(republishedChildren)
                              << " children=" << pf_ReadinessTable::formatIds(allChildren) << "\n";
                    std::cout << pf_record.str();
                }
                stamped = true;
            }
            if (stamped)
            {
                const std::string graphBase =
                    pf_Graph::privateFileBase(buildOptions.graphFileBase);
                graph.graph->newGraphFile(graphBase, true);
                const bool graphWritten = graph.graph->flushGraph();
                const bool graphClosed = graph.graph->closeGraphFile();
                if (!graphWritten || !graphClosed)
                {
                    std::remove((graphBase + ".g").c_str());
                    std::remove((graphBase + ".gmap").c_str());
                    {
                        std::ostringstream pf_record;
                        pf_record.copyfmt(std::cerr);
                        pf_record << "ERROR: graph.serialization_failed: the stamped update graph "
                                  << "could not be written whole. Nothing was published.\n";
                        std::cerr << pf_record.str();
                    }
                    return exit_InvalidProblem;
                }
                graph.serializedGraph = graph.graph->getGraphStr(graphBase);
                (void)pf_Graph::renameGraphFiles(graphBase, buildOptions.graphFileBase);
                if (graph.serializedGraph.empty())
                {
                    {
                        std::ostringstream pf_record;
                        pf_record.copyfmt(std::cerr);
                        pf_record << "ERROR: the updated graph could not be serialized again after its\n"
                                  << "       republished masters were stamped. Nothing was published.\n";
                        std::cerr << pf_record.str();
                    }
                    return exit_InvalidProblem;
                }
            }
        }


        //*********************************************************
        //*  5. THE DRY STAGE STOPS HERE                          *
        //*********************************************************
        if (deepRequested)
        {
            pf_ProblemInput_Report deepReport;
            std::string monolithIoError;
            if (!runDeepCheck(updated, graph, false, std::string(), std::string(),
                              deepReport, monolithIoError))
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "Deep validation failed for update '" << update.updateId
                              << "':\n" << deepReport.toText();
                    std::cerr << pf_record.str();
                }
                return exit_InvalidProblem;
            }
            // Every non-empty report prints, as the
            // submission's dry run does: hasWarnings() excludes the Advisory
            // level, which would silence coverage.* and the reviewer's
            // advisories on this path. The exit status is untouched.
            if (deepReport.diagnostics().size() != 0U) std::cerr << deepReport.toText();
        }
        if (args.dryRun)
        {
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cout);
                pf_record << "\n-- dry run: the update's rules passed; no DDS participant is created,\n"
                          << "   nothing is published and no snapshot is written --\n";
                std::cout << pf_record.str();
            }
            for (const RepublishEntry& entry : republish)
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cout);
                    pf_record << "PF_REPUBLISH_DRY level=" << entry.level
                              << " nodeId=" << entry.nodeId
                              << " moduleId=" << entry.moduleId
                              << " role=" << entry.role
                              << " revision=" << updated.revision
                              << " reason=" << entry.reason
                              << "\n";
                    std::cout << pf_record.str();
                }
            }
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cout);
                pf_record << "PF_REPUBLISH_DRY_COUNT " << republish.size() << "\n";
                std::cout << pf_record.str();
            }
            sayNotApplied();
            return exit_Ok;
        }

        // This process is about to stand in a constellation: its hosting record from here, one line at exit (pf_Hosting.h).
        pf_Hosting::start("app");
        unsigned long long domainId = 0;
        if (!serviceIdManager.readServiceId("pf_Domain_Id.ini", domainId))
        {
            std::cerr << "\nERROR: could not read the DDS domain ID (pf_Domain_Id.ini).\n";
            return exit_Transport;
        }

        pf_Domain domain;
        domain.setDomain(domainId);

        pf_Participant participant;
        participant.setParticipant(&domain, argc, argv);
        ParticipantUnwindGuard unwindTeardown(participant);

        // CHECKED, because everything below dereferences it. setParticipant
        // reports its own failure and returns; without this the next line
        // creates a publisher on a null participant and the process dies with
        // a segmentation fault instead of an exit code -- which is what an
        // update run against an InfoRepo that is not there did.
        if (!participant.getDdsParticipant_var())
        {
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cerr);
                pf_record << "\nERROR: could not create a DDS participant on domain " << domainId
                          << ", so the update was not applied and nothing was published.\n";
                std::cerr << pf_record.str();
            }
            // Shut down in order, as the submission does.
            pf_ExitGuard::arm(exit_Transport, "application");
            pf_ExitGuard::runVendorShutdown([]() { TheServiceParticipant->shutdown(); });
            return exit_Transport;
        }

        pf_Publisher publisher;
        publisher.setPublisher(&participant);

        pf_Subscriber subscriber;
        subscriber.setSubscriber(&participant);

        long listenMs = 2000;
        if (const char* const tuned = std::getenv("PF_UPDATE_OBSERVE_MS"))
        {
            const long parsed = std::atol(tuned);
            if (parsed > 0) listenMs = parsed;
        }

        pf_RuntimeTopologySummary observedSummary = snapshot;
        refreshRunStatesFromRuntime(
            observedSummary, participant, subscriber, appServiceId, listenMs);

        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cout);
            pf_record << "  live runStates =";
            for (const auto& nodeItem : observedSummary.nodes)
            {
                pf_record << " " << nodeItem.first << ":"
                          << pf_RuntimeTopology::toString(nodeItem.second.runState);
            }
            pf_record << "\n";
            std::cout << pf_record.str();
        }

        //*********************************************************
        //*  6. VALIDATE AGAINST THE RUNNING SYSTEM               *
        //*********************************************************
        // Nothing has been published at this point and nothing will be if this
        // fails: the participant exists only because the observation needed a
        // reader, and a rejection tears it down without ever having written.
        // The update's own rules have already run (above, with no
        // participant); this is the one check that needs the running system.

        // Judged against the revision the constellation RUNS.
        // `manager` committed the update in the rules stage above, so this
        // check runs on a second manager preloaded from the same snapshot,
        // exactly as `manager` stands before it applies anything.
        pf_ProblemInput_Manager runtimeManager;
        {
            pf_ProblemInput_Commit reloaded;
            pf_ProblemInput_Report reloadReport;
            if (!runtimeManager.submitValue(snapshot.problem, reloaded, reloadReport, loadOptions))
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "The problem document embedded in '" << args.againstFile
                              << "' could not be reloaded:\n" << reloadReport.toText();
                    std::cerr << pf_record.str();
                }
                participant.deleteParticipant();
                pf_ExitGuard::arm(exit_InvalidProblem, "application");
                pf_ExitGuard::runVendorShutdown([]() { TheServiceParticipant->shutdown(); });
                return exit_InvalidProblem;
            }
        }
        pf_ProblemInput_Report runtimeReport;
        const pf_Status legal =
            runtimeManager.validateUpdateAgainstRuntime(update, observedSummary, runtimeReport);
        if (!legal)
        {
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cerr);
                pf_record << "Update '" << update.updateId << "' is not legal against the running\n"
                          << "system:\n" << runtimeReport.toText();
                std::cerr << pf_record.str();
            }
            participant.deleteParticipant();
            pf_ExitGuard::arm(exit_InvalidProblem, "application");
            pf_ExitGuard::runVendorShutdown([]() { TheServiceParticipant->shutdown(); });
            return exit_InvalidProblem;
        }
        if (runtimeReport.hasWarnings()) std::cerr << runtimeReport.toText();

        //*********************************************************
        //*  7. INTERRUPT SEMANTICS                               *
        //*********************************************************
        // always            -> halt the affected subtree's masters first
        // auto + requires   -> the same
        // auto (no require) -> publish; the services defer the update
        // never             -> publish; the services defer the update

        const bool interruptFirst =
            (update.interrupt == pf_InterruptDirective::Always)
            || (update.interrupt == pf_InterruptDirective::Auto && commit.requiresSolveInterrupt);

        pf_Topic commandsTopic;
        commandsTopic.setTopic(&participant, pf_Topic::pfTopicType::PF_COMMANDS);

        DDS::DataWriterQos commandWriterQos;
        publisher.getPublisher()->get_default_datawriter_qos(commandWriterQos);
        commandWriterQos.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;

        pf_Commands_Writer commandsWriter;
        commandsWriter.setWriter(&participant, &commandsTopic, &publisher, commandWriterQos);

        if (interruptFirst)
        {
            std::set<std::uint64_t> haltTargets;
            for (const RepublishEntry& entry : republish)
            {
                if (entry.role == "subprob_module") continue;
                const pf_RuntimeNodeSummary* const node = snapshot.findNode(entry.nodeId);
                if (node == nullptr) continue;
                for (const std::uint64_t serviceId : node->placementServiceIds)
                {
                    haltTargets.insert(serviceId);
                }
            }

            for (const std::uint64_t serviceId : haltTargets)
            {
                pf_Command halt;
                halt.setCmd(pfCmd_ns::cmd_HALT);
                halt.addCmdOption("RT", std::to_string(appServiceId));
                halt.addCmdOption("CID", correlationId);

                pf_Commands envelope;
                envelope.addCommand(halt.clone());
                envelope.setRecipient(serviceId);
                if (envelope.publish(commandsWriter.getWriter()) != 0)
                {
                    {
                        std::ostringstream pf_record;
                        pf_record.copyfmt(std::cerr);
                        pf_record << "ERROR: failed to halt service " << serviceId
                                  << " before redistributing.\n";
                        std::cerr << pf_record.str();
                    }
                    participant.deleteParticipant();
                    pf_ExitGuard::arm(exit_Transport, "application");
                    pf_ExitGuard::runVendorShutdown([]() { TheServiceParticipant->shutdown(); });
                    return exit_Transport;
                }
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cout);
                    pf_record << "PF_UPDATE halt: service " << serviceId << "\n";
                    std::cout << pf_record.str();
                }
            }

            // BOUNDED, AND HONEST ABOUT WHAT IT WAITED FOR. cmd_HALT has
            // carried no lifecycle report since 2021 -- the same gap the
            // --command path records for start/stop/halt -- so this waits a
            // bounded settling window rather than claiming to have collected
            // an acknowledgement that the runtime does not send.
            const long settleMs = haltTargets.empty() ? 0 : 500;
            std::this_thread::sleep_for(std::chrono::milliseconds(settleMs));
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cout);
                pf_record << "PF_UPDATE halt: " << haltTargets.size()
                          << " master(s) addressed; cmd_HALT carries no acknowledgement in this\n"
                          << "                runtime, so the publish is what was confirmed.\n";
                std::cout << pf_record.str();
            }
        }

        //*********************************************************
        //*  8. REDISTRIBUTE THE SUBTREE                          *
        //*********************************************************

        // THE DISTRIBUTION SERVICE, FROM THE SNAPSHOT.
        //
        // It is not a node of the problem -- the app requests it for itself --
        // so it is nowhere in the node map, and an update must not resolve it
        // again from the registry: the registry is free to answer with a
        // different live service, and redistributing a running problem to a
        // different distribution service would fork the constellation rather
        // than update it. The submission recorded the one it used; this reads
        // that back.
        const unsigned long long overallProblemServiceId = snapshot.overallProblemServiceId;
        if (overallProblemServiceId == 0ULL)
        {
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cerr);
                pf_record << "\nERROR: the topology snapshot names no OverallProblem service, so the\n"
                          << "       update has nowhere to be distributed from. It was written by a\n"
                          << "       build older than N4; re-run the submission. Nothing was\n"
                          << "       published.\n";
                std::cerr << pf_record.str();
            }
            participant.deleteParticipant();
            pf_ExitGuard::arm(exit_InvalidProblem, "application");
            pf_ExitGuard::runVendorShutdown([]() { TheServiceParticipant->shutdown(); });
            return exit_InvalidProblem;
        }
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cout);
            pf_record << "  distributor    = OverallProblem service "
                      << overallProblemServiceId << " (from the snapshot)\n";
            std::cout << pf_record.str();
        }

        pf_OverallProblem overallProblem;
        overallProblem.setId(graph.overallProblemId);
        overallProblem.setRecipient(overallProblemServiceId);
        overallProblem.setVersion(updated.version);
        overallProblem.setGraph(graph.serializedGraph);

        // The scope and the revision, on the OVERALL_PROBLEM's own command
        // sequence. See the long note in pf_OpService_OverallProblem_Listener:
        // the graph is complete because the generated content of every module
        // is derived from the whole hierarchy, and only the named modules go
        // on the wire.
        // THE UPDATE'S OWN CORRELATION. The service's
        // answer and any NACK of this sample carry the CID below, and they are
        // this update's alone: the campaign's id with an `.upd-<token>` suffix,
        // which names the same campaign (pf_Results_CampaignOf and
        // pf_Results_SubmissionOf read it as the campaign's id) and is found by
        // no campaign's collector slot, so a campaign still running under the
        // plain id never files the update's answer as its own.
        const std::string updateCorrelationId =
            correlationId + ".upd-" + buildOptions.submissionToken;
        {
            pf_Command distribute;
            distribute.setCmd(pfCmd_ns::cmd_UPDATE);
            distribute.addCmdOption("REV", std::to_string(updated.revision));
            distribute.addCmdOption("SCOPE", scopeOption.str());
            distribute.addCmdOption("RT", std::to_string(appServiceId));
            distribute.addCmdOption("CID", updateCorrelationId);

            pf_Commands envelope;
            envelope.addCommand(distribute.clone());
            overallProblem.setCommands(envelope);
        }

        pf_Topic overallProblemTopic;
        overallProblemTopic.setTopic(&participant, pf_Topic::pfTopicType::OVERALL_PROBLEM);

        DDS::DataWriterQos overallProblemWriterQos;
        publisher.getPublisher()->get_default_datawriter_qos(overallProblemWriterQos);
        overallProblemWriterQos.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;

        pf_OverallProblem_Writer overallProblemWriter;
        overallProblemWriter.setWriter(
            &participant, &overallProblemTopic, &publisher, overallProblemWriterQos);

        // THE DEPARTURE, KEPT. Every return from here on
        // departs in order and prints what the departure did.
        const auto departUpdate = [&](int code)
        {
            const pf_DepartureReport departure = participant.departOrderly(
                {commandsWriter.getWriter()->in(), overallProblemWriter.getWriter()->in()},
                {subscriber.getSubscriber().in()});
            unwindTeardown.departed();
            pf_ExitGuard::arm(code, "application");
            pf_ExitGuard::runVendorShutdown([]() { TheServiceParticipant->shutdown(); });
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cout);
                pf_record << "PF_UPDATE departure: writers=" << departure.writers
                          << " acknowledged=" << departure.acknowledged
                          << " waited_ms=" << departure.waitedMs << "\n";
                std::cout << pf_record.str();
            }
        };

        // THE ANSWER'S READER, created BEFORE the
        // publish for the reason the submission's is: the service answers
        // within milliseconds, and a reader created after the write would
        // miss the one record it exists to catch.
        pf_ResultsCollector answerCollector;
        answerCollector.expect(updateCorrelationId);
        pf_ServiceStatus_Reader answerReader;
        // THE ONE-SHOT SAMPLE RULE (pf_OneshotWait.h): this reader names itself in USER_DATA ("recipient=<this
        // application>", the answer's RT), so the service's one answer can wait for it by name. Always. The DataReader takes
        // the subscriber's default QoS (pf_ServiceStatus_Reader::setReader()): named for this one creation, then restored.
        // pf_TestFault.h, PF_TEST_FAULT_DELAY_READER_MS=<ms>: A TEST HOOK on this client, one
        // direction only: the DataReader below is created <ms> AFTER the update is sent (after the publish further down)
        // instead of here. Unset, the creation is here, exactly as before.
        const long faultDelayReaderMs = pf_TestFaultDelayReaderMs();
        const auto createAnswerReader = [&]() -> int
        {
            DDS::DataReaderQos oneshotPlainQos;
            {
                subscriber.getSubscriber()->get_default_datareader_qos(oneshotPlainQos);
                DDS::DataReaderQos oneshotNamedQos = oneshotPlainQos;
                const std::string oneshotName = "recipient=" + std::to_string(appServiceId);
                pf_SetUserData(oneshotNamedQos, oneshotName);
                subscriber.getSubscriber()->set_default_datareader_qos(oneshotNamedQos);
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cout);
                    pf_record << "PF_ONESHOT_WAIT event=reader_named reader=update_client user_data=\"" << oneshotName << "\"\n";
                    std::cout << pf_record.str();
                }
                std::cout.flush();
            }
            const int rc = answerReader.setReader(&participant, &subscriber, &answerCollector);
            subscriber.getSubscriber()->set_default_datareader_qos(oneshotPlainQos);
            return rc;
        };
        const int answerReaderRc = (faultDelayReaderMs > 0L) ? 0 : createAnswerReader();
        if (answerReaderRc != 0)
        {
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cerr);
                pf_record << "ERROR: could not subscribe to PF_SERVICE_STATUS, so the OverallProblem\n"
                          << "       service's answer to this update could not be heard. Nothing was\n"
                          << "       published and no snapshot was written.\n";
                std::cerr << pf_record.str();
            }
            departUpdate(exit_Transport);
            return exit_Transport;
        }

        // THE MATCH WAIT IS THE SUBMISSION'S OWN.
        // pf_OverallProblem::publish() waits up to 60 s for an OVERALL_PROBLEM
        // reader and fails without one; the failure is named here, with the
        // service the snapshot selected, when no reader ever matched.
        if (overallProblem.publish(overallProblemWriter.getWriter()) != 0)
        {
            DDS::PublicationMatchedStatus matchedStatus;
            const bool noReader =
                (*overallProblemWriter.getWriter())->get_publication_matched_status(matchedStatus)
                    == DDS::RETCODE_OK
                && matchedStatus.current_count == 0;
            if (noReader)
            {
                PF_LOG_ERROR_NATIVE(
                    pf_ErrorCategory::Transport,
                    pf_ErrorCodes::TransportNoMatch,
                    "service_id=" << overallProblemServiceId
                        << "; topic=OVERALL_PROBLEM; match_wait_s=" << PF_DDS_MATCH_WAIT_SECONDS
                        << "; overall_problem_id=" << graph.overallProblemId
                        << "; revision=" << updated.revision,
                    "No OverallProblem reader matched the update's writer within the match wait, so "
                    "the update was not delivered and no snapshot was written.");
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "ERROR: the update was not delivered: no OverallProblem service matched\n"
                              << "       within 60s (the selected service is " << overallProblemServiceId
                              << ", from the snapshot;\n"
                              << "       " << pf_ErrorCodes::TransportNoMatch
                              << "). No snapshot was written.\n";
                    std::cerr << pf_record.str();
                }
                departUpdate(exit_Transport);
                return exit_Transport;
            }
            PF_LOG_ERROR_NATIVE(
                pf_ErrorCategory::Transport,
                pf_ErrorCodes::TransportWriteFailed,
                "overall_problem_id=" << graph.overallProblemId
                    << "; recipient=" << overallProblemServiceId
                    << "; revision=" << updated.revision,
                "The updated overall problem could not be published for redistribution.");
            std::cerr << "ERROR: failed to publish the updated OverallProblem.\n";
            departUpdate(exit_Transport);
            return exit_Transport;
        }

        // pf_TestFault.h: the fault. The update is out; only at this point, <ms> later, does this client's DataReader exist.
        if (faultDelayReaderMs > 0L)
        {
            const pf_RawClock::time_point faultSentAt = pf_RawClock::now();
            std::this_thread::sleep_for(std::chrono::milliseconds(faultDelayReaderMs));
            const int lateRc = createAnswerReader();
            const long lateMs = static_cast<long>(std::chrono::duration_cast<std::chrono::milliseconds>(
                pf_RawClock::now() - faultSentAt).count());
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cout);
                pf_record << "PF_TEST_FAULT event=delay_reader fault=delay_reader_ms@app service=" << appServiceId
                          << " delay_ms=" << faultDelayReaderMs << " reader_created_ms_after_send=" << lateMs
                          << " oneshot_wait=1"   // the one-shot sample rule is always on (pf_OneshotWait.h)
                          << " correlation=" << updateCorrelationId << " rc=" << lateRc << "\n";
                std::cout << pf_record.str();
            }
            std::cout.flush();
            if (lateRc != 0)
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "ERROR: could not subscribe to PF_SERVICE_STATUS (after the fault hook's delay), so the\n"
                              << "       OverallProblem service's answer to this update could not be heard.\n";
                    std::cerr << pf_record.str();
                }
                departUpdate(exit_Transport);
                return exit_Transport;
            }
        }

        // THE WRITE ACKNOWLEDGED, inside --wait.
        const pf_RawClock::time_point answerDeadline =
            pf_RawClock::now() + std::chrono::seconds(args.waitSeconds);
        {
            const DDS::Duration_t ackWait = {
                static_cast<CORBA::Long>(args.waitSeconds), 0U };
            const DDS::ReturnCode_t acked =
                (*overallProblemWriter.getWriter())->wait_for_acknowledgments(ackWait);
            if (acked != DDS::RETCODE_OK)
            {
                PF_LOG_ERROR_NATIVE(
                    pf_ErrorCategory::Transport,
                    pf_ErrorCodes::TransportAcknowledgmentFailed,
                    "service_id=" << overallProblemServiceId
                        << "; topic=OVERALL_PROBLEM; return_code=" << acked
                        << "; wait_s=" << args.waitSeconds
                        << "; revision=" << updated.revision,
                    "The update's write was not acknowledged within --wait, so it was not counted "
                    "delivered and no snapshot was written.");
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "ERROR: the update's write was not acknowledged within "
                              << args.waitSeconds << "s (" << pf_ErrorCodes::TransportAcknowledgmentFailed
                              << "). No snapshot was written.\n";
                    std::cerr << pf_record.str();
                }
                departUpdate(exit_Transport);
                return exit_Transport;
            }
        }

        // THE SELECTED SERVICE'S OWN ANSWER, inside
        // --wait: its update.distributed record at the end of a distribution
        // that reached every module of the SCOPE, or its NACK.
        pf_CampaignResults answer;
        bool distributed = false;
        std::string distributedDetail;
        for (;;)
        {
            (void)answerCollector.waitForFinal(updateCorrelationId, std::chrono::seconds(0), answer);
            if (answer.nacked) break;
            for (const pf_ResultsServiceError& record : answer.serviceErrors)
            {
                if (record.code == pf_ErrorCodes::UpdateDistributed)
                {
                    distributed = true;
                    distributedDetail = record.detail;
                }
            }
            if (distributed || pf_RawClock::now() >= answerDeadline) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        if (answer.nacked)
        {
            // What the refusal says is already written decides what is said of the update (pf_DistributionRules.h).
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cerr);
                pf_record << "\nERROR: " << pf_UpdateRefusalSentence(pf_NackWrittenCount(answer.nack.detail)) << "\n"
                          << "  code    = " << answer.nack.code << "\n"
                          << "  scope   = " << answer.nack.scope << "\n"
                          << "  origin  = service " << answer.nack.originServiceId << "\n"
                          << "  detail  = " << answer.nack.detail << "\n";
                std::cerr << pf_record.str();
            }
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cerr);
                pf_record << "\n-- serviceErrors (1) --\n"
                          << "  serviceErrors: code=" << answer.nack.code
                          << " origin=" << answer.nack.originServiceId
                          << " scope=" << answer.nack.scope
                          << " category=" << answer.nack.category
                          << " iter=" << answer.nack.iterCount
                          << " detail=" << answer.nack.detail << "\n";
                std::cerr << pf_record.str();
            }
            departUpdate(exit_ServiceFailure);
            return exit_ServiceFailure;
        }
        if (!distributed)
        {
            PF_LOG_ERROR_NATIVE(
                pf_ErrorCategory::Transport,
                pf_ErrorCodes::TransportTimeout,
                "phase=update_answer; service_id=" << overallProblemServiceId
                    << "; correlation_id=" << updateCorrelationId
                    << "; wait_s=" << args.waitSeconds
                    << "; revision=" << updated.revision,
                "The selected OverallProblem service did not answer the update within --wait, so it "
                "was not counted delivered and no snapshot was written.");
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cerr);
                pf_record << "ERROR: OverallProblem service " << overallProblemServiceId
                          << " did not answer the update within " << args.waitSeconds << "s ("
                          << pf_ErrorCodes::TransportTimeout << "). No snapshot was written.\n";
                std::cerr << pf_record.str();
            }
            departUpdate(exit_Transport);
            return exit_Transport;
        }
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cout);
            pf_record << "PF_UPDATE delivered: service " << overallProblemServiceId
                      << " answered " << pf_ErrorCodes::UpdateDistributed
                      << " (" << distributedDetail << ") correlation=" << updateCorrelationId << "\n";
            std::cout << pf_record.str();
        }

        // ONE LINE PER REPUBLISHED MODULE. The lane counts these, so they are
        // the app's own record of what it decided to send -- not a paraphrase
        // of what the distribution service later did with it.
        for (const RepublishEntry& entry : republish)
        {
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cout);
                pf_record << "PF_REPUBLISH level=" << entry.level
                          << " nodeId=" << entry.nodeId
                          << " moduleId=" << entry.moduleId
                          << " role=" << entry.role
                          << " revision=" << updated.revision
                          << " reason=" << entry.reason
                          << "\n";
                std::cout << pf_record.str();
            }
        }
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cout);
            pf_record << "PF_REPUBLISH_COUNT " << republish.size() << "\n";
            std::cout << pf_record.str();
        }

        //*********************************************************
        //*  9. THE NEW SNAPSHOT, AFTER DISTRIBUTION SUCCEEDED    *
        //*********************************************************
        // Written only here, and deliberately: the artifact is what the next
        // invocation aims at, and a snapshot naming a revision that never
        // reached the wire would point the next update at a system that does
        // not exist.

        std::vector<std::string> notWritten;   // the snapshot and the definition written below, where they were not
        const std::string outFile = !args.outFile.empty()
            ? args.outFile
            : outFileForTopology(args.againstFile);
        if (outFile.empty())
        {
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cerr);
                pf_record << "WARNING: --against is not named <out>.topology.json and no --out was\n"
                          << "         given, so no new snapshot was written. The update WAS\n"
                          << "         distributed.\n";
                std::cerr << pf_record.str();
            }
        }
        else
        {
            const pf_CampaignResults nothingObservedYet;
            pf_RuntimeTopologySummary updateSnapshot = buildTopologySnapshot(
                updated, correlationId, resolvedPlacements,
                nothingObservedYet, false, SnapshotPhase::Initial,
                overallProblemServiceId);
            if (buildOptions.resultsWaitSeconds >= 0 && !stampedWindowSource.empty())
            {
                updateSnapshot.resultsWaitSeconds =
                    static_cast<std::uint64_t>(buildOptions.resultsWaitSeconds);
                updateSnapshot.resultsWaitSource = stampedWindowSource;
            }
            const pf_RevisionArtifactsResult artifactWrite =
                pf_RuntimeTopology::writeRevisionFiles(
                    topologyFileFor(outFile), outFile + ".problem.json", updateSnapshot);
            if (!artifactWrite.topologyStatus)
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "ERROR: could not write the topology snapshot to '"
                              << topologyFileFor(outFile) << "': "
                              << (artifactWrite.topologyStatus.error()
                                  ? artifactWrite.topologyStatus.error()->message : "") << "\n";
                    std::cerr << pf_record.str();
                }
                notWritten.push_back(topologyFileFor(outFile));
            }
            else
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cout);
                    pf_record << "Topology snapshot (initial) revision "
                              << artifactWrite.revisionWritten << " at "
                              << topologyFileFor(outFile)
                              << (artifactWrite.standingRevision != 0U
                                  ? " retained.\n" : " written.\n");
                    std::cout << pf_record.str();
                }
            }

            // THE COMMITTED DEFINITION, WRITTEN OUT AS A DOCUMENT.
            //
            // An update is a PATCH, and a patch is not something the next
            // submission can be handed. Without this the definition at the new
            // revision would exist only inside this process: the file on disk
            // still describes revision 1, and re-submitting it would be
            // rejected by every service as a stale revision -- correctly, and
            // uselessly, because there would then be no way to run the updated
            // problem at all.
            //
            // Written beside the snapshot and named for it, so the pair that
            // describes "what the constellation is running" travels
            // together.
            const std::string definitionFile = outFile + ".problem.json";
            const pf_Status& definitionWritten =
                artifactWrite.definitionStatus;
            if (!definitionWritten)
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "ERROR: could not write the updated definition to '"
                              << definitionFile << "': "
                              << (definitionWritten.error() ? definitionWritten.error()->message : "")
                              << "\n       The update WAS distributed.\n";
                    std::cerr << pf_record.str();
                }
                notWritten.push_back(definitionFile);
            }
            else
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cout);
                    pf_record << "Updated definition (revision " << artifactWrite.revisionWritten
                              << ") written to " << definitionFile << "\n";
                    std::cout << pf_record.str();
                }
            }
        }

        // The orderly departure, as the submission's; its
        // report kept.
        departUpdate(exitWithOutputs(exit_Ok, notWritten.empty()));
        sayNotApplied();
        // The update IS distributed. Where the snapshot or the definition that
        // record it could not be written, the next command or update would aim
        // at the revision before it: exit 14, not 0, and each file named.
        const int updateExit = exitWithOutputs(exit_Ok, notWritten.empty());
        std::cerr << outputsNotWrittenLine(notWritten, updateExit);
        return updateExit;
    }
    catch (const CORBA::Exception& e)
    {
        e._tao_print_exception("Exception caught in pf_Submit_Flow::runUpdate():");
        return exit_Transport;
    }
    catch (const std::exception& e)
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "ERROR: standard exception caught in pf_Submit_Flow::runUpdate(): "
                      << e.what() << "\n";
            std::cerr << pf_record.str();
        }
        return exit_Transport;
    }
    catch (...)
    {
        std::cerr << "ERROR: unknown exception caught in pf_Submit_Flow::runUpdate().\n";
        return exit_Transport;
    }
}

int runCommand(int argc, ACE_TCHAR* argv[])
{
    const CommandArgs args = parseCommandArgs(argc, argv);
    if (args.usageRequested) { printCommandUsage(); return exit_Ok; }
    if (!args.ok) return exit_InvalidProblem;

    std::cout << "\n";
    std::cout << "*******************************\n";
    std::cout << "*  PlasticFog App -- command  *\n";
    std::cout << "*******************************\n";
    pf_Config::announce("app");   // this process's configuration keys, one record (pf_Config.h)

    //*********************************************************
    //*  1. READ THE SNAPSHOT AND THE COMMAND (NO DDS YET)    *
    //*********************************************************
    // Everything that can reject the request is done before a participant
    // exists, so an invalid command costs no transport activity at all -- the
    // same discipline --dry-run follows on the submission path.

    pf_RuntimeTopologySummary snapshot;
    pf_ProblemInput_Report snapshotReport;
    const pf_Status snapshotRead =
        pf_RuntimeTopology::readFile(args.againstFile, snapshot, snapshotReport);
    if (!snapshotRead)
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "Topology snapshot '" << args.againstFile << "' could not be read:\n"
                      << snapshotReport.toText();
            std::cerr << pf_record.str();
        }
        return exit_InvalidProblem;
    }

    if (!snapshot.problem.isObject() || snapshot.problem.asObject().empty())
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "ERROR: the topology snapshot '" << args.againstFile
                      << "' carries no embedded problem document, so the command cannot be\n"
                      << "       validated against the topology it addresses. Re-run the\n"
                      << "       submission to produce a current snapshot.\n";
            std::cerr << pf_record.str();
        }
        return exit_InvalidProblem;
    }

    // The embedded document is re-parsed WITHOUT touching the filesystem: the
    // model and data files it references belong to the submitting run's
    // source root, which this invocation may not share, and none of them is
    // needed to decide whether a node exists or a verb may address it.
    pf_ProblemInput_Options definitionOptions;
    definitionOptions.resolveExternalResources = false;
    definitionOptions.checkZimplMarkers = false;

    pf_ProblemDefinition definition;
    pf_ProblemInput_Report definitionReport;
    const pf_Status definitionParsed = pf_ProblemInput::parseProblemValue(
        snapshot.problem, definition, definitionReport, definitionOptions);
    if (!definitionParsed)
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "The problem document embedded in '" << args.againstFile
                      << "' is not valid:\n" << definitionReport.toText();
            std::cerr << pf_record.str();
        }
        return exit_InvalidProblem;
    }

    pf_ProblemCommand command;
    pf_ProblemInput_Report commandReport;
    const pf_Status commandRead =
        pf_ProblemInput::readCommandFile(args.commandFile, command, commandReport);
    if (!commandRead)
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "Command document '" << args.commandFile << "' is not valid:\n"
                      << commandReport.toText();
            std::cerr << pf_record.str();
        }
        return exit_InvalidProblem;
    }

    //*************************************************************
    //*  2. VALIDATE AGAINST THE TOPOLOGY, AND EXPAND THE TARGETS *
    //*************************************************************
    // This is the step that catches a command naming a node that does not
    // exist (command.node_ref) and a start addressed to a mid
    // (command.start_on_mid). The report is PRINTED, not summarised: an
    // operator who mistyped a node ID needs to see which pointer is rejected.

    pf_ProblemInput_Report validationReport;
    const pf_Status validated =
        pf_ProblemInput::validateCommand(command, definition, validationReport);
    if (!validated)
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "Command '" << command.commandId << "' is not valid against problem '"
                      << definition.problemId << "':\n" << validationReport.toText();
            std::cerr << pf_record.str();
        }
        return exit_InvalidProblem;
    }
    if (validationReport.hasWarnings()) std::cerr << validationReport.toText();

    // `start` AGAINST AN UPDATE'S SNAPSHOT IS
    // REFUSED. A snapshot names its campaign by the correlation id the
    // submission minted from its revision and content hash
    // (`<problemId>@r<revision>.<hash12>-<app>.<token>`); an update's snapshot
    // records the campaign it updated -- that id -- beside the revision and
    // content the update committed, so the id does not begin with the
    // snapshot's own `<problemId>@r<revision>.<hash12>-`. A start there would
    // rerun the root's held module under the updated campaign's id while the
    // leaves hold the update to their campaign's end -- a mixed solve
    // (measured: the updated leaves dropped its requests, the rerun ended
    // error, and the next full resubmission failed).
    // D7: start after a selective update is not a supported substitute for a
    // full resubmission -- submit the .problem.json the update wrote.
    if (command.verb == pf_ProblemCommandVerb::Start && !snapshot.correlationId.empty())
    {
        const std::string minted =
            makeCorrelationId(snapshot.problemId, snapshot.revision, snapshot.contentHash, 0ULL, std::string());
        const std::string ownIdentity = minted.substr(0U, minted.size() - 2U);   // less "0."
        if (snapshot.correlationId.compare(0U, ownIdentity.size(), ownIdentity) != 0)
        {
            PF_LOG_ERROR_NATIVE(
                pf_ErrorCategory::Validation,
                pf_ErrorCodes::CommandStartAfterUpdate,
                "command_id=" << command.commandId
                    << "; snapshot=" << args.againstFile
                    << "; snapshot_revision=" << snapshot.revision
                    << "; snapshot_content=" << snapshot.contentHash.substr(0U, 12U)
                    << "; correlation_id=" << snapshot.correlationId,
                "start was refused: the snapshot was written by an update, and start after a selective update is not a supported substitute for a full resubmission.");
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cerr);
                pf_record << "ERROR: command '" << command.commandId << "' (start) is refused ("
                          << pf_ErrorCodes::CommandStartAfterUpdate << "): the snapshot '"
                          << args.againstFile << "'\n"
                          << "       was written by an update (revision " << snapshot.revision
                          << ", its campaign " << snapshot.correlationId << ").\n"
                          << "       start after a selective update is not a supported substitute for\n"
                          << "       a full resubmission: submit the .problem.json the update wrote.\n";
                std::cerr << pf_record.str();
            }
            return exit_InvalidProblem;
        }
    }

    // A PATCH IS RESOLVED, NOT EXPANDED. Every target
    // -- node, service instance or template -- to (the master that reads it,
    // the target's service id), and every key to a reader at every target,
    // here, before any DDS entity: an unknown target is command.target_unknown
    // (an undeclared node command.node_ref), a key nobody reads there
    // command.patch_unread, each named; exit 4.
    const bool isPatch = (command.verb == pf_ProblemCommandVerb::Patch);
    std::vector<pf_PatchAddress> patchAddresses;
    std::vector<pf_PatchSkip> patchSkips;   // a template's instances that do not read a key
    if (isPatch)
    {
        pf_ProblemInput_Report patchReport;
        if (!pf_RuntimeTopology::resolvePatch(command, definition, snapshot, patchAddresses, patchReport, &patchSkips))
        {
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cerr);
                pf_record << "Command '" << command.commandId << "' (patch) is refused against '"
                          << args.againstFile << "':\n" << patchReport.toText();
                std::cerr << pf_record.str();
            }
            return exit_InvalidProblem;
        }
    }

    const std::vector<std::string> targetNodes = isPatch
        ? std::vector<std::string>()
        : pf_ProblemInput::expandTargets(command, definition);
    if (!isPatch && targetNodes.empty())
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "ERROR: command '" << command.commandId
                      << "' expands to no target nodes.\n";
            std::cerr << pf_record.str();
        }
        return exit_InvalidProblem;
    }

    // Node IDs are the document's vocabulary; service IDs are the wire's. The
    // snapshot is the only place the two are related, which is why --against
    // is required rather than optional.
    struct Target
    {
        std::string nodeId;
        std::uint64_t serviceId = 0ULL;
        bool acknowledged = false;
        // For a patch the addressee is the READER master; the
        // target it applies to, and the acknowledging record's detail.
        std::uint64_t patchTargetServiceId = 0ULL;
        std::string patchTargetNodeId;
        pf_LimitValues limits;
        std::string ackDetail;
    };
    std::vector<Target> targets;
    std::vector<std::string> passedOver;
    std::vector<std::string> notItsVerb;   // reached by all or applyToChildren, and not a node the verb is for
    for (const std::string& nodeId : targetNodes)
    {
        const pf_RuntimeNodeSummary* const node = snapshot.findNode(nodeId);
        const bool placed = (node != nullptr && !node->placementServiceIds.empty());
        // A block priced in its master's process has no service: `all` and
        // applyToChildren pass over it (the command reaches it with its master),
        // and a command that names it is refused (pf_CommandTargetRuleFor()).
        const pf_ProblemNodeSpec* const spec = definition.findNode(nodeId);
        const pf_CommandTargetRule rule = pf_CommandTargetRuleFor(command, spec, placed);
        if (rule == pf_CommandTargetRule::PassOverInProcess)
        {
            passedOver.push_back(nodeId);
            continue;
        }
        if (rule == pf_CommandTargetRule::PassOverNotItsVerb)
        {
            notItsVerb.push_back(nodeId);
            continue;
        }
        if (rule == pf_CommandTargetRule::Refuse)
        {
            if (spec != nullptr && pf_NodeIsPricedInProcess(*spec))
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "ERROR: node '" << nodeId
                              << "' is priced in its master's process and has no service of its\n"
                              << "       own to address. Address its master.\n";
                    std::cerr << pf_record.str();
                }
            }
            else
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "ERROR: node '" << nodeId
                              << "' has no resolved placement in the snapshot, so there is no live\n"
                              << "       service to address. The snapshot is stale or the node was\n"
                              << "       never placed.\n";
                    std::cerr << pf_record.str();
                }
            }
            return exit_InvalidProblem;
        }
        for (const std::uint64_t serviceId : node->placementServiceIds)
        {
            // A mid places both halves on one service id; addressing it twice
            // would publish the same command twice to the same process.
            bool already = false;
            for (const Target& existing : targets)
            {
                if (existing.serviceId == serviceId) { already = true; break; }
            }
            if (already) continue;

            Target target;
            target.nodeId = nodeId;
            target.serviceId = serviceId;
            targets.push_back(target);
        }
    }
    if (!isPatch && targets.empty())
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "ERROR: command '" << command.commandId
                      << "' reaches no placed service: every target is priced in its master's process.\n";
            std::cerr << pf_record.str();
        }
        return exit_InvalidProblem;
    }
    // One command per (reader master, target) pair.
    for (const pf_PatchAddress& address : patchAddresses)
    {
        Target target;
        target.nodeId = address.readerNodeId;
        target.serviceId = address.readerServiceId;
        target.patchTargetServiceId = address.targetServiceId;
        target.patchTargetNodeId = address.targetNodeId;
        target.limits = address.limits;
        targets.push_back(target);
    }

    const int wireCommand = wireCommandFor(command.verb);
    const std::vector<std::string> ackCodes = ackCodesFor(command.verb);

    {
        std::ostringstream pf_record;
        pf_record.copyfmt(std::cout);
        pf_record << "\nCommand '" << command.commandId << "' ("
                  << pf_ProblemInput::toString(command.verb) << ")\n"
                  << "  problem   = " << definition.problemId << "\n"
                  << "  snapshot  = " << args.againstFile << "\n"
                  << "  targets   = " << targets.size() << " service(s):";
        for (const Target& target : targets)
        {
            pf_record << " " << target.nodeId << "/" << target.serviceId;
            if (isPatch) pf_record << " (for " << target.patchTargetNodeId << "/" << target.patchTargetServiceId << ")";
        }
        pf_record << "\n";
        std::cout << pf_record.str();
    }
    for (const std::string& nodeId : passedOver)
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cout);
            pf_record << "PF_COMMAND: " << nodeId
                      << " is priced in its master's process and has no service of its own; the command reaches it with its master\n";
            std::cout << pf_record.str();
        }
    }
    for (const std::string& nodeId : notItsVerb)
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cout);
            pf_record << "PF_COMMAND: " << nodeId << " takes no '" << pf_ProblemInput::toString(command.verb)
                      << "' (a master's verb); the command passes it over\n";
            std::cout << pf_record.str();
        }
    }
    if (isPatch)
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cout);
            pf_record << "  limits    =";
            for (const std::pair<std::string, std::string>& option : patchLimitOptions(command.limits))
            {
                pf_record << " " << option.first << "=" << option.second;
            }
            pf_record << " (from the next wait; this campaign only)\n";
            std::cout << pf_record.str();
        }
        for (const pf_PatchSkip& skip : patchSkips)
        {
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cout);
                pf_record << "PF_COMMAND: patch skips " << skip.nodeId << "/" << skip.serviceId << " for " << skip.key
                          << ": a " << pf_ProblemInput::toString(skip.role) << " does not read it\n";
                std::cout << pf_record.str();
            }
        }
    }

    //*********************************
    //*  3. CREATE DDS COMPONENTS     *
    //*********************************

    try
    {
        // This process is about to stand in a constellation: its hosting record from here, one line at exit (pf_Hosting.h).
        pf_Hosting::start("app");
        pf_ServiceId_Manager serviceIdManager;
        unsigned long long appServiceId = 0;
        if (!serviceIdManager.readServiceId("pf_App_Service_Id.ini", appServiceId))
        {
            std::cerr << "\nERROR: could not read the app service ID (pf_App_Service_Id.ini).\n";
            return exit_Transport;
        }
        unsigned long long domainId = 0;
        if (!serviceIdManager.readServiceId("pf_Domain_Id.ini", domainId))
        {
            std::cerr << "\nERROR: could not read the DDS domain ID (pf_Domain_Id.ini).\n";
            return exit_Transport;
        }

        pf_Domain domain;
        domain.setDomain(domainId);

        // The results collector, which the status and results listeners
        // reach by raw pointer, is declared above the unwind guard.
        pf_ResultsCollector collector;

        pf_Participant participant;
        participant.setParticipant(&domain, argc, argv);
        ParticipantUnwindGuard unwindTeardown(participant);

        // CHECKED, as the update's is. A
        // participant that could not be created (setParticipant logged
        // transport.initialization_failed) is exit 6; nothing below runs.
        if (!participant.getDdsParticipant_var())
        {
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cerr);
                pf_record << "\nERROR: could not create a DDS participant on domain " << domainId
                          << ", so the command was not published.\n";
                std::cerr << pf_record.str();
            }
            // Shut down in order, as the submission does.
            pf_ExitGuard::arm(exit_Transport, "application");
            pf_ExitGuard::runVendorShutdown([]() { TheServiceParticipant->shutdown(); });
            return exit_Transport;
        }

        pf_Publisher publisher;
        publisher.setPublisher(&participant);

        pf_Subscriber subscriber;
        subscriber.setSubscriber(&participant);

        pf_Topic commandsTopic;
        commandsTopic.setTopic(&participant, pf_Topic::pfTopicType::PF_COMMANDS);

        DDS::DataWriterQos writerQos;
        publisher.getPublisher()->get_default_datawriter_qos(writerQos);
        writerQos.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;

        pf_Commands_Writer commandsWriter;
        commandsWriter.setWriter(&participant, &commandsTopic, &publisher, writerQos);

        // The control command carries its OWN correlation, distinct from any
        // campaign's. A paused subproblem remembers it and stamps it on the
        // acknowledgement, which is how this process recognises the answer to
        // the command it just published rather than to somebody else's.
        //
        // Its base is the campaign's id AS THE SNAPSHOT RECORDED
        // IT, not one recomputed from the definition, which names
        // no campaign (the id's last field is the submission token).
        const std::string controlCorrelationId =
            pf_Results_AddressedCorrelationId(
                snapshot.correlationId,
                makeCorrelationId(
                    definition.problemId,
                    definition.revision,
                    definition.contentHash,
                    appServiceId,
                    "1"))
            + ".cmd-" + command.commandId;

        collector.expect(controlCorrelationId);
        // An envelope produced by request_results answers the CAMPAIGN, so the
        // campaign's correlation has to be expected as well or the reply this
        // command causes would be discarded as somebody else's.
        if (!snapshot.correlationId.empty() &&
            snapshot.correlationId != controlCorrelationId)
        {
            collector.expect(snapshot.correlationId);
        }

        // Not content-filtered, for the same reason the submission path gives:
        // producers that never received an RT id broadcast with recipient 0.
        pf_ServiceStatus_Reader statusReader;
        pf_Topic resultsTopic;
        pf_FilteredTopic readResultsTopic;
        pf_Results_Reader resultsReader;
        const bool wantEnvelopes = (command.verb == pf_ProblemCommandVerb::RequestResults);
        if (wantEnvelopes)
        {
            resultsTopic.setTopic(&participant, pf_Topic::pfTopicType::OVERALL_RESULTS);
            const std::string resultsFilter = "recipient=" + std::to_string(appServiceId);
            readResultsTopic.setContentFilteredTopic(
                &participant, &resultsTopic, resultsFilter.c_str(), "AppCommand_ReadResults");
        }

        // The return readers: the status reader, and the results reader when
        // the command asks for envelopes. 0 = created, 1 = status failed,
        // 2 = results failed.
        std::atomic<int> readersFailed{0};
        std::atomic<bool> readersReady{false};
        const auto createReturnReaders = [&]() {
            if (statusReader.setReader(&participant, &subscriber, &collector) != 0)
            {
                readersFailed.store(1);
            }
            else if (wantEnvelopes)
            {
                DDS::DataReaderQos resultsReaderQos;
                subscriber.getSubscriber()->get_default_datareader_qos(resultsReaderQos);
                resultsReaderQos.reliability.kind = DDS::RELIABLE_RELIABILITY_QOS;
                resultsReaderQos.durability.kind = DDS::VOLATILE_DURABILITY_QOS;
                if (resultsReader.setReader(
                        &participant, &readResultsTopic, &subscriber, &collector, resultsReaderQos) != 0)
                {
                    readersFailed.store(2);
                }
            }
            readersReady.store(true, std::memory_order_release);
        };

        // THE CHAOS KNOB delay_match_ms, as the supervisor probe has it, on
        // the command's return association.
        // Unset, the DataReaders are created here, before anything is published.
        // Set, they are created n ms later on a
        // thread of their own, so the target's acknowledgement (VOLATILE) or
        // envelope, written as soon as the command lands, can precede the
        // client's reader -- the association race under load, made
        // wide.
        const pf_Chaos& chaos = pf_Chaos::instance();
        std::thread lateReaders;
        // Joined on every way out of this block, the early returns included.
        struct LateReadersJoin
        {
            std::thread& thread;
            ~LateReadersJoin() { if (thread.joinable()) thread.join(); }
        } lateReadersJoin{lateReaders};
        if (chaos.delay_match_ms)
        {
            pf_Chaos::applied("delay_match_ms", chaos.delay_match_ms);
            lateReaders = std::thread([&]() {
                std::this_thread::sleep_for(std::chrono::milliseconds(chaos.delay_match_ms));
                createReturnReaders();
            });
        }
        else
        {
            createReturnReaders();
        }
        const auto readersFailedReport = [&]() -> int {
            if (readersFailed.load() == 1)
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "ERROR: could not subscribe to PF_SERVICE_STATUS; acknowledgements\n"
                              << "       cannot be collected.\n";
                    std::cerr << pf_record.str();
                }
            }
            else
            {
                std::cerr << "ERROR: could not subscribe to OVERALL_RESULTS.\n";
            }
            participant.deleteParticipant();
            pf_ExitGuard::arm(exit_Transport, "application");
            pf_ExitGuard::runVendorShutdown([]() { TheServiceParticipant->shutdown(); });
            return exit_Transport;
        };
        if (!chaos.delay_match_ms && readersFailed.load() != 0)
        {
            return readersFailedReport();
        }

        //****************************************************************
        //*  3b. WAIT FOR THE MATCH, BOTH WAYS                            *
        //****************************************************************
        // The target answers with ONE acknowledgement on a VOLATILE status
        // writer, and a request_results with one envelope, written the moment
        // the command lands. A sample written before the target's writer has
        // this process's new reader in its association set is lost, and the
        // command would report NO ACK for a command that ran. So nothing is
        // published until both halves of the command's round trip are matched
        // -- the supervisor probe's wait, across processes: as many
        // participants as the snapshot places services (the targets among
        // them) are matched BOTH WAYS -- this process's status reader has a
        // matched writer in each and this process's commands writer a matched
        // reader in each -- and for request_results the results reader has a
        // matched writer in as many participants as the snapshot places
        // masters. (A participant cannot be named by service id without a QoS
        // change; the count of participants matched both ways is the test.) Bounded by the
        // command's own window; on the bound, command.no_match. The QoS is
        // untouched: the client waits, the status writer stays VOLATILE.
        {
            std::set<std::uint64_t> placedServices;
            std::set<std::uint64_t> placedMasters;
            for (const auto& entry : snapshot.nodes)
            {
                for (const std::uint64_t serviceId : entry.second.placementServiceIds)
                {
                    placedServices.insert(serviceId);
                    if (entry.second.role != pf_ProblemNodeRole::Subproblem)
                    {
                        placedMasters.insert(serviceId);
                    }
                }
            }
            const std::size_t needStatus = placedServices.empty() ? 1U : placedServices.size();
            const std::size_t needResults =
                wantEnvelopes ? (placedMasters.empty() ? 1U : placedMasters.size()) : 0U;

            // The participants of a reader's matched writers and of a writer's
            // matched readers: publicationParticipants() and
            // subscriptionParticipants() above, shared with the submit path.

            std::set<std::string> statusParticipants;
            std::set<std::string> resultsParticipants;
            std::set<std::string> commandsParticipants;
            long statusWriters = 0;
            long resultsWriters = 0;
            long commandsReaders = 0;
            bool builtinData = true;
            DDS::DataWriter_var commandsDataWriter =
                DDS::DataWriter::_duplicate(commandsWriter.getWriter()->in());
            // The client's one match wait, bounded by the
            // command's --wait.
            long long waitedMs = 0;
            const bool matched = waitForMatch(std::chrono::seconds(args.waitSeconds), [&]() -> MatchProbe
            {
                {
                    if (!readersReady.load(std::memory_order_acquire) || readersFailed.load() != 0)
                    {
                        return MatchProbe::Pending;
                    }
                    DDS::DataReader_var statusDataReader =
                        subscriber.getSubscriber()->lookup_datareader(PF_SERVICE_STATUS_TOPIC_NAME);
                    builtinData = publicationParticipants(statusDataReader.in(), statusParticipants, statusWriters);
                    if (wantEnvelopes)
                    {
                        DDS::DataReader_var resultsDataReader =
                            DDS::DataReader::_duplicate(resultsReader.getReader().in());
                        builtinData = publicationParticipants(resultsDataReader.in(), resultsParticipants, resultsWriters)
                            && builtinData;
                    }
                    builtinData = subscriptionParticipants(commandsDataWriter.in(), commandsParticipants, commandsReaders)
                        && builtinData;

                    // Both ways: participants whose status writer this process
                    // reads AND whose commands reader this process writes to.
                    std::size_t bothWays = 0U;
                    for (const std::string& key : statusParticipants)
                    {
                        if (commandsParticipants.find(key) != commandsParticipants.end()) bothWays++;
                    }
                    const bool ready = builtinData
                        ? (bothWays >= needStatus
                           && (!wantEnvelopes || resultsParticipants.size() >= needResults))
                        : (static_cast<std::size_t>(statusWriters) >= needStatus
                           && static_cast<std::size_t>(commandsReaders) >= needStatus
                           && (!wantEnvelopes || static_cast<std::size_t>(resultsWriters) >= needResults));
                    return ready ? MatchProbe::Matched : MatchProbe::Pending;
                }
            }, waitedMs) == MatchProbe::Matched;

            std::size_t bothWaysSeen = 0U;
            for (const std::string& key : statusParticipants)
            {
                if (commandsParticipants.find(key) != commandsParticipants.end()) bothWaysSeen++;
            }
            std::ostringstream matchDetail;
            matchDetail << "command_id=" << command.commandId
                        << "; both_ways_participants=" << bothWaysSeen << "/" << needStatus
                        << "; status_participants=" << statusParticipants.size()
                        << "; status_writers=" << statusWriters
                        << "; commands_readers=" << commandsReaders
                        << "; results_participants=" << resultsParticipants.size() << "/" << needResults
                        << "; builtin_data=" << (builtinData ? 1 : 0)
                        << "; waited_ms=" << waitedMs;
            if (!matched)
            {
                PF_LOG_ERROR_NATIVE(
                    pf_ErrorCategory::Transport,
                    pf_ErrorCodes::CommandNoMatch,
                    matchDetail.str(),
                    "The command's return readers were never matched with the services it addresses "
                    "within its window, so it was not published.");
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "ERROR: command '" << command.commandId << "' was not published: its\n"
                              << "       readers were not matched with the placed services within "
                              << args.waitSeconds << "s (" << pf_ErrorCodes::CommandNoMatch << ").\n";
                    std::cerr << pf_record.str();
                }
                participant.deleteParticipant();
                pf_ExitGuard::arm(exit_Transport, "application");
                pf_ExitGuard::runVendorShutdown([]() { TheServiceParticipant->shutdown(); });
                return exit_Transport;
            }
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cout);
                pf_record << "PF_COMMAND: matched before publishing: " << matchDetail.str() << "\n";
                std::cout << pf_record.str();
            }
        }

        //*********************************************
        //*  4. PUBLISH ONE PF_COMMANDS PER TARGET    *
        //*********************************************
        // Recipient-keyed, one sample per service, exactly as every other
        // producer on this topic does it. A single broadcast sample would have
        // to be filtered by every service that is NOT a target, and the
        // recipient field plus the services' content filters already express
        // "this is for you" correctly.

        for (const Target& target : targets)
        {
            pf_Command control;
            control.setCmd(wireCommand);
            control.addCmdOption("RT", std::to_string(appServiceId));
            control.addCmdOption("CID", controlCorrelationId);
            if (isPatch)
            {
                // The target, and one option per limit key.
                control.addCmdOption(pf_PatchTargetOption(), std::to_string(target.patchTargetServiceId));
                for (const std::pair<std::string, std::string>& option : patchLimitOptions(target.limits))
                {
                    control.addCmdOption(option.first, option.second);
                }
            }

            pf_Commands envelope;
            envelope.addCommand(control.clone());
            envelope.setRecipient(target.serviceId);

            if (envelope.publish(commandsWriter.getWriter()) != 0)
            {
                PF_LOG_ERROR_NATIVE(
                    pf_ErrorCategory::Transport,
                    pf_ErrorCodes::TransportWriteFailed,
                    "command_id=" << command.commandId
                        << "; node_id=" << target.nodeId
                        << "; recipient=" << target.serviceId,
                    "A control command could not be published to its target service.");
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "ERROR: failed to publish the command to service "
                              << target.serviceId << " (node " << target.nodeId << ").\n";
                    std::cerr << pf_record.str();
                }
                participant.deleteParticipant();
                pf_ExitGuard::arm(exit_Transport, "application");
                pf_ExitGuard::runVendorShutdown([]() { TheServiceParticipant->shutdown(); });
                return exit_Transport;
            }
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cout);
                pf_record << "PF_COMMAND: published " << pf_ProblemInput::toString(command.verb)
                          << " to node " << target.nodeId << " (service " << target.serviceId
                          << ")";
                if (isPatch)
                {
                    pf_record << " for " << target.patchTargetNodeId << " (service "
                              << target.patchTargetServiceId << ")";
                }
                pf_record << "\n";
                std::cout << pf_record.str();
            }
        }

        if (lateReaders.joinable()) lateReaders.join();
        if (readersFailed.load() != 0)
        {
            return readersFailedReport();
        }

        //*****************************************
        //*  5. COLLECT ACKNOWLEDGEMENTS          *
        //*****************************************

        if (ackCodes.empty() && !wantEnvelopes)
        {
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cout);
                pf_record << "\nPF_COMMAND: " << pf_ProblemInput::toString(command.verb)
                          << " has no acknowledgement in this runtime; the publish is what was\n"
                          << "            confirmed, not the effect. See control_plane.md.\n";
                std::cout << pf_record.str();
            }
            // The orderly departure, as the submission's.
            (void)participant.departOrderly(
                {commandsWriter.getWriter()->in()}, {subscriber.getSubscriber().in()});
            unwindTeardown.departed();
            pf_ExitGuard::arm(exit_Ok, "application");
            pf_ExitGuard::runVendorShutdown([]() { TheServiceParticipant->shutdown(); });
            return exit_Ok;
        }

        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cout);
            pf_record << "\nAwaiting acknowledgement from " << targets.size()
                      << " target(s) for up to " << args.waitSeconds << "s...\n";
            std::cout << pf_record.str();
        }

        const pf_RawClock::time_point ackWaitStarted = pf_RawClock::now();
        const pf_RawClock::time_point deadline =
            ackWaitStarted + std::chrono::seconds(args.waitSeconds);
        pf_CampaignResults observed;
        pf_CampaignResults campaign;
        bool structuredFailure = false;
        pf_ResultsServiceError failureRecord;
        std::size_t acknowledged = 0U;

        while (pf_RawClock::now() < deadline)
        {
            // Polled rather than gated: pf_ResultsCollector opens its gate for a
            // final envelope or a NACK, and neither is what an acknowledgement
            // is. The poll fills `observed` with everything accumulated so far,
            // which is the accessor this loop needs.
            (void)collector.waitForFinal(
                controlCorrelationId, std::chrono::seconds(0), observed);
            if (!snapshot.correlationId.empty() &&
                snapshot.correlationId != controlCorrelationId)
            {
                (void)collector.waitForFinal(
                    snapshot.correlationId, std::chrono::seconds(0), campaign);
            }

            acknowledged = 0U;
            for (Target& target : targets)
            {
                if (target.acknowledged) { acknowledged++; continue; }
                for (const pf_ResultsServiceError& record : observed.serviceErrors)
                {
                    if (record.originServiceId != target.serviceId) continue;

                    for (const std::string& code : ackCodes)
                    {
                        // A patch's record answers the pair it
                        // names (targets=<id>;), so two targets under one
                        // master are acknowledged one by one.
                        if (record.code == code
                            && (!isPatch
                                || record.detail.find("targets=" + std::to_string(target.patchTargetServiceId) + ";")
                                       != std::string::npos))
                        {
                            target.acknowledged = true;
                            target.ackDetail = record.detail;
                            // A record naming a key its
                            // master did not apply (`; unread=` at its END) answers
                            // the command with a structured failure: exit 9.
                            if (isPatch && pf_PatchRecordUnread(record.detail) && !structuredFailure)
                            {
                                structuredFailure = true;
                                failureRecord = record;
                            }
                            break;
                        }
                    }
                    // Ruling P4's vocabulary, reused: a record from a target in
                    // a failure category answers the command with "no".
                    if (!target.acknowledged &&
                        record.category != "state" &&
                        !structuredFailure)
                    {
                        structuredFailure = true;
                        failureRecord = record;
                    }
                    if (target.acknowledged) break;
                }
                if (wantEnvelopes && !target.acknowledged)
                {
                    // An envelope IS the acknowledgement of request_results,
                    // matched to its target by the producer that stamped it --
                    // not by "an envelope arrived", which would let one node's
                    // answer acknowledge every node that is asked.
                    for (const pf_ResultsEnvelope& reply : collectedEnvelopes(campaign))
                    {
                        if (reply.producerServiceId == target.serviceId)
                        {
                            target.acknowledged = true;
                            break;
                        }
                    }
                }
                if (target.acknowledged) acknowledged++;
            }

            if (structuredFailure) break;
            if (acknowledged == targets.size()) break;

            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        const long long ackWaitedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            pf_RawClock::now() - ackWaitStarted).count();

        for (const Target& target : targets)
        {
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cout);
                pf_record << "PF_COMMAND: " << (target.acknowledged ? "ack  " : "NO ACK")
                          << " from node " << target.nodeId
                          << " (service " << target.serviceId << ")\n";
                std::cout << pf_record.str();
            }
            // The master's record, printed: what it applied, what
            // it relayed, and that it applies from the next wait.
            if (isPatch && target.acknowledged)
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cout);
                    pf_record << "PF_COMMAND: " << pf_ErrorCodes::RmpPatched << " " << target.ackDetail << "\n";
                    std::cout << pf_record.str();
                }
            }
        }

        //*********************************************************
        //*  6. request_results: APPEND nodeResults[] TO <out>    *
        //*********************************************************

        std::vector<std::string> notWritten;   // the results document appended to below, where it is not
        if (wantEnvelopes)
        {
            const std::string outFile = !args.outFile.empty()
                ? args.outFile
                : outFileForTopology(args.againstFile);
            if (outFile.empty())
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "WARNING: --against is not named <out>.topology.json, so there is no\n"
                              << "         results document to append to. Pass --out to name one.\n";
                    std::cerr << pf_record.str();
                }
            }
            else
            {
                if (!appendNodeResults(outFile, command, campaign)) notWritten.push_back(outFile);
            }
        }

        // The pause client's orderly departure --
        // the command's writer acknowledged and deleted before anything else. Its code is settled here, from what the
        // wait found, before the point of no return.
        const int pauseExit = structuredFailure ? exit_ServiceFailure
            : (acknowledged != targets.size() ? exit_ResultsTimeout : exitWithOutputs(exit_Ok, notWritten.empty()));
        (void)participant.departOrderly(
            {commandsWriter.getWriter()->in()}, {subscriber.getSubscriber().in()});
        unwindTeardown.departed();
        pf_ExitGuard::arm(pauseExit, "application");
        pf_ExitGuard::runVendorShutdown([]() { TheServiceParticipant->shutdown(); });

        if (structuredFailure)
        {
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cerr);
                pf_record << "\nERROR: a target reported a structured failure instead of acknowledging.\n"
                          << "  code    = " << failureRecord.code << "\n"
                          << "  origin  = service " << failureRecord.originServiceId << "\n"
                          << "  scope   = " << failureRecord.scope << "\n"
                          << "  detail  = " << failureRecord.detail << "\n";
                std::cerr << pf_record.str();
            }
            return exit_ServiceFailure;
        }
        if (acknowledged != targets.size())
        {
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cerr);
                pf_record << "\nERROR: " << (targets.size() - acknowledged) << " of " << targets.size()
                          << " target(s) did not acknowledge within " << args.waitSeconds << "s.\n";
                std::cerr << pf_record.str();
            }
            // THE WAIT'S
            // END, CODED, after the plain line. Nothing is withdrawn: the
            // command stays queued at each unanswered target, which reads its
            // commands only at a pricing round's head, idle or in its pause
            // loop, so it may still apply -- and a patch read after its
            // campaign has ended is refused there.
            std::string unanswered;
            for (const Target& target : targets)
            {
                if (target.acknowledged) continue;
                unanswered += (unanswered.empty() ? "" : ",") + target.nodeId + "/" + std::to_string(target.serviceId);
            }
            PF_LOG_ERROR_NATIVE(
                pf_ErrorCategory::Transport,
                pf_ErrorCodes::CommandNotAcknowledged,
                commandNotAcknowledgedDetail(command.commandId, pf_ProblemInput::toString(command.verb),
                    targets.size(), acknowledged, unanswered, ackWaitedMs, controlCorrelationId),
                "The command was published and a target did not acknowledge it within the wait. It stays "
                "queued at that target until the target next reads its commands -- a master at its next "
                "pricing round's head, when idle, or in its pause loop -- so it may still be applied; a "
                "patch read after its campaign has ended is refused there (reply.foreign_submission "
                "kind=patch).");
            return exit_ResultsTimeout;
        }
        // the command is acknowledged; a results document that could not be appended to is exit 14, not 0
        const int commandExit = exitWithOutputs(exit_Ok, notWritten.empty());
        std::cerr << outputsNotWrittenLine(notWritten, commandExit);
        return commandExit;
    }
    catch (const CORBA::Exception& e)
    {
        e._tao_print_exception("Exception caught in pf_Submit_Flow::runCommand():");
        return exit_Transport;
    }
    catch (const std::exception& e)
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "ERROR: standard exception caught in pf_Submit_Flow::runCommand(): "
                      << e.what() << "\n";
            std::cerr << pf_record.str();
        }
        return exit_Transport;
    }
    catch (...)
    {
        std::cerr << "ERROR: unknown exception caught in pf_Submit_Flow::runCommand().\n";
        return exit_Transport;
    }
}

//---------------------------------------------------------------------------
// THE STAGING RULES. TEXT ONLY.
//
// The rules whose evidence is the document's model and data sources. They run
// on EVERY submission, EVERY dry run and EVERY update's definition, right after
// the codec accepted the document and before anything is published -- so a
// refused submission publishes nothing and starts no campaign -- and each
// refusal is ONE line in the codec's form, `error [<code>] <pointer>: <text>`,
// printed under the codec's own header and exiting exit_InvalidProblem.
// The deep review (--deep) is NOT run here; it stays opt-in.
//
// THIS STAGE READS TEXT AND NOTHING ELSE -- no
// projection, no round trip, no plan, no compile, no stream sink, no graph to
// free, and no file written into the submitter's cwd. The second objective is
// counted over the files each compile unit carries, mirrored off the document
// (pf_StagingPlan.h); `--deep` keeps Zimpl's Warning 223 at its own
// compile (Z54).
//
// Returns the number of refusals it appended.
//---------------------------------------------------------------------------
std::size_t runStagingRules(
    const pf_ProblemDefinition& problem,
    pf_ProblemInput_Report&     report)
{
    std::size_t refused = 0U;

    //--- source.reserved_line ----------------------------------------------
    // A model or data line that IS one of the graph map's twelve markers ends
    // its record early in the map reader, which throws in the overall service
    // (pf_StagingPlan.h, reservedLines). A per_service_id collection is not
    // scanned: its bytes never reach the map (the builder writes the
    // document's ids in their place; data.per_service_id_content reads them).
    const auto reserved = [&report, &refused](
        const std::string& kind, const std::string& id, const pf_ProblemTextSource& source,
        const std::string& pointer)
    {
        for (const pf_StagingPlan::SourceFinding& finding :
             pf_StagingPlan::reservedLines(source.resolvedContent))
        {
            std::ostringstream message;
            message << kind << " '" << id << "'"
                    << (source.file.empty() ? std::string() : " (" + source.file + ")")
                    << " line " << finding.line << " is exactly `" << finding.text
                    << "`, a line the graph map reserves: its reader compares every whole line"
                       " (`aLine == \"" << finding.text << "\"`, pf_GraphMap.cpp) before any"
                       " listing, so the line would end this resource's record early and stop"
                       " the overall service with no result. Put the text in a comment or on a"
                       " longer line; GMAP-1 will lift the restriction.";
            report.error(pointer, "source.reserved_line", message.str());
            ++refused;
        }
    };
    for (const auto& modelItem : problem.models)
    {
        reserved("model", modelItem.second.id, modelItem.second.source,
                 "/resources/models/" + pf_Json::escapePointerToken(modelItem.second.id) + "/source");
    }
    for (const auto& dataItem : problem.data)
    {
        if (dataItem.second.distribution == pf_DataDistribution::PerServiceId) continue;
        reserved("data", dataItem.second.id, dataItem.second.source,
                 "/resources/data/" + pf_Json::escapePointerToken(dataItem.second.id) + "/source");
    }

    //--- zimpl.maximize_unsupported ----------------------------------------
    for (const auto& modelItem : problem.models)
    {
        const pf_ProblemModelSpec& model = modelItem.second;
        const std::vector<pf_StagingPlan::SourceFinding> found =
            pf_StagingPlan::maximizeObjectives(model.source.resolvedContent);
        for (const pf_StagingPlan::SourceFinding& finding : found)
        {
            std::ostringstream message;
            message << "model '" << model.id << "'"
                    << (model.source.file.empty() ? std::string()
                                                  : " (" + model.source.file + ")")
                    << " line " << finding.line << " declares `maximize " << finding.text
                    << "`. The contract is minimise-only: Zimpl negates a maximise objective"
                       " into a minimisation with no OBJSENSE, and the envelope carries no"
                       " sense, so the run would report the negated minimum as the answer."
                       " Negate the objective and minimise it; the envelope then reports the"
                       " minimum, whose negation is your maximum.";
            report.error(
                "/resources/models/" + pf_Json::escapePointerToken(model.id) + "/source",
                "zimpl.maximize_unsupported",
                message.str());
            ++refused;
        }
    }

    //--- data.precision_exceeds_mps ----------------------------------------
    // Every model and every data resource of the document, which is every
    // byte a unit's compile reads apart from the stub a price leaf is
    // prefaced with (the master's own source, scanned as a model).
    // A per_service_id collection's id column is a
    // service id, never data -- its other fields are scanned.
    const auto precision = [&report, &refused](
        const std::string& kind, const std::string& id, const pf_ProblemTextSource& source,
        const std::string& pointer, bool perServiceIdCollection)
    {
        for (const pf_StagingPlan::SourceFinding& finding :
             pf_StagingPlan::literalsBeyondMpsPrecision(source.resolvedContent,
                                                        perServiceIdCollection))
        {
            char rounded[64];
            std::snprintf(rounded, sizeof(rounded), "%.6g", std::strtod(finding.text.c_str(), NULL));
            std::ostringstream message;
            message << kind << " '" << id << "'"
                    << (source.file.empty() ? std::string() : " (" + source.file + ")")
                    << " line " << finding.line << ": " << finding.text << " carries "
                    << finding.digits << " significant digits, and Zimpl's MPS writer prints"
                       " %12g -- six -- so every engine would be handed " << rounded
                    << " and the run would answer a different problem. Scale or round the data"
                       " to six significant digits (the seam's full-precision emission is ZL-1).";
            report.error(pointer, "data.precision_exceeds_mps", message.str());
            ++refused;
        }
    };
    for (const auto& modelItem : problem.models)
    {
        precision("model", modelItem.second.id, modelItem.second.source,
                  "/resources/models/" + pf_Json::escapePointerToken(modelItem.second.id) + "/source",
                  false);
    }
    for (const auto& dataItem : problem.data)
    {
        precision("data", dataItem.second.id, dataItem.second.source,
                  "/resources/data/" + pf_Json::escapePointerToken(dataItem.second.id) + "/source",
                  dataItem.second.distribution == pf_DataDistribution::PerServiceId);
    }

    //--- zimpl.second_objective, from the units' TEXT ----------------------
    // A submission compiles nothing at the client: the files a
    // compile unit carries are mirrored from pf_StagingPlan::build() off the
    // document itself -- no projection, no round trip, no plan, no compile --
    // and their objective statements counted (pf_StagingPlan.h). `--deep`
    // keeps Zimpl's own Warning 223 at the compile it performs (Z54).
    {
        // Every model under the name a MASTER receives it by: the graph
        // builder's bare file name, or <modelId>.zpl for an inline model.
        std::vector<pf_StagingPlan::UnitSourceFile> carried;
        for (const auto& modelItem : problem.models)
        {
            const pf_ProblemModelSpec& model = modelItem.second;
            pf_StagingPlan::UnitSourceFile file;
            file.modelId = model.id;
            if (model.source.kind == pf_SourceKind::File)
            {
                const std::size_t separator = model.source.file.find_last_of("/\\");
                file.name = (separator == std::string::npos)
                                ? model.source.file
                                : model.source.file.substr(separator + 1U);
            }
            else
            {
                file.name = model.id + ".zpl";
            }
            file.text = model.source.resolvedContent;
            carried.push_back(file);
        }
        const auto carriedFor = [&carried](const std::string& modelId)
        {
            for (const pf_StagingPlan::UnitSourceFile& file : carried)
            {
                if (file.modelId == modelId) return file;
            }
            return pf_StagingPlan::UnitSourceFile();
        };
        const auto isMaster = [](pf_ServiceRole role)
        {
            return role == pf_ServiceRole::PriceMaster || role == pf_ServiceRole::ResourceMaster;
        };
        const auto masterOf = [&isMaster](const pf_ProblemNodeSpec& node)
            -> const pf_ProblemServiceBindingSpec*
        {
            for (const auto& serviceItem : node.services)
            {
                if (isMaster(serviceItem.first)) return &serviceItem.second;
            }
            return nullptr;
        };
        const auto parentOf = [&problem](const std::string& nodeId) -> const pf_ProblemNodeSpec*
        {
            for (const auto& boundaryItem : problem.boundaries)
            {
                if (boundaryItem.second.childNodeId == nodeId)
                    return problem.findNode(boundaryItem.second.parentNodeId);
            }
            return nullptr;
        };
        const auto idsOf = [](const pf_ProblemServiceBindingSpec& service)
        {
            std::ostringstream ids;
            for (std::size_t i = 0; i < service.placement.explicitServiceIds.size(); ++i)
                ids << (i == 0U ? " " : ",") << service.placement.explicitServiceIds[i];
            return ids.str();
        };

        for (const auto& nodeItem : problem.nodes)
        {
            const pf_ProblemNodeSpec& node = nodeItem.second;
            const bool hasMaster = masterOf(node) != nullptr;
            for (const auto& serviceItem : node.services)
            {
                const pf_ProblemServiceBindingSpec& service = serviceItem.second;
                std::vector<pf_StagingPlan::UnitSourceFile> files;
                std::string unitText;
                if (isMaster(serviceItem.first))
                {
                    // MASTER: its source, then its includes, transitively.
                    files = pf_StagingPlan::masterFileSet(carriedFor(service.modelRef), carried);
                    unitText = "rmp" + idsOf(service);
                }
                else if (hasMaster)
                {
                    continue;                   // a mid's sub-half: no unit
                }
                else if (serviceItem.first == pf_ServiceRole::PriceSubproblem)
                {
                    // PRICE LEAF: the master's stub, then its own source.
                    const pf_ProblemNodeSpec* const parent = parentOf(node.id);
                    const pf_ProblemServiceBindingSpec* const master =
                        (parent == nullptr) ? nullptr : masterOf(*parent);
                    if (master != nullptr)
                    {
                        pf_StagingPlan::UnitSourceFile stub = carriedFor(master->modelRef);
                        stub.name += " (the stub)";
                        stub.text = pf_ZimplStaging::stubSourceOf(stub.text);
                        files.push_back(stub);
                    }
                    files.push_back(carriedFor(service.modelRef));
                    unitText = "subprob" + idsOf(service);
                }
                else
                {
                    // RESOURCE LEAF: its own source, unprefaced.
                    files.push_back(carriedFor(service.modelRef));
                    unitText = "subprob" + idsOf(service);
                }

                const std::vector<pf_StagingPlan::UnitObjective> objectives =
                    pf_StagingPlan::objectivesOfUnit(files);
                if (objectives.size() < 2U) continue;

                // The pointer is the model that carries the SECOND statement:
                // the first is the one the unit's owner authored.
                const std::string& offending = files[objectives[1].file].modelId;
                std::ostringstream message;
                message << unitText << " (node '" << node.id << "'): this compile unit carries "
                        << objectives.size() << " objective statements --";
                for (std::size_t o = 0; o < objectives.size(); ++o)
                {
                    const pf_StagingPlan::UnitObjective& objective = objectives[o];
                    message << (o == 0U ? " " : "; ") << files[objective.file].name << " line "
                            << objective.statement.line << " `" << objective.statement.sense
                            << " " << objective.statement.name << "`";
                }
                message << " -- and Zimpl keeps the LAST (its Warning 223), so the objective"
                           " that runs is not the one the root authored. A child template"
                           " carries no objective; the master's is the objective. Remove the"
                           " objective from model '" << offending << "'.";
                report.error(
                    "/resources/models/" + pf_Json::escapePointerToken(offending) + "/source",
                    "zimpl.second_objective",
                    message.str());
                ++refused;
            }
        }
    }

    return refused;
}

int run(int argc, ACE_TCHAR* argv[])
{
    if (selectsCommandPath(argc, argv)) return runCommand(argc, argv);
    if (selectsUpdatePath(argc, argv)) return runUpdate(argc, argv);

    const CliArgs args = parseArgs(argc, argv);
    if (args.usageRequested) { printUsage(); return exit_Ok; }
    if (!args.ok) return exit_InvalidProblem;

    std::cout << "\n";
    std::cout << "**********************************\n";
    std::cout << "*  PlasticFog App -- submission  *\n";
    std::cout << "**********************************\n";
    pf_Config::announce("app");   // this process's configuration keys, one record (pf_Config.h)

    //*****************************************************
    //*  1. VALIDATE AND COMMIT THE PROBLEM DEFINITION    *
    //*****************************************************
    // Everything up to the dry-run exit happens before any DDS entity is
    // created, so --dry-run generates no transport activity at all.

    pf_ProblemInput_Manager manager;
    manager.setObserver(&reportCommit);

    pf_ProblemInput_Options inputOptions;
    if (!args.sourceRoot.empty()) inputOptions.sourceRoot = args.sourceRoot;

    pf_ProblemInput_Commit commit;
    pf_ProblemInput_Report report;
    const pf_Status submitted = manager.submitFile(args.problemFile, commit, report, inputOptions);
    if (!submitted || !commit.snapshot)
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "Problem definition validation failed for '" << args.problemFile << "':\n"
                      << report.toText();
            std::cerr << pf_record.str();
        }
        return exit_InvalidProblem;
    }
    if (report.hasWarnings())
    {
        std::cerr << report.toText();
    }

    const pf_ProblemDefinition& problem = *commit.snapshot;
    {
        std::ostringstream pf_record;
        pf_record.copyfmt(std::cout);
        pf_record << "Loaded problem '" << problem.problemId << "' version " << problem.version
                  << " (" << problem.nodes.size() << " node(s), "
                  << problem.boundaries.size() << " boundary/boundaries).\n";
        std::cout << pf_record.str();
    }

    //*****************************************
    //*  2. TRANSLATE PLACEMENTS (memo D5)    *
    //*****************************************

    std::map<std::string, std::vector<std::uint64_t>> resolvedPlacements;
    std::vector<PendingQuery> pendingQueries;
    std::vector<pf_PlacedServices> placedServices;
    if (!translatePlacements(problem, resolvedPlacements, pendingQueries, placedServices))
    {
        std::cerr << "ERROR: the problem definition's placements cannot be expressed against the "
                     "current registry protocol.\n";
        return exit_PlacementUnresolved;
    }

    // THE STAGING RULES, on every submission and every
    // dry run, before any DDS entity exists -- so a refused submission
    // publishes nothing. The codec's header, the codec's line, the codec's exit.
    {
        pf_ProblemInput_Report stagingReport;
        if (runStagingRules(problem, stagingReport) != 0U)
        {
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cerr);
                pf_record << "Problem definition validation failed for '" << args.problemFile << "':\n"
                          << stagingReport.toText();
                std::cerr << pf_record.str();
            }
            return exit_InvalidProblem;
        }
    }

    //*****************************
    //*  3. DRY RUN STOPS HERE    *
    //*****************************

    if (args.dryRun)
    {
        std::cout << "\n-- dry run: no DDS participant is created, and the registry is not contacted --\n";

        std::cout << "\nRegistry requests that would be issued:\n";
        {
            PendingQuery ovrStatement;
            ovrStatement.typeLetter = "O";
            ovrStatement.count = 1U;
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cout);
                pf_record << "  " << PF_OVERALL_PROBLEM_RANGE << ": "
                          << structuredQueryFor(ovrStatement, PF_OVERALL_PROBLEM_RANGE) << "\n";
                std::cout << pf_record.str();
            }
        }
        const std::vector<QueryGroup> groups = groupQueries(pendingQueries);
        for (const QueryGroup& group : groups)
        {
            PendingQuery statement;
            statement.typeLetter = group.typeLetter;
            statement.count = group.totalCount;
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cout);
                pf_record << "  " << group.rangeName << ": "
                          << structuredQueryFor(statement, group.rangeName) << "\n";
                std::cout << pf_record.str();
            }
            for (const PendingQuery& member : group.members)
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cout);
                    pf_record << "      -> " << member.rangeName << " (" << member.count << ")\n";
                    std::cout << pf_record.str();
                }
            }
        }
        for (const pf_PlacedIdRequest& placedRequest : pf_PlacedIdRequests(placedServices))
        {
            PendingQuery statement;
            statement.typeLetter = placedRequest.typeLetter;
            statement.count = static_cast<std::uint32_t>(placedRequest.serviceIds.size());
            statement.serviceIds = placedRequest.serviceIds;
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cout);
                pf_record << "  " << placedRequest.rangeName << ": "
                          << structuredQueryFor(statement, placedRequest.rangeName) << "\n";
                std::cout << pf_record.str();
            }
        }
        if (pendingQueries.empty())
        {
            std::cout << "  (all node placements are explicit or local)\n";
        }

        // Query placements have no resolved IDs in a dry run. Substitute
        // clearly-labelled placeholders so the projection can still be built
        // and printed; explicit placements are honoured for real, so a fully
        // explicit definition dry-runs to exactly the graph it would publish.
        std::uint64_t placeholder = 900000000000000001ULL;
        for (const QueryGroup& group : groups)
        {
            for (const PendingQuery& member : group.members)
            {
                std::vector<std::uint64_t> ids;
                for (std::uint32_t i = 0U; i < member.count; ++i) ids.push_back(placeholder++);
                resolvedPlacements[member.rangeName] = ids;
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cout);
                    pf_record << "  placeholder IDs for " << member.rangeName << ":";
                    for (const std::uint64_t id : ids) pf_record << " " << id;
                    pf_record << "\n";
                    std::cout << pf_record.str();
                }
            }
        }

        pf_ProblemGraph_BuildOptions buildOptions;
        buildOptions.resolvedPlacements = resolvedPlacements;
        buildOptions.correlationId = makeCorrelationId(
            problem.problemId, problem.revision, problem.contentHash, 0ULL, "1");
        buildOptions.returnToServiceId = 0ULL;
        buildOptions.serializeGraph = true;

        pf_ProblemGraph graph;
        pf_ProblemInput_Report buildReport;
        pf_ProblemGraph_Builder builder;
        const pf_Status built = builder.build(problem, buildOptions, graph, buildReport);
        if (!built)
        {
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cerr);
                pf_record << "Graph projection failed:\n" << buildReport.toText();
                std::cerr << pf_record.str();
            }
            return exit_InvalidProblem;
        }
        if (buildReport.hasWarnings()) std::cerr << buildReport.toText();

        // The STAGING PLAN, run through the real binary, after the
        // projection succeeds and its warnings are printed and BEFORE the
        // compatibility verdict. It writes files and prints nothing.
        if (!args.dumpStagingDir.empty())
        {
            writeStagingDump(graph, args.dumpStagingDir);
        }

        // --deep, at the SAME point and for the same reason -- after the
        // projection succeeded and its warnings are printed, BEFORE the
        // compatibility verdict. The ORDER OF AUTHORITY is the codec's: a
        // document the codec refused never reaches here, because submitFile()
        // above returned and printed the codec's own report. --deep is the
        // SECOND gate, never the first.
        //
        // On success it prints NOTHING. On failure the items go into a report
        // printed exactly as the codec's is -- std::cerr << report.toText() --
        // and the exit status is exit_InvalidProblem, which is the same rule
        // the validation failure above follows.
        if (args.deep)
        {
            pf_ProblemInput_Report deepReport;

            // T1b FIRST, and it COMPILES NOTHING. A query-placed binding has no
            // resolved service id in a dry run, so the reviewer cannot judge the
            // units that would be keyed by it. It says so and stops, rather than
            // compiling a graph the runtime would never publish and reporting
            // the resulting Zimpl errors as though they were the author's.
            if (reportQueryPlacements(problem, deepReport) != 0U)
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "Deep validation failed for '" << args.problemFile
                              << "':\n" << deepReport.toText();
                    std::cerr << pf_record.str();
                }
                return exit_InvalidProblem;
            }

            // --monolith rides the same call, because the assembler reads
            // the plan this function already built. An I/O failure is NOT a
            // statement about the document, so it is reported as a plain
            // diagnostic line rather than as a report code (ratchet row R14
            // adds exactly one code and monolith.unsupported_shape is it).
            std::string monolithIoError;
            if (!runDeepCheck(problem, graph, args.noAdvisories, args.dumpStagingDir,
                              args.monolithPath, deepReport, monolithIoError))
            {
                if (deepReport.errorCount() != 0U)
                {
                    {
                        std::ostringstream pf_record;
                        pf_record.copyfmt(std::cerr);
                        pf_record << "Deep validation failed for '" << args.problemFile
                                  << "':\n" << deepReport.toText();
                        std::cerr << pf_record.str();
                    }
                }
                if (!monolithIoError.empty())
                {
                    {
                        std::ostringstream pf_record;
                        pf_record.copyfmt(std::cerr);
                        pf_record << "--monolith: " << monolithIoError << "\n";
                        std::cerr << pf_record.str();
                    }
                }
                return exit_InvalidProblem;
            }

            // THE ADVISORY, PRINTED.
            //
            // Reached only when the deep gate PASSED, so every item left in the
            // report is a non-error one and toText() prints each as
            // "warning [code] pointer: message" or, at the Advisory level
            // (coverage.* and the reviewer's own
            // advisories), "advisory [code] pointer: message" -- the codec's
            // own format, the codec's own stream. rc is NOT touched: the fall-through below is
            // exactly the fall-through a document with no advisory takes.
            //
            // A PASSING DOCUMENT WITH NO ADVISORY STILL PRINTS NOTHING NEW,
            // which is what keeps the flag-off byte claim true: the guard is
            // on the report being non-empty, not on the flag being present.
            if (deepReport.diagnostics().size() != 0U)
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "Deep validation advisories for '" << args.problemFile
                              << "' (INFORMATIONAL -- the definition is valid and executable, and"
                                 " the exit status is unaffected):\n"
                              << deepReport.toText();
                    std::cerr << pf_record.str();
                }
            }
        }

        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cout);
            pf_record << "\ncompatibleWithCurrentRuntime = "
                      << (graph.compatibleWithCurrentRuntime ? "true" : "false") << "\n";
            std::cout << pf_record.str();
        }
        for (const std::string& note : graph.runtimeCompatibilityNotes)
        {
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cout);
                pf_record << "  note: " << note << "\n";
                std::cout << pf_record.str();
            }
        }

        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cout);
            pf_record << "\noverallProblemId = " << graph.overallProblemId << "\n";
            std::cout << pf_record.str();
        }
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cout);
            pf_record << "\nBEGINNING OF GRAPH\n" << graph.serializedGraph << "END OF GRAPH\n";
            std::cout << pf_record.str();
        }

        if (!graph.compatibleWithCurrentRuntime)
        {
            std::cerr << "\nERROR: this definition would be refused at publish time because the "
                         "current runtime cannot execute every feature it uses.\n";
            return exit_InvalidProblem;
        }
        return exit_Ok;
    }

    //*********************************
    //*  4. CREATE DDS COMPONENTS     *
    //*********************************

    try
    {
        // This process is about to stand in a constellation: its hosting record from here, one line at exit (pf_Hosting.h).
        pfJoinPhase("start");   // the DDS components are about to be created
        pf_Hosting::start("app");
        pf_ServiceId_Manager serviceIdManager;
        unsigned long long appServiceId = 0;
        if (!serviceIdManager.readServiceId("pf_App_Service_Id.ini", appServiceId))
        {
            std::cerr << "\nERROR: could not read the app service ID (pf_App_Service_Id.ini).\n";
            return exit_Transport;
        }
        unsigned long long registryServiceId = 0;
        if (!serviceIdManager.readServiceId("pf_Register_Service_Id.ini", registryServiceId))
        {
            std::cerr << "\nERROR: could not read the Register service ID (pf_Register_Service_Id.ini).\n";
            return exit_Transport;
        }
        unsigned long long domainId = 0;
        if (!serviceIdManager.readServiceId("pf_Domain_Id.ini", domainId))
        {
            std::cerr << "\nERROR: could not read the DDS domain ID (pf_Domain_Id.ini).\n";
            return exit_Transport;
        }

        pf_Domain domain;
        domain.setDomain(domainId);

        // The two objects a listener reaches by raw pointer -- the
        // registry gate (the commands listener) and the results collector (the
        // results and status listeners) -- are declared above the unwind
        // guard, so that on an unwinding path the teardown deletes those
        // readers before either dies.
        pf_SyncGate registryGate;
        pf_ResultsCollector collector;

        pf_Participant participant;
        participant.setParticipant(&domain, argc, argv);
        pfJoinPhase("participant");   // the participant exists
        ParticipantUnwindGuard unwindTeardown(participant);

        // CHECKED, as the update's is. Without
        // this the next line would make a topic on a null participant and the
        // application would die on SIGSEGV (exit 139) after
        // transport.initialization_failed; it is exit 6, nothing published.
        if (!participant.getDdsParticipant_var())
        {
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cerr);
                pf_record << "\nERROR: could not create a DDS participant on domain " << domainId
                          << ", so the submission was not published.\n";
                std::cerr << pf_record.str();
            }
            // The service participant this
            // path started, shut down in order before the exit.
            pf_ExitGuard::arm(exit_Transport, "application");
            pf_ExitGuard::runVendorShutdown([]() { TheServiceParticipant->shutdown(); });
            return exit_Transport;
        }

        pf_Topic commandsTopic;
        commandsTopic.setTopic(&participant, pf_Topic::pfTopicType::PF_COMMANDS);

        const std::string commandsFilter = "recipient=" + std::to_string(appServiceId);
        pf_FilteredTopic readCommandsTopic;
        readCommandsTopic.setContentFilteredTopic(
            &participant,
            &commandsTopic,
            commandsFilter.c_str(),
            "AppSubmit_ReadCommands");

        pf_Publisher publisher;
        publisher.setPublisher(&participant);

        DDS::DataWriterQos writerQos;
        publisher.getPublisher()->get_default_datawriter_qos(writerQos);
        writerQos.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;

        pf_Commands_Writer commandsWriter;
        commandsWriter.setWriter(&participant, &commandsTopic, &publisher, writerQos);

        pf_Subscriber subscriber;
        subscriber.setSubscriber(&participant);

        DDS::DataReaderQos readerQos;
        subscriber.getSubscriber()->get_default_datareader_qos(readerQos);
        readerQos.reliability.kind = DDS::RELIABLE_RELIABILITY_QOS;
        readerQos.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;

        pf_AppService_Commands_Reader commandsReader;
        if (commandsReader.setReader(&participant, &readCommandsTopic, &subscriber, readerQos) != 0)
        {
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cerr);
                pf_record << "ERROR: could not subscribe to PF_COMMANDS; the registry's reply\n"
                          << "       cannot be collected.\n";
                std::cerr << pf_record.str();
            }
            participant.deleteParticipant();
            pf_ExitGuard::arm(exit_Transport, "application");
            pf_ExitGuard::runVendorShutdown([]() { TheServiceParticipant->shutdown(); });
            return exit_Transport;
        }

        //*************************************************
        //*  5. RESOLVE PLACEMENTS THROUGH THE REGISTRY   *
        //*************************************************

        // The pf_Utilize is this scope's, held by shared_ptr,
        // and the commands listener reaches it through its pf_Shared<pf_Utilize>
        // slot. The slot lives on the listener, and the listener dies with the
        // DataReader: departOrderly() or deleteParticipant() deletes the DataReader and
        // OpenDDS releases its last reference to the listener (measured under
        // ASan, DataReaderImpl::cleanup() -> ~pf_AppService_Commands_Listener).
        // So on every way out below the slot's reference is gone once the
        // teardown has run -- no store is needed, and none would be safe, the
        // listener being freed -- and `utilize` frees the object at scope exit.
        const std::shared_ptr<pf_Utilize> utilize = std::make_shared<pf_Utilize>();
        utilize->setReady(false);
        commandsReader.setUtilize(utilize);
        commandsReader.setUtilizeGate(&registryGate);

        std::vector<std::uint64_t> overallProblemServices;
        std::vector<Shortfall> shortfalls;

        // Re-issue the query every 5s until --wait-services expires. With the
        // default of 0 this runs the query exactly once and falls straight
        // through to the report.
        const long waitServicesSeconds =
            (args.waitServicesSeconds > 0) ? args.waitServicesSeconds : 0;
        const pf_RawClock::time_point servicesDeadline =
            pf_RawClock::now() + std::chrono::seconds(waitServicesSeconds);

        pf_RegisterQueryOutcome queryOutcome = pf_RegisterQueryOutcome::Unanswered;
        long waitedSeconds = 0;
        while (true)
        {
            pfJoinPhase("registry_asked");   // the commands writer and reader exist; the placements are asked of the registry
            queryOutcome = resolveQueries(
                pendingQueries,
                placedServices,
                pf_DocumentOwnIds(problem),
                appServiceId,
                registryServiceId,
                commandsWriter,
                *utilize,
                registryGate,
                resolvedPlacements,
                overallProblemServices,
                shortfalls);

            if (queryOutcome == pf_RegisterQueryOutcome::Resolved)
            {
                break;
            }

            // A resolution that failed with no recorded shortfall did not fail
            // on counts -- the registry never answered, or the request never
            // reached it. Retrying that is not what --wait-services is for, and
            // the transport error has already been reported.
            if (queryOutcome != pf_RegisterQueryOutcome::Shortfall)
            {
                break;
            }

            if (pf_RawClock::now() >= servicesDeadline)
            {
                break;
            }

            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cout);
                pf_record << "Waiting for missing services; re-querying the Register service in 5s"
                          << " (" << waitedSeconds << "s of " << waitServicesSeconds
                          << "s elapsed)...\n";
                std::cout << pf_record.str();
            }
            std::this_thread::sleep_for(std::chrono::seconds(5));
            waitedSeconds += 5;
        }

        if (queryOutcome != pf_RegisterQueryOutcome::Resolved)
        {
            participant.deleteParticipant();
            pf_ExitGuard::arm(pf_RegisterQueryExitCode(queryOutcome), "application");
            pf_ExitGuard::runVendorShutdown([]() { TheServiceParticipant->shutdown(); });

            if (queryOutcome == pf_RegisterQueryOutcome::Shortfall)
            {
                // A count shortfall is a DIFFERENT condition from a definition
                // that could not be translated into queries at all, and it gets
                // its own exit code so a script can branch on it instead of
                // parsing stderr.
                const std::vector<pf_LivenessExcludedRow> excludedRows = utilize->getLivenessExcludedRows();
                reportUnavailable(shortfalls, waitedSeconds, excludedRows);

                // THE SHORTFALL, CODED,
                // after its report (every line of which keeps its text): the
                // counts, and how many the Register says it left out for their
                // heartbeat -- a dead service told apart from one never started.
                unsigned long long requestedTotal = 0ULL;
                unsigned long long availableTotal = 0ULL;
                for (const Shortfall& shortfall : shortfalls)
                {
                    requestedTotal += shortfall.requested;
                    availableTotal += shortfall.received;
                }
                // The excluded rows by name,
                // `excluded=<id>@<host>:<age_ms>[,...]`, appended at the END only
                // when the reply named any (additive: every earlier field keeps
                // its place and its text).
                std::string excludedDetail;
                for (const pf_LivenessExcludedRow& row : excludedRows)
                {
                    excludedDetail += (excludedDetail.empty() ? "; excluded=" : ",")
                        + std::to_string(row.serviceId) + "@" + row.host + ":" + std::to_string(row.ageMs);
                }
                PF_LOG_ERROR_NATIVE(
                    pf_ErrorCategory::State,
                    pf_ErrorCodes::ClientServicesUnavailable,
                    servicesUnavailableDetail(
                        shortfalls.size(), requestedTotal, availableTotal, utilize->getLivenessExcluded(),
                        livenessWindowSecondsForMessage(), waitedSeconds) + excludedDetail,
                    "The Register could not supply the required live services; liveness_excluded= counts "
                    "the registered ones it left out for a heartbeat older than the window.");
            }
            // 8 for the shortfall, 6 for a request that
            // never reached the Register, 6 for one it never answered.
            return pf_RegisterQueryExitCode(queryOutcome);
        }

        const unsigned long long overallProblemServiceId = overallProblemServices.front();
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cout);
            pf_record << "Resolved OverallProblem service " << overallProblemServiceId << ".\n";
            std::cout << pf_record.str();
        }
        for (const auto& placement : resolvedPlacements)
        {
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cout);
                pf_record << "Resolved " << placement.first << " ->";
                for (const std::uint64_t id : placement.second) pf_record << " " << id;
                pf_record << "\n";
                std::cout << pf_record.str();
            }
        }

        pfJoinPhase("registry_resolved");   // the registry answered every placement
        //*********************************************
        //*  6. PROJECT THE DEFINITION INTO A GRAPH   *
        //*********************************************

        // The id's last field is this submission's token, so
        // the id names THIS submission: two processes that submit one
        // definition under one application id mint two ids, and a campaign
        // left behind by a client that left never answers the next client.
        const std::string submissionToken = makeSubmissionToken();
        const std::string correlationId = makeCorrelationId(
            problem.problemId,
            problem.revision,
            problem.contentHash,
            appServiceId,
            submissionToken);

        // Every structured record from here to teardown carries the campaign
        // ID, which is what makes the JSON Lines output correlatable with the
        // services' own records for the same solve.
        const pf_ErrorContextScope campaignScope(
            PF_ERROR_CONTEXT()
                .correlationId(correlationId)
                .serviceId(appServiceId)
                .detail("problem_id", problem.problemId));

        // The results window is resolved BEFORE the build,
        // because every master module carries it (pf.results.waitSeconds) and
        // bounds its waits for a child by it. The same value is the one the
        // wait below takes.
        const long waitSeconds = args.waitSeconds >= 0
            ? args.waitSeconds
            : static_cast<long>(problem.execution.results.waitSeconds);

        pf_ProblemGraph_BuildOptions buildOptions;
        buildOptions.resolvedPlacements = resolvedPlacements;
        buildOptions.requireResolvedPlacements = true;
        buildOptions.attachSetupAndSolveCommands = true;
        buildOptions.correlationId = correlationId;
        buildOptions.submissionToken = submissionToken;
        buildOptions.resultsWaitSeconds = waitSeconds;
        buildOptions.returnToServiceId = appServiceId;
        buildOptions.serializeGraph = true;
        buildOptions.graphFileBase = problem.problemId + "_graph";

        pf_ProblemGraph graph;
        pf_ProblemInput_Report buildReport;
        pf_ProblemGraph_Builder builder;
        const pf_Status built = builder.build(problem, buildOptions, graph, buildReport);
        if (!built)
        {
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cerr);
                pf_record << "Graph projection failed:\n" << buildReport.toText();
                std::cerr << pf_record.str();
            }
            participant.deleteParticipant();
            pf_ExitGuard::arm(exit_InvalidProblem, "application");
            pf_ExitGuard::runVendorShutdown([]() { TheServiceParticipant->shutdown(); });
            return exit_InvalidProblem;
        }
        if (buildReport.hasWarnings()) std::cerr << buildReport.toText();

        if (!graph.compatibleWithCurrentRuntime)
        {
            // Publishing a graph the runtime cannot execute produces a silently
            // wrong answer rather than a failure, so this refuses to publish.
            std::cerr << "ERROR: refusing to publish. The current runtime cannot execute every "
                         "feature this problem definition uses:\n";
            for (const std::string& note : graph.runtimeCompatibilityNotes)
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "  - " << note << "\n";
                    std::cerr << pf_record.str();
                }
            }
            PF_LOG_ERROR_NATIVE(
                pf_ErrorCategory::Validation,
                pf_ErrorCodes::InvalidData,
                "problem_id=" << problem.problemId
                    << "; note_count=" << graph.runtimeCompatibilityNotes.size(),
                "The problem definition is valid but not executable by the current runtime.");
            participant.deleteParticipant();
            pf_ExitGuard::arm(exit_InvalidProblem, "application");
            pf_ExitGuard::runVendorShutdown([]() { TheServiceParticipant->shutdown(); });
            return exit_InvalidProblem;
        }

        pfJoinPhase("graph_projected");
        //*********************************************************
        //*  7. SUBSCRIBE TO RESULTS BEFORE PUBLISHING ANYTHING   *
        //*********************************************************
        // The DataReader must exist before the problem goes out, or a fast solve
        // could publish its result before this app is listening for it.

        collector.expect(correlationId);

        pf_Topic resultsTopic;
        resultsTopic.setTopic(&participant, pf_Topic::pfTopicType::OVERALL_RESULTS);

        pf_FilteredTopic readResultsTopic;
        readResultsTopic.setContentFilteredTopic(
            &participant,
            &resultsTopic,
            commandsFilter.c_str(),     // same "recipient=<this app>" expression
            "AppSubmit_ReadResults");

        DDS::DataReaderQos resultsReaderQos;
        subscriber.getSubscriber()->get_default_datareader_qos(resultsReaderQos);
        resultsReaderQos.reliability.kind = DDS::RELIABLE_RELIABILITY_QOS;
        // Volatile on purpose: a durable reader would be handed a previous
        // campaign's result on join, and the correlation ID is the only thing
        // that would catch it.
        resultsReaderQos.durability.kind = DDS::VOLATILE_DURABILITY_QOS;

        pf_Results_Reader resultsReader;

        // THE CHAOS KNOB delay_results_reader_ms. Unset, the
        // results reader is created here, before anything is published.
        // Set, it is created n ms later on a thread
        // of its own, so the root's envelope of a fast campaign can be written
        // before this process's reader exists -- the association race, made
        // wide. 0 = pending, 1 = created, 2 = failed.
        std::atomic<int> resultsReaderState{0};
        const auto createResultsReader = [&]() {
            resultsReaderState.store(
                resultsReader.setReader(
                    &participant, &readResultsTopic, &subscriber, &collector, resultsReaderQos) != 0 ? 2 : 1,
                std::memory_order_release);
        };
        std::thread lateResultsReader;
        // Joined on every way out of this block, the early returns included.
        struct LateResultsReaderJoin
        {
            std::thread& thread;
            ~LateResultsReaderJoin() { if (thread.joinable()) thread.join(); }
        } lateResultsReaderJoin{lateResultsReader};
        if (pf_Chaos::instance().delay_results_reader_ms)
        {
            const unsigned long delayMs = pf_Chaos::instance().delay_results_reader_ms;
            pf_Chaos::applied("delay_results_reader_ms", delayMs);
            lateResultsReader = std::thread([&createResultsReader, delayMs]() {
                std::this_thread::sleep_for(std::chrono::milliseconds(delayMs));
                createResultsReader();
            });
        }
        else
        {
            createResultsReader();
        }
        if (resultsReaderState.load(std::memory_order_acquire) == 2)
        {
            std::cerr << "ERROR: could not subscribe to OVERALL_RESULTS.\n";
            participant.deleteParticipant();
            pf_ExitGuard::arm(exit_Transport, "application");
            pf_ExitGuard::runVendorShutdown([]() { TheServiceParticipant->shutdown(); });
            return exit_Transport;
        }

        // The status channel is subscribed in the same window and for the same
        // reason. A submission that the OverallProblem service
        // rejects outright is NACKed within milliseconds, so a reader created
        // after the publish would miss the very record it exists to catch.
        //
        // Not content-filtered: producers that never received an RT id
        // broadcast with recipient 0, and a "recipient=<this app>" filter would
        // drop exactly those. The collector demultiplexes on correlationId.
        pf_ServiceStatus_Reader statusReader;
        if (statusReader.setReader(&participant, &subscriber, &collector) != 0)
        {
            // Non-fatal: losing the status channel costs diagnosis quality, not
            // correctness, and failing the submission over it would trade a
            // worse outcome for a better error message.
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cerr);
                pf_record << "WARNING: could not subscribe to PF_SERVICE_STATUS; service failures\n"
                          << "         will not be reported as data and may surface only as a timeout.\n";
                std::cerr << pf_record.str();
            }
        }

        pfJoinPhase("results_readers");   // the results and status readers exist
        //*****************************************
        //*  8. PUBLISH THE OVERALL PROBLEM       *
        //*****************************************

        pf_OverallProblem overallProblem;
        overallProblem.setId(graph.overallProblemId);
        overallProblem.setRecipient(overallProblemServiceId);
        overallProblem.setVersion(problem.version);
        overallProblem.setGraph(graph.serializedGraph);

        // THE REVISION STAMP, on the ordinary submission path too.
        // Without it a fresh constellation holds no revision, and the FIRST
        // update to arrive would have nothing to be newer than -- so the stale
        // guard would only start working after the second update. No SCOPE is
        // attached, and absent SCOPE means "publish everything", so this
        // changes what the distribution service DOES by exactly nothing.
        {
            pf_Command distribute;
            distribute.setCmd(pfCmd_ns::cmd_UPDATE);
            distribute.addCmdOption("REV", std::to_string(problem.revision));

            pf_Commands revisionEnvelope;
            revisionEnvelope.addCommand(distribute.clone());
            overallProblem.setCommands(revisionEnvelope);
        }

        pf_Topic overallProblemTopic;
        overallProblemTopic.setTopic(&participant, pf_Topic::pfTopicType::OVERALL_PROBLEM);

        DDS::DataWriterQos overallProblemWriterQos;
        publisher.getPublisher()->get_default_datawriter_qos(overallProblemWriterQos);
        overallProblemWriterQos.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;

        pf_OverallProblem_Writer overallProblemWriter;
        overallProblemWriter.setWriter(
            &participant, &overallProblemTopic, &publisher, overallProblemWriterQos);

        //*****************************************************************
        //*  8a. WAIT FOR THE ROUND TRIP                                  *
        //*****************************************************************
        // The root answers with ONE envelope on a VOLATILE results writer, and
        // the OverallProblem service rejects with ONE record on a VOLATILE
        // status writer, as soon as the submission lands -- about 100 ms for a
        // fast campaign. A sample written before the writer has this
        // process's reader in its association set is gone, and the
        // application then waits out its window for an answer that is sent.
        // So nothing is published until the submission's round trip is
        // matched -- the command path's rule (3b), read with its
        // helpers: the OVERALL_PROBLEM writer has a matched reader (the wait
        // publish() always made); the results reader has a matched writer in
        // as many participants as the placement names masters (only an RMP
        // writes OVERALL_RESULTS); and the status reader has a matched writer
        // in each of those participants and in the OverallProblem service's
        // (the participant the OVERALL_PROBLEM writer is matched with). Bounded
        // by publish()'s own match wait (60 s) or the results window if
        // shorter; on the bound, transport.no_match and exit 6, nothing
        // published. The QoS is untouched: the client waits, the writers stay
        // VOLATILE. The dry run returned above and never reaches this.
        // Every submission waits here -- a
        // results window of 0 is refused by the codec as --wait 0 is by the
        // command line, so no zero window skips it.
        // The gate is callable, so a second submission (PF_E2E_SUBMIT_TWICE) passes through the same code; -1 = matched.
        const auto submissionGate = [&](const pf_ProblemDefinition& problem, const std::string& correlationId,
                                        const pf_ProblemGraph& graph) -> int
        {
            std::set<std::uint64_t> placedMasters;
            {
                const pf_RuntimeTopologySummary placement = buildTopologySnapshot(
                    problem, correlationId, resolvedPlacements, pf_CampaignResults(), false,
                    SnapshotPhase::Initial, overallProblemServiceId);
                for (const auto& entry : placement.nodes)
                {
                    if (entry.second.role == pf_ProblemNodeRole::Subproblem) continue;
                    placedMasters.insert(
                        entry.second.placementServiceIds.begin(), entry.second.placementServiceIds.end());
                }
            }
            const std::size_t needMasters = placedMasters.empty() ? 1U : placedMasters.size();
            // THE SUBMISSION GATE's own wait (pf.gate.results_match_wait_s, default 60), in place of
            // the compile-time one; 0 is the compile-time probe and exit 6.
            const long gateSeconds = pf_ResultsMatchWaitSeconds();
            const long matchWaitSeconds = (gateSeconds > 0L)
                ? (waitSeconds < gateSeconds ? waitSeconds : gateSeconds)
                : (waitSeconds < PF_DDS_MATCH_WAIT_SECONDS ? waitSeconds : PF_DDS_MATCH_WAIT_SECONDS);
            // A status reader that could not be created is non-fatal (7.), and
            // a wait for its matches would only end in no_match; it is not
            // waited for.
            DDS::DataReader_var statusDataReader =
                subscriber.getSubscriber()->lookup_datareader(PF_SERVICE_STATUS_TOPIC_NAME);
            const bool statusRequired = !CORBA::is_nil(statusDataReader.in());
            DDS::DataWriter_var problemDataWriter =
                DDS::DataWriter::_duplicate(overallProblemWriter.getWriter()->in());

            std::set<std::string> problemParticipants;
            std::set<std::string> resultsParticipants;
            std::set<std::string> statusParticipants;
            long problemReaders = 0;
            long resultsWriters = 0;
            long statusWriters = 0;
            std::size_t mastersBoth = 0U;
            std::size_t problemBoth = 0U;
            bool builtinData = true;
            // The client's one match wait (the command
            // path's too), bounded by the window up to the DDS
            // match wait; a results reader that failed abandons it.
            long long waitedMs = 0;
            const auto submissionProbe = [&]() -> MatchProbe
            {
                if (resultsReaderState.load(std::memory_order_acquire) == 1)
                {
                    DDS::DataReader_var resultsDataReader =
                        DDS::DataReader::_duplicate(resultsReader.getReader().in());
                    builtinData = subscriptionParticipants(problemDataWriter.in(), problemParticipants, problemReaders);
                    builtinData = publicationParticipants(resultsDataReader.in(), resultsParticipants, resultsWriters)
                        && builtinData;
                    builtinData = publicationParticipants(statusDataReader.in(), statusParticipants, statusWriters)
                        && builtinData;

                    // The masters heard on both return channels, and the
                    // OverallProblem service heard on the status channel.
                    mastersBoth = 0U;
                    for (const std::string& key : resultsParticipants)
                    {
                        if (statusParticipants.find(key) != statusParticipants.end()) mastersBoth++;
                    }
                    problemBoth = 0U;
                    for (const std::string& key : problemParticipants)
                    {
                        if (statusParticipants.find(key) != statusParticipants.end()) problemBoth++;
                    }
                    const bool ready = builtinData
                        ? (!problemParticipants.empty()
                           && resultsParticipants.size() >= needMasters
                           && (!statusRequired || (mastersBoth >= needMasters && problemBoth >= 1U)))
                        : (problemReaders >= 1
                           && static_cast<std::size_t>(resultsWriters) >= needMasters
                           && (!statusRequired || static_cast<std::size_t>(statusWriters) >= needMasters + 1U));
                    return ready ? MatchProbe::Matched : MatchProbe::Pending;
                }
                return resultsReaderState.load(std::memory_order_acquire) == 2
                    ? MatchProbe::Abandon : MatchProbe::Pending;
            };
            bool matched = false;
            std::string resultsGateNamed;     // what the gate could not repair
            std::string resultsGateSteps = "wait";
            if (gateSeconds <= 0L)
            {
                matched = waitForMatch(std::chrono::seconds(matchWaitSeconds), submissionProbe, waitedMs) == MatchProbe::Matched;
            }
            else
            {
                //=================================================================//
                // THE SUBMISSION GATE (pf.gate.results_match_wait_s).
                // The probe above, every leg of it, named: each
                // master's results writer carries its service id in USER_DATA, so
                // the masters this process has not matched are named, and the
                // results writer's participant key names a master's status leg
                // too; the OverallProblem service is named by its own id. A leg
                // unmatched past half the wait: re-create the DataReader(s), then ask
                // for the named service to be restarted, once each (a request file
                // in the restart directory: the conductor's supervisor owns a
                // restart, and a test harness answers the file today); else
                // transport.results_unmatched. One record per step and per change
                // of the matched set. Never exit 6.
                //=================================================================//
                bool testAlways = false;
                const unsigned long long testHidden = pf_ResultsRepairTest(testAlways);
                std::set<unsigned long long> namedResults;
                std::map<std::string, unsigned long long> keyOfMaster;
                const auto gateStart = pf_RawClock::now();
                const auto sinceMs = [&gateStart]() -> long long
                {
                    return static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(
                        pf_RawClock::now() - gateStart).count());
                };
                const auto walkNamed = [&]()
                {
                    namedResults.clear();
                    keyOfMaster.clear();
                    if (resultsReaderState.load(std::memory_order_acquire) != 1) return;
                    DDS::DataReader_var reader = DDS::DataReader::_duplicate(resultsReader.getReader().in());
                    if (CORBA::is_nil(reader.in())) return;
                    DDS::InstanceHandleSeq handles;
                    if (reader->get_matched_publications(handles) != DDS::RETCODE_OK) return;
                    const std::string tag = pf_ResultsMasterTag();
                    for (CORBA::ULong i = 0; i < handles.length(); ++i)
                    {
                        DDS::PublicationBuiltinTopicData data;
                        if (reader->get_matched_publication_data(data, handles[i]) != DDS::RETCODE_OK) continue;
                        const std::string text(reinterpret_cast<const char*>(data.user_data.value.get_buffer()),
                                               data.user_data.value.length());
                        if (text.compare(0, tag.size(), tag) != 0) continue;
                        const unsigned long long id = std::strtoull(text.c_str() + tag.size(), nullptr, 10);
                        namedResults.insert(id);
                        keyOfMaster[participantKeyOf(data.participant_key)] = id;
                    }
                };
                // service id -> legs still unmatched, the test hook's hiding included
                const auto missingNow = [&]() -> std::map<unsigned long long, std::string>
                {
                    walkNamed();
                    // the legs of the masters THIS problem placed: a master that is on the domain for another
                    // campaign is none of them (pf_GateMissingLegs())
                    std::map<unsigned long long, std::string> out = pf_GateMissingLegs(
                        placedMasters, namedResults, keyOfMaster, statusParticipants, statusRequired,
                        problemBoth >= 1U, static_cast<unsigned long long>(overallProblemServiceId));
                    if (testHidden != 0ULL && (testAlways || !pf_RestartFile("done", testHidden)))
                    {
                        out[testHidden] += "test_hook,";
                    }
                    return out;
                };
                std::string lastSeen = "?";
                const auto gateProbe = [&]() -> MatchProbe
                {
                    const MatchProbe plain = submissionProbe();
                    const std::map<unsigned long long, std::string> missing = missingNow();
                    std::ostringstream seen;
                    for (const auto& m : missing) seen << m.first << ":" << m.second << ";";
                    if (seen.str() != lastSeen)
                    {
                        lastSeen = seen.str();
                        {
                            std::ostringstream pf_record;
                            pf_record.copyfmt(std::cout);
                            pf_record << "PF_GATE_RESULTS_MATCH event=timeline since_ms=" << sinceMs()
                                      << " need_masters=" << needMasters
                                      << " results_participants=" << resultsParticipants.size()
                                      << " masters_both_channels=" << mastersBoth
                                      << " overall_problem_both_ways=" << problemBoth
                                      << " named_masters=" << namedResults.size()
                                      << " missing=" << (lastSeen.empty() ? std::string("-") : lastSeen) << "\n";
                            std::cout << pf_record.str();
                        }
                        std::cout.flush();
                    }
                    if (plain == MatchProbe::Matched && !missing.empty()) return MatchProbe::Pending;
                    return plain;
                };
                const auto stepRecord = [&](const char* step, const char* outcome, const std::string& detail)
                {
                    {
                        std::ostringstream pf_record;
                        pf_record.copyfmt(std::cout);
                        pf_record << "PF_GATE_RESULTS_MATCH event=step step=" << step << " outcome=" << outcome
                                  << " since_ms=" << sinceMs() << " wait_s=" << matchWaitSeconds << " " << detail << "\n";
                        std::cout << pf_record.str();
                    }
                    std::cout.flush();
                };
                const long halfSeconds = std::max(1L, matchWaitSeconds / 2L);
                long long stepMs = 0;
                MatchProbe state = waitForMatch(std::chrono::seconds(halfSeconds), gateProbe, stepMs);
                waitedMs += stepMs;
                if (state != MatchProbe::Matched && state != MatchProbe::Abandon)
                {
                    stepRecord("persisted", "unmatched", "missing=" + lastSeen);
                    // (i) RE-CREATE THE DATAREADER(S): the results reader if a results leg misses, the status reader if a status leg does.
                    resultsGateSteps += ",recreate";
                    const std::map<unsigned long long, std::string> before = missingNow();
                    bool wantResults = false, wantStatus = false;
                    for (const auto& m : before)
                    {
                        if (m.second.find("results") != std::string::npos || m.second.find("test_hook") != std::string::npos) wantResults = true;
                        if (m.second.find("status") != std::string::npos || m.second.find("overall_problem") != std::string::npos) wantStatus = true;
                    }
                    if (wantResults && resultsReaderState.load(std::memory_order_acquire) == 1)
                    {
                        DDS::DataReader_var old = DDS::DataReader::_duplicate(resultsReader.getReader().in());
                        if (!CORBA::is_nil(old.in()))
                        {
                            old->set_listener(0, 0);
                            subscriber.getSubscriber()->delete_datareader(old.in());
                        }
                        createResultsReader();
                        stepRecord("recreate", resultsReaderState.load() == 1 ? "results_reader_recreated" : "results_reader_failed", "");
                    }
                    if (wantStatus && statusRequired)
                    {
                        statusDataReader->set_listener(0, 0);
                        subscriber.getSubscriber()->delete_datareader(statusDataReader.in());
                        const int statusAgain = statusReader.setReader(&participant, &subscriber, &collector);
                        statusDataReader = subscriber.getSubscriber()->lookup_datareader(PF_SERVICE_STATUS_TOPIC_NAME);
                        stepRecord("recreate", statusAgain == 0 ? "status_reader_recreated" : "status_reader_failed", "");
                    }
                    state = waitForMatch(std::chrono::seconds(std::max(5L, matchWaitSeconds / 6L)), gateProbe, stepMs);
                    waitedMs += stepMs;
                }
                if (state != MatchProbe::Matched && state != MatchProbe::Abandon)
                {
                    // (ii) THE RESTART: once per named service, by the harness.
                    resultsGateSteps += ",restart";
                    const std::map<unsigned long long, std::string> before = missingNow();
                    std::set<unsigned long long> asked;
                    for (const auto& m : before)
                    {
                        const std::string& dir = pf_RestartDir();
                        std::string why = "no_restart_dir";
                        if (!dir.empty())
                        {
                            const std::string tmp = dir + "/.tmp.reqmaster." + std::to_string(m.first);
                            const std::string fin = dir + "/reqmaster." + std::to_string(m.first);
                            std::FILE* f = std::fopen(tmp.c_str(), "w");
                            if (f != nullptr)
                            {
                                std::fprintf(f, "service=%llu legs=%s\n", m.first, m.second.c_str());
                                std::fclose(f);
                                why = (std::rename(tmp.c_str(), fin.c_str()) == 0) ? "requested" : "rename_failed";
                            }
                            else why = "open_failed";
                        }
                        if (why == "requested") asked.insert(m.first);
                        stepRecord("restart_request", why.c_str(), "service=" + std::to_string(m.first) + " legs=" + m.second);
                    }
                    const auto restartProbe = [&]() -> MatchProbe
                    {
                        const MatchProbe plain = gateProbe();
                        if (plain != MatchProbe::Matched) return plain;
                        for (const unsigned long long id : asked)
                        {
                            if (!pf_RestartFile("done", id) && !pf_RestartFile("refused", id) && !pf_RestartFile("failed", id))
                                return MatchProbe::Pending;
                        }
                        return plain;
                    };
                    state = waitForMatch(std::chrono::seconds(halfSeconds), restartProbe, stepMs);
                    waitedMs += stepMs;
                    for (const unsigned long long id : asked)
                    {
                        stepRecord("restart", pf_RestartFile("done", id) ? "restarted"
                                   : pf_RestartFile("refused", id) ? "refused"
                                   : pf_RestartFile("failed", id) ? "failed" : "not_restarted_in_bound",
                                   "service=" + std::to_string(id));
                    }
                }
                matched = (state == MatchProbe::Matched);
                if (!matched)
                {
                    const std::map<unsigned long long, std::string> left = missingNow();
                    std::ostringstream named;
                    for (const auto& m : left) named << (named.tellp() > 0 ? "," : "") << m.first << "(" << m.second << ")";
                    resultsGateNamed = named.str().empty() ? std::string("unnamed") : named.str();
                }
                stepRecord("gate", matched ? "matched" : pf_ErrorCodes::TransportResultsUnmatched,
                           "steps=" + resultsGateSteps + " named=" + (resultsGateNamed.empty() ? std::string("-") : resultsGateNamed)
                           + " waited_ms=" + std::to_string(waitedMs));
            }
            // The late reader's thread is joined
            // here, on both outcomes, so none outlives the orderly departure.
            if (lateResultsReader.joinable()) lateResultsReader.join();

            std::ostringstream matchDetail;
            matchDetail << "correlation_id=" << correlationId
                        << "; overall_problem_participants=" << problemParticipants.size() << "/1"
                        << "; results_participants=" << resultsParticipants.size() << "/" << needMasters
                        << "; masters_both_channels=" << mastersBoth << "/" << (statusRequired ? needMasters : 0U)
                        << "; overall_problem_both_ways=" << problemBoth << "/" << (statusRequired ? 1 : 0)
                        << "; status_participants=" << statusParticipants.size()
                        << "; status_writers=" << statusWriters
                        << "; builtin_data=" << (builtinData ? 1 : 0)
                        << "; waited_ms=" << waitedMs;
            // WHICH MASTERS THE APPLICATION
            // MATCHED, ON EACH CHANNEL. The probe already counts participant
            // keys per channel; this records the KEYS, hex-encoded, so the
            // application's half of a never-completing match can be joined to
            // the masters' own matchaudit records (which carry the same keys)
            // and the missing endpoint can be named rather than counted.
            if (pf_MatchAuditEnabled())
            {
                auto hexSet = [](const std::set<std::string>& keys) -> std::string
                {
                    static const char* const digits = "0123456789abcdef";
                    std::string out;
                    for (const std::string& key : keys)
                    {
                        if (!out.empty()) out.push_back(',');
                        for (std::size_t i = 0U; i < key.size(); ++i)
                        {
                            const unsigned char byte = static_cast<unsigned char>(key[i]);
                            out.push_back(digits[(byte >> 4) & 0x0F]);
                            out.push_back(digits[byte & 0x0F]);
                        }
                    }
                    return out.empty() ? std::string("-") : out;
                };
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cout);
                    pf_record << "PF_TEST_MATCH_TRACE_APP matched=" << (matched ? 1 : 0)
                              << " need_masters=" << needMasters
                              << " overall_problem=" << hexSet(problemParticipants)
                              << " overall_results=" << hexSet(resultsParticipants)
                              << " service_status=" << hexSet(statusParticipants)
                              << " builtin_data=" << (builtinData ? 1 : 0)
                              << " waited_ms=" << waitedMs << "\n";
                    std::cout << pf_record.str();
                }
                std::cout.flush();
            }

            // The gate's named error, in place of exit 6.
            if (!matched && gateSeconds > 0L)
            {
                PF_LOG_ERROR_NATIVE(
                    pf_ErrorCategory::Transport,
                    pf_ErrorCodes::TransportResultsUnmatched,
                    "named=" << resultsGateNamed << "; steps=" << resultsGateSteps
                        << "; match_wait_s=" << matchWaitSeconds << "; " << matchDetail.str(),
                    "The submission's round trip was not matched with the named service through the gate's "
                    "wait, its reader's re-creation and its restart, so the submission was not published.");
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "ERROR: the submission was not published: " << pf_ErrorCodes::TransportResultsUnmatched
                              << " (" << resultsGateNamed << "; steps " << resultsGateSteps << ").\n";
                    std::cerr << pf_record.str();
                }
                participant.deleteParticipant();
                pf_ExitGuard::arm(exit_ResultsUnmatched, "application");
                pf_ExitGuard::runVendorShutdown([]() { TheServiceParticipant->shutdown(); });
                return exit_ResultsUnmatched;
            }
            if (!matched)
            {
                if (lateResultsReader.joinable()) lateResultsReader.join();
                std::ostringstream unmatched;
                if (problemParticipants.empty()) unmatched << "OVERALL_PROBLEM ";
                if (resultsReaderState.load() != 1 || resultsParticipants.size() < needMasters) unmatched << "OVERALL_RESULTS ";
                if (statusRequired && (mastersBoth < needMasters || problemBoth < 1U)) unmatched << "PF_SERVICE_STATUS ";
                std::string unmatchedTopics = unmatched.str();
                if (!unmatchedTopics.empty()) unmatchedTopics.pop_back();
                PF_LOG_ERROR_NATIVE(
                    pf_ErrorCategory::Transport,
                    pf_ErrorCodes::TransportNoMatch,
                    "service_id=" << overallProblemServiceId
                        << "; topic=" << (unmatchedTopics.empty() ? std::string("-") : unmatchedTopics)
                        << "; match_wait_s=" << matchWaitSeconds
                        << "; overall_problem_id=" << graph.overallProblemId
                        << "; revision=" << problem.revision
                        << "; " << matchDetail.str(),
                    "The submission's round trip was not matched with the placed services within its "
                    "match wait, so the submission was not published.");
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "ERROR: the submission was not published: its round trip was not matched\n"
                              << "       with the placed services within " << matchWaitSeconds
                              << "s (unmatched: " << unmatchedTopics << "; "
                              << pf_ErrorCodes::TransportNoMatch << ").\n";
                    std::cerr << pf_record.str();
                }
                participant.deleteParticipant();
                pf_ExitGuard::arm(exit_Transport, "application");
                pf_ExitGuard::runVendorShutdown([]() { TheServiceParticipant->shutdown(); });
                return exit_Transport;
            }
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cout);
                pf_record << "PF_SUBMIT: matched before publishing: " << matchDetail.str() << "\n";
                std::cout << pf_record.str();
            }
            pfJoinPhase("gate_matched");   // the submission gate found every result channel
            return -1;
        };
        {
            const int submissionGateExit = submissionGate(problem, correlationId, graph);
            if (submissionGateExit >= 0) return submissionGateExit;
        }

        if (overallProblem.publish(overallProblemWriter.getWriter()) != 0)
        {
            PF_LOG_ERROR_NATIVE(
                pf_ErrorCategory::Transport,
                pf_ErrorCodes::TransportWriteFailed,
                "overall_problem_id=" << graph.overallProblemId
                    << "; recipient=" << overallProblemServiceId,
                "The overall problem could not be published to the OverallProblem service.");
            std::cerr << "ERROR: failed to publish the OverallProblem.\n";
            participant.deleteParticipant();
            pf_ExitGuard::arm(exit_Transport, "application");
            pf_ExitGuard::runVendorShutdown([]() { TheServiceParticipant->shutdown(); });
            return exit_Transport;
        }

        pfJoinPhase("published");   // the overall problem is written
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cout);
            pf_record << "\nSubmitted problem '" << problem.problemId << "'\n"
                      << "  overallProblemId = " << graph.overallProblemId << "\n"
                      << "  correlationId    = " << correlationId << "\n"
                      << "  returnTo (RT)    = " << appServiceId << "\n"
                      << "  recipient        = " << overallProblemServiceId << "\n";
            std::cout << pf_record.str();
        }

        const std::string outFile = !args.outFile.empty()
            ? args.outFile
            : problem.execution.results.output;

        //*********************************************************
        //*  8b. THE SNAPSHOT, FIRST REVISION -- BEFORE THE WAIT  *
        //*********************************************************
        // Written the moment the problem is on the wire, and deliberately not
        // one line later. Everything the artifact needs is already known here:
        // the committed definition, the placements this submission resolved,
        // and the campaign correlation. What is NOT yet known -- what each node
        // is doing -- is exactly what the Final revision is for.
        //
        // This is what makes `pf_App --command --against <snapshot>` able to
        // address a solve that is STILL RUNNING. Writing the artifact only at
        // completion, as the first cut of this code did, meant a command could
        // never reach a live campaign: the file it had to name did not exist
        // until the thing it wanted to control had already stopped.
        {
            const pf_CampaignResults nothingObservedYet;
            writeTopologySnapshot(
                outFile, problem, correlationId, resolvedPlacements,
                nothingObservedYet, false, SnapshotPhase::Initial,
                overallProblemServiceId, waitSeconds,
                args.waitSeconds >= 0 ? "argument" : "document");
        }

        //*****************************************
        //*  9. AWAIT AND REPORT THE RESULT       *
        //*****************************************

        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cout);
            pf_record << "\nAwaiting results for up to " << waitSeconds << "s...\n";
            std::cout << pf_record.str();
        }

        // Ruling D4. How many NON-ROOT scopes this definition asked for.
        // "overall" is the root and arrives on the gate itself, so it is not
        // counted here; every other entry is a master expected to publish its
        // own envelope. Zero leaves the wait at the root's envelope alone, which is what
        // keeps every default-["overall"] lane's timing unchanged.
        std::size_t expectedNodeScopes = 0U;
        for (const std::string& scope : problem.execution.results.returnScopes)
        {
            if (scope != PF_RESULTS_SCOPE_OVERALL) ++expectedNodeScopes;
        }

        // THE ADMISSION RECORDS. The root runs one
        // campaign at a time and tells this application, correlated by its
        // CID, that its submission waits (state.submission_queued: its
        // position and the campaigns ahead) and that its campaign started
        // (state.submission_started). Each is printed the moment it is in
        // the collector -- the wait runs in one-second slices of the SAME
        // window, ending at the same deadline, the moment a final envelope or
        // a NACK opens the gate -- and neither is a service error, so both are
        // taken out of serviceErrors before anything reads it: the results
        // document, the serviceErrors block and the exit code do not see
        // them. The window is the same window; an application sharing a
        // constellation sizes it for the queue (authoring_guide.md).
        pf_CampaignResults results;
        bool gotFinal = false;
        // The window's own wait, measured.
        const pf_RawClock::time_point windowStarted = pf_RawClock::now();
        long long windowWaitedMs = 0;
        pf_ResultsServiceError clientRecord;   // set when the window ends
        {
            const pf_RawClock::time_point deadline =
                windowStarted + std::chrono::seconds(waitSeconds);
            std::size_t admissionPrinted = 0U;
            // One field of a record's `key=value; ...` detail.
            const auto detailField = [](const std::string& detail, const std::string& key)
            {
                const std::string::size_type at = detail.find(key);
                if (at == std::string::npos) return std::string("-");
                const std::string::size_type from = at + key.size();
                const std::string::size_type end = detail.find(';', from);
                return detail.substr(from, end == std::string::npos ? std::string::npos : end - from);
            };
            for (;;)
            {
                const long long left = std::chrono::duration_cast<std::chrono::seconds>(
                    deadline - pf_RawClock::now()).count();
                gotFinal = collector.waitForFinal(
                    correlationId, std::chrono::seconds(left > 1LL ? 1LL : (left > 0LL ? left : 0LL)),
                    results, expectedNodeScopes, PF_RESULTS_NODE_SETTLE_WINDOW);
                std::size_t seen = 0U;
                for (const pf_ResultsServiceError& record : results.serviceErrors)
                {
                    const bool queued = (record.code == pf_ErrorCodes::StateSubmissionQueued);
                    if (!queued && record.code != pf_ErrorCodes::StateSubmissionStarted) continue;
                    if (++seen <= admissionPrinted) continue;
                    if (queued)
                    {
                        const std::string position = detailField(record.detail, "position=");
                        const std::string ahead = detailField(record.detail, "ahead=");
                        {
                            std::ostringstream pf_record;
                            pf_record.copyfmt(std::cout);
                            pf_record << "PF_SUBMISSION queued position=" << position
                                      << " ahead=" << ahead
                                      << " correlation_id=" << correlationId << "\n"
                                      << "  The constellation runs one campaign at a time: this submission waits behind "
                                      << ahead << " campaign(s); the results window keeps running.\n";
                            std::cout << pf_record.str();
                        }
                    }
                    else
                    {
                        pfJoinPhase("root_started");   // the root said its campaign began
                        {
                            std::ostringstream pf_record;
                            pf_record.copyfmt(std::cout);
                            pf_record << "PF_SUBMISSION started waited_ms="
                                      << detailField(record.detail, "waited_ms=")
                                      << " correlation_id=" << correlationId << "\n";
                            std::cout << pf_record.str();
                        }
                    }
                }
                admissionPrinted = seen;
                if (gotFinal || results.nacked || pf_RawClock::now() >= deadline) break;
            }
            windowWaitedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                pf_RawClock::now() - windowStarted).count();
            results.serviceErrors.erase(
                std::remove_if(results.serviceErrors.begin(), results.serviceErrors.end(),
                    [](const pf_ResultsServiceError& record)
                    {
                        return record.code == pf_ErrorCodes::StateSubmissionQueued
                            || record.code == pf_ErrorCodes::StateSubmissionStarted;
                    }),
                results.serviceErrors.end());
        }

        // THE DRAIN, said once. The wait above returned
        // only after every origin the root's envelope names had a record of
        // its own here, or the settle window ended (the collector's
        // waitForFinal()); everything below -- the departure first among
        // them -- follows it. A clean campaign names none and prints nothing.
        if (results.drainMs >= 0)
        {
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cout);
                pf_record << "PF_RESULTS: drained " << results.drainHave << " of " << results.drainNamed
                          << " named scopes in " << results.drainMs << " ms\n";
                std::cout << pf_record.str();
            }
        }

        // THE CHAOS FAULT client_depart_after_campaign.
        // The participant goes the instant the final envelope is in hand --
        // before the results document, the snapshot and every other step
        // below, which all run from what the collector already copied into
        // `results` and read no DDS entity. It makes the client's departure
        // deterministic for a sanitizer reading; unset, nothing here runs.
        // A LOST PEER, known before the departure --
        // an envelope entry whose cause is peer_lost (a degradedBlocks entry, or
        // a serviceErrors detail naming it: the lease ended a wait because the
        // child's writer unmatched or its lease expired). pf_App's transport
        // still holds a link to that peer with pending data, and OpenDDS 3.33.0
        // asserts in its transport's stop on that data when the service
        // participant is shut down (`TransportQueueElement::decision_made:
        // Assertion sub_loan_count_` in a Debug build; glibc's `corrupted
        // double-linked list` in the release build; exit 134 where the decided
        // code is 9). THE MASK: the orderly departure runs and is
        // timed by its record, which then says `teardown=skipped;
        // reason=peer_lost`, and the process ends by _exit with the code already
        // decided, before TheServiceParticipant->shutdown() -- never on a
        // campaign that lost no peer (its record says `teardown=full`).
        bool lostPeer = false;
        if (gotFinal)
        {
            for (const pf_ResultsDegradation& block : results.overall.degradedBlocks)
            {
                if (block.reason == "peer_lost") lostPeer = true;
            }
            for (const pf_ResultsServiceError& error : results.overall.serviceErrors)
            {
                if (error.detail.find("peer_lost") != std::string::npos) lostPeer = true;
            }
        }
        // THE MEASUREMENT SWITCH -- under PF_DDS_TEARDOWN=full
        // the full teardown runs even when a peer is lost (the record saying so:
        // `teardown=full; forced=PF_DDS_TEARDOWN`), so that the assertion can be measured
        // through the mask on a given OpenDDS build; under auto (unset) nothing
        // here changes. Measurement only, never operation.
        const bool forceFullTeardown =
            lostPeer && std::string(pf_Participant::teardownMode()) == "full";
        const char* const teardownWord = forceFullTeardown ? "full; forced=PF_DDS_TEARDOWN"
            : lostPeer ? "skipped; reason=peer_lost" : "full";

        bool departed = false;
        if (gotFinal && pf_Chaos::instance().client_depart_after_campaign)
        {
            pf_Chaos::applied("client_depart_after_campaign", 0UL);
            (void)participant.departOrderly(
                {commandsWriter.getWriter()->in(), overallProblemWriter.getWriter()->in()},
                {subscriber.getSubscriber().in()},
                2000L,
                teardownWord);
            unwindTeardown.departed();
            departed = true;
        }

        if (gotFinal)
        {
            const pf_ResultsEnvelope& overall = results.overall;
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cout);
                pf_record << "\n-- results --\n"
                          << "  status        = " << pf_SolveStatusToString(overall.status) << "\n"
                          << "  proofStatus   = " << documentProofStatus(results, gotFinal) << "\n"
                          // a value the envelope marks absent is `none`, as the document's is null: a printed 0 is a zero
                          << "  objective     = " << pf_ConsoleNumber(overall, "objectiveValue", overall.objectiveValue) << "\n"
                          << "  bestBound     = " << pf_ConsoleNumber(overall, "bestBound", overall.bestBound) << "\n"
                          << "  gap           = " << pf_ConsoleNumber(overall, "gap", overall.gap) << "\n"
                          << "  wallSeconds   = " << overall.wallSeconds << "\n"
                          << "  correlationId = " << overall.correlationId << "\n";
                std::cout << pf_record.str();
            }
            if (!overall.contract.empty())
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cout);
                    pf_record << "  contract      = " << overall.contract << "\n";
                    std::cout << pf_record.str();
                }
            }

            // Advisory only, and only when the producer reported it (memo D4):
            // the correlation ID is what matches a result to a submission, so a
            // mismatch here is worth saying but must never reject a result.
            if (overall.overallProblemId != 0ULL &&
                overall.overallProblemId != graph.overallProblemId)
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cout);
                    pf_record << "  NOTE: the result reports overall problem "
                              << overall.overallProblemId << ", but this submission built "
                              << graph.overallProblemId
                              << ". Accepted on the correlation ID.\n";
                    std::cout << pf_record.str();
                }
            }

            if (overall.degraded())
            {
                // These blocks' subproblem services did not answer a round. The
                // objective is still an objective, but it is not produced the way
                // the topology asked for; what the master did for each block is in
                // its own notes, printed below (pf_ConsoleDegradedAccount()).
                std::cout << pf_ConsoleDegradedAccount(overall);
            }
            for (const std::string& note : overall.diagnostics)
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cout);
                    pf_record << "  note: " << note << "\n";
                    std::cout << pf_record.str();
                }
            }
            if (overall.primalValuesTruncated)
            {
                std::cout << "  NOTE: the primal solution was truncated to bound the payload.\n";
            }

            // Ruling P3. This is the line that makes an objective readable: a
            // caller must never be unable to tell 5.33-with-all-blocks-priced-
            // remotely from 5.33-with-block-2-substituted, and the solver
            // status cannot carry that because Optimal is a claim about the
            // model that is actually solved.
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cout);
                pf_record << "  pricing       = " << overall.pricingProvenance() << "\n";
                std::cout << pf_record.str();
            }
            if (!overall.pricingDistributed())
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cout);
                    pf_record << "  SUBSTITUTED: " << overall.substitutedBlocks.size()
                              << " block(s) were priced by substitution, not by their subproblem service:\n";
                    std::cout << pf_record.str();
                }
                for (const pf_ResultsSubstitution& block : overall.substitutedBlocks)
                {
                    {
                        std::ostringstream pf_record;
                        pf_record.copyfmt(std::cout);
                        pf_record << "    block " << block.blockId
                                  << " (subproblem service " << block.subproblemServiceId
                                  << "): cause " << block.cause
                                  << ", mechanism " << block.mechanism
                                  << ", policy " << block.policy;
                        if (block.roundSkipped) pf_record << ", skipped in " << block.roundsSkipped << " later round(s)";
                        pf_record << "\n";
                        std::cout << pf_record.str();
                    }
                }
            }
        }
        else if (results.nacked)
        {
            // Ruling P4's NACK actually landing. The submission is rejected or
            // could not be distributed, and the app knows that within
            // milliseconds instead of sitting out its full results timeout.
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cerr);
                pf_record << "\nERROR: the submission was rejected before any result was produced.\n"
                          << "  code    = " << results.nack.code << "\n"
                          << "  scope   = " << results.nack.scope << "\n"
                          << "  origin  = service " << results.nack.originServiceId << "\n"
                          << "  detail  = " << results.nack.detail << "\n";
                std::cerr << pf_record.str();
            }
        }
        else
        {
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cerr);
                pf_record << "\nERROR: no final result arrived within " << waitSeconds
                          << "s for correlation " << correlationId << ".\n";
                std::cerr << pf_record.str();
            }
            // THE WINDOW'S END, CODED, after
            // the plain line: what the collector heard for this campaign and
            // the admission records' word. The results document carries it as
            // the one serviceErrors[] entry of scope `client`.
            clientRecord.originServiceId = appServiceId;
            clientRecord.category = "transport";
            clientRecord.code = pf_ErrorCodes::ClientResultsTimeout;
            clientRecord.scope = "client";
            clientRecord.detail = pf_Results_TimeoutDetail(
                results, correlationId, waitSeconds, args.waitSeconds >= 0 ? "argument" : "document",
                windowWaitedMs);
            PF_LOG_ERROR_NATIVE(
                pf_ErrorCategory::Transport,
                pf_ErrorCodes::ClientResultsTimeout,
                clientRecord.detail,
                "This application's results window ended with no final envelope for its campaign; "
                "heard= names the scopes it received records or envelopes from.");
        }

        // Ruling P4. Every structured failure that reached this app -- live on
        // the PF_SERVICE_STATUS channel, or folded into the envelope by the RMP
        // -- is printed together, so the operator gets one account of what
        // failed rather than having to correlate several services' stderr.
        std::vector<pf_ResultsServiceError> serviceErrors = results.serviceErrors;
        if (gotFinal)
        {
            for (const pf_ResultsServiceError& fromEnvelope : results.overall.serviceErrors)
            {
                serviceErrors.push_back(fromEnvelope);
            }
        }
        if (!serviceErrors.empty())
        {
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cerr);
                pf_record << "\n-- serviceErrors (" << serviceErrors.size() << ") --\n";
                std::cerr << pf_record.str();
            }
            for (const pf_ResultsServiceError& serviceError : serviceErrors)
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "  serviceErrors: code=" << serviceError.code
                              << " origin=" << serviceError.originServiceId
                              << " scope=" << serviceError.scope
                              << " category=" << serviceError.category
                              << " iter=" << serviceError.iterCount
                              << " detail=" << serviceError.detail << "\n";
                    std::cerr << pf_record.str();
                }
            }
        }

        // A COMPLETED
        // CAMPAIGN WITH A SUBSTITUTED BLOCK, CODED, after the console's
        // account (the SUBSTITUTED: and DEGRADED: lines keep their text): one
        // record whenever the final root envelope lists a substituted block
        // and its status is neither error nor halted -- the exit it takes (11
        // in place of 0; a feasible or limited answer keeps 10) and the
        // blocks. Not in the results document: its provenance already keeps
        // the substitution.
        if (gotFinal && !results.nacked && !results.overall.pricingDistributed()
            && results.overall.status != pf_SolveStatus::Error
            && results.overall.status != pf_SolveStatus::Halted)
        {
            const pf_ResultsEnvelope& overall = results.overall;
            std::vector<std::string> blocks;
            for (const pf_ResultsSubstitution& block : overall.substitutedBlocks)
            {
                blocks.push_back(std::to_string(block.subproblemServiceId) + "/" + block.cause);
            }
            const int degradedExit = submissionExit(false, true, !overall.serviceErrors.empty(),
                exitCodeForStatus(overall.status), false);
            PF_LOG_WARNING_NATIVE(
                pf_ErrorCategory::State,
                pf_ErrorCodes::ClientCompletedDegraded,
                completedDegradedDetail(
                    correlationId, pf_SolveStatusToString(overall.status), degradedExit,
                    overall.substitutedBlocks.size(), overall.substitutionsTruncated, blocks),
                "The campaign completed and its answer stands; the named blocks were priced by "
                "their master in place of their own service.");
        }

        // Did every output file asked for get written? An exit 0 says so (exitWithOutputs()).
        std::vector<std::string> notWritten;
        if (!outFile.empty())
        {
            // The window's own record, in the document only.
            pf_CampaignResults documented;
            if (!clientRecord.code.empty())
            {
                documented = results;
                documented.serviceErrors.push_back(clientRecord);
            }
            const pf_JsonValue document =
                resultsDocument(correlationId, problem, clientRecord.code.empty() ? results : documented, gotFinal);
            const pf_Status written = pf_Json::writeFile(outFile, document);
            if (!written)
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "ERROR: could not write results to '" << outFile << "': "
                              << (written.error() ? written.error()->message : "") << "\n";
                    std::cerr << pf_record.str();
                }
                notWritten.push_back(outFile);
            }
            else
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cout);
                    pf_record << (gotFinal ? "Results" : "Partial results (timeout)")
                              << " written to " << outFile << "\n";
                    std::cout << pf_record.str();
                }
            }

            // Ruling D11's artifact, second revision. Written on a TIMEOUT as
            // well as on a final envelope: a constellation that did not answer
            // is exactly the case an operator then wants to address a command
            // to, and refusing to refresh the snapshot would leave them
            // pointing at pre-solve run states.
            if (!writeTopologySnapshot(
                    outFile, problem, correlationId, resolvedPlacements, results,
                    gotFinal, SnapshotPhase::Final, overallProblemServiceId, waitSeconds,
                    args.waitSeconds >= 0 ? "argument" : "document"))
            {
                notWritten.push_back(topologyFileFor(outFile));
            }
        }

        //=================================================================//
        // A HARNESS OPTION OF THE APPLICATION (PF_E2E_SUBMIT_TWICE=1; no service
        // reads it; tests/e2e/README.md): THE SUBMITTER THAT IS ALREADY THERE.
        // A long-lived submitter is the product's answer; this is the lanes'
        // stand-in for one. Document B (PF_E2E_SUBMIT_TWICE_DOC,
        // its resources under PF_E2E_SUBMIT_TWICE_ROOT) goes out FROM THIS
        // PARTICIPANT after A's answer: no second join, the registry's answer
        // kept, a second correlation id. The same committed-definition manager
        // (B is revision 2, a full replacement), the same staging rules and
        // builder, the submission gate again, the same writer and readers. B's
        // answer goes to PF_E2E_SUBMIT_TWICE_OUT (results_b.json), its timeline
        // to one PF_E2E_SUBMIT_TWICE line per step. Unset: one comparison.
        //=================================================================//
        int secondExit = -1;
        const char* const submitTwiceRaw = std::getenv("PF_E2E_SUBMIT_TWICE");
        if (submitTwiceRaw != nullptr && std::string(submitTwiceRaw) == "1")
        {
            const auto wallMs = []() -> long long
            {
                return static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::system_clock::now().time_since_epoch()).count());
            };
            const char* const bRaw = std::getenv("PF_E2E_SUBMIT_TWICE_DOC");
            const char* const rootRaw = std::getenv("PF_E2E_SUBMIT_TWICE_ROOT");
            const char* const outRaw = std::getenv("PF_E2E_SUBMIT_TWICE_OUT");
            const char* const afterRaw = std::getenv("PF_E2E_SUBMIT_TWICE_AFTER_S");
            const std::string bFile = (bRaw != nullptr) ? bRaw : "";
            const std::string bOut = (outRaw != nullptr && *outRaw != '\0') ? outRaw : "results_b.json";
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cout);
                pf_record << "PF_E2E_SUBMIT_TWICE event=a_answer ts_ms=" << wallMs() << " correlation_id=" << correlationId
                          << " got=" << (gotFinal ? 1 : 0) << " nacked=" << (results.nacked ? 1 : 0)
                          << " window_waited_ms=" << windowWaitedMs << " doc_b=" << (bFile.empty() ? std::string("-") : bFile) << "\n";
                std::cout << pf_record.str();
            }
            if (bFile.empty() || !gotFinal || results.nacked || lostPeer || departed)
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cout);
                    pf_record << "PF_E2E_SUBMIT_TWICE event=skipped why="
                              << (bFile.empty() ? "no_document" : !gotFinal ? "no_answer_a" : results.nacked ? "nacked_a" : lostPeer ? "lost_peer" : "departed") << "\n";
                    std::cout << pf_record.str();
                }
            }
            else
            {
                if (afterRaw != nullptr && std::atol(afterRaw) > 0L)
                {
                    std::this_thread::sleep_for(std::chrono::seconds(std::atol(afterRaw)));
                }
                const long long bStartMs = wallMs();
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cout);
                    pf_record << "PF_E2E_SUBMIT_TWICE event=b_start ts_ms=" << bStartMs << " after_s=" << (afterRaw != nullptr ? afterRaw : "0") << "\n";
                    std::cout << pf_record.str();
                }
                std::cout.flush();
                pf_ProblemInput_Options bOptions = inputOptions;
                if (rootRaw != nullptr && *rootRaw != '\0') bOptions.sourceRoot = rootRaw;
                pf_ProblemInput_Commit commitB;
                pf_ProblemInput_Report reportB;
                const pf_Status submittedB = manager.submitFile(bFile, commitB, reportB, bOptions);
                if (!submittedB || !commitB.snapshot)
                {
                    {
                        std::ostringstream pf_record;
                        pf_record.copyfmt(std::cerr);
                        pf_record << "Document B failed validation for '" << bFile << "':\n" << reportB.toText();
                        std::cerr << pf_record.str();
                    }
                    std::cout << "PF_E2E_SUBMIT_TWICE event=b_refused why=validation\n";
                    secondExit = exit_InvalidProblem;
                }
                else
                {
                    const pf_ProblemDefinition& problemB = *commitB.snapshot;
                    pf_ProblemInput_Report stagingB;
                    const std::string tokenB = makeSubmissionToken();
                    const std::string correlationIdB = makeCorrelationId(
                        problemB.problemId, problemB.revision, problemB.contentHash, appServiceId, tokenB);
                    const pf_ErrorContextScope campaignScopeB(
                        PF_ERROR_CONTEXT().correlationId(correlationIdB).serviceId(appServiceId).detail("problem_id", problemB.problemId));
                    pf_ProblemGraph_BuildOptions buildOptionsB = buildOptions;
                    buildOptionsB.correlationId = correlationIdB;
                    buildOptionsB.submissionToken = tokenB;
                    buildOptionsB.graphFileBase = problemB.problemId + "_b_graph";
                    pf_ProblemGraph graphB;
                    pf_ProblemInput_Report buildReportB;
                    pf_ProblemGraph_Builder builderB;
                    if (runStagingRules(problemB, stagingB) != 0U
                        || !builderB.build(problemB, buildOptionsB, graphB, buildReportB)
                        || !graphB.compatibleWithCurrentRuntime)
                    {
                        {
                            std::ostringstream pf_record;
                            pf_record.copyfmt(std::cerr);
                            pf_record << "Document B could not be projected:\n" << stagingB.toText() << buildReportB.toText();
                            std::cerr << pf_record.str();
                        }
                        std::cout << "PF_E2E_SUBMIT_TWICE event=b_refused why=projection\n";
                        secondExit = exit_InvalidProblem;
                    }
                    else
                    {
                        collector.expect(correlationIdB);
                        const long long bBuiltMs = wallMs();
                        const int gateExitB = submissionGate(problemB, correlationIdB, graphB);
                        if (gateExitB >= 0) return gateExitB;
                        const long long bGatedMs = wallMs();
                        pf_OverallProblem overallProblemB;
                        overallProblemB.setId(graphB.overallProblemId);
                        overallProblemB.setRecipient(overallProblemServiceId);
                        overallProblemB.setVersion(problemB.version);
                        overallProblemB.setGraph(graphB.serializedGraph);
                        {
                            pf_Command distribute;
                            distribute.setCmd(pfCmd_ns::cmd_UPDATE);
                            distribute.addCmdOption("REV", std::to_string(problemB.revision));
                            pf_Commands revisionEnvelope;
                            revisionEnvelope.addCommand(distribute.clone());
                            overallProblemB.setCommands(revisionEnvelope);
                        }
                        if (overallProblemB.publish(overallProblemWriter.getWriter()) != 0)
                        {
                            std::cerr << "ERROR: failed to publish document B.\n";
                            std::cout << "PF_E2E_SUBMIT_TWICE event=b_refused why=publish\n";
                            secondExit = exit_Transport;
                        }
                        else
                        {
                            const long long bPublishedMs = wallMs();
                            {
                                std::ostringstream pf_record;
                                pf_record.copyfmt(std::cout);
                                pf_record << "PF_E2E_SUBMIT_TWICE event=b_published ts_ms=" << bPublishedMs
                                          << " correlation_id=" << correlationIdB << " revision=" << problemB.revision
                                          << " built_ms=" << (bBuiltMs - bStartMs) << " gate_ms=" << (bGatedMs - bBuiltMs)
                                          << " publish_ms=" << (bPublishedMs - bGatedMs) << " since_start_ms=" << (bPublishedMs - bStartMs) << "\n";
                                std::cout << pf_record.str();
                            }
                            std::cout.flush();
                            writeTopologySnapshot(bOut, problemB, correlationIdB, resolvedPlacements, pf_CampaignResults(), false,
                                                  SnapshotPhase::Initial, overallProblemServiceId, waitSeconds, "document");
                            pf_CampaignResults resultsB;
                            bool gotB = false;
                            const pf_RawClock::time_point deadlineB =
                                pf_RawClock::now() + std::chrono::seconds(waitSeconds);
                            for (;;)
                            {
                                const long long left = std::chrono::duration_cast<std::chrono::seconds>(
                                    deadlineB - pf_RawClock::now()).count();
                                gotB = collector.waitForFinal(correlationIdB, std::chrono::seconds(left > 1LL ? 1LL : (left > 0LL ? left : 0LL)),
                                                              resultsB, expectedNodeScopes, PF_RESULTS_NODE_SETTLE_WINDOW);
                                if (gotB || resultsB.nacked || pf_RawClock::now() >= deadlineB) break;
                            }
                            resultsB.serviceErrors.erase(
                                std::remove_if(resultsB.serviceErrors.begin(), resultsB.serviceErrors.end(),
                                    [](const pf_ResultsServiceError& record)
                                    {
                                        return record.code == pf_ErrorCodes::StateSubmissionQueued
                                            || record.code == pf_ErrorCodes::StateSubmissionStarted;
                                    }),
                                resultsB.serviceErrors.end());
                            const long long bAnswerMs = wallMs();
                            std::ostringstream answerLine;
                            answerLine.precision(17);
                            answerLine << "PF_E2E_SUBMIT_TWICE event=b_answer ts_ms=" << bAnswerMs << " got=" << (gotB ? 1 : 0)
                                       << " nacked=" << (resultsB.nacked ? 1 : 0)
                                       << " status=" << (gotB ? pf_SolveStatusToString(resultsB.overall.status) : std::string("-"))
                                       << " objective=" << (gotB ? resultsB.overall.objectiveValue : 0.0)
                                       << " bound=" << (gotB ? resultsB.overall.bestBound : 0.0)
                                       << " since_start_ms=" << (bAnswerMs - bStartMs)
                                       << " since_published_ms=" << (bAnswerMs - bPublishedMs) << "\n";
                            std::cout << answerLine.str();
                            std::cout.flush();
                            const pf_JsonValue documentB = resultsDocument(correlationIdB, problemB, resultsB, gotB);
                            const pf_Status writtenB = pf_Json::writeFile(bOut, documentB);
                            if (!writtenB)
                            {
                                {
                                    std::ostringstream pf_record;
                                    pf_record.copyfmt(std::cerr);
                                    pf_record << "ERROR: could not write document B's results to '" << bOut << "'.\n";
                                    std::cerr << pf_record.str();
                                }
                                notWritten.push_back(bOut);
                            }
                            if (!writeTopologySnapshot(bOut, problemB, correlationIdB, resolvedPlacements, resultsB, gotB,
                                                       SnapshotPhase::Final, overallProblemServiceId, waitSeconds, "document"))
                            {
                                notWritten.push_back(topologyFileFor(bOut));
                            }
                            if (gotB)
                            {
                                for (const pf_ResultsDegradation& block : resultsB.overall.degradedBlocks)
                                {
                                    if (block.reason == "peer_lost") lostPeer = true;
                                }
                                for (const pf_ResultsServiceError& error : resultsB.overall.serviceErrors)
                                {
                                    if (error.detail.find("peer_lost") != std::string::npos) lostPeer = true;
                                }
                            }
                            secondExit = submissionExit(resultsB.nacked, gotB, !resultsB.overall.serviceErrors.empty(),
                                exitCodeForStatus(resultsB.overall.status), resultsB.overall.pricingDistributed());
                        }
                    }
                }
            }
        }

        // The orderly departure -- the writers acknowledged
        // and deleted, then the DataReaders, then the participant.
        if (!departed)
        {
            // a peer the final envelope names lost is not waited on: no acknowledgement wait at all
            (void)participant.departOrderly(
                {commandsWriter.getWriter()->in(), overallProblemWriter.getWriter()->in()},
                {subscriber.getSubscriber().in()},
                lostPeer ? 0L : 2000L,
                teardownWord);
            unwindTeardown.departed();
        }

        // A NACK, or any structured service failure, is a DIFFERENT outcome
        // from a timeout and gets its own exit code so a script can branch on
        // it (ruling P4's application-side requirement). Checked before the
        // timeout so that a rejection is never reported as "nothing arrived".
        // Optimal with a substituted block
        // in the root envelope is 11, not 0. The mapping is
        // pf_SubmissionExit.h's, the one the conductor reads a crashed run by.
        const int firstExitCode = submissionExit(results.nacked, gotFinal, !results.overall.serviceErrors.empty(),
            exitCodeForStatus(results.overall.status), results.overall.pricingDistributed());
        // An answer whose results document or snapshot could not be written is exit 14 in place of 0.
        const int exitCode = exitWithOutputs(
            (secondExit > 0 && firstExitCode == 0) ? secondExit : firstExitCode, notWritten.empty());
        std::cerr << outputsNotWrittenLine(notWritten, exitCode);

        // THE MASK's exit -- the record above said
        // teardown=skipped; the envelope, results.json, the snapshot and the
        // departure record are all written; what is skipped is the service
        // participant's shutdown (where OpenDDS asserts on the dead peer's
        // pending data) and the static destructors after main. Not under
        // PF_DDS_TEARDOWN=full, where the full path below runs for the measurement.
        if (lostPeer && !forceFullTeardown)
        {
            ::pf_error_detail::terminateImmediately(exitCode);
        }
        pf_ExitGuard::arm(exitCode, "application");
        pf_ExitGuard::runVendorShutdown([]() { TheServiceParticipant->shutdown(); });
        return exitCode;
    }
    catch (const CORBA::Exception& e)
    {
        e._tao_print_exception("Exception caught in pf_Submit_Flow::run():");
        return exit_Transport;
    }
    catch (const std::exception& e)
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "ERROR: standard exception caught in pf_Submit_Flow::run(): "
                      << e.what() << "\n";
            std::cerr << pf_record.str();
        }
        return exit_Transport;
    }
    catch (...)
    {
        std::cerr << "ERROR: unknown exception caught in pf_Submit_Flow::run().\n";
        return exit_Transport;
    }
}

} // namespace pf_Submit_Flow
