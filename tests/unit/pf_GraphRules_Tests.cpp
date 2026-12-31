//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
// Rules of the problem graph a submission builds and the walk that stages it,
// each a named test:
//
//   block_order        a master numbers its blocks by ascending service id,
//                      one block per placement: a module placed on two services
//                      does not take two adjacent numbers out of that order
//   write_failed       a graph whose bytes did not all reach its files is a
//                      refusal, never a serialized graph cut short
//   private_scratch    a graph is read back from files no other process
//                      writes: two processes building in one directory each
//                      read their own graph, and leave <base>.g and .gmap
//   epigraph           the epigraph is the boundary's declaration of kind
//                      variable keyed epigraph, and no other declaration
//   partial_placement  a query placement left short of its count is
//                      unconnected, as the builder's warning says
//   index_per_graph    building a second graph, or failing to, leaves the
//                      first graph's module index whole
//   walk_cursor        two graphs walked in turn do not move each other's cursor

#include "pf_Graph.h"
#include "pf_ProblemGraph_Builder.h"
#include "pf_ProblemInput.h"
#include "pf_StagingPlan_Graph.h"

#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <dirent.h>
#include <iostream>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace
{

int g_checks = 0;
int g_failures = 0;

void check(bool condition, const std::string& name)
{
    ++g_checks;
    if (condition)
    {
        std::cout << "ok    " << name << "\n";
    }
    else
    {
        ++g_failures;
        std::cout << "FAIL  " << name << "\n";
    }
}

std::string scratchDir()
{
    char pattern[] = "/tmp/pf_graph_rules_XXXXXX";
    const char* const made = ::mkdtemp(pattern);
    if (made == nullptr)
    {
        std::cout << "FAIL  mkdtemp\n";
        std::exit(1);
    }
    return made;
}

std::set<std::string> filesIn(const std::string& directory)
{
    std::set<std::string> names;
    DIR* const listing = ::opendir(directory.c_str());
    if (listing == nullptr) return names;
    for (struct dirent* entry = ::readdir(listing); entry != nullptr; entry = ::readdir(listing))
    {
        const std::string name = entry->d_name;
        if (name != "." && name != "..") names.insert(name);
    }
    ::closedir(listing);
    return names;
}

pf_ProblemServiceBindingSpec makeService(pf_ServiceRole role, const std::string& modelRef,
                                         const std::vector<std::uint64_t>& serviceIds)
{
    pf_ProblemServiceBindingSpec service;
    service.role = role;
    service.modelRef = modelRef;
    service.solver.engine = pf_ProblemInput::defaultSolverEngineFor(role);
    service.placement.mode = pf_PlacementSpec::Mode::Explicit;
    service.placement.explicitServiceIds = serviceIds;
    return service;
}

pf_ProblemModelSpec makeModel(const std::string& id, const std::string& text)
{
    pf_ProblemModelSpec model;
    model.id = id;
    model.language = "zimpl";
    model.source.kind = pf_SourceKind::Inline;
    model.source.inlineText = text;
    model.source.resolvedContent = text;
    return model;
}

// One root price master on 1038 and one price leaf per entry of `leaves`, each
// placed on the service ids it lists.
pf_ProblemDefinition makeProblem(const std::string& problemId,
                                 const std::vector<std::vector<std::uint64_t>>& leaves)
{
    pf_ProblemDefinition problem;
    problem.problemId = problemId;
    problem.version = "1.0.0";
    problem.rootNodeId = "fleet";
    problem.models.emplace("rmp_master", makeModel("rmp_master", "# rmp"));
    problem.models.emplace("subproblem_model", makeModel("subproblem_model", "# sub"));

    pf_ProblemNodeSpec fleet;
    fleet.id = "fleet";
    fleet.role = pf_ProblemNodeRole::Master;
    fleet.level = 0U;
    fleet.services.emplace(pf_ServiceRole::PriceMaster,
                           makeService(pf_ServiceRole::PriceMaster, "rmp_master", {1038U}));
    problem.nodes.emplace(fleet.id, fleet);

    for (std::size_t index = 0; index < leaves.size(); ++index)
    {
        pf_ProblemNodeSpec vehicle;
        vehicle.id = "vehicle_" + std::to_string(index + 1);
        vehicle.role = pf_ProblemNodeRole::Subproblem;
        vehicle.level = 1U;
        vehicle.services.emplace(pf_ServiceRole::PriceSubproblem,
                                 makeService(pf_ServiceRole::PriceSubproblem, "subproblem_model", leaves[index]));
        problem.nodes.emplace(vehicle.id, vehicle);
        pf_ProblemBoundarySpec boundary;
        boundary.id = "fleet_to_" + vehicle.id;
        boundary.parentNodeId = "fleet";
        boundary.childNodeId = vehicle.id;
        boundary.paradigm = pf_DecompositionParadigm::PriceDirected;
        boundary.binding = pf_DecompositionBinding::DantzigWolfe;
        problem.boundaries.emplace(boundary.id, boundary);
    }
    return problem;
}

pf_ProblemGraph_BuildOptions makeOptions()
{
    pf_ProblemGraph_BuildOptions options;
    options.attachSetupAndSolveCommands = true;
    options.requireResolvedPlacements = true;
    options.serializeGraph = false;
    options.correlationId = "graph_rules@r0.deadbeefcafe-1012.1";
    options.returnToServiceId = 1012U;
    return options;
}

bool build(const pf_ProblemDefinition& problem, const pf_ProblemGraph_BuildOptions& options,
           pf_ProblemGraph& graph, std::string* reportText = nullptr)
{
    pf_ProblemGraph_Builder builder;
    pf_ProblemInput_Report report;
    const pf_Status status = builder.build(problem, options, graph, report);
    if (reportText != nullptr) *reportText = report.toText();
    return status.ok();
}

void caseBlockOrder()
{
    // vehicle_1 on 10010 and 10030, vehicle_2 on 10020
    pf_ProblemGraph graph;
    const bool built = build(makeProblem("graph_rules_order", {{10010U, 10030U}, {10020U}}), makeOptions(), graph);
    check(built, "control: the graph builds");
    if (!built) return;
    pf_StagingPlan_Graph::pf_StagingWalk walk;
    check(pf_StagingPlan_Graph::buildStagingInput(graph.graph.get(), walk), "control: the walk resolves");
    std::vector<unsigned long long> order;
    for (const pf_StagingPlan::NodeView& view : walk.input.nodes)
    {
        if (view.role == pf_StagingPlan::NodeRole::PriceLeaf) order.push_back(view.serviceId);
    }
    std::string text;
    for (unsigned long long id : order) text += (text.empty() ? "" : ",") + std::to_string(id);
    check(order == std::vector<unsigned long long>({10010ULL, 10020ULL, 10030ULL}),
          "the master's blocks are its placements in ascending service id: " + text);
}

void caseWriteFailed()
{
    const std::string dir = scratchDir();
    pf_ProblemGraph_BuildOptions options = makeOptions();
    options.serializeGraph = true;
    options.graphFileBase = dir + "/g";
    // every file this process writes stops at 64 bytes: the graph's map is longer
    std::signal(SIGXFSZ, SIG_IGN);
    struct rlimit saved;
    ::getrlimit(RLIMIT_FSIZE, &saved);
    struct rlimit small = saved;
    small.rlim_cur = 64;
    ::setrlimit(RLIMIT_FSIZE, &small);
    pf_ProblemGraph graph;
    std::string report;
    const bool built = build(makeProblem("graph_rules_short", {{10010U}, {10020U}}), options, graph, &report);
    ::setrlimit(RLIMIT_FSIZE, &saved);
    check(!built, "a graph whose files could not be written whole is refused");
    check(report.find("graph.serialization_failed") != std::string::npos, "and the refusal is named: " + report);

    pf_ProblemGraph whole;
    check(build(makeProblem("graph_rules_short", {{10010U}, {10020U}}), options, whole)
              && !whole.serializedGraph.empty(),
          "control: with room to write, the same graph serializes");
}

void casePrivateScratch()
{
    const std::string dir = scratchDir();
    const int rounds = 150;
    pid_t children[2];
    for (int who = 0; who < 2; ++who)
    {
        children[who] = ::fork();
        if (children[who] == 0)
        {
            // each process builds its own graph, over and over, under the same base in the same directory
            const std::uint64_t own = (who == 0) ? 10010U : 20010U;
            const std::uint64_t other = (who == 0) ? 20010U : 10010U;
            pf_ProblemGraph_BuildOptions options = makeOptions();
            options.serializeGraph = true;
            options.graphFileBase = dir + "/shared_graph";
            int wrong = 0;
            for (int round = 0; round < rounds; ++round)
            {
                pf_ProblemGraph graph;
                if (!build(makeProblem("graph_rules_scratch", {{own}}), options, graph)) { ++wrong; continue; }
                const std::string& text = graph.serializedGraph;
                if (text.find(std::to_string(own)) == std::string::npos
                    || text.find(std::to_string(other)) != std::string::npos)
                {
                    ++wrong;
                }
            }
            std::_Exit(wrong == 0 ? 0 : 1);
        }
    }
    bool bothOwn = true;
    for (int who = 0; who < 2; ++who)
    {
        if (children[who] <= 0)
        {
            bothOwn = false;
            continue;
        }
        int status = 0;
        pid_t pf_reaped;
        do
        {
            pf_reaped = ::waitpid(children[who], &status, 0);
        } while (pf_reaped < 0 && errno == EINTR);
        bothOwn = bothOwn && pf_reaped == children[who] && WIFEXITED(status) && WEXITSTATUS(status) == 0;
    }
    check(bothOwn, "two processes building in one directory each read back their own graph, every time");
    const std::set<std::string> left = filesIn(dir);
    check(left == std::set<std::string>({"shared_graph.g", "shared_graph.gmap"}),
          "and leave <base>.g and <base>.gmap beside them, nothing else");
}

void caseEpigraph()
{
    pf_ProblemBoundarySpec boundary;
    pf_CouplingDeclaration constraint;
    constraint.kind = pf_CouplingKind::Constraint;
    constraint.couplingKey = "epigraph";
    constraint.parentSymbol = "z";
    boundary.couplingDeclarations.push_back(constraint);
    check(pf_EpigraphSymbolOf(boundary).empty(),
          "a declaration keyed epigraph that is not a variable is no epigraph (the runtime's pf_theta stands)");

    pf_ProblemBoundarySpec declared;
    pf_CouplingDeclaration variable;
    variable.kind = pf_CouplingKind::Variable;
    variable.couplingKey = "epigraph";
    variable.parentSymbol = "theta";
    pf_CouplingDeclaration shared;
    shared.kind = pf_CouplingKind::Variable;
    shared.couplingKey = "flow";
    shared.parentSymbol = "x";
    declared.couplingDeclarations.push_back(shared);
    declared.couplingDeclarations.push_back(variable);
    check(pf_EpigraphSymbolOf(declared) == "theta", "control: the variable keyed epigraph is the epigraph");
}

void casePartialPlacement()
{
    pf_ProblemDefinition problem = makeProblem("graph_rules_partial", {{10010U}});
    pf_ProblemServiceBindingSpec& leaf = problem.nodes.at("vehicle_1").services.at(pf_ServiceRole::PriceSubproblem);
    leaf.placement.mode = pf_PlacementSpec::Mode::Query;
    leaf.placement.explicitServiceIds.clear();
    leaf.placement.query.count = 2U;
    pf_ProblemGraph_BuildOptions options = makeOptions();
    options.requireResolvedPlacements = false;
    options.resolvedPlacements[pf_ProblemGraph_Builder::placementKey("vehicle_1", pf_ServiceRole::PriceSubproblem)] =
        std::vector<std::uint64_t>{10010U};
    pf_ProblemGraph graph;
    std::string report;
    const bool built = build(problem, options, graph, &report);
    check(built && report.find("graph.placement_unresolved") != std::string::npos,
          "control: the short placement is tolerated, and warned of");
    if (!built) return;
    const std::vector<pf_Subprob_Module*> leaves = graph.graph->findSubprobs(pf_Graph::ALL_SUBS);
    check(leaves.size() == 1U, "control: the leaf's module is present");
    if (leaves.size() != 1U) return;
    check(graph.graph->findNodes(pf_Graph::ALL_SERVICES, leaves.front()).empty(),
          "and unconnected, as the warning says: the one id resolved is not wired");
}

void caseIndexPerGraph()
{
    pf_ProblemGraph first;
    check(build(makeProblem("graph_rules_first", {{10010U}}), makeOptions(), first), "control: the first graph builds");
    // a second graph whose leaf has no service id: refused
    pf_ProblemGraph second;
    check(!build(makeProblem("graph_rules_second", {{0U}}), makeOptions(), second), "control: the second is refused");
    pf_ProblemGraph third;
    check(build(makeProblem("graph_rules_third", {{20010U}, {20020U}}), makeOptions(), third),
          "control: a third builds");
    check(first.graph && first.graph->findRmps(pf_Graph::ALL_RMPS).size() == 1U
              && first.graph->findSubprobs(pf_Graph::ALL_SUBS).size() == 1U,
          "the first graph's master and leaf are still found through its own index");
}

void caseWalkCursor()
{
    pf_ProblemGraph a;
    pf_ProblemGraph b;
    const bool built = build(makeProblem("graph_rules_a", {{10010U}, {10020U}}), makeOptions(), a)
        && build(makeProblem("graph_rules_b", {{20010U}}), makeOptions(), b);
    check(built, "control: both graphs build");
    if (!built) return;
    std::size_t aModules = 0U;
    for (pf_Module* m = a.graph->getNextNode(true); m != nullptr; m = a.graph->getNextNode(false)) ++aModules;
    std::size_t walked = 0U;
    pf_Module* m = a.graph->getNextNode(true);
    (void)b.graph->getNextNode(true);
    while (m != nullptr)
    {
        ++walked;
        m = a.graph->getNextNode(false);
        if (walked == 1U) (void)b.graph->getNextNode(false);
    }
    check(aModules > 1U && walked == aModules, "a walk of one graph is not moved by a walk of another");
}

// The refusal a hand-written map meets in reconstructGraph(), or "" when it loads.
std::string refusalOf(const std::string& dir, const std::string& edges, const std::string& gmap)
{
    pf_Graph graph;
    graph.setTempGraphFileName(dir + "/listed");
    std::string refusal;
    try
    {
        (void)graph.reconstructGraph(std::to_string(edges.size()) + "\n" + edges + gmap);
    }
    catch (const std::runtime_error& error)
    {
        refusal = error.what();
    }
    graph.getGraphMap()->clear(true);
    return refusal;
}

// A module closed by its listing (@er, @es, @ed) is checked as one closed by its record is: a map that repeats a listed
// module's ID, or lists a module with ID 0, is refused, never loaded with a module lost.
void caseListedIds()
{
    const std::string dir = scratchDir();
    const std::string master = "@bm\nt pf_Rmp_Module,i 67584932,v 1,f master.zpl,p 0\n@em\n@br\n# master\n@er\n";
    const std::string leaf = "@bm\nt pf_Subprob_Module,i 10058,v 1,f leaf.zpl,p 0\n@em\n@bs\n# leaf\n@es\n";
    const std::string data = "@bm\nt pf_DataCollection_Module,i 2468,v none,f leaf.data,s 0,p 0\n@em\n@bd\n10058\n@ed\n";
    const std::string edges = "67584932 10058\n67584932 2468\n";

    const std::string control = refusalOf(dir, edges, master + leaf + data);
    std::cout << "      three listed modules: " << (control.empty() ? "loaded" : control) << "\n";
    check(control.empty(), "control: a map of three listed modules loads");

    const std::string twoMasters = refusalOf(dir, edges, master + master + leaf + data);
    std::cout << "      a repeated listed master: " << (twoMasters.empty() ? "loaded" : twoMasters) << "\n";
    check(!twoMasters.empty(), "a map that repeats a listed master's ID is refused");
    check(!refusalOf(dir, edges, master + leaf + leaf + data).empty(), "a map that repeats a listed leaf's ID is refused");
    check(!refusalOf(dir, edges, master + leaf + data + data).empty(),
          "a map that repeats a listed data module's ID is refused");

    const std::string zeroMaster = "@bm\nt pf_Rmp_Module,i 0,v 1,f master.zpl,p 0\n@em\n@br\n# master\n@er\n";
    check(!refusalOf(dir, "0 10058\n0 2468\n", zeroMaster + leaf + data).empty(),
          "a map that lists a master with ID 0 is refused");
}

// A lone vertex with whitespace after it is a vertex, not an edge to the second end of the line before it.
void caseLoneVertex()
{
    Graph read;
    std::istringstream text("1 2\n3   \n");
    text >> read;
    std::cout << "      edges=" << read.num_edges() << " 3->2=" << (read.includes_edge(3ULL, 2ULL) ? 1 : 0) << "\n";
    check(read.includes_vertex(3ULL), "the lone vertex is read");
    check(read.num_edges() == 1U && !read.includes_edge(3ULL, 2ULL),
          "and it adds no edge: the graph holds the one edge its text names");
}

} // namespace

int main(int argc, char* argv[])
{
    const std::string which = (argc > 1) ? argv[1] : "all";
    bool known = false;
    if (which == "all" || which == "block_order") { caseBlockOrder(); known = true; }
    if (which == "all" || which == "write_failed") { caseWriteFailed(); known = true; }
    if (which == "all" || which == "private_scratch") { casePrivateScratch(); known = true; }
    if (which == "all" || which == "epigraph") { caseEpigraph(); known = true; }
    if (which == "all" || which == "partial_placement") { casePartialPlacement(); known = true; }
    if (which == "all" || which == "index_per_graph") { caseIndexPerGraph(); known = true; }
    if (which == "all" || which == "walk_cursor") { caseWalkCursor(); known = true; }
    if (which == "all" || which == "listed_ids") { caseListedIds(); known = true; }
    if (which == "all" || which == "lone_vertex") { caseLoneVertex(); known = true; }
    if (!known)
    {
        std::cout << "unknown case '" << which << "'\n";
        return 2;
    }
    std::cout << g_checks << " checks, " << g_failures << " failed\n";
    return g_failures == 0 ? 0 : 1;
}
